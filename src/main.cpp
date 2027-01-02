#include "app.hpp"
#include "config.hpp"
#include "core_downloader.hpp"
#include "game_stats.hpp"
#include "input_config.hpp"
#include "ra_client.hpp"
#include "systems.hpp"
#include "ui_theme.hpp"

#include <zlib.h>

#include <cmath>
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
    check(systems.size() == 5, "5 sistemas suportados (SNES, GBA, PS2, 3DS, Wii)");

    const auto* snes = detectSystemForExtension("roms/snes/SuperMarioWorld.sfc");
    check(snes && snes->id == SystemId::SNES && snes->rcSystemId == 3, "Deteccao SNES (.sfc, RC_SYSTEM=3)");

    const auto* gba = detectSystemForExtension("roms/gba/MinishCap.gba");
    check(gba && gba->id == SystemId::GBA && gba->rcSystemId == 5, "Deteccao GBA (.gba, RC_SYSTEM=5)");

    const auto* ps2 = detectSystemForExtension("roms/ps2/ShadowOfTheColossus.iso");
    check(ps2 && ps2->id == SystemId::PS2 && ps2->rcSystemId == 21, "Deteccao PS2 (.iso, RC_SYSTEM=21)");

    const auto* n3ds = detectSystemForExtension("roms/3ds/OcarinaOfTime3D.3ds");
    check(n3ds && n3ds->id == SystemId::N3DS && n3ds->rcSystemId == 62 && !n3ds->raOfficiallyActive,
          "Deteccao 3DS (.3ds, RC_SYSTEM=62, rollout pendente)");

    const auto* wiiWbfs = detectSystemForExtension("roms/wii/MarioKartWii.wbfs");
    const auto* wiiRvz = detectSystemForExtension("roms/wii/Galaxy.rvz");
    check(wiiWbfs && wiiWbfs->id == SystemId::Wii && wiiWbfs->rcSystemId == 19 && wiiWbfs->raOfficiallyActive &&
              wiiRvz && wiiRvz->id == SystemId::Wii && wiiRvz->rcSystemId == 19 && wiiRvz->raOfficiallyActive,
          "Deteccao Wii (.wbfs e .rvz, RC_SYSTEM=19, RA ativo)");

    const auto* wiiIso = detectSystemForExtension("roms/wii/Game.iso");
    const auto* ps2Iso = detectSystemForExtension("roms/ps2/Game.iso");
    check(wiiIso && wiiIso->id == SystemId::Wii && ps2Iso && ps2Iso->id == SystemId::PS2,
          "Desambiguacao .iso por pasta (roms/wii -> Wii, roms/ps2 -> PS2)");

    {
        AppConfig cfg;
        cfg.raUsername = "tester";
        cfg.raHardcore = true;
        cfg.uiLayout = static_cast<int>(UiLayout::IvoryGallery);
        cfg.linkLayoutPalette = false;
        cfg.themePreset = 5;
        cfg.applyThemePreset(5); // Marfim & Bronze (Claro)
        cfg.colorAccent = "#8c6d3f";
        cfg.uiScale = 1.15f;
        cfg.uiRounding = 12.0f;
        cfg.applyPerfProfile(1); // Equilibrado 137PC
        check(cfg.perfProfile == 1 && cfg.ps2Upscale == 3 && cfg.n3dsResolution == 3 && cfg.wiiEfbScale == 2,
              "Perfil Equilibrado 137PC (PS2 3x, 3DS 3x, Wii 2x)");
        cfg.applyPerfProfile(2); // FPS Maximo
        check(cfg.perfProfile == 2 && !cfg.vsyncEnabled && cfg.ps2Upscale <= 2 && cfg.wiiEfbScale == 1,
              "Perfil FPS Maximo (vsync off, resolucao reduzida, Wii 1x)");
        cfg.applyPerfProfile(0); // Qualidade 1080p
        check(cfg.perfProfile == 0 && cfg.vsyncEnabled && cfg.bilinearFilter && cfg.ps2Upscale >= 3 && cfg.wiiEfbScale == 3,
              "Perfil Qualidade 1080p (vsync on, bilinear on, alta resolucao, Wii 3x)");

        cfg.ps2Upscale = 4;
        cfg.n3dsResolution = 2;
        cfg.wiiEfbScale = 3;
        cfg.anisotropicLevel = 16;
        cfg.vsyncEnabled = false;
        cfg.bilinearFilter = false;
        cfg.showFpsOverlay = false;
        cfg.mtvuEnabled = true;
        cfg.coversDir = "custom_covers";
        cfg.customIconPath = "assets/icon/custom.png";
        cfg.controls.keyScancodes[static_cast<size_t>(RetroButton::A)] = static_cast<int>(SDL_SCANCODE_SPACE);
        cfg.controls.keyScancodes[static_cast<size_t>(RetroButton::Start)] = static_cast<int>(SDL_SCANCODE_TAB);
        cfg.controls.padButtons[static_cast<size_t>(RetroButton::L2)] = kPadBindTriggerLeft;
        cfg.controls.padButtons[static_cast<size_t>(RetroButton::R2)] = kPadBindTriggerRight;
        cfg.controls.leftStickToDpad = false;
        cfg.controls.stickDeadzone = 0.32f;
        cfg.controls.preferredControllerIndex = 2;

        const std::filesystem::path tmpCfg = "/tmp/retrohub_selftest.ini";
        check(cfg.save(tmpCfg), "Salvar config.ini (com tema, layout, cores, Performance e Controls)");
        AppConfig loaded = AppConfig::load(tmpCfg);
        check(loaded.raUsername == "tester" && loaded.raHardcore, "Carregar config.ini (RA)");
        check(loaded.themePreset == 5 && loaded.colorAccent == "#8c6d3f" && loaded.uiScale > 1.1f &&
                  loaded.uiLayout == static_cast<int>(UiLayout::IvoryGallery) && !loaded.linkLayoutPalette,
              "Carregar config.ini (tema, uiLayout, linkLayoutPalette, cor e escala)");
        check(loaded.coversDir == "custom_covers" && loaded.customIconPath == "assets/icon/custom.png",
              "Carregar config.ini (coversDir e customIconPath)");
        check(loaded.perfProfile == 0 && loaded.ps2Upscale == 4 && loaded.n3dsResolution == 2 &&
                  loaded.wiiEfbScale == 3 && loaded.anisotropicLevel == 16 && !loaded.vsyncEnabled &&
                  !loaded.bilinearFilter && !loaded.showFpsOverlay && loaded.mtvuEnabled,
              "Carregar config.ini ([Performance] + wiiEfbScale)");
        check(loaded.controls.keyScancodes[static_cast<size_t>(RetroButton::A)] == static_cast<int>(SDL_SCANCODE_SPACE) &&
                  loaded.controls.keyScancodes[static_cast<size_t>(RetroButton::Start)] == static_cast<int>(SDL_SCANCODE_TAB) &&
                  loaded.controls.padButtons[static_cast<size_t>(RetroButton::L2)] == kPadBindTriggerLeft &&
                  loaded.controls.padButtons[static_cast<size_t>(RetroButton::R2)] == kPadBindTriggerRight &&
                  !loaded.controls.leftStickToDpad &&
                  loaded.controls.stickDeadzone > 0.31f && loaded.controls.stickDeadzone < 0.33f &&
                  loaded.controls.preferredControllerIndex == 2,
              "Carregar config.ini ([Controls] round-trip)");

        // ThemeTokens light/dark calibration & preset round-trip (preset 8 = Alabastro & Safira)
        AppConfig themeCfg;
        themeCfg.applyThemePreset(8);
        const std::filesystem::path tmpLightCfg = "/tmp/retrohub_light_selftest.ini";
        check(themeCfg.save(tmpLightCfg), "Salvar config.ini (preset claro 8 Alabastro & Safira)");
        const AppConfig loadedLight = AppConfig::load(tmpLightCfg);
        std::filesystem::remove(tmpLightCfg);
        check(loadedLight.themePreset == 8 && themePresetIsLight(8), "Carregar preset claro 8");

        AppConfig light5;
        light5.applyThemePreset(5);
        const ThemeTokens tok5 = buildThemeTokens(light5);
        const ThemeTokens tok8 = buildThemeTokens(loadedLight);
        const float c5 = std::abs(relativeLuminance(tok5.accent) - relativeLuminance(tok5.onAccent));
        const float c8 = std::abs(relativeLuminance(tok8.accent) - relativeLuminance(tok8.onAccent));
        check(tok5.isLight && tok8.isLight && themePresetIsLight(5) && c5 > 0.20f && c8 > 0.20f,
              "ThemeTokens claro (presets 5 e 8) com contraste valido para onAccent");

        AppConfig dark0, dark6, dark7;
        dark0.applyThemePreset(0);
        dark6.applyThemePreset(6);
        dark7.applyThemePreset(7);
        const ThemeTokens tok0 = buildThemeTokens(dark0);
        const ThemeTokens tok6 = buildThemeTokens(dark6);
        const ThemeTokens tok7 = buildThemeTokens(dark7);
        check(!tok0.isLight && !tok6.isLight && !tok7.isLight &&
                  !themePresetIsLight(0) && !themePresetIsLight(6) && !themePresetIsLight(7),
              "ThemeTokens escuro (presets 0, 6 e 7)");

        const ImVec4 wiiLight = tok5.systemColor(SystemId::Wii);
        const ImVec4 wiiDark = tok0.systemColor(SystemId::Wii);
        const bool wiiDistinct = std::abs(wiiLight.x - wiiDark.x) + std::abs(wiiLight.y - wiiDark.y) +
                                     std::abs(wiiLight.z - wiiDark.z) > 0.15f;
        check(wiiDistinct && relativeLuminance(wiiLight) < relativeLuminance(wiiDark),
              "systemColor(Wii) calibrado mais profundo no tema claro vs escuro");

        check(!layoutUsesHorizontalNav(UiLayout::Editorial) &&
                  defaultPresetForLayout(UiLayout::Editorial) == 0 &&
                  layoutUsesHorizontalNav(UiLayout::IvoryGallery) &&
                  defaultPresetForLayout(UiLayout::IvoryGallery) == 5 &&
                  layoutUsesHorizontalNav(UiLayout::CinemaCarousel) &&
                  defaultPresetForLayout(UiLayout::CinemaCarousel) == 6 &&
                  !layoutUsesHorizontalNav(UiLayout::SwissAtelier) &&
                  defaultPresetForLayout(UiLayout::SwissAtelier) == 7,
              "Invariantes de layout (nav horizontal e paleta assinatura para os 4 designs)");

        InputBindings def = InputBindings::makeDefault();
        check(def.stickDeadzone >= 0.05f && def.stickDeadzone <= 0.45f &&
                  def.pollAnalog(RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, nullptr) == 0 &&
                  def.pollAnalog(RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y, nullptr) == 0,
              "InputBindings deadzone padrao e pollAnalog(nullptr) seguro");

        std::filesystem::remove(tmpCfg);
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

        check(CoreDownloader::preferredCoreName(SystemId::Wii) == "dolphin_libretro",
              "Core preferido Wii (dolphin_libretro)");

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
        store.recordSessionEnd(SystemId::SNES, "Super Mario World", 120, 60.0, 58.0, 60.5);
        store.toggleFavorite(SystemId::SNES, "Super Mario World");
        store.setRating(SystemId::SNES, "Super Mario World", 5);
        store.setStatus(SystemId::SNES, "Super Mario World", GamePlayStatus::Beaten);
        store.setNotes(SystemId::SNES, "Super Mario World", "Classico [100%]");
        store.updateAchievements(SystemId::SNES, "Super Mario World", 10, 20);
        store.recordSessionEnd(SystemId::Wii, "Super Mario Galaxy", 300, 59.8, 57.0, 60.0);
        store.setStatus(SystemId::Wii, "Super Mario Galaxy", GamePlayStatus::Playing);

        const std::filesystem::path tmpStats = "/tmp/retrohub_stats_selftest.ini";
        check(store.save(tmpStats), "GameStatsStore save stats.ini");

        GameStatsStore reloaded;
        check(reloaded.load(tmpStats), "GameStatsStore load stats.ini");
        const auto* snesSt = reloaded.find(SystemId::SNES, "Super Mario World");
        check(snesSt && snesSt->totalPlaySeconds == 120 && snesSt->sessionCount == 1 &&
                  snesSt->favorite && snesSt->rating == 5 &&
                  snesSt->status == GamePlayStatus::Beaten &&
                  snesSt->notes == "Classico [100%]" &&
                  snesSt->achUnlocked == 10 && snesSt->achTotal == 20,
              "GameStatsStore round-trip (tempo, favorito, nota, status, anotacao, RA)");

        const auto* wiiSt = reloaded.find(SystemId::Wii, "Super Mario Galaxy");
        check(wiiSt && wiiSt->system == SystemId::Wii && wiiSt->totalPlaySeconds == 300 &&
                  wiiSt->sessionCount == 1 && wiiSt->status == GamePlayStatus::Playing,
              "GameStatsStore round-trip Wii");

        std::vector<GameEntry> lib;
        lib.push_back({SystemId::SNES, "Super Mario World", "roms/snes/SuperMarioWorld.sfc", 512000});
        lib.push_back({SystemId::PS2, "Shadow of the Colossus", "roms/ps2/ShadowOfTheColossus.iso", 2048000});
        lib.push_back({SystemId::Wii, "Super Mario Galaxy", "roms/wii/SuperMarioGalaxy.rvz", 3400000});
        const LibraryStatsSummary sum = reloaded.computeSummary(lib);
        check(sum.totalPlaySeconds == 420 && sum.totalSessions == 2 && sum.favorites == 1 &&
                  sum.beatenOrMastered == 1 && sum.gamesWithAchData == 1 &&
                  sum.avgAchievementPercent > 49.0 && sum.avgAchievementPercent < 51.0,
              "GameStatsStore computeSummary");

        const std::filesystem::path tmpCsv = "/tmp/retrohub_stats_selftest.csv";
        check(reloaded.exportCsv(tmpCsv, lib), "GameStatsStore exportCsv sob demanda");
        std::ifstream csvIn(tmpCsv);
        std::string csvContent((std::istreambuf_iterator<char>(csvIn)), std::istreambuf_iterator<char>());
        check(csvContent.find("Super Mario World") != std::string::npos &&
                  csvContent.find("Super Mario Galaxy") != std::string::npos,
              "GameStatsStore exportCsv conteudo valido");
        std::filesystem::remove(tmpStats);
        std::filesystem::remove(tmpCsv);
    }

    return failures == 0 ? 0 : 1;
}

void printHelp() {
    std::cout << "RetroHubEmu - Frontend Multi-sistema (SNES, GBA, PS2, 3DS, Wii) + RetroAchievements\n\n"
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
