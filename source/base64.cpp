#include "base64.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>

namespace Base64 {

static const char TABLE[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string encode(const uint8_t* data, size_t len) {
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t octet_a = i < len ? data[i] : 0;
        uint32_t octet_b = (i + 1) < len ? data[i + 1] : 0;
        uint32_t octet_c = (i + 2) < len ? data[i + 2] : 0;
        uint32_t triple = (octet_a << 16) | (octet_b << 8) | octet_c;

        out.push_back(TABLE[(triple >> 18) & 0x3F]);
        out.push_back(TABLE[(triple >> 12) & 0x3F]);
        out.push_back((i + 1) < len ? TABLE[(triple >> 6) & 0x3F] : '=');
        out.push_back((i + 2) < len ? TABLE[triple & 0x3F] : '=');
    }
    return out;
}

std::string encodeFile(const std::string& path, size_t maxBytes) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.is_open()) return "";
    std::streamsize sz = f.tellg();
    if (sz <= 0 || static_cast<size_t>(sz) > maxBytes) return "";
    f.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!f.read(reinterpret_cast<char*>(buf.data()), sz)) return "";
    return encode(buf.data(), buf.size());
}

static std::string lowerExt(const std::string& path) {
    auto dot = path.rfind('.');
    if (dot == std::string::npos) return "";
    std::string ext = path.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

std::string detectMimeType(const std::string& path) {
    std::string ext = lowerExt(path);
    if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
    if (ext == "png") return "image/png";
    if (ext == "webp") return "image/webp";
    if (ext == "gif") return "image/gif";
    if (ext == "bmp") return "image/bmp";
    if (ext == "json") return "application/json";
    return "text/plain";
}

bool isImageFile(const std::string& path) {
    std::string ext = lowerExt(path);
    return ext == "jpg" || ext == "jpeg" || ext == "png" ||
           ext == "webp" || ext == "gif" || ext == "bmp";
}

bool isTextFile(const std::string& path) {
    std::string ext = lowerExt(path);
    return ext == "txt" || ext == "md" || ext == "json" || ext == "ini" ||
           ext == "cfg" || ext == "conf" || ext == "log" || ext == "xml" ||
           ext == "yaml" || ext == "yml" || ext == "csv" || ext == "c" ||
           ext == "cpp" || ext == "h" || ext == "hpp" || ext == "py" ||
           ext == "js" || ext == "ts" || ext == "sh" || ext == "lua" ||
           ext == "toml" || ext == "html" || ext == "css";
}

} // namespace Base64
