// microSD (SDMMC 1-bit, /sd) and internal flash (LittleFS, /int).
#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace storage {
enum class Where : uint8_t { Internal = 0, Sd = 1 };
struct FileInfo { std::string path, name; uint64_t size; Where where; };
void begin();
bool mountSd();
bool formatSd();   // erases the card
bool sdReady();
bool sdPresentUnreadable();  // a card answered but has no usable FAT filesystem
uint64_t total(Where w), freeBytes(Where w);
std::string root(Where w);
std::vector<FileInfo> list(const char* dir, const char* ext);  // both volumes, newest name first
bool remove(const std::string& path);
// The card driver moves data straight from internal memory many sectors at a time, but from PSRAM only one
// sector at a time. These copy through a small internal buffer. Any task.
bool writeAll(int fd, const void* data, size_t n);
bool readAt(int fd, uint64_t off, void* data, size_t n);
std::string cleanName(const std::string& s);
}
