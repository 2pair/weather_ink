#include "Network.h"

#include <array>
#include <time.h>

#include <esp_event.h>
#include <esp_sntp.h>
#include <esp_http_client.h>
#include <esp32-hal-log.h>
#include <esp_netif.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <ArduinoJson.h>

#include "TimeUtils.h"
#include "Environment.h"

using namespace network;

// Global variables for connection maintenance
bool connectionActive;
uint8_t connectionAttempts;
static constexpr uint8_t cMaxConnectionAttempts = 5;
static constexpr uint16_t cHttpResponseBufferSize = 4096;

Network::Network(const environment::Network &networkInfo)
{
    connectionAttempts = 0;
    // Waiting improves reliability of first connection attempt
    vTaskDelay(pdMS_TO_TICKS(2000));

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t wifiConfig = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifiConfig));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &handleWifiEvent, nullptr, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &handleIpEvent, nullptr, nullptr));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    wifi_config_t stationConfig = {};
    strlcpy((char *)stationConfig.sta.ssid, networkInfo.ssid, sizeof(stationConfig.sta.ssid));
    strlcpy((char *)stationConfig.sta.password, networkInfo.pass, sizeof(stationConfig.sta.password));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &stationConfig));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_connect());

    connectionActive = true;
    waitForConnection(cSecondsPerMinute);
    if (isConnected())
    {
        setTimeNTP();
    }
}

Network::~Network()
{
    log_d("Network cleanup");
    shutDown();
}

void Network::shutDown()
{
    log_i("Shutting down network connection");
    connectionActive = false;
    esp_wifi_disconnect();
    esp_wifi_stop();
    esp_wifi_deinit();
    esp_event_loop_delete_default();
    esp_netif_destroy_default_wifi(nullptr);
}

bool Network::isConnected()
{
    esp_netif_ip_info_t ipInfo;
    esp_netif_t *staInterface = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    return staInterface != nullptr && esp_netif_get_ip_info(staInterface, &ipInfo) == ESP_OK && ipInfo.ip.addr != 0;
}

bool Network::waitForConnection(const uint8_t waitTimeSec)
{
    size_t delayMs = 1000;
    log_i("Waiting for WIFI connection");
    auto startTime = esp_timer_get_time();
    while (esp_timer_get_time() - startTime < (int64_t)waitTimeSec * cMicrosecondPerSecond)
    {
        if (isConnected())
        {
            log_i(" success");
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(delayMs));
        // Increase delay by 1s per attempt
        delayMs += 1000;
    }
    log_w(" failure");
    return false;
}

bool Network::getApiResponse(JsonDocument &apiResponse, const std::string &url)
{
    if (!isConnected())
    {
        log_w("Connection offline while getting API response. Reconnecting...");
        bool success = waitForConnection(15);
        if (!success)
        {
            return false;
        }
    }
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.method = HTTP_METHOD_GET;
    config.timeout_ms = 10 * cMillisecondPerSecond;
    config.buffer_size = cHttpResponseBufferSize;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr)
    {
        log_w("Could not create HTTP client for url: %s", url.c_str());
        return false;
    }
    // esp_http_client_perform() drains the response body internally, so open the
    // request and read the body manually to actually capture it.
    esp_err_t clientError = esp_http_client_open(client, 0);
    if (clientError == ESP_OK)
    {
        esp_http_client_fetch_headers(client);
    }
    int httpCode = esp_http_client_get_status_code(client);
    bool validData = false;
    if (clientError == ESP_OK && httpCode == 200)
    {
        std::string response;
        response.reserve(cHttpResponseBufferSize);
        char buffer[cHttpResponseBufferSize];
        int bytesRead;
        while ((bytesRead = esp_http_client_read(client, buffer, sizeof(buffer))) > 0)
        {
            response.append(buffer, bytesRead);
        }
        log_d("Begin deserialize API response:");
        DeserializationError error = deserializeJson(apiResponse, response);
        if (error)
        {
            log_w(
                "deserializeJson() failed for url: %s error: %s",
                url.c_str(),
                error.c_str());
            validData = false;
        }
        else
        {
            log_i("Data has been deserialized");
            log_d("size %d", apiResponse.size());
            validData = true;
        }
    }
    else
    {
        log_w("HTTP request failed for url: %s error: %s status: %d", url.c_str(), esp_err_to_name(clientError), httpCode);
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return validData;
}

void Network::setTimeNTP()
{
    sntp_set_sync_mode(SNTP_SYNC_MODE_IMMED);
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.nist.gov");
    esp_sntp_init();

    log_i("Waiting for NTP time sync: ");
    time_t nowSecs;
    do
    {
        // Wait for time to be set
        vTaskDelay(pdMS_TO_TICKS(1000));
        nowSecs = time(nullptr);
        log_v("%ld.. ", nowSecs);
    } while (sntp_get_sync_status() != SNTP_SYNC_STATUS_COMPLETED);

    tm timeData;
    nowSecs = time(nullptr);
    gmtime_r(&nowSecs, &timeData);
    std::array<char, 27> timeStr;
    strftime(timeStr.data(), timeStr.size(), "%a %d %b %Y, %T", &timeData);
    log_i("Current time UTC: %s", timeStr.data());
    log_d("Disabling NTP");
    esp_sntp_stop();
}

void Network::handleWifiEvent(void *handlerArg, esp_event_base_t eventBase, int32_t eventId, void *eventData)
{
    log_d("Wifi event base %s id %d", eventBase, (int)eventId);
    bool connectionFailure = false;
    switch (eventId)
    {
    case WIFI_EVENT_STA_CONNECTED:
        connectionFailure = false;
        break;
    case WIFI_EVENT_STA_DISCONNECTED:
        connectionFailure = true;
        break;
    default:
        // do nothing in all other cases
        break;
    }
    log_d("connectionActive is %s", (connectionActive) ? "true" : "false");
    log_d("connectionFailure is %s", (connectionFailure) ? "true" : "false");
    log_d("connection attempts is %d", connectionAttempts + 1);
    if (connectionActive && connectionFailure)
    {
        connectionAttempts++;
        if (connectionAttempts >= cMaxConnectionAttempts)
        {
            log_i("exceeded max connection attempts, restarting.");
            vTaskDelay(pdMS_TO_TICKS(1000)); // wait 1 second before restart
            esp_restart();
        }
        log_d("unexpected connection loss, attempting reconnection");
        esp_wifi_connect();
    }
}

void Network::handleIpEvent(void *handlerArg, esp_event_base_t eventBase, int32_t eventId, void *eventData)
{
    connectionAttempts = 0;
    log_v("connection fully established, clearing connection attempts counter");
}
