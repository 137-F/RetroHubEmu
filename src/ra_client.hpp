#pragma once

#include <rc_client.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace retrohub {

struct RaAchievementItem {
    uint32_t id = 0;
    uint32_t points = 0;
    std::string title;
    std::string description;
    std::string progress;
    float measuredPercent = 0.0f;
    bool unlocked = false;
    bool hardcoreUnlocked = false;
    std::string bucketLabel;
};

struct RaToast {
    std::string title;
    std::string subtitle;
    double remainingSeconds = 4.5;
    bool isError = false;
};

class RaClient {
public:
    using ReadMemoryFunc = std::function<uint32_t(uint32_t address, uint8_t* buffer, uint32_t numBytes)>;
    using LogFunc = std::function<void(const std::string& line)>;
    using ResetGameFunc = std::function<void()>;

    RaClient();
    ~RaClient();

    RaClient(const RaClient&) = delete;
    RaClient& operator=(const RaClient&) = delete;

    void setReadMemoryCallback(ReadMemoryFunc cb);
    void setLogCallback(LogFunc cb);
    void setResetGameCallback(ResetGameFunc cb);
    void setHost(const std::string& hostUrl);
    void setHardcoreEnabled(bool enabled);
    bool isHardcoreEnabled() const { return hardcoreEnabled_; }

    void loginWithPassword(const std::string& username, const std::string& password);
    void loginWithToken(const std::string& username, const std::string& token);
    void logout();

    void identifyAndLoadGame(uint32_t rcSystemId, const std::filesystem::path& romPath);
    void unloadGame();
    void reset();

    void doFrame();
    void idle();
    void pumpCompletedRequests();

    bool isLoggedIn() const;
    bool isLoginPending() const { return loginPending_; }
    bool isGameLoaded() const;
    bool isGameLoadPending() const { return gameLoadPending_; }

    std::string username() const;
    std::string token() const;
    uint32_t userScore() const;
    std::string gameTitle() const;
    uint32_t gameId() const;
    std::string richPresence() const;
    std::string statusText() const;

    std::vector<RaAchievementItem> getAchievements() const;
    std::vector<RaToast> takeToasts();

    void pushToast(const std::string& title, const std::string& subtitle, double seconds = 4.5, bool isError = false);

private:
    struct PendingHttpResult {
        std::string body;
        int httpStatus = 0;
        rc_client_server_callback_t callback = nullptr;
        void* callbackData = nullptr;
    };

    static uint32_t sReadMemory(uint32_t address, uint8_t* buffer, uint32_t numBytes, rc_client_t* client);
    static void sServerCall(const rc_api_request_t* request, rc_client_server_callback_t callback, void* callbackData, rc_client_t* client);
    static void sEventHandler(const rc_client_event_t* event, rc_client_t* client);
    static void sLoginCallback(int result, const char* errorMessage, rc_client_t* client, void* userdata);
    static void sLoadGameCallback(int result, const char* errorMessage, rc_client_t* client, void* userdata);

    void handleServerCall(const rc_api_request_t* request, rc_client_server_callback_t callback, void* callbackData);
    void handleEvent(const rc_client_event_t* event);
    void setStatus(const std::string& text);
    void log(const std::string& line);

    rc_client_t* client_ = nullptr;
    bool hardcoreEnabled_ = false;
    std::atomic<bool> loginPending_{false};
    std::atomic<bool> gameLoadPending_{false};
    std::atomic<bool> shuttingDown_{false};
    std::atomic<int> activeRequests_{0};

    ReadMemoryFunc readMemoryCb_;
    LogFunc logCb_;
    ResetGameFunc resetGameCb_;

    mutable std::mutex mutex_;
    std::vector<PendingHttpResult> completedRequests_;
    std::vector<RaToast> toasts_;
    std::string statusText_ = "Desconectado";
    std::string cachedUsername_;
    std::string cachedToken_;
};

} // namespace retrohub
