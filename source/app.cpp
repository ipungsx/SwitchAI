#include "app.hpp"
#include "base64.hpp"
#include "session_store.hpp"
#include "swkbd_helper.hpp"
#include "theme.hpp"
#include <SDL_image.h>
#include <SDL_ttf.h>
#include <SDL2_gfxPrimitives.h>
#include <sys/stat.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>

static bool pointInRect(int x, int y, const SDL_Rect& r) {
    return x >= r.x && x < (r.x + r.w) && y >= r.y && y < (r.y + r.h);
}

static std::string baseNameOf(const std::string& path) {
    auto pos = path.find_last_of('/');
    return (pos == std::string::npos) ? path : path.substr(pos + 1);
}

static std::string parentDirOf(const std::string& path) {
    if (path == "sdmc:/" || path.size() <= 6) return "sdmc:/";
    std::string p = path;
    if (p.back() == '/') p.pop_back();
    auto pos = p.find_last_of('/');
    if (pos == std::string::npos || pos < 5) return "sdmc:/";
    return p.substr(0, pos + 1);
}

App::App() = default;
App::~App() { shutdown(); }

void App::setNroPath(const char* path) {
    if (path && path[0] != '\0') {
        m_nroPath = AgentTools::normalizePath(path);
    }
}

bool App::init() {
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&m_pad);
    hidInitializeTouchScreen();

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) return false;
    if (TTF_Init() != 0) return false;
    IMG_Init(IMG_INIT_JPG | IMG_INIT_PNG | IMG_INIT_WEBP);

    m_window = SDL_CreateWindow("SwitchAI",
                                SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                Theme::SCREEN_W, Theme::SCREEN_H,
                                SDL_WINDOW_SHOWN);
    if (!m_window) return false;

    m_renderer = SDL_CreateRenderer(m_window, -1,
                                    SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!m_renderer) return false;

    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);

    if (!m_ui.init(m_renderer)) return false;

    ConfigStore::load(m_config);
    m_conversations = SessionStore::loadAll();
    if (m_conversations.empty()) {
        createNewConversation();
    } else {
        m_activeConvIdx = 0;
    }

    m_sysInfo = AgentTools::getSwitchSystemInfo();
    m_lastSysInfoTick = SDL_GetTicks();

    if (m_config.current().apiKey.empty()) {
        showToast("Welcome! Press [+] or tap Settings to add your API Key.", false);
    }

    return true;
}

void App::shutdown() {
    m_ui.shutdown();
    if (m_renderer) { SDL_DestroyRenderer(m_renderer); m_renderer = nullptr; }
    if (m_window)   { SDL_DestroyWindow(m_window);     m_window = nullptr; }
    IMG_Quit();
    TTF_Quit();
    SDL_Quit();
}

Conversation& App::activeConv() {
    if (m_conversations.empty()) createNewConversation();
    if (m_activeConvIdx < 0 || m_activeConvIdx >= static_cast<int>(m_conversations.size())) {
        m_activeConvIdx = 0;
    }
    return m_conversations[m_activeConvIdx];
}

void App::showToast(const std::string& msg, bool isError) {
    m_toastMsg = msg;
    m_toastError = isError;
    m_toastUntil = SDL_GetTicks() + 4200;
}

void App::createNewConversation() {
    Conversation c;
    c.id = SessionStore::generateId();
    c.title = "New Conversation";
    c.updatedAt = SessionStore::currentTimestamp();
    m_conversations.insert(m_conversations.begin(), std::move(c));
    m_activeConvIdx = 0;
    m_chatScrollY = 0;
    m_autoScrollBottom = true;
    m_draftText.clear();
    m_pendingAttachments.clear();
}

void App::selectConversation(int index) {
    if (index < 0 || index >= static_cast<int>(m_conversations.size())) return;
    m_activeConvIdx = index;
    m_autoScrollBottom = true;
}

void App::deleteConversation(int index) {
    if (m_conversations.empty() || index < 0 || index >= static_cast<int>(m_conversations.size())) return;
    std::string id = m_conversations[index].id;
    SessionStore::remove(id);
    m_conversations.erase(m_conversations.begin() + index);
    if (m_conversations.empty()) {
        createNewConversation();
    } else if (m_activeConvIdx >= static_cast<int>(m_conversations.size())) {
        m_activeConvIdx = static_cast<int>(m_conversations.size()) - 1;
    } else if (index < m_activeConvIdx) {
        m_activeConvIdx--;
    }
    m_autoScrollBottom = true;
    showToast("Conversation deleted.");
}

void App::deleteActiveConversation() {
    deleteConversation(m_activeConvIdx);
}

void App::openPromptKeyboard() {
    if (m_ai.isBusy()) {
        showToast("Agent is currently working. Please wait...", false);
        return;
    }
    std::string out;
    if (SwkbdHelper::promptText("Ask SwitchAI Agent", "Type your prompt or command...", m_draftText, out, 1024, false)) {
        m_draftText = out;
        if (!m_draftText.empty()) {
            sendCurrentPrompt();
        }
    }
}

void App::sendCurrentPrompt(const std::string& overridePrompt) {
    if (m_ai.isBusy()) return;
    std::string text = overridePrompt.empty() ? m_draftText : overridePrompt;
    if (text.empty() && m_pendingAttachments.empty()) {
        openPromptKeyboard();
        return;
    }

    Conversation& conv = activeConv();
    ChatMessage userMsg;
    userMsg.role = MessageRole::User;
    userMsg.content = text.empty() ? "Please analyze the attached file(s)." : text;
    userMsg.timestamp = SessionStore::currentTimestamp();
    userMsg.attachments = m_pendingAttachments;

    if (conv.messages.empty()) {
        conv.title = userMsg.content.size() > 30 ? (userMsg.content.substr(0, 28) + "..") : userMsg.content;
    }
    conv.updatedAt = userMsg.timestamp;
    conv.messages.push_back(std::move(userMsg));

    m_draftText.clear();
    m_pendingAttachments.clear();
    m_autoScrollBottom = true;

    SessionStore::save(conv);
    m_ai.startAgentTurn(m_config, conv.messages);
}

void App::attachFilePath(const std::string& path) {
    if (m_pendingAttachments.size() >= 3) {
        showToast("Maximum 3 attachments per message.", true);
        return;
    }
    struct stat st{};
    size_t fsize = 0;
    if (stat(path.c_str(), &st) == 0) {
        fsize = static_cast<size_t>(st.st_size);
    }
    if (fsize > 4 * 1024 * 1024) {
        showToast("File is larger than 4 MB limit.", true);
        return;
    }

    Attachment att;
    att.path = path;
    att.filename = baseNameOf(path);
    att.mimeType = Base64::detectMimeType(path);
    att.isImage = Base64::isImageFile(path);
    att.fileSize = fsize;
    m_pendingAttachments.push_back(std::move(att));

    m_modal = ModalMode::None;
    showToast(std::string("Attached: ") + baseNameOf(path));
}

void App::openFileBrowser(BrowserTab tab) {
    m_modal = ModalMode::FileBrowser;
    m_browserTab = tab;
    m_browserSelected = 0;
    m_browserScroll = 0;
    m_browserPreviewPath.clear();
    m_browserTextPreview.clear();

    if (tab == BrowserTab::Album) {
        loadAlbumScreenshots();
    } else if (tab == BrowserTab::Homebrew) {
        loadBrowserPath("sdmc:/switch");
    } else if (tab == BrowserTab::Config) {
        loadBrowserPath("sdmc:/config");
    } else {
        loadBrowserPath("sdmc:/");
    }
}

void App::loadBrowserPath(const std::string& path) {
    m_browserPath = AgentTools::normalizePath(path);
    m_browserEntries = AgentTools::listDirectoryEntries(m_browserPath);
    m_browserSelected = 0;
    m_browserScroll = 0;
    m_browserPreviewPath.clear();
    m_browserTextPreview.clear();
}

void App::loadAlbumScreenshots() {
    m_browserPath = "Switch Album (Recent Screenshots)";
    m_browserEntries = AgentTools::findRecentScreenshots(45);
    m_browserSelected = 0;
    m_browserScroll = 0;
    m_browserPreviewPath.clear();
    m_browserTextPreview.clear();
}

void App::run() {
    while (m_running && appletMainLoop()) {
        // Periodic system status update
        Uint32 now = SDL_GetTicks();
        if (now - m_lastSysInfoTick > 3000) {
            m_sysInfo = AgentTools::getSwitchSystemInfo();
            m_lastSysInfoTick = now;
        }

        // Poll async AI Agent completion
        AgentRunResult res;
        if (m_ai.pollResult(res)) {
            Conversation& conv = activeConv();
            if (res.hasError) {
                ChatMessage errMsg;
                errMsg.role = MessageRole::SystemError;
                errMsg.content = res.errorMessage;
                errMsg.timestamp = SessionStore::currentTimestamp();
                conv.messages.push_back(std::move(errMsg));
                showToast("Agent error — see chat for details.", true);
            } else {
                conv.messages.push_back(std::move(res.assistantMessage));
            }
            conv.updatedAt = SessionStore::currentTimestamp();
            SessionStore::save(conv);
            m_autoScrollBottom = true;
        }

        handleInput();
        render();
        m_ui.clearCachesIfLarge();
    }
}

void App::handleInput() {
    padUpdate(&m_pad);
    u64 kDown = padGetButtonsDown(&m_pad);
    u64 kHeld = padGetButtons(&m_pad);

    // Touch input (tap + vertical drag scrolling)
    HidTouchScreenState touchState{};
    if (hidGetTouchScreenStates(&touchState, 1) && touchState.count > 0) {
        int tx = static_cast<int>(touchState.touches[0].x);
        int ty = static_cast<int>(touchState.touches[0].y);
        if (!m_touchActive) {
            m_touchActive = true;
            m_touchStartX = tx;
            m_touchStartY = ty;
            m_touchLastY  = ty;
            m_touchDragged = false;
            m_cursorVisible = false;
            m_dpadNavActive = false;
        } else {
            int dy = ty - m_touchLastY;
            if (std::abs(ty - m_touchStartY) > 12 || std::abs(tx - m_touchStartX) > 12) {
                m_touchDragged = true;
            }
            if (m_touchDragged && m_modal == ModalMode::None && tx > Theme::SIDEBAR_W) {
                m_chatScrollY = std::clamp(m_chatScrollY - dy, 0, m_chatMaxScroll);
                m_autoScrollBottom = (m_chatScrollY >= m_chatMaxScroll - 8);
            }
            m_touchLastY = ty;
        }
    } else if (m_touchActive) {
        if (!m_touchDragged) {
            handleTouchTap(m_touchStartX, m_touchStartY);
        }
        m_touchActive = false;
        m_touchDragged = false;
    }

    // Drain SDL events
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) m_running = false;
    }

    // Reset focus index whenever modal changes
    if (m_modal != m_lastModal) {
        m_lastModal = m_modal;
        m_focusedZoneIdx = -1;
    }

    // Left Analog Stick: Smooth Virtual Cursor / Pointer
    HidAnalogStickState lStick = padGetStickPos(&m_pad, 0);
    constexpr int STICK_DEADZONE = 4200;
    if (std::abs(lStick.x) > STICK_DEADZONE || std::abs(lStick.y) > STICK_DEADZONE) {
        float nx = (std::abs(lStick.x) > STICK_DEADZONE) ? (static_cast<float>(lStick.x) / 32767.0f) : 0.0f;
        float ny = (std::abs(lStick.y) > STICK_DEADZONE) ? (static_cast<float>(lStick.y) / 32767.0f) : 0.0f;
        m_cursorX = std::clamp(m_cursorX + nx * 12.0f, 0.0f, static_cast<float>(Theme::SCREEN_W - 1));
        m_cursorY = std::clamp(m_cursorY - ny * 12.0f, 0.0f, static_cast<float>(Theme::SCREEN_H - 1));
        m_cursorVisible = true;
        m_dpadNavActive = false;
    }

    // D-Pad: 2D Spatial Focus Navigation across all interactive UI elements
    if (kDown & HidNpadButton_Up)    moveFocusSpatial(0, -1);
    if (kDown & HidNpadButton_Down)  moveFocusSpatial(0,  1);
    if (kDown & HidNpadButton_Left)  moveFocusSpatial(-1, 0);
    if (kDown & HidNpadButton_Right) moveFocusSpatial( 1, 0);

    // Right Analog Stick: Smooth Scrolling (Chat Timeline or File Browser)
    HidAnalogStickState rStick = padGetStickPos(&m_pad, 1);
    if (std::abs(rStick.y) > 4500) {
        if (m_modal == ModalMode::None) {
            int scrollDelta = -static_cast<int>(rStick.y / 1400);
            m_chatScrollY = std::clamp(m_chatScrollY + scrollDelta, 0, m_chatMaxScroll);
            m_autoScrollBottom = (m_chatScrollY >= m_chatMaxScroll - 8);
        } else if (m_modal == ModalMode::FileBrowser && !m_browserEntries.empty()) {
            static Uint32 lastFileScroll = 0;
            Uint32 now = SDL_GetTicks();
            if (now - lastFileScroll > 95) {
                lastFileScroll = now;
                if (rStick.y < -4500) {
                    m_browserSelected = std::min(static_cast<int>(m_browserEntries.size()) - 1, m_browserSelected + 1);
                    if (m_browserSelected - m_browserScroll >= 11) m_browserScroll = m_browserSelected - 10;
                } else if (rStick.y > 4500) {
                    m_browserSelected = std::max(0, m_browserSelected - 1);
                    if (m_browserSelected < m_browserScroll) m_browserScroll = m_browserSelected;
                }
            }
        }
    }

    // Button A: Click under Cursor or activate D-Pad Focused Element first
    if (kDown & HidNpadButton_A) {
        if (m_cursorVisible) {
            handleTouchTap(static_cast<int>(m_cursorX), static_cast<int>(m_cursorY));
            return;
        }
        if (m_dpadNavActive && m_focusedZoneIdx >= 0 &&
            m_focusedZoneIdx < static_cast<int>(m_hitZones.size())) {
            const auto zone = m_hitZones[m_focusedZoneIdx];
            handleAction(zone.action, zone.param);
            return;
        }
    }

    // Modal-specific controller shortcuts
    if (m_modal == ModalMode::FileBrowser) {
        if (kDown & HidNpadButton_B) {
            if (m_browserTab != BrowserTab::Album && m_browserPath != "sdmc:/") {
                loadBrowserPath(parentDirOf(m_browserPath));
            } else {
                m_modal = ModalMode::None;
            }
            return;
        }
        if (kDown & HidNpadButton_L) {
            int t = (static_cast<int>(m_browserTab) + 3) % 4;
            openFileBrowser(static_cast<BrowserTab>(t));
            return;
        }
        if (kDown & HidNpadButton_R) {
            int t = (static_cast<int>(m_browserTab) + 1) % 4;
            openFileBrowser(static_cast<BrowserTab>(t));
            return;
        }
        if ((kDown & HidNpadButton_A) && !m_browserEntries.empty()) {
            const auto& ent = m_browserEntries[m_browserSelected];
            if (ent.isDir) {
                loadBrowserPath(ent.fullPath);
            } else {
                attachFilePath(ent.fullPath);
            }
        }
        return;
    }

    if (m_modal == ModalMode::Settings) {
        if (kDown & HidNpadButton_B || kDown & HidNpadButton_Plus) {
            ConfigStore::save(m_config);
            m_modal = ModalMode::None;
            showToast("Settings saved to SD card.");
            return;
        }
        if (kDown & HidNpadButton_L) {
            int p = (static_cast<int>(m_config.activeProvider) + 3) % 4;
            m_config.activeProvider = static_cast<ProviderType>(p);
        }
        if (kDown & HidNpadButton_R) {
            int p = (static_cast<int>(m_config.activeProvider) + 1) % 4;
            m_config.activeProvider = static_cast<ProviderType>(p);
        }
        if (kDown & HidNpadButton_A) {
            handleAction("settings_row", m_settingsFocusRow);
        }
        return;
    }

    if (m_modal == ModalMode::About) {
        if (kDown & HidNpadButton_B || kDown & HidNpadButton_A) {
            m_modal = ModalMode::None;
        }
        return;
    }

    if (m_modal == ModalMode::Update) {
        if (kDown & HidNpadButton_B) {
            auto ui = m_updater.getInfo();
            if (ui.state != UpdateState::Downloading) {
                m_modal = ModalMode::None;
            }
            return;
        }
        if (kDown & HidNpadButton_X) {
            m_updater.checkForUpdates();
            return;
        }
        if (kDown & HidNpadButton_A) {
            auto ui = m_updater.getInfo();
            if (ui.state == UpdateState::UpdateAvailable) {
                m_updater.downloadAndInstall(m_nroPath);
            } else if (ui.state != UpdateState::Checking && ui.state != UpdateState::Downloading) {
                m_updater.checkForUpdates();
            }
        }
        return;
    }

    // Main screen controller shortcuts
    if (kDown & HidNpadButton_Plus) {
        m_modal = ModalMode::Settings;
        return;
    }
    if (kDown & HidNpadButton_Minus) {
        createNewConversation();
        showToast("Started a fresh conversation.");
        return;
    }
    if (kDown & HidNpadButton_X) {
        openPromptKeyboard();
        return;
    }
    if (kDown & HidNpadButton_Y) {
        openFileBrowser(BrowserTab::Album);
        return;
    }
    if (kDown & HidNpadButton_A) {
        if (!m_draftText.empty() || !m_pendingAttachments.empty()) {
            sendCurrentPrompt();
        } else {
            openPromptKeyboard();
        }
        return;
    }
    if (kDown & HidNpadButton_ZL) {
        deleteActiveConversation();
        return;
    }
    if (kDown & HidNpadButton_L) {
        if (m_activeConvIdx > 0) selectConversation(m_activeConvIdx - 1);
    }
    if (kDown & HidNpadButton_R) {
        if (m_activeConvIdx + 1 < static_cast<int>(m_conversations.size()))
            selectConversation(m_activeConvIdx + 1);
    }
}

void App::moveFocusSpatial(int dirX, int dirY) {
    if (m_hitZones.empty()) {
        m_focusedZoneIdx = -1;
        return;
    }
    m_dpadNavActive = true;
    m_cursorVisible = false;

    if (m_focusedZoneIdx < 0 || m_focusedZoneIdx >= static_cast<int>(m_hitZones.size())) {
        m_focusedZoneIdx = 0;
    } else {
        const auto& cur = m_hitZones[m_focusedZoneIdx].rect;
        float cx = cur.x + cur.w * 0.5f;
        float cy = cur.y + cur.h * 0.5f;

        int bestIdx = -1;
        float bestScore = 1e9f;

        for (int i = 0; i < static_cast<int>(m_hitZones.size()); ++i) {
            if (i == m_focusedZoneIdx) continue;
            const auto& cand = m_hitZones[i].rect;
            float nx = cand.x + cand.w * 0.5f;
            float ny = cand.y + cand.h * 0.5f;
            float dx = nx - cx;
            float dy = ny - cy;

            float primary = dx * dirX + dy * dirY;
            if (primary <= 4.0f) continue;

            float perp = std::abs(dx * dirY - dy * dirX);
            float score = primary + perp * 2.4f;
            if (score < bestScore) {
                bestScore = score;
                bestIdx = i;
            }
        }

        if (bestIdx >= 0) {
            m_focusedZoneIdx = bestIdx;
        }
    }

    // Keep list selection synced when navigating modals with D-Pad
    if (m_focusedZoneIdx >= 0 && m_focusedZoneIdx < static_cast<int>(m_hitZones.size())) {
        const auto& z = m_hitZones[m_focusedZoneIdx];
        if (z.action == "browser_select") {
            m_browserSelected = z.param;
        } else if (z.action == "settings_row") {
            m_settingsFocusRow = z.param;
        }
    }
}

void App::handleTouchTap(int tx, int ty) {
    // Check in reverse order so top-most elements win
    for (auto it = m_hitZones.rbegin(); it != m_hitZones.rend(); ++it) {
        if (pointInRect(tx, ty, it->rect)) {
            handleAction(it->action, it->param);
            return;
        }
    }
}

void App::handleAction(const std::string& action, int param) {
    if (action == "new_chat") {
        createNewConversation();
        showToast("Started new conversation.");
    } else if (action == "select_conv") {
        selectConversation(param);
    } else if (action == "delete_conv") {
        deleteConversation(param);
    } else if (action == "delete_active_conv") {
        deleteActiveConversation();
    } else if (action == "exit_app") {
        ConfigStore::save(m_config);
        m_running = false;
    } else if (action == "open_files") {
        openFileBrowser(BrowserTab::SDRoot);
    } else if (action == "open_album") {
        openFileBrowser(BrowserTab::Album);
    } else if (action == "open_settings") {
        m_modal = ModalMode::Settings;
    } else if (action == "open_about") {
        m_modal = ModalMode::About;
    } else if (action == "open_update") {
        m_modal = ModalMode::Update;
        auto ui = m_updater.getInfo();
        if (ui.state == UpdateState::Idle || ui.state == UpdateState::Error) {
            m_updater.checkForUpdates();
        }
    } else if (action == "update_check") {
        m_updater.checkForUpdates();
    } else if (action == "update_install") {
        m_updater.downloadAndInstall(m_nroPath);
    } else if (action == "close_modal") {
        if (m_modal == ModalMode::Settings) ConfigStore::save(m_config);
        m_modal = ModalMode::None;
    } else if (action == "type_prompt") {
        openPromptKeyboard();
    } else if (action == "send_prompt") {
        sendCurrentPrompt();
    } else if (action == "remove_att") {
        if (param >= 0 && param < static_cast<int>(m_pendingAttachments.size())) {
            m_pendingAttachments.erase(m_pendingAttachments.begin() + param);
        }
    } else if (action == "starter_card") {
        if (param == 0) {
            sendCurrentPrompt("Inspect the top-level folders on my Switch SD card (sdmc:/) and summarize what homebrew or CFW files I have.");
        } else if (param == 1) {
            sendCurrentPrompt("Check my Nintendo Switch system diagnostics (firmware, battery, Wi-Fi, SD storage) and present a clean summary.");
        } else if (param == 2) {
            openFileBrowser(BrowserTab::Album);
        } else if (param == 3) {
            sendCurrentPrompt("Create a neat diagnostic summary note at sdmc:/switch/SwitchAI/diagnostics.txt using my Switch system info.");
        }
    } else if (action == "browser_tab") {
        openFileBrowser(static_cast<BrowserTab>(param));
    } else if (action == "browser_up") {
        if (m_browserTab != BrowserTab::Album && m_browserPath != "sdmc:/") {
            loadBrowserPath(parentDirOf(m_browserPath));
        }
    } else if (action == "browser_select") {
        if (param >= 0 && param < static_cast<int>(m_browserEntries.size())) {
            if (m_browserSelected == param && m_browserEntries[param].isDir) {
                loadBrowserPath(m_browserEntries[param].fullPath);
            } else {
                m_browserSelected = param;
            }
        }
    } else if (action == "browser_attach") {
        if (m_browserSelected >= 0 && m_browserSelected < static_cast<int>(m_browserEntries.size())) {
            const auto& e = m_browserEntries[m_browserSelected];
            if (e.isDir) loadBrowserPath(e.fullPath);
            else attachFilePath(e.fullPath);
        }
    } else if (action == "settings_provider") {
        if (param >= 0 && param <= 3) {
            m_config.activeProvider = static_cast<ProviderType>(param);
            ConfigStore::save(m_config);
        }
    } else if (action == "settings_preset_model") {
        auto presets = ConfigStore::presetModelsFor(m_config.activeProvider);
        if (param >= 0 && param < static_cast<int>(presets.size())) {
            m_config.current().model = presets[param];
            ConfigStore::save(m_config);
        }
    } else if (action == "settings_row") {
        m_settingsFocusRow = param;
        std::string out;
        if (param == 0) {
            if (SwkbdHelper::promptText(std::string(providerName(m_config.activeProvider)) + " API Key",
                                        "Enter your API key...", m_config.current().apiKey, out, 256, false)) {
                m_config.current().apiKey = out;
                ConfigStore::save(m_config);
            }
        } else if (param == 1) {
            if (SwkbdHelper::promptText("Model ID", "e.g. gpt-4o, claude-sonnet-4-20250514, gemini-2.5-flash",
                                        m_config.current().model, out, 128, false)) {
                if (!out.empty()) {
                    m_config.current().model = out;
                    ConfigStore::save(m_config);
                }
            }
        } else if (param == 2) {
            if (SwkbdHelper::promptText("API Endpoint Base URL", "https://...",
                                        m_config.current().baseUrl, out, 256, false)) {
                if (!out.empty()) {
                    m_config.current().baseUrl = out;
                    ConfigStore::save(m_config);
                }
            }
        } else if (param == 3) {
            if (SwkbdHelper::promptText("Agent System Prompt", "Define agent personality & instructions...",
                                        m_config.systemPrompt, out, 512, false)) {
                if (!out.empty()) {
                    m_config.systemPrompt = out;
                    ConfigStore::save(m_config);
                }
            }
        } else if (param == 4) {
            m_config.enableAgentTools = !m_config.enableAgentTools;
            ConfigStore::save(m_config);
        } else if (param == 5) {
            m_config.allowFileWrite = !m_config.allowFileWrite;
            ConfigStore::save(m_config);
        }
    } else if (action == "settings_save") {
        ConfigStore::save(m_config);
        m_modal = ModalMode::None;
        showToast("Configuration saved.");
    }
}

void App::render() {
    m_hitZones.clear();

    // Warm Alabaster / Cream vertical gradient backdrop for main workspace
    m_ui.fillGradientV(Theme::SIDEBAR_W, 0, Theme::SCREEN_W - Theme::SIDEBAR_W, Theme::SCREEN_H,
                       Theme::BG_CREAM_TOP, Theme::BG_CREAM_BOT);

    renderSidebar();
    renderHeader();
    renderChatArea();
    renderComposer();

    if (m_modal == ModalMode::FileBrowser) {
        renderFileBrowserModal();
    } else if (m_modal == ModalMode::Settings) {
        renderSettingsModal();
    } else if (m_modal == ModalMode::About) {
        renderAboutModal();
    } else if (m_modal == ModalMode::Update) {
        renderUpdateModal();
    }

    renderFooterHints();
    renderFocusAndCursor();
    renderToast();

    SDL_RenderPresent(m_renderer);
}

void App::renderSidebar() {
    const int sw = Theme::SIDEBAR_W;
    const int sh = Theme::SCREEN_H - Theme::FOOTER_HINT_H;

    // Deep Roasted Espresso gradient
    m_ui.fillGradientV(0, 0, sw, sh, Theme::SIDEBAR_TOP, Theme::SIDEBAR_BOT);

    // Subtle Champagne Gold vertical hairline divider
    SDL_SetRenderDrawColor(m_renderer, Theme::ACCENT_GOLD.r, Theme::ACCENT_GOLD.g, Theme::ACCENT_GOLD.b, 90);
    SDL_RenderDrawLine(m_renderer, sw - 1, 0, sw - 1, sh);

    // Luxury Brand Header
    m_ui.drawGoldEmblem(42, 42, 20);
    m_ui.drawText(FontRole::BrandSerif, "SwitchAI", 72, 20, Theme::TEXT_CREAM);
    m_ui.drawText(FontRole::Caption, "NATIVE AGENT STUDIO", 74, 51, Theme::ACCENT_CHAMPAGNE);

    m_ui.drawDivider(20, 76, sw - 40, Theme::SIDEBAR_BORDER);

    // "+ New Conversation" luxury champagne-gold button
    SDL_Rect newBtn = {20, 92, sw - 40, 42};
    m_ui.drawPill(newBtn.x, newBtn.y, newBtn.w, newBtn.h, Theme::ACCENT_CARAMEL, Theme::ACCENT_GOLD, false);
    m_ui.drawTextCentered(FontRole::BodyBold, "+ New Conversation", newBtn, Theme::TEXT_CREAM);
    if (m_modal == ModalMode::None) m_hitZones.push_back({newBtn, "new_chat", 0});

    // Recent Conversations label
    m_ui.drawText(FontRole::Caption, "RECENT SESSIONS", 22, 150, Theme::TEXT_CREAM_DIM);

    int listY = 172;
    int maxVisible = 6;
    for (int i = 0; i < static_cast<int>(m_conversations.size()) && i < maxVisible; ++i) {
        bool active = (i == m_activeConvIdx);
        SDL_Rect itemR = {16, listY, sw - 32, 46};
        m_ui.drawRoundedBox(itemR.x, itemR.y, itemR.w, itemR.h, 10,
                            active ? Theme::SIDEBAR_ACTIVE : Theme::SIDEBAR_ITEM);
        if (active) {
            m_ui.drawRoundedBorder(itemR.x, itemR.y, itemR.w, itemR.h, 10, Theme::ACCENT_GOLD, 1);
            // Solid champagne gold active indicator bar
            SDL_Rect bar = {itemR.x + 3, itemR.y + 9, 4, itemR.h - 18};
            SDL_SetRenderDrawColor(m_renderer, Theme::ACCENT_CHAMPAGNE.r, Theme::ACCENT_CHAMPAGNE.g, Theme::ACCENT_CHAMPAGNE.b, 255);
            SDL_RenderFillRect(m_renderer, &bar);
        }
        m_ui.drawTextEllipsis(active ? FontRole::SmallBold : FontRole::Small,
                              m_conversations[i].title,
                              itemR.x + 14, itemR.y + 7, itemR.w - 50,
                              active ? Theme::TEXT_CREAM : Theme::TEXT_CREAM_DIM);
        std::string sub = std::to_string(m_conversations[i].messages.size()) + " msgs  •  " + m_conversations[i].updatedAt;
        m_ui.drawText(FontRole::Caption, sub, itemR.x + 14, itemR.y + 27, Theme::TEXT_MUTED);

        // Per-session delete button [x]
        SDL_Rect delBtn = {itemR.x + itemR.w - 30, itemR.y + 11, 22, 24};
        m_ui.drawRoundedBox(delBtn.x, delBtn.y, delBtn.w, delBtn.h, 6, Theme::SIDEBAR_BOT);
        m_ui.drawTextCentered(FontRole::Caption, "x", delBtn, Theme::TEXT_CREAM_DIM);

        if (m_modal == ModalMode::None) {
            m_hitZones.push_back({itemR, "select_conv", i});
            m_hitZones.push_back({delBtn, "delete_conv", i});
        }
        listY += 52;
    }

    // Bottom Espresso Dock
    int dockY = sh - 196;
    m_ui.drawDivider(20, dockY, sw - 40, Theme::SIDEBAR_BORDER);

    // Active Provider & Model card
    SDL_Rect provCard = {18, dockY + 10, sw - 36, 46};
    m_ui.drawRoundedBox(provCard.x, provCard.y, provCard.w, provCard.h, 10, Theme::SIDEBAR_ITEM);
    m_ui.drawRoundedBorder(provCard.x, provCard.y, provCard.w, provCard.h, 10, Theme::SIDEBAR_BORDER, 1);
    bool hasKey = !m_config.current().apiKey.empty();
    filledCircleRGBA(m_renderer, provCard.x + 16, provCard.y + 16, 4,
                     hasKey ? Theme::STATUS_ONLINE.r : Theme::STATUS_WARN.r,
                     hasKey ? Theme::STATUS_ONLINE.g : Theme::STATUS_WARN.g,
                     hasKey ? Theme::STATUS_ONLINE.b : Theme::STATUS_WARN.b, 255);
    m_ui.drawText(FontRole::SmallBold, providerShortName(m_config.activeProvider), provCard.x + 28, provCard.y + 7, Theme::ACCENT_CHAMPAGNE);
    m_ui.drawTextEllipsis(FontRole::Caption, m_config.current().model, provCard.x + 14, provCard.y + 27, provCard.w - 24, Theme::TEXT_CREAM_DIM);
    if (m_modal == ModalMode::None) m_hitZones.push_back({provCard, "open_settings", 0});

    // Quick Action Row 1: SD Files & Settings
    int btnW = (sw - 44) / 2;
    SDL_Rect filesBtn = {18, dockY + 64, btnW, 34};
    SDL_Rect settBtn  = {filesBtn.x + btnW + 8, dockY + 64, btnW, 34};
    m_ui.drawRoundedBox(filesBtn.x, filesBtn.y, filesBtn.w, filesBtn.h, 8, Theme::SIDEBAR_ITEM);
    m_ui.drawRoundedBorder(filesBtn.x, filesBtn.y, filesBtn.w, filesBtn.h, 8, Theme::SIDEBAR_BORDER, 1);
    m_ui.drawTextCentered(FontRole::SmallBold, "SD Files", filesBtn, Theme::TEXT_CREAM);

    m_ui.drawRoundedBox(settBtn.x, settBtn.y, settBtn.w, settBtn.h, 8, Theme::SIDEBAR_ITEM);
    m_ui.drawRoundedBorder(settBtn.x, settBtn.y, settBtn.w, settBtn.h, 8, Theme::ACCENT_GOLD, 1);
    m_ui.drawTextCentered(FontRole::SmallBold, "Settings", settBtn, Theme::ACCENT_CHAMPAGNE);

    // Quick Action Row 2: Update & About
    SDL_Rect updBtn = {18, dockY + 106, btnW, 34};
    SDL_Rect abtBtn = {updBtn.x + btnW + 8, dockY + 106, btnW, 34};
    auto updInfo = m_updater.getInfo();
    bool hasUpd = (updInfo.state == UpdateState::UpdateAvailable);
    m_ui.drawRoundedBox(updBtn.x, updBtn.y, updBtn.w, updBtn.h, 8, Theme::SIDEBAR_ITEM);
    m_ui.drawRoundedBorder(updBtn.x, updBtn.y, updBtn.w, updBtn.h, 8,
                           hasUpd ? Theme::ACCENT_CHAMPAGNE : Theme::SIDEBAR_BORDER, 1);
    m_ui.drawTextCentered(FontRole::SmallBold, "Update", updBtn, hasUpd ? Theme::ACCENT_CHAMPAGNE : Theme::TEXT_CREAM);
    if (hasUpd) {
        filledCircleRGBA(m_renderer, updBtn.x + updBtn.w - 14, updBtn.y + 10, 4,
                         Theme::STATUS_ONLINE.r, Theme::STATUS_ONLINE.g, Theme::STATUS_ONLINE.b, 255);
    }

    m_ui.drawRoundedBox(abtBtn.x, abtBtn.y, abtBtn.w, abtBtn.h, 8, Theme::SIDEBAR_ITEM);
    m_ui.drawRoundedBorder(abtBtn.x, abtBtn.y, abtBtn.w, abtBtn.h, 8, Theme::SIDEBAR_BORDER, 1);
    m_ui.drawTextCentered(FontRole::SmallBold, "About", abtBtn, Theme::TEXT_CREAM_DIM);

    if (m_modal == ModalMode::None) {
        m_hitZones.push_back({filesBtn, "open_files", 0});
        m_hitZones.push_back({settBtn, "open_settings", 0});
        m_hitZones.push_back({updBtn, "open_update", 0});
        m_hitZones.push_back({abtBtn, "open_about", 0});
    }

    // Hardware telemetry strip (Wi-Fi + Battery)
    char sysStr[96];
    std::snprintf(sysStr, sizeof(sysStr), "HOS %s  •  Bat %u%%%s  •  %s",
                  m_sysInfo.hosVersion.c_str(),
                  m_sysInfo.batteryPercent,
                  m_sysInfo.isCharging ? "+" : "",
                  m_sysInfo.wifiConnected ? "Wi-Fi" : "Offline");
    m_ui.drawText(FontRole::Caption, sysStr, 20, dockY + 154, Theme::TEXT_CREAM_DIM);
}

void App::renderHeader() {
    const int hx = Theme::SIDEBAR_W;
    const int hw = Theme::SCREEN_W - hx;

    // Ivory header surface with warm bottom border
    SDL_Rect hdr = {hx, 0, hw, Theme::HEADER_H};
    SDL_SetRenderDrawColor(m_renderer, Theme::SURFACE_IVORY.r, Theme::SURFACE_IVORY.g, Theme::SURFACE_IVORY.b, 245);
    SDL_RenderFillRect(m_renderer, &hdr);
    m_ui.drawDivider(hx, Theme::HEADER_H - 1, hw, Theme::BORDER_WARM);

    // Conversation Title
    m_ui.drawTextEllipsis(FontRole::HeadingSerif, activeConv().title, hx + 28, 19, 360, Theme::TEXT_DARK);

    // Agent Tools Badge
    SDL_Rect badgeR = {hx + hw - 476, 17, 128, 30};
    m_ui.drawPill(badgeR.x, badgeR.y, badgeR.w, badgeR.h,
                  m_config.enableAgentTools ? Theme::SURFACE_LATTE : Theme::SURFACE_SAND,
                  m_config.enableAgentTools ? Theme::ACCENT_GOLD : Theme::BORDER_WARM);
    m_ui.drawTextCentered(FontRole::Caption,
                          m_config.enableAgentTools ? "AGENT TOOLS ON" : "CHAT ONLY",
                          badgeR,
                          m_config.enableAgentTools ? Theme::ACCENT_MOCHA : Theme::TEXT_MUTED);
    if (m_modal == ModalMode::None) m_hitZones.push_back({badgeR, "open_settings", 0});

    // Attach Photo/File Pill
    SDL_Rect attBtn = {hx + hw - 338, 15, 92, 34};
    m_ui.drawPill(attBtn.x, attBtn.y, attBtn.w, attBtn.h, Theme::SURFACE_LATTE, Theme::BORDER_WARM);
    m_ui.drawTextCentered(FontRole::SmallBold, "+ Photo", attBtn, Theme::TEXT_DARK);
    if (m_modal == ModalMode::None) m_hitZones.push_back({attBtn, "open_album", 0});

    // Settings / API Pill
    SDL_Rect cfgBtn = {hx + hw - 236, 15, 64, 34};
    m_ui.drawPill(cfgBtn.x, cfgBtn.y, cfgBtn.w, cfgBtn.h, Theme::ACCENT_CARAMEL, Theme::ACCENT_GOLD);
    m_ui.drawTextCentered(FontRole::SmallBold, "API", cfgBtn, Theme::TEXT_CREAM);
    if (m_modal == ModalMode::None) m_hitZones.push_back({cfgBtn, "open_settings", 0});

    // Delete Active Conversation Pill
    SDL_Rect delBtn = {hx + hw - 162, 15, 72, 34};
    m_ui.drawPill(delBtn.x, delBtn.y, delBtn.w, delBtn.h, Theme::SURFACE_LATTE, Theme::BORDER_WARM);
    m_ui.drawTextCentered(FontRole::SmallBold, "Delete", delBtn, Theme::STATUS_ERROR);
    if (m_modal == ModalMode::None) m_hitZones.push_back({delBtn, "delete_active_conv", 0});

    // Exit App Pill
    SDL_Rect exitBtn = {hx + hw - 80, 15, 62, 34};
    m_ui.drawPill(exitBtn.x, exitBtn.y, exitBtn.w, exitBtn.h, Theme::STATUS_ERROR, Theme::ACCENT_GOLD);
    m_ui.drawTextCentered(FontRole::SmallBold, "Exit", exitBtn, Theme::TEXT_CREAM);
    if (m_modal == ModalMode::None) m_hitZones.push_back({exitBtn, "exit_app", 0});
}

void App::renderWelcomeState(int areaX, int areaY, int areaW, int areaH) {
    int cx = areaX + areaW / 2;
    int topY = areaY + 42;

    m_ui.drawGoldEmblem(cx, topY + 26, 28);
    m_ui.drawTextCentered(FontRole::BrandSerif, "SwitchAI Agent Studio",
                          {areaX, topY + 68, areaW, 34}, Theme::TEXT_DARK);
    m_ui.drawTextCentered(FontRole::Body,
                          "Native Nintendo Switch AI Agent  •  SD Card Access  •  Vision & Multi-Model",
                          {areaX, topY + 106, areaW, 24}, Theme::TEXT_MEDIUM);

    // 4 Luxury Starter Cards (2x2 grid)
    const char* titles[4] = {
        "Inspect Switch SD Card",
        "System Diagnostics",
        "Analyze Screenshot (Vision)",
        "Create Diagnostic Note"
    };
    const char* descs[4] = {
        "Scan sdmc:/ folders and summarize installed homebrew & CFW configs.",
        "Read Horizon OS version, battery health, Wi-Fi & SD card free space.",
        "Pick a photo from Switch Album and upload it for AI visual analysis.",
        "Have the Agent write a formatted report directly onto your SD card."
    };
    const char* tags[4] = {"SD TOOL", "HARDWARE", "VISION", "WRITE FILE"};

    int cardW = 420;
    int cardH = 108;
    int gapX = 24;
    int gapY = 20;
    int gridX = cx - cardW - gapX / 2;
    int gridY = topY + 158;

    for (int i = 0; i < 4; ++i) {
        int col = i % 2;
        int row = i / 2;
        int x = gridX + col * (cardW + gapX);
        int y = gridY + row * (cardH + gapY);

        m_ui.drawShadowCard(x, y, cardW, cardH, 14, Theme::SURFACE_IVORY, Theme::BORDER_WARM, false);
        // Gold top accent pill
        m_ui.drawPill(x + 18, y + 14, 92, 22, Theme::SURFACE_LATTE, Theme::ACCENT_GOLD);
        m_ui.drawTextCentered(FontRole::Caption, tags[i], {x + 18, y + 14, 92, 22}, Theme::ACCENT_MOCHA);

        m_ui.drawText(FontRole::BodyBold, titles[i], x + 18, y + 44, Theme::TEXT_DARK);
        m_ui.drawTextWrapped(FontRole::Small, descs[i], x + 18, y + 68, cardW - 36, Theme::TEXT_MEDIUM);

        if (m_modal == ModalMode::None) {
            m_hitZones.push_back({{x, y, cardW, cardH}, "starter_card", i});
        }
    }
}

void App::renderChatArea() {
    const int areaX = Theme::SIDEBAR_W;
    const int areaY = Theme::HEADER_H;
    const int areaW = Theme::SCREEN_W - areaX;
    const int areaH = Theme::SCREEN_H - Theme::HEADER_H - Theme::COMPOSER_H - Theme::FOOTER_HINT_H;

    Conversation& conv = activeConv();
    if (conv.messages.empty() && !m_ai.isBusy()) {
        m_chatMaxScroll = 0;
        m_chatScrollY = 0;
        renderWelcomeState(areaX, areaY, areaW, areaH);
        return;
    }

    SDL_Rect clipRect = {areaX, areaY, areaW, areaH};
    SDL_RenderSetClipRect(m_renderer, &clipRect);

    const int padX = 32;
    const int maxBubbleW = areaW - padX * 2 - 80;

    // Pass 1: Measure total content height
    int totalH = 24;
    std::vector<int> msgHeights;
    msgHeights.reserve(conv.messages.size());

    for (const auto& m : conv.messages) {
        int h = 38; // header + padding
        if (!m.attachments.empty()) {
            h += 68;
        }
        for (const auto& te : m.toolExecutions) {
            int previewH = m_ui.measureTextWrappedHeight(FontRole::Mono,
                te.resultText.size() > 220 ? (te.resultText.substr(0, 220) + "...") : te.resultText,
                maxBubbleW - 60);
            h += 42 + std::min(previewH, 110) + 12;
        }
        h += m_ui.measureTextWrappedHeight(FontRole::Body, m.content, maxBubbleW - 36);
        h += 18;
        msgHeights.push_back(h);
        totalH += h + 18;
    }
    if (m_ai.isBusy()) totalH += 82;
    totalH += 24;

    m_chatMaxScroll = std::max(0, totalH - areaH);
    if (m_autoScrollBottom) m_chatScrollY = m_chatMaxScroll;
    m_chatScrollY = std::clamp(m_chatScrollY, 0, m_chatMaxScroll);

    // Pass 2: Draw visible bubbles
    int curY = areaY + 20 - m_chatScrollY;
    for (size_t i = 0; i < conv.messages.size(); ++i) {
        const auto& m = conv.messages[i];
        int h = msgHeights[i];

        if (curY + h >= areaY - 40 && curY <= areaY + areaH + 40) {
            if (m.role == MessageRole::User) {
                int bw = std::min(maxBubbleW, std::max(280, m_ui.measureTextWidth(FontRole::Body, m.content) + 60));
                if (!m.attachments.empty()) bw = std::max(bw, 420);
                int bx = areaX + areaW - padX - bw;

                m_ui.drawShadowCard(bx, curY, bw, h, 16, Theme::ACCENT_CARAMEL, Theme::ACCENT_GOLD, false);
                m_ui.drawText(FontRole::Caption, "YOU  •  " + m.timestamp, bx + 18, curY + 12, Theme::ACCENT_CHAMPAGNE);

                int innerY = curY + 32;
                if (!m.attachments.empty()) {
                    int ax = bx + 18;
                    for (const auto& a : m.attachments) {
                        if (a.isImage) {
                            m_ui.drawImageContain(a.path, {ax, innerY, 80, 56}, 8);
                            ax += 90;
                        } else {
                            m_ui.drawPill(ax, innerY + 12, 160, 30, Theme::ACCENT_MOCHA, Theme::ACCENT_CHAMPAGNE);
                            m_ui.drawTextEllipsis(FontRole::Caption, a.filename, ax + 12, innerY + 20, 136, Theme::TEXT_CREAM);
                            ax += 170;
                        }
                    }
                    innerY += 66;
                }
                m_ui.drawTextWrapped(FontRole::Body, m.content, bx + 18, innerY, bw - 36, Theme::TEXT_CREAM);
            }
            else if (m.role == MessageRole::SystemError) {
                int bx = areaX + padX;
                int bw = maxBubbleW;
                m_ui.drawShadowCard(bx, curY, bw, h, 14, {253, 240, 236, 255}, Theme::STATUS_ERROR, false);
                m_ui.drawText(FontRole::SmallBold, "SYSTEM NOTICE  •  " + m.timestamp, bx + 18, curY + 12, Theme::STATUS_ERROR);
                m_ui.drawTextWrapped(FontRole::Body, m.content, bx + 18, curY + 34, bw - 36, Theme::TEXT_DARK);
            }
            else {
                int bx = areaX + padX;
                int bw = maxBubbleW;
                m_ui.drawShadowCard(bx, curY, bw, h, 16, Theme::SURFACE_IVORY, Theme::BORDER_WARM, false);
                // Luxury gold left accent strip
                SDL_Rect strip = {bx + 3, curY + 14, 4, h - 28};
                SDL_SetRenderDrawColor(m_renderer, Theme::ACCENT_GOLD.r, Theme::ACCENT_GOLD.g, Theme::ACCENT_GOLD.b, 255);
                SDL_RenderFillRect(m_renderer, &strip);

                m_ui.drawText(FontRole::Caption,
                              std::string("SWITCHAI AGENT  •  ") + m.timestamp,
                              bx + 20, curY + 12, Theme::ACCENT_BRONZE);

                int innerY = curY + 32;
                // Render Agent Tool Execution cards if any
                for (const auto& te : m.toolExecutions) {
                    std::string snippet = te.resultText.size() > 220
                                              ? (te.resultText.substr(0, 220) + "...")
                                              : te.resultText;
                    int previewH = std::min(110, m_ui.measureTextWrappedHeight(FontRole::Mono, snippet, bw - 64));
                    int cardH = 36 + previewH + 10;

                    m_ui.drawRoundedBox(bx + 18, innerY, bw - 36, cardH, 10, Theme::SURFACE_LATTE);
                    m_ui.drawRoundedBorder(bx + 18, innerY, bw - 36, cardH, 10, Theme::ACCENT_BRONZE, 1);

                    std::string headerTxt = (te.success ? "[TOOL OK] " : "[TOOL ERR] ") + te.name;
                    m_ui.drawText(FontRole::SmallBold, headerTxt, bx + 28, innerY + 8,
                                  te.success ? Theme::ACCENT_MOCHA : Theme::STATUS_ERROR);
                    m_ui.drawTextWrapped(FontRole::Mono, snippet, bx + 28, innerY + 28, bw - 64, Theme::TEXT_MEDIUM);
                    innerY += cardH + 10;
                }

                m_ui.drawTextWrapped(FontRole::Body, m.content, bx + 20, innerY, bw - 38, Theme::TEXT_DARK);
            }
        }
        curY += h + 18;
    }

    // Animated Thinking / Tool-Running Indicator
    if (m_ai.isBusy()) {
        int bx = areaX + padX;
        int bw = 460;
        m_ui.drawShadowCard(bx, curY, bw, 62, 16, Theme::SURFACE_IVORY, Theme::ACCENT_GOLD, false);
        Uint32 t = SDL_GetTicks() / 220;
        for (int d = 0; d < 3; ++d) {
            bool lit = (t % 3 == static_cast<Uint32>(d));
            filledCircleRGBA(m_renderer, bx + 26 + d * 14, curY + 31, lit ? 5 : 4,
                             lit ? Theme::ACCENT_GOLD.r : Theme::BORDER_WARM.r,
                             lit ? Theme::ACCENT_GOLD.g : Theme::BORDER_WARM.g,
                             lit ? Theme::ACCENT_GOLD.b : Theme::BORDER_WARM.b, 255);
        }
        m_ui.drawTextEllipsis(FontRole::SmallBold, m_ai.statusText(), bx + 72, curY + 22, bw - 90, Theme::ACCENT_MOCHA);
    }

    SDL_RenderSetClipRect(m_renderer, nullptr);
}

void App::renderComposer() {
    const int cx = Theme::SIDEBAR_W;
    const int cw = Theme::SCREEN_W - cx;
    const int cy = Theme::SCREEN_H - Theme::COMPOSER_H - Theme::FOOTER_HINT_H;

    // Subtle cream-latte dock background
    SDL_Rect dock = {cx, cy, cw, Theme::COMPOSER_H};
    SDL_SetRenderDrawColor(m_renderer, Theme::BG_CREAM_BOT.r, Theme::BG_CREAM_BOT.g, Theme::BG_CREAM_BOT.b, 250);
    SDL_RenderFillRect(m_renderer, &dock);
    m_ui.drawDivider(cx, cy, cw, Theme::BORDER_WARM);

    // Attachment chips strip if any
    if (!m_pendingAttachments.empty()) {
        int ax = cx + 28;
        int ay = cy + 6;
        for (int i = 0; i < static_cast<int>(m_pendingAttachments.size()); ++i) {
            const auto& a = m_pendingAttachments[i];
            SDL_Rect chip = {ax, ay, 210, 26};
            m_ui.drawPill(chip.x, chip.y, chip.w, chip.h, Theme::SURFACE_LATTE, Theme::ACCENT_GOLD);
            std::string label = (a.isImage ? "[IMG] " : "[FILE] ") + a.filename;
            m_ui.drawTextEllipsis(FontRole::Caption, label, chip.x + 10, chip.y + 6, chip.w - 34, Theme::TEXT_DARK);
            m_ui.drawText(FontRole::Caption, "x", chip.x + chip.w - 18, chip.y + 6, Theme::STATUS_ERROR);
            if (m_modal == ModalMode::None) m_hitZones.push_back({chip, "remove_att", i});
            ax += 220;
        }
    }

    int barY = m_pendingAttachments.empty() ? (cy + 24) : (cy + 38);
    int barH = 54;

    // Attach Button [Y]
    SDL_Rect attBtn = {cx + 28, barY, 54, barH};
    m_ui.drawShadowCard(attBtn.x, attBtn.y, attBtn.w, attBtn.h, 14, Theme::SURFACE_IVORY, Theme::BORDER_WARM, false);
    m_ui.drawTextCentered(FontRole::BodyBold, "+", attBtn, Theme::ACCENT_MOCHA);
    if (m_modal == ModalMode::None) m_hitZones.push_back({attBtn, "open_album", 0});

    // Main Input Box [X]
    SDL_Rect inpBox = {cx + 94, barY, cw - 244, barH};
    m_ui.drawShadowCard(inpBox.x, inpBox.y, inpBox.w, inpBox.h, 14, Theme::SURFACE_IVORY, Theme::ACCENT_GOLD, false);
    if (m_draftText.empty()) {
        m_ui.drawText(FontRole::Body, "Tap here or press [X] to message SwitchAI Agent...",
                      inpBox.x + 18, inpBox.y + 17, Theme::TEXT_MUTED);
    } else {
        m_ui.drawTextEllipsis(FontRole::Body, m_draftText,
                              inpBox.x + 18, inpBox.y + 17, inpBox.w - 36, Theme::TEXT_DARK);
    }
    if (m_modal == ModalMode::None) m_hitZones.push_back({inpBox, "type_prompt", 0});

    // Send Button [A]
    SDL_Rect sendBtn = {cx + cw - 138, barY, 110, barH};
    m_ui.drawShadowCard(sendBtn.x, sendBtn.y, sendBtn.w, sendBtn.h, 14,
                        m_ai.isBusy() ? Theme::TEXT_MUTED : Theme::SIDEBAR_TOP,
                        Theme::ACCENT_GOLD, false);
    m_ui.drawTextCentered(FontRole::BodyBold, m_ai.isBusy() ? "..." : "Send", sendBtn, Theme::ACCENT_CHAMPAGNE);
    if (m_modal == ModalMode::None && !m_ai.isBusy()) {
        m_hitZones.push_back({sendBtn, "send_prompt", 0});
    }
}

void App::renderFooterHints() {
    int fy = Theme::SCREEN_H - Theme::FOOTER_HINT_H;
    SDL_Rect bar = {0, fy, Theme::SCREEN_W, Theme::FOOTER_HINT_H};
    SDL_SetRenderDrawColor(m_renderer, Theme::SIDEBAR_BOT.r, Theme::SIDEBAR_BOT.g, Theme::SIDEBAR_BOT.b, 255);
    SDL_RenderFillRect(m_renderer, &bar);

    const char* hints =
        (m_modal == ModalMode::FileBrowser)
            ? "[L-Stick] Cursor   [D-Pad] Select   [A] Open / Attach   [B] Up / Close   [L/R] Tabs   [R-Stick] Scroll"
        : (m_modal == ModalMode::Settings)
            ? "[L-Stick] Cursor   [D-Pad] Select   [A] Edit / Toggle   [L/R] Provider   [B / +] Save & Close"
        : (m_modal == ModalMode::About)
            ? "[L-Stick] Cursor   [D-Pad] Select   [A] Click   [B] Close"
        : (m_modal == ModalMode::Update)
            ? "[L-Stick] Cursor   [D-Pad] Select   [A] Check / Install   [X] Refresh   [B] Close"
            : "[L-Stick] Cursor   [D-Pad] Select   [A] Click   [X] Type   [Y] Attach   [-] New   [ZL] Delete   [+] Settings   [R-Stick] Scroll";

    m_ui.drawTextCentered(FontRole::Caption, hints, bar, Theme::TEXT_CREAM_DIM);
}

void App::renderFileBrowserModal() {
    SDL_SetRenderDrawColor(m_renderer, Theme::BACKDROP_DIM.r, Theme::BACKDROP_DIM.g, Theme::BACKDROP_DIM.b, Theme::BACKDROP_DIM.a);
    SDL_Rect full = {0, 0, Theme::SCREEN_W, Theme::SCREEN_H};
    SDL_RenderFillRect(m_renderer, &full);

    const int mw = 1100, mh = 590;
    const int mx = (Theme::SCREEN_W - mw) / 2;
    const int my = (Theme::SCREEN_H - mh - Theme::FOOTER_HINT_H) / 2;

    m_ui.drawShadowCard(mx, my, mw, mh, 18, Theme::BG_CREAM_TOP, Theme::ACCENT_GOLD, false);

    // Espresso Modal Header
    m_ui.drawRoundedBox(mx, my, mw, 60, 18, Theme::SIDEBAR_TOP);
    SDL_Rect hdrFlat = {mx, my + 30, mw, 30};
    SDL_SetRenderDrawColor(m_renderer, Theme::SIDEBAR_TOP.r, Theme::SIDEBAR_TOP.g, Theme::SIDEBAR_TOP.b, 255);
    SDL_RenderFillRect(m_renderer, &hdrFlat);

    m_ui.drawText(FontRole::HeadingSerif, "Switch Local Files & Album Browser", mx + 26, my + 18, Theme::TEXT_CREAM);

    SDL_Rect closeBtn = {mx + mw - 104, my + 14, 84, 32};
    m_ui.drawPill(closeBtn.x, closeBtn.y, closeBtn.w, closeBtn.h, Theme::SIDEBAR_ACTIVE, Theme::ACCENT_GOLD);
    m_ui.drawTextCentered(FontRole::SmallBold, "Close", closeBtn, Theme::TEXT_CREAM);
    m_hitZones.push_back({closeBtn, "close_modal", 0});

    // Quick Tabs
    const char* tabNames[4] = {"SD Root", "Switch Album", "/switch", "/config"};
    int tx = mx + 24;
    for (int i = 0; i < 4; ++i) {
        bool act = (static_cast<int>(m_browserTab) == i);
        SDL_Rect tr = {tx, my + 74, 150, 34};
        m_ui.drawPill(tr.x, tr.y, tr.w, tr.h,
                      act ? Theme::ACCENT_CARAMEL : Theme::SURFACE_LATTE,
                      act ? Theme::ACCENT_GOLD : Theme::BORDER_WARM);
        m_ui.drawTextCentered(FontRole::SmallBold, tabNames[i], tr, act ? Theme::TEXT_CREAM : Theme::TEXT_DARK);
        m_hitZones.push_back({tr, "browser_tab", i});
        tx += 162;
    }

    // Up folder button + current path
    SDL_Rect upBtn = {mx + mw - 120, my + 74, 96, 34};
    m_ui.drawPill(upBtn.x, upBtn.y, upBtn.w, upBtn.h, Theme::SURFACE_IVORY, Theme::BORDER_WARM);
    m_ui.drawTextCentered(FontRole::SmallBold, "Up Dir", upBtn, Theme::TEXT_DARK);
    m_hitZones.push_back({upBtn, "browser_up", 0});

    m_ui.drawTextEllipsis(FontRole::Caption, "Path: " + m_browserPath, mx + 26, my + 116, mw - 60, Theme::TEXT_MEDIUM);

    // Left File List
    const int listX = mx + 24, listY = my + 138, listW = 580, listH = 424;
    m_ui.drawRoundedBox(listX, listY, listW, listH, 12, Theme::SURFACE_IVORY);
    m_ui.drawRoundedBorder(listX, listY, listW, listH, 12, Theme::BORDER_WARM, 1);

    if (m_browserEntries.empty()) {
        m_ui.drawTextCentered(FontRole::Body, "No files found in this folder.", {listX, listY, listW, listH}, Theme::TEXT_MUTED);
    } else {
        int visibleRows = 11;
        for (int r = 0; r < visibleRows; ++r) {
            int idx = m_browserScroll + r;
            if (idx >= static_cast<int>(m_browserEntries.size())) break;
            const auto& e = m_browserEntries[idx];
            bool sel = (idx == m_browserSelected);

            SDL_Rect rowR = {listX + 8, listY + 8 + r * 37, listW - 16, 34};
            if (sel) {
                m_ui.drawRoundedBox(rowR.x, rowR.y, rowR.w, rowR.h, 8, Theme::SURFACE_LATTE);
                m_ui.drawRoundedBorder(rowR.x, rowR.y, rowR.w, rowR.h, 8, Theme::ACCENT_GOLD, 1);
            }
            const char* tag = e.isDir ? "[DIR]" : (Base64::isImageFile(e.fullPath) ? "[IMG]" : "[FILE]");
            SDL_Color tagCol = e.isDir ? Theme::ACCENT_BRONZE : (Base64::isImageFile(e.fullPath) ? Theme::STATUS_ONLINE : Theme::TEXT_MUTED);
            m_ui.drawText(FontRole::Caption, tag, rowR.x + 10, rowR.y + 10, tagCol);
            m_ui.drawTextEllipsis(sel ? FontRole::SmallBold : FontRole::Small, e.name, rowR.x + 62, rowR.y + 8, rowR.w - 150, Theme::TEXT_DARK);
            if (!e.isDir) {
                m_ui.drawText(FontRole::Caption, AgentTools::formatBytes(e.size), rowR.x + rowR.w - 78, rowR.y + 10, Theme::TEXT_MUTED);
            }
            m_hitZones.push_back({rowR, "browser_select", idx});
        }
    }

    // Right Preview Panel
    const int pvX = listX + listW + 20, pvY = listY, pvW = mw - listW - 68, pvH = listH;
    m_ui.drawRoundedBox(pvX, pvY, pvW, pvH, 12, Theme::SURFACE_IVORY);
    m_ui.drawRoundedBorder(pvX, pvY, pvW, pvH, 12, Theme::BORDER_WARM, 1);

    if (!m_browserEntries.empty() && m_browserSelected < static_cast<int>(m_browserEntries.size())) {
        const auto& sel = m_browserEntries[m_browserSelected];
        m_ui.drawTextEllipsis(FontRole::BodyBold, sel.name, pvX + 18, pvY + 16, pvW - 36, Theme::TEXT_DARK);

        if (sel.isDir) {
            m_ui.drawTextCentered(FontRole::Body, "Directory — tap Open or press [A]",
                                  {pvX, pvY + 60, pvW, 240}, Theme::TEXT_MUTED);
        } else if (Base64::isImageFile(sel.fullPath)) {
            m_ui.drawImageContain(sel.fullPath, {pvX + 18, pvY + 52, pvW - 36, 260}, 10);
            m_ui.drawText(FontRole::Caption,
                          "Image ready for Vision AI  •  " + AgentTools::formatBytes(sel.size),
                          pvX + 18, pvY + 324, Theme::TEXT_MEDIUM);
        } else {
            if (m_browserPreviewPath != sel.fullPath) {
                m_browserPreviewPath = sel.fullPath;
                std::ifstream f(sel.fullPath, std::ios::binary);
                std::string buf(700, '\0');
                if (f.is_open()) {
                    f.read(&buf[0], 700);
                    buf.resize(static_cast<size_t>(f.gcount()));
                }
                m_browserTextPreview = buf.empty() ? "(Binary or empty file)" : buf;
            }
            m_ui.drawRoundedBox(pvX + 18, pvY + 52, pvW - 36, 260, 10, Theme::SURFACE_LATTE);
            m_ui.drawTextWrapped(FontRole::Mono, m_browserTextPreview, pvX + 28, pvY + 62, pvW - 56, Theme::TEXT_DARK);
        }

        SDL_Rect actBtn = {pvX + 18, pvY + pvH - 60, pvW - 36, 44};
        m_ui.drawPill(actBtn.x, actBtn.y, actBtn.w, actBtn.h, Theme::ACCENT_CARAMEL, Theme::ACCENT_GOLD);
        const char* btnLabel = sel.isDir ? "Open Folder"
                                         : (Base64::isImageFile(sel.fullPath) ? "Attach Image (Vision AI)" : "Attach File as Context");
        m_ui.drawTextCentered(FontRole::BodyBold, btnLabel, actBtn, Theme::TEXT_CREAM);
        m_hitZones.push_back({actBtn, "browser_attach", 0});
    }
}

void App::renderSettingsModal() {
    SDL_SetRenderDrawColor(m_renderer, Theme::BACKDROP_DIM.r, Theme::BACKDROP_DIM.g, Theme::BACKDROP_DIM.b, Theme::BACKDROP_DIM.a);
    SDL_Rect full = {0, 0, Theme::SCREEN_W, Theme::SCREEN_H};
    SDL_RenderFillRect(m_renderer, &full);

    const int mw = 1020, mh = 590;
    const int mx = (Theme::SCREEN_W - mw) / 2;
    const int my = (Theme::SCREEN_H - mh - Theme::FOOTER_HINT_H) / 2;

    m_ui.drawShadowCard(mx, my, mw, mh, 18, Theme::BG_CREAM_TOP, Theme::ACCENT_GOLD, false);

    // Header
    m_ui.drawRoundedBox(mx, my, mw, 60, 18, Theme::SIDEBAR_TOP);
    SDL_Rect hdrFlat = {mx, my + 30, mw, 30};
    SDL_SetRenderDrawColor(m_renderer, Theme::SIDEBAR_TOP.r, Theme::SIDEBAR_TOP.g, Theme::SIDEBAR_TOP.b, 255);
    SDL_RenderFillRect(m_renderer, &hdrFlat);
    m_ui.drawText(FontRole::HeadingSerif, "SwitchAI Provider & Agent Settings", mx + 28, my + 18, Theme::TEXT_CREAM);

    SDL_Rect saveBtn = {mx + mw - 146, my + 14, 124, 32};
    m_ui.drawPill(saveBtn.x, saveBtn.y, saveBtn.w, saveBtn.h, Theme::ACCENT_CARAMEL, Theme::ACCENT_GOLD);
    m_ui.drawTextCentered(FontRole::SmallBold, "Save & Close", saveBtn, Theme::TEXT_CREAM);
    m_hitZones.push_back({saveBtn, "settings_save", 0});

    // Provider Cards Row
    int px = mx + 28;
    int pw = (mw - 56 - 36) / 4;
    for (int i = 0; i < 4; ++i) {
        bool act = (static_cast<int>(m_config.activeProvider) == i);
        SDL_Rect pr = {px + i * (pw + 12), my + 76, pw, 48};
        m_ui.drawShadowCard(pr.x, pr.y, pr.w, pr.h, 12,
                            act ? Theme::ACCENT_CARAMEL : Theme::SURFACE_IVORY,
                            act ? Theme::ACCENT_GOLD : Theme::BORDER_WARM, act);
        m_ui.drawTextCentered(FontRole::SmallBold, providerName(static_cast<ProviderType>(i)),
                              pr, act ? Theme::TEXT_CREAM : Theme::TEXT_DARK);
        m_hitZones.push_back({pr, "settings_provider", i});
    }

    // Editable Fields
    const auto& pcfg = m_config.current();
    struct FieldDef { const char* label; std::string value; };
    std::vector<FieldDef> rows = {
        {"API Key", ConfigStore::maskKey(pcfg.apiKey)},
        {"Model ID", pcfg.model},
        {"Base URL", pcfg.baseUrl},
        {"System Prompt", m_config.systemPrompt},
        {"Enable Agent Tools (Local SD Access & System Info)", m_config.enableAgentTools ? "ENABLED" : "DISABLED"},
        {"Allow Agent File Write & Delete on SD Card", m_config.allowFileWrite ? "ALLOWED" : "READ-ONLY"}
    };

    int ry = my + 140;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        bool foc = (m_settingsFocusRow == i);
        SDL_Rect rr = {mx + 28, ry, mw - 56, (i == 1) ? 84 : 56};
        m_ui.drawShadowCard(rr.x, rr.y, rr.w, rr.h, 12, Theme::SURFACE_IVORY,
                            foc ? Theme::ACCENT_GOLD : Theme::BORDER_WARM, foc);

        m_ui.drawText(FontRole::Caption, rows[i].label, rr.x + 16, rr.y + 8, Theme::ACCENT_BRONZE);
        if (i >= 4) {
            bool on = (i == 4) ? m_config.enableAgentTools : m_config.allowFileWrite;
            SDL_Rect pill = {rr.x + rr.w - 126, rr.y + 13, 108, 30};
            m_ui.drawPill(pill.x, pill.y, pill.w, pill.h,
                          on ? Theme::STATUS_ONLINE : Theme::SURFACE_SAND, Theme::BORDER_WARM);
            m_ui.drawTextCentered(FontRole::Caption, rows[i].value, pill, on ? Theme::TEXT_CREAM : Theme::TEXT_DARK);
            m_ui.drawText(FontRole::Small, "Tap or press [A] to toggle", rr.x + 16, rr.y + 28, Theme::TEXT_MEDIUM);
        } else {
            m_ui.drawTextEllipsis(FontRole::SmallBold, rows[i].value, rr.x + 16, rr.y + 27, rr.w - 110, Theme::TEXT_DARK);
            m_ui.drawText(FontRole::Caption, "Edit [A]", rr.x + rr.w - 74, rr.y + 28, Theme::ACCENT_BRONZE);
        }
        m_hitZones.push_back({rr, "settings_row", i});

        // Quick preset model chips inside row 1
        if (i == 1) {
            auto presets = ConfigStore::presetModelsFor(m_config.activeProvider);
            int cx = rr.x + 16;
            for (int p = 0; p < static_cast<int>(presets.size()); ++p) {
                int cw = std::min(220, m_ui.measureTextWidth(FontRole::Caption, presets[p]) + 24);
                SDL_Rect chip = {cx, rr.y + 52, cw, 24};
                bool selM = (pcfg.model == presets[p]);
                m_ui.drawPill(chip.x, chip.y, chip.w, chip.h,
                              selM ? Theme::ACCENT_CARAMEL : Theme::SURFACE_LATTE, Theme::BORDER_WARM);
                m_ui.drawTextCentered(FontRole::Caption, presets[p], chip, selM ? Theme::TEXT_CREAM : Theme::TEXT_DARK);
                m_hitZones.push_back({chip, "settings_preset_model", p});
                cx += cw + 8;
            }
        }
        ry += rr.h + 10;
    }

    m_ui.drawText(FontRole::Caption,
                  "Tip: You can also edit sdmc:/switch/SwitchAI/config.json on PC/FTP to paste long API keys.",
                  mx + 28, my + mh - 24, Theme::TEXT_MUTED);
}

void App::renderAboutModal() {
    SDL_SetRenderDrawColor(m_renderer, Theme::BACKDROP_DIM.r, Theme::BACKDROP_DIM.g, Theme::BACKDROP_DIM.b, Theme::BACKDROP_DIM.a);
    SDL_Rect full = {0, 0, Theme::SCREEN_W, Theme::SCREEN_H};
    SDL_RenderFillRect(m_renderer, &full);

    const int mw = 920, mh = 560;
    const int mx = (Theme::SCREEN_W - mw) / 2;
    const int my = (Theme::SCREEN_H - mh - Theme::FOOTER_HINT_H) / 2;

    m_ui.drawShadowCard(mx, my, mw, mh, 18, Theme::BG_CREAM_TOP, Theme::ACCENT_GOLD, false);

    // Espresso Header
    m_ui.drawRoundedBox(mx, my, mw, 60, 18, Theme::SIDEBAR_TOP);
    SDL_Rect hdrFlat = {mx, my + 30, mw, 30};
    SDL_SetRenderDrawColor(m_renderer, Theme::SIDEBAR_TOP.r, Theme::SIDEBAR_TOP.g, Theme::SIDEBAR_TOP.b, 255);
    SDL_RenderFillRect(m_renderer, &hdrFlat);
    m_ui.drawText(FontRole::HeadingSerif, "About SwitchAI", mx + 28, my + 18, Theme::TEXT_CREAM);

    SDL_Rect closeBtn = {mx + mw - 104, my + 14, 84, 32};
    m_ui.drawPill(closeBtn.x, closeBtn.y, closeBtn.w, closeBtn.h, Theme::SIDEBAR_ACTIVE, Theme::ACCENT_GOLD);
    m_ui.drawTextCentered(FontRole::SmallBold, "Close", closeBtn, Theme::TEXT_CREAM);
    m_hitZones.push_back({closeBtn, "close_modal", 0});

    // Brand Identity Banner Card
    SDL_Rect hero = {mx + 28, my + 78, mw - 56, 108};
    m_ui.drawShadowCard(hero.x, hero.y, hero.w, hero.h, 14, Theme::SURFACE_IVORY, Theme::ACCENT_GOLD, false);
    m_ui.drawGoldEmblem(hero.x + 52, hero.y + 54, 28);
    m_ui.drawText(FontRole::BrandSerif, "SwitchAI", hero.x + 96, hero.y + 18, Theme::TEXT_DARK);
    m_ui.drawPill(hero.x + 242, hero.y + 22, 82, 24, Theme::SURFACE_LATTE, Theme::ACCENT_GOLD);
    m_ui.drawTextCentered(FontRole::Caption, std::string("v") + SWITCHAI_VERSION, {hero.x + 242, hero.y + 22, 82, 24}, Theme::ACCENT_MOCHA);
    m_ui.drawText(FontRole::SmallBold, "Author: Ipungsx  •  github.com/ipungsx/SwitchAI", hero.x + 96, hero.y + 52, Theme::ACCENT_CARAMEL);
    m_ui.drawText(FontRole::Small, "Native Nintendo Switch Homebrew AI Agent with local SD access, Vision & multi-model APIs.",
                  hero.x + 96, hero.y + 76, Theme::TEXT_MEDIUM);

    // Two-column Credits & Legal Cards
    int colW = (mw - 56 - 20) / 2;
    int colY = my + 204;
    int colH = 266;

    // Left Card: Credits & Open Source
    SDL_Rect credCard = {mx + 28, colY, colW, colH};
    m_ui.drawShadowCard(credCard.x, credCard.y, credCard.w, credCard.h, 14, Theme::SURFACE_IVORY, Theme::BORDER_WARM, false);
    m_ui.drawText(FontRole::BodyBold, "Credits & Open Source", credCard.x + 20, credCard.y + 16, Theme::TEXT_DARK);
    m_ui.drawDivider(credCard.x + 20, credCard.y + 44, credCard.w - 40, Theme::BORDER_WARM);

    const char* creditsText =
        "Created & Maintained by:\n"
        "  • Ipungsx\n\n"
        "Built with Open Source Libraries:\n"
        "  • devkitPro / devkitA64 / libnx\n"
        "  • SDL2, SDL2_ttf, SDL2_image, SDL2_gfx\n"
        "  • libcurl & mbedTLS (HTTPS)\n"
        "  • Jansson JSON Library\n"
        "  • DejaVu Fonts Family";
    m_ui.drawTextWrapped(FontRole::Small, creditsText, credCard.x + 20, credCard.y + 56, credCard.w - 40, Theme::TEXT_MEDIUM);

    // Right Card: Legal, License & Privacy
    SDL_Rect legCard = {credCard.x + colW + 20, colY, colW, colH};
    m_ui.drawShadowCard(legCard.x, legCard.y, legCard.w, legCard.h, 14, Theme::SURFACE_IVORY, Theme::BORDER_WARM, false);
    m_ui.drawText(FontRole::BodyBold, "Legal, License & Privacy", legCard.x + 20, legCard.y + 16, Theme::TEXT_DARK);
    m_ui.drawDivider(legCard.x + 20, legCard.y + 44, legCard.w - 40, Theme::BORDER_WARM);

    const char* legalText =
        "License: MIT License\n"
        "Copyright (c) 2026 Ipungsx\n\n"
        "Privacy Notice:\n"
        "Your API keys and chat history are stored locally on your SD card (sdmc:/switch/SwitchAI/) and are sent only to your chosen API endpoint.\n\n"
        "Disclaimer:\n"
        "SwitchAI is independent homebrew software and is not affiliated with or endorsed by Nintendo Co., Ltd.";
    m_ui.drawTextWrapped(FontRole::Small, legalText, legCard.x + 20, legCard.y + 56, legCard.w - 40, Theme::TEXT_MEDIUM);

    // Bottom Action Buttons
    SDL_Rect updShortcut = {mx + 28, my + mh - 64, 230, 42};
    m_ui.drawPill(updShortcut.x, updShortcut.y, updShortcut.w, updShortcut.h, Theme::SURFACE_LATTE, Theme::ACCENT_GOLD);
    m_ui.drawTextCentered(FontRole::SmallBold, "Check for Updates", updShortcut, Theme::ACCENT_MOCHA);
    m_hitZones.push_back({updShortcut, "open_update", 0});

    SDL_Rect okBtn = {mx + mw - 188, my + mh - 64, 160, 42};
    m_ui.drawPill(okBtn.x, okBtn.y, okBtn.w, okBtn.h, Theme::ACCENT_CARAMEL, Theme::ACCENT_GOLD);
    m_ui.drawTextCentered(FontRole::BodyBold, "Close", okBtn, Theme::TEXT_CREAM);
    m_hitZones.push_back({okBtn, "close_modal", 0});
}

void App::renderUpdateModal() {
    SDL_SetRenderDrawColor(m_renderer, Theme::BACKDROP_DIM.r, Theme::BACKDROP_DIM.g, Theme::BACKDROP_DIM.b, Theme::BACKDROP_DIM.a);
    SDL_Rect full = {0, 0, Theme::SCREEN_W, Theme::SCREEN_H};
    SDL_RenderFillRect(m_renderer, &full);

    const int mw = 860, mh = 510;
    const int mx = (Theme::SCREEN_W - mw) / 2;
    const int my = (Theme::SCREEN_H - mh - Theme::FOOTER_HINT_H) / 2;

    m_ui.drawShadowCard(mx, my, mw, mh, 18, Theme::BG_CREAM_TOP, Theme::ACCENT_GOLD, false);

    // Header
    m_ui.drawRoundedBox(mx, my, mw, 60, 18, Theme::SIDEBAR_TOP);
    SDL_Rect hdrFlat = {mx, my + 30, mw, 30};
    SDL_SetRenderDrawColor(m_renderer, Theme::SIDEBAR_TOP.r, Theme::SIDEBAR_TOP.g, Theme::SIDEBAR_TOP.b, 255);
    SDL_RenderFillRect(m_renderer, &hdrFlat);
    m_ui.drawText(FontRole::HeadingSerif, "SwitchAI Updater (GitHub Releases)", mx + 28, my + 18, Theme::TEXT_CREAM);

    UpdateInfo info = m_updater.getInfo();
    bool busy = (info.state == UpdateState::Checking || info.state == UpdateState::Downloading);

    if (!busy) {
        SDL_Rect closeBtn = {mx + mw - 104, my + 14, 84, 32};
        m_ui.drawPill(closeBtn.x, closeBtn.y, closeBtn.w, closeBtn.h, Theme::SIDEBAR_ACTIVE, Theme::ACCENT_GOLD);
        m_ui.drawTextCentered(FontRole::SmallBold, "Close", closeBtn, Theme::TEXT_CREAM);
        m_hitZones.push_back({closeBtn, "close_modal", 0});
    }

    // Version comparison card
    SDL_Rect verCard = {mx + 28, my + 78, mw - 56, 92};
    m_ui.drawShadowCard(verCard.x, verCard.y, verCard.w, verCard.h, 14, Theme::SURFACE_IVORY, Theme::BORDER_WARM, false);

    m_ui.drawText(FontRole::Caption, "INSTALLED VERSION", verCard.x + 22, verCard.y + 14, Theme::TEXT_MUTED);
    m_ui.drawText(FontRole::HeadingSerif, std::string("v") + info.currentVersion, verCard.x + 22, verCard.y + 34, Theme::TEXT_DARK);
    m_ui.drawText(FontRole::Caption, "Target: " + m_nroPath, verCard.x + 22, verCard.y + 66, Theme::TEXT_MUTED);

    m_ui.drawText(FontRole::Caption, "LATEST GITHUB RELEASE", verCard.x + 360, verCard.y + 14, Theme::TEXT_MUTED);
    std::string latestDisp = info.latestVersion.empty() ? "Checking..." : info.latestVersion;
    m_ui.drawText(FontRole::HeadingSerif, latestDisp, verCard.x + 360, verCard.y + 34, Theme::ACCENT_CARAMEL);
    m_ui.drawText(FontRole::Caption, std::string("Repo: github.com/") + SWITCHAI_REPO, verCard.x + 360, verCard.y + 66, Theme::TEXT_MUTED);

    // Status pill
    SDL_Color badgeBg = Theme::SURFACE_LATTE;
    SDL_Color badgeFg = Theme::ACCENT_MOCHA;
    const char* badgeLabel = "READY";
    if (info.state == UpdateState::Checking) { badgeLabel = "CHECKING..."; }
    else if (info.state == UpdateState::UpToDate) { badgeBg = Theme::STATUS_ONLINE; badgeFg = Theme::TEXT_CREAM; badgeLabel = "UP TO DATE"; }
    else if (info.state == UpdateState::UpdateAvailable) { badgeBg = Theme::ACCENT_CARAMEL; badgeFg = Theme::TEXT_CREAM; badgeLabel = "UPDATE READY"; }
    else if (info.state == UpdateState::Downloading) { badgeBg = Theme::ACCENT_GOLD; badgeFg = Theme::TEXT_DARK; badgeLabel = "DOWNLOADING"; }
    else if (info.state == UpdateState::Installed) { badgeBg = Theme::STATUS_ONLINE; badgeFg = Theme::TEXT_CREAM; badgeLabel = "INSTALLED"; }
    else if (info.state == UpdateState::Error) { badgeBg = Theme::STATUS_ERROR; badgeFg = Theme::TEXT_CREAM; badgeLabel = "ERROR"; }

    SDL_Rect stPill = {verCard.x + verCard.w - 154, verCard.y + 28, 134, 34};
    m_ui.drawPill(stPill.x, stPill.y, stPill.w, stPill.h, badgeBg, Theme::ACCENT_GOLD);
    m_ui.drawTextCentered(FontRole::Caption, badgeLabel, stPill, badgeFg);

    // Status message + Release notes box
    SDL_Rect notesCard = {mx + 28, my + 186, mw - 56, 206};
    m_ui.drawShadowCard(notesCard.x, notesCard.y, notesCard.w, notesCard.h, 14, Theme::SURFACE_IVORY, Theme::BORDER_WARM, false);
    m_ui.drawText(FontRole::SmallBold, info.statusMessage.empty() ? "Ready to check GitHub Releases." : info.statusMessage,
                  notesCard.x + 20, notesCard.y + 14,
                  info.state == UpdateState::Error ? Theme::STATUS_ERROR : Theme::TEXT_DARK);
    m_ui.drawDivider(notesCard.x + 20, notesCard.y + 42, notesCard.w - 40, Theme::BORDER_WARM);

    std::string notesDisp = info.releaseNotes.empty()
                                ? "Click 'Check Again' to fetch the latest release notes from GitHub."
                                : info.releaseNotes;
    if (notesDisp.size() > 520) notesDisp = notesDisp.substr(0, 520) + "...";
    m_ui.drawTextWrapped(FontRole::Small, notesDisp, notesCard.x + 20, notesCard.y + 52, notesCard.w - 40, Theme::TEXT_MEDIUM);

    // Download Progress Bar
    int barY = my + 406;
    SDL_Rect track = {mx + 28, barY, mw - 56, 16};
    m_ui.drawPill(track.x, track.y, track.w, track.h, Theme::SURFACE_SAND, Theme::BORDER_WARM);
    if (info.progress > 0.0f) {
        int fillW = std::max(16, static_cast<int>(track.w * info.progress));
        m_ui.drawPill(track.x, track.y, fillW, track.h, Theme::ACCENT_GOLD, Theme::ACCENT_BRONZE);
    }

    // Bottom Action Buttons
    int btnY = my + mh - 64;
    SDL_Rect checkBtn = {mx + 28, btnY, 210, 42};
    m_ui.drawPill(checkBtn.x, checkBtn.y, checkBtn.w, checkBtn.h,
                  busy ? Theme::SURFACE_SAND : Theme::SURFACE_LATTE, Theme::BORDER_WARM);
    m_ui.drawTextCentered(FontRole::SmallBold, busy ? "Working..." : "Check Again [X]", checkBtn, Theme::TEXT_DARK);
    if (!busy) m_hitZones.push_back({checkBtn, "update_check", 0});

    bool canInstall = (!busy && !info.downloadUrl.empty() &&
                       (info.state == UpdateState::UpdateAvailable || info.state == UpdateState::UpToDate));
    SDL_Rect instBtn = {mx + mw - 308, btnY, 280, 42};
    m_ui.drawPill(instBtn.x, instBtn.y, instBtn.w, instBtn.h,
                  canInstall ? Theme::ACCENT_CARAMEL : Theme::SURFACE_SAND,
                  canInstall ? Theme::ACCENT_GOLD : Theme::BORDER_WARM);
    const char* instLabel =
        (info.state == UpdateState::Downloading) ? "Downloading SwitchAI.nro..."
        : (info.state == UpdateState::Installed) ? "Update Installed!"
        : (info.state == UpdateState::UpdateAvailable) ? "Download & Install [A]"
                                                       : "Reinstall Latest .nro";
    m_ui.drawTextCentered(FontRole::BodyBold, instLabel, instBtn,
                          canInstall ? Theme::TEXT_CREAM : Theme::TEXT_MUTED);
    if (canInstall) m_hitZones.push_back({instBtn, "update_install", 0});
}

void App::renderFocusAndCursor() {
    // 1. D-Pad Focus Highlight Ring
    if (m_dpadNavActive && m_focusedZoneIdx >= 0 &&
        m_focusedZoneIdx < static_cast<int>(m_hitZones.size())) {
        const SDL_Rect& r = m_hitZones[m_focusedZoneIdx].rect;
        int rad = std::min(14, std::min(r.w, r.h) / 2);
        m_ui.drawRoundedBorder(r.x - 2, r.y - 2, r.w + 4, r.h + 4, rad + 2, Theme::ACCENT_CHAMPAGNE, 2);
        m_ui.drawRoundedBorder(r.x - 4, r.y - 4, r.w + 8, r.h + 8, rad + 3, {201, 158, 102, 110}, 1);
    }

    // 2. Left Analog Stick Virtual Cursor / Pointer
    if (m_cursorVisible) {
        int cx = static_cast<int>(m_cursorX);
        int cy = static_cast<int>(m_cursorY);

        // Subtle gold hover highlight on element beneath cursor
        for (auto it = m_hitZones.rbegin(); it != m_hitZones.rend(); ++it) {
            if (pointInRect(cx, cy, it->rect)) {
                int rad = std::min(14, std::min(it->rect.w, it->rect.h) / 2);
                m_ui.drawRoundedBorder(it->rect.x - 1, it->rect.y - 1,
                                       it->rect.w + 2, it->rect.h + 2,
                                       rad + 1, Theme::ACCENT_CHAMPAGNE, 2);
                break;
            }
        }

        // Luxury Espresso & Champagne Gold Arrow Pointer
        Sint16 sx[7] = {
            static_cast<Sint16>(cx + 2),
            static_cast<Sint16>(cx + 2),
            static_cast<Sint16>(cx + 7),
            static_cast<Sint16>(cx + 12),
            static_cast<Sint16>(cx + 15),
            static_cast<Sint16>(cx + 10),
            static_cast<Sint16>(cx + 17)
        };
        Sint16 sy[7] = {
            static_cast<Sint16>(cy + 2),
            static_cast<Sint16>(cy + 22),
            static_cast<Sint16>(cy + 17),
            static_cast<Sint16>(cy + 25),
            static_cast<Sint16>(cy + 23),
            static_cast<Sint16>(cy + 15),
            static_cast<Sint16>(cy + 15)
        };
        filledPolygonRGBA(m_renderer, sx, sy, 7, 20, 12, 8, 90);

        Sint16 vx[7] = {
            static_cast<Sint16>(cx),
            static_cast<Sint16>(cx),
            static_cast<Sint16>(cx + 5),
            static_cast<Sint16>(cx + 10),
            static_cast<Sint16>(cx + 13),
            static_cast<Sint16>(cx + 8),
            static_cast<Sint16>(cx + 15)
        };
        Sint16 vy[7] = {
            static_cast<Sint16>(cy),
            static_cast<Sint16>(cy + 20),
            static_cast<Sint16>(cy + 15),
            static_cast<Sint16>(cy + 23),
            static_cast<Sint16>(cy + 21),
            static_cast<Sint16>(cy + 13),
            static_cast<Sint16>(cy + 13)
        };
        filledPolygonRGBA(m_renderer, vx, vy, 7, Theme::SIDEBAR_TOP.r, Theme::SIDEBAR_TOP.g, Theme::SIDEBAR_TOP.b, 255);
        aapolygonRGBA(m_renderer, vx, vy, 7, Theme::ACCENT_CHAMPAGNE.r, Theme::ACCENT_CHAMPAGNE.g, Theme::ACCENT_CHAMPAGNE.b, 255);
    }
}

void App::renderToast() {
    if (m_toastMsg.empty() || SDL_GetTicks() > m_toastUntil) return;
    int tw = std::min(680, m_ui.measureTextWidth(FontRole::SmallBold, m_toastMsg) + 48);
    SDL_Rect tr = {Theme::SIDEBAR_W + (Theme::SCREEN_W - Theme::SIDEBAR_W - tw) / 2, 76, tw, 38};
    m_ui.drawShadowCard(tr.x, tr.y, tr.w, tr.h, 19,
                        m_toastError ? Theme::STATUS_ERROR : Theme::SIDEBAR_TOP,
                        Theme::ACCENT_GOLD, false);
    m_ui.drawTextCentered(FontRole::SmallBold, m_toastMsg, tr, Theme::TEXT_CREAM);
}
