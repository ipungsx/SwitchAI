#pragma once
#include "ai_client.hpp"
#include "config.hpp"
#include "models.hpp"
#include "tools.hpp"
#include "ui_draw.hpp"
#include "updater.hpp"
#include <SDL.h>
#include <switch.h>
#include <string>
#include <vector>

enum class ModalMode {
    None,
    FileBrowser,
    Settings,
    About,
    Update
};

enum class BrowserTab {
    SDRoot = 0,
    Album = 1,
    Homebrew = 2,
    Config = 3
};

struct HitZone {
    SDL_Rect rect;
    std::string action;
    int param = 0;
};

class App {
public:
    App();
    ~App();

    void setNroPath(const char* path);
    bool init();
    void run();
    void shutdown();

private:
    // Input handling
    void handleInput();
    void handleTouchTap(int tx, int ty);
    void handleAction(const std::string& action, int param);

    // Core actions
    void createNewConversation();
    void selectConversation(int index);
    void deleteConversation(int index);
    void deleteActiveConversation();
    void openPromptKeyboard();
    void sendCurrentPrompt(const std::string& overridePrompt = "");
    void attachFilePath(const std::string& path);

    // Controller navigation helpers
    void moveFocusSpatial(int dirX, int dirY);

    // File Browser logic
    void openFileBrowser(BrowserTab tab = BrowserTab::Album);
    void loadBrowserPath(const std::string& path);
    void loadAlbumScreenshots();

    // Rendering
    void render();
    void renderSidebar();
    void renderHeader();
    void renderChatArea();
    void renderWelcomeState(int areaX, int areaY, int areaW, int areaH);
    void renderComposer();
    void renderFooterHints();
    void renderFileBrowserModal();
    void renderSettingsModal();
    void renderAboutModal();
    void renderUpdateModal();
    void renderFocusAndCursor();
    void renderToast();

    void showToast(const std::string& msg, bool isError = false);
    Conversation& activeConv();

    SDL_Window*   m_window = nullptr;
    SDL_Renderer* m_renderer = nullptr;
    PadState      m_pad{};
    UIDraw        m_ui;

    AppConfig     m_config;
    AIClient      m_ai;
    Updater       m_updater;
    std::string   m_nroPath = "sdmc:/switch/SwitchAI/SwitchAI.nro";

    std::vector<Conversation> m_conversations;
    int           m_activeConvIdx = 0;

    // Composer state
    std::string   m_draftText;
    std::vector<Attachment> m_pendingAttachments;

    // Chat scroll state
    int           m_chatScrollY = 0;
    int           m_chatMaxScroll = 0;
    bool          m_autoScrollBottom = true;

    // Modal state
    ModalMode     m_modal = ModalMode::None;
    ModalMode     m_lastModal = ModalMode::None;

    // File browser state
    BrowserTab    m_browserTab = BrowserTab::Album;
    std::string   m_browserPath = "sdmc:/";
    std::vector<FileEntry> m_browserEntries;
    int           m_browserSelected = 0;
    int           m_browserScroll = 0;
    std::string   m_browserTextPreview;
    std::string   m_browserPreviewPath;

    // Settings modal state
    int           m_settingsFocusRow = 0;

    // Controller navigation: Left Stick Cursor + D-Pad Spatial Focus
    float         m_cursorX = 640.0f;
    float         m_cursorY = 360.0f;
    bool          m_cursorVisible = false;
    bool          m_dpadNavActive = false;
    int           m_focusedZoneIdx = -1;

    // System info cache
    SwitchSysInfo m_sysInfo;
    Uint32        m_lastSysInfoTick = 0;

    // Touch drag tracking
    bool          m_touchActive = false;
    int           m_touchStartX = 0;
    int           m_touchStartY = 0;
    int           m_touchLastY  = 0;
    bool          m_touchDragged = false;

    // Toast notification
    std::string   m_toastMsg;
    bool          m_toastError = false;
    Uint32        m_toastUntil = 0;

    // Clickable hit zones rebuilt each frame
    std::vector<HitZone> m_hitZones;
    bool          m_running = true;
};
