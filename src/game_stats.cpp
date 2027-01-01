#include "game_stats.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace retrohub {

namespace {

std::string trim(const std::string& str) {
    const size_t first = str.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    const size_t last = str.find_last_not_of(" \t\r\n");
    return str.substr(first, last - first + 1);
}

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string systemKeyPrefix(SystemId sys) {
    switch (sys) {
        case SystemId::SNES: return "SNES";
        case SystemId::GBA:  return "GBA";
        case SystemId::PS2:  return "PS2";
        case SystemId::N3DS: return "3DS";
        case SystemId::PS3:    return "PS3";
        case SystemId::Switch: return "SWITCH";
        case SystemId::Unknown:
        default:               return "UNKNOWN";
    }
}

SystemId parseSystemId(const std::string& s) {
    const std::string lower = toLowerAscii(trim(s));
    if (lower == "snes") return SystemId::SNES;
    if (lower == "gba") return SystemId::GBA;
    if (lower == "ps2") return SystemId::PS2;
    if (lower == "3ds" || lower == "n3ds") return SystemId::N3DS;
    if (lower == "ps3") return SystemId::PS3;
    if (lower == "switch" || lower == "ns" || lower == "nx") return SystemId::Switch;
    return SystemId::Unknown;
}

int64_t currentEpochSeconds() {
    return static_cast<int64_t>(std::time(nullptr));
}

bool toLocalTime(std::time_t t, std::tm& out) {
#if defined(_WIN32)
    return localtime_s(&out, &t) == 0;
#else
    return localtime_r(&t, &out) != nullptr;
#endif
}

std::time_t localMidnight(const std::tm& tmVal) {
    std::tm copy = tmVal;
    copy.tm_hour = 0;
    copy.tm_min = 0;
    copy.tm_sec = 0;
    copy.tm_isdst = -1;
    return std::mktime(&copy);
}

std::string escapeIni(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '[':  out += "\\["; break;
            case ']':  out += "\\]"; break;
            default:   out.push_back(c); break;
        }
    }
    return out;
}

std::string unescapeIni(const std::string& escaped) {
    std::string out;
    out.reserve(escaped.size());
    for (size_t i = 0; i < escaped.size(); ++i) {
        if (escaped[i] == '\\' && i + 1 < escaped.size()) {
            const char next = escaped[++i];
            switch (next) {
                case '\\': out.push_back('\\'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case '[':  out.push_back('['); break;
                case ']':  out.push_back(']'); break;
                default:   out.push_back(next); break;
            }
        } else {
            out.push_back(escaped[i]);
        }
    }
    return out;
}

std::string csvEscape(const std::string& field) {
    const bool needsQuotes = field.find_first_of(",\"\r\n") != std::string::npos;
    if (!needsQuotes) {
        return field;
    }
    std::string out;
    out.reserve(field.size() + 2);
    out.push_back('"');
    for (char c : field) {
        if (c == '"') {
            out += "\"\"";
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
    return out;
}

bool parseBool(const std::string& val, bool fallback) {
    const std::string lower = toLowerAscii(trim(val));
    if (lower == "1" || lower == "true" || lower == "yes") return true;
    if (lower == "0" || lower == "false" || lower == "no") return false;
    return fallback;
}

uint64_t parseU64(const std::string& val, uint64_t fallback) {
    try {
        size_t idx = 0;
        const unsigned long long v = std::stoull(val, &idx);
        return idx > 0 ? static_cast<uint64_t>(v) : fallback;
    } catch (...) {
        return fallback;
    }
}

uint32_t parseU32(const std::string& val, uint32_t fallback) {
    try {
        size_t idx = 0;
        const unsigned long v = std::stoul(val, &idx);
        return idx > 0 ? static_cast<uint32_t>(v) : fallback;
    } catch (...) {
        return fallback;
    }
}

int64_t parseI64(const std::string& val, int64_t fallback) {
    try {
        size_t idx = 0;
        const long long v = std::stoll(val, &idx);
        return idx > 0 ? static_cast<int64_t>(v) : fallback;
    } catch (...) {
        return fallback;
    }
}

int parseInt(const std::string& val, int fallback) {
    try {
        size_t idx = 0;
        const int v = std::stoi(val, &idx);
        return idx > 0 ? v : fallback;
    } catch (...) {
        return fallback;
    }
}

double parseDouble(const std::string& val, double fallback) {
    try {
        size_t idx = 0;
        const double v = std::stod(val, &idx);
        return idx > 0 ? v : fallback;
    } catch (...) {
        return fallback;
    }
}

std::string formatDouble(double v, int precision = 2) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(precision) << v;
    return oss.str();
}

GamePlayStatus clampStatus(int raw) {
    const int clamped = std::clamp(raw, static_cast<int>(GamePlayStatus::Backlog),
                                        static_cast<int>(GamePlayStatus::Paused));
    return static_cast<GamePlayStatus>(clamped);
}

void ensureParentDir(const std::filesystem::path& path) {
    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
    }
}

} // namespace

std::string gamePlayStatusLabel(GamePlayStatus s) {
    switch (s) {
        case GamePlayStatus::Backlog:  return "Backlog";
        case GamePlayStatus::Playing:  return "Jogando";
        case GamePlayStatus::Beaten:   return "Zerado";
        case GamePlayStatus::Mastered: return "Platinado";
        case GamePlayStatus::Paused:   return "Pausado";
        default:                       return "Backlog";
    }
}

std::string formatDuration(uint64_t seconds) {
    const uint64_t totalMinutes = seconds / 60;
    const uint64_t hours = totalMinutes / 60;
    const uint64_t minutes = totalMinutes % 60;
    if (hours == 0) {
        return std::to_string(minutes) + "m";
    }
    return std::to_string(hours) + "h " + std::to_string(minutes) + "m";
}

std::string formatRelativeDate(int64_t epoch) {
    if (epoch <= 0) {
        return "Nunca";
    }

    const std::time_t targetTime = static_cast<std::time_t>(epoch);
    const std::time_t nowTime = std::time(nullptr);
    std::tm targetTm{};
    std::tm nowTm{};
    if (!toLocalTime(targetTime, targetTm) || !toLocalTime(nowTime, nowTm)) {
        return "Nunca";
    }

    const std::time_t targetMidnight = localMidnight(targetTm);
    const std::time_t nowMidnight = localMidnight(nowTm);
    if (targetMidnight != static_cast<std::time_t>(-1) &&
        nowMidnight != static_cast<std::time_t>(-1)) {
        const double diffSeconds = std::difftime(nowMidnight, targetMidnight);
        const long long diffDays = static_cast<long long>((diffSeconds >= 0.0 ? diffSeconds + 43200.0 : diffSeconds - 43200.0) / 86400.0);
        if (diffDays == 0) {
            return "Hoje";
        }
        if (diffDays == 1) {
            return "Ontem";
        }
        if (diffDays > 1 && diffDays < 30) {
            return "Ha " + std::to_string(diffDays) + " dias";
        }
    }

    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02d/%02d/%04d",
                  targetTm.tm_mday,
                  targetTm.tm_mon + 1,
                  targetTm.tm_year + 1900);
    return std::string(buf);
}

double GameStats::achievementPercent() const {
    if (achTotal == 0) {
        return 0.0;
    }
    const double pct = (static_cast<double>(achUnlocked) * 100.0) / static_cast<double>(achTotal);
    return std::clamp(pct, 0.0, 100.0);
}

double GameStats::avgSessionSeconds() const {
    if (sessionCount == 0) {
        return 0.0;
    }
    return static_cast<double>(totalPlaySeconds) / static_cast<double>(sessionCount);
}

std::string GameStatsStore::makeKey(SystemId sys, const std::string& title) {
    return systemKeyPrefix(sys) + ":" + toLowerAscii(trim(title));
}

bool GameStatsStore::load(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in.is_open()) {
        return false;
    }

    entries_.clear();
    GameStats current;
    bool inSection = false;

    auto commitCurrent = [&]() {
        if (!inSection) {
            return;
        }
        if (current.key.empty()) {
            current.key = makeKey(current.system, current.title);
        }
        if (!current.key.empty()) {
            current.rating = std::clamp(current.rating, 0, 5);
            entries_[current.key] = std::move(current);
        }
        current = GameStats{};
        inSection = false;
    };

    std::string line;
    while (std::getline(in, line)) {
        const std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';') {
            continue;
        }
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            commitCurrent();
            current = GameStats{};
            current.key = unescapeIni(trimmed.substr(1, trimmed.size() - 2));
            inSection = true;
            continue;
        }
        if (!inSection) {
            continue;
        }
        const size_t eq = trimmed.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string k = trim(trimmed.substr(0, eq));
        const std::string v = trim(trimmed.substr(eq + 1));

        if (k == "key") current.key = unescapeIni(v);
        else if (k == "system") current.system = parseSystemId(v);
        else if (k == "title") current.title = unescapeIni(v);
        else if (k == "total_play_seconds") current.totalPlaySeconds = parseU64(v, 0);
        else if (k == "longest_session_seconds") current.longestSessionSeconds = parseU64(v, 0);
        else if (k == "session_count") current.sessionCount = parseU32(v, 0);
        else if (k == "first_played_epoch") current.firstPlayedEpoch = parseI64(v, 0);
        else if (k == "last_played_epoch") current.lastPlayedEpoch = parseI64(v, 0);
        else if (k == "avg_fps") current.avgFps = parseDouble(v, 0.0);
        else if (k == "min_fps") current.minFps = parseDouble(v, 0.0);
        else if (k == "max_fps") current.maxFps = parseDouble(v, 0.0);
        else if (k == "ach_unlocked") current.achUnlocked = parseU32(v, 0);
        else if (k == "ach_total") current.achTotal = parseU32(v, 0);
        else if (k == "favorite") current.favorite = parseBool(v, false);
        else if (k == "rating") current.rating = std::clamp(parseInt(v, 0), 0, 5);
        else if (k == "status") current.status = clampStatus(parseInt(v, 0));
        else if (k == "notes") current.notes = unescapeIni(v);
    }

    commitCurrent();
    return true;
}

bool GameStatsStore::save(const std::filesystem::path& path) const {
    ensureParentDir(path);
    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }

    std::vector<const GameStats*> ordered;
    ordered.reserve(entries_.size());
    for (const auto& kv : entries_) {
        ordered.push_back(&kv.second);
    }
    std::sort(ordered.begin(), ordered.end(), [](const GameStats* a, const GameStats* b) {
        return a->key < b->key;
    });

    out << "# RetroHubEmu Game Statistics\n\n";
    for (const GameStats* s : ordered) {
        out << "[" << escapeIni(s->key) << "]\n";
        out << "key = " << escapeIni(s->key) << "\n";
        out << "system = " << systemKeyPrefix(s->system) << "\n";
        out << "title = " << escapeIni(s->title) << "\n";
        out << "total_play_seconds = " << s->totalPlaySeconds << "\n";
        out << "longest_session_seconds = " << s->longestSessionSeconds << "\n";
        out << "session_count = " << s->sessionCount << "\n";
        out << "first_played_epoch = " << s->firstPlayedEpoch << "\n";
        out << "last_played_epoch = " << s->lastPlayedEpoch << "\n";
        out << "avg_fps = " << formatDouble(s->avgFps) << "\n";
        out << "min_fps = " << formatDouble(s->minFps) << "\n";
        out << "max_fps = " << formatDouble(s->maxFps) << "\n";
        out << "ach_unlocked = " << s->achUnlocked << "\n";
        out << "ach_total = " << s->achTotal << "\n";
        out << "favorite = " << (s->favorite ? "true" : "false") << "\n";
        out << "rating = " << std::clamp(s->rating, 0, 5) << "\n";
        out << "status = " << static_cast<int>(s->status) << "\n";
        out << "notes = " << escapeIni(s->notes) << "\n\n";
    }

    return out.good();
}

const GameStats* GameStatsStore::find(SystemId sys, const std::string& title) const {
    const std::string key = makeKey(sys, title);
    const auto it = entries_.find(key);
    if (it == entries_.end()) {
        return nullptr;
    }
    return &it->second;
}

GameStats& GameStatsStore::getOrCreate(SystemId sys, const std::string& title) {
    const std::string key = makeKey(sys, title);
    auto it = entries_.find(key);
    if (it != entries_.end()) {
        return it->second;
    }
    GameStats fresh;
    fresh.key = key;
    fresh.system = sys;
    fresh.title = title;
    return entries_.emplace(key, std::move(fresh)).first->second;
}

void GameStatsStore::recordExternalLaunch(SystemId sys, const std::string& title) {
    GameStats& s = getOrCreate(sys, title);
    const int64_t now = currentEpochSeconds();
    s.sessionCount += 1;
    if (s.firstPlayedEpoch == 0) {
        s.firstPlayedEpoch = now;
    }
    s.lastPlayedEpoch = now;
}

void GameStatsStore::recordSessionEnd(SystemId sys,
                                      const std::string& title,
                                      uint64_t durationSeconds,
                                      double avgFps,
                                      double minFps,
                                      double maxFps) {
    GameStats& s = getOrCreate(sys, title);
    const int64_t now = currentEpochSeconds();
    if (s.firstPlayedEpoch == 0) {
        s.firstPlayedEpoch = now;
    }
    s.lastPlayedEpoch = now;

    const uint64_t prevTotalSeconds = s.totalPlaySeconds;
    s.totalPlaySeconds += durationSeconds;
    s.longestSessionSeconds = std::max(s.longestSessionSeconds, durationSeconds);
    s.sessionCount += 1;

    if (avgFps > 0.0) {
        if (s.avgFps <= 0.0 || prevTotalSeconds == 0) {
            s.avgFps = avgFps;
        } else if (durationSeconds > 0) {
            const double prevWeight = static_cast<double>(prevTotalSeconds);
            const double currWeight = static_cast<double>(durationSeconds);
            s.avgFps = (s.avgFps * prevWeight + avgFps * currWeight) / (prevWeight + currWeight);
        } else {
            s.avgFps = (s.avgFps + avgFps) * 0.5;
        }
    }

    if (minFps > 0.0) {
        if (s.minFps <= 0.0) {
            s.minFps = minFps;
        } else {
            s.minFps = std::min(s.minFps, minFps);
        }
    }

    if (maxFps > 0.0) {
        s.maxFps = std::max(s.maxFps, maxFps);
    }
}

void GameStatsStore::updateAchievements(SystemId sys, const std::string& title, uint32_t unlocked, uint32_t total) {
    GameStats& s = getOrCreate(sys, title);
    s.achTotal = total;
    s.achUnlocked = (total > 0) ? std::min(unlocked, total) : 0;
}

void GameStatsStore::toggleFavorite(SystemId sys, const std::string& title) {
    GameStats& s = getOrCreate(sys, title);
    s.favorite = !s.favorite;
}

void GameStatsStore::setRating(SystemId sys, const std::string& title, int stars) {
    GameStats& s = getOrCreate(sys, title);
    s.rating = std::clamp(stars, 0, 5);
}

void GameStatsStore::setStatus(SystemId sys, const std::string& title, GamePlayStatus status) {
    GameStats& s = getOrCreate(sys, title);
    s.status = clampStatus(static_cast<int>(status));
}

void GameStatsStore::setNotes(SystemId sys, const std::string& title, const std::string& notes) {
    GameStats& s = getOrCreate(sys, title);
    s.notes = notes;
}

LibraryStatsSummary GameStatsStore::computeSummary(const std::vector<GameEntry>& library) const {
    LibraryStatsSummary summary;
    std::unordered_map<int, size_t> sysIndex;
    double achPctSum = 0.0;

    for (const GameEntry& entry : library) {
        const int sysKey = static_cast<int>(entry.system);
        auto idxIt = sysIndex.find(sysKey);
        if (idxIt == sysIndex.end()) {
            const size_t newIdx = summary.bySystem.size();
            sysIndex.emplace(sysKey, newIdx);
            SystemStatsBreakdown bd;
            bd.system = entry.system;
            summary.bySystem.push_back(bd);
            idxIt = sysIndex.find(sysKey);
        }
        SystemStatsBreakdown& bd = summary.bySystem[idxIt->second];
        bd.gameCount += 1;

        const GameStats* s = find(entry.system, entry.title);
        if (!s) {
            continue;
        }

        summary.totalPlaySeconds += s->totalPlaySeconds;
        summary.totalSessions += s->sessionCount;
        bd.totalPlaySeconds += s->totalPlaySeconds;
        bd.totalSessions += s->sessionCount;

        if (s->favorite) {
            summary.favorites += 1;
            bd.favorites += 1;
        }
        if (s->status == GamePlayStatus::Beaten || s->status == GamePlayStatus::Mastered) {
            summary.beatenOrMastered += 1;
        }
        if (s->achTotal > 0) {
            achPctSum += s->achievementPercent();
            summary.gamesWithAchData += 1;
        }
    }

    if (summary.gamesWithAchData > 0) {
        summary.avgAchievementPercent = achPctSum / static_cast<double>(summary.gamesWithAchData);
    }

    std::sort(summary.bySystem.begin(), summary.bySystem.end(),
              [](const SystemStatsBreakdown& a, const SystemStatsBreakdown& b) {
                  return static_cast<int>(a.system) < static_cast<int>(b.system);
              });

    return summary;
}

bool GameStatsStore::exportCsv(const std::filesystem::path& path, const std::vector<GameEntry>& library) const {
    ensureParentDir(path);
    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }

    out << "System,Title,RomPath,Status,Favorite,Rating,TotalPlaySeconds,TotalPlayFormatted,"
        << "Sessions,LongestSessionSeconds,AvgSessionSeconds,FirstPlayedEpoch,LastPlayedEpoch,"
        << "LastPlayedRelative,AvgFps,MinFps,MaxFps,AchUnlocked,AchTotal,AchPercent,Notes\n";

    for (const GameEntry& entry : library) {
        const GameStats* s = find(entry.system, entry.title);
        const GameStats empty;
        const GameStats& st = s ? *s : empty;

        out << csvEscape(systemKeyPrefix(entry.system)) << ','
            << csvEscape(entry.title) << ','
            << csvEscape(entry.romPath.string()) << ','
            << csvEscape(gamePlayStatusLabel(st.status)) << ','
            << (st.favorite ? "true" : "false") << ','
            << st.rating << ','
            << st.totalPlaySeconds << ','
            << csvEscape(formatDuration(st.totalPlaySeconds)) << ','
            << st.sessionCount << ','
            << st.longestSessionSeconds << ','
            << formatDouble(st.avgSessionSeconds(), 1) << ','
            << st.firstPlayedEpoch << ','
            << st.lastPlayedEpoch << ','
            << csvEscape(formatRelativeDate(st.lastPlayedEpoch)) << ','
            << formatDouble(st.avgFps, 2) << ','
            << formatDouble(st.minFps, 2) << ','
            << formatDouble(st.maxFps, 2) << ','
            << st.achUnlocked << ','
            << st.achTotal << ','
            << formatDouble(st.achievementPercent(), 1) << ','
            << csvEscape(st.notes) << '\n';
    }

    return out.good();
}

} // namespace retrohub
