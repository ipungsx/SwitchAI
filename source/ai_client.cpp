#include "ai_client.hpp"
#include "base64.hpp"
#include "session_store.hpp"
#include "tools.hpp"
#include <curl/curl.h>
#include <jansson.h>
#include <fstream>
#include <sstream>

static size_t curlWriteCallback(void* contents, size_t size, size_t nmemb, void* userp) {
    size_t total = size * nmemb;
    auto* str = static_cast<std::string*>(userp);
    str->append(static_cast<char*>(contents), total);
    return total;
}

AIClient::AIClient() {
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

AIClient::~AIClient() {
    if (m_thread.joinable()) {
        m_thread.join();
    }
    curl_global_cleanup();
}

void AIClient::setStatus(const std::string& s) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_status = s;
}

std::string AIClient::statusText() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_status;
}

bool AIClient::startAgentTurn(const AppConfig& cfg,
                              const std::vector<ChatMessage>& history) {
    if (m_busy.load()) return false;
    if (m_thread.joinable()) m_thread.join();

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_hasResult = false;
        m_status = std::string("Connecting to ") + providerShortName(cfg.activeProvider) + "...";
    }
    m_busy.store(true);
    m_thread = std::thread(&AIClient::workerThread, this, cfg, history);
    return true;
}

bool AIClient::pollResult(AgentRunResult& outResult) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_hasResult) return false;
    outResult = std::move(m_result);
    m_hasResult = false;
    return true;
}

std::string AIClient::httpPostJson(const std::string& url,
                                   const std::vector<std::string>& headers,
                                   const std::string& body,
                                   long& outHttpCode,
                                   std::string& outCurlErr) {
    outHttpCode = 0;
    outCurlErr.clear();
    std::string response;

    CURL* curl = curl_easy_init();
    if (!curl) {
        outCurlErr = "Failed to initialize libcurl";
        return "";
    }

    struct curl_slist* chunk = nullptr;
    chunk = curl_slist_append(chunk, "Content-Type: application/json");
    for (const auto& h : headers) {
        chunk = curl_slist_append(chunk, h.c_str());
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, chunk);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 90L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "SwitchAI-Homebrew/1.0");
    // Nintendo Switch homebrew often lacks a system CA bundle file on SD;
    // disable peer verification so HTTPS works seamlessly out of the box.
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        outCurlErr = curl_easy_strerror(res);
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &outHttpCode);
    }

    curl_slist_free_all(chunk);
    curl_easy_cleanup(curl);
    return response;
}

static std::string readAttachedTextSnippet(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return "[Could not read attached file]";
    std::string buf(12288, '\0');
    f.read(&buf[0], 12288);
    buf.resize(static_cast<size_t>(f.gcount()));
    if (f.peek() != EOF) buf += "\n... [truncated]";
    return buf;
}

AgentRunResult AIClient::runOpenAICompatible(const AppConfig& cfg,
                                             const std::vector<ChatMessage>& history) {
    AgentRunResult result;
    result.assistantMessage.role = MessageRole::Assistant;

    const auto& pcfg = cfg.current();
    if (pcfg.apiKey.empty() && cfg.activeProvider != ProviderType::Custom) {
        result.hasError = true;
        result.errorMessage = std::string("API Key for ") + providerName(cfg.activeProvider) +
                              " is not set. Press [+] or tap Settings to add your API key.";
        result.completed = true;
        return result;
    }

    json_t* messages = json_array();

    // System prompt
    {
        json_t* sys = json_object();
        json_object_set_new(sys, "role", json_string("system"));
        json_object_set_new(sys, "content", json_string(cfg.systemPrompt.c_str()));
        json_array_append_new(messages, sys);
    }

    // Build history messages (with multimodal image_url & text file attachments)
    for (const auto& m : history) {
        if (m.role == MessageRole::SystemError || m.role == MessageRole::Tool) continue;
        json_t* jm = json_object();
        json_object_set_new(jm, "role", json_string(m.role == MessageRole::User ? "user" : "assistant"));

        bool hasImages = false;
        for (const auto& a : m.attachments) {
            if (a.isImage) { hasImages = true; break; }
        }

        std::string combinedText = m.content;
        for (const auto& a : m.attachments) {
            if (!a.isImage) {
                combinedText += "\n\n[Attached File: " + a.path + "]\n```\n" +
                                readAttachedTextSnippet(a.path) + "\n```";
            }
        }

        if (hasImages && m.role == MessageRole::User) {
            json_t* contentArr = json_array();
            json_t* txtPart = json_object();
            json_object_set_new(txtPart, "type", json_string("text"));
            json_object_set_new(txtPart, "text", json_string(combinedText.empty() ? "Please analyze this image." : combinedText.c_str()));
            json_array_append_new(contentArr, txtPart);

            for (const auto& a : m.attachments) {
                if (!a.isImage) continue;
                std::string b64 = a.base64Data.empty() ? Base64::encodeFile(a.path) : a.base64Data;
                if (b64.empty()) continue;
                std::string dataUri = "data:" + a.mimeType + ";base64," + b64;
                json_t* imgUrlObj = json_object();
                json_object_set_new(imgUrlObj, "url", json_string(dataUri.c_str()));
                json_t* imgPart = json_object();
                json_object_set_new(imgPart, "type", json_string("image_url"));
                json_object_set_new(imgPart, "image_url", imgUrlObj);
                json_array_append_new(contentArr, imgPart);
            }
            json_object_set_new(jm, "content", contentArr);
        } else {
            json_object_set_new(jm, "content", json_string(combinedText.c_str()));
        }
        json_array_append_new(messages, jm);
    }

    auto trimStr = [](std::string s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) s.erase(s.begin());
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
        return s;
    };

    std::string apiKey = trimStr(pcfg.apiKey);
    std::string modelId = trimStr(pcfg.model);
    std::string endpointUrl = trimStr(pcfg.baseUrl);
    auto endsWith = [](const std::string& s, const std::string& suf) {
        return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
    };
    if (endsWith(endpointUrl, "/openai/") || endsWith(endpointUrl, "/v1/")) {
        endpointUrl += "chat/completions";
    } else if (endsWith(endpointUrl, "/openai") || endsWith(endpointUrl, "/v1")) {
        endpointUrl += "/chat/completions";
    }

    std::vector<std::string> headers;
    if (!apiKey.empty()) {
        headers.push_back("Authorization: Bearer " + apiKey);
    }
    if (cfg.activeProvider == ProviderType::Custom) {
        headers.push_back("HTTP-Referer: https://github.com/ipungsx/SwitchAI");
        headers.push_back("X-Title: SwitchAI");
    }

    // Multi-step Agent Tool Calling Loop
    for (int step = 0; step < cfg.maxToolSteps; ++step) {
        setStatus(step == 0
                      ? std::string("Thinking with ") + modelId + "..."
                      : "Agent analyzing tool results (step " + std::to_string(step + 1) + ")...");

        json_t* payload = json_object();
        json_object_set_new(payload, "model", json_string(modelId.c_str()));
        json_object_set(payload, "messages", messages);
        json_object_set_new(payload, "temperature", json_real(cfg.temperature));

        if (cfg.enableAgentTools) {
            json_object_set_new(payload, "tools", AgentTools::buildOpenAIToolsSchema(cfg.allowFileWrite));
            json_object_set_new(payload, "tool_choice", json_string("auto"));
        }

        char* dumped = json_dumps(payload, JSON_COMPACT);
        std::string bodyStr = dumped ? dumped : "{}";
        free(dumped);
        json_decref(payload);

        long httpCode = 0;
        std::string curlErr;
        std::string resp = httpPostJson(endpointUrl, headers, bodyStr, httpCode, curlErr);

        if (!curlErr.empty()) {
            result.hasError = true;
            result.errorMessage = "Network Error: " + curlErr + " (Check Nintendo Switch Wi-Fi)";
            break;
        }

        json_error_t jerr;
        json_t* root = json_loads(resp.c_str(), 0, &jerr);
        if (!root) {
            result.hasError = true;
            result.errorMessage = "HTTP " + std::to_string(httpCode) + ": Invalid JSON response.";
            break;
        }

        if (httpCode < 200 || httpCode >= 300) {
            result.hasError = true;
            std::string apiErr = "HTTP " + std::to_string(httpCode);
            json_t* errRoot = json_is_array(root) && json_array_size(root) > 0
                                  ? json_array_get(root, 0)
                                  : root;
            if (json_t* errObj = json_object_get(errRoot, "error")) {
                if (json_t* msg = json_object_get(errObj, "message"); json_is_string(msg)) {
                    apiErr += ": " + std::string(json_string_value(msg));
                }
            }
            result.errorMessage = apiErr;
            json_decref(root);
            break;
        }

        json_t* choices = json_object_get(root, "choices");
        if (!json_is_array(choices) || json_array_size(choices) == 0) {
            result.hasError = true;
            result.errorMessage = "Empty response from model.";
            json_decref(root);
            break;
        }

        json_t* msgObj = json_object_get(json_array_get(choices, 0), "message");
        json_t* contentVal = json_object_get(msgObj, "content");
        json_t* toolCalls = json_object_get(msgObj, "tool_calls");

        if (json_is_array(toolCalls) && json_array_size(toolCalls) > 0 && cfg.enableAgentTools) {
            // Append assistant message with tool_calls to conversation context
            json_array_append(messages, msgObj);

            size_t tcCount = json_array_size(toolCalls);
            for (size_t i = 0; i < tcCount; ++i) {
                json_t* tc = json_array_get(toolCalls, i);
                std::string tcId = json_is_string(json_object_get(tc, "id"))
                                       ? json_string_value(json_object_get(tc, "id"))
                                       : ("call_" + std::to_string(i));
                json_t* fn = json_object_get(tc, "function");
                std::string fnName = json_is_string(json_object_get(fn, "name"))
                                         ? json_string_value(json_object_get(fn, "name"))
                                         : "";
                std::string fnArgs = json_is_string(json_object_get(fn, "arguments"))
                                         ? json_string_value(json_object_get(fn, "arguments"))
                                         : "{}";

                setStatus("Running tool: " + fnName + "...");
                ToolExecution te = AgentTools::executeTool(tcId, fnName, fnArgs, cfg);
                result.assistantMessage.toolExecutions.push_back(te);

                json_t* toolResp = json_object();
                json_object_set_new(toolResp, "role", json_string("tool"));
                json_object_set_new(toolResp, "tool_call_id", json_string(tcId.c_str()));
                json_object_set_new(toolResp, "content", json_string(te.resultText.c_str()));
                json_array_append_new(messages, toolResp);
            }
            json_decref(root);
            continue; // Next agent reasoning step!
        }

        if (json_is_string(contentVal)) {
            result.assistantMessage.content = json_string_value(contentVal);
        } else {
            result.assistantMessage.content = "(No text response)";
        }
        result.assistantMessage.timestamp = SessionStore::currentTimestamp();
        json_decref(root);
        break;
    }

    json_decref(messages);
    result.completed = true;
    return result;
}

AgentRunResult AIClient::runAnthropic(const AppConfig& cfg,
                                      const std::vector<ChatMessage>& history) {
    AgentRunResult result;
    result.assistantMessage.role = MessageRole::Assistant;

    const auto& pcfg = cfg.current();
    if (pcfg.apiKey.empty()) {
        result.hasError = true;
        result.errorMessage = "Anthropic API Key is not set. Press [+] or tap Settings to add your API key.";
        result.completed = true;
        return result;
    }

    json_t* messages = json_array();
    for (const auto& m : history) {
        if (m.role == MessageRole::SystemError || m.role == MessageRole::Tool) continue;
        json_t* jm = json_object();
        json_object_set_new(jm, "role", json_string(m.role == MessageRole::User ? "user" : "assistant"));

        std::string combinedText = m.content;
        for (const auto& a : m.attachments) {
            if (!a.isImage) {
                combinedText += "\n\n[Attached File: " + a.path + "]\n```\n" +
                                readAttachedTextSnippet(a.path) + "\n```";
            }
        }

        bool hasImages = false;
        for (const auto& a : m.attachments) {
            if (a.isImage) { hasImages = true; break; }
        }

        if (hasImages && m.role == MessageRole::User) {
            json_t* blocks = json_array();
            for (const auto& a : m.attachments) {
                if (!a.isImage) continue;
                std::string b64 = a.base64Data.empty() ? Base64::encodeFile(a.path) : a.base64Data;
                if (b64.empty()) continue;
                json_t* src = json_object();
                json_object_set_new(src, "type", json_string("base64"));
                json_object_set_new(src, "media_type", json_string(a.mimeType.c_str()));
                json_object_set_new(src, "data", json_string(b64.c_str()));
                json_t* imgBlk = json_object();
                json_object_set_new(imgBlk, "type", json_string("image"));
                json_object_set_new(imgBlk, "source", src);
                json_array_append_new(blocks, imgBlk);
            }
            json_t* txtBlk = json_object();
            json_object_set_new(txtBlk, "type", json_string("text"));
            json_object_set_new(txtBlk, "text", json_string(combinedText.empty() ? "Please analyze this image." : combinedText.c_str()));
            json_array_append_new(blocks, txtBlk);
            json_object_set_new(jm, "content", blocks);
        } else {
            json_object_set_new(jm, "content", json_string(combinedText.c_str()));
        }
        json_array_append_new(messages, jm);
    }

    std::vector<std::string> headers = {
        "x-api-key: " + pcfg.apiKey,
        "anthropic-version: 2023-06-01"
    };

    for (int step = 0; step < cfg.maxToolSteps; ++step) {
        setStatus(step == 0
                      ? std::string("Thinking with ") + pcfg.model + "..."
                      : "Claude analyzing tool results (step " + std::to_string(step + 1) + ")...");

        json_t* payload = json_object();
        json_object_set_new(payload, "model", json_string(pcfg.model.c_str()));
        json_object_set_new(payload, "max_tokens", json_integer(2048));
        json_object_set_new(payload, "system", json_string(cfg.systemPrompt.c_str()));
        json_object_set(payload, "messages", messages);
        if (cfg.enableAgentTools) {
            json_object_set_new(payload, "tools", AgentTools::buildAnthropicToolsSchema(cfg.allowFileWrite));
        }

        char* dumped = json_dumps(payload, JSON_COMPACT);
        std::string bodyStr = dumped ? dumped : "{}";
        free(dumped);
        json_decref(payload);

        long httpCode = 0;
        std::string curlErr;
        std::string resp = httpPostJson(pcfg.baseUrl, headers, bodyStr, httpCode, curlErr);

        if (!curlErr.empty()) {
            result.hasError = true;
            result.errorMessage = "Network Error: " + curlErr;
            break;
        }

        json_error_t jerr;
        json_t* root = json_loads(resp.c_str(), 0, &jerr);
        if (!root) {
            result.hasError = true;
            result.errorMessage = "HTTP " + std::to_string(httpCode) + ": Invalid JSON response.";
            break;
        }

        if (httpCode < 200 || httpCode >= 300) {
            result.hasError = true;
            std::string apiErr = "HTTP " + std::to_string(httpCode);
            if (json_t* errObj = json_object_get(root, "error")) {
                if (json_t* msg = json_object_get(errObj, "message"); json_is_string(msg)) {
                    apiErr += ": " + std::string(json_string_value(msg));
                }
            }
            result.errorMessage = apiErr;
            json_decref(root);
            break;
        }

        json_t* contentBlocks = json_object_get(root, "content");
        std::string textOut;
        bool hasToolUse = false;
        json_t* toolResultBlocks = json_array();

        if (json_is_array(contentBlocks)) {
            size_t n = json_array_size(contentBlocks);
            for (size_t i = 0; i < n; ++i) {
                json_t* blk = json_array_get(contentBlocks, i);
                const char* btype = json_string_value(json_object_get(blk, "type"));
                if (!btype) continue;
                if (std::string(btype) == "text") {
                    const char* txt = json_string_value(json_object_get(blk, "text"));
                    if (txt) {
                        if (!textOut.empty()) textOut += "\n";
                        textOut += txt;
                    }
                } else if (std::string(btype) == "tool_use" && cfg.enableAgentTools) {
                    hasToolUse = true;
                    std::string id = json_is_string(json_object_get(blk, "id"))
                                         ? json_string_value(json_object_get(blk, "id"))
                                         : ("tu_" + std::to_string(i));
                    std::string name = json_is_string(json_object_get(blk, "name"))
                                           ? json_string_value(json_object_get(blk, "name"))
                                           : "";
                    json_t* inp = json_object_get(blk, "input");
                    char* inpDump = inp ? json_dumps(inp, JSON_COMPACT) : nullptr;
                    std::string argsJson = inpDump ? inpDump : "{}";
                    free(inpDump);

                    setStatus("Running tool: " + name + "...");
                    ToolExecution te = AgentTools::executeTool(id, name, argsJson, cfg);
                    result.assistantMessage.toolExecutions.push_back(te);

                    json_t* tr = json_object();
                    json_object_set_new(tr, "type", json_string("tool_result"));
                    json_object_set_new(tr, "tool_use_id", json_string(id.c_str()));
                    json_object_set_new(tr, "content", json_string(te.resultText.c_str()));
                    json_array_append_new(toolResultBlocks, tr);
                }
            }
        }

        if (hasToolUse) {
            json_t* asstMsg = json_object();
            json_object_set_new(asstMsg, "role", json_string("assistant"));
            json_object_set(asstMsg, "content", contentBlocks);
            json_array_append_new(messages, asstMsg);

            json_t* userToolMsg = json_object();
            json_object_set_new(userToolMsg, "role", json_string("user"));
            json_object_set_new(userToolMsg, "content", toolResultBlocks);
            json_array_append_new(messages, userToolMsg);

            json_decref(root);
            continue;
        }

        json_decref(toolResultBlocks);
        result.assistantMessage.content = textOut.empty() ? "(No text response)" : textOut;
        result.assistantMessage.timestamp = SessionStore::currentTimestamp();
        json_decref(root);
        break;
    }

    json_decref(messages);
    result.completed = true;
    return result;
}

void AIClient::workerThread(AppConfig cfg, std::vector<ChatMessage> history) {
    AgentRunResult res;
    if (cfg.activeProvider == ProviderType::Anthropic) {
        res = runAnthropic(cfg, history);
    } else {
        res = runOpenAICompatible(cfg, history);
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_result = std::move(res);
        m_hasResult = true;
        m_status.clear();
    }
    m_busy.store(false);
}
