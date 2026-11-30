#pragma once
#include <string>

namespace SwkbdHelper {
    // Opens native Nintendo Switch Software Keyboard and returns true if user confirmed input
    bool promptText(const std::string& header,
                    const std::string& guide,
                    const std::string& initialText,
                    std::string& outText,
                    size_t maxLen = 1024,
                    bool isPassword = false);
}
