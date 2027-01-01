#pragma once

#include "systems.hpp"

#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace retrohub {

struct DownloadNotification {
    std::string title;
    std::string subtitle;
    bool isError = false;
};

class CoreDownloader {
public:
    using LogFunc = std::function<void(const std::string& line)>;

    CoreDownloader() = default;
    ~CoreDownloader();

    CoreDownloader(const CoreDownloader&) = delete;
    CoreDownloader& operator=(const CoreDownloader&) = delete;

    static std::string buildCoreDownloadUrl(const std::string& coreBaseName);
    static std::string preferredCoreName(SystemId id);
    static std::string rpcs3LatestApiUrl();
    static std::string edenLatestApiUrl();
    static bool extractZipFile(const std::filesystem::path& zipPath,
                               const std::filesystem::path& destDir,
                               std::string& outError);

    void setLogCallback(LogFunc cb);

    bool isDownloading() const { return busy_.load(); }
    float progress() const { return progress_.load(); }
    std::string statusText() const;

    void downloadCoreAsync(const SystemInfo& sys, const std::filesystem::path& coresDir);
    void downloadAllMissingAsync(const std::filesystem::path& coresDir);
    void downloadRpcs3Async(const std::filesystem::path& emulatorsDir);
    void downloadEdenAsync(const std::filesystem::path& emulatorsDir);

    std::vector<DownloadNotification> takeNotifications();

private:
    bool downloadAndExtractOne(const SystemInfo& sys, const std::filesystem::path& coresDir,
                               int itemIndex, int itemCount, std::string& outError);
    void setStatus(const std::string& text);
    void pushNotification(const std::string& title, const std::string& subtitle, bool isError);
    void log(const std::string& line);

    std::atomic<bool> busy_{false};
    std::atomic<bool> shuttingDown_{false};
    std::atomic<float> progress_{0.0f};
    mutable std::mutex mutex_;
    LogFunc logCb_;
    std::string statusText_ = "Pronto para baixar cores oficiais do Libretro Buildbot.";
    std::vector<DownloadNotification> notifications_;
};

} // namespace retrohub
