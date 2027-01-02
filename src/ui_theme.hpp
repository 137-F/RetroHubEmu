#pragma once

#include "systems.hpp"

#include <imgui.h>
#include <string>

namespace retrohub {

struct AppConfig;

enum class UiLayout : int {
    Editorial = 0,
    IvoryGallery = 1,
    CinemaCarousel = 2,
    SwissAtelier = 3,
    Count = 4
};

constexpr int kUiLayoutCount = static_cast<int>(UiLayout::Count);
constexpr int kThemePresetCount = 9;
constexpr int kThemePresetCustom = 9;

struct ThemeTokens {
    bool isLight = false;
    ImVec4 bg{}, bgAlt{}, panel{}, surface{}, surfaceHover{}, surfaceSelected{};
    ImVec4 accent{}, secondary{}, text{}, muted{}, onAccent{};
    ImVec4 border{}, borderStrong{}, success{}, warning{}, danger{}, tableAltRow{};

    ImVec4 systemColor(SystemId id) const;
};

// Shared string & color helpers
std::string uiToLower(std::string s);
std::string uiToUpper(std::string s);
ImVec4 hexToColor(const std::string& hex, float alpha = 1.0f);
std::string colorToHex(const ImVec4& col);
ImVec4 shiftColor(const ImVec4& c, float delta, float alpha = -1.0f);
ImVec4 lerpColor(const ImVec4& a, const ImVec4& b, float t, float alpha = -1.0f);
ImU32 toU32(const ImVec4& c, float alphaOverride = -1.0f);
float relativeLuminance(const ImVec4& c);
ImVec4 contrastTextFor(const ImVec4& bg);

// Theme & layout metadata
ThemeTokens buildThemeTokens(const AppConfig& cfg);
UiLayout clampUiLayout(int raw);
const char* layoutName(UiLayout layout);
const char* layoutSubtitle(UiLayout layout);
bool layoutUsesHorizontalNav(UiLayout layout);
int defaultPresetForLayout(UiLayout layout);
const char* themePresetName(int presetIndex);
bool themePresetIsLight(int presetIndex);

// Shared vector draw helpers
void drawSystemIcon(ImDrawList* draw, SystemId id, ImVec2 center, float size, ImU32 color);
void drawTrophyIcon(ImDrawList* draw, ImVec2 center, float size, ImU32 color);
void drawPlayTriangle(ImDrawList* draw, ImVec2 center, float size, ImU32 color);

} // namespace retrohub
