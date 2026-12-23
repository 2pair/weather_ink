#pragma once

#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

#include <ArduinoJson.h>

class Inkplate;

namespace sdcard {

// The Inkplate component mounts the card's FAT volume at this VFS path, so all
// project-relative paths ("/env.json", "/icons/...") resolve against it.
class SdCard
{
    public:
        SdCard(Inkplate& display);

        ~SdCard();

        // Opens a file on the filesystem. File must exist.
        bool openFile(const std::string& filePath, bool readOnly=true);
        // Create a file on the filesystem, or open it if it exists.
        // The file position will be the end of the file in either case.
        bool openOrCreateFile(const std::string& filePath);
        // Closes the file handle for the given file
        void closeFile(FILE* const file);
        void closeFile(const std::string& filePath);
        // Checks if a file exists at the given path
        bool fileExists(const std::string& filePath);
        // Writes the given c string to the specified file
        bool writeLineInFile(const std::string& filePath, const char* lineData, size_t numBytes=0);
        // Check in the given directory for a file named with the given prefix.
        // Returns the name of the file if it's found.
        std::string findFileWithPrefix(const std::string& dirPath, const std::string& prefix);
        // Returns the names of every subdirectory of the given directory.
        std::vector<std::string> listSubdirectories(const std::string& dirPath);

        bool readJsonFile(JsonDocument& jsonDocument, const std::string& filePath);

        bool getFakeWeatherData(JsonDocument& apiResponse, const std::string& path);

        static void sleep(Inkplate& display);

        FILE* getFileHandle(const std::string& filePath) { auto it = mOpenFiles.find(filePath); return it == mOpenFiles.end() ? nullptr : it->second; };

    private:
        Inkplate& mDisplay;
        bool mInitialized;
        std::unordered_map<std::string, FILE*> mOpenFiles;
};

std::vector<std::string> getPathComponents(const std::string& path);

}
