#pragma once

#include <string>

#include <esp32-hal-log.h>

#include "SdCard.h"


class Inkplate;
namespace sdcard {
    class SdCard;
}

namespace  logger {
    // implements vprintf_like_t
    int log(const char* fmt, va_list args);

    const std::string cLogFileName = "weather_ink.log";

class Logger {
    public:
        Logger(Inkplate& display);
        ~Logger();

        // Redirects logs to the specified file on the SD card
        void setLogFile(const std::string& fileName);
        void enableLogFile(bool enabled);
        void logToFile(const char* fmt, va_list args);

        const vprintf_like_t cBaseLogger;
    private:
        sdcard::SdCard mSdCard;
        std::string mFileName;
        bool mLogToFile;
};

}