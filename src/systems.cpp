#include "systems.hpp"

#include <rc_systems.h>

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <sstream>

namespace retrohub {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

const std::vector<SystemInfo> kSystems = {
    {
        SystemId::SNES,
        "SNES",
        "Super Nintendo",
        "snes",
        RC_SYSTEM_SUPER_NINTENDO,
        true,
        "RetroAchievements ativo (suporte completo).",
        {".sfc", ".smc", ".swc", ".fig", ".bs", ".zip"},
        {"snes9x_libretro", "bsnes_libretro", "bsnes_mercury_balanced_libretro", "snes9x2010_libretro"},
        false,
        "",
        false,
    },
    {
        SystemId::GBA,
        "GBA",
        "Game Boy Advance",
        "gba",
        RC_SYSTEM_GAMEBOY_ADVANCE,
        true,
        "RetroAchievements ativo (suporte completo).",
        {".gba", ".agb", ".bin", ".zip"},
        {"mgba_libretro", "vba_next_libretro", "vbam_libretro", "gpsp_libretro"},
        false,
        "BIOS opcional (gba_bios.bin em system/).",
        false,
    },
    {
        SystemId::PS2,
        "PS2",
        "PlayStation 2",
        "ps2",
        RC_SYSTEM_PLAYSTATION_2,
        true,
        "RetroAchievements ativo (requer BIOS e renderizacao OpenGL/Vulkan).",
        {".iso", ".chd", ".cso", ".bin", ".mdf", ".gz", ".elf"},
        {"pcsx2_libretro", "lrps2_libretro", "pcee2_libretro", "play_libretro"},
        true,
        "Coloque a BIOS do PS2 (ex.: scph39001.bin) em system/pcsx2/bios/ ou system/.",
        true,
    },
    {
        SystemId::N3DS,
        "3DS",
        "Nintendo 3DS",
        "3ds",
        RC_SYSTEM_NINTENDO_3DS,
        false,
        "rcheevos ja tem ID/estrutura para 3DS, mas os sets oficiais aguardam rollout do RetroAchievements.",
        {".3ds", ".cci", ".cxi", ".cia", ".3dsx", ".app"},
        {"azahar_libretro", "citra_libretro", "citra2018_libretro", "lime3ds_libretro"},
        false,
        "Arquivos de sistema/chaves AES (se exigidos pelo jogo) em system/Azahar/ ou system/Citra/.",
        true,
    },
    {
        SystemId::Wii,
        "Wii",
        "Nintendo Wii",
        "wii",
        RC_SYSTEM_WII,
        true,
        "RetroAchievements ativo para Wii (ISO/RVZ recomendados). Nota: o RA suporta oficialmente o Dolphin standalone; no core dolphin_libretro pode haver diferencas.",
        {".wbfs", ".rvz", ".gcz", ".wia", ".ciso", ".iso", ".dol", ".elf", ".wad", ".m3u"},
        {"dolphin_libretro"},
        false,
        "Opcional: coloque a pasta Sys do Dolphin em system/dolphin-emu/Sys/ para recursos extras.",
        true,
    },
};

} // namespace

const std::vector<SystemInfo>& getSupportedSystems() {
    return kSystems;
}

const SystemInfo* findSystemInfo(SystemId id) {
    for (const auto& sys : kSystems) {
        if (sys.id == id) {
            return &sys;
        }
    }
    return nullptr;
}

const SystemInfo* detectSystemForExtension(const std::filesystem::path& romPath) {
    const std::string ext = toLower(romPath.extension().string());
    if (ext.empty()) {
        return nullptr;
    }

    // Disambiguate using parent directory name first (useful for .zip / .bin / .iso / .elf)
    std::filesystem::path cur = romPath.parent_path();
    for (int depth = 0; depth < 4 && !cur.empty(); ++depth) {
        const std::string dirName = toLower(cur.filename().string());
        for (const auto& sys : kSystems) {
            if (dirName == sys.romSubdir) {
                for (const auto& allowed : sys.extensions) {
                    if (ext == allowed) {
                        return &sys;
                    }
                }
            }
        }
        cur = cur.parent_path();
    }

    for (const auto& sys : kSystems) {
        for (const auto& allowed : sys.extensions) {
            if (ext == allowed && ext != ".zip" && ext != ".bin") {
                return &sys;
            }
        }
    }

    // Fallback for .zip / .bin outside named folder
    for (const auto& sys : kSystems) {
        for (const auto& allowed : sys.extensions) {
            if (ext == allowed) {
                return &sys;
            }
        }
    }
    return nullptr;
}

std::string coreSharedLibExtension() {
#if defined(_WIN32)
    return ".dll";
#elif defined(__APPLE__)
    return ".dylib";
#else
    return ".so";
#endif
}

std::filesystem::path findCoreBinary(const SystemInfo& sys, const std::filesystem::path& coresDir) {
    const std::string ext = coreSharedLibExtension();
    std::error_code ec;
    if (!std::filesystem::exists(coresDir, ec)) {
        return {};
    }

    for (const auto& candidate : sys.coreCandidates) {
        const auto direct = coresDir / (candidate + ext);
        if (std::filesystem::is_regular_file(direct, ec)) {
            return direct;
        }
        const auto withLibPrefix = coresDir / ("lib" + candidate + ext);
        if (std::filesystem::is_regular_file(withLibPrefix, ec)) {
            return withLibPrefix;
        }
    }
    return {};
}

std::vector<GameEntry> scanRomLibrary(const std::filesystem::path& romsRoot, SystemId filter) {
    std::vector<GameEntry> entries;
    std::error_code ec;
    if (!std::filesystem::exists(romsRoot, ec)) {
        return entries;
    }

    for (const auto& sys : kSystems) {
        if (filter != SystemId::Unknown && sys.id != filter) {
            continue;
        }
        const auto sysDir = romsRoot / sys.romSubdir;
        if (!std::filesystem::exists(sysDir, ec) || !std::filesystem::is_directory(sysDir, ec)) {
            continue;
        }
        for (const auto& item : std::filesystem::recursive_directory_iterator(sysDir, ec)) {
            if (ec || !item.is_regular_file(ec)) {
                continue;
            }
            const std::string ext = toLower(item.path().extension().string());

            bool matches = false;
            for (const auto& allowed : sys.extensions) {
                if (ext == allowed) {
                    matches = true;
                    break;
                }
            }
            if (!matches) {
                continue;
            }
            GameEntry entry;
            entry.system = sys.id;
            entry.romPath = item.path();
            entry.title = item.path().stem().string();
            entry.sizeBytes = item.file_size(ec);
            entries.push_back(std::move(entry));
        }
    }

    std::sort(entries.begin(), entries.end(), [](const GameEntry& a, const GameEntry& b) {
        if (a.system != b.system) {
            return static_cast<int>(a.system) < static_cast<int>(b.system);
        }
        return toLower(a.title) < toLower(b.title);
    });
    return entries;
}

bool hasPs2Bios(const std::filesystem::path& systemDir) {
    const std::vector<std::filesystem::path> dirsToCheck = {
        systemDir / "pcsx2" / "bios",
        systemDir / "PCSX2" / "bios",
        systemDir,
    };
    std::error_code ec;
    for (const auto& dir : dirsToCheck) {
        if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
            continue;
        }
        for (const auto& item : std::filesystem::directory_iterator(dir, ec)) {
            if (ec || !item.is_regular_file(ec)) {
                continue;
            }
            const std::string name = toLower(item.path().filename().string());
            const std::string ext = toLower(item.path().extension().string());
            if ((name.find("scph") != std::string::npos || name.find("ps2") != std::string::npos) &&
                (ext == ".bin" || ext == ".rom0")) {
                return true;
            }
        }
    }
    return false;
}

std::string formatFileSize(uintmax_t bytes) {
    const char* units[] = {"B", "KB", "MB", "GB"};
    double value = static_cast<double>(bytes);
    size_t unit = 0;
    while (value >= 1024.0 && unit < 3) {
        value /= 1024.0;
        ++unit;
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(unit == 0 ? 0 : 1) << value << " " << units[unit];
    return oss.str();
}

} // namespace retrohub
