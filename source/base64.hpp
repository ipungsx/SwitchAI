#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace Base64 {
    std::string encode(const uint8_t* data, size_t len);
    std::string encodeFile(const std::string& path, size_t maxBytes = 4 * 1024 * 1024);
    std::string detectMimeType(const std::string& path);
    bool isImageFile(const std::string& path);
    bool isTextFile(const std::string& path);
}
