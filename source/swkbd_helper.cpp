#include "swkbd_helper.hpp"
#include <switch.h>
#include <vector>

namespace SwkbdHelper {

bool promptText(const std::string& header,
                const std::string& guide,
                const std::string& initialText,
                std::string& outText,
                size_t maxLen,
                bool isPassword) {
    SwkbdConfig kbd;
    Result rc = swkbdCreate(&kbd, 0);
    if (R_FAILED(rc)) return false;

    swkbdConfigMakePresetDefault(&kbd);
    if (isPassword) {
        swkbdConfigSetPasswordFlag(&kbd, true);
    }
    if (!header.empty()) {
        swkbdConfigSetHeaderText(&kbd, header.c_str());
    }
    if (!guide.empty()) {
        swkbdConfigSetGuideText(&kbd, guide.c_str());
    }
    if (!initialText.empty()) {
        swkbdConfigSetInitialText(&kbd, initialText.c_str());
    }
    swkbdConfigSetStringLenMax(&kbd, static_cast<s32>(maxLen));

    std::vector<char> buf(maxLen + 1, 0);
    rc = swkbdShow(&kbd, buf.data(), buf.size());
    swkbdClose(&kbd);

    if (R_SUCCEEDED(rc)) {
        outText = std::string(buf.data());
        return true;
    }
    return false;
}

} // namespace SwkbdHelper
