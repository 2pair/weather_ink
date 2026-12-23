#include "Logger.h"

using namespace logger;


extern Logger* gpLogger;

int logger::log(const char *fmt, va_list args)
{
    // It is rather inefficient to calculate the output string for both the file
    // and stdout, but this guarantees we aren't polluting the output to stdout.
    if (gpLogger)
    {
        gpLogger->logToFile(fmt, args);
        return gpLogger->cBaseLogger(fmt, args);
    }
    return vprintf(fmt, args);
}

Logger::Logger(Inkplate& display)
    :   cBaseLogger(esp_log_set_vprintf(log)),
        mSdCard(display),
        mLogToFile(false)
{}

Logger::~Logger()
{
    esp_log_set_vprintf(cBaseLogger);
}

void Logger::setLogFile(const std::string& fileName)
{
    mFileName = fileName;
}

void Logger::enableLogFile(bool enabled)
{
    mLogToFile = enabled;
    if (mLogToFile && mFileName.empty())
    {
        log_w("File logging enabled but log file not set");
        return;
    }
    mSdCard.openFile(mFileName);
}

void Logger::logToFile(const char* fmt, va_list args)
{
    auto file = mSdCard.getFileHandle(mFileName);
    if (file == nullptr) {
        return;
    }

    size_t required_size = vsnprintf(NULL, 0, fmt, args);
    std::vector<char> strBuf(required_size + 1);
    vsnprintf(strBuf.data(), required_size + 1, fmt, args);
    strBuf.back() = '\n';
    mSdCard.writeLineInFile(mFileName, strBuf.data(), strBuf.size());
}
