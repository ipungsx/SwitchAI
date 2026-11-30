#include "tools.hpp"
#include "base64.hpp"
#include <switch.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace AgentTools {

std::string normalizePath(const std::string& rawPath) {
    if (rawPath.empty() || rawPath == "/") return "sdmc:/";
    if (rawPath.rfind("sdmc:", 0) == 0) {
        if (rawPath == "sdmc:") return "sdmc:/";
        return rawPath;
    }
    if (rawPath[0] == '/') return "sdmc:" + rawPath;
    return "sdmc:/" + rawPath;
}

std::string formatBytes(uint64_t bytes) {
    char buf[64];
    if (bytes >= (1024ULL * 1024 * 1024)) {
        std::snprintf(buf, sizeof(buf), "%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0));
    } else if (bytes >= (1024ULL * 1024)) {
        std::snprintf(buf, sizeof(buf), "%.1f MB", bytes / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", bytes / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

std::vector<FileEntry> listDirectoryEntries(const std::string& path) {
    std::vector<FileEntry> entries;
    std::string norm = normalizePath(path);
    DIR* dir = opendir(norm.c_str());
    if (!dir) return entries;

    std::string base = norm;
    if (!base.empty() && base.back() != '/') base.push_back('/');

    struct dirent* ent;
    while ((ent = readdir(dir)) != nullptr) {
        std::string name = ent->d_name;
        if (name == "." || name == "..") continue;

        FileEntry fe;
        fe.name = name;
        fe.fullPath = base + name;

        struct stat st{};
        if (stat(fe.fullPath.c_str(), &st) == 0) {
            fe.isDir = S_ISDIR(st.st_mode);
            fe.size = fe.isDir ? 0 : static_cast<size_t>(st.st_size);
        } else {
            fe.isDir = (ent->d_type == DT_DIR);
        }
        entries.push_back(std::move(fe));
    }
    closedir(dir);

    std::sort(entries.begin(), entries.end(), [](const FileEntry& a, const FileEntry& b) {
        if (a.isDir != b.isDir) return a.isDir > b.isDir;
        return a.name < b.name;
    });
    return entries;
}

static void collectScreenshotsRecursive(const std::string& dirPath,
                                        std::vector<FileEntry>& out,
                                        int depth,
                                        int maxCount) {
    if (depth > 4 || static_cast<int>(out.size()) >= maxCount) return;
    auto items = listDirectoryEntries(dirPath);
    // Reverse order so newer years/months/days come first
    for (auto it = items.rbegin(); it != items.rend(); ++it) {
        if (static_cast<int>(out.size()) >= maxCount) break;
        if (it->isDir) {
            collectScreenshotsRecursive(it->fullPath, out, depth + 1, maxCount);
        } else if (Base64::isImageFile(it->fullPath)) {
            out.push_back(*it);
        }
    }
}

std::vector<FileEntry> findRecentScreenshots(int maxCount) {
    std::vector<FileEntry> out;
    collectScreenshotsRecursive("sdmc:/Nintendo/Album", out, 0, maxCount);
    if (out.empty()) {
        // Also check emuMMC standard album paths if present
        collectScreenshotsRecursive("sdmc:/emuMMC/RAW1/Nintendo/Album", out, 0, maxCount);
    }
    return out;
}

SwitchSysInfo getSwitchSystemInfo() {
    SwitchSysInfo info;

    u32 charge = 0;
    if (R_SUCCEEDED(psmGetBatteryChargePercentage(&charge))) {
        info.batteryPercent = charge;
    }
    PsmChargerType charger = PsmChargerType_Unconnected;
    if (R_SUCCEEDED(psmGetChargerType(&charger))) {
        info.isCharging = (charger != PsmChargerType_Unconnected);
    }

    NifmInternetConnectionStatus connStatus = NifmInternetConnectionStatus_ConnectingUnknown1;
    if (R_SUCCEEDED(nifmGetInternetConnectionStatus(nullptr, nullptr, &connStatus))) {
        info.wifiConnected = (connStatus == NifmInternetConnectionStatus_Connected);
    }

    u32 ver = hosversionGet();
    char vbuf[32];
    std::snprintf(vbuf, sizeof(vbuf), "%u.%u.%u",
                  HOSVER_MAJOR(ver), HOSVER_MINOR(ver), HOSVER_MICRO(ver));
    info.hosVersion = vbuf;

    struct statvfs vfs{};
    if (statvfs("sdmc:/", &vfs) == 0) {
        info.sdFreeBytes  = static_cast<uint64_t>(vfs.f_bavail) * vfs.f_frsize;
        info.sdTotalBytes = static_cast<uint64_t>(vfs.f_blocks) * vfs.f_frsize;
    }

    return info;
}

static json_t* makeProp(const char* type, const char* desc) {
    json_t* p = json_object();
    json_object_set_new(p, "type", json_string(type));
    json_object_set_new(p, "description", json_string(desc));
    return p;
}

static json_t* makeToolParams(const std::vector<std::tuple<const char*, const char*, const char*>>& props,
                              const std::vector<const char*>& required) {
    json_t* schema = json_object();
    json_object_set_new(schema, "type", json_string("object"));
    json_t* pObj = json_object();
    for (const auto& [name, type, desc] : props) {
        json_object_set_new(pObj, name, makeProp(type, desc));
    }
    json_object_set_new(schema, "properties", pObj);
    if (!required.empty()) {
        json_t* req = json_array();
        for (const char* r : required) json_array_append_new(req, json_string(r));
        json_object_set_new(schema, "required", req);
    }
    return schema;
}

static void appendToolDef(json_t* arr, bool anthropic,
                          const char* name, const char* desc, json_t* paramsSchema) {
    if (anthropic) {
        json_t* t = json_object();
        json_object_set_new(t, "name", json_string(name));
        json_object_set_new(t, "description", json_string(desc));
        json_object_set_new(t, "input_schema", paramsSchema);
        json_array_append_new(arr, t);
    } else {
        json_t* fn = json_object();
        json_object_set_new(fn, "name", json_string(name));
        json_object_set_new(fn, "description", json_string(desc));
        json_object_set_new(fn, "parameters", paramsSchema);
        json_t* t = json_object();
        json_object_set_new(t, "type", json_string("function"));
        json_object_set_new(t, "function", fn);
        json_array_append_new(arr, t);
    }
}

static json_t* buildToolsSchemaInternal(bool anthropic, bool allowWrite) {
    json_t* arr = json_array();

    appendToolDef(arr, anthropic, "list_directory",
        "List files and subdirectories in a local Nintendo Switch SD card directory (e.g. sdmc:/ or sdmc:/switch/).",
        makeToolParams({{"path", "string", "Directory path on Switch SD card, e.g. sdmc:/"}}, {"path"}));

    appendToolDef(arr, anthropic, "read_file",
        "Read the text contents of a file on the Nintendo Switch SD card.",
        makeToolParams({
            {"path", "string", "Full file path on Switch SD card, e.g. sdmc:/atmosphere/config/system_settings.ini"},
            {"max_bytes", "integer", "Optional maximum bytes to read (default 8192, max 32768)"}
        }, {"path"}));

    appendToolDef(arr, anthropic, "search_files",
        "Search for files by filename substring recursively inside a Switch SD card directory.",
        makeToolParams({
            {"directory", "string", "Starting directory, e.g. sdmc:/switch"},
            {"query", "string", "Case-insensitive filename substring to match"}
        }, {"directory", "query"}));

    appendToolDef(arr, anthropic, "list_screenshots",
        "List recent Nintendo Switch screenshots from the Album folder (sdmc:/Nintendo/Album).",
        makeToolParams({
            {"limit", "integer", "Maximum number of screenshots to list (default 15)"}
        }, {}));

    appendToolDef(arr, anthropic, "get_system_info",
        "Get Nintendo Switch system diagnostics: Horizon OS firmware version, battery percentage, charging state, Wi-Fi status, and SD card free/total storage.",
        makeToolParams({}, {}));

    if (allowWrite) {
        appendToolDef(arr, anthropic, "write_file",
            "Create or overwrite a text file on the Nintendo Switch SD card.",
            makeToolParams({
                {"path", "string", "Full destination file path on SD card, e.g. sdmc:/switch/SwitchAI/note.txt"},
                {"content", "string", "Text content to write"}
            }, {"path", "content"}));

        appendToolDef(arr, anthropic, "delete_file",
            "Delete a file on the Nintendo Switch SD card.",
            makeToolParams({
                {"path", "string", "Full file path to delete on SD card"}
            }, {"path"}));
    }

    return arr;
}

json_t* buildOpenAIToolsSchema(bool allowWrite) {
    return buildToolsSchemaInternal(false, allowWrite);
}

json_t* buildAnthropicToolsSchema(bool allowWrite) {
    return buildToolsSchemaInternal(true, allowWrite);
}

static void searchRecursive(const std::string& dir, const std::string& lowerQuery,
                            std::vector<std::string>& matches, int depth, int maxMatches) {
    if (depth > 5 || static_cast<int>(matches.size()) >= maxMatches) return;
    auto entries = listDirectoryEntries(dir);
    for (const auto& e : entries) {
        if (static_cast<int>(matches.size()) >= maxMatches) break;
        std::string lowName = e.name;
        std::transform(lowName.begin(), lowName.end(), lowName.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lowName.find(lowerQuery) != std::string::npos) {
            matches.push_back(e.fullPath + (e.isDir ? "/" : " (" + formatBytes(e.size) + ")"));
        }
        if (e.isDir) {
            searchRecursive(e.fullPath, lowerQuery, matches, depth + 1, maxMatches);
        }
    }
}

ToolExecution executeTool(const std::string& toolId,
                          const std::string& toolName,
                          const std::string& argsJson,
                          const AppConfig& cfg) {
    ToolExecution exec;
    exec.id = toolId;
    exec.name = toolName;
    exec.argumentsJson = argsJson;
    exec.success = true;

    json_error_t jerr;
    json_t* args = json_loads(argsJson.empty() ? "{}" : argsJson.c_str(), 0, &jerr);
    if (!args || !json_is_object(args)) {
        if (args) json_decref(args);
        args = json_object();
    }

    auto getStr = [&](const char* key, const std::string& def = "") -> std::string {
        json_t* v = json_object_get(args, key);
        return json_is_string(v) ? std::string(json_string_value(v)) : def;
    };
    auto getInt = [&](const char* key, int def) -> int {
        json_t* v = json_object_get(args, key);
        return json_is_integer(v) ? static_cast<int>(json_integer_value(v)) : def;
    };

    if (toolName == "list_directory") {
        std::string path = normalizePath(getStr("path", "sdmc:/"));
        auto entries = listDirectoryEntries(path);
        std::ostringstream oss;
        oss << "Directory: " << path << " (" << entries.size() << " items)\n";
        int shown = 0;
        for (const auto& e : entries) {
            if (++shown > 80) {
                oss << "... (" << (entries.size() - 80) << " more items)\n";
                break;
            }
            oss << (e.isDir ? "[DIR]  " : "[FILE] ") << e.name;
            if (!e.isDir) oss << " (" << formatBytes(e.size) << ")";
            oss << "\n";
        }
        exec.resultText = oss.str();
    }
    else if (toolName == "read_file") {
        std::string path = normalizePath(getStr("path"));
        int maxBytes = std::clamp(getInt("max_bytes", 8192), 256, 32768);
        std::ifstream f(path, std::ios::binary);
        if (!f.is_open()) {
            exec.success = false;
            exec.resultText = "Error: Could not open file '" + path + "'.";
        } else {
            std::string buf(static_cast<size_t>(maxBytes), '\0');
            f.read(&buf[0], maxBytes);
            buf.resize(static_cast<size_t>(f.gcount()));
            if (f.peek() != EOF) {
                buf += "\n... [truncated at " + std::to_string(maxBytes) + " bytes]";
            }
            exec.resultText = buf;
        }
    }
    else if (toolName == "write_file") {
        if (!cfg.allowFileWrite) {
            exec.success = false;
            exec.resultText = "Error: File writing is disabled in SwitchAI Settings.";
        } else {
            std::string path = normalizePath(getStr("path"));
            std::string content = getStr("content");
            std::ofstream f(path, std::ios::binary | std::ios::trunc);
            if (!f.is_open()) {
                exec.success = false;
                exec.resultText = "Error: Could not write file '" + path + "'. Check that parent folder exists.";
            } else {
                f.write(content.data(), static_cast<std::streamsize>(content.size()));
                f.close();
                exec.resultText = "Successfully wrote " + formatBytes(content.size()) + " to " + path;
            }
        }
    }
    else if (toolName == "delete_file") {
        if (!cfg.allowFileWrite) {
            exec.success = false;
            exec.resultText = "Error: File deletion is disabled in SwitchAI Settings.";
        } else {
            std::string path = normalizePath(getStr("path"));
            if (std::remove(path.c_str()) == 0) {
                exec.resultText = "Deleted file: " + path;
            } else {
                exec.success = false;
                exec.resultText = "Error: Failed to delete '" + path + "'.";
            }
        }
    }
    else if (toolName == "search_files") {
        std::string dir = normalizePath(getStr("directory", "sdmc:/"));
        std::string q = getStr("query");
        std::string lowQ = q;
        std::transform(lowQ.begin(), lowQ.end(), lowQ.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::vector<std::string> matches;
        searchRecursive(dir, lowQ, matches, 0, 40);
        std::ostringstream oss;
        oss << "Search '" << q << "' in " << dir << ": " << matches.size() << " matches\n";
        for (const auto& m : matches) oss << "- " << m << "\n";
        exec.resultText = oss.str();
    }
    else if (toolName == "list_screenshots") {
        int limit = std::clamp(getInt("limit", 15), 1, 50);
        auto shots = findRecentScreenshots(limit);
        std::ostringstream oss;
        oss << "Found " << shots.size() << " recent screenshots:\n";
        for (const auto& s : shots) {
            oss << "- " << s.fullPath << " (" << formatBytes(s.size) << ")\n";
        }
        exec.resultText = oss.str();
    }
    else if (toolName == "get_system_info") {
        auto info = getSwitchSystemInfo();
        std::ostringstream oss;
        oss << "Nintendo Switch System Diagnostics:\n"
            << "- Horizon OS Version: " << info.hosVersion << "\n"
            << "- Battery: " << info.batteryPercent << "% ("
            << (info.isCharging ? "Charging" : "Discharging") << ")\n"
            << "- Wi-Fi: " << (info.wifiConnected ? "Connected" : "Disconnected") << "\n"
            << "- SD Card Free: " << formatBytes(info.sdFreeBytes)
            << " / " << formatBytes(info.sdTotalBytes) << "\n";
        exec.resultText = oss.str();
    }
    else {
        exec.success = false;
        exec.resultText = "Error: Unknown tool '" + toolName + "'.";
    }

    json_decref(args);
    return exec;
}

} // namespace AgentTools
