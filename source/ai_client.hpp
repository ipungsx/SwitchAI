#pragma once
#include "config.hpp"
#include "models.hpp"
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct AgentRunResult {
    bool completed = false;
    bool hasError = false;
    std::string errorMessage;
    ChatMessage assistantMessage;
};

class AIClient {
public:
    AIClient();
    ~AIClient();

    // Launch an asynchronous AI Agent request (with tool-calling loop + vision support)
    bool startAgentTurn(const AppConfig& cfg,
                        const std::vector<ChatMessage>& history);

    bool isBusy() const { return m_busy.load(); }
    std::string statusText() const;

    // Poll from main thread; returns true once when finished and moves out result
    bool pollResult(AgentRunResult& outResult);

private:
    void workerThread(AppConfig cfg, std::vector<ChatMessage> history);
    void setStatus(const std::string& s);

    std::string httpPostJson(const std::string& url,
                             const std::vector<std::string>& headers,
                             const std::string& body,
                             long& outHttpCode,
                             std::string& outCurlErr);

    AgentRunResult runOpenAICompatible(const AppConfig& cfg,
                                       const std::vector<ChatMessage>& history);
    AgentRunResult runAnthropic(const AppConfig& cfg,
                                const std::vector<ChatMessage>& history);

    std::atomic<bool> m_busy{false};
    mutable std::mutex m_mutex;
    std::string m_status;
    bool m_hasResult = false;
    AgentRunResult m_result;
    std::thread m_thread;
};
