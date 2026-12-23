#include <esp_attr.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <nvs_flash.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <rom/rtc.h>

#include <Arduino.h>
#include <Inkplate.h>
#include <ArduinoJson.h>

#include "app.h"
#include "src/Environment.h"
#include "src/Logger.h"
#include "src/Weather.h"
#include "src/WeatherProvider/OpenWeatherMap.h"
#include "src/WeatherProvider/WeatherApi.h"
#include "src/DailyWeather.h"
#include "src/TimeUtils.h"
#include "src/Network.h"
#include "src/SdCard.h"
#include "src/Renderer.h"
#include "src/WeatherTypes.h"
#include "src/UserConfig.h"

#ifndef CONFIG_INKPLATE_BOARD_INKPLATE6
#error "Wrong board configured. Select Inkplate 6 in the Inkplate Boards menu."
#endif

constexpr auto cButtonPin = GPIO_NUM_36;
constexpr uint32_t cMinSleepTimeSecs = 15;

// Deep-sleep-retained state keeps static storage duration (RTC_NOINIT_ATTR).
RTC_NOINIT_ATTR environment::Environment gEnv;
RTC_NOINIT_ATTR uint32_t gInterruptReset;
// Display and logger are constructed in setup() so the Inkplate component's I2C
// globals (a separate translation unit) are initialized before the Inkplate
// constructor talks to the I/O expanders.
Inkplate* gpDisplay = nullptr;
logger::Logger* gpLogger = nullptr;
// Weather binds a reference to gpDisplay, so it observes the display once setup() assigns it.
RTC_NOINIT_ATTR weather::Weather gWeather(gpDisplay);

std::pair<bool, uint32_t> updateWeather(weather::Weather& weatherData, const weatherprovider::WeatherProvider& provider);
void draw(const weather::Weather& weatherData);
void buttonReset(void* arg);

void setup()
{
    // The Wi-Fi driver needs NVS for calibration data; bring it up before any network use.
    ESP_ERROR_CHECK(nvs_flash_init());

    gpDisplay = new Inkplate();
    gpLogger = new logger::Logger(*gpDisplay);

    // Very long initial timeout to safeguard against program hanging at any point
    esp_task_wdt_config_t wdtConfig = {
        .timeout_ms = 4 * cSecondsPerMinute * cMillisecondPerSecond,
        .idle_core_mask = (1 << portNUM_PROCESSORS) - 1,
        .trigger_panic = true,
    };
    // The WDT is auto-initialized at boot (CONFIG_ESP_TASK_WDT_INIT); reconfigure
    // applies our longer timeout and panic-on-trigger settings to it.
    esp_task_wdt_reconfigure(&wdtConfig);
    esp_task_wdt_add(NULL);

    ESP_ERROR_CHECK(gpio_install_isr_service(0));

    gpLogger->setLogFile(logger::cLogFileName);
    gpLogger->enableLogFile(true);

    gpio_config_t buttonConfig = {
        .pin_bit_mask = 1ULL << cButtonPin,
        .mode = GPIO_MODE_INPUT,
        // cButtonPin (GPIO 36) is input-only; the board supplies the external pull-up.
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&buttonConfig));

    gpDisplay->clearDisplay();
    gpDisplay->setRotation(1);

    userconfig::UserConfig userConfig(*gpDisplay, cButtonPin, gEnv);
    userConfig.getConfigFromUser();
    environment::setEnvironmentFromFile(gEnv, "/env.json", *gpDisplay, userConfig);

    if (gpDisplay->sdCardInit() != ESP_OK)
    {
        log_e("SD Card init failure. Icon's will not be available.");
    }
    gpDisplay->sdCardSleep();

    gInterruptReset = 0;
    buttonConfig.intr_type = GPIO_INTR_NEGEDGE;
    ESP_ERROR_CHECK(gpio_config(&buttonConfig));
    ESP_ERROR_CHECK(gpio_isr_handler_add(cButtonPin, buttonReset, nullptr));

    gWeather.useFakeUpdates(gEnv.fakeApiUpdates);
    log_d("last forecast time: %d", gWeather.getLastForecastTime());
    // The weather program should always be able to finish executing in this time, restart if hung
    wdtConfig.timeout_ms = 2 * cSecondsPerMinute * cMillisecondPerSecond;
    esp_task_wdt_reconfigure(&wdtConfig);
}

void loop()
{
    uint32_t sleepTimeSecs = 0;
    bool weather_updated = false;
    log_d("Updating weather for %s", gEnv.location.name);
    if (std::string(gEnv.provider.name) == "WeatherApi")
    {
        weatherprovider::WeatherApi provider(gEnv.location, gEnv.provider.apiKey, gEnv.metricUnits);
        std::tie(weather_updated, sleepTimeSecs) = updateWeather(gWeather, provider);
    }
    else // Only other provider is OpenWeatherMap
    {
        weatherprovider::OpenWeatherMap provider(gEnv.location, gEnv.provider.apiKey, gEnv.metricUnits);
        std::tie(weather_updated, sleepTimeSecs) = updateWeather(gWeather, provider);
    }

    if (weather_updated)
    {
        draw(gWeather);
    }

    log_d("Now sleeping for %u seconds (%u minutes)...", sleepTimeSecs, (sleepTimeSecs / cSecondsPerMinute));
    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_SLOW_MEM, ESP_PD_OPTION_ON);
    esp_sleep_enable_timer_wakeup((uint64_t)sleepTimeSecs * cMicrosecondPerSecond);
    gpDisplay->sdCardSleep();
    esp_sleep_enable_ext0_wakeup(cButtonPin, 0);
    esp_deep_sleep_start();
}

std::pair<bool, uint32_t> updateWeather(weather::Weather& weatherData, const weatherprovider::WeatherProvider& provider)
{
    network::Network connection(gEnv.network);
    // Delay between API calls. 1 minute when reading from SD, minimum 15 minutes otherwise.
    uint32_t sleepTimeSecs =
        gEnv.fakeApiUpdates ? cSecondsPerMinute : std::max<uint32_t>(provider.getWeatherUpdateIntervalSeconds(), 15 * cSecondsPerMinute);
    log_d("Using %s API updates, with a query interval of %u seconds",
        (gEnv.fakeApiUpdates ? (const char *)"mock" : "real"),
        sleepTimeSecs
    );
    bool updated = false;
    if (!connection.isConnected())
    {
        log_d("Connection has not been established, skipping update");
        // Gotta get online!
        return std::make_pair(updated, cMinSleepTimeSecs);
    }
    static constexpr uint8_t retries = 10;
    static constexpr uint16_t retryDelaySeconds = 5;
    for (uint8_t retry = 0; retry < retries; retry++)
    {
        if (weatherData.updateWeather(connection, provider))
        {
            log_i("Forecast updated");
            weatherData.printDailyWeather(weatherData.getDailyWeather(0));
            updated = true;
            break;
        }
        else
        {
            log_w("Failed to fetch current weather data");
        }
        if (retry < retries - 1)
        {
            log_i("Will retry in %lu seconds", retryDelaySeconds);
            vTaskDelay(pdMS_TO_TICKS(retryDelaySeconds * cMillisecondPerSecond));
        }
        else
        {
            log_w("Failed to update weather after %u retries", retries);
        }
    }
    return std::make_pair(updated, sleepTimeSecs);
}

void draw(const weather::Weather& weatherData)
{
    renderer::Renderer renderer(*gpDisplay);
    renderer.update(weatherData, gEnv.location.name);
    renderer.render();
}

void buttonReset(void* arg)
{
    log_d("restarting due to button event");
    gInterruptReset = cInterruptResetCode;
    esp_restart();
}

void app::run()
{
    setup();
    while (true)
    {
        loop();
    }
}
