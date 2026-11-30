#pragma once
#include "models.hpp"
#include <string>
#include <vector>

struct ProviderConfig {
    std::string apiKey;
    std::string model;
    std::string baseUrl;
};

struct AppConfig {
    ProviderType activeProvider = ProviderType::OpenAI;
    ProviderConfig providers[4];

    std::string systemPrompt =
        "You are SwitchAI, a luxury native AI Agent running directly on a Nintendo Switch via Homebrew. "
        "You can inspect and manage local SD card files (sdmc:/), analyze images/screenshots, and check Switch system diagnostics using your tools. "
        "Be concise, helpful, and respond in the same language the user uses.";

    bool enableAgentTools = true;
    bool allowFileWrite = true;
    float temperature = 0.7f;
    int maxToolSteps = 6;

    AppConfig();

    ProviderConfig& current() {
        return providers[static_cast<int>(activeProvider)];
    }
    const ProviderConfig& current() const {
        return providers[static_cast<int>(activeProvider)];
    }
};

namespace ConfigStore {
    constexpr const char* BASE_DIR     = "sdmc:/switch/SwitchAI";
    constexpr const char* SESSIONS_DIR = "sdmc:/switch/SwitchAI/sessions";
    constexpr const char* CONFIG_PATH  = "sdmc:/switch/SwitchAI/config.json";

    void ensureDirectories();
    bool load(AppConfig& cfg);
    bool save(const AppConfig& cfg);
    std::string maskKey(const std::string& key);
    std::vector<std::string> presetModelsFor(ProviderType p);
}
