#include "config.hpp"

#include <algorithm>
#include <fstream>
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

bool parseBool(const std::string& val, bool fallback) {
    if (val == "1" || val == "true" || val == "True" || val == "yes") {
        return true;
    }
    if (val == "0" || val == "false" || val == "False" || val == "no") {
        return false;
    }
    return fallback;
}

float parseFloat(const std::string& val, float fallback, float minVal, float maxVal) {
    try {
        float v = std::stof(val);
        return std::max(minVal, std::min(maxVal, v));
    } catch (...) {
        return fallback;
    }
}

int parseInt(const std::string& val, int fallback, int minVal, int maxVal) {
    try {
        int v = std::stoi(val);
        return std::clamp(v, minVal, maxVal);
    } catch (...) {
        return fallback;
    }
}

bool isValidHexColor(const std::string& val) {
    if (val.size() != 7 || val[0] != '#') {
        return false;
    }
    for (size_t i = 1; i < 7; ++i) {
        const char c = val[i];
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hex) return false;
    }
    return true;
}

} // namespace

void AppConfig::applyThemePreset(int presetIndex) {
    themePreset = presetIndex;
    switch (presetIndex) {
        case 0: // Obsidiana & Ouro
            colorBg = "#0b0b0d";
            colorPanel = "#141418";
            colorAccent = "#c8a96e";
            colorSecondary = "#5fb3d9";
            colorText = "#efeae0";
            colorSuccess = "#38c98f";
            colorWarning = "#e5a44d";
            colorDanger = "#e05368";
            break;
        case 1: // Esmeralda Imperial
            colorBg = "#08110e";
            colorPanel = "#101d19";
            colorAccent = "#36d19a";
            colorSecondary = "#d4b46a";
            colorText = "#eaf4f0";
            colorSuccess = "#4ce0aa";
            colorWarning = "#eab354";
            colorDanger = "#e35c6e";
            break;
        case 2: // Safira & Cobre
            colorBg = "#090f19";
            colorPanel = "#111b2b";
            colorAccent = "#d4845a";
            colorSecondary = "#59b5f7";
            colorText = "#edf2f8";
            colorSuccess = "#3bd19a";
            colorWarning = "#edb053";
            colorDanger = "#e85d75";
            break;
        case 3: // Ametista Real
            colorBg = "#0e0a14";
            colorPanel = "#191324";
            colorAccent = "#b084f5";
            colorSecondary = "#d4b46a";
            colorText = "#f2ecf8";
            colorSuccess = "#44cf9c";
            colorWarning = "#edb255";
            colorDanger = "#eb638a";
            break;
        case 4: // Rubi & Bronze
            colorBg = "#120b0c";
            colorPanel = "#1d1315";
            colorAccent = "#e05a6d";
            colorSecondary = "#c8a96e";
            colorText = "#f5ecee";
            colorSuccess = "#3ec994";
            colorWarning = "#e8a84f";
            colorDanger = "#f06565";
            break;
        case 5: // Marfim & Bronze (Claro)
            colorBg = "#f4f1ea";
            colorPanel = "#ffffff";
            colorAccent = "#8c6d3f";
            colorSecondary = "#2f6b8a";
            colorText = "#1f1d1a";
            colorSuccess = "#237a57";
            colorWarning = "#b8741e";
            colorDanger = "#b83b4d";
            break;
        case 6: // Noite de Veludo & Platina
            colorBg = "#0a0d14";
            colorPanel = "#121723";
            colorAccent = "#d6c4a0";
            colorSecondary = "#6fa8dc";
            colorText = "#f2f0eb";
            colorSuccess = "#45c493";
            colorWarning = "#e2a856";
            colorDanger = "#df5b6e";
            break;
        case 7: // Grafite & Salvia
            colorBg = "#101312";
            colorPanel = "#181d1b";
            colorAccent = "#8fb996";
            colorSecondary = "#d4b46a";
            colorText = "#ebeae4";
            colorSuccess = "#4cc48a";
            colorWarning = "#dba34b";
            colorDanger = "#d95b66";
            break;
        case 8: // Alabastro & Safira (Claro)
            colorBg = "#f5f7fa";
            colorPanel = "#ffffff";
            colorAccent = "#2b5b84";
            colorSecondary = "#8c6d3f";
            colorText = "#1a202c";
            colorSuccess = "#227858";
            colorWarning = "#b7741c";
            colorDanger = "#b83b4d";
            break;
        default:
            themePreset = 9; // Personalizado
            break;
    }
}

void AppConfig::applyPerfProfile(int profileIndex) {
    perfProfile = std::clamp(profileIndex, 0, 2);
    switch (perfProfile) {
        case 0: // Qualidade 1080p (GTX 1060 5GB headroom)
            ps2Upscale = 4;            // 1440p supersampled
            n3dsResolution = 4;        // 1080p
            wiiEfbScale = 3;           // 1080p
            vsyncEnabled = true;
            bilinearFilter = true;
            showFpsOverlay = true;
            mtvuEnabled = true;
            anisotropicLevel = 16;
            audioBufferMs = 64;
            break;
        case 2: // FPS Maximo (CPU-bound scenes on i7-3770)
            ps2Upscale = 2;            // 720p
            n3dsResolution = 2;        // 480p
            wiiEfbScale = 1;           // Nativo
            vsyncEnabled = false;
            bilinearFilter = false;
            showFpsOverlay = true;
            mtvuEnabled = true;
            anisotropicLevel = 4;
            audioBufferMs = 48;
            break;
        case 1: // Equilibrado 137PC (default)
        default:
            ps2Upscale = 3;            // 1080p
            n3dsResolution = 3;        // 720p
            wiiEfbScale = 2;           // 720p
            vsyncEnabled = true;
            bilinearFilter = true;
            showFpsOverlay = true;
            mtvuEnabled = true;
            anisotropicLevel = 8;
            audioBufferMs = 64;
            break;
    }
}

AppConfig AppConfig::load(const std::filesystem::path& path) {
    AppConfig cfg;
    std::ifstream in(path);
    if (!in.is_open()) {
        return cfg;
    }

    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') {
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = trim(line.substr(0, eq));
        const std::string value = trim(line.substr(eq + 1));

        if (key == "ra_username") cfg.raUsername = value;
        else if (key == "ra_token") cfg.raToken = value;
        else if (key == "ra_host" && !value.empty()) cfg.raHost = value;
        else if (key == "ra_enabled") cfg.raEnabled = parseBool(value, cfg.raEnabled);
        else if (key == "ra_hardcore") cfg.raHardcore = parseBool(value, cfg.raHardcore);
        else if (key == "ra_auto_login") cfg.raAutoLogin = parseBool(value, cfg.raAutoLogin);
        else if (key == "roms_dir" && !value.empty()) cfg.romsDir = value;
        else if (key == "cores_dir" && !value.empty()) cfg.coresDir = value;
        else if (key == "system_dir" && !value.empty()) cfg.systemDir = value;
        else if (key == "saves_dir" && !value.empty()) cfg.savesDir = value;
        else if (key == "covers_dir" && !value.empty()) cfg.coversDir = value;
        else if (key == "audio_muted") cfg.audioMuted = parseBool(value, cfg.audioMuted);
        else if (key == "window_width") {
            try { cfg.windowWidth = std::stoi(value); } catch (...) {}
        } else if (key == "window_height") {
            try { cfg.windowHeight = std::stoi(value); } catch (...) {}
        } else if (key == "theme_preset") {
            cfg.themePreset = parseInt(value, cfg.themePreset, 0, 9);
        } else if (key == "ui_layout") {
            cfg.uiLayout = parseInt(value, cfg.uiLayout, 0, 3);
        } else if (key == "link_layout_palette") {
            cfg.linkLayoutPalette = parseBool(value, cfg.linkLayoutPalette);
        } else if (key == "color_bg" && isValidHexColor(value)) cfg.colorBg = value;
        else if (key == "color_panel" && isValidHexColor(value)) cfg.colorPanel = value;
        else if (key == "color_accent" && isValidHexColor(value)) cfg.colorAccent = value;
        else if (key == "color_secondary" && isValidHexColor(value)) cfg.colorSecondary = value;
        else if (key == "color_text" && isValidHexColor(value)) cfg.colorText = value;
        else if (key == "color_success" && isValidHexColor(value)) cfg.colorSuccess = value;
        else if (key == "color_warning" && isValidHexColor(value)) cfg.colorWarning = value;
        else if (key == "color_danger" && isValidHexColor(value)) cfg.colorDanger = value;
        else if (key == "ui_scale") cfg.uiScale = parseFloat(value, cfg.uiScale, 0.85f, 1.40f);
        else if (key == "ui_rounding") cfg.uiRounding = parseFloat(value, cfg.uiRounding, 0.0f, 16.0f);
        else if (key == "sidebar_width") cfg.sidebarWidth = parseFloat(value, cfg.sidebarWidth, 190.0f, 320.0f);
        else if (key == "border_thickness") cfg.borderThickness = parseFloat(value, cfg.borderThickness, 0.0f, 2.0f);
        else if (key == "panel_opacity") cfg.panelOpacity = parseFloat(value, cfg.panelOpacity, 0.70f, 1.00f);
        else if (key == "show_system_badges") cfg.showSystemBadges = parseBool(value, cfg.showSystemBadges);
        else if (key == "show_status_footer") cfg.showStatusFooter = parseBool(value, cfg.showStatusFooter);
        else if (key == "compact_table") cfg.compactTable = parseBool(value, cfg.compactTable);
        else if (key == "custom_icon_path") cfg.customIconPath = value;
        else if (key == "perf_profile") cfg.perfProfile = parseInt(value, cfg.perfProfile, 0, 2);
        else if (key == "ps2_upscale") cfg.ps2Upscale = parseInt(value, cfg.ps2Upscale, 1, 4);
        else if (key == "n3ds_resolution") cfg.n3dsResolution = parseInt(value, cfg.n3dsResolution, 1, 4);
        else if (key == "wii_efb_scale") cfg.wiiEfbScale = parseInt(value, cfg.wiiEfbScale, 1, 3);
        else if (key == "vsync_enabled") cfg.vsyncEnabled = parseBool(value, cfg.vsyncEnabled);
        else if (key == "bilinear_filter") cfg.bilinearFilter = parseBool(value, cfg.bilinearFilter);
        else if (key == "show_fps_overlay") cfg.showFpsOverlay = parseBool(value, cfg.showFpsOverlay);
        else if (key == "mtvu_enabled") cfg.mtvuEnabled = parseBool(value, cfg.mtvuEnabled);
        else if (key == "anisotropic_level") cfg.anisotropicLevel = parseInt(value, cfg.anisotropicLevel, 0, 16);
        else if (key == "audio_buffer_ms") cfg.audioBufferMs = parseInt(value, cfg.audioBufferMs, 16, 256);
        else if (key == "left_stick_to_dpad") cfg.controls.leftStickToDpad = parseBool(value, cfg.controls.leftStickToDpad);
        else if (key == "stick_deadzone") cfg.controls.stickDeadzone = parseFloat(value, cfg.controls.stickDeadzone, 0.05f, 0.45f);
        else if (key == "preferred_controller_index") cfg.controls.preferredControllerIndex = parseInt(value, cfg.controls.preferredControllerIndex, 0, 15);
        else if (key.rfind("key_", 0) == 0) {
            const std::string btnName = key.substr(4);
            for (size_t i = 0; i < kRetroButtonCount; ++i) {
                const auto btn = static_cast<RetroButton>(i);
                if (btnName == InputBindings::buttonKeyName(btn)) {
                    cfg.controls.keyScancodes[i] = InputBindings::scancodeFromIni(value, cfg.controls.keyScancodes[i]);
                    break;
                }
            }
        } else if (key.rfind("pad_", 0) == 0) {
            const std::string btnName = key.substr(4);
            for (size_t i = 0; i < kRetroButtonCount; ++i) {
                const auto btn = static_cast<RetroButton>(i);
                if (btnName == InputBindings::buttonKeyName(btn)) {
                    cfg.controls.padButtons[i] = InputBindings::padBindingFromIni(value, cfg.controls.padButtons[i]);
                    break;
                }
            }
        }
    }
    return cfg;
}

bool AppConfig::save(const std::filesystem::path& path) const {
    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }

    out << "# RetroHubEmu Configuration\n";
    out << "# Note: password is never saved; only the RetroAchievements session token is stored.\n\n";
    out << "[RetroAchievements]\n";
    out << "ra_enabled = " << (raEnabled ? "true" : "false") << "\n";
    out << "ra_username = " << raUsername << "\n";
    out << "ra_token = " << raToken << "\n";
    out << "ra_host = " << raHost << "\n";
    out << "ra_hardcore = " << (raHardcore ? "true" : "false") << "\n";
    out << "ra_auto_login = " << (raAutoLogin ? "true" : "false") << "\n\n";
    out << "[Paths]\n";
    out << "roms_dir = " << romsDir << "\n";
    out << "cores_dir = " << coresDir << "\n";
    out << "system_dir = " << systemDir << "\n";
    out << "saves_dir = " << savesDir << "\n";
    out << "covers_dir = " << coversDir << "\n\n";
    out << "[Window]\n";
    out << "window_width = " << windowWidth << "\n";
    out << "window_height = " << windowHeight << "\n";
    out << "audio_muted = " << (audioMuted ? "true" : "false") << "\n\n";
    out << "[Appearance]\n";
    out << "theme_preset = " << themePreset << "\n";
    out << "ui_layout = " << uiLayout << "\n";
    out << "link_layout_palette = " << (linkLayoutPalette ? "true" : "false") << "\n";
    out << "color_bg = " << colorBg << "\n";
    out << "color_panel = " << colorPanel << "\n";
    out << "color_accent = " << colorAccent << "\n";
    out << "color_secondary = " << colorSecondary << "\n";
    out << "color_text = " << colorText << "\n";
    out << "color_success = " << colorSuccess << "\n";
    out << "color_warning = " << colorWarning << "\n";
    out << "color_danger = " << colorDanger << "\n";
    out << "ui_scale = " << uiScale << "\n";
    out << "ui_rounding = " << uiRounding << "\n";
    out << "sidebar_width = " << sidebarWidth << "\n";
    out << "border_thickness = " << borderThickness << "\n";
    out << "panel_opacity = " << panelOpacity << "\n";
    out << "show_system_badges = " << (showSystemBadges ? "true" : "false") << "\n";
    out << "show_status_footer = " << (showStatusFooter ? "true" : "false") << "\n";
    out << "compact_table = " << (compactTable ? "true" : "false") << "\n";
    out << "custom_icon_path = " << customIconPath << "\n\n";
    out << "[Performance]\n";
    out << "perf_profile = " << perfProfile << "\n";
    out << "ps2_upscale = " << ps2Upscale << "\n";
    out << "n3ds_resolution = " << n3dsResolution << "\n";
    out << "wii_efb_scale = " << wiiEfbScale << "\n";
    out << "vsync_enabled = " << (vsyncEnabled ? "true" : "false") << "\n";
    out << "bilinear_filter = " << (bilinearFilter ? "true" : "false") << "\n";
    out << "show_fps_overlay = " << (showFpsOverlay ? "true" : "false") << "\n";
    out << "mtvu_enabled = " << (mtvuEnabled ? "true" : "false") << "\n";
    out << "anisotropic_level = " << anisotropicLevel << "\n";
    out << "audio_buffer_ms = " << audioBufferMs << "\n\n";
    out << "[Controls]\n";
    out << "left_stick_to_dpad = " << (controls.leftStickToDpad ? "true" : "false") << "\n";
    out << "stick_deadzone = " << std::clamp(controls.stickDeadzone, 0.05f, 0.45f) << "\n";
    out << "preferred_controller_index = " << controls.preferredControllerIndex << "\n";
    for (size_t i = 0; i < kRetroButtonCount; ++i) {
        const auto btn = static_cast<RetroButton>(i);
        out << "key_" << InputBindings::buttonKeyName(btn) << " = "
            << InputBindings::scancodeToIni(controls.keyScancodes[i]) << "\n";
    }
    for (size_t i = 0; i < kRetroButtonCount; ++i) {
        const auto btn = static_cast<RetroButton>(i);
        out << "pad_" << InputBindings::buttonKeyName(btn) << " = "
            << InputBindings::padBindingToIni(controls.padButtons[i]) << "\n";
    }
    return out.good();
}

} // namespace retrohub
