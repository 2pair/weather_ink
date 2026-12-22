#include <esp_attr.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <rom/rtc.h>

#include <Arduino.h>
#include <Inkplate.h>
#include <ArduinoJson.h>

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

Inkplate gDisplay;
logger::Logger gLogger = logger::Logger(gDisplay);
logger::Logger* gpLogger = &gLogger;
RTC_NOINIT_ATTR environment::Environment gEnv;
RTC_NOINIT_ATTR weather::Weather gWeather(gDisplay);
// Stores if the MCU was restarted by our ISR so that
// we can differentiate between a manual call to esp_restart and a watchdog timeout
RTC_NOINIT_ATTR uint32_t gInterruptReset;

// Returns how long to wait until the next update, in seconds. Returns 0 if the weather could not be updated.
std::pair<bool, uint32_t> updateWeather(weather::Weather& weatherData, const weatherprovider::WeatherProvider& provider);
// Draw the data to the display.
void draw(const weather::Weather& weatherData);
// ISR on button press
void buttonReset(void* arg);

void setup()
{
    // Very long initial timeout to safeguard against program hanging at any point
    esp_task_wdt_config_t wdtConfig = {
        .timeout_ms = 4 * cSecondsPerMinute * cMillisecondPerSecond,
        .idle_core_mask = (1 << portNUM_PROCESSORS) - 1,
        .trigger_panic = true,
    };
    esp_task_wdt_init(&wdtConfig);
    esp_task_wdt_add(NULL);

    ESP_ERROR_CHECK(gpio_install_isr_service(0));

    gLogger.setLogFile(logger::cLogFileName);
    gLogger.enableLogFile(true);

    gpio_config_t buttonConfig = {
        .pin_bit_mask = 1ULL << cButtonPin,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&buttonConfig));

    gDisplay.clearDisplay();
    gDisplay.setRotation(1);

    userconfig::UserConfig userConfig(gDisplay, cButtonPin, gEnv);
    userConfig.getConfigFromUser();
    environment::setEnvironmentFromFile(gEnv, "/env.json", gDisplay, userConfig);

    if (gDisplay.sdCardInit() != ESP_OK)
    {
        log_e("SD Card init failure. Icon's will not be available.");
    }
    gDisplay.sdCardSleep();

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
    gDisplay.sdCardSleep();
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
    renderer::Renderer renderer(gDisplay);
    renderer.update(weatherData, gEnv.location.name);
    renderer.render();
}

void buttonReset(void* arg)
{
    log_d("restarting due to button event");
    gInterruptReset = cInterruptResetCode;
    esp_restart();
}

extern "C" void app_main(void)
{
    setup();
    while (true)
    {
        loop();
    }
}