#pragma once

#include <vector>
#include <unordered_map>

#include <ArduinoJson.h>
#include <SdFat.h>


class Inkplate;

namespace sdcard {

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
        void closeFile(File* const file);
        void closeFile(const std::string& filePath);
        // Checks if a file exists at the given path
        bool fileExists(const std::string& filePath);
        // Writes the given c string to the specified file
        bool writeLineInFile(const std::string& filePath, const char* lineData, size_t numBytes=0);
        // Check in the given directory for a file named with the given prefix
        // Returns the name of the file if it's found.
        std::string findFileWithPrefix(const std::string& dirPath, const std::string& prefix);
        std::string findFileWithPrefix(File dir, const std::string& prefix);

        bool readJsonFile(JsonDocument& jsonDocument, const std::string& filePath);

        bool getFakeWeatherData(JsonDocument& apiResponse, const std::string& path);

        static void sleep(Inkplate& display);

        inline SdFat& getLib() {return mFileSystem;};
        
        File& getFileHandle(const std::string& filePath) {return mOpenFiles.at(filePath);};

    private:
        bool openFile(const std::string& filePath, oflag_t openFlags);

        Inkplate& mDisplay;
        bool mInitialized;
        SdFat& mFileSystem;
        std::unordered_map<std::string, File> mOpenFiles;
};

std::vector<std::string> getPathComponents(const std::string& path);

}
