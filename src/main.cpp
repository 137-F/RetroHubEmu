#include "app.hpp"
#include "config.hpp"
#include "core_downloader.hpp"
#include "ra_client.hpp"
#include "systems.hpp"

#include <iostream>
#include <string>

namespace {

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
    check(systems.size() == 4, "4 sistemas suportados (SNES, GBA, PS2, 3DS)");

    const auto* snes = detectSystemForExtension("roms/snes/SuperMarioWorld.sfc");
    check(snes && snes->id == SystemId::SNES && snes->rcSystemId == 3, "Deteccao SNES (.sfc, RC_SYSTEM=3)");

    const auto* gba = detectSystemForExtension("roms/gba/MinishCap.gba");
    check(gba && gba->id == SystemId::GBA && gba->rcSystemId == 5, "Deteccao GBA (.gba, RC_SYSTEM=5)");

    const auto* ps2 = detectSystemForExtension("roms/ps2/ShadowOfTheColossus.iso");
    check(ps2 && ps2->id == SystemId::PS2 && ps2->rcSystemId == 21, "Deteccao PS2 (.iso, RC_SYSTEM=21)");

    const auto* n3ds = detectSystemForExtension("roms/3ds/OcarinaOfTime3D.3ds");
    check(n3ds && n3ds->id == SystemId::N3DS && n3ds->rcSystemId == 62 && !n3ds->raOfficiallyActive,
          "Deteccao 3DS (.3ds, RC_SYSTEM=62, rollout pendente)");

    {
        AppConfig cfg;
        cfg.raUsername = "tester";
        cfg.raHardcore = true;
        cfg.applyThemePreset(2); // Safira & Cobre
        cfg.colorAccent = "#d4a85a";
        cfg.uiScale = 1.15f;
        cfg.uiRounding = 12.0f;
        const std::filesystem::path tmpCfg = "/tmp/retrohub_selftest.ini";
        check(cfg.save(tmpCfg), "Salvar config.ini (com tema e cores)");
        AppConfig loaded = AppConfig::load(tmpCfg);
        check(loaded.raUsername == "tester" && loaded.raHardcore, "Carregar config.ini (RA)");
        check(loaded.themePreset == 2 && loaded.colorAccent == "#d4a85a" && loaded.uiScale > 1.1f,
              "Carregar config.ini (tema, cor personalizada e escala)");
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
        }
    }

    retrohub::App app(configPath, romPath);
    if (!app.init()) {
        return 1;
    }
    return app.run();
}
