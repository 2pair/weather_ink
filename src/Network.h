#pragma once

#include <stdint.h>

#include <ArduinoJson.h>
#include <esp_err.h>
#include <esp_event.h>

namespace environment {
  struct Network;
}

namespace network {

class Network
{
  public:
    Network(const environment::Network& networkInfo);

    ~Network();

    void shutDown();

    static bool isConnected();

    bool getApiResponse(JsonDocument& apiResponse, const std::string& url);

  private:
    bool waitForConnection(const uint8_t waitTimeSec);

    void setTimeNTP();

    static void handleWifiEvent(void* handlerArg, esp_event_base_t eventBase, int32_t eventId, void* eventData);

    static void handleIpEvent(void* handlerArg, esp_event_base_t eventBase, int32_t eventId, void* eventData);
};

}
