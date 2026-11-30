#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <thread>

constexpr const char* SWITCHAI_VERSION = "1.0.3";
constexpr const char* SWITCHAI_REPO    = "ipungsx/SwitchAI";

enum class UpdateState {
    Idle,
    Checking,
    UpToDate,
    UpdateAvailable,
    Downloading,
    Installed,
    Error
};

struct UpdateInfo {
    UpdateState state = UpdateState::Idle;
    std::string currentVersion = SWITCHAI_VERSION;
    std::string latestVersion;
    std::string releaseName;
    std::string releaseNotes;
    std::string downloadUrl;
    std::string statusMessage;
    float progress = 0.0f;
};

class Updater {
public:
    Updater();
    ~Updater();

    void checkForUpdates();
    void downloadAndInstall(const std::string& targetNroPath);
    UpdateInfo getInfo() const;

private:
    void checkWorker();
    void downloadWorker(std::string url, std::string targetPath);

    static bool isNewerVersion(const std::string& latest, const std::string& current);
    static int progressCallback(void* clientp, long long dltotal, long long dlnow,
                                long long ultotal, long long ulnow);

    mutable std::mutex m_mutex;
    UpdateInfo m_info;
    std::atomic<bool> m_busy{false};
    std::thread m_thread;
};
