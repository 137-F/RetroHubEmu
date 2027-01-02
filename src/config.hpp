#pragma once

#include "input_config.hpp"

#include <filesystem>
#include <string>

namespace retrohub {

struct AppConfig {
    std::string raUsername;
    std::string raToken;
    std::string raHost = "https://retroachievements.org";
    bool raEnabled = true;
    bool raHardcore = false;
    bool raAutoLogin = true;

    std::string romsDir = "roms";
    std::string coresDir = "cores";
    std::string systemDir = "system";
    std::string savesDir = "saves";
    std::string coversDir = "covers";

    int windowWidth = 1280;
    int windowHeight = 760;
    bool audioMuted = false;

    // Appearance & high customization (Default: Obsidiana & Ouro)
    int themePreset = 0; // 0..8 presets (5 and 8 are light), 9=Personalizado
    int uiLayout = 0;    // 0=Editorial Classico, 1=Galeria Marfim, 2=Salao Cinema, 3=Atelier Suico
    bool linkLayoutPalette = true;
    std::string colorBg = "#0b0b0d";
    std::string colorPanel = "#141418";
    std::string colorAccent = "#c8a96e";    // Champagne Gold
    std::string colorSecondary = "#5fb3d9"; // Sapphire Cyan
    std::string colorText = "#efeae0";      // Warm Ivory
    std::string colorSuccess = "#38c98f";   // Emerald
    std::string colorWarning = "#e5a44d";   // Amber Gold
    std::string colorDanger = "#e05368";    // Ruby

    float uiScale = 1.0f;
    float uiRounding = 10.0f;
    float sidebarWidth = 240.0f;
    float borderThickness = 1.0f;
    float panelOpacity = 0.97f;
    bool showSystemBadges = true;
    bool showStatusFooter = true;
    bool compactTable = false;
    std::string customIconPath;

    // Performance & emulation tuning (137PC defaults: i7-3770 4C/8T no AVX2, GTX 1060 5GB, 16GB RAM)
    int perfProfile = 1;            // 0=Qualidade 1080p, 1=Equilibrado 137PC [default], 2=FPS Maximo
    int ps2Upscale = 3;             // 1=Nativo, 2=720p, 3=1080p, 4=1440p
    int n3dsResolution = 3;         // 1=Nativo, 2=480p, 3=720p, 4=1080p
    int wiiEfbScale = 2;            // 1=Nativo, 2=720p, 3=1080p
    bool vsyncEnabled = true;
    bool bilinearFilter = true;
    bool showFpsOverlay = true;
    bool mtvuEnabled = true;
    int anisotropicLevel = 8;       // 0/2/4/8/16
    int audioBufferMs = 64;

    // Input bindings & controller settings
    InputBindings controls = InputBindings::makeDefault();

    void applyThemePreset(int presetIndex);
    void applyPerfProfile(int profileIndex);
    static AppConfig load(const std::filesystem::path& path);
    bool save(const std::filesystem::path& path) const;
};

} // namespace retrohub
