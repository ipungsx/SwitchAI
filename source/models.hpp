#pragma once
#include <string>
#include <vector>
#include <cstdint>

enum class ProviderType {
    OpenAI = 0,
    Anthropic = 1,
    Gemini = 2,
    Custom = 3
};

inline const char* providerName(ProviderType p) {
    switch (p) {
        case ProviderType::OpenAI:    return "OpenAI";
        case ProviderType::Anthropic: return "Anthropic Claude";
        case ProviderType::Gemini:    return "Google Gemini";
        case ProviderType::Custom:    return "Custom / OpenRouter";
    }
    return "OpenAI";
}

inline const char* providerShortName(ProviderType p) {
    switch (p) {
        case ProviderType::OpenAI:    return "OpenAI";
        case ProviderType::Anthropic: return "Claude";
        case ProviderType::Gemini:    return "Gemini";
        case ProviderType::Custom:    return "Custom";
    }
    return "OpenAI";
}

struct Attachment {
    std::string path;       // e.g. sdmc:/Nintendo/Album/.../img.jpg
    std::string filename;   // basename
    std::string mimeType;   // e.g. image/jpeg, image/png, text/plain
    bool isImage = false;
    size_t fileSize = 0;
    std::string base64Data; // populated when sending image
    std::string textPreview;// populated for text files
};

struct ToolExecution {
    std::string id;
    std::string name;
    std::string argumentsJson;
    std::string resultText;
    bool success = true;
};

enum class MessageRole {
    User,
    Assistant,
    Tool,
    SystemError
};

struct ChatMessage {
    MessageRole role = MessageRole::User;
    std::string content;
    std::string timestamp;
    std::vector<Attachment> attachments;
    std::vector<ToolExecution> toolExecutions;
};

struct Conversation {
    std::string id;
    std::string title;
    std::string updatedAt;
    std::vector<ChatMessage> messages;
};
