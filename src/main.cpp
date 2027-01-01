#include "app.hpp"
#include "config.hpp"
#include "core_downloader.hpp"
#include "game_stats.hpp"
#include "ra_client.hpp"
#include "rpcs3_config.hpp"
#include "systems.hpp"

#include <zlib.h>

#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

void appendU16LE(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void appendU32LE(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

bool writeDeflateZip(const std::filesystem::path& zipPath,
                     const std::string& entryName,
                     const std::string& payload) {
    std::vector<uint8_t> compressed(payload.size() + 64);
    z_stream zs{};
    if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        return false;
    }
    zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(payload.data()));
    zs.avail_in = static_cast<uInt>(payload.size());
    zs.next_out = compressed.data();
    zs.avail_out = static_cast<uInt>(compressed.size());
    const int dret = deflate(&zs, Z_FINISH);
    const size_t compSize = zs.total_out;
    deflateEnd(&zs);
    if (dret != Z_STREAM_END) {
        return false;
    }
    compressed.resize(compSize);

    const uint32_t crc = static_cast<uint32_t>(
        crc32(0L, reinterpret_cast<const Bytef*>(payload.data()), static_cast<uInt>(payload.size())));

    std::vector<uint8_t> zip;
    // Local file header
    appendU32LE(zip, 0x04034b50U);
    appendU16LE(zip, 20);
    appendU16LE(zip, 0);
    appendU16LE(zip, 8); // DEFLATE
    appendU16LE(zip, 0);
    appendU16LE(zip, 0);
    appendU32LE(zip, crc);
    appendU32LE(zip, static_cast<uint32_t>(compSize));
    appendU32LE(zip, static_cast<uint32_t>(payload.size()));
    appendU16LE(zip, static_cast<uint16_t>(entryName.size()));
    appendU16LE(zip, 0);
    zip.insert(zip.end(), entryName.begin(), entryName.end());
    zip.insert(zip.end(), compressed.begin(), compressed.end());

    const uint32_t cdOffset = static_cast<uint32_t>(zip.size());
    // Central directory header
    appendU32LE(zip, 0x02014b50U);
    appendU16LE(zip, 20);
    appendU16LE(zip, 20);
    appendU16LE(zip, 0);
    appendU16LE(zip, 8); // DEFLATE
    appendU16LE(zip, 0);
    appendU16LE(zip, 0);
    appendU32LE(zip, crc);
    appendU32LE(zip, static_cast<uint32_t>(compSize));
    appendU32LE(zip, static_cast<uint32_t>(payload.size()));
    appendU16LE(zip, static_cast<uint16_t>(entryName.size()));
    appendU16LE(zip, 0);
    appendU16LE(zip, 0);
    appendU16LE(zip, 0);
    appendU16LE(zip, 0);
    appendU32LE(zip, 0);
    appendU32LE(zip, 0);
    zip.insert(zip.end(), entryName.begin(), entryName.end());

    const uint32_t cdSize = static_cast<uint32_t>(zip.size()) - cdOffset;
    // End of central directory
    appendU32LE(zip, 0x06054b50U);
    appendU16LE(zip, 0);
    appendU16LE(zip, 0);
    appendU16LE(zip, 1);
    appendU16LE(zip, 1);
    appendU32LE(zip, cdSize);
    appendU32LE(zip, cdOffset);
    appendU16LE(zip, 0);

    std::ofstream out(zipPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    out.write(reinterpret_cast<const char*>(zip.data()), static_cast<std::streamsize>(zip.size()));
    out.flush();
    return out.good();
}

int runSelfTest() {
    using namespace retrohub;
    int failures = 0;

    auto check = [&](bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
            ++failures;
        } else {
            std::cout << "[PASS] " << msg << "\n";
        }
    };

    const auto& systems = getSupportedSystems();
    check(systems.size() == 6, "6 sistemas suportados (SNES, GBA, PS2, 3DS, PS3, Switch)");

    const auto* snes = detectSystemForExtension("roms/snes/SuperMarioWorld.sfc");
    check(snes && snes->id == SystemId::SNES && snes->rcSystemId == 3, "Deteccao SNES (.sfc, RC_SYSTEM=3)");

    const auto* gba = detectSystemForExtension("roms/gba/MinishCap.gba");
    check(gba && gba->id == SystemId::GBA && gba->rcSystemId == 5, "Deteccao GBA (.gba, RC_SYSTEM=5)");

    const auto* ps2 = detectSystemForExtension("roms/ps2/ShadowOfTheColossus.iso");
    check(ps2 && ps2->id == SystemId::PS2 && ps2->rcSystemId == 21, "Deteccao PS2 (.iso, RC_SYSTEM=21)");

    const auto* n3ds = detectSystemForExtension("roms/3ds/OcarinaOfTime3D.3ds");
    check(n3ds && n3ds->id == SystemId::N3DS && n3ds->rcSystemId == 62 && !n3ds->raOfficiallyActive,
          "Deteccao 3DS (.3ds, RC_SYSTEM=62, rollout pendente)");

    const auto* ps3 = detectSystemForExtension("roms/ps3/DemonSouls/PS3_GAME/USRDIR/EBOOT.BIN");
    check(ps3 && ps3->id == SystemId::PS3 && ps3->isExternalLauncher,
          "Deteccao PS3 (EBOOT.BIN, launcher externo RPCS3)");

    const auto* swNsp = detectSystemForExtension("roms/switch/MarioOdyssey.nsp");
    const auto* swXci = detectSystemForExtension("BreathOfTheWild.xci");
    check(swNsp && swNsp->id == SystemId::Switch && swNsp->isExternalLauncher &&
              swXci && swXci->id == SystemId::Switch && swXci->isExternalLauncher,
          "Deteccao Switch (.nsp e .xci, launcher externo Eden/Ryubing)");

    {
        AppConfig cfg;
        cfg.raUsername = "tester";
        cfg.raHardcore = true;
        cfg.applyThemePreset(2); // Safira & Cobre
        cfg.colorAccent = "#d4a85a";
        cfg.uiScale = 1.15f;
        cfg.uiRounding = 12.0f;
        cfg.rpcs3Path = "C:/Emulators/rpcs3/rpcs3.exe";
        cfg.rpcs3NoGui = false;
        cfg.switchPath = "C:/Emulators/eden/eden.exe";
        cfg.switchFullscreen = false;
        cfg.applyPerfProfile(1); // Equilibrado 137PC
        check(cfg.perfProfile == 1 && cfg.ps2Upscale == 3 && cfg.rpcs3ResScale == 150 && cfg.rpcs3SpuThreads == 2,
              "Perfil Equilibrado 137PC (PS2 3x, RPCS3 150%, 2 SPU)");
        cfg.applyPerfProfile(2); // FPS Maximo
        check(cfg.perfProfile == 2 && !cfg.vsyncEnabled && cfg.ps2Upscale <= 2 && cfg.rpcs3ResScale <= 125,
              "Perfil FPS Maximo (vsync off, resolucao reduzida)");
        cfg.applyPerfProfile(0); // Qualidade 1080p
        check(cfg.perfProfile == 0 && cfg.vsyncEnabled && cfg.bilinearFilter && cfg.ps2Upscale >= 3,
              "Perfil Qualidade 1080p (vsync on, bilinear on, alta resolucao)");

        cfg.ps2Upscale = 4;
        cfg.n3dsResolution = 2;
        cfg.anisotropicLevel = 16;
        cfg.vsyncEnabled = false;
        cfg.bilinearFilter = false;
        cfg.showFpsOverlay = false;
        cfg.mtvuEnabled = true;
        cfg.rpcs3ResScale = 125;
        cfg.rpcs3SpuThreads = 3;
        cfg.rpcs3AsyncShaders = false;
        cfg.coversDir = "custom_covers";
        cfg.customIconPath = "assets/icon/custom.png";
        const std::filesystem::path tmpCfg = "/tmp/retrohub_selftest.ini";
        check(cfg.save(tmpCfg), "Salvar config.ini (com tema, cores, RPCS3, Switch e Performance)");
        AppConfig loaded = AppConfig::load(tmpCfg);
        check(loaded.raUsername == "tester" && loaded.raHardcore, "Carregar config.ini (RA)");
        check(loaded.themePreset == 2 && loaded.colorAccent == "#d4a85a" && loaded.uiScale > 1.1f,
              "Carregar config.ini (tema, cor personalizada e escala)");
        check(loaded.rpcs3Path == "C:/Emulators/rpcs3/rpcs3.exe" && !loaded.rpcs3NoGui,
              "Carregar config.ini (RPCS3)");
        check(loaded.switchPath == "C:/Emulators/eden/eden.exe" && !loaded.switchFullscreen,
              "Carregar config.ini (Switch / Eden)");
        check(loaded.coversDir == "custom_covers" && loaded.customIconPath == "assets/icon/custom.png",
              "Carregar config.ini (coversDir e customIconPath)");
        check(loaded.perfProfile == 0 && loaded.ps2Upscale == 4 && loaded.n3dsResolution == 2 &&
                  loaded.anisotropicLevel == 16 && !loaded.vsyncEnabled && !loaded.bilinearFilter &&
                  !loaded.showFpsOverlay && loaded.mtvuEnabled && loaded.rpcs3ResScale == 125 &&
                  loaded.rpcs3SpuThreads == 3 && !loaded.rpcs3AsyncShaders,
              "Carregar config.ini ([Performance])");
        std::filesystem::remove(tmpCfg);
    }

    {
        Rpcs3TuningParams params;
        params.resolutionScale = 150;
        params.spuThreads = 2;
        params.anisotropicFilter = 8;
        params.asyncShaders = true;
        params.vsync = true;
        const std::string yaml = generateRpcs3ConfigYaml(params);
        check(yaml.find("Vulkan") != std::string::npos &&
                  yaml.find("Async Shader Recompiler") != std::string::npos &&
                  yaml.find("Preferred SPU Threads: 2") != std::string::npos &&
                  yaml.find("Resolution Scale: 150") != std::string::npos,
              "Geracao config.yml RPCS3 (Vulkan, Async Shaders, 2 SPU, 150%)");
    }

    {
        RaClient ra;
        check(!ra.isLoggedIn(), "Inicializacao rcheevos rc_client (estado desconectado)");
        ra.setHardcoreEnabled(true);
        check(ra.isHardcoreEnabled(), "Toggle modo Hardcore em RaClient");
    }

    {
        const std::string ps2Url = CoreDownloader::buildCoreDownloadUrl(CoreDownloader::preferredCoreName(SystemId::PS2));
        check(ps2Url.find("pcsx2_libretro") != std::string::npos && ps2Url.find("buildbot.libretro.com") != std::string::npos,
              "URL automatica do core PS2 (pcsx2_libretro)");
        const std::string rpcs3Api = CoreDownloader::rpcs3LatestApiUrl();
        check(rpcs3Api.find("RPCS3/rpcs3-binaries-") != std::string::npos,
              "URL automatica de release do RPCS3 (GitHub API)");
        const std::string edenApi = CoreDownloader::edenLatestApiUrl();
        check(edenApi.find("git.eden-emu.dev") != std::string::npos,
              "URL automatica de release do Eden / Switch (Forgejo API)");

        const std::filesystem::path accentDir = std::filesystem::path("/tmp/retrohub_\xC3\x81rea de Trabalho_test");
        std::error_code ec;
        std::filesystem::remove_all(accentDir, ec);
        std::filesystem::create_directories(accentDir, ec);
        const std::filesystem::path goodZip = accentDir / "core_test.zip";
        const std::filesystem::path outDir = accentDir / "cores";
        const std::string expectedPayload = "RetroHubEmu DEFLATE payload with repeated data: 1234567890 1234567890 1234567890";
        std::string zipErr;
        const bool zipCreated = writeDeflateZip(goodZip, "dummy_core.dll", expectedPayload);
        const bool extractedOk = zipCreated && CoreDownloader::extractZipFile(goodZip, outDir, zipErr);
        std::string extractedContent;
        if (extractedOk) {
            std::ifstream ein(outDir / "dummy_core.dll", std::ios::binary);
            extractedContent.assign((std::istreambuf_iterator<char>(ein)), std::istreambuf_iterator<char>());
        }
        check(extractedOk && extractedContent == expectedPayload,
              "CoreDownloader extractZipFile (DEFLATE em pasta com acentos e espacos)");

        const std::filesystem::path slipZip = accentDir / "slip_test.zip";
        std::string slipErr;
        const bool slipCreated = writeDeflateZip(slipZip, "../escape.dll", "evil");
        const bool slipBlocked = slipCreated && !CoreDownloader::extractZipFile(slipZip, outDir, slipErr);
        check(slipBlocked, "CoreDownloader extractZipFile (rejeita Zip Slip '../')");
        std::filesystem::remove_all(accentDir, ec);
    }

    {
        GameStatsStore store;
        store.recordExternalLaunch(SystemId::PS3, "Demon's Souls");
        store.recordExternalLaunch(SystemId::Switch, "MarioOdyssey");
        const auto* ps3St = store.find(SystemId::PS3, "Demon's Souls");
        const auto* swSt = store.find(SystemId::Switch, "MarioOdyssey");
        check(ps3St && ps3St->sessionCount == 1 && ps3St->totalPlaySeconds == 0 &&
                  swSt && swSt->sessionCount == 1 && swSt->totalPlaySeconds == 0,
              "GameStatsStore recordExternalLaunch (PS3 e Switch sem monitoramento de duracao)");

        store.recordSessionEnd(SystemId::SNES, "Super Mario World", 120, 60.0, 58.0, 60.5);
        store.toggleFavorite(SystemId::SNES, "Super Mario World");
        store.setRating(SystemId::SNES, "Super Mario World", 5);
        store.setStatus(SystemId::SNES, "Super Mario World", GamePlayStatus::Beaten);
        store.setNotes(SystemId::SNES, "Super Mario World", "Classico [100%]");
        store.updateAchievements(SystemId::SNES, "Super Mario World", 10, 20);

        const std::filesystem::path tmpStats = "/tmp/retrohub_stats_selftest.ini";
        check(store.save(tmpStats), "GameStatsStore save stats.ini");

        GameStatsStore reloaded;
        check(reloaded.load(tmpStats), "GameStatsStore load stats.ini");
        const auto* snesSt = reloaded.find(SystemId::SNES, "Super Mario World");
        const auto* swReloaded = reloaded.find(SystemId::Switch, "MarioOdyssey");
        check(snesSt && snesSt->totalPlaySeconds == 120 && snesSt->sessionCount == 1 &&
                  snesSt->favorite && snesSt->rating == 5 &&
                  snesSt->status == GamePlayStatus::Beaten &&
                  snesSt->notes == "Classico [100%]" &&
                  snesSt->achUnlocked == 10 && snesSt->achTotal == 20 &&
                  swReloaded && swReloaded->sessionCount == 1 && swReloaded->system == SystemId::Switch,
              "GameStatsStore round-trip (tempo, favorito, nota, status, anotacao, RA, Switch)");

        std::vector<GameEntry> lib;
        lib.push_back({SystemId::SNES, "Super Mario World", "roms/snes/SuperMarioWorld.sfc", 512000});
        lib.push_back({SystemId::PS3, "Demon's Souls", "roms/ps3/DemonSouls/PS3_GAME/USRDIR/EBOOT.BIN", 1024});
        const LibraryStatsSummary sum = reloaded.computeSummary(lib);
        check(sum.totalPlaySeconds == 120 && sum.totalSessions == 2 && sum.favorites == 1 &&
                  sum.beatenOrMastered == 1 && sum.gamesWithAchData == 1 &&
                  sum.avgAchievementPercent > 49.0 && sum.avgAchievementPercent < 51.0,
              "GameStatsStore computeSummary");

        const std::filesystem::path tmpCsv = "/tmp/retrohub_stats_selftest.csv";
        check(reloaded.exportCsv(tmpCsv, lib), "GameStatsStore exportCsv sob demanda");
        std::ifstream csvIn(tmpCsv);
        std::string csvContent((std::istreambuf_iterator<char>(csvIn)), std::istreambuf_iterator<char>());
        check(csvContent.find("Super Mario World") != std::string::npos &&
                  csvContent.find("Demon's Souls") != std::string::npos,
              "GameStatsStore exportCsv conteudo valido");
        std::filesystem::remove(tmpStats);
        std::filesystem::remove(tmpCsv);
    }

    return failures == 0 ? 0 : 1;
}

void printHelp() {
    std::cout << "RetroHubEmu - Frontend Multi-sistema (SNES, GBA, PS2, 3DS) + RetroAchievements\n\n"
              << "Uso:\n"
              << "  RetroHubEmu                 Abre a interface grafica\n"
              << "  RetroHubEmu --rom <arquivo> Inicia diretamente uma ROM\n"
              << "  RetroHubEmu --config <ini>  Usa arquivo de configuracao especifico\n"
              << "  RetroHubEmu --self-test     Executa testes automatizados internos\n";
}

} // namespace

int main(int argc, char** argv) {
    std::filesystem::path configPath = "config.ini";
    std::filesystem::path romPath;
    bool explicitConfig = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--self-test") {
            return runSelfTest();
        }
        if (arg == "--help" || arg == "-h") {
            printHelp();
            return 0;
        }
        if (arg == "--rom" && i + 1 < argc) {
            romPath = argv[++i];
        } else if (arg == "--config" && i + 1 < argc) {
            configPath = argv[++i];
            explicitConfig = true;
        }
    }

#if defined(_WIN32)
    {
        std::error_code ec;
        if (!romPath.empty() && romPath.is_relative()) {
            romPath = std::filesystem::absolute(romPath, ec);
        }
        if (explicitConfig && configPath.is_relative()) {
            configPath = std::filesystem::absolute(configPath, ec);
        }
        std::wstring moduleBuf(MAX_PATH, L'\0');
        DWORD len = GetModuleFileNameW(nullptr, moduleBuf.data(), static_cast<DWORD>(moduleBuf.size()));
        if (len >= moduleBuf.size()) {
            moduleBuf.resize(32768);
            len = GetModuleFileNameW(nullptr, moduleBuf.data(), static_cast<DWORD>(moduleBuf.size()));
        }
        if (len > 0) {
            moduleBuf.resize(len);
            const std::filesystem::path exeDir = std::filesystem::path(moduleBuf).parent_path();
            if (!exeDir.empty()) {
                SetCurrentDirectoryW(exeDir.c_str());
            }
        }
    }
#else
    (void)explicitConfig;
#endif

    retrohub::App app(configPath, romPath);
    if (!app.init()) {
        return 1;
    }
    return app.run();
}
