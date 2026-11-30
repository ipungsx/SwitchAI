#pragma once
#include "config.hpp"
#include "models.hpp"
#include <jansson.h>
#include <string>
#include <vector>

struct FileEntry {
    std::string name;
    std::string fullPath;
    bool isDir = false;
    size_t size = 0;
};

struct SwitchSysInfo {
    uint32_t batteryPercent = 0;
    bool isCharging = false;
    bool wifiConnected = false;
    std::string hosVersion;
    uint64_t sdFreeBytes = 0;
    uint64_t sdTotalBytes = 0;
};

namespace AgentTools {
    // Normalize paths so "switch/SwitchAI" -> "sdmc:/switch/SwitchAI"
    std::string normalizePath(const std::string& rawPath);
    std::string formatBytes(uint64_t bytes);

    // Local filesystem browsing helpers (used by both File Browser UI & Agent)
    std::vector<FileEntry> listDirectoryEntries(const std::string& path);
    std::vector<FileEntry> findRecentScreenshots(int maxCount = 40);

    // Hardware & OS diagnostics via libnx
    SwitchSysInfo getSwitchSystemInfo();

    // JSON tool definitions for LLM APIs
    json_t* buildOpenAIToolsSchema(bool allowWrite);
    json_t* buildAnthropicToolsSchema(bool allowWrite);

    // Execute a tool requested by the AI Agent
    ToolExecution executeTool(const std::string& toolId,
                              const std::string& toolName,
                              const std::string& argsJson,
                              const AppConfig& cfg);
}
