#include "SdCard.h"

#include <dirent.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>
#include <vector>

#include <Inkplate.h>
#include <ArduinoJson.h>
#include <esp32-hal-log.h>

using namespace sdcard;

namespace {

// Project paths are relative ("/env.json"); the Inkplate component mounts the
// card's FAT volume under this VFS prefix.
std::string mountPath(Inkplate& display, const std::string& path)
{
    if (path.empty() || path[0] == '/')
    {
        return std::string(display.getMountPoint()) + path;
    }
    return std::string(display.getMountPoint()) + "/" + path;
}

} // namespace


SdCard::SdCard(Inkplate& display)
    :   mDisplay(display),
        mInitialized(false)
{
    mInitialized = (mDisplay.sdCardInit() == ESP_OK);
    if (!mInitialized)
    {
        log_e("SD Card Initialization Failure");
    }
}

SdCard::~SdCard()
{
    for (auto& filePair : mOpenFiles)
    {
        fclose(filePair.second);
    }
    mOpenFiles.clear();
    sleep(mDisplay);
}

void SdCard::sleep(Inkplate& display)
{
    display.sdCardSleep();
}

std::string SdCard::findFileWithPrefix(const std::string& dirPath, const std::string& prefix)
{
    std::string foundName;
    DIR* dir = opendir(mountPath(mDisplay, dirPath).c_str());
    if (dir == nullptr)
    {
        log_w("Could not open directory %s", dirPath.c_str());
        return foundName;
    }
    struct dirent* entry;
    while ((entry = readdir(dir)) != nullptr)
    {
        std::string entryName(entry->d_name);
        if (entryName.rfind(prefix, 0) == 0)
        {
            foundName = entryName;
            break;
        }
    }
    closedir(dir);
    if (foundName.empty())
    {
        log_d("No file exists with prefix %s in dir %s", prefix.c_str(), dirPath.c_str());
    }
    return foundName;
}

std::vector<std::string> SdCard::listSubdirectories(const std::string& dirPath)
{
    std::vector<std::string> directories;
    DIR* dir = opendir(mountPath(mDisplay, dirPath).c_str());
    if (dir == nullptr)
    {
        log_w("Could not open directory %s", dirPath.c_str());
        return directories;
    }
    struct dirent* entry;
    while ((entry = readdir(dir)) != nullptr)
    {
        std::string entryName(entry->d_name);
        if (entryName == "." || entryName == "..")
        {
            continue;
        }
        std::string entryPath = mountPath(mDisplay, dirPath) + "/" + entryName;
        struct stat entryStats;
        if (stat(entryPath.c_str(), &entryStats) == 0 && S_ISDIR(entryStats.st_mode))
        {
            directories.emplace_back(entryName);
        }
    }
    closedir(dir);
    return directories;
}
bool SdCard::fileExists(const std::string& filePath)
{
    if (!mInitialized)
    {
        log_w("Cannot read file because the SD Card could not be initialized");
        return false;
    }
    return access(mountPath(mDisplay, filePath).c_str(), F_OK) == 0;
}

bool SdCard::openFile(const std::string& filePath, bool readOnly)
{
    log_i("Opening file %s", filePath.c_str());
    if (!fileExists(filePath))
    {
        log_w("File does not exist");
        return false;
    }
    FILE*& file = mOpenFiles[filePath];
    if (file != nullptr)
    {
        return true;
    }
    file = fopen(mountPath(mDisplay, filePath).c_str(), readOnly ? "r" : "r+");
    if (file == nullptr)
    {
        log_w("File open error");
        mOpenFiles.erase(filePath);
        return false;
    }
    return true;
}

bool SdCard::openOrCreateFile(const std::string& filePath)
{
    log_i("Opening or creating file %s", filePath.c_str());
    FILE*& file = mOpenFiles[filePath];
    if (file != nullptr)
    {
        return true;
    }
    file = fopen(mountPath(mDisplay, filePath).c_str(), "a");
    if (file == nullptr)
    {
        log_w("File create error");
        mOpenFiles.erase(filePath);
        return false;
    }
    return true;
}

void SdCard::closeFile(FILE* file)
{
    for (auto& filePair : mOpenFiles)
    {
        if (filePair.second == file)
        {
            fclose(filePair.second);
            mOpenFiles.erase(filePair.first);
            return;
        }
    }
}

void SdCard::closeFile(const std::string& filePath)
{
    auto file = mOpenFiles.find(filePath);
    if (file != mOpenFiles.end())
    {
        fclose(file->second);
        mOpenFiles.erase(file);
    }
}

bool SdCard::writeLineInFile(const std::string& filePath, const char* lineData, size_t numBytes)
{
    auto file = mOpenFiles.find(filePath);
    // if file not open do nothing
    if (file == mOpenFiles.end() || file->second == nullptr)
    {
        return false;
    }
    size_t written = numBytes
        ? fwrite(lineData, 1, numBytes, file->second)
        : fwrite(lineData, 1, strlen(lineData), file->second);
    fflush(file->second);
    return written > 0;
}

bool SdCard::readJsonFile(JsonDocument& jsonDocument, const std::string& filePath)
{
    if (!fileExists(filePath))
    {
        log_w("File %s does not exist", filePath.c_str());
        return false;
    }
    FILE* file = fopen(mountPath(mDisplay, filePath).c_str(), "r");
    if (file == nullptr)
    {
        log_w("File open error");
        return false;
    }
    std::string contents;
    char buffer[256];
    size_t bytesRead;
    while ((bytesRead = fread(buffer, 1, sizeof(buffer), file)) > 0)
    {
        contents.append(buffer, bytesRead);
    }
    fclose(file);

    auto jError = deserializeJson(jsonDocument, contents);
    if (jError != DeserializationError::Ok)
    {
        log_w(
            "Failed to load %s from SD card with error: %s",
            filePath.c_str(),
            jError.c_str()
        );
        return false;
    }
    log_i("content deserialized to json object");
    return true;
}

bool SdCard::getFakeWeatherData(JsonDocument& apiResponse, const std::string& path)
{
    return readJsonFile(apiResponse, path);
}

std::vector<std::string> sdcard::getPathComponents(const std::string& path)
{
    std::vector<std::string> components;
    components.emplace_back();
    for (auto &character : path)
    {
        if (character == '/' || character == '\\')
        {
            components.emplace_back();
            continue;
        }
        components.back() += character;
    }

    // remove empty components (ie: if the path had // in it)
    auto iter = components.begin();
    while (iter != components.end())
    {
        if (iter->empty())
        {
            iter = components.erase(iter);
        }
        else
        {
            ++iter;
        }
    }
    return components;
}