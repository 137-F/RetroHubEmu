#pragma once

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
    std::string emulatorsDir = "emulators";
    std::string rpcs3Path;
    bool rpcs3NoGui = true;

    int windowWidth = 1280;
    int windowHeight = 760;
    bool audioMuted = false;

    // Appearance & high customization (Default: Obsidiana & Ouro)
    int themePreset = 0; // 0=Obsidiana&Ouro, 1=Esmeralda Imperial, 2=Safira&Cobre, 3=Ametista Real, 4=Rubi&Bronze, 5=Personalizado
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

    void applyThemePreset(int presetIndex);
    static AppConfig load(const std::filesystem::path& path);
    bool save(const std::filesystem::path& path) const;
};

} // namespace retrohub
