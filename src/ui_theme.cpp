#include "ui_theme.hpp"
#include "config.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace retrohub {

ImVec4 ThemeTokens::systemColor(SystemId id) const {
    if (isLight) {
        switch (id) {
            case SystemId::SNES: return hexToColor("#6240a8", 1.0f); // Deep amethyst
            case SystemId::GBA:  return hexToColor("#225ca8", 1.0f); // Deep cobalt
            case SystemId::PS2:  return hexToColor("#187a5c", 1.0f); // Forest emerald
            case SystemId::N3DS: return hexToColor("#b6344b", 1.0f); // Crimson
            case SystemId::Wii:  return hexToColor("#1f6d96", 1.0f); // Deep cerulean
            default:             return accent;
        }
    }
    switch (id) {
        case SystemId::SNES: return ImVec4(0.66f, 0.50f, 0.96f, 1.0f); // Ametista
        case SystemId::GBA:  return ImVec4(0.35f, 0.68f, 0.98f, 1.0f); // Safira
        case SystemId::PS2:  return ImVec4(0.24f, 0.80f, 0.64f, 1.0f); // Esmeralda
        case SystemId::N3DS: return ImVec4(0.92f, 0.41f, 0.52f, 1.0f); // Rubi Coral
        case SystemId::Wii:  return ImVec4(0.56f, 0.80f, 0.96f, 1.0f); // Prata-Ciano Wii
        default:             return ImVec4(0.78f, 0.66f, 0.43f, 1.0f); // Champagne Gold
    }
}

std::string uiToLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string uiToUpper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    return s;
}

ImVec4 hexToColor(const std::string& hex, float alpha) {
    unsigned int r = 200, g = 169, b = 110;
    if (hex.size() == 7 && hex[0] == '#') {
        unsigned int pr = 0, pg = 0, pb = 0;
        if (std::sscanf(hex.c_str(), "#%02x%02x%02x", &pr, &pg, &pb) == 3) {
            r = pr;
            g = pg;
            b = pb;
        }
    }
    return ImVec4(static_cast<float>(r) / 255.0f,
                  static_cast<float>(g) / 255.0f,
                  static_cast<float>(b) / 255.0f,
                  alpha);
}

std::string colorToHex(const ImVec4& col) {
    auto toByte = [](float f) {
        return static_cast<unsigned int>(std::round(std::clamp(f, 0.0f, 1.0f) * 255.0f));
    };
    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%02x%02x%02x", toByte(col.x), toByte(col.y), toByte(col.z));
    return std::string(buf);
}

ImVec4 shiftColor(const ImVec4& c, float delta, float alpha) {
    return ImVec4(
        std::clamp(c.x + delta, 0.0f, 1.0f),
        std::clamp(c.y + delta, 0.0f, 1.0f),
        std::clamp(c.z + delta, 0.0f, 1.0f),
        alpha >= 0.0f ? alpha : c.w
    );
}

ImVec4 lerpColor(const ImVec4& a, const ImVec4& b, float t, float alpha) {
    const float u = std::clamp(t, 0.0f, 1.0f);
    return ImVec4(
        std::clamp(a.x + (b.x - a.x) * u, 0.0f, 1.0f),
        std::clamp(a.y + (b.y - a.y) * u, 0.0f, 1.0f),
        std::clamp(a.z + (b.z - a.z) * u, 0.0f, 1.0f),
        alpha >= 0.0f ? alpha : std::clamp(a.w + (b.w - a.w) * u, 0.0f, 1.0f)
    );
}

ImU32 toU32(const ImVec4& c, float alphaOverride) {
    ImVec4 tmp = c;
    if (alphaOverride >= 0.0f) {
        tmp.w = std::clamp(alphaOverride, 0.0f, 1.0f);
    }
    return ImGui::ColorConvertFloat4ToU32(tmp);
}

float relativeLuminance(const ImVec4& c) {
    return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
}

ImVec4 contrastTextFor(const ImVec4& bg) {
    return relativeLuminance(bg) > 0.45f
        ? hexToColor("#181614", 1.0f)
        : hexToColor("#faf8f4", 1.0f);
}

ThemeTokens buildThemeTokens(const AppConfig& cfg) {
    ThemeTokens t;
    t.bg = hexToColor(cfg.colorBg, 1.0f);
    t.panel = hexToColor(cfg.colorPanel, std::clamp(cfg.panelOpacity, 0.0f, 1.0f));
    t.accent = hexToColor(cfg.colorAccent, 1.0f);
    t.secondary = hexToColor(cfg.colorSecondary, 1.0f);
    t.text = hexToColor(cfg.colorText, 1.0f);
    t.success = hexToColor(cfg.colorSuccess, 1.0f);
    t.warning = hexToColor(cfg.colorWarning, 1.0f);
    t.danger = hexToColor(cfg.colorDanger, 1.0f);

    t.isLight = (relativeLuminance(t.bg) > 0.50f);
    if (t.isLight) {
        t.bgAlt = shiftColor(t.bg, -0.025f, 1.0f);
        t.surface = ImVec4(t.panel.x, t.panel.y, t.panel.z, 1.0f);
        t.surfaceHover = lerpColor(t.surface, t.accent, 0.08f, 1.0f);
        t.surfaceSelected = lerpColor(t.surface, t.accent, 0.14f, 1.0f);
        t.muted = lerpColor(t.text, t.bg, 0.44f, 0.94f);
        t.border = lerpColor(t.bg, t.text, 0.18f, 0.55f);
        t.borderStrong = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.78f);
        t.tableAltRow = ImVec4(0.0f, 0.0f, 0.0f, 0.032f);
    } else {
        t.bgAlt = shiftColor(t.bg, -0.008f, 1.0f);
        t.surface = shiftColor(t.bg, 0.032f, 1.0f);
        t.surfaceHover = shiftColor(t.bg, 0.055f, 1.0f);
        t.surfaceSelected = shiftColor(t.bg, 0.072f, 1.0f);
        t.muted = lerpColor(t.text, t.bg, 0.42f, 0.90f);
        t.border = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.18f);
        t.borderStrong = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.72f);
        t.tableAltRow = ImVec4(1.0f, 1.0f, 1.0f, 0.020f);
    }
    t.onAccent = contrastTextFor(t.accent);
    return t;
}

UiLayout clampUiLayout(int raw) {
    const int clamped = std::clamp(raw, 0, kUiLayoutCount - 1);
    return static_cast<UiLayout>(clamped);
}

const char* layoutName(UiLayout layout) {
    switch (layout) {
        case UiLayout::IvoryGallery:   return "Galeria Marfim";
        case UiLayout::CinemaCarousel: return "Salao Cinema";
        case UiLayout::SwissAtelier:   return "Atelier Suico";
        case UiLayout::Editorial:
        default:                       return "Editorial Classico";
    }
}

const char* layoutSubtitle(UiLayout layout) {
    switch (layout) {
        case UiLayout::IvoryGallery:   return "Barra superior e galeria de museu clara";
        case UiLayout::CinemaCarousel: return "Vitrine panoramica com carrossel inferior";
        case UiLayout::SwissAtelier:   return "Catalogo compacto com dossie lateral";
        case UiLayout::Editorial:
        default:                       return "Lateral classica, hero e cartoes";
    }
}

bool layoutUsesHorizontalNav(UiLayout layout) {
    return layout == UiLayout::IvoryGallery || layout == UiLayout::CinemaCarousel;
}

int defaultPresetForLayout(UiLayout layout) {
    switch (layout) {
        case UiLayout::IvoryGallery:   return 5;
        case UiLayout::CinemaCarousel: return 6;
        case UiLayout::SwissAtelier:   return 7;
        case UiLayout::Editorial:
        default:                       return 0;
    }
}

const char* themePresetName(int presetIndex) {
    switch (presetIndex) {
        case 0:  return "Obsidiana & Ouro";
        case 1:  return "Esmeralda Imperial";
        case 2:  return "Safira & Cobre";
        case 3:  return "Ametista Real";
        case 4:  return "Rubi & Bronze";
        case 5:  return "Marfim & Bronze";
        case 6:  return "Noite de Veludo & Platina";
        case 7:  return "Grafite & Salvia";
        case 8:  return "Alabastro & Safira";
        default: return "Personalizado";
    }
}

bool themePresetIsLight(int presetIndex) {
    return presetIndex == 5 || presetIndex == 8;
}

// --- Crisp Vector Icons (ImDrawList, zero pixelation) ---

void drawSystemIcon(ImDrawList* draw, SystemId id, ImVec2 center, float size, ImU32 color) {
    const float h = size * 0.5f;
    const float t = 1.4f;
    switch (id) {
        case SystemId::SNES: {
            // Classic rounded pill controller
            draw->AddRect(ImVec2(center.x - h, center.y - h * 0.52f),
                          ImVec2(center.x + h, center.y + h * 0.52f), color, h * 0.5f, 0, t);
            // D-pad
            draw->AddLine(ImVec2(center.x - h * 0.52f, center.y - h * 0.22f),
                          ImVec2(center.x - h * 0.52f, center.y + h * 0.22f), color, t);
            draw->AddLine(ImVec2(center.x - h * 0.74f, center.y),
                          ImVec2(center.x - h * 0.30f, center.y), color, t);
            // Buttons
            draw->AddCircleFilled(ImVec2(center.x + h * 0.42f, center.y - h * 0.16f), 1.4f, color);
            draw->AddCircleFilled(ImVec2(center.x + h * 0.62f, center.y), 1.4f, color);
            draw->AddCircleFilled(ImVec2(center.x + h * 0.42f, center.y + h * 0.16f), 1.4f, color);
            draw->AddCircleFilled(ImVec2(center.x + h * 0.22f, center.y), 1.4f, color);
            break;
        }
        case SystemId::GBA: {
            // Handheld wide body + screen
            draw->AddRect(ImVec2(center.x - h, center.y - h * 0.48f),
                          ImVec2(center.x + h, center.y + h * 0.48f), color, 4.0f, 0, t);
            draw->AddRect(ImVec2(center.x - h * 0.42f, center.y - h * 0.30f),
                          ImVec2(center.x + h * 0.42f, center.y + h * 0.30f), color, 1.5f, 0, t * 0.9f);
            draw->AddCircleFilled(ImVec2(center.x + h * 0.70f, center.y - h * 0.08f), 1.4f, color);
            draw->AddCircleFilled(ImVec2(center.x + h * 0.62f, center.y + h * 0.14f), 1.4f, color);
            break;
        }
        case SystemId::PS2: {
            // Dual-analog modern controller silhouette
            draw->AddRect(ImVec2(center.x - h, center.y - h * 0.42f),
                          ImVec2(center.x + h, center.y + h * 0.22f), color, 4.5f, 0, t);
            draw->AddLine(ImVec2(center.x - h * 0.75f, center.y + h * 0.22f),
                          ImVec2(center.x - h * 0.92f, center.y + h * 0.56f), color, t);
            draw->AddLine(ImVec2(center.x + h * 0.75f, center.y + h * 0.22f),
                          ImVec2(center.x + h * 0.92f, center.y + h * 0.56f), color, t);
            draw->AddCircle(ImVec2(center.x - h * 0.30f, center.y + h * 0.06f), 2.1f, color, 12, t * 0.9f);
            draw->AddCircle(ImVec2(center.x + h * 0.30f, center.y + h * 0.06f), 2.1f, color, 12, t * 0.9f);
            break;
        }
        case SystemId::N3DS: {
            // Dual-screen clamshell
            draw->AddRect(ImVec2(center.x - h * 0.72f, center.y - h * 0.68f),
                          ImVec2(center.x + h * 0.72f, center.y - h * 0.04f), color, 2.5f, 0, t);
            draw->AddRect(ImVec2(center.x - h * 0.72f, center.y + h * 0.04f),
                          ImVec2(center.x + h * 0.72f, center.y + h * 0.68f), color, 2.5f, 0, t);
            draw->AddLine(ImVec2(center.x - h * 0.46f, center.y - h * 0.36f),
                          ImVec2(center.x + h * 0.46f, center.y - h * 0.36f), color, t * 0.7f);
            draw->AddRect(ImVec2(center.x - h * 0.32f, center.y + h * 0.20f),
                          ImVec2(center.x + h * 0.32f, center.y + h * 0.52f), color, 1.0f, 0, t * 0.8f);
            break;
        }
        case SystemId::Wii: {
            // Sleek vertical Wii console silhouette + disc slot line + stand base
            draw->AddRect(ImVec2(center.x - h * 0.44f, center.y - h * 0.82f),
                          ImVec2(center.x + h * 0.44f, center.y + h * 0.72f), color, 2.0f, 0, t);
            draw->AddLine(ImVec2(center.x + h * 0.14f, center.y - h * 0.56f),
                          ImVec2(center.x + h * 0.14f, center.y + h * 0.36f), color, t * 1.1f);
            draw->AddCircleFilled(ImVec2(center.x - h * 0.16f, center.y - h * 0.54f), 1.3f, color);
            draw->AddLine(ImVec2(center.x - h * 0.62f, center.y + h * 0.82f),
                          ImVec2(center.x + h * 0.62f, center.y + h * 0.82f), color, t * 1.1f);
            break;
        }
        default:
            draw->AddCircle(center, h * 0.6f, color, 16, t);
            break;
    }
}

void drawTrophyIcon(ImDrawList* draw, ImVec2 center, float size, ImU32 color) {
    const float h = size * 0.5f;
    // Cup body
    draw->AddRectFilled(ImVec2(center.x - h * 0.55f, center.y - h * 0.75f),
                        ImVec2(center.x + h * 0.55f, center.y + h * 0.08f), color, 3.0f);
    // Stem + base
    draw->AddLine(ImVec2(center.x, center.y + h * 0.08f), ImVec2(center.x, center.y + h * 0.52f), color, 2.2f);
    draw->AddRectFilled(ImVec2(center.x - h * 0.42f, center.y + h * 0.50f),
                        ImVec2(center.x + h * 0.42f, center.y + h * 0.74f), color, 1.5f);
    // Handles
    draw->AddCircle(ImVec2(center.x - h * 0.62f, center.y - h * 0.35f), h * 0.28f, color, 12, 1.4f);
    draw->AddCircle(ImVec2(center.x + h * 0.62f, center.y - h * 0.35f), h * 0.28f, color, 12, 1.4f);
}

void drawPlayTriangle(ImDrawList* draw, ImVec2 center, float size, ImU32 color) {
    const float h = size * 0.5f;
    draw->AddTriangleFilled(
        ImVec2(center.x - h * 0.55f, center.y - h * 0.72f),
        ImVec2(center.x - h * 0.55f, center.y + h * 0.72f),
        ImVec2(center.x + h * 0.72f, center.y),
        color
    );
}

} // namespace retrohub
