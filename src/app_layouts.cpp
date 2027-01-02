#include "app.hpp"
#include "external_launcher.hpp"
#include "ui_theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace retrohub {

namespace {

constexpr float kPi = 3.14159265f;

struct AchievementSnapshot {
    float pct = 0.0f;
    size_t done = 0;
    size_t total = 0;
    bool usingCache = false;
};

std::vector<const GameEntry*> buildVisibleGames(const std::vector<GameEntry>& library,
                                                SystemId filterSystem) {
    std::vector<const GameEntry*> visible;
    visible.reserve(library.size());
    for (const auto& entry : library) {
        if (filterSystem != SystemId::Unknown && entry.system != filterSystem) {
            continue;
        }
        visible.push_back(&entry);
    }
    return visible;
}

std::string stripLeadingDot(const std::string& ext) {
    if (!ext.empty() && ext[0] == '.') {
        return ext.substr(1);
    }
    return ext;
}

std::string truncateToWidth(const std::string& text, float maxWidth) {
    if (text.empty() || maxWidth <= 8.0f) {
        return {};
    }
    if (ImGui::CalcTextSize(text.c_str()).x <= maxWidth) {
        return text;
    }
    static constexpr const char* kEllipsis = "...";
    const float ellW = ImGui::CalcTextSize(kEllipsis).x;
    if (ellW >= maxWidth) {
        return kEllipsis;
    }

    size_t lo = 0;
    size_t hi = text.size();
    while (lo < hi) {
        const size_t mid = lo + (hi - lo + 1) / 2;
        size_t cut = mid;
        // Avoid slicing inside a multi-byte UTF-8 sequence
        while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0u) == 0x80u) {
            --cut;
        }
        const std::string candidate = text.substr(0, cut) + kEllipsis;
        if (ImGui::CalcTextSize(candidate.c_str()).x <= maxWidth) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    size_t finalCut = lo;
    while (finalCut > 0 && (static_cast<unsigned char>(text[finalCut]) & 0xC0u) == 0x80u) {
        --finalCut;
    }
    while (finalCut > 0 && text[finalCut - 1] == ' ') {
        --finalCut;
    }
    return text.substr(0, finalCut) + kEllipsis;
}

AchievementSnapshot resolveAchievements(const GameEntry* entry,
                                        const GameStats* stats,
                                        const RaClient& ra,
                                        const SystemInfo* activeSys,
                                        const std::string& activeTitle) {
    AchievementSnapshot snap;
    if (!entry) {
        return snap;
    }
    const bool matchesActive = ra.isGameLoaded() && activeSys &&
                               activeSys->id == entry->system &&
                               activeTitle == entry->title;
    if (matchesActive) {
        const auto achs = ra.getAchievements();
        snap.total = achs.size();
        for (const auto& a : achs) {
            if (a.unlocked) {
                ++snap.done;
            }
        }
        snap.pct = snap.total > 0
            ? static_cast<float>(snap.done) / static_cast<float>(snap.total)
            : 0.0f;
        snap.usingCache = false;
    } else if (stats && stats->achTotal > 0) {
        snap.done = stats->achUnlocked;
        snap.total = stats->achTotal;
        snap.pct = std::clamp(static_cast<float>(stats->achievementPercent() / 100.0), 0.0f, 1.0f);
        snap.usingCache = true;
    }
    return snap;
}

void drawChevronArrow(ImDrawList* draw,
                      ImVec2 center,
                      float size,
                      bool pointRight,
                      ImU32 color,
                      float thickness = 2.0f) {
    const float dx = size * (pointRight ? 0.36f : -0.36f);
    const float dy = size * 0.56f;
    const ImVec2 pts[3] = {
        ImVec2(center.x - dx * 0.85f, center.y - dy),
        ImVec2(center.x + dx * 0.95f, center.y),
        ImVec2(center.x - dx * 0.85f, center.y + dy),
    };
    draw->AddPolyline(pts, 3, color, ImDrawFlags_None, thickness);
}

void drawStarVector(ImDrawList* draw,
                    ImVec2 center,
                    float outerR,
                    ImU32 color,
                    bool filled,
                    float thickness = 1.2f) {
    const float innerR = outerR * 0.44f;
    ImVec2 pts[10];
    for (int i = 0; i < 10; ++i) {
        const float angle = -kPi * 0.5f + static_cast<float>(i) * (kPi / 5.0f);
        const float r = (i % 2 == 0) ? outerR : innerR;
        pts[i] = ImVec2(center.x + std::cos(angle) * r, center.y + std::sin(angle) * r);
    }
    if (filled) {
        // Fan triangles from center form a clean convex-friendly star fill
        for (int i = 0; i < 10; ++i) {
            draw->AddTriangleFilled(center, pts[i], pts[(i + 1) % 10], color);
        }
    } else {
        draw->AddPolyline(pts, 10, color, ImDrawFlags_Closed, thickness);
    }
}

void drawRatingStars(ImDrawList* draw,
                     ImVec2 start,
                     int rating,
                     float outerR,
                     float spacing,
                     const ThemeTokens& t) {
    const int clamped = std::clamp(rating, 0, 5);
    const ImU32 colOn = toU32(t.accent, 0.96f);
    const ImU32 colOff = toU32(t.muted, t.isLight ? 0.45f : 0.38f);
    for (int i = 0; i < 5; ++i) {
        const ImVec2 c(start.x + outerR + static_cast<float>(i) * spacing, start.y + outerR);
        drawStarVector(draw, c, outerR, i < clamped ? colOn : colOff, i < clamped, 1.15f);
    }
}

void drawCardShadow(ImDrawList* draw,
                    ImVec2 cMin,
                    ImVec2 cMax,
                    float rounding,
                    bool isLight,
                    bool elevated) {
    if (isLight) {
        const float spread1 = elevated ? 4.0f : 2.0f;
        const float offY1 = elevated ? 5.0f : 2.0f;
        draw->AddRectFilled(
            ImVec2(cMin.x - spread1 * 0.4f, cMin.y + offY1 * 0.6f),
            ImVec2(cMax.x + spread1 * 0.4f, cMax.y + offY1 + 1.0f),
            toU32(ImVec4(0.11f, 0.09f, 0.06f, elevated ? 0.11f : 0.06f)),
            rounding + 1.5f);
        if (elevated) {
            draw->AddRectFilled(
                ImVec2(cMin.x - 1.0f, cMin.y + 9.0f),
                ImVec2(cMax.x + 1.0f, cMax.y + 11.0f),
                toU32(ImVec4(0.11f, 0.09f, 0.06f, 0.06f)),
                rounding + 3.0f);
        }
    } else {
        const float offY = elevated ? 6.0f : 2.5f;
        draw->AddRectFilled(
            ImVec2(cMin.x - 1.0f, cMin.y + offY * 0.5f),
            ImVec2(cMax.x + 1.0f, cMax.y + offY),
            toU32(ImVec4(0.0f, 0.0f, 0.0f, elevated ? 0.42f : 0.22f)),
            rounding + 2.0f);
    }
}

void computeCoverCropUvs(int texW, int texH, float rectW, float rectH, ImVec2& uv0, ImVec2& uv1) {
    uv0 = ImVec2(0.0f, 0.0f);
    uv1 = ImVec2(1.0f, 1.0f);
    if (texW <= 0 || texH <= 0 || rectW <= 1.0f || rectH <= 1.0f) {
        return;
    }
    const float texAspect = static_cast<float>(texW) / static_cast<float>(texH);
    const float dstAspect = rectW / rectH;
    if (texAspect > dstAspect) {
        const float span = dstAspect / texAspect;
        const float pad = (1.0f - span) * 0.5f;
        uv0.x = pad;
        uv1.x = 1.0f - pad;
    } else if (texAspect < dstAspect) {
        const float span = texAspect / dstAspect;
        const float pad = (1.0f - span) * 0.5f;
        // Favor slightly higher vertical framing so game titles stay visible
        uv0.y = pad * 0.35f;
        uv1.y = 1.0f - pad * 0.65f;
    }
}

void drawArtworkFrame(ImDrawList* draw,
                      ImVec2 aMin,
                      ImVec2 aMax,
                      float rounding,
                      GLuint tex,
                      int texW,
                      int texH,
                      SystemId sysId,
                      const ThemeTokens& t,
                      float iconSize,
                      bool withInnerHairline = true) {
    const float w = aMax.x - aMin.x;
    const float h = aMax.y - aMin.y;
    if (tex != 0) {
        ImVec2 uv0, uv1;
        computeCoverCropUvs(texW, texH, w, h, uv0, uv1);
        draw->AddImageRounded(static_cast<ImTextureID>(tex),
                              aMin, aMax, uv0, uv1, IM_COL32_WHITE, rounding);
    } else {
        const ImVec4 sysCol = t.systemColor(sysId);
        ImVec4 cTop;
        ImVec4 cBot;
        ImU32 ringCol;
        ImU32 iconCol;
        if (t.isLight) {
            cTop = lerpColor(t.bg, sysCol, 0.17f, 1.0f);
            cBot = lerpColor(t.surface, sysCol, 0.05f, 1.0f);
            ringCol = toU32(sysCol, 0.22f);
            iconCol = toU32(sysCol, 0.72f);
        } else {
            cTop = lerpColor(t.bg, sysCol, 0.26f, 1.0f);
            cBot = lerpColor(t.bg, t.surface, 0.55f, 1.0f);
            ringCol = toU32(lerpColor(sysCol, t.accent, 0.35f), 0.18f);
            iconCol = toU32(lerpColor(sysCol, t.accent, 0.35f), 0.74f);
        }
        draw->AddRectFilled(aMin, aMax, toU32(cBot), rounding);
        draw->AddRectFilledMultiColor(
            ImVec2(aMin.x + 1.0f, aMin.y + 1.0f),
            ImVec2(aMax.x - 1.0f, aMax.y - 1.0f),
            toU32(cTop), toU32(cTop), toU32(cBot), toU32(cBot));

        const ImVec2 center((aMin.x + aMax.x) * 0.5f, (aMin.y + aMax.y) * 0.5f);
        draw->PushClipRect(aMin, aMax, true);
        const float maxR = std::min(w, h) * 0.42f;
        draw->AddCircle(center, maxR, ringCol, 40, 1.0f);
        draw->AddCircle(center, maxR * 0.68f, toU32(t.accent, t.isLight ? 0.18f : 0.14f), 32, 0.9f);
        drawSystemIcon(draw, sysId, center, iconSize, iconCol);
        draw->PopClipRect();
    }
    if (withInnerHairline) {
        draw->AddRect(aMin, aMax,
                      toU32(t.isLight ? lerpColor(t.bg, t.text, 0.22f, 0.48f) : ImVec4(1.0f, 1.0f, 1.0f, 0.08f)),
                      rounding, 0, 1.0f);
    }
}

void drawSystemChip(ImDrawList* draw,
                    ImVec2 pos,
                    const char* label,
                    const ImVec4& sysCol,
                    const ThemeTokens& t,
                    ImFont* font) {
    ImGui::PushFont(font);
    const ImVec2 ts = ImGui::CalcTextSize(label);
    const float chipW = ts.x + 14.0f;
    const float chipH = ts.y + 6.0f;
    const ImVec2 cMax(pos.x + chipW, pos.y + chipH);
    const ImVec4 bg = t.isLight
        ? ImVec4(t.surface.x, t.surface.y, t.surface.z, 0.92f)
        : ImVec4(t.bg.x, t.bg.y, t.bg.z, 0.82f);
    draw->AddRectFilled(pos, cMax, toU32(bg), 4.0f);
    draw->AddRect(pos, cMax, toU32(sysCol, t.isLight ? 0.58f : 0.52f), 4.0f, 0, 1.0f);
    draw->AddText(ImVec2(pos.x + 7.0f, pos.y + 3.0f), toU32(sysCol, 1.0f), label);
    ImGui::PopFont();
}

bool drawPillButton(ImDrawList* draw,
                    const char* id,
                    ImVec2 pos,
                    float w,
                    float h,
                    const char* label,
                    const ThemeTokens& t,
                    bool solidAccent,
                    bool highlighted,
                    ImFont* font,
                    bool withPlayTriangle = false) {
    ImGui::SetCursorScreenPos(pos);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();

    const float rounding = h * 0.5f;
    ImVec4 fg;
    if (solidAccent) {
        const bool brightAccent = relativeLuminance(t.accent) > 0.45f;
        ImVec4 bg = t.accent;
        if (active) {
            bg = brightAccent ? shiftColor(t.accent, -0.10f) : shiftColor(t.accent, -0.06f);
        } else if (hovered) {
            bg = brightAccent ? shiftColor(t.accent, -0.06f) : shiftColor(t.accent, 0.08f);
        }
        draw->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), toU32(bg, 1.0f), rounding);
        fg = t.onAccent;
    } else {
        const float bgAlpha = highlighted
            ? (t.isLight ? 0.16f : 0.22f)
            : (active ? (t.isLight ? 0.18f : 0.22f)
                      : (hovered ? (t.isLight ? 0.10f : 0.14f)
                                 : (t.isLight ? 0.03f : 0.04f)));
        const float bdAlpha = (highlighted || hovered || active)
            ? 0.78f
            : (t.isLight ? 0.34f : 0.28f);
        draw->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), toU32(t.accent, bgAlpha), rounding);
        draw->AddRect(pos, ImVec2(pos.x + w, pos.y + h), toU32(t.accent, bdAlpha), rounding, 0, 1.1f);
        fg = highlighted ? t.accent : t.text;
    }

    ImGui::PushFont(font);
    const ImVec2 ts = ImGui::CalcTextSize(label);
    if (withPlayTriangle) {
        const float triSz = std::min(11.0f, h * 0.30f);
        const float gap = 8.0f;
        const float groupW = triSz + gap + ts.x;
        const float startX = pos.x + (w - groupW) * 0.5f;
        drawPlayTriangle(draw, ImVec2(startX + triSz * 0.5f, pos.y + h * 0.5f), triSz, toU32(fg));
        draw->AddText(ImVec2(startX + triSz + gap, pos.y + (h - ts.y) * 0.5f), toU32(fg), label);
    } else {
        draw->AddText(ImVec2(pos.x + (w - ts.x) * 0.5f, pos.y + (h - ts.y) * 0.5f), toU32(fg), label);
    }
    ImGui::PopFont();
    return clicked;
}

bool drawFilterPill(ImDrawList* draw,
                    const char* id,
                    ImVec2 pos,
                    float w,
                    float h,
                    const char* label,
                    const ImVec4& pillColor,
                    bool isSelected,
                    const ThemeTokens& t,
                    ImFont* font,
                    bool withDot) {
    ImGui::SetCursorScreenPos(pos);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();

    const float rounding = h * 0.5f;
    if (isSelected) {
        draw->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h),
                            toU32(pillColor, t.isLight ? 0.16f : 0.22f), rounding);
        draw->AddRect(pos, ImVec2(pos.x + w, pos.y + h),
                      toU32(pillColor, 0.78f), rounding, 0, 1.1f);
    } else {
        draw->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h),
                            toU32(t.isLight ? pillColor : t.accent, hovered ? 0.10f : 0.0f), rounding);
        draw->AddRect(pos, ImVec2(pos.x + w, pos.y + h),
                      hovered ? toU32(pillColor, 0.55f) : toU32(t.border), rounding, 0, 1.0f);
    }

    ImGui::PushFont(font);
    const ImVec2 ts = ImGui::CalcTextSize(label);
    const ImU32 textCol = isSelected ? toU32(pillColor) : toU32(hovered ? t.text : t.muted);
    if (withDot) {
        const float dotR = 2.6f;
        const float groupW = dotR * 2.0f + 5.0f + ts.x;
        const float sx = pos.x + (w - groupW) * 0.5f;
        draw->AddCircleFilled(ImVec2(sx + dotR, pos.y + h * 0.5f), dotR,
                              toU32(pillColor, isSelected ? 1.0f : 0.78f));
        draw->AddText(ImVec2(sx + dotR * 2.0f + 5.0f, pos.y + (h - ts.y) * 0.5f), textCol, label);
    } else {
        draw->AddText(ImVec2(pos.x + (w - ts.x) * 0.5f, pos.y + (h - ts.y) * 0.5f), textCol, label);
    }
    ImGui::PopFont();
    return clicked;
}

void drawThinProgressBar(ImDrawList* draw,
                         ImVec2 bMin,
                         ImVec2 bMax,
                         float pct,
                         const ThemeTokens& t) {
    pct = std::clamp(pct, 0.0f, 1.0f);
    const float r = (bMax.y - bMin.y) * 0.5f;
    draw->AddRectFilled(bMin, bMax, toU32(t.isLight ? lerpColor(t.bg, t.text, 0.14f, 0.55f) : ImVec4(1.0f, 1.0f, 1.0f, 0.09f)), r);
    if (pct > 0.005f) {
        const float fillW = std::max(r * 2.0f, (bMax.x - bMin.x) * pct);
        const ImVec4 fillCol = (pct >= 0.999f) ? t.success : t.accent;
        draw->AddRectFilled(bMin, ImVec2(std::min(bMax.x, bMin.x + fillW), bMax.y), toU32(fillCol, 0.95f), r);
    }
}

void drawMetaRow(ImDrawList* draw,
                 float x,
                 float y,
                 float w,
                 const char* key,
                 const std::string& val,
                 const ThemeTokens& t,
                 ImFont* fontSmall,
                 const ImVec4* customValCol = nullptr) {
    ImGui::PushFont(fontSmall);
    const ImVec2 kSz = ImGui::CalcTextSize(key);
    draw->AddText(ImVec2(x, y), toU32(t.muted), key);
    const float maxValW = std::max(40.0f, w - kSz.x - 14.0f);
    const std::string clippedVal = truncateToWidth(val, maxValW);
    const ImVec2 vSz = ImGui::CalcTextSize(clippedVal.c_str());
    const ImU32 vCol = customValCol ? toU32(*customValCol) : toU32(t.text);
    draw->AddText(ImVec2(x + w - vSz.x, y), vCol, clippedVal.c_str());
    ImGui::PopFont();
    draw->AddLine(ImVec2(x, y + 20.0f), ImVec2(x + w, y + 20.0f), toU32(t.border, t.isLight ? 0.55f : 0.70f), 1.0f);
}

void drawHeroBackdrop(ImDrawList* draw,
                      ImVec2 origin,
                      float areaW,
                      float heroH,
                      GLuint heroTex,
                      int coverW,
                      int coverH,
                      SystemId sysId,
                      const ThemeTokens& t) {
    const ImVec4 sysCol = t.systemColor(sysId);
    const ImVec2 hMax(origin.x + areaW, origin.y + heroH);

    draw->PushClipRect(origin, hMax, true);
    draw->AddRectFilled(origin, hMax, toU32(t.bg, 1.0f));

    if (heroTex != 0) {
        const float imgX = origin.x + areaW * 0.30f;
        const float imgW = areaW - (imgX - origin.x);
        ImVec2 uv0, uv1;
        computeCoverCropUvs(coverW, coverH, imgW, heroH, uv0, uv1);
        const ImU32 tint = t.isLight ? toU32(ImVec4(1.0f, 1.0f, 1.0f, 0.88f)) : IM_COL32_WHITE;
        draw->AddImage(static_cast<ImTextureID>(heroTex),
                       ImVec2(imgX, origin.y), hMax, uv0, uv1, tint);
    } else {
        const ImVec4 rightCol = t.isLight
            ? lerpColor(t.bg, sysCol, 0.16f, 1.0f)
            : lerpColor(t.bg, sysCol, 0.24f, 1.0f);
        draw->AddRectFilledMultiColor(origin, hMax,
                                      toU32(t.bg), toU32(rightCol),
                                      toU32(rightCol), toU32(t.bg));

        const ImVec2 arcCenter(origin.x + areaW * 0.78f, origin.y + heroH * 0.50f);
        draw->AddCircle(arcCenter, heroH * 0.68f, toU32(t.accent, t.isLight ? 0.12f : 0.08f), 64, 1.2f);
        draw->AddCircle(arcCenter, heroH * 0.48f, toU32(sysCol, t.isLight ? 0.18f : 0.12f), 64, 1.1f);
        draw->AddCircle(arcCenter, heroH * 0.29f, toU32(t.accent, t.isLight ? 0.20f : 0.15f), 56, 1.0f);
        drawSystemIcon(draw, sysId, arcCenter, 78.0f, toU32(t.isLight ? sysCol : t.accent, t.isLight ? 0.24f : 0.18f));
    }

    const ImU32 fadeSolid = toU32(t.bg, 1.0f);
    const ImU32 fadeClear = toU32(t.bg, 0.0f);
    // Solid left safe zone for Cinzel headline contrast
    draw->AddRectFilled(origin, ImVec2(origin.x + areaW * 0.34f, hMax.y), fadeSolid);
    draw->AddRectFilledMultiColor(
        ImVec2(origin.x + areaW * 0.34f, origin.y),
        ImVec2(origin.x + areaW * 0.76f, hMax.y),
        fadeSolid, fadeClear, fadeClear, fadeSolid);
    // Bottom fade into hairline divider
    draw->AddRectFilledMultiColor(
        ImVec2(origin.x, hMax.y - 96.0f), hMax,
        fadeClear, fadeClear, fadeSolid, fadeSolid);
    // Soft top vignette on images so transition from nav bar is seamless
    if (heroTex != 0) {
        draw->AddRectFilledMultiColor(
            origin, ImVec2(hMax.x, origin.y + 40.0f),
            toU32(t.bg, 0.45f), toU32(t.bg, 0.45f), fadeClear, fadeClear);
    }
    draw->PopClipRect();
}

} // namespace

void App::renderHorizontalNavBar(float winW, float barH) {
    const ThemeTokens t = buildThemeTokens(config_);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 barMax(origin.x + winW, origin.y + barH);

    draw->AddRectFilled(origin, barMax, toU32(t.bgAlt, 1.0f));
    draw->AddLine(ImVec2(origin.x, barMax.y), ImVec2(barMax.x, barMax.y), toU32(t.border), 1.0f);

    struct NavTabDef {
        const char* label;
        int tabIdx;
        bool allGames;
    };
    static constexpr NavTabDef kTabs[] = {
        {"BIBLIOTECA",   0, false},
        {"TODOS",        0, true},
        {"CONQUISTAS",   1, false},
        {"ESTATISTICAS", 6, false},
        {"CORES",        2, false},
        {"PERSONALIZAR", 3, false},
        {"CONFIG",       4, false},
        {"LOG",          5, false},
    };

    float x = origin.x + 24.0f;
    const float tabStepGap = (winW < 1180.0f) ? 10.0f : 16.0f;
    ImGui::PushFont(fontSmall_);
    for (int i = 0; i < static_cast<int>(sizeof(kTabs) / sizeof(kTabs[0])); ++i) {
        const auto& tab = kTabs[i];
        const bool isActive = (tab.tabIdx == 0)
            ? (activeTab_ == 0 && showAllGames_ == tab.allGames)
            : (activeTab_ == tab.tabIdx);
        const ImVec2 ts = ImGui::CalcTextSize(tab.label);
        const float itemW = ts.x + 12.0f;
        const ImVec2 iMin(x, origin.y + 4.0f);
        const ImVec2 iMax(x + itemW, barMax.y - 1.0f);

        ImGui::SetCursorScreenPos(iMin);
        ImGui::PushID(400 + i);
        const bool clicked = ImGui::InvisibleButton("##hnav_tab", ImVec2(itemW, barH - 5.0f));
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();

        if (clicked) {
            activeTab_ = tab.tabIdx;
            if (tab.tabIdx == 0) {
                showAllGames_ = tab.allGames;
                if (tab.allGames) {
                    filterSystem_ = SystemId::Unknown;
                }
                carouselOffset_ = 0;
            }
        }

        if (hovered && !isActive) {
            draw->AddRectFilled(ImVec2(iMin.x, origin.y + 8.0f), ImVec2(iMax.x, barMax.y - 8.0f),
                                toU32(t.accent, t.isLight ? 0.08f : 0.06f), 5.0f);
        }
        const ImU32 lblCol = isActive ? toU32(t.accent) : toU32(hovered ? t.text : t.muted);
        draw->AddText(ImVec2(iMin.x + 6.0f, origin.y + (barH - ts.y) * 0.5f), lblCol, tab.label);
        if (isActive) {
            draw->AddLine(ImVec2(iMin.x + 4.0f, barMax.y - 1.5f),
                          ImVec2(iMax.x - 4.0f, barMax.y - 1.5f),
                          toU32(t.accent, 1.0f), 2.2f);
        }
        x += itemW + tabStepGap;
    }
    ImGui::PopFont();

    const float tabsEndX = x + 8.0f;
    float rightCursorX = barMax.x - 24.0f;
    const float pillH = 26.0f;
    const float pillY = origin.y + (barH - pillH) * 0.5f;

    // Right side (drawn right-to-left so pills never overlap the left tabs)
    if (host_.isGameLoaded()) {
        const char* pauseLbl = paused_ ? "Retomar" : "Pausar";
        ImGui::PushFont(fontSmall_);
        const float wStop = std::max(54.0f, ImGui::CalcTextSize("Fechar").x + 18.0f);
        const float wPause = std::max(56.0f, ImGui::CalcTextSize(pauseLbl).x + 18.0f);
        const float wCont = std::max(72.0f, ImGui::CalcTextSize("Continuar").x + 18.0f);
        ImGui::PopFont();

        const float totalGameW = wStop + wPause + wCont + 12.0f;
        if (rightCursorX - totalGameW > tabsEndX) {
            rightCursorX -= wStop;
            if (drawPillButton(draw, "##hnav_stop", ImVec2(rightCursorX, pillY), wStop, pillH,
                               "Fechar", t, false, false, fontSmall_)) {
                stopGame();
            }
            rightCursorX -= 6.0f + wPause;
            if (drawPillButton(draw, "##hnav_pause", ImVec2(rightCursorX, pillY), wPause, pillH,
                               pauseLbl, t, false, paused_, fontSmall_)) {
                paused_ = !paused_;
            }
            rightCursorX -= 6.0f + wCont;
            if (drawPillButton(draw, "##hnav_resume", ImVec2(rightCursorX, pillY), wCont, pillH,
                               "Continuar", t, true, false, fontSmall_)) {
                showMenu_ = false;
            }
            rightCursorX -= 16.0f;
            if (activeTab_ == 0 && rightCursorX > tabsEndX + 20.0f) {
                draw->AddLine(ImVec2(rightCursorX + 8.0f, origin.y + 11.0f),
                              ImVec2(rightCursorX + 8.0f, barMax.y - 11.0f),
                              toU32(t.border), 1.0f);
            }
        }
    }

    if (activeTab_ == 0) {
        const auto& systems = getSupportedSystems();
        struct SysPillItem {
            SystemId id;
            std::string label;
            float width;
            bool withDot;
        };
        std::vector<SysPillItem> pills;
        pills.reserve(systems.size() + 1);

        ImGui::PushFont(fontSmall_);
        pills.push_back({SystemId::Unknown, "TODOS",
                         std::max(52.0f, ImGui::CalcTextSize("TODOS").x + 18.0f), false});
        float totalSysW = pills.back().width;
        for (const auto& sys : systems) {
            const float w = std::max(48.0f, ImGui::CalcTextSize(sys.shortName.c_str()).x + 24.0f);
            pills.push_back({sys.id, sys.shortName, w, true});
            totalSysW += 5.0f + w;
        }
        ImGui::PopFont();

        if (rightCursorX - totalSysW > tabsEndX) {
            for (int i = static_cast<int>(pills.size()) - 1; i >= 0; --i) {
                const auto& p = pills[static_cast<size_t>(i)];
                rightCursorX -= p.width;
                const ImVec4 pCol = (p.id == SystemId::Unknown) ? t.accent : t.systemColor(p.id);
                const bool sel = (p.id == SystemId::Unknown)
                    ? (filterSystem_ == SystemId::Unknown && !showAllGames_)
                    : (filterSystem_ == p.id && !showAllGames_);
                char idBuf[32];
                std::snprintf(idBuf, sizeof(idBuf), "##hnav_sys_%d", i);
                if (drawFilterPill(draw, idBuf, ImVec2(rightCursorX, pillY), p.width, pillH,
                                   p.label.c_str(), pCol, sel, t, fontSmall_, p.withDot)) {
                    filterSystem_ = p.id;
                    showAllGames_ = false;
                    selectedGameIdx_ = 0;
                    carouselOffset_ = 0;
                }
                rightCursorX -= 5.0f;
            }
        }
    }

    ImGui::SetCursorScreenPos(ImVec2(origin.x, barMax.y));
}

void App::renderIvoryGalleryLayout() {
    const ThemeTokens t = buildThemeTokens(config_);
    const auto visible = buildVisibleGames(library_, filterSystem_);
    if (selectedGameIdx_ < 0 || selectedGameIdx_ >= static_cast<int>(visible.size())) {
        selectedGameIdx_ = 0;
    }

    const GameEntry* featured = !visible.empty() ? visible[static_cast<size_t>(selectedGameIdx_)] : nullptr;
    const SystemInfo* featSys = featured
        ? findSystemInfo(featured->system)
        : (filterSystem_ != SystemId::Unknown ? findSystemInfo(filterSystem_) : findSystemInfo(SystemId::PS2));
    if (!featSys) {
        featSys = &getSupportedSystems().front();
    }
    const ImVec4 featSysCol = t.systemColor(featSys->id);
    const bool featCoreOk = !findCoreBinary(*featSys, config_.coresDir).empty();
    const GameStats* featStats = featured ? stats_.find(featured->system, featured->title) : nullptr;
    const bool featFav = featStats && featStats->favorite;

    const ImVec2 areaOrigin = ImGui::GetCursorScreenPos();
    const float areaW = ImGui::GetContentRegionAvail().x;
    const float areaH = ImGui::GetContentRegionAvail().y;

    const float padX = 24.0f;
    const float padY = 18.0f;
    const float splitGap = 24.0f;
    const float inspectorW = std::clamp(areaW * 0.255f, 286.0f, 326.0f);
    const float gridOuterW = std::max(320.0f, areaW - padX * 2.0f - inspectorW - splitGap);
    const float innerH = std::max(260.0f, areaH - padY * 2.0f);

    ImDrawList* stageDraw = ImGui::GetWindowDrawList();
    stageDraw->AddRectFilled(areaOrigin, ImVec2(areaOrigin.x + areaW, areaOrigin.y + areaH), toU32(t.bg));

    // --- LEFT: SCROLLABLE GALLERY HEADER + FRAMED POSTER GRID ---
    const ImVec2 leftMin(areaOrigin.x + padX, areaOrigin.y + padY);
    const float headerH = 38.0f;

    const std::string scopeName = (filterSystem_ != SystemId::Unknown)
        ? uiToUpper(featSys->displayName)
        : std::string("COLECAO COMPLETA");
    char countLabel[64];
    std::snprintf(countLabel, sizeof(countLabel), "%zu %s",
                  visible.size(), visible.size() == 1 ? "OBRA" : "OBRAS");

    ImGui::PushFont(fontSmall_);
    stageDraw->AddText(ImVec2(leftMin.x, leftMin.y + 4.0f), toU32(t.accent), scopeName.c_str());
    const float scopeW = ImGui::CalcTextSize(scopeName.c_str()).x;
    stageDraw->AddText(ImVec2(leftMin.x + scopeW + 12.0f, leftMin.y + 4.0f), toU32(t.muted), countLabel);
    ImGui::PopFont();

    if (drawPillButton(stageDraw, "##gal_refresh",
                       ImVec2(leftMin.x + gridOuterW - 186.0f, leftMin.y - 2.0f), 84.0f, 26.0f,
                       "Atualizar", t, false, false, fontSmall_)) {
        rescanLibrary();
    }
    if (drawPillButton(stageDraw, "##gal_open_roms",
                       ImVec2(leftMin.x + gridOuterW - 94.0f, leftMin.y - 2.0f), 94.0f, 26.0f,
                       "Abrir ROMs", t, false, false, fontSmall_)) {
        openFolderWithToast(config_.romsDir, config_.romsDir);
    }

    stageDraw->AddLine(ImVec2(leftMin.x, leftMin.y + 30.0f),
                       ImVec2(leftMin.x + gridOuterW, leftMin.y + 30.0f),
                       toU32(t.border), 1.0f);

    ImGui::SetCursorScreenPos(ImVec2(leftMin.x, leftMin.y + headerH));
    ImGui::BeginChild("ivory_gallery_grid",
                      ImVec2(gridOuterW, innerH - headerH),
                      false, ImGuiWindowFlags_NoBackground);
    ImDrawList* gridDraw = ImGui::GetWindowDrawList();
    const ImVec2 gridStart = ImGui::GetCursorScreenPos();
    const float scrollContentW = ImGui::GetContentRegionAvail().x;
    const float sidePad = 4.0f;
    const float usableW = std::max(280.0f, scrollContentW - sidePad * 2.0f - 6.0f);
    const float gap = 18.0f;

    if (!visible.empty()) {
        int cols = 3;
        if (usableW >= 1040.0f) {
            cols = 5;
        } else if (usableW >= 720.0f) {
            cols = 4;
        }
        const float cardW = (usableW - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
        const float cardH = std::clamp(cardW * 1.42f, 262.0f, 344.0f);
        const int rows = (static_cast<int>(visible.size()) + cols - 1) / cols;

        for (int i = 0; i < static_cast<int>(visible.size()); ++i) {
            const GameEntry* g = visible[static_cast<size_t>(i)];
            const SystemInfo* s = findSystemInfo(g->system);
            const ImVec4 sysCol = t.systemColor(g->system);
            const GameStats* gs = stats_.find(g->system, g->title);
            const AchievementSnapshot ach = resolveAchievements(g, gs, ra_, activeSystem_, activeGameTitle_);
            const bool isSel = (i == selectedGameIdx_);
            const int r = i / cols;
            const int c = i % cols;

            const ImVec2 cMin(gridStart.x + sidePad + static_cast<float>(c) * (cardW + gap),
                              gridStart.y + 6.0f + static_cast<float>(r) * (cardH + gap));
            const ImVec2 cMax(cMin.x + cardW, cMin.y + cardH);

            ImGui::SetCursorScreenPos(cMin);
            ImGui::PushID(1000 + i);
            const bool clicked = ImGui::InvisibleButton("##gal_card", ImVec2(cardW, cardH));
            const bool hovered = ImGui::IsItemHovered();
            const bool dblClicked = hovered && ImGui::IsMouseDoubleClicked(0);
            ImGui::PopID();

            if (clicked) {
                selectedGameIdx_ = i;
            }
            if (dblClicked) {
                launchGame(g->romPath);
            }

            const float rounding = 8.0f;
            drawCardShadow(gridDraw, cMin, cMax, rounding, t.isLight, isSel || hovered);

            // Passe-partout frame outer plaque
            const ImVec4 cardFill = isSel ? t.surfaceSelected : (hovered ? t.surfaceHover : t.surface);
            const ImU32 cardBorder = isSel
                ? toU32(t.borderStrong)
                : (hovered ? toU32(t.accent, 0.50f) : toU32(t.border));
            gridDraw->AddRectFilled(cMin, cMax, toU32(cardFill), rounding);
            gridDraw->AddRect(cMin, cMax, cardBorder, rounding, 0, isSel ? 1.8f : 1.0f);

            // Generous passe-partout mat inset around cover art
            const float matPad = 10.0f;
            const float captionH = 74.0f;
            const ImVec2 matMin(cMin.x + matPad, cMin.y + matPad);
            const ImVec2 matMax(cMax.x - matPad, cMax.y - captionH);
            const ImVec4 matFill = t.isLight
                ? lerpColor(t.bg, t.surface, 0.40f, 1.0f)
                : lerpColor(t.bg, t.surface, 0.35f, 1.0f);
            gridDraw->AddRectFilled(matMin, matMax, toU32(matFill), 5.0f);

            const float innerInset = 4.0f;
            const ImVec2 aMin(matMin.x + innerInset, matMin.y + innerInset);
            const ImVec2 aMax(matMax.x - innerInset, matMax.y - innerInset);
            int tw = 0, th = 0;
            const GLuint tex = getCoverTexture(g->title, &tw, &th);
            drawArtworkFrame(gridDraw, aMin, aMax, 4.0f, tex, tw, th, g->system, t,
                             std::min(44.0f, cardW * 0.22f), true);

            // Corner badge & favorite star
            drawSystemChip(gridDraw, ImVec2(aMin.x + 6.0f, aMin.y + 6.0f),
                           s ? s->shortName.c_str() : "?", sysCol, t, fontSmall_);
            if (gs && gs->favorite) {
                const ImVec2 sc(aMax.x - 13.0f, aMin.y + 13.0f);
                gridDraw->AddCircleFilled(sc, 9.5f,
                                          toU32(t.isLight ? t.surface : t.bg, 0.86f));
                drawStarVector(gridDraw, sc, 5.2f, toU32(t.accent), true);
            }

            // Clipped museum placard caption
            gridDraw->PushClipRect(ImVec2(cMin.x + 8.0f, matMax.y + 4.0f),
                                   ImVec2(cMax.x - 8.0f, cMax.y - 4.0f), true);
            const float textX = cMin.x + 12.0f;
            const float maxTextW = cardW - 24.0f;

            ImGui::PushFont(fontBodyBold_);
            const std::string titleClip = truncateToWidth(g->title, maxTextW);
            gridDraw->AddText(ImVec2(textX, matMax.y + 10.0f), toU32(t.text), titleClip.c_str());
            ImGui::PopFont();

            const uint64_t playSec = gs ? gs->totalPlaySeconds : 0;
            const std::string rightMeta = (playSec > 0)
                ? formatDuration(playSec)
                : formatFileSize(g->sizeBytes);
            const std::string metaLine = (s ? s->shortName : "?") + std::string("  \xC2\xB7  ") + rightMeta;
            ImGui::PushFont(fontSmall_);
            const std::string metaClip = truncateToWidth(metaLine, maxTextW);
            gridDraw->AddText(ImVec2(textX, matMax.y + 32.0f), toU32(t.muted), metaClip.c_str());
            ImGui::PopFont();

            drawThinProgressBar(gridDraw,
                                ImVec2(textX, cMax.y - 16.0f),
                                ImVec2(cMax.x - 12.0f, cMax.y - 12.5f),
                                ach.pct, t);
            gridDraw->PopClipRect();
        }

        const float totalH = 12.0f + static_cast<float>(rows) * (cardH + gap);
        ImGui::SetCursorScreenPos(ImVec2(gridStart.x, gridStart.y + totalH));
        ImGui::Dummy(ImVec2(1.0f, 8.0f));
    } else {
        // Graceful empty-library state: framed museum exhibition cards for all 5 systems
        const ImVec2 noteMin(gridStart.x + sidePad, gridStart.y + 6.0f);
        const ImVec2 noteMax(noteMin.x + usableW, noteMin.y + 88.0f);
        gridDraw->AddRectFilled(noteMin, noteMax, toU32(t.surface), 8.0f);
        gridDraw->AddRect(noteMin, noteMax, toU32(t.border), 8.0f, 0, 1.0f);

        ImGui::PushFont(fontBodyBold_);
        gridDraw->AddText(ImVec2(noteMin.x + 18.0f, noteMin.y + 16.0f), toU32(t.text),
                          "Acervo pronto para exposicao");
        ImGui::PopFont();
        ImGui::PushFont(fontSmall_);
        const float noteTextMaxW = std::max(80.0f, usableW - 280.0f);
        gridDraw->AddText(
            ImVec2(noteMin.x + 18.0f, noteMin.y + 42.0f),
            toU32(t.muted),
            truncateToWidth("Adicione suas ROMs em roms/<sistema>/ e clique em Atualizar para montar a galeria.",
                            noteTextMaxW).c_str());
        ImGui::PopFont();

        if (drawPillButton(gridDraw, "##gal_empty_roms",
                           ImVec2(noteMax.x - 246.0f, noteMin.y + 28.0f), 132.0f, 32.0f,
                           "Abrir Pasta ROMs", t, true, false, fontSmall_)) {
            openFolderWithToast(config_.romsDir, config_.romsDir);
        }
        if (drawPillButton(gridDraw, "##gal_empty_all",
                           ImVec2(noteMax.x - 104.0f, noteMin.y + 28.0f), 88.0f, 32.0f,
                           "Ver Todos", t, false, false, fontSmall_)) {
            showAllGames_ = true;
        }

        const auto& allSys = getSupportedSystems();
        const int sysCount = static_cast<int>(allSys.size());
        const int cols = (usableW >= 920.0f) ? 5 : 3;
        const float cardW = (usableW - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
        const float cardH = std::clamp(cardW * 1.18f, 206.0f, 268.0f);
        const float cardsStartY = noteMax.y + 20.0f;

        for (int i = 0; i < sysCount; ++i) {
            const auto& sys = allSys[static_cast<size_t>(i)];
            const ImVec4 sysCol = t.systemColor(sys.id);
            const bool sysCoreOk = !findCoreBinary(sys, config_.coresDir).empty();
            const bool isSel = (filterSystem_ == sys.id);
            const int r = i / cols;
            const int c = i % cols;

            const ImVec2 cMin(gridStart.x + sidePad + static_cast<float>(c) * (cardW + gap),
                              cardsStartY + static_cast<float>(r) * (cardH + gap));
            const ImVec2 cMax(cMin.x + cardW, cMin.y + cardH);

            ImGui::SetCursorScreenPos(cMin);
            ImGui::PushID(1500 + i);
            const bool clicked = ImGui::InvisibleButton("##gal_sys_card", ImVec2(cardW, cardH));
            const bool hovered = ImGui::IsItemHovered();
            const bool dblClicked = hovered && ImGui::IsMouseDoubleClicked(0);
            ImGui::PopID();

            if (clicked) {
                filterSystem_ = sys.id;
            }
            if (dblClicked) {
                const auto sysDir = std::filesystem::path(config_.romsDir) / sys.romSubdir;
                openFolderWithToast(sysDir, sysDir.string());
            }

            drawCardShadow(gridDraw, cMin, cMax, 8.0f, t.isLight, isSel || hovered);
            gridDraw->AddRectFilled(cMin, cMax, toU32(isSel ? t.surfaceSelected : (hovered ? t.surfaceHover : t.surface)), 8.0f);
            gridDraw->AddRect(cMin, cMax,
                              isSel ? toU32(t.borderStrong) : (hovered ? toU32(sysCol, 0.65f) : toU32(t.border)),
                              8.0f, 0, isSel ? 1.8f : 1.0f);

            const ImVec2 aMin(cMin.x + 12.0f, cMin.y + 12.0f);
            const ImVec2 aMax(cMax.x - 12.0f, cMax.y - 78.0f);
            drawArtworkFrame(gridDraw, aMin, aMax, 5.0f, 0, 0, 0, sys.id, t, 42.0f, true);

            gridDraw->PushClipRect(ImVec2(cMin.x + 10.0f, aMax.y + 4.0f),
                                   ImVec2(cMax.x - 10.0f, cMax.y - 6.0f), true);
            ImGui::PushFont(fontBodyBold_);
            gridDraw->AddText(ImVec2(cMin.x + 14.0f, aMax.y + 10.0f), toU32(t.text),
                              truncateToWidth(sys.displayName, cardW - 28.0f).c_str());
            ImGui::PopFont();
            ImGui::PushFont(fontSmall_);
            const std::string dirHint = config_.romsDir + "/" + sys.romSubdir + "/";
            gridDraw->AddText(ImVec2(cMin.x + 14.0f, aMax.y + 32.0f), toU32(t.muted),
                              truncateToWidth(dirHint, cardW - 28.0f).c_str());
            gridDraw->AddText(ImVec2(cMin.x + 14.0f, cMax.y - 24.0f),
                              toU32(sysCoreOk ? t.success : t.warning),
                              sysCoreOk ? "CORE PRONTO" : "AGUARDANDO CORE");
            ImGui::PopFont();
            gridDraw->PopClipRect();
        }
        const int rows = (sysCount + cols - 1) / cols;
        ImGui::SetCursorScreenPos(ImVec2(gridStart.x, cardsStartY + static_cast<float>(rows) * (cardH + gap)));
        ImGui::Dummy(ImVec2(1.0f, 10.0f));
    }

    ImGui::EndChild();

    // --- RIGHT: FIXED CURATORIAL INSPECTOR ---
    const ImVec2 inspMin(leftMin.x + gridOuterW + splitGap, areaOrigin.y + padY);
    const ImVec2 inspMax(inspMin.x + inspectorW, inspMin.y + innerH);
    drawCardShadow(stageDraw, inspMin, inspMax, 10.0f, t.isLight, false);
    stageDraw->AddRectFilled(inspMin, inspMax, toU32(t.surface), 10.0f);
    stageDraw->AddRect(inspMin, inspMax, toU32(t.border), 10.0f, 0, 1.0f);
    // Subtle top architectural bar in system color
    stageDraw->AddRectFilled(ImVec2(inspMin.x + 18.0f, inspMin.y),
                             ImVec2(inspMax.x - 18.0f, inspMin.y + 2.5f),
                             toU32(featSysCol, 0.85f), 1.0f);

    ImGui::SetCursorScreenPos(ImVec2(inspMin.x, inspMin.y + 4.0f));
    ImGui::BeginChild("ivory_inspector",
                      ImVec2(inspectorW, innerH - 8.0f),
                      false, ImGuiWindowFlags_NoBackground);
    ImDrawList* inspDraw = ImGui::GetWindowDrawList();
    const ImVec2 iOrigin = ImGui::GetCursorScreenPos();
    const float iPad = 20.0f;
    const float iW = ImGui::GetContentRegionAvail().x - iPad * 2.0f;

    ImGui::PushFont(fontSmall_);
    inspDraw->AddText(ImVec2(iOrigin.x + iPad, iOrigin.y + 14.0f), toU32(t.muted), "FICHA CURATORIAL");
    ImGui::PopFont();
    ImGui::PushFont(fontSmall_);
    const float inspChipW = ImGui::CalcTextSize(featSys->shortName.c_str()).x + 14.0f;
    ImGui::PopFont();
    drawSystemChip(inspDraw, ImVec2(iOrigin.x + iPad + iW - inspChipW, iOrigin.y + 10.0f),
                   featSys->shortName.c_str(), featSysCol, t, fontSmall_);

    // Framed artwork preview
    const float artH = std::clamp(innerH * 0.28f, 150.0f, 206.0f);
    const ImVec2 matMin(iOrigin.x + iPad, iOrigin.y + 40.0f);
    const ImVec2 matMax(matMin.x + iW, matMin.y + artH);
    inspDraw->AddRectFilled(matMin, matMax, toU32(t.bgAlt), 6.0f);
    inspDraw->AddRect(matMin, matMax, toU32(t.border), 6.0f, 0, 1.0f);
    int cw = 0, ch = 0;
    const GLuint featTex = featured ? getCoverTexture(featured->title, &cw, &ch) : 0;
    drawArtworkFrame(inspDraw,
                     ImVec2(matMin.x + 6.0f, matMin.y + 6.0f),
                     ImVec2(matMax.x - 6.0f, matMax.y - 6.0f),
                     4.0f, featTex, cw, ch, featSys->id, t, 52.0f, true);

    float y = matMax.y + 14.0f;
    ImGui::SetCursorScreenPos(ImVec2(iOrigin.x + iPad, y));
    ImGui::PushFont(fontBrand_);
    ImGui::PushTextWrapPos(iOrigin.x + iPad + iW);
    const std::string titleText = featured ? featured->title : featSys->displayName;
    ImGui::TextColored(t.text, "%s", titleText.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    y = ImGui::GetItemRectMax().y + 6.0f;

    if (featStats && featStats->rating > 0) {
        drawRatingStars(inspDraw, ImVec2(iOrigin.x + iPad, y), featStats->rating, 5.5f, 14.5f, t);
        y += 18.0f;
    }

    y += 4.0f;
    if (featured) {
        const std::string extUpper = uiToUpper(stripLeadingDot(featured->romPath.extension().string()));
        const uint64_t playSec = featStats ? featStats->totalPlaySeconds : 0;
        const int64_t lastEpoch = featStats ? featStats->lastPlayedEpoch : 0;
        drawMetaRow(inspDraw, iOrigin.x + iPad, y, iW, "FORMATO", extUpper, t, fontSmall_);
        y += 26.0f;
        drawMetaRow(inspDraw, iOrigin.x + iPad, y, iW, "TAMANHO", formatFileSize(featured->sizeBytes), t, fontSmall_);
        y += 26.0f;
        const ImVec4 coreCol = featCoreOk ? t.success : t.warning;
        drawMetaRow(inspDraw, iOrigin.x + iPad, y, iW, "CORE", featCoreOk ? "PRONTO" : "AUSENTE", t, fontSmall_, &coreCol);
        y += 26.0f;
        drawMetaRow(inspDraw, iOrigin.x + iPad, y, iW, "TEMPO", formatDuration(playSec), t, fontSmall_);
        y += 26.0f;
        drawMetaRow(inspDraw, iOrigin.x + iPad, y, iW, "ULTIMA VEZ", formatRelativeDate(lastEpoch), t, fontSmall_);
        y += 26.0f;
    } else {
        drawMetaRow(inspDraw, iOrigin.x + iPad, y, iW, "DIRETORIO",
                    config_.romsDir + "/" + featSys->romSubdir + "/", t, fontSmall_);
        y += 26.0f;
        const ImVec4 coreCol = featCoreOk ? t.success : t.warning;
        drawMetaRow(inspDraw, iOrigin.x + iPad, y, iW, "CORE",
                    featCoreOk ? "INSTALADO" : "AUSENTE", t, fontSmall_, &coreCol);
        y += 26.0f;
        drawMetaRow(inspDraw, iOrigin.x + iPad, y, iW, "RA ID",
                    std::to_string(featSys->rcSystemId), t, fontSmall_);
        y += 26.0f;
    }

    // Completion Ring row
    const AchievementSnapshot ach = resolveAchievements(featured, featStats, ra_, activeSystem_, activeGameTitle_);
    char pctBuf[16];
    std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(std::round(ach.pct * 100.0f)));
    y += 8.0f;
    ImGui::SetCursorScreenPos(ImVec2(iOrigin.x + iPad, y));
    renderCompletionRing(ach.pct, 23.0f, pctBuf);
    const ImVec2 ringMax = ImGui::GetItemRectMax();

    const float raTextX = ringMax.x + 14.0f;
    char raCount[32];
    std::snprintf(raCount, sizeof(raCount), "%zu / %zu", ach.done, ach.total);
    ImGui::PushFont(fontBodyBold_);
    inspDraw->AddText(ImVec2(raTextX, y + 7.0f), toU32(t.text), raCount);
    const ImVec2 cntSz = ImGui::CalcTextSize(raCount);
    ImGui::PopFont();
    drawTrophyIcon(inspDraw, ImVec2(raTextX + cntSz.x + 13.0f, y + 15.0f), 13.0f, toU32(t.accent));

    ImGui::PushFont(fontSmall_);
    const char* raSub = !featSys->raOfficiallyActive
        ? "AGUARDANDO ROLLOUT"
        : (ach.usingCache ? "CACHE OFFLINE" : "RETROACHIEVEMENTS");
    inspDraw->AddText(ImVec2(raTextX, y + 29.0f), toU32(t.muted), raSub);
    ImGui::PopFont();

    y = ringMax.y + 14.0f;

    // Primary actions
    if (drawPillButton(inspDraw, "##gal_insp_play", ImVec2(iOrigin.x + iPad, y), iW, 38.0f,
                       featured ? "JOGAR" : "ABRIR ROM", t, true, false, fontBodyBold_, true)) {
        if (featured) {
            launchGame(featured->romPath);
        } else {
            showAllGames_ = true;
        }
    }
    y += 46.0f;

    if (drawPillButton(inspDraw, "##gal_insp_ach", ImVec2(iOrigin.x + iPad, y), iW, 32.0f,
                       featured ? "CONQUISTAS" : "CORES & BIOS", t, false, false, fontSmall_)) {
        activeTab_ = featured ? 1 : 2;
    }
    y += 40.0f;

    if (featured) {
        const float miniGap = 6.0f;
        const float availMini = iW - miniGap * 2.0f;
        const float wCover = std::floor(availMini * 0.26f);
        const float wCopy = std::floor(availMini * 0.41f);
        const float wFav = availMini - wCover - wCopy;
        if (drawPillButton(inspDraw, "##gal_insp_cover", ImVec2(iOrigin.x + iPad, y), wCover, 28.0f,
                           "Capa", t, false, false, fontSmall_)) {
            const std::string cDir = config_.coversDir.empty() ? "covers" : config_.coversDir;
            openFolderWithToast(cDir, "Salve como: " + featured->title + ".png");
        }
        if (drawPillButton(inspDraw, "##gal_insp_copy", ImVec2(iOrigin.x + iPad + wCover + miniGap, y), wCopy, 28.0f,
                           "Copiar Nome", t, false, false, fontSmall_)) {
            copyTextToClipboard(featured->title);
            ra_.pushToast("Nome copiado", featured->title, 2.5, false);
        }
        if (drawPillButton(inspDraw, "##gal_insp_fav",
                           ImVec2(iOrigin.x + iPad + wCover + wCopy + miniGap * 2.0f, y), wFav, 28.0f,
                           featFav ? "Favorito *" : "Favorito", t, false, featFav, fontSmall_)) {
            stats_.toggleFavorite(featured->system, featured->title);
            stats_.save("stats.ini");
        }
        y += 36.0f;
    }

    if (!lastError_.empty()) {
        ImGui::SetCursorScreenPos(ImVec2(iOrigin.x + iPad, y));
        ImGui::PushTextWrapPos(iOrigin.x + iPad + iW);
        ImGui::PushFont(fontSmall_);
        ImGui::TextColored(t.danger, "%s", lastError_.c_str());
        ImGui::PopFont();
        ImGui::PopTextWrapPos();
        y = ImGui::GetItemRectMax().y + 8.0f;
    }

    ImGui::SetCursorScreenPos(ImVec2(iOrigin.x, y + 6.0f));
    ImGui::Dummy(ImVec2(1.0f, 4.0f));
    ImGui::EndChild();
}

void App::renderCinemaCarouselLayout() {
    const ThemeTokens t = buildThemeTokens(config_);
    const auto visible = buildVisibleGames(library_, filterSystem_);
    if (selectedGameIdx_ < 0 || selectedGameIdx_ >= static_cast<int>(visible.size())) {
        selectedGameIdx_ = 0;
    }

    constexpr int kVisibleSlots = 5;
    const int maxOffset = std::max(0, static_cast<int>(visible.size()) - kVisibleSlots);
    carouselOffset_ = std::clamp(carouselOffset_, 0, maxOffset);

    const ImVec2 areaOrigin = ImGui::GetCursorScreenPos();
    const float areaW = ImGui::GetContentRegionAvail().x;
    const float areaH = ImGui::GetContentRegionAvail().y;
    const float heroH = std::clamp(areaH * 0.62f, 320.0f, 480.0f);
    const float dockH = std::max(176.0f, areaH - heroH);

    ImDrawList* draw = ImGui::GetWindowDrawList();

    const GameEntry* featured = !visible.empty() ? visible[static_cast<size_t>(selectedGameIdx_)] : nullptr;
    const SystemInfo* featSys = featured
        ? findSystemInfo(featured->system)
        : (filterSystem_ != SystemId::Unknown ? findSystemInfo(filterSystem_) : findSystemInfo(SystemId::PS2));
    if (!featSys) {
        featSys = &getSupportedSystems().front();
    }
    const ImVec4 featSysCol = t.systemColor(featSys->id);
    const bool coreOk = !findCoreBinary(*featSys, config_.coresDir).empty();
    const GameStats* featStats = featured ? stats_.find(featured->system, featured->title) : nullptr;
    const bool featFav = featStats && featStats->favorite;

    // --- TOP PANORAMIC SHOWCASE (~62%) ---
    int coverW = 0, coverH = 0;
    const GLuint heroTex = featured ? getCoverTexture(featured->title, &coverW, &coverH) : 0;
    drawHeroBackdrop(draw, areaOrigin, areaW, heroH, heroTex, coverW, coverH, featSys->id, t);

    // Subtle right-corner gallery index chip
    if (!visible.empty()) {
        char idxBuf[32];
        std::snprintf(idxBuf, sizeof(idxBuf), "%02d / %02zu", selectedGameIdx_ + 1, visible.size());
        ImGui::PushFont(fontSmall_);
        const ImVec2 sz = ImGui::CalcTextSize(idxBuf);
        const ImVec2 pMax(areaOrigin.x + areaW - 36.0f, areaOrigin.y + 44.0f);
        const ImVec2 pMin(pMax.x - sz.x - 20.0f, pMax.y - 24.0f);
        draw->AddRectFilled(pMin, pMax, toU32(t.isLight ? t.surface : t.bg, 0.78f), 12.0f);
        draw->AddRect(pMin, pMax, toU32(t.border), 12.0f, 0, 1.0f);
        draw->AddText(ImVec2(pMin.x + 10.0f, pMin.y + (24.0f - sz.y) * 0.5f), toU32(t.text), idxBuf);
        ImGui::PopFont();
    }

    // Left foreground content
    ImGui::SetCursorScreenPos(ImVec2(areaOrigin.x + 48.0f, areaOrigin.y + 34.0f));
    ImGui::BeginGroup();

    std::string eyebrow = "SALAO CINEMA  \xC2\xB7  " + uiToUpper(featSys->displayName);
    if (featFav) {
        eyebrow += "  \xC2\xB7  FAVORITO";
    }
    const ImVec2 eyePos = ImGui::GetCursorScreenPos();
    draw->AddCircleFilled(ImVec2(eyePos.x + 4.0f, eyePos.y + 6.5f), 3.2f, toU32(featSysCol));
    ImGui::SetCursorScreenPos(ImVec2(eyePos.x + 14.0f, eyePos.y));
    ImGui::PushFont(fontSmall_);
    ImGui::TextColored(t.accent, "%s", eyebrow.c_str());
    ImGui::PopFont();
    if (featFav) {
        const ImVec2 eyeMax = ImGui::GetItemRectMax();
        drawStarVector(draw, ImVec2(eyeMax.x + 10.0f, eyePos.y + 6.5f), 5.0f, toU32(t.accent), true);
    }

    ImGui::Dummy(ImVec2(0.0f, 6.0f));
    const std::string heroTitle = uiToUpper(featured ? featured->title : featSys->displayName);
    const bool longTitle = (heroTitle.size() > 34);
    ImGui::PushFont(longTitle ? fontBrand_ : fontHero_);
    ImGui::PushTextWrapPos(areaOrigin.x + areaW * 0.55f);
    ImGui::TextColored(t.text, "%s", heroTitle.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopFont();

    ImGui::Dummy(ImVec2(0.0f, 6.0f));
    ImGui::PushFont(fontSmall_);
    if (featured) {
        const std::string extUpper = uiToUpper(stripLeadingDot(featured->romPath.extension().string()));
        const uint64_t playSec = featStats ? featStats->totalPlaySeconds : 0;
        const int64_t lastEpoch = featStats ? featStats->lastPlayedEpoch : 0;
        ImGui::TextColored(t.muted, "FORMATO: %s   \xC2\xB7   TAMANHO: %s   \xC2\xB7   CORE: %s",
                           extUpper.c_str(), formatFileSize(featured->sizeBytes).c_str(),
                           coreOk ? "PRONTO" : "AUSENTE");
        if (playSec > 0 || (featStats && featStats->sessionCount > 0)) {
            ImGui::TextColored(t.muted, "TEMPO: %s   \xC2\xB7   ULTIMA VEZ: %s   \xC2\xB7   SESSOES: %u",
                               formatDuration(playSec).c_str(),
                               formatRelativeDate(lastEpoch).c_str(),
                               featStats ? featStats->sessionCount : 0u);
        }
    } else {
        ImGui::TextColored(t.muted, "PASTA: %s/%s/   \xC2\xB7   CORE: %s   \xC2\xB7   RA ID: %u",
                           config_.romsDir.c_str(), featSys->romSubdir.c_str(),
                           coreOk ? "INSTALADO" : "AUSENTE", featSys->rcSystemId);
    }
    ImGui::PopFont();

    ImGui::Dummy(ImVec2(0.0f, 14.0f));
    const AchievementSnapshot ach = resolveAchievements(featured, featStats, ra_, activeSystem_, activeGameTitle_);
    char pctBuf[16];
    std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(std::round(ach.pct * 100.0f)));
    renderCompletionRing(ach.pct, 26.0f, pctBuf);

    ImGui::SameLine(0.0f, 16.0f);
    ImGui::BeginGroup();
    ImGui::Dummy(ImVec2(0.0f, 5.0f));
    ImGui::PushFont(fontBrand_);
    char countBuf[32];
    std::snprintf(countBuf, sizeof(countBuf), "%zu / %zu", ach.done, ach.total);
    ImGui::TextColored(t.text, "%s", countBuf);
    ImGui::PopFont();
    const ImVec2 trophyAnchor = ImGui::GetItemRectMax();
    drawTrophyIcon(draw, ImVec2(trophyAnchor.x + 17.0f, trophyAnchor.y - 12.0f), 15.0f, toU32(t.accent));
    ImGui::PushFont(fontSmall_);
    const char* achSub = !featSys->raOfficiallyActive
        ? "AGUARDANDO ROLLOUT RA"
        : (ach.usingCache ? "CACHE OFFLINE" : "RETROACHIEVEMENTS");
    ImGui::TextColored(t.muted, "%s", achSub);
    ImGui::PopFont();
    ImGui::EndGroup();

    ImGui::Dummy(ImVec2(0.0f, 16.0f));

    const ImVec2 btnRowPos = ImGui::GetCursorScreenPos();
    const float playW = 142.0f;
    const float playH = 42.0f;
    if (drawPillButton(draw, "##cin_play", btnRowPos, playW, playH,
                       featured ? "JOGAR" : "ABRIR ROM", t, true, false, fontBodyBold_, true)) {
        if (featured) {
            launchGame(featured->romPath);
        } else {
            showAllGames_ = true;
        }
    }

    float bx = btnRowPos.x + playW + 12.0f;
    const float ghostH = 36.0f;
    const float ghostY = btnRowPos.y + (playH - ghostH) * 0.5f;
    if (drawPillButton(draw, "##cin_ach", ImVec2(bx, ghostY), 124.0f, ghostH,
                       featured ? "CONQUISTAS" : "CORES & BIOS", t, false, false, fontSmall_)) {
        activeTab_ = featured ? 1 : 2;
    }
    bx += 132.0f;

    if (featured) {
        if (drawPillButton(draw, "##cin_cover", ImVec2(bx, ghostY), 68.0f, ghostH,
                           "Capa", t, false, false, fontSmall_)) {
            const std::string cDir = config_.coversDir.empty() ? "covers" : config_.coversDir;
            openFolderWithToast(cDir, "Salve como: " + featured->title + ".png");
        }
        bx += 76.0f;
        if (drawPillButton(draw, "##cin_fav", ImVec2(bx, ghostY), 88.0f, ghostH,
                           featFav ? "Favorito *" : "Favorito", t, false, featFav, fontSmall_)) {
            stats_.toggleFavorite(featured->system, featured->title);
            stats_.save("stats.ini");
        }
    }

    ImGui::SetCursorScreenPos(ImVec2(btnRowPos.x, btnRowPos.y + playH));
    if (!lastError_.empty()) {
        ImGui::Dummy(ImVec2(0.0f, 6.0f));
        ImGui::PushFont(fontSmall_);
        ImGui::TextColored(t.danger, "%s", lastError_.c_str());
        ImGui::PopFont();
    }
    ImGui::EndGroup();

    // --- HAIRLINE DIVIDER ---
    const float divY = areaOrigin.y + heroH;
    draw->AddLine(ImVec2(areaOrigin.x, divY), ImVec2(areaOrigin.x + areaW, divY), toU32(t.border), 1.0f);

    // --- BOTTOM FLOATING CAROUSEL DOCK (~38%) ---
    draw->AddRectFilled(ImVec2(areaOrigin.x, divY + 1.0f),
                        ImVec2(areaOrigin.x + areaW, areaOrigin.y + areaH),
                        toU32(t.bgAlt));

    // Allow gentle horizontal wheel stepping while hovering the dock
    if (!visible.empty() &&
        ImGui::IsMouseHoveringRect(ImVec2(areaOrigin.x, divY), ImVec2(areaOrigin.x + areaW, areaOrigin.y + areaH)) &&
        !ImGui::IsAnyItemActive()) {
        const float wheel = ImGui::GetIO().MouseWheel;
        if (wheel > 0.25f && carouselOffset_ > 0) {
            --carouselOffset_;
        } else if (wheel < -0.25f && carouselOffset_ < maxOffset) {
            ++carouselOffset_;
        }
    }

    ImGui::PushFont(fontSmall_);
    draw->AddText(ImVec2(areaOrigin.x + 36.0f, divY + 14.0f), toU32(t.text),
                  visible.empty() ? "SISTEMAS DISPONIVEIS" : "SELECAO EM CARTAZ");
    if (!visible.empty()) {
        char rangeBuf[48];
        const int endIdx = std::min(static_cast<int>(visible.size()), carouselOffset_ + kVisibleSlots);
        std::snprintf(rangeBuf, sizeof(rangeBuf), "%d-%d de %zu", carouselOffset_ + 1, endIdx, visible.size());
        const float titleW = ImGui::CalcTextSize("SELECAO EM CARTAZ").x;
        draw->AddText(ImVec2(areaOrigin.x + 36.0f + titleW + 14.0f, divY + 14.0f), toU32(t.muted), rangeBuf);
    }

    char viewAllBuf[48];
    std::snprintf(viewAllBuf, sizeof(viewAllBuf), "VER TODOS (%zu)", library_.size());
    const float vaW = ImGui::CalcTextSize(viewAllBuf).x;
    const ImVec2 vaPos(areaOrigin.x + areaW - 36.0f - vaW - 8.0f, divY + 10.0f);
    ImGui::SetCursorScreenPos(vaPos);
    if (ImGui::InvisibleButton("##cin_view_all", ImVec2(vaW + 10.0f, 22.0f))) {
        showAllGames_ = true;
    }
    draw->AddText(ImVec2(vaPos.x + 4.0f, divY + 14.0f),
                  toU32(ImGui::IsItemHovered() ? t.accent : t.muted), viewAllBuf);
    ImGui::PopFont();

    const float cardsTop = divY + 46.0f;
    const float cardH = std::clamp(dockH - 64.0f, 128.0f, 186.0f);
    const float gap = 16.0f;

    if (!visible.empty()) {
        const float navRadius = 18.0f;
        const float dockSideMargin = 76.0f;
        const float innerDockW = std::max(400.0f, areaW - dockSideMargin * 2.0f);
        const float cardW = (innerDockW - gap * static_cast<float>(kVisibleSlots - 1)) / static_cast<float>(kVisibleSlots);
        const float navCenterY = cardsTop + cardH * 0.5f;

        auto drawNavCircle = [&](const char* id, ImVec2 center, bool right, bool enabled) -> bool {
            ImGui::SetCursorScreenPos(ImVec2(center.x - navRadius, center.y - navRadius));
            const bool clicked = ImGui::InvisibleButton(id, ImVec2(navRadius * 2.0f, navRadius * 2.0f));
            const bool hovered = enabled && ImGui::IsItemHovered();
            drawCardShadow(draw,
                           ImVec2(center.x - navRadius, center.y - navRadius),
                           ImVec2(center.x + navRadius, center.y + navRadius),
                           navRadius, t.isLight, hovered);
            draw->AddCircleFilled(center, navRadius,
                                  toU32(hovered ? t.surfaceHover : t.surface, enabled ? 1.0f : 0.50f), 32);
            draw->AddCircle(center, navRadius,
                            toU32(hovered ? t.borderStrong : t.border, enabled ? 0.90f : 0.40f), 32, 1.2f);
            drawChevronArrow(draw, center, 10.5f, right,
                             toU32(enabled ? (hovered ? t.accent : t.text) : t.muted, enabled ? 1.0f : 0.45f), 2.0f);
            return enabled && clicked;
        };

        if (drawNavCircle("##cin_prev", ImVec2(areaOrigin.x + 38.0f, navCenterY), false, carouselOffset_ > 0)) {
            --carouselOffset_;
        }
        if (drawNavCircle("##cin_next", ImVec2(areaOrigin.x + areaW - 38.0f, navCenterY), true, carouselOffset_ < maxOffset)) {
            ++carouselOffset_;
        }

        const int drawCount = std::min(kVisibleSlots, static_cast<int>(visible.size()) - carouselOffset_);
        for (int slot = 0; slot < drawCount; ++slot) {
            const int idx = carouselOffset_ + slot;
            const GameEntry* g = visible[static_cast<size_t>(idx)];
            const SystemInfo* s = findSystemInfo(g->system);
            const ImVec4 sysCol = t.systemColor(g->system);
            const GameStats* gs = stats_.find(g->system, g->title);
            const AchievementSnapshot cardAch = resolveAchievements(g, gs, ra_, activeSystem_, activeGameTitle_);
            const bool isSel = (idx == selectedGameIdx_);
            const float elevY = isSel ? -6.0f : 0.0f;

            const ImVec2 cMin(areaOrigin.x + dockSideMargin + static_cast<float>(slot) * (cardW + gap),
                              cardsTop + elevY);
            const ImVec2 cMax(cMin.x + cardW, cMin.y + cardH);

            ImGui::SetCursorScreenPos(cMin);
            ImGui::PushID(2000 + idx);
            const bool clicked = ImGui::InvisibleButton("##cin_card", ImVec2(cardW, cardH));
            const bool hovered = ImGui::IsItemHovered();
            const bool dblClicked = hovered && ImGui::IsMouseDoubleClicked(0);
            ImGui::PopID();

            if (clicked) {
                selectedGameIdx_ = idx;
            }
            if (dblClicked) {
                launchGame(g->romPath);
            }

            if (isSel) {
                // Soft luminous accent halo
                draw->AddRect(ImVec2(cMin.x - 2.0f, cMin.y - 2.0f),
                              ImVec2(cMax.x + 2.0f, cMax.y + 2.0f),
                              toU32(t.accent, t.isLight ? 0.22f : 0.28f), 11.0f, 0, 3.0f);
            }
            drawCardShadow(draw, cMin, cMax, 9.0f, t.isLight, isSel || hovered);
            draw->AddRectFilled(cMin, cMax, toU32(isSel ? t.surfaceSelected : (hovered ? t.surfaceHover : t.surface)), 9.0f);
            draw->AddRect(cMin, cMax,
                          isSel ? toU32(t.borderStrong) : (hovered ? toU32(t.accent, 0.50f) : toU32(t.border)),
                          9.0f, 0, isSel ? 1.8f : 1.0f);

            const float artPad = 7.0f;
            const float artH = cardH * 0.60f;
            const ImVec2 aMin(cMin.x + artPad, cMin.y + artPad);
            const ImVec2 aMax(cMax.x - artPad, cMin.y + artPad + artH);
            int tw = 0, th = 0;
            const GLuint tex = getCoverTexture(g->title, &tw, &th);
            drawArtworkFrame(draw, aMin, aMax, 6.0f, tex, tw, th, g->system, t, 30.0f, true);

            drawSystemChip(draw, ImVec2(aMin.x + 6.0f, aMin.y + 6.0f),
                           s ? s->shortName.c_str() : "?", sysCol, t, fontSmall_);
            if (gs && gs->favorite) {
                const ImVec2 sc(aMax.x - 12.0f, aMin.y + 12.0f);
                draw->AddCircleFilled(sc, 8.5f, toU32(t.isLight ? t.surface : t.bg, 0.84f));
                drawStarVector(draw, sc, 4.8f, toU32(t.accent), true);
            }

            draw->PushClipRect(ImVec2(cMin.x + 6.0f, aMax.y + 2.0f),
                               ImVec2(cMax.x - 6.0f, cMax.y - 4.0f), true);
            ImGui::PushFont(fontSmall_);
            const std::string shortTitle = truncateToWidth(uiToUpper(g->title), cardW - 22.0f);
            draw->AddText(ImVec2(cMin.x + 11.0f, aMax.y + 8.0f), toU32(t.text), shortTitle.c_str());

            const uint64_t playSec = gs ? gs->totalPlaySeconds : 0;
            const std::string meta = (s ? s->shortName : "?") + std::string("  \xC2\xB7  ") +
                                     (playSec > 0 ? formatDuration(playSec) : formatFileSize(g->sizeBytes));
            draw->AddText(ImVec2(cMin.x + 11.0f, aMax.y + 26.0f), toU32(t.muted),
                          truncateToWidth(meta, cardW - 22.0f).c_str());
            ImGui::PopFont();

            drawThinProgressBar(draw,
                                ImVec2(cMin.x + 11.0f, cMax.y - 12.0f),
                                ImVec2(cMax.x - 11.0f, cMax.y - 9.0f),
                                cardAch.pct, t);
            draw->PopClipRect();
        }
    } else {
        // Graceful empty library: 5 system cards side-by-side in the dock
        const auto& allSys = getSupportedSystems();
        const int sysCount = static_cast<int>(allSys.size());
        const float availW = areaW - 72.0f;
        const float wideW = (availW - gap * static_cast<float>(sysCount - 1)) / static_cast<float>(sysCount);
        for (int i = 0; i < sysCount; ++i) {
            const auto& sys = allSys[static_cast<size_t>(i)];
            const ImVec4 sysCol = t.systemColor(sys.id);
            const bool sysCoreOk = !findCoreBinary(sys, config_.coresDir).empty();
            const bool isSel = (filterSystem_ == sys.id);
            const ImVec2 cMin(areaOrigin.x + 36.0f + static_cast<float>(i) * (wideW + gap),
                              cardsTop + (isSel ? -4.0f : 0.0f));
            const ImVec2 cMax(cMin.x + wideW, cMin.y + cardH);

            ImGui::SetCursorScreenPos(cMin);
            ImGui::PushID(2500 + i);
            const bool clicked = ImGui::InvisibleButton("##cin_sys_card", ImVec2(wideW, cardH));
            const bool hovered = ImGui::IsItemHovered();
            const bool dblClicked = hovered && ImGui::IsMouseDoubleClicked(0);
            ImGui::PopID();
            if (clicked) {
                filterSystem_ = sys.id;
            }
            if (dblClicked) {
                const auto sysDir = std::filesystem::path(config_.romsDir) / sys.romSubdir;
                openFolderWithToast(sysDir, sysDir.string());
            }

            drawCardShadow(draw, cMin, cMax, 9.0f, t.isLight, isSel || hovered);
            draw->AddRectFilled(cMin, cMax, toU32(isSel ? t.surfaceSelected : (hovered ? t.surfaceHover : t.surface)), 9.0f);
            draw->AddRect(cMin, cMax,
                          isSel ? toU32(t.borderStrong) : (hovered ? toU32(sysCol, 0.65f) : toU32(t.border)),
                          9.0f, 0, isSel ? 1.8f : 1.0f);

            const float artH = cardH * 0.54f;
            const ImVec2 aMin(cMin.x + 8.0f, cMin.y + 8.0f);
            const ImVec2 aMax(cMax.x - 8.0f, cMin.y + 8.0f + artH);
            drawArtworkFrame(draw, aMin, aMax, 6.0f, 0, 0, 0, sys.id, t, 34.0f, true);

            draw->PushClipRect(cMin, cMax, true);
            ImGui::PushFont(fontBodyBold_);
            draw->AddText(ImVec2(cMin.x + 12.0f, aMax.y + 8.0f), toU32(t.text), uiToUpper(sys.shortName).c_str());
            ImGui::PopFont();
            ImGui::PushFont(fontSmall_);
            const std::string sub = "roms/" + sys.romSubdir + "/  \xC2\xB7  " + (sysCoreOk ? "PRONTO" : "PEND.");
            draw->AddText(ImVec2(cMin.x + 12.0f, cMax.y - 24.0f),
                          toU32(sysCoreOk ? t.success : t.warning),
                          truncateToWidth(sub, wideW - 24.0f).c_str());
            ImGui::PopFont();
            draw->PopClipRect();
        }
    }
}

void App::renderSwissAtelierLayout() {
    const ThemeTokens t = buildThemeTokens(config_);
    const auto visible = buildVisibleGames(library_, filterSystem_);
    if (selectedGameIdx_ < 0 || selectedGameIdx_ >= static_cast<int>(visible.size())) {
        selectedGameIdx_ = 0;
    }

    const GameEntry* featured = !visible.empty() ? visible[static_cast<size_t>(selectedGameIdx_)] : nullptr;
    const SystemInfo* featSys = featured
        ? findSystemInfo(featured->system)
        : (filterSystem_ != SystemId::Unknown ? findSystemInfo(filterSystem_) : findSystemInfo(SystemId::PS2));
    if (!featSys) {
        featSys = &getSupportedSystems().front();
    }
    const ImVec4 featSysCol = t.systemColor(featSys->id);
    const bool featCoreOk = !findCoreBinary(*featSys, config_.coresDir).empty();
    const GameStats* featStats = featured ? stats_.find(featured->system, featured->title) : nullptr;
    const bool featFav = featStats && featStats->favorite;

    const ImVec2 areaOrigin = ImGui::GetCursorScreenPos();
    const float areaW = ImGui::GetContentRegionAvail().x;
    const float areaH = ImGui::GetContentRegionAvail().y;

    const float padX = 24.0f;
    const float padY = 18.0f;
    const float splitGap = 22.0f;
    const float usableW = std::max(520.0f, areaW - padX * 2.0f - splitGap);
    const float leftW = std::floor(usableW * 0.58f);
    const float rightW = usableW - leftW;
    const float innerH = std::max(260.0f, areaH - padY * 2.0f);

    ImDrawList* stageDraw = ImGui::GetWindowDrawList();
    stageDraw->AddRectFilled(areaOrigin, ImVec2(areaOrigin.x + areaW, areaOrigin.y + areaH), toU32(t.bg));

    // --- LEFT (58%): SWISS EDITORIAL CATALOG ---
    const ImVec2 leftMin(areaOrigin.x + padX, areaOrigin.y + padY);
    ImGui::PushFont(fontSmall_);
    stageDraw->AddText(ImVec2(leftMin.x, leftMin.y + 2.0f), toU32(t.accent), "INDICE DE ARQUIVO");
    char recBuf[48];
    std::snprintf(recBuf, sizeof(recBuf), "%zu %s", visible.size(), visible.size() == 1 ? "REGISTRO" : "REGISTROS");
    const float recW = ImGui::CalcTextSize(recBuf).x;
    stageDraw->AddText(ImVec2(leftMin.x + leftW - recW, leftMin.y + 2.0f), toU32(t.muted), recBuf);
    ImGui::PopFont();

    // Filter pills + utility actions
    float fx = leftMin.x;
    const float fy = leftMin.y + 26.0f;
    const float pillH = 26.0f;
    const auto& systems = getSupportedSystems();
    ImGui::PushFont(fontSmall_);
    const float allPillW = std::max(50.0f, ImGui::CalcTextSize("TODOS").x + 16.0f);
    ImGui::PopFont();
    if (drawFilterPill(stageDraw, "##sw_flt_all", ImVec2(fx, fy), allPillW, pillH,
                       "TODOS", t.accent, filterSystem_ == SystemId::Unknown, t, fontSmall_, false)) {
        filterSystem_ = SystemId::Unknown;
        selectedGameIdx_ = 0;
    }
    fx += allPillW + 5.0f;

    for (size_t i = 0; i < systems.size(); ++i) {
        const auto& sys = systems[i];
        ImGui::PushFont(fontSmall_);
        const float sw = std::max(44.0f, ImGui::CalcTextSize(sys.shortName.c_str()).x + 22.0f);
        ImGui::PopFont();
        char pid[32];
        std::snprintf(pid, sizeof(pid), "##sw_flt_%zu", i);
        if (drawFilterPill(stageDraw, pid, ImVec2(fx, fy), sw, pillH,
                           sys.shortName.c_str(), t.systemColor(sys.id),
                           filterSystem_ == sys.id, t, fontSmall_, true)) {
            filterSystem_ = sys.id;
            selectedGameIdx_ = 0;
        }
        fx += sw + 5.0f;
    }

    const float actW = 178.0f;
    float tableTopY = fy + pillH + 16.0f;
    if (leftMin.x + leftW - actW > fx + 6.0f) {
        if (drawPillButton(stageDraw, "##sw_refresh", ImVec2(leftMin.x + leftW - actW, fy), 80.0f, pillH,
                           "Atualizar", t, false, false, fontSmall_)) {
            rescanLibrary();
        }
        if (drawPillButton(stageDraw, "##sw_roms", ImVec2(leftMin.x + leftW - 92.0f, fy), 92.0f, pillH,
                           "Abrir ROMs", t, false, false, fontSmall_)) {
            openFolderWithToast(config_.romsDir, config_.romsDir);
        }
    } else {
        const float row2Y = fy + pillH + 8.0f;
        if (drawPillButton(stageDraw, "##sw_refresh", ImVec2(leftMin.x, row2Y), 84.0f, pillH,
                           "Atualizar", t, false, false, fontSmall_)) {
            rescanLibrary();
        }
        if (drawPillButton(stageDraw, "##sw_roms", ImVec2(leftMin.x + 92.0f, row2Y), 96.0f, pillH,
                           "Abrir ROMs", t, false, false, fontSmall_)) {
            openFolderWithToast(config_.romsDir, config_.romsDir);
        }
        tableTopY = row2Y + pillH + 14.0f;
    }

    stageDraw->AddLine(ImVec2(leftMin.x, tableTopY - 7.0f),
                       ImVec2(leftMin.x + leftW, tableTopY - 7.0f),
                       toU32(t.borderStrong, t.isLight ? 0.45f : 0.35f), 1.0f);

    const float tableH = std::max(140.0f, (leftMin.y + innerH) - tableTopY);
    ImGui::SetCursorScreenPos(ImVec2(leftMin.x, tableTopY));

    if (!visible.empty()) {
        ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, t.bgAlt);
        ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, t.tableAltRow);
        ImGui::PushStyleColor(ImGuiCol_TableBorderLight, t.border);
        ImGui::PushStyleColor(ImGuiCol_TableBorderStrong, toU32(t.borderStrong, 0.40f));
        ImGui::PushStyleColor(ImGuiCol_Header, toU32(t.accent, t.isLight ? 0.16f : 0.18f));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, toU32(t.accent, t.isLight ? 0.10f : 0.12f));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, toU32(t.accent, t.isLight ? 0.22f : 0.26f));

        const ImGuiTableFlags flags = ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_BordersInnerH |
                                      ImGuiTableFlags_ScrollY |
                                      ImGuiTableFlags_SizingFixedFit;
        if (ImGui::BeginTable("swiss_catalog_table", 5, flags, ImVec2(leftW, tableH))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Sistema", ImGuiTableColumnFlags_WidthFixed, 68.0f);
            ImGui::TableSetupColumn("Jogo", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Formato", ImGuiTableColumnFlags_WidthFixed, 62.0f);
            ImGui::TableSetupColumn("Tempo", ImGuiTableColumnFlags_WidthFixed, 68.0f);
            ImGui::TableSetupColumn("RA", ImGuiTableColumnFlags_WidthFixed, 54.0f);
            ImGui::TableHeadersRow();

            for (int i = 0; i < static_cast<int>(visible.size()); ++i) {
                const GameEntry* g = visible[static_cast<size_t>(i)];
                const SystemInfo* s = findSystemInfo(g->system);
                const GameStats* gs = stats_.find(g->system, g->title);
                const AchievementSnapshot ach = resolveAchievements(g, gs, ra_, activeSystem_, activeGameTitle_);
                const bool isSel = (i == selectedGameIdx_);

                ImGui::TableNextRow(0, 34.0f);
                ImGui::TableSetColumnIndex(0);
                ImGui::TextColored(t.systemColor(g->system), "%s", s ? s->shortName.c_str() : "?");

                ImGui::TableSetColumnIndex(1);
                ImGui::PushID(3000 + i);
                const std::string displayTitle = (gs && gs->favorite)
                    ? ("* " + g->title)
                    : g->title;
                if (ImGui::Selectable(displayTitle.c_str(), isSel,
                                      ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick,
                                      ImVec2(0.0f, 26.0f))) {
                    selectedGameIdx_ = i;
                    if (ImGui::IsMouseDoubleClicked(0)) {
                        launchGame(g->romPath);
                    }
                }
                ImGui::PopID();

                ImGui::TableSetColumnIndex(2);
                const std::string extUpper = uiToUpper(stripLeadingDot(g->romPath.extension().string()));
                ImGui::TextColored(t.muted, "%s", extUpper.c_str());

                ImGui::TableSetColumnIndex(3);
                const uint64_t playSec = gs ? gs->totalPlaySeconds : 0;
                if (playSec > 0) {
                    ImGui::TextColored(t.text, "%s", formatDuration(playSec).c_str());
                } else {
                    ImGui::TextColored(t.muted, "--");
                }

                ImGui::TableSetColumnIndex(4);
                if (ach.total > 0) {
                    char pctCell[16];
                    std::snprintf(pctCell, sizeof(pctCell), "%d%%", static_cast<int>(std::round(ach.pct * 100.0f)));
                    ImGui::TextColored(ach.pct >= 0.999f ? t.success : t.accent, "%s", pctCell);
                } else {
                    ImGui::TextColored(t.muted, "--");
                }
            }
            ImGui::EndTable();
        }
        ImGui::PopStyleColor(7);
    } else {
        // Architectural empty-library catalog card
        const ImVec2 eMin(leftMin.x, tableTopY);
        const ImVec2 eMax(leftMin.x + leftW, std::min(leftMin.y + innerH, tableTopY + 340.0f));
        stageDraw->AddRectFilled(eMin, eMax, toU32(t.surface), 8.0f);
        stageDraw->AddRect(eMin, eMax, toU32(t.border), 8.0f, 0, 1.0f);

        ImGui::PushFont(fontBrand_);
        stageDraw->AddText(ImVec2(eMin.x + 24.0f, eMin.y + 22.0f), toU32(t.text), "Acervo vazio");
        ImGui::PopFont();
        ImGui::PushFont(fontSmall_);
        stageDraw->AddText(ImVec2(eMin.x + 24.0f, eMin.y + 56.0f), toU32(t.muted),
                           "Copie suas ROMs para as pastas abaixo e clique em Atualizar.");
        ImGui::PopFont();

        float ey = eMin.y + 88.0f;
        for (const auto& sys : systems) {
            const bool sysCoreOk = !findCoreBinary(sys, config_.coresDir).empty();
            const ImVec4 sc = t.systemColor(sys.id);
            const std::string leftLabel = sys.shortName + "  \xC2\xB7  " + config_.romsDir + "/" + sys.romSubdir + "/";
            const ImVec4 stCol = sysCoreOk ? t.success : t.warning;
            stageDraw->AddCircleFilled(ImVec2(eMin.x + 28.0f, ey + 6.5f), 3.0f, toU32(sc));
            drawMetaRow(stageDraw, eMin.x + 38.0f, ey, leftW - 62.0f,
                        leftLabel.c_str(), sysCoreOk ? "CORE PRONTO" : "AGUARDANDO CORE",
                        t, fontSmall_, &stCol);
            ey += 28.0f;
        }

        const float btnY = std::min(eMax.y - 48.0f, ey + 14.0f);
        if (drawPillButton(stageDraw, "##sw_empty_roms", ImVec2(eMin.x + 24.0f, btnY), 138.0f, 34.0f,
                           "Abrir Pasta ROMs", t, true, false, fontSmall_)) {
            openFolderWithToast(config_.romsDir, config_.romsDir);
        }
        if (drawPillButton(stageDraw, "##sw_empty_cores", ImVec2(eMin.x + 174.0f, btnY), 124.0f, 34.0f,
                           "Ver Cores & BIOS", t, false, false, fontSmall_)) {
            activeTab_ = 2;
        }
    }

    // --- RIGHT (42%): FIXED ARCHITECTURAL CURATORIAL DOSSIER ---
    const ImVec2 dosMin(leftMin.x + leftW + splitGap, areaOrigin.y + padY);
    const ImVec2 dosMax(dosMin.x + rightW, dosMin.y + innerH);
    drawCardShadow(stageDraw, dosMin, dosMax, 10.0f, t.isLight, false);
    stageDraw->AddRectFilled(dosMin, dosMax, toU32(t.surface), 10.0f);
    stageDraw->AddRect(dosMin, dosMax, toU32(t.border), 10.0f, 0, 1.0f);
    stageDraw->AddRectFilled(ImVec2(dosMin.x, dosMin.y),
                             ImVec2(dosMax.x, dosMin.y + 3.0f),
                             toU32(featSysCol, 0.90f), 2.0f);

    ImGui::SetCursorScreenPos(ImVec2(dosMin.x, dosMin.y + 4.0f));
    ImGui::BeginChild("swiss_dossier",
                      ImVec2(rightW, innerH - 8.0f),
                      false, ImGuiWindowFlags_NoBackground);
    ImDrawList* dosDraw = ImGui::GetWindowDrawList();
    const ImVec2 dOrigin = ImGui::GetCursorScreenPos();
    const float dPad = 24.0f;
    const float dW = ImGui::GetContentRegionAvail().x - dPad * 2.0f;

    ImGui::PushFont(fontSmall_);
    dosDraw->AddText(ImVec2(dOrigin.x + dPad, dOrigin.y + 14.0f), toU32(t.muted), "DOSSIE CURATORIAL");
    const std::string statusBadge = featured
        ? (featStats ? uiToUpper(gamePlayStatusLabel(featStats->status)) : std::string("BACKLOG"))
        : (featCoreOk ? std::string("CORE PRONTO") : std::string("SEM CORE"));
    const ImVec2 stSz = ImGui::CalcTextSize(statusBadge.c_str());
    const ImVec4 stCol = featured
        ? ((featStats && featStats->status == GamePlayStatus::Mastered) ? t.success : t.accent)
        : (featCoreOk ? t.success : t.warning);
    dosDraw->AddText(ImVec2(dOrigin.x + dPad + dW - stSz.x, dOrigin.y + 14.0f), toU32(stCol), statusBadge.c_str());
    ImGui::PopFont();

    // Architectural passe-partout cover frame
    const float coverH = std::clamp(innerH * 0.30f, 160.0f, 224.0f);
    const ImVec2 matMin(dOrigin.x + dPad, dOrigin.y + 38.0f);
    const ImVec2 matMax(matMin.x + dW, matMin.y + coverH);
    dosDraw->AddRectFilled(matMin, matMax, toU32(t.bgAlt), 6.0f);
    dosDraw->AddRect(matMin, matMax, toU32(t.border), 6.0f, 0, 1.0f);
    int cw = 0, ch = 0;
    const GLuint featTex = featured ? getCoverTexture(featured->title, &cw, &ch) : 0;
    drawArtworkFrame(dosDraw,
                     ImVec2(matMin.x + 8.0f, matMin.y + 8.0f),
                     ImVec2(matMax.x - 8.0f, matMax.y - 8.0f),
                     4.0f, featTex, cw, ch, featSys->id, t, 56.0f, true);
    drawSystemChip(dosDraw, ImVec2(matMin.x + 16.0f, matMin.y + 16.0f),
                   featSys->shortName.c_str(), featSysCol, t, fontSmall_);

    float y = matMax.y + 16.0f;
    ImGui::SetCursorScreenPos(ImVec2(dOrigin.x + dPad, y));
    ImGui::PushFont(fontBrand_);
    ImGui::PushTextWrapPos(dOrigin.x + dPad + dW);
    ImGui::TextColored(t.text, "%s", featured ? featured->title.c_str() : featSys->displayName.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    y = ImGui::GetItemRectMax().y + 6.0f;

    if (featured) {
        drawRatingStars(dosDraw, ImVec2(dOrigin.x + dPad, y), featStats ? featStats->rating : 0, 5.5f, 15.0f, t);
        ImGui::PushFont(fontSmall_);
        const std::string subStat = gamePlayStatusLabel(featStats ? featStats->status : GamePlayStatus::Backlog);
        dosDraw->AddText(ImVec2(dOrigin.x + dPad + 86.0f, y - 1.0f), toU32(t.muted), subStat.c_str());
        ImGui::PopFont();
        y += 20.0f;
    }

    y += 4.0f;
    // Swiss 2-column architectural metadata cells
    const float colGap = 20.0f;
    const float halfW = (dW - colGap) * 0.5f;
    if (featured) {
        const std::string extUpper = uiToUpper(stripLeadingDot(featured->romPath.extension().string()));
        const uint64_t playSec = featStats ? featStats->totalPlaySeconds : 0;
        const int64_t lastEpoch = featStats ? featStats->lastPlayedEpoch : 0;
        const ImVec4 coreCol = featCoreOk ? t.success : t.warning;

        drawMetaRow(dosDraw, dOrigin.x + dPad, y, halfW, "SISTEMA", featSys->shortName, t, fontSmall_);
        drawMetaRow(dosDraw, dOrigin.x + dPad + halfW + colGap, y, halfW, "FORMATO", extUpper, t, fontSmall_);
        y += 28.0f;
        drawMetaRow(dosDraw, dOrigin.x + dPad, y, halfW, "TAMANHO", formatFileSize(featured->sizeBytes), t, fontSmall_);
        drawMetaRow(dosDraw, dOrigin.x + dPad + halfW + colGap, y, halfW, "CORE",
                    featCoreOk ? "PRONTO" : "AUSENTE", t, fontSmall_, &coreCol);
        y += 28.0f;
        drawMetaRow(dosDraw, dOrigin.x + dPad, y, halfW, "TEMPO", formatDuration(playSec), t, fontSmall_);
        drawMetaRow(dosDraw, dOrigin.x + dPad + halfW + colGap, y, halfW, "ULTIMA", formatRelativeDate(lastEpoch), t, fontSmall_);
        y += 30.0f;
    } else {
        const ImVec4 coreCol = featCoreOk ? t.success : t.warning;
        drawMetaRow(dosDraw, dOrigin.x + dPad, y, dW, "DIRETORIO",
                    config_.romsDir + "/" + featSys->romSubdir + "/", t, fontSmall_);
        y += 28.0f;
        drawMetaRow(dosDraw, dOrigin.x + dPad, y, halfW, "CORE",
                    featCoreOk ? "INSTALADO" : "AUSENTE", t, fontSmall_, &coreCol);
        drawMetaRow(dosDraw, dOrigin.x + dPad + halfW + colGap, y, halfW, "RA ID",
                    std::to_string(featSys->rcSystemId), t, fontSmall_);
        y += 30.0f;
    }

    // Completion Ring row
    const AchievementSnapshot ach = resolveAchievements(featured, featStats, ra_, activeSystem_, activeGameTitle_);
    char pctBuf[16];
    std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(std::round(ach.pct * 100.0f)));
    ImGui::SetCursorScreenPos(ImVec2(dOrigin.x + dPad, y));
    renderCompletionRing(ach.pct, 23.0f, pctBuf);
    const ImVec2 ringMax = ImGui::GetItemRectMax();

    const float raTextX = ringMax.x + 14.0f;
    char raCount[32];
    std::snprintf(raCount, sizeof(raCount), "%zu / %zu", ach.done, ach.total);
    ImGui::PushFont(fontBodyBold_);
    dosDraw->AddText(ImVec2(raTextX, y + 6.0f), toU32(t.text), raCount);
    const ImVec2 cntSz = ImGui::CalcTextSize(raCount);
    ImGui::PopFont();
    drawTrophyIcon(dosDraw, ImVec2(raTextX + cntSz.x + 13.0f, y + 14.0f), 13.0f, toU32(t.accent));
    ImGui::PushFont(fontSmall_);
    const char* raSub = !featSys->raOfficiallyActive
        ? "AGUARDANDO ROLLOUT"
        : (ach.usingCache ? "CACHE OFFLINE" : "RETROACHIEVEMENTS");
    dosDraw->AddText(ImVec2(raTextX, y + 28.0f), toU32(t.muted), raSub);
    ImGui::PopFont();

    y = ringMax.y + 16.0f;

    // Symmetrical Swiss primary action bar
    const float btnGap = 10.0f;
    const float halfBtnW = (dW - btnGap) * 0.5f;
    if (drawPillButton(dosDraw, "##sw_dos_play", ImVec2(dOrigin.x + dPad, y), halfBtnW, 38.0f,
                       featured ? "JOGAR" : "ABRIR ROM", t, true, false, fontBodyBold_, true)) {
        if (featured) {
            launchGame(featured->romPath);
        } else {
            showAllGames_ = true;
        }
    }
    if (drawPillButton(dosDraw, "##sw_dos_ach", ImVec2(dOrigin.x + dPad + halfBtnW + btnGap, y), halfBtnW, 38.0f,
                       featured ? "CONQUISTAS" : "CORES & BIOS", t, false, false, fontSmall_)) {
        activeTab_ = featured ? 1 : 2;
    }
    y += 46.0f;

    if (featured) {
        const float triGap = 8.0f;
        const float triW = (dW - triGap * 2.0f) / 3.0f;
        if (drawPillButton(dosDraw, "##sw_dos_cover", ImVec2(dOrigin.x + dPad, y), triW, 30.0f,
                           "CAPA", t, false, false, fontSmall_)) {
            const std::string cDir = config_.coversDir.empty() ? "covers" : config_.coversDir;
            openFolderWithToast(cDir, "Salve como: " + featured->title + ".png");
        }
        if (drawPillButton(dosDraw, "##sw_dos_copy", ImVec2(dOrigin.x + dPad + triW + triGap, y), triW, 30.0f,
                           "COPIAR", t, false, false, fontSmall_)) {
            copyTextToClipboard(featured->title);
            ra_.pushToast("Nome copiado", featured->title, 2.5, false);
        }
        if (drawPillButton(dosDraw, "##sw_dos_fav",
                           ImVec2(dOrigin.x + dPad + (triW + triGap) * 2.0f, y), triW, 30.0f,
                           featFav ? "FAVORITO *" : "FAVORITO", t, false, featFav, fontSmall_)) {
            stats_.toggleFavorite(featured->system, featured->title);
            stats_.save("stats.ini");
        }
        y += 38.0f;
    }

    if (!lastError_.empty()) {
        ImGui::SetCursorScreenPos(ImVec2(dOrigin.x + dPad, y));
        ImGui::PushTextWrapPos(dOrigin.x + dPad + dW);
        ImGui::PushFont(fontSmall_);
        ImGui::TextColored(t.danger, "%s", lastError_.c_str());
        ImGui::PopFont();
        ImGui::PopTextWrapPos();
        y = ImGui::GetItemRectMax().y + 8.0f;
    }

    ImGui::SetCursorScreenPos(ImVec2(dOrigin.x, y + 6.0f));
    ImGui::Dummy(ImVec2(1.0f, 4.0f));
    ImGui::EndChild();
}

void App::drawLayoutMiniPreview(ImDrawList* draw,
                                UiLayout layout,
                                ImVec2 pMin,
                                ImVec2 pMax,
                                bool selected) const {
    const float w = pMax.x - pMin.x;
    const float h = pMax.y - pMin.y;
    if (w < 40.0f || h < 28.0f) {
        return;
    }

    // Signature preview palette per layout (matching theme presets 0, 5, 6, 7)
    ImVec4 bg, panel, accent, text, mutedLine, artTint;
    switch (layout) {
        case UiLayout::IvoryGallery:
            bg = hexToColor("#f4f1ea");
            panel = hexToColor("#ffffff");
            accent = hexToColor("#8c6d3f");
            text = hexToColor("#1f1d1a");
            mutedLine = lerpColor(bg, text, 0.20f, 1.0f);
            artTint = hexToColor("#dcd4c5");
            break;
        case UiLayout::CinemaCarousel:
            bg = hexToColor("#0a0d14");
            panel = hexToColor("#121723");
            accent = hexToColor("#d6c4a0");
            text = hexToColor("#f2f0eb");
            mutedLine = ImVec4(0.95f, 0.94f, 0.90f, 0.16f);
            artTint = hexToColor("#253652");
            break;
        case UiLayout::SwissAtelier:
            bg = hexToColor("#101312");
            panel = hexToColor("#181d1b");
            accent = hexToColor("#8fb996");
            text = hexToColor("#ebeae4");
            mutedLine = ImVec4(0.92f, 0.92f, 0.89f, 0.14f);
            artTint = hexToColor("#2a3a31");
            break;
        case UiLayout::Editorial:
        default:
            bg = hexToColor("#0b0b0d");
            panel = hexToColor("#141418");
            accent = hexToColor("#c8a96e");
            text = hexToColor("#efeae0");
            mutedLine = ImVec4(0.94f, 0.92f, 0.88f, 0.15f);
            artTint = hexToColor("#2a241b");
            break;
    }

    const float rounding = 6.0f;
    const float topBarH = std::max(10.0f, h * 0.14f);
    draw->PushClipRect(pMin, pMax, true);

    draw->AddRectFilled(pMin, pMax, toU32(bg), rounding);
    // Miniature top bar
    draw->AddRectFilled(pMin, ImVec2(pMax.x, pMin.y + topBarH), toU32(panel), rounding, ImDrawFlags_RoundCornersTop);
    draw->AddLine(ImVec2(pMin.x, pMin.y + topBarH), ImVec2(pMax.x, pMin.y + topBarH),
                  toU32(accent, 0.25f), 1.0f);
    draw->AddRectFilled(ImVec2(pMin.x + 8.0f, pMin.y + topBarH * 0.34f),
                        ImVec2(pMin.x + 8.0f + w * 0.18f, pMin.y + topBarH * 0.66f),
                        toU32(accent, 0.85f), 1.5f);
    draw->AddCircleFilled(ImVec2(pMax.x - 10.0f, pMin.y + topBarH * 0.5f), 2.5f, toU32(accent, 0.80f));

    const float bodyTop = pMin.y + topBarH;
    const float bodyH = pMax.y - bodyTop;

    switch (layout) {
        case UiLayout::IvoryGallery: {
            // Horizontal nav bar with bronze active underline
            const float navH = std::max(8.0f, bodyH * 0.12f);
            draw->AddRectFilled(ImVec2(pMin.x, bodyTop), ImVec2(pMax.x, bodyTop + navH),
                                toU32(shiftColor(bg, -0.025f)));
            draw->AddLine(ImVec2(pMin.x, bodyTop + navH), ImVec2(pMax.x, bodyTop + navH),
                          toU32(mutedLine), 1.0f);
            for (int i = 0; i < 4; ++i) {
                const float lx = pMin.x + 8.0f + static_cast<float>(i) * 18.0f;
                draw->AddRectFilled(ImVec2(lx, bodyTop + navH * 0.38f),
                                    ImVec2(lx + 12.0f, bodyTop + navH * 0.62f),
                                    toU32(i == 0 ? accent : text, i == 0 ? 0.90f : 0.35f), 1.0f);
            }
            draw->AddLine(ImVec2(pMin.x + 7.0f, bodyTop + navH - 1.0f),
                          ImVec2(pMin.x + 21.0f, bodyTop + navH - 1.0f), toU32(accent), 1.6f);

            // Left 3x2 framed poster grid + right curatorial inspector
            const float pad = 6.0f;
            const float stageTop = bodyTop + navH + pad;
            const float stageH = pMax.y - stageTop - pad;
            const float inspW = w * 0.28f;
            const float gridW = w - inspW - pad * 3.0f;

            const int cols = 3;
            const int rows = 2;
            const float gap = 4.0f;
            const float cw = (gridW - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
            const float ch = (stageH - gap * static_cast<float>(rows - 1)) / static_cast<float>(rows);
            for (int r = 0; r < rows; ++r) {
                for (int c = 0; c < cols; ++c) {
                    const ImVec2 cMin(pMin.x + pad + static_cast<float>(c) * (cw + gap),
                                      stageTop + static_cast<float>(r) * (ch + gap));
                    const ImVec2 cMax(cMin.x + cw, cMin.y + ch);
                    const bool hi = (r == 0 && c == 0);
                    draw->AddRectFilled(cMin, cMax, toU32(panel), 2.5f);
                    draw->AddRectFilled(ImVec2(cMin.x + 2.5f, cMin.y + 2.5f),
                                        ImVec2(cMax.x - 2.5f, cMax.y - ch * 0.26f),
                                        toU32(hi ? accent : artTint, hi ? 0.35f : 0.85f), 1.5f);
                    draw->AddRect(cMin, cMax, toU32(hi ? accent : mutedLine, hi ? 0.92f : 0.70f),
                                  2.5f, 0, hi ? 1.2f : 0.7f);
                }
            }

            // Right inspector card
            const ImVec2 iMin(pMax.x - pad - inspW, stageTop);
            const ImVec2 iMax(pMax.x - pad, stageTop + stageH);
            draw->AddRectFilled(iMin, iMax, toU32(panel), 3.0f);
            draw->AddRect(iMin, iMax, toU32(mutedLine, 0.80f), 3.0f, 0, 0.8f);
            draw->AddRectFilled(ImVec2(iMin.x + 4.0f, iMin.y + 4.0f),
                                ImVec2(iMax.x - 4.0f, iMin.y + stageH * 0.42f),
                                toU32(artTint), 2.0f);
            draw->AddRectFilled(ImVec2(iMin.x + 4.0f, iMin.y + stageH * 0.50f),
                                ImVec2(iMax.x - 10.0f, iMin.y + stageH * 0.57f),
                                toU32(text, 0.75f), 1.0f);
            draw->AddRectFilled(ImVec2(iMin.x + 4.0f, iMax.y - 11.0f),
                                ImVec2(iMax.x - 4.0f, iMax.y - 4.0f),
                                toU32(accent), 3.5f);
            break;
        }
        case UiLayout::CinemaCarousel: {
            // Horizontal nav bar
            const float navH = std::max(8.0f, bodyH * 0.12f);
            draw->AddRectFilled(ImVec2(pMin.x, bodyTop), ImVec2(pMax.x, bodyTop + navH),
                                toU32(panel, 0.88f));
            draw->AddLine(ImVec2(pMin.x, bodyTop + navH), ImVec2(pMax.x, bodyTop + navH),
                          toU32(mutedLine), 1.0f);
            draw->AddLine(ImVec2(pMin.x + 8.0f, bodyTop + navH - 1.0f),
                          ImVec2(pMin.x + 24.0f, bodyTop + navH - 1.0f), toU32(accent), 1.5f);

            // Wide panoramic hero
            const float heroTop = bodyTop + navH;
            const float heroH = (pMax.y - heroTop) * 0.58f;
            draw->AddRectFilledMultiColor(
                ImVec2(pMin.x, heroTop), ImVec2(pMax.x, heroTop + heroH),
                toU32(bg), toU32(artTint), toU32(artTint), toU32(bg));
            draw->AddCircle(ImVec2(pMax.x - w * 0.24f, heroTop + heroH * 0.52f), heroH * 0.42f,
                            toU32(accent, 0.28f), 24, 1.0f);
            draw->AddRectFilled(ImVec2(pMin.x + 10.0f, heroTop + heroH * 0.26f),
                                ImVec2(pMin.x + w * 0.36f, heroTop + heroH * 0.40f),
                                toU32(text, 0.88f), 1.5f);
            draw->AddCircle(ImVec2(pMin.x + 15.0f, heroTop + heroH * 0.60f), 4.5f, toU32(accent), 16, 1.3f);
            draw->AddRectFilled(ImVec2(pMin.x + 10.0f, heroTop + heroH * 0.78f),
                                ImVec2(pMin.x + 34.0f, heroTop + heroH * 0.92f),
                                toU32(accent), 4.0f);

            // Bottom floating carousel with center elevated card
            const float divY = heroTop + heroH;
            draw->AddLine(ImVec2(pMin.x, divY), ImVec2(pMax.x, divY), toU32(accent, 0.22f), 1.0f);
            const float dockPadX = 14.0f;
            const float dockW = w - dockPadX * 2.0f;
            const float gap = 4.0f;
            const float cw = (dockW - gap * 4.0f) / 5.0f;
            const float ch = (pMax.y - divY) - 10.0f;
            for (int i = 0; i < 5; ++i) {
                const bool center = (i == 2);
                const float elev = center ? -3.0f : 0.0f;
                const ImVec2 cMin(pMin.x + dockPadX + static_cast<float>(i) * (cw + gap),
                                  divY + 6.0f + elev);
                const ImVec2 cMax(cMin.x + cw, cMin.y + ch);
                draw->AddRectFilled(cMin, cMax, toU32(center ? artTint : panel), 2.5f);
                draw->AddRect(cMin, cMax, toU32(center ? accent : mutedLine, center ? 0.95f : 0.65f),
                              2.5f, 0, center ? 1.4f : 0.7f);
            }
            // Tiny chevron dots
            drawChevronArrow(draw, ImVec2(pMin.x + 7.0f, divY + 6.0f + ch * 0.5f), 4.0f, false, toU32(accent, 0.8f), 1.2f);
            drawChevronArrow(draw, ImVec2(pMax.x - 7.0f, divY + 6.0f + ch * 0.5f), 4.0f, true, toU32(accent, 0.8f), 1.2f);
            break;
        }
        case UiLayout::SwissAtelier: {
            // Narrow left rail
            const float railW = w * 0.14f;
            draw->AddRectFilled(ImVec2(pMin.x, bodyTop), ImVec2(pMin.x + railW, pMax.y), toU32(panel));
            draw->AddLine(ImVec2(pMin.x + railW, bodyTop), ImVec2(pMin.x + railW, pMax.y),
                          toU32(mutedLine), 1.0f);
            for (int i = 0; i < 5; ++i) {
                draw->AddRectFilled(ImVec2(pMin.x + 4.0f, bodyTop + 6.0f + static_cast<float>(i) * 8.0f),
                                    ImVec2(pMin.x + railW - 4.0f, bodyTop + 9.0f + static_cast<float>(i) * 8.0f),
                                    toU32(i == 0 ? accent : text, i == 0 ? 0.85f : 0.25f), 1.0f);
            }

            // Asymmetric 58% table / 42% dossier
            const float pad = 6.0f;
            const float stageX = pMin.x + railW + pad;
            const float stageW = (pMax.x - stageX) - pad;
            const float leftW = stageW * 0.56f;
            const float tableTop = bodyTop + pad + 6.0f;

            draw->AddLine(ImVec2(stageX, tableTop), ImVec2(stageX + leftW, tableTop),
                          toU32(accent, 0.55f), 1.0f);
            for (int r = 0; r < 6; ++r) {
                const float ry = tableTop + 4.0f + static_cast<float>(r) * 7.5f;
                if (ry + 5.0f > pMax.y - pad) {
                    break;
                }
                if (r == 1) {
                    draw->AddRectFilled(ImVec2(stageX, ry - 1.0f), ImVec2(stageX + leftW, ry + 5.5f),
                                        toU32(accent, 0.22f), 1.0f);
                }
                draw->AddRectFilled(ImVec2(stageX + 2.0f, ry + 1.0f), ImVec2(stageX + 10.0f, ry + 3.5f),
                                    toU32(r == 1 ? accent : text, 0.45f), 1.0f);
                draw->AddRectFilled(ImVec2(stageX + 14.0f, ry + 1.0f), ImVec2(stageX + leftW - 6.0f, ry + 3.5f),
                                    toU32(text, 0.30f), 1.0f);
                draw->AddLine(ImVec2(stageX, ry + 6.0f), ImVec2(stageX + leftW, ry + 6.0f),
                              toU32(mutedLine, 0.65f), 0.7f);
            }

            // Right dossier card with top sage rule
            const ImVec2 dMin(stageX + leftW + pad, bodyTop + pad);
            const ImVec2 dMax(pMax.x - pad, pMax.y - pad);
            draw->AddRectFilled(dMin, dMax, toU32(panel), 3.0f);
            draw->AddRect(dMin, dMax, toU32(mutedLine, 0.80f), 3.0f, 0, 0.8f);
            draw->AddRectFilled(dMin, ImVec2(dMax.x, dMin.y + 2.0f), toU32(accent), 1.0f);
            const float dh = dMax.y - dMin.y;
            draw->AddRectFilled(ImVec2(dMin.x + 5.0f, dMin.y + 6.0f),
                                ImVec2(dMax.x - 5.0f, dMin.y + dh * 0.48f),
                                toU32(artTint), 2.0f);
            draw->AddRectFilled(ImVec2(dMin.x + 5.0f, dMin.y + dh * 0.56f),
                                ImVec2(dMax.x - 10.0f, dMin.y + dh * 0.63f),
                                toU32(text, 0.78f), 1.0f);
            draw->AddRectFilled(ImVec2(dMin.x + 5.0f, dMax.y - 11.0f),
                                ImVec2(dMin.x + (dMax.x - dMin.x) * 0.48f, dMax.y - 4.0f),
                                toU32(accent), 3.0f);
            break;
        }
        case UiLayout::Editorial:
        default: {
            // Left sidebar + hero banner + bottom cards
            const float railW = w * 0.19f;
            draw->AddRectFilled(ImVec2(pMin.x, bodyTop), ImVec2(pMin.x + railW, pMax.y), toU32(panel));
            draw->AddLine(ImVec2(pMin.x + railW, bodyTop), ImVec2(pMin.x + railW, pMax.y),
                          toU32(accent, 0.22f), 1.0f);
            for (int i = 0; i < 5; ++i) {
                const bool hi = (i == 0);
                draw->AddRectFilled(ImVec2(pMin.x + 5.0f, bodyTop + 7.0f + static_cast<float>(i) * 8.0f),
                                    ImVec2(pMin.x + railW - 5.0f, bodyTop + 10.5f + static_cast<float>(i) * 8.0f),
                                    toU32(hi ? accent : text, hi ? 0.85f : 0.28f), 1.0f);
            }

            const float sx = pMin.x + railW;
            const float sw = pMax.x - sx;
            const float heroH = bodyH * 0.58f;
            draw->AddRectFilledMultiColor(
                ImVec2(sx, bodyTop), ImVec2(pMax.x, bodyTop + heroH),
                toU32(bg), toU32(artTint), toU32(artTint), toU32(bg));
            draw->AddCircle(ImVec2(pMax.x - sw * 0.22f, bodyTop + heroH * 0.50f), heroH * 0.38f,
                            toU32(accent, 0.28f), 20, 1.0f);
            draw->AddRectFilled(ImVec2(sx + 8.0f, bodyTop + heroH * 0.26f),
                                ImVec2(sx + sw * 0.44f, bodyTop + heroH * 0.42f),
                                toU32(text, 0.88f), 1.5f);
            draw->AddRectFilled(ImVec2(sx + 8.0f, bodyTop + heroH * 0.68f),
                                ImVec2(sx + 32.0f, bodyTop + heroH * 0.86f),
                                toU32(accent), 4.0f);

            const float divY = bodyTop + heroH;
            draw->AddLine(ImVec2(sx, divY), ImVec2(pMax.x, divY), toU32(accent, 0.22f), 1.0f);
            const float pad = 6.0f;
            const float gap = 4.0f;
            const float cw = (sw - pad * 2.0f - gap * 3.0f) / 4.0f;
            const float ch = (pMax.y - divY) - pad * 2.0f;
            for (int i = 0; i < 4; ++i) {
                const ImVec2 cMin(sx + pad + static_cast<float>(i) * (cw + gap), divY + pad);
                const ImVec2 cMax(cMin.x + cw, cMin.y + ch);
                draw->AddRectFilled(cMin, cMax, toU32(panel), 2.5f);
                draw->AddRect(cMin, cMax, toU32(i == 0 ? accent : mutedLine, i == 0 ? 0.85f : 0.60f),
                              2.5f, 0, i == 0 ? 1.1f : 0.7f);
            }
            break;
        }
    }

    draw->PopClipRect();
    draw->AddRect(pMin, pMax,
                  toU32(selected ? accent : mutedLine, selected ? 0.98f : 0.75f),
                  rounding, 0, selected ? 2.0f : 1.0f);
}

} // namespace retrohub
