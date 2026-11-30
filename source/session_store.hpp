#pragma once
#include "models.hpp"
#include <vector>
#include <string>

namespace SessionStore {
    std::string generateId();
    std::string currentTimestamp();
    std::vector<Conversation> loadAll();
    bool save(const Conversation& conv);
    bool remove(const std::string& id);
}
