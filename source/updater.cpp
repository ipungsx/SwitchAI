#include "updater.hpp"
#include "config.hpp"
#include <curl/curl.h>
#include <jansson.h>
#ifdef __SWITCH__
#include <switch.h>
#endif
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <vector>

static size_t writeStrCb(void* contents, size_t size, size_t nmemb, void* userp) {
    size_t total = size * nmemb;
    static_cast<std::string*>(userp)->append(static_cast<char*>(contents), total);
    return total;
}

static size_t writeFileCb(void* ptr, size_t size, size_t nmemb, void* stream) {
    return std::fwrite(ptr, size, nmemb, static_cast<FILE*>(stream));
}

Updater::Updater() = default;

Updater::~Updater() {
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

UpdateInfo Updater::getInfo() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_info;
}

static std::vector<int> parseSemver(const std::string& raw) {
    std::string s = raw;
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s = s.substr(1);
    std::vector<int> parts;
    std::stringstream ss(s);
    std::string tok;
    while (std::getline(ss, tok, '.')) {
        int val = 0;
        std::sscanf(tok.c_str(), "%d", &val);
        parts.push_back(val);
    }
    while (parts.size() < 3) parts.push_back(0);
    return parts;
}

bool Updater::isNewerVersion(const std::string& latest, const std::string& current) {
    auto a = parseSemver(latest);
    auto b = parseSemver(current);
    for (size_t i = 0; i < 3; ++i) {
        if (a[i] != b[i]) return a[i] > b[i];
    }
    return false;
}

int Updater::progressCallback(void* clientp, long long dltotal, long long dlnow,
                              long long, long long) {
    if (dltotal > 0) {
        auto* self = static_cast<Updater*>(clientp);
        float p = static_cast<float>(dlnow) / static_cast<float>(dltotal);
        if (p < 0.0f) p = 0.0f;
        if (p > 1.0f) p = 1.0f;
        std::lock_guard<std::mutex> lock(self->m_mutex);
        self->m_info.progress = p;
    }
    return 0;
}

void Updater::checkForUpdates() {
    if (m_busy.load()) return;
    if (m_thread.joinable()) m_thread.join();

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_info.state = UpdateState::Checking;
        m_info.statusMessage = "Contacting GitHub Releases...";
        m_info.progress = 0.0f;
    }
    m_busy.store(true);
    m_thread = std::thread(&Updater::checkWorker, this);
}

void Updater::downloadAndInstall(const std::string& targetNroPath) {
    if (m_busy.load()) return;
    std::string url;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        url = m_info.downloadUrl;
        if (url.empty()) {
            m_info.state = UpdateState::Error;
            m_info.statusMessage = "No SwitchAI.nro asset found in the latest release.";
            return;
        }
        m_info.state = UpdateState::Downloading;
        m_info.statusMessage = "Downloading SwitchAI.nro...";
        m_info.progress = 0.0f;
    }
    if (m_thread.joinable()) m_thread.join();

    m_busy.store(true);
    m_thread = std::thread(&Updater::downloadWorker, this, url, targetNroPath);
}

void Updater::checkWorker() {
    std::string url = std::string("https://api.github.com/repos/") + SWITCHAI_REPO + "/releases/latest";
    std::string response;
    long httpCode = 0;

    CURL* curl = curl_easy_init();
    if (!curl) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_info.state = UpdateState::Error;
        m_info.statusMessage = "Failed to initialize network client.";
        m_busy.store(false);
        return;
    }

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Accept: application/vnd.github+json");
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeStrCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "SwitchAI-Updater/1.0");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 12L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 25L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);

    CURLcode res = curl_easy_perform(curl);
    if (res == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    std::lock_guard<std::mutex> lock(m_mutex);
    if (res != CURLE_OK) {
        m_info.state = UpdateState::Error;
        m_info.statusMessage = std::string("Network error: ") + curl_easy_strerror(res);
        m_busy.store(false);
        return;
    }

    if (httpCode == 404) {
        m_info.state = UpdateState::UpToDate;
        m_info.latestVersion = SWITCHAI_VERSION;
        m_info.statusMessage = "No releases published yet on GitHub.";
        m_busy.store(false);
        return;
    }

    if (httpCode < 200 || httpCode >= 300) {
        m_info.state = UpdateState::Error;
        m_info.statusMessage = "GitHub API returned HTTP " + std::to_string(httpCode);
        m_busy.store(false);
        return;
    }

    json_error_t jerr;
    json_t* root = json_loads(response.c_str(), 0, &jerr);
    if (!root || !json_is_object(root)) {
        if (root) json_decref(root);
        m_info.state = UpdateState::Error;
        m_info.statusMessage = "Invalid JSON response from GitHub.";
        m_busy.store(false);
        return;
    }

    const char* tag  = json_string_value(json_object_get(root, "tag_name"));
    const char* name = json_string_value(json_object_get(root, "name"));
    const char* body = json_string_value(json_object_get(root, "body"));

    m_info.latestVersion = tag ? tag : SWITCHAI_VERSION;
    m_info.releaseName   = name ? name : m_info.latestVersion;
    m_info.releaseNotes  = body ? body : "No release notes provided.";
    m_info.downloadUrl.clear();

    json_t* assets = json_object_get(root, "assets");
    if (json_is_array(assets)) {
        size_t n = json_array_size(assets);
        for (size_t i = 0; i < n; ++i) {
            json_t* a = json_array_get(assets, i);
            const char* aname = json_string_value(json_object_get(a, "name"));
            const char* aurl  = json_string_value(json_object_get(a, "browser_download_url"));
            if (aname && aurl) {
                std::string sname = aname;
                if (sname.size() >= 4 && sname.substr(sname.size() - 4) == ".nro") {
                    m_info.downloadUrl = aurl;
                    break;
                }
            }
        }
    }
    json_decref(root);

    if (isNewerVersion(m_info.latestVersion, SWITCHAI_VERSION)) {
        m_info.state = UpdateState::UpdateAvailable;
        m_info.statusMessage = "New version " + m_info.latestVersion + " is available!";
    } else {
        m_info.state = UpdateState::UpToDate;
        m_info.statusMessage = "You are running the latest version (v" + std::string(SWITCHAI_VERSION) + ").";
    }
    m_busy.store(false);
}

void Updater::downloadWorker(std::string url, std::string targetPath) {
    ConfigStore::ensureDirectories();
    std::string destPath = targetPath.empty() ? "sdmc:/switch/SwitchAI/SwitchAI.nro" : targetPath;
    std::string tmpPath  = destPath + ".tmp";

    FILE* fp = std::fopen(tmpPath.c_str(), "wb");
    if (!fp) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_info.state = UpdateState::Error;
        m_info.statusMessage = "Could not create temporary file on SD card.";
        m_busy.store(false);
        return;
    }

    CURL* curl = curl_easy_init();
    long httpCode = 0;
    CURLcode res = CURLE_FAILED_INIT;
    if (curl) {
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeFileCb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "SwitchAI-Updater/1.0");
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, Updater::progressCallback);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 180L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);

        res = curl_easy_perform(curl);
        if (res == CURLE_OK) {
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
        }
        curl_easy_cleanup(curl);
    }
    std::fclose(fp);

    if (res != CURLE_OK || httpCode < 200 || httpCode >= 300) {
        std::remove(tmpPath.c_str());
        std::lock_guard<std::mutex> lock(m_mutex);
        m_info.state = UpdateState::Error;
        m_info.statusMessage = (res != CURLE_OK)
                                   ? (std::string("Download failed: ") + curl_easy_strerror(res))
                                   : ("Download HTTP error: " + std::to_string(httpCode));
        m_busy.store(false);
        return;
    }

    // Verify downloaded file has valid Nintendo Switch NRO0 header at offset 0x10
    bool validNro = false;
    {
        std::ifstream check(tmpPath, std::ios::binary);
        char hdr[24] = {0};
        if (check.read(hdr, sizeof(hdr))) {
            validNro = (std::memcmp(hdr + 16, "NRO0", 4) == 0);
        }
    }

    if (!validNro) {
        std::remove(tmpPath.c_str());
        std::lock_guard<std::mutex> lock(m_mutex);
        m_info.state = UpdateState::Error;
        m_info.statusMessage = "Downloaded file failed NRO integrity check.";
        m_busy.store(false);
        return;
    }

#ifdef __SWITCH__
    // Ensure RomFS is unmounted so Horizon OS does not hold a read lock on the running .nro
    romfsExit();
#endif

    bool replaced = false;
    std::remove(destPath.c_str());
    if (std::rename(tmpPath.c_str(), destPath.c_str()) == 0) {
        replaced = true;
    } else {
        // Fallback: copy binary in-place if rename fails across filesystem boundaries
        std::ifstream src(tmpPath, std::ios::binary);
        std::ofstream dst(destPath, std::ios::binary | std::ios::trunc);
        if (src.is_open() && dst.is_open()) {
            dst << src.rdbuf();
            dst.flush();
            replaced = dst.good();
        }
        std::remove(tmpPath.c_str());
    }

    if (!replaced) {
        std::remove(tmpPath.c_str());
        std::lock_guard<std::mutex> lock(m_mutex);
        m_info.state = UpdateState::Error;
        m_info.statusMessage = std::string("Failed to replace ") + destPath + " (" + std::strerror(errno) + ").";
        m_busy.store(false);
        return;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    m_info.progress = 1.0f;
    m_info.state = UpdateState::Installed;
    m_info.statusMessage = "Updated successfully! Please relaunch SwitchAI from Homebrew Menu.";
    m_busy.store(false);
}
