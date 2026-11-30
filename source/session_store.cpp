#include "session_store.hpp"
#include "config.hpp"
#include <jansson.h>
#include <dirent.h>
#include <algorithm>
#include <cstdio>
#include <ctime>

namespace SessionStore {

std::string generateId() {
    std::time_t t = std::time(nullptr);
    char buf[48];
    static int counter = 0;
    std::snprintf(buf, sizeof(buf), "chat_%lld_%d", static_cast<long long>(t), ++counter);
    return buf;
}

std::string currentTimestamp() {
    std::time_t t = std::time(nullptr);
    struct tm tmBuf{};
    localtime_r(&t, &tmBuf);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%H:%M", &tmBuf);
    return buf;
}

static std::string sessionPath(const std::string& id) {
    return std::string(ConfigStore::SESSIONS_DIR) + "/" + id + ".json";
}

bool save(const Conversation& conv) {
    ConfigStore::ensureDirectories();
    json_t* root = json_object();
    json_object_set_new(root, "id", json_string(conv.id.c_str()));
    json_object_set_new(root, "title", json_string(conv.title.c_str()));
    json_object_set_new(root, "updatedAt", json_string(conv.updatedAt.c_str()));

    json_t* msgs = json_array();
    for (const auto& m : conv.messages) {
        json_t* jm = json_object();
        json_object_set_new(jm, "role", json_integer(static_cast<int>(m.role)));
        json_object_set_new(jm, "content", json_string(m.content.c_str()));
        json_object_set_new(jm, "timestamp", json_string(m.timestamp.c_str()));

        if (!m.attachments.empty()) {
            json_t* atts = json_array();
            for (const auto& a : m.attachments) {
                json_t* ja = json_object();
                json_object_set_new(ja, "path", json_string(a.path.c_str()));
                json_object_set_new(ja, "filename", json_string(a.filename.c_str()));
                json_object_set_new(ja, "mimeType", json_string(a.mimeType.c_str()));
                json_object_set_new(ja, "isImage", json_boolean(a.isImage));
                json_object_set_new(ja, "fileSize", json_integer(static_cast<json_int_t>(a.fileSize)));
                json_array_append_new(atts, ja);
            }
            json_object_set_new(jm, "attachments", atts);
        }

        if (!m.toolExecutions.empty()) {
            json_t* tools = json_array();
            for (const auto& te : m.toolExecutions) {
                json_t* jt = json_object();
                json_object_set_new(jt, "id", json_string(te.id.c_str()));
                json_object_set_new(jt, "name", json_string(te.name.c_str()));
                json_object_set_new(jt, "argumentsJson", json_string(te.argumentsJson.c_str()));
                json_object_set_new(jt, "resultText", json_string(te.resultText.c_str()));
                json_object_set_new(jt, "success", json_boolean(te.success));
                json_array_append_new(tools, jt);
            }
            json_object_set_new(jm, "toolExecutions", tools);
        }
        json_array_append_new(msgs, jm);
    }
    json_object_set_new(root, "messages", msgs);

    int res = json_dump_file(root, sessionPath(conv.id).c_str(), JSON_INDENT(2));
    json_decref(root);
    return res == 0;
}

std::vector<Conversation> loadAll() {
    ConfigStore::ensureDirectories();
    std::vector<Conversation> list;
    DIR* dir = opendir(ConfigStore::SESSIONS_DIR);
    if (!dir) return list;

    struct dirent* ent;
    while ((ent = readdir(dir)) != nullptr) {
        std::string name = ent->d_name;
        if (name.size() < 6 || name.substr(name.size() - 5) != ".json") continue;
        std::string full = std::string(ConfigStore::SESSIONS_DIR) + "/" + name;

        json_error_t err;
        json_t* root = json_load_file(full.c_str(), 0, &err);
        if (!root || !json_is_object(root)) {
            if (root) json_decref(root);
            continue;
        }

        Conversation conv;
        if (json_t* v = json_object_get(root, "id"); json_is_string(v)) conv.id = json_string_value(v);
        if (json_t* v = json_object_get(root, "title"); json_is_string(v)) conv.title = json_string_value(v);
        if (json_t* v = json_object_get(root, "updatedAt"); json_is_string(v)) conv.updatedAt = json_string_value(v);

        if (json_t* msgs = json_object_get(root, "messages"); json_is_array(msgs)) {
            size_t n = json_array_size(msgs);
            for (size_t i = 0; i < n; ++i) {
                json_t* jm = json_array_get(msgs, i);
                if (!json_is_object(jm)) continue;
                ChatMessage m;
                if (json_t* r = json_object_get(jm, "role"); json_is_integer(r))
                    m.role = static_cast<MessageRole>(json_integer_value(r));
                if (json_t* c = json_object_get(jm, "content"); json_is_string(c))
                    m.content = json_string_value(c);
                if (json_t* ts = json_object_get(jm, "timestamp"); json_is_string(ts))
                    m.timestamp = json_string_value(ts);

                if (json_t* atts = json_object_get(jm, "attachments"); json_is_array(atts)) {
                    size_t an = json_array_size(atts);
                    for (size_t j = 0; j < an; ++j) {
                        json_t* ja = json_array_get(atts, j);
                        Attachment a;
                        if (json_t* v = json_object_get(ja, "path"); json_is_string(v)) a.path = json_string_value(v);
                        if (json_t* v = json_object_get(ja, "filename"); json_is_string(v)) a.filename = json_string_value(v);
                        if (json_t* v = json_object_get(ja, "mimeType"); json_is_string(v)) a.mimeType = json_string_value(v);
                        if (json_t* v = json_object_get(ja, "isImage"); json_is_boolean(v)) a.isImage = json_boolean_value(v);
                        if (json_t* v = json_object_get(ja, "fileSize"); json_is_integer(v)) a.fileSize = static_cast<size_t>(json_integer_value(v));
                        m.attachments.push_back(std::move(a));
                    }
                }

                if (json_t* tools = json_object_get(jm, "toolExecutions"); json_is_array(tools)) {
                    size_t tn = json_array_size(tools);
                    for (size_t j = 0; j < tn; ++j) {
                        json_t* jt = json_array_get(tools, j);
                        ToolExecution te;
                        if (json_t* v = json_object_get(jt, "id"); json_is_string(v)) te.id = json_string_value(v);
                        if (json_t* v = json_object_get(jt, "name"); json_is_string(v)) te.name = json_string_value(v);
                        if (json_t* v = json_object_get(jt, "argumentsJson"); json_is_string(v)) te.argumentsJson = json_string_value(v);
                        if (json_t* v = json_object_get(jt, "resultText"); json_is_string(v)) te.resultText = json_string_value(v);
                        if (json_t* v = json_object_get(jt, "success"); json_is_boolean(v)) te.success = json_boolean_value(v);
                        m.toolExecutions.push_back(std::move(te));
                    }
                }
                conv.messages.push_back(std::move(m));
            }
        }
        json_decref(root);
        if (!conv.id.empty()) list.push_back(std::move(conv));
    }
    closedir(dir);

    std::sort(list.begin(), list.end(), [](const Conversation& a, const Conversation& b) {
        return a.id > b.id; // newest first
    });
    return list;
}

bool remove(const std::string& id) {
    return std::remove(sessionPath(id).c_str()) == 0;
}

} // namespace SessionStore
