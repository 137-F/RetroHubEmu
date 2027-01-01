#pragma once

#include "systems.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace retrohub {

enum class GamePlayStatus {
    Backlog = 0,
    Playing = 1,
    Beaten = 2,
    Mastered = 3,
    Paused = 4,
};

std::string gamePlayStatusLabel(GamePlayStatus s);
std::string formatDuration(uint64_t seconds);
std::string formatRelativeDate(int64_t epoch);

struct GameStats {
    std::string key;
    SystemId system = SystemId::Unknown;
    std::string title;
    uint64_t totalPlaySeconds = 0;
    uint64_t longestSessionSeconds = 0;
    uint32_t sessionCount = 0;
    int64_t firstPlayedEpoch = 0;
    int64_t lastPlayedEpoch = 0;
    double avgFps = 0.0;
    double minFps = 0.0;
    double maxFps = 0.0;
    uint32_t achUnlocked = 0;
    uint32_t achTotal = 0;
    bool favorite = false;
    int rating = 0;
    GamePlayStatus status = GamePlayStatus::Backlog;
    std::string notes;

    double achievementPercent() const;
    double avgSessionSeconds() const;
};

struct SystemStatsBreakdown {
    SystemId system = SystemId::Unknown;
    uint32_t gameCount = 0;
    uint64_t totalPlaySeconds = 0;
    uint32_t totalSessions = 0;
    uint32_t favorites = 0;
};

struct LibraryStatsSummary {
    uint64_t totalPlaySeconds = 0;
    uint32_t totalSessions = 0;
    uint32_t favorites = 0;
    uint32_t beatenOrMastered = 0;
    double avgAchievementPercent = 0.0;
    uint32_t gamesWithAchData = 0;
    std::vector<SystemStatsBreakdown> bySystem;
};

class GameStatsStore {
public:
    static std::string makeKey(SystemId sys, const std::string& title);

    bool load(const std::filesystem::path& path);
    bool save(const std::filesystem::path& path) const;

    const GameStats* find(SystemId sys, const std::string& title) const;
    GameStats& getOrCreate(SystemId sys, const std::string& title);

    void recordExternalLaunch(SystemId sys, const std::string& title);
    void recordSessionEnd(SystemId sys,
                          const std::string& title,
                          uint64_t durationSeconds,
                          double avgFps,
                          double minFps,
                          double maxFps);
    void updateAchievements(SystemId sys, const std::string& title, uint32_t unlocked, uint32_t total);
    void toggleFavorite(SystemId sys, const std::string& title);
    void setRating(SystemId sys, const std::string& title, int stars);
    void setStatus(SystemId sys, const std::string& title, GamePlayStatus status);
    void setNotes(SystemId sys, const std::string& title, const std::string& notes);

    LibraryStatsSummary computeSummary(const std::vector<GameEntry>& library) const;
    bool exportCsv(const std::filesystem::path& path, const std::vector<GameEntry>& library) const;

private:
    std::unordered_map<std::string, GameStats> entries_;
};

} // namespace retrohub
