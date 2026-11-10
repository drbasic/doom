#pragma once
#ifdef DOOM_SD_STORAGE
#include <SD.h>
#include <SPI.h>
#else
#include <LittleFS.h>
#endif
namespace GameStorage {
inline fs::FS &fs() {
#ifdef DOOM_SD_STORAGE
    return SD;
#else
    return LittleFS;
#endif
}
inline bool begin(unsigned maxFiles) {
#ifdef DOOM_SD_STORAGE
    SPI.begin(1,17,44,14);
    return SD.begin(14,SPI,20000000,"/doom-sd",maxFiles,false);
#else
    return LittleFS.begin(false,"/littlefs",maxFiles);
#endif
}
}
