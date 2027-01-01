#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace retrohub {

enum class SystemId {
    Unknown = 0,
    SNES,
    GBA,
    PS2,
    N3DS,
    PS3,
    Switch,
};

struct SystemInfo {
    SystemId id = SystemId::Unknown;
    std::string shortName;          // e.g. "SNES"
    std::string displayName;        // e.g. "Super Nintendo"
    std::string romSubdir;          // e.g. "snes"
    uint32_t rcSystemId = 0;        // RC_SYSTEM_* from rcheevos (0 if external/unsupported)
    bool raOfficiallyActive = true; // Whether live RA sets are rolled out
    std::string raStatusNote;       // Human-readable RA status note (PT-BR)
    std::vector<std::string> extensions;     // lowercase including dot
    std::vector<std::string> coreCandidates; // libretro base filenames or external exe names
    bool requiresBios = false;
    std::string biosHint;
    bool prefersHwRender = false;
    bool isExternalLauncher = false; // True for standalone emulators like RPCS3 (PS3)
};

struct GameEntry {
    SystemId system = SystemId::Unknown;
    std::string title;
    std::filesystem::path romPath;
    uintmax_t sizeBytes = 0;
};

const std::vector<SystemInfo>& getSupportedSystems();
const SystemInfo* findSystemInfo(SystemId id);
const SystemInfo* detectSystemForExtension(const std::filesystem::path& romPath);
std::string coreSharedLibExtension();
std::string executableExtension();
std::filesystem::path findCoreBinary(const SystemInfo& sys, const std::filesystem::path& coresDir);
std::filesystem::path findExternalEmulator(const SystemInfo& sys,
                                           const std::string& configuredPath,
                                           const std::filesystem::path& emulatorsDir);
std::vector<GameEntry> scanRomLibrary(const std::filesystem::path& romsRoot, SystemId filter = SystemId::Unknown);
bool hasPs2Bios(const std::filesystem::path& systemDir);
std::string formatFileSize(uintmax_t bytes);

} // namespace retrohub
