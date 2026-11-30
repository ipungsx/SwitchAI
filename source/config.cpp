#include "config.hpp"
#include <jansson.h>
#include <sys/stat.h>
#include <cstdio>

AppConfig::AppConfig() {
    // 0: OpenAI
    providers[0].model   = "gpt-4o";
    providers[0].baseUrl = "https://api.openai.com/v1/chat/completions";

    // 1: Anthropic Claude
    providers[1].model   = "claude-sonnet-4-20250514";
    providers[1].baseUrl = "https://api.anthropic.com/v1/messages";

    // 2: Google Gemini (OpenAI-compatible endpoint)
    providers[2].model   = "gemini-3.5-flash-lite";
    providers[2].baseUrl = "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions";

    // 3: Custom / OpenRouter / Local Ollama
    providers[3].model   = "openai/gpt-4o-mini";
    providers[3].baseUrl = "https://openrouter.ai/api/v1/chat/completions";
}

namespace ConfigStore {

void ensureDirectories() {
    mkdir("sdmc:/switch", 0777);
    mkdir(BASE_DIR, 0777);
    mkdir(SESSIONS_DIR, 0777);
}

bool load(AppConfig& cfg) {
    ensureDirectories();
    json_error_t err;
    json_t* root = json_load_file(CONFIG_PATH, 0, &err);
    if (!root) {
        // Create default config file on first launch
        save(cfg);
        return false;
    }

    if (json_t* ap = json_object_get(root, "activeProvider"); json_is_integer(ap)) {
        int idx = static_cast<int>(json_integer_value(ap));
        if (idx >= 0 && idx <= 3) cfg.activeProvider = static_cast<ProviderType>(idx);
    }

    if (json_t* sp = json_object_get(root, "systemPrompt"); json_is_string(sp)) {
        cfg.systemPrompt = json_string_value(sp);
    }
    if (json_t* et = json_object_get(root, "enableAgentTools"); json_is_boolean(et)) {
        cfg.enableAgentTools = json_boolean_value(et);
    }
    if (json_t* fw = json_object_get(root, "allowFileWrite"); json_is_boolean(fw)) {
        cfg.allowFileWrite = json_boolean_value(fw);
    }
    if (json_t* t = json_object_get(root, "temperature"); json_is_number(t)) {
        cfg.temperature = static_cast<float>(json_number_value(t));
    }

    if (json_t* provs = json_object_get(root, "providers"); json_is_array(provs)) {
        size_t n = json_array_size(provs);
        for (size_t i = 0; i < n && i < 4; ++i) {
            json_t* item = json_array_get(provs, i);
            if (!json_is_object(item)) continue;
            if (json_t* k = json_object_get(item, "apiKey"); json_is_string(k))
                cfg.providers[i].apiKey = json_string_value(k);
            if (json_t* m = json_object_get(item, "model"); json_is_string(m))
                cfg.providers[i].model = json_string_value(m);
            if (json_t* u = json_object_get(item, "baseUrl"); json_is_string(u))
                cfg.providers[i].baseUrl = json_string_value(u);
        }
    }

    json_decref(root);
    return true;
}

bool save(const AppConfig& cfg) {
    ensureDirectories();
    json_t* root = json_object();
    json_object_set_new(root, "activeProvider", json_integer(static_cast<int>(cfg.activeProvider)));
    json_object_set_new(root, "systemPrompt", json_string(cfg.systemPrompt.c_str()));
    json_object_set_new(root, "enableAgentTools", json_boolean(cfg.enableAgentTools));
    json_object_set_new(root, "allowFileWrite", json_boolean(cfg.allowFileWrite));
    json_object_set_new(root, "temperature", json_real(cfg.temperature));

    json_t* provs = json_array();
    for (int i = 0; i < 4; ++i) {
        json_t* item = json_object();
        json_object_set_new(item, "name", json_string(providerName(static_cast<ProviderType>(i))));
        json_object_set_new(item, "apiKey", json_string(cfg.providers[i].apiKey.c_str()));
        json_object_set_new(item, "model", json_string(cfg.providers[i].model.c_str()));
        json_object_set_new(item, "baseUrl", json_string(cfg.providers[i].baseUrl.c_str()));
        json_array_append_new(provs, item);
    }
    json_object_set_new(root, "providers", provs);

    int res = json_dump_file(root, CONFIG_PATH, JSON_INDENT(2));
    json_decref(root);
    return res == 0;
}

std::string maskKey(const std::string& key) {
    if (key.empty()) return "(Not set - tap to enter API key)";
    if (key.size() <= 10) return "**********";
    return key.substr(0, 6) + "••••••••" + key.substr(key.size() - 4);
}

std::vector<std::string> presetModelsFor(ProviderType p) {
    switch (p) {
        case ProviderType::OpenAI:
            return {"gpt-4o", "gpt-4o-mini", "gpt-4.1", "o3-mini"};
        case ProviderType::Anthropic:
            return {"claude-sonnet-4-20250514", "claude-3-5-sonnet-latest", "claude-3-5-haiku-latest"};
        case ProviderType::Gemini:
            return {"gemini-3.5-flash-lite", "gemini-3.8-flash", "gemini-2.5-flash-lite", "gemini-3.6-flash"};
        case ProviderType::Custom:
            return {"openai/gpt-4o-mini", "anthropic/claude-3.5-sonnet", "deepseek/deepseek-chat", "google/gemini-3.5-flash-lite"};
    }
    return {"gpt-4o"};
}

} // namespace ConfigStore
