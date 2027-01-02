#include "app.hpp"
#include "external_launcher.hpp"

#include <imgui.h>
#include <imgui_impl_opengl2.h>
#include <imgui_impl_sdl2.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace retrohub {

namespace {

void copyToBuf(char* dst, size_t dstSize, const std::string& src) {
    if (dstSize == 0) return;
    std::strncpy(dst, src.c_str(), dstSize - 1);
    dst[dstSize - 1] = '\0';
}

bool editHexColor(const char* label, std::string& hex) {
    float rgb[3];
    const ImVec4 c = hexToColor(hex);
    rgb[0] = c.x;
    rgb[1] = c.y;
    rgb[2] = c.z;
    if (ImGui::ColorEdit3(label, rgb, ImGuiColorEditFlags_NoInputs)) {
        hex = colorToHex(ImVec4(rgb[0], rgb[1], rgb[2], 1.0f));
        return true;
    }
    return false;
}

std::filesystem::path findAssetPath(const std::string& relPath) {
    std::error_code ec;
    const std::filesystem::path local(relPath);
    if (std::filesystem::is_regular_file(local, ec)) {
        return local;
    }
    if (char* base = SDL_GetBasePath()) {
        const std::filesystem::path besideExe = std::filesystem::path(base) / relPath;
        SDL_free(base);
        if (std::filesystem::is_regular_file(besideExe, ec)) {
            return besideExe;
        }
    }
    const std::filesystem::path parent = std::filesystem::path("..") / relPath;
    if (std::filesystem::is_regular_file(parent, ec)) {
        return parent;
    }
    return {};
}

std::string currentClockString() {
    const std::time_t t = std::time(nullptr);
    std::tm tmBuf{};
#if defined(_WIN32)
    localtime_s(&tmBuf, &t);
#else
    localtime_r(&t, &tmBuf);
#endif
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", tmBuf.tm_hour, tmBuf.tm_min);
    return std::string(buf);
}

// --- Top-bar Vector Icons (shared icons live in ui_theme.hpp) ---

void drawSearchIcon(ImDrawList* draw, ImVec2 center, float radius, ImU32 color) {
    draw->AddCircle(ImVec2(center.x - 1.5f, center.y - 1.5f), radius, color, 16, 1.5f);
    draw->AddLine(ImVec2(center.x + radius * 0.52f, center.y + radius * 0.52f),
                  ImVec2(center.x + radius * 1.28f, center.y + radius * 1.28f), color, 1.7f);
}

void drawAvatarIcon(ImDrawList* draw, ImVec2 center, float radius, ImU32 ringColor, ImU32 iconColor) {
    draw->AddCircle(center, radius, ringColor, 32, 1.6f);
    draw->AddCircle(ImVec2(center.x, center.y - radius * 0.22f), radius * 0.30f, iconColor, 20, 1.5f);
    draw->PathArcTo(ImVec2(center.x, center.y + radius * 0.62f), radius * 0.52f, 3.65f, 5.77f, 20);
    draw->PathStroke(iconColor, false, 1.5f);
}

} // namespace

App::App(const std::filesystem::path& configPath, const std::filesystem::path& initialRom)
    : configPath_(configPath), initialRom_(initialRom) {
    config_ = AppConfig::load(configPath_);
}

App::~App() {
    stopGame();
    stats_.save("stats.ini");
    releaseIconPreview();
    releaseCoverTextures();
    closeAudio();
    if (controller_) {
        SDL_GameControllerClose(controller_);
        controller_ = nullptr;
    }
    if (videoTexture_) {
        glDeleteTextures(1, &videoTexture_);
        videoTexture_ = 0;
    }
    if (ImGui::GetCurrentContext()) {
        ImGui_ImplOpenGL2_Shutdown();
        ImGui_ImplSDL2_Shutdown();
        ImGui::DestroyContext();
    }
    if (glContext_) {
        SDL_GL_DeleteContext(glContext_);
        glContext_ = nullptr;
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    SDL_Quit();
}

void App::releaseIconPreview() {
    if (iconPreviewTex_ != 0) {
        glDeleteTextures(1, &iconPreviewTex_);
        iconPreviewTex_ = 0;
    }
    iconPreviewW_ = 0;
    iconPreviewH_ = 0;
}

void App::applyWindowIcon() {
    std::error_code ec;
    std::filesystem::path iconPath;
    if (!config_.customIconPath.empty()) {
        const std::filesystem::path custom(config_.customIconPath);
        if (std::filesystem::is_regular_file(custom, ec)) {
            iconPath = custom;
        }
    }
    if (iconPath.empty()) {
        iconPath = findAssetPath("assets/icon/retrohubemu.png");
    }
    if (iconPath.empty()) {
        return;
    }

    int w = 0, h = 0, comp = 0;
    unsigned char* data = stbi_load(iconPath.string().c_str(), &w, &h, &comp, 4);
    if (!data) {
        appendLog("Aviso: nao foi possivel carregar icone: " + iconPath.string());
        return;
    }

    if (window_) {
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
        const Uint32 rmask = 0xff000000u;
        const Uint32 gmask = 0x00ff0000u;
        const Uint32 bmask = 0x0000ff00u;
        const Uint32 amask = 0x000000ffu;
#else
        const Uint32 rmask = 0x000000ffu;
        const Uint32 gmask = 0x0000ff00u;
        const Uint32 bmask = 0x00ff0000u;
        const Uint32 amask = 0xff000000u;
#endif
        SDL_Surface* surf = SDL_CreateRGBSurfaceFrom(data, w, h, 32, w * 4, rmask, gmask, bmask, amask);
        if (surf) {
            SDL_SetWindowIcon(window_, surf);
            SDL_FreeSurface(surf);
        }
    }

    releaseIconPreview();
    if (glContext_) {
        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        iconPreviewTex_ = tex;
        iconPreviewW_ = w;
        iconPreviewH_ = h;
    }

    stbi_image_free(data);
}

void App::openFolderWithToast(const std::filesystem::path& dir, const std::string& label) {
    std::string err;
    if (!openFolderInExplorer(dir, err)) {
        appendLog("Erro ao abrir pasta (" + dir.string() + "): " + err);
        ra_.pushToast("Erro ao abrir pasta", err, 4.0, true);
    } else {
        ra_.pushToast("Pasta aberta", label.empty() ? dir.string() : label, 2.5, false);
    }
}

std::string App::resolveGameTitle(const SystemInfo& /*sys*/, const std::filesystem::path& romPath) const {
    const std::filesystem::path norm = romPath.lexically_normal();
    for (const auto& entry : library_) {
        if (entry.romPath.lexically_normal() == norm || entry.romPath == romPath) {
            return entry.title;
        }
    }
    return romPath.stem().string();
}

void App::releaseCoverTextures() {
    for (auto& kv : coverCache_) {
        if (kv.second.id != 0) {
            glDeleteTextures(1, &kv.second.id);
        }
    }
    coverCache_.clear();
}

GLuint App::getCoverTexture(const std::string& stem, int* outW, int* outH) {
    auto it = coverCache_.find(stem);
    if (it != coverCache_.end()) {
        if (outW) *outW = it->second.width;
        if (outH) *outH = it->second.height;
        return it->second.id;
    }

    CoverTexture entry;
    entry.attempted = true;

    const std::filesystem::path coversBase(config_.coversDir.empty() ? "covers" : config_.coversDir);
    const std::vector<std::string> exts = {".png", ".jpg", ".jpeg", ".bmp"};
    std::filesystem::path found;
    std::error_code ec;
    for (const auto& ext : exts) {
        const auto p = coversBase / (stem + ext);
        if (std::filesystem::is_regular_file(p, ec)) {
            found = p;
            break;
        }
    }

    if (!found.empty()) {
        int w = 0, h = 0, comp = 0;
        unsigned char* data = stbi_load(found.string().c_str(), &w, &h, &comp, 4);
        if (data) {
            GLuint tex = 0;
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
            stbi_image_free(data);
            entry.id = tex;
            entry.width = w;
            entry.height = h;
        }
    }

    coverCache_[stem] = entry;
    if (outW) *outW = entry.width;
    if (outH) *outH = entry.height;
    return entry.id;
}

void App::appendLog(const std::string& line) {
    std::lock_guard<std::mutex> lock(logMutex_);
    logs_.push_back(line);
    if (logs_.size() > 300) {
        logs_.erase(logs_.begin(), logs_.begin() + 50);
    }
}

void App::loadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    ImFontConfig cfg;
    cfg.OversampleH = 3;
    cfg.OversampleV = 2;
    cfg.PixelSnapH = false;

    const auto latoReg = findAssetPath("assets/fonts/Lato-Regular.ttf");
    const auto latoBold = findAssetPath("assets/fonts/Lato-Bold.ttf");
    const auto cinzel = findAssetPath("assets/fonts/Cinzel.ttf");

    if (!latoReg.empty()) {
        fontBody_ = io.Fonts->AddFontFromFileTTF(latoReg.string().c_str(), 15.5f, &cfg, io.Fonts->GetGlyphRangesDefault());
        fontSmall_ = io.Fonts->AddFontFromFileTTF(latoReg.string().c_str(), 12.5f, &cfg, io.Fonts->GetGlyphRangesDefault());
    }
    if (!latoBold.empty()) {
        fontBodyBold_ = io.Fonts->AddFontFromFileTTF(latoBold.string().c_str(), 15.5f, &cfg, io.Fonts->GetGlyphRangesDefault());
    }
    if (!cinzel.empty()) {
        fontBrand_ = io.Fonts->AddFontFromFileTTF(cinzel.string().c_str(), 26.0f, &cfg, io.Fonts->GetGlyphRangesDefault());
        fontHero_ = io.Fonts->AddFontFromFileTTF(cinzel.string().c_str(), 42.0f, &cfg, io.Fonts->GetGlyphRangesDefault());
    }

    if (!fontBody_) {
        fontBody_ = io.Fonts->AddFontDefault();
    }
    if (!fontBodyBold_) fontBodyBold_ = fontBody_;
    if (!fontSmall_) fontSmall_ = fontBody_;
    if (!fontBrand_) fontBrand_ = fontBodyBold_;
    if (!fontHero_) fontHero_ = fontBrand_;
    io.FontDefault = fontBody_;
}

void App::applyTheme() {
    const ThemeTokens t = buildThemeTokens(config_);
    if (t.isLight) {
        ImGui::StyleColorsLight();
    } else {
        ImGui::StyleColorsDark();
    }
    ImGuiStyle& style = ImGui::GetStyle();
    ImGuiIO& io = ImGui::GetIO();

    io.FontGlobalScale = std::clamp(config_.uiScale, 0.85f, 1.40f);
    style.AntiAliasedLines = true;
    style.AntiAliasedLinesUseTex = true;
    style.AntiAliasedFill = true;
    style.CurveTessellationTol = 0.65f;
    style.CircleTessellationMaxError = 0.15f;

    const float r = std::clamp(config_.uiRounding, 0.0f, 16.0f);
    style.WindowRounding = 0.0f;
    style.FrameRounding = std::max(4.0f, r * 0.7f);
    style.ChildRounding = r;
    style.GrabRounding = r;
    style.TabRounding = std::max(4.0f, r * 0.7f);
    style.PopupRounding = r;
    style.ScrollbarRounding = 8.0f;
    style.ScrollbarSize = 8.0f;
    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = config_.borderThickness > 0.0f ? 1.0f : 0.0f;
    style.FrameBorderSize = 1.0f;
    style.WindowPadding = ImVec2(0, 0);
    style.FramePadding = ImVec2(12, 8);
    style.ItemSpacing = ImVec2(10, 8);

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = t.text;
    colors[ImGuiCol_TextDisabled] = t.muted;
    colors[ImGuiCol_WindowBg] = t.bg;
    colors[ImGuiCol_ChildBg] = t.panel;
    colors[ImGuiCol_PopupBg] = t.isLight
        ? ImVec4(t.surface.x, t.surface.y, t.surface.z, 0.99f)
        : shiftColor(t.panel, 0.02f, 0.98f);
    colors[ImGuiCol_Border] = t.border;
    colors[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);

    colors[ImGuiCol_FrameBg] = t.isLight
        ? shiftColor(t.surface, -0.02f, 0.98f)
        : shiftColor(t.panel, 0.025f, 0.95f);
    colors[ImGuiCol_FrameBgHovered] = t.isLight
        ? shiftColor(t.surface, -0.05f, 1.0f)
        : shiftColor(t.panel, 0.055f, 1.0f);
    colors[ImGuiCol_FrameBgActive] = t.isLight
        ? shiftColor(t.surface, -0.08f, 1.0f)
        : shiftColor(t.panel, 0.08f, 1.0f);

    colors[ImGuiCol_Button] = ImVec4(t.accent.x, t.accent.y, t.accent.z, t.isLight ? 0.14f : 0.18f);
    colors[ImGuiCol_ButtonHovered] = ImVec4(t.accent.x, t.accent.y, t.accent.z, t.isLight ? 0.24f : 0.34f);
    colors[ImGuiCol_ButtonActive] = ImVec4(t.accent.x, t.accent.y, t.accent.z, t.isLight ? 0.36f : 0.50f);

    colors[ImGuiCol_Header] = ImVec4(t.accent.x, t.accent.y, t.accent.z, t.isLight ? 0.14f : 0.16f);
    colors[ImGuiCol_HeaderHovered] = ImVec4(t.accent.x, t.accent.y, t.accent.z, t.isLight ? 0.22f : 0.28f);
    colors[ImGuiCol_HeaderActive] = ImVec4(t.accent.x, t.accent.y, t.accent.z, t.isLight ? 0.32f : 0.42f);

    colors[ImGuiCol_Separator] = ImVec4(t.border.x, t.border.y, t.border.z, t.isLight ? 0.48f : t.border.w);
    colors[ImGuiCol_SeparatorHovered] = t.accent;
    colors[ImGuiCol_SeparatorActive] = t.accent;

    colors[ImGuiCol_CheckMark] = t.accent;
    colors[ImGuiCol_SliderGrab] = t.accent;
    colors[ImGuiCol_SliderGrabActive] = t.secondary;

    colors[ImGuiCol_Tab] = t.isLight
        ? shiftColor(t.bgAlt, -0.01f, 0.96f)
        : shiftColor(t.panel, 0.02f, 0.95f);
    colors[ImGuiCol_TabHovered] = ImVec4(t.accent.x, t.accent.y, t.accent.z, t.isLight ? 0.26f : 0.34f);
    colors[ImGuiCol_TabSelected] = ImVec4(t.accent.x, t.accent.y, t.accent.z, t.isLight ? 0.34f : 0.48f);

    colors[ImGuiCol_PlotHistogram] = t.accent;
    colors[ImGuiCol_PlotHistogramHovered] = t.secondary;
    colors[ImGuiCol_TableHeaderBg] = t.isLight ? t.bgAlt : shiftColor(t.panel, 0.03f, 1.0f);
    colors[ImGuiCol_TableBorderLight] = ImVec4(t.border.x, t.border.y, t.border.z, t.isLight ? 0.35f : 0.55f);
    colors[ImGuiCol_TableBorderStrong] = t.isLight ? t.border : ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.22f);
    colors[ImGuiCol_TableRowBgAlt] = t.tableAltRow;

    colors[ImGuiCol_ScrollbarBg] = ImVec4(t.bgAlt.x, t.bgAlt.y, t.bgAlt.z, t.isLight ? 0.55f : 0.35f);
    colors[ImGuiCol_ScrollbarGrab] = ImVec4(t.accent.x, t.accent.y, t.accent.z, t.isLight ? 0.36f : 0.30f);
    colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(t.accent.x, t.accent.y, t.accent.z, t.isLight ? 0.55f : 0.48f);
    colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(t.accent.x, t.accent.y, t.accent.z, t.isLight ? 0.72f : 0.65f);

    colors[ImGuiCol_TextSelectedBg] = ImVec4(t.accent.x, t.accent.y, t.accent.z, t.isLight ? 0.24f : 0.32f);
    colors[ImGuiCol_NavCursor] = t.accent;
}

bool App::init() {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "SDL_Init erro: %s\n", SDL_GetError());
        return false;
    }

    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 4);

    window_ = SDL_CreateWindow(
        "RetroHubEmu - Luxury Emulation Suite",
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        config_.windowWidth,
        config_.windowHeight,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI
    );
    if (!window_) {
        // Fallback without MSAA if driver rejects it
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);
        window_ = SDL_CreateWindow(
            "RetroHubEmu - Luxury Emulation Suite",
            SDL_WINDOWPOS_CENTERED,
            SDL_WINDOWPOS_CENTERED,
            config_.windowWidth,
            config_.windowHeight,
            SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI
        );
    }
    if (!window_) {
        std::fprintf(stderr, "SDL_CreateWindow erro: %s\n", SDL_GetError());
        return false;
    }

    glContext_ = SDL_GL_CreateContext(window_);
    if (!glContext_) {
        std::fprintf(stderr, "SDL_GL_CreateContext erro: %s\n", SDL_GetError());
        return false;
    }
    SDL_GL_MakeCurrent(window_, glContext_);
    SDL_GL_SetSwapInterval(config_.vsyncEnabled ? 1 : 0);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    loadFonts();
    applyTheme();

    ImGui_ImplSDL2_InitForOpenGL(window_, glContext_);
    ImGui_ImplOpenGL2_Init();

    glGenTextures(1, &videoTexture_);
    glBindTexture(GL_TEXTURE_2D, videoTexture_);
    applyVideoFilter();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    applyWindowIcon();

    copyToBuf(raUserBuf_, sizeof(raUserBuf_), config_.raUsername);
    copyToBuf(raHostBuf_, sizeof(raHostBuf_), config_.raHost);
    copyToBuf(romsDirBuf_, sizeof(romsDirBuf_), config_.romsDir);
    copyToBuf(coversDirBuf_, sizeof(coversDirBuf_), config_.coversDir);
    copyToBuf(coresDirBuf_, sizeof(coresDirBuf_), config_.coresDir);
    copyToBuf(systemDirBuf_, sizeof(systemDirBuf_), config_.systemDir);
    copyToBuf(savesDirBuf_, sizeof(savesDirBuf_), config_.savesDir);
    copyToBuf(customIconPathBuf_, sizeof(customIconPathBuf_), config_.customIconPath);
    lastSavedToken_ = config_.raToken;

    std::error_code ec;
    for (const auto& sys : getSupportedSystems()) {
        std::filesystem::create_directories(std::filesystem::path(config_.romsDir) / sys.romSubdir, ec);
    }
    std::filesystem::create_directories(config_.coresDir, ec);
    std::filesystem::create_directories(config_.systemDir, ec);
    std::filesystem::create_directories(config_.savesDir, ec);
    std::filesystem::create_directories(config_.coversDir.empty() ? "covers" : config_.coversDir, ec);

    stats_.load("stats.ini");

    host_.setDirectories(config_.systemDir, config_.savesDir);
    host_.setAudioCallback([this](const int16_t* data, size_t frames) {
        handleAudioSamples(data, frames);
    });
    host_.setInputStateCallback([this](unsigned port, unsigned device, unsigned index, unsigned id) {
        return pollInputState(port, device, index, id);
    });
    host_.setLogCallback([this](const std::string& line) {
        appendLog(line);
    });

    ra_.setReadMemoryCallback([this](uint32_t address, uint8_t* buffer, uint32_t numBytes) {
        return host_.readMemory(address, buffer, numBytes);
    });
    ra_.setLogCallback([this](const std::string& line) {
        appendLog(line);
    });
    ra_.setResetGameCallback([this]() {
        host_.resetGame();
    });
    downloader_.setLogCallback([this](const std::string& line) {
        appendLog(line);
    });
    ra_.setHost(config_.raHost);
    ra_.setHardcoreEnabled(config_.raHardcore);

    if (config_.raEnabled && config_.raAutoLogin && !config_.raUsername.empty() && !config_.raToken.empty()) {
        ra_.loginWithToken(config_.raUsername, config_.raToken);
    }

    updateController(false);
    rescanLibrary();
    appendLog("RetroHubEmu iniciado — Luxury Emulation Suite.");

    if (!initialRom_.empty()) {
        launchGame(initialRom_);
    }

    return true;
}

void App::rescanLibrary() {
    library_ = scanRomLibrary(config_.romsDir, SystemId::Unknown);
    if (selectedGameIdx_ >= static_cast<int>(library_.size())) {
        selectedGameIdx_ = 0;
    }
}

void App::setupAudio(double sampleRate) {
    if (sampleRate <= 0.0) sampleRate = 48000.0;
    if (audioDevice_ != 0 && std::abs(currentSampleRate_ - sampleRate) < 1.0) {
        return;
    }
    closeAudio();

    SDL_AudioSpec want{};
    want.freq = static_cast<int>(sampleRate);
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = nullptr;

    SDL_AudioSpec have{};
    audioDevice_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (audioDevice_ != 0) {
        currentSampleRate_ = have.freq;
        SDL_PauseAudioDevice(audioDevice_, 0);
    } else {
        appendLog(std::string("Aviso: audio indisponivel: ") + SDL_GetError());
    }
}

void App::closeAudio() {
    if (audioDevice_ != 0) {
        SDL_CloseAudioDevice(audioDevice_);
        audioDevice_ = 0;
        currentSampleRate_ = 0.0;
    }
}

void App::handleAudioSamples(const int16_t* data, size_t frames) {
    if (config_.audioMuted || audioDevice_ == 0 || !data || frames == 0) {
        return;
    }
    const Uint32 maxQueuedBytes = static_cast<Uint32>(currentSampleRate_ * 4 * 0.12);
    if (SDL_GetQueuedAudioSize(audioDevice_) < maxQueuedBytes) {
        SDL_QueueAudio(audioDevice_, data, static_cast<Uint32>(frames * 2 * sizeof(int16_t)));
    }
}

void App::updateController(bool notifyToasts) {
    const std::string prevName = controller_ && SDL_GameControllerName(controller_)
        ? std::string(SDL_GameControllerName(controller_))
        : std::string();
    const bool hadController = (controller_ != nullptr);
    const size_t prevCount = connectedControllers_.size();

    connectedControllers_.clear();
    const int numJoysticks = SDL_NumJoysticks();
    for (int i = 0; i < numJoysticks; ++i) {
        if (SDL_IsGameController(i)) {
            const char* rawName = SDL_GameControllerNameForIndex(i);
            std::string name = (rawName && rawName[0] != '\0')
                ? std::string(rawName)
                : ("Controle #" + std::to_string(connectedControllers_.size() + 1));
            connectedControllers_.push_back({i, name});
        }
    }

    if (connectedControllers_.empty()) {
        if (controller_) {
            SDL_GameControllerClose(controller_);
            controller_ = nullptr;
            activeControllerDeviceIndex_ = -1;
        }
        if (hadController) {
            const std::string label = prevName.empty() ? "Gamepad" : prevName;
            appendLog("Controle desconectado: " + label);
            if (notifyToasts) {
                ra_.pushToast("Controle desconectado", label, 3.0, false);
            }
        }
        return;
    }

    int targetSlot = config_.controls.preferredControllerIndex;
    if (targetSlot < 0 || targetSlot >= static_cast<int>(connectedControllers_.size())) {
        targetSlot = 0;
    }
    const ConnectedController& target = connectedControllers_[static_cast<size_t>(targetSlot)];

    if (controller_ && SDL_GameControllerGetAttached(controller_) && activeControllerDeviceIndex_ == target.deviceIndex) {
        if (notifyToasts && connectedControllers_.size() > prevCount) {
            ra_.pushToast("Controle conectado", connectedControllers_.back().name, 3.0, false);
        } else if (notifyToasts && connectedControllers_.size() < prevCount) {
            ra_.pushToast("Controle desconectado", "Dispositivo removido.", 3.0, false);
        }
        return;
    }

    if (controller_) {
        SDL_GameControllerClose(controller_);
        controller_ = nullptr;
        activeControllerDeviceIndex_ = -1;
    }

    controller_ = SDL_GameControllerOpen(target.deviceIndex);
    if (controller_) {
        activeControllerDeviceIndex_ = target.deviceIndex;
        const char* openedName = SDL_GameControllerName(controller_);
        const std::string finalName = (openedName && openedName[0] != '\0') ? std::string(openedName) : target.name;
        appendLog("Controle conectado: " + finalName);
        if (notifyToasts) {
            ra_.pushToast("Controle conectado", finalName, 3.0, false);
        }
    } else if (hadController && notifyToasts) {
        ra_.pushToast("Controle desconectado", prevName.empty() ? "Gamepad" : prevName, 3.0, false);
    }
}

int16_t App::pollInputState(unsigned port, unsigned device, unsigned index, unsigned id) {
    if (port != 0 || showMenu_) {
        return 0;
    }

    if (device == RETRO_DEVICE_ANALOG) {
        return config_.controls.pollAnalog(index, id, controller_);
    }

    if (device != RETRO_DEVICE_JOYPAD) {
        return 0;
    }

    const Uint8* keys = SDL_GetKeyboardState(nullptr);
    for (size_t i = 0; i < kRetroButtonCount; ++i) {
        const RetroButton btn = static_cast<RetroButton>(i);
        if (InputBindings::toLibretroJoypadId(btn) == id) {
            return config_.controls.isDigitalPressed(btn, keys, controller_) ? 1 : 0;
        }
    }
    return 0;
}

void App::launchGame(const std::filesystem::path& romPath) {
    lastError_.clear();
    const SystemInfo* sys = detectSystemForExtension(romPath);
    if (!sys) {
        lastError_ = "Extensao nao reconhecida para SNES/GBA/PS2/3DS/Wii: " + romPath.extension().string();
        appendLog(lastError_);
        ra_.pushToast("Erro ao abrir ROM", lastError_, 4.5, true);
        return;
    }

    const auto corePath = findCoreBinary(*sys, config_.coresDir);
    if (corePath.empty()) {
        lastError_ = "Core ausente para " + sys->displayName + ". Coloque " + sys->coreCandidates.front() + coreSharedLibExtension() + " em " + config_.coresDir + "/.";
        appendLog(lastError_);
        ra_.pushToast("Core nao encontrado", sys->shortName + ": " + sys->coreCandidates.front() + coreSharedLibExtension(), 5.5, true);
        return;
    }

    stopGame();
    host_.applyHardwareProfileOptions(config_);

    std::string err;
    if (!host_.loadCore(corePath, err)) {
        lastError_ = "Falha ao carregar core: " + err;
        appendLog(lastError_);
        ra_.pushToast("Erro no core", err, 5.0, true);
        return;
    }

    if (!host_.loadGame(romPath, err)) {
        lastError_ = "Falha ao carregar jogo: " + err;
        appendLog(lastError_);
        ra_.pushToast("Erro ao carregar jogo", err, 5.0, true);
        host_.unloadCore();
        return;
    }

    activeSystem_ = sys;
    activeGameTitle_ = resolveGameTitle(*sys, romPath);
    sessionActive_ = true;
    sessionStartTime_ = std::chrono::steady_clock::now();
    sessionFpsAccumTimer_ = 0.0;
    sessionFpsSum_ = 0.0;
    sessionFpsSamples_ = 0;
    sessionMinFps_ = 0.0;
    sessionMaxFps_ = 0.0;
    lastSyncedAchUnlocked_ = 0;
    lastSyncedAchTotal_ = 0;
    achSyncTimer_ = 0.0;
    setupAudio(host_.sampleRate());
    showMenu_ = false;
    paused_ = false;

    if (config_.raEnabled && ra_.isLoggedIn()) {
        if (sys->raOfficiallyActive) {
            ra_.identifyAndLoadGame(sys->rcSystemId, romPath);
        } else {
            appendLog("[RA] " + sys->shortName + ": " + sys->raStatusNote);
            ra_.pushToast("Aviso RetroAchievements (3DS)", "Sets oficiais de 3DS aguardam rollout do RA.", 5.0, false);
        }
    }
}

void App::stopGame() {
    if (sessionActive_ && activeSystem_ && !activeGameTitle_.empty()) {
        if (ra_.isGameLoaded()) {
            const auto achs = ra_.getAchievements();
            uint32_t unlocked = 0;
            for (const auto& a : achs) {
                if (a.unlocked) ++unlocked;
            }
            const uint32_t total = static_cast<uint32_t>(achs.size());
            if (unlocked != lastSyncedAchUnlocked_ || total != lastSyncedAchTotal_) {
                stats_.updateAchievements(activeSystem_->id, activeGameTitle_, unlocked, total);
                lastSyncedAchUnlocked_ = unlocked;
                lastSyncedAchTotal_ = total;
            }
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - sessionStartTime_).count();
        const uint64_t durationSec = elapsed > 0 ? static_cast<uint64_t>(elapsed) : 0;
        const double avgFps = sessionFpsSamples_ > 0
            ? (sessionFpsSum_ / static_cast<double>(sessionFpsSamples_))
            : 0.0;
        stats_.recordSessionEnd(activeSystem_->id, activeGameTitle_, durationSec, avgFps, sessionMinFps_, sessionMaxFps_);
        stats_.save("stats.ini");
    }
    sessionActive_ = false;
    activeGameTitle_.clear();

    if (ra_.isGameLoaded() || ra_.isGameLoadPending()) {
        ra_.unloadGame();
    }
    if (host_.isCoreLoaded()) {
        host_.unloadCore();
    }
    activeSystem_ = nullptr;
    paused_ = false;
    texWidth_ = 0;
    texHeight_ = 0;
    if (audioDevice_ != 0) {
        SDL_ClearQueuedAudio(audioDevice_);
    }
}

void App::applyVideoFilter() {
    if (videoTexture_ == 0) {
        return;
    }
    const GLint filter = config_.bilinearFilter ? GL_LINEAR : GL_NEAREST;
    glBindTexture(GL_TEXTURE_2D, videoTexture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
}

void App::uploadVideoTexture() {
    if (!host_.consumeFrameDirty()) {
        return;
    }
    const unsigned w = host_.frameWidth();
    const unsigned h = host_.frameHeight();
    const uint8_t* pixels = host_.frameRgbaData();
    if (!pixels || w == 0 || h == 0) {
        return;
    }

    glBindTexture(GL_TEXTURE_2D, videoTexture_);
    if (w != texWidth_ || h != texHeight_) {
        texWidth_ = w;
        texHeight_ = h;
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, static_cast<GLsizei>(w), static_cast<GLsizei>(h), 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<GLsizei>(w), static_cast<GLsizei>(h), GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    }
}

void App::renderVideoBackground(int winW, int winH) {
    const ImVec4 bg = hexToColor(config_.colorBg, 1.0f);
    glViewport(0, 0, winW, winH);
    glClearColor(bg.x, bg.y, bg.z, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!host_.isGameLoaded() || texWidth_ == 0 || texHeight_ == 0) {
        return;
    }

    const float targetAspect = host_.aspectRatio();
    const float windowAspect = static_cast<float>(winW) / static_cast<float>(std::max(1, winH));
    float drawW = static_cast<float>(winW);
    float drawH = static_cast<float>(winH);
    if (windowAspect > targetAspect) {
        drawW = drawH * targetAspect;
    } else {
        drawH = drawW / targetAspect;
    }
    const float x0 = (static_cast<float>(winW) - drawW) * 0.5f;
    const float y0 = (static_cast<float>(winH) - drawH) * 0.5f;

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, winW, winH, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, videoTexture_);
    glColor3f(1.0f, 1.0f, 1.0f);
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f); glVertex2f(x0, y0);
    glTexCoord2f(1.0f, 0.0f); glVertex2f(x0 + drawW, y0);
    glTexCoord2f(1.0f, 1.0f); glVertex2f(x0 + drawW, y0 + drawH);
    glTexCoord2f(0.0f, 1.0f); glVertex2f(x0, y0 + drawH);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

void App::saveConfigIfTokenChanged() {
    if (ra_.isLoggedIn()) {
        const std::string t = ra_.token();
        const std::string u = ra_.username();
        if (!t.empty() && t != lastSavedToken_) {
            config_.raUsername = u;
            config_.raToken = t;
            config_.save(configPath_);
            lastSavedToken_ = t;
            raLoginSynced_ = true;
        }
    }
}

void App::renderCompletionRing(float progress, float radius, const char* label) {
    progress = std::clamp(progress, 0.0f, 1.0f);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 center(pos.x + radius + 3.0f, pos.y + radius + 3.0f);
    ImDrawList* draw = ImGui::GetWindowDrawList();

    const ThemeTokens t = buildThemeTokens(config_);
    const ImU32 colTrack = toU32(t.accent, t.isLight ? 0.20f : 0.16f);
    const ImU32 colArc = toU32(t.accent, 1.0f);
    const ImU32 colText = toU32(t.text);

    draw->AddCircle(center, radius, colTrack, 48, 4.8f);
    if (progress > 0.001f) {
        const float start = -3.14159265f * 0.5f;
        const float end = start + progress * 2.0f * 3.14159265f;
        draw->PathArcTo(center, radius, start, end, 48);
        draw->PathStroke(colArc, false, 5.2f);
    }

    ImGui::PushFont(fontBodyBold_);
    const ImVec2 textSize = ImGui::CalcTextSize(label);
    draw->AddText(ImVec2(center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f), colText, label);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2((radius + 3.0f) * 2.0f, (radius + 3.0f) * 2.0f));
}

void App::renderTopBar(float winW, float barH) {
    const ThemeTokens t = buildThemeTokens(config_);

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    draw->AddRectFilled(origin, ImVec2(origin.x + winW, origin.y + barH), toU32(t.bgAlt));
    draw->AddLine(ImVec2(origin.x, origin.y + barH), ImVec2(origin.x + winW, origin.y + barH), toU32(t.border), 1.0f);

    // Left Brand (Cinzel Serif)
    ImGui::SetCursorScreenPos(ImVec2(origin.x + 28.0f, origin.y + 12.0f));
    ImGui::PushFont(fontBrand_);
    ImGui::TextColored(t.accent, "RetroHubEmu");
    ImGui::PopFont();

    ImGui::SetCursorScreenPos(ImVec2(origin.x + 29.0f, origin.y + 42.0f));
    ImGui::PushFont(fontSmall_);
    ImGui::TextColored(ImVec4(t.accent.x, t.accent.y, t.accent.z, t.isLight ? 0.85f : 0.68f),
                       "MULTI-SYSTEM ARCHIVE  //  VIDA TRANQUILA");
    ImGui::PopFont();

    // Center Pill Search Bar
    const float searchW = std::clamp(winW * 0.30f, 260.0f, 420.0f);
    const float searchH = 38.0f;
    const float searchX = origin.x + (winW - searchW) * 0.5f;
    const float searchY = origin.y + (barH - searchH) * 0.5f;

    draw->AddRectFilled(ImVec2(searchX, searchY), ImVec2(searchX + searchW, searchY + searchH),
                        toU32(t.isLight ? t.surface : t.surfaceHover), 19.0f);
    draw->AddRect(ImVec2(searchX, searchY), ImVec2(searchX + searchW, searchY + searchH),
                  toU32(t.isLight ? t.border : ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.22f)), 19.0f, 0, 1.0f);
    drawSearchIcon(draw, ImVec2(searchX + 18.0f, searchY + searchH * 0.5f), 5.5f, toU32(t.muted));

    ImGui::SetCursorScreenPos(ImVec2(searchX + 34.0f, searchY + 3.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::SetNextItemWidth(searchW - 48.0f);
    if (ImGui::InputTextWithHint("##global_search", "Buscar biblioteca, sistemas, conquistas...", searchBuf_, sizeof(searchBuf_))) {
        if (searchBuf_[0] != '\0') {
            activeTab_ = 0;
            showAllGames_ = true;
        }
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    // Right Status + Clock + Avatar
    const std::string statusStr = ra_.isLoggedIn()
        ? ("ONLINE  \xC2\xB7  " + uiToUpper(ra_.username()))
        : "OFFLINE  \xC2\xB7  RETROACHIEVEMENTS";
    const std::string clockStr = currentClockString();

    const float avatarR = 16.0f;
    const ImVec2 avatarCenter(origin.x + winW - 38.0f, origin.y + barH * 0.5f);
    drawAvatarIcon(draw, avatarCenter, avatarR, toU32(t.accent, 0.85f), toU32(t.accent, 0.90f));

    ImGui::SetCursorScreenPos(ImVec2(avatarCenter.x - avatarR, avatarCenter.y - avatarR));
    if (ImGui::InvisibleButton("##avatar_btn", ImVec2(avatarR * 2.0f, avatarR * 2.0f))) {
        activeTab_ = 1;
    }

    ImGui::PushFont(fontSmall_);
    const float clockW = ImGui::CalcTextSize(clockStr.c_str()).x;
    const float statusW = ImGui::CalcTextSize(statusStr.c_str()).x;
    const float clockX = avatarCenter.x - avatarR - 18.0f - clockW;
    const float statusX = clockX - 20.0f - statusW;

    draw->AddText(ImVec2(clockX, origin.y + (barH - 13.0f) * 0.5f), toU32(t.text), clockStr.c_str());
    draw->AddText(ImVec2(statusX, origin.y + (barH - 13.0f) * 0.5f),
                  toU32(ra_.isLoggedIn() ? t.success : t.muted), statusStr.c_str());
    if (ra_.isLoggedIn()) {
        draw->AddCircleFilled(ImVec2(statusX - 10.0f, origin.y + barH * 0.5f), 3.2f, toU32(t.success));
    }
    ImGui::PopFont();

    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + barH));
}

void App::renderSidebar(float width, float height) {
    const ThemeTokens t = buildThemeTokens(config_);
    const bool isSwiss = (clampUiLayout(config_.uiLayout) == UiLayout::SwissAtelier);
    const float headerX = isSwiss ? 16.0f : 24.0f;
    const float iconX = isSwiss ? 26.0f : 34.0f;
    const float textX = isSwiss ? 44.0f : 56.0f;
    const float navTextX = isSwiss ? 18.0f : 26.0f;
    const float divPad = isSwiss ? 14.0f : 22.0f;

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    draw->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height), toU32(t.bgAlt));
    draw->AddLine(ImVec2(origin.x + width, origin.y), ImVec2(origin.x + width, origin.y + height), toU32(t.border), 1.0f);

    ImGui::BeginChild("sidebar_rail", ImVec2(width, height), false, ImGuiWindowFlags_NoBackground);
    ImDrawList* railDraw = ImGui::GetWindowDrawList();

    float y = 18.0f;
    ImGui::SetCursorPos(ImVec2(headerX, y));
    ImGui::PushFont(fontSmall_);
    ImGui::TextColored(t.muted, "SISTEMAS");
    ImGui::PopFont();
    y += 24.0f;

    constexpr float sysRowH = 44.0f;
    constexpr float navRowH = 30.0f;

    for (const auto& sys : getSupportedSystems()) {
        const bool isSelected = (activeTab_ == 0 && filterSystem_ == sys.id && !showAllGames_);

        ImGui::SetCursorPos(ImVec2(0.0f, y));
        const ImVec2 rowMin = ImGui::GetCursorScreenPos();
        const ImVec2 rowMax(rowMin.x + width, rowMin.y + sysRowH);
        const std::string btnId = "##sys_row_" + sys.shortName;
        const bool clicked = ImGui::InvisibleButton(btnId.c_str(), ImVec2(width, sysRowH));
        const bool hovered = ImGui::IsItemHovered();

        if (isSelected) {
            railDraw->AddRectFilled(rowMin, rowMax,
                                    toU32(t.isLight ? t.surfaceSelected : ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.12f)));
            railDraw->AddRectFilled(rowMin, ImVec2(rowMin.x + 3.0f, rowMax.y), toU32(t.accent, 1.0f));
        } else if (hovered) {
            railDraw->AddRectFilled(rowMin, rowMax,
                                    toU32(t.isLight ? t.surfaceHover : ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.055f)));
        }

        const ImU32 iconCol = isSelected ? toU32(t.accent) : toU32(t.systemColor(sys.id), t.isLight ? 0.95f : 0.85f);
        drawSystemIcon(railDraw, sys.id, ImVec2(rowMin.x + iconX, rowMin.y + sysRowH * 0.5f), isSwiss ? 17.0f : 19.0f, iconCol);

        railDraw->PushClipRect(rowMin, ImVec2(rowMax.x - 8.0f, rowMax.y), true);
        ImGui::PushFont(fontBodyBold_);
        railDraw->AddText(ImVec2(rowMin.x + textX, rowMin.y + 6.0f),
                          toU32(isSelected ? t.accent : t.text), sys.shortName.c_str());
        ImGui::PopFont();

        ImGui::PushFont(fontSmall_);
        const bool coreOk = !findCoreBinary(sys, config_.coresDir).empty();
        const char* subLabel = isSwiss
            ? (coreOk ? "Core pronto" : "Sem core")
            : sys.displayName.c_str();
        railDraw->AddText(ImVec2(rowMin.x + textX, rowMin.y + 24.0f),
                          toU32(coreOk ? ImVec4(t.success.x, t.success.y, t.success.z, t.isLight ? 0.92f : 0.85f) : t.muted),
                          subLabel);
        ImGui::PopFont();
        railDraw->PopClipRect();

        if (clicked) {
            filterSystem_ = sys.id;
            activeTab_ = 0;
            showAllGames_ = false;
            selectedGameIdx_ = 0;
            carouselOffset_ = 0;
        }
        y += 45.0f;
    }

    y += 8.0f;
    ImGui::SetCursorPos(ImVec2(0.0f, y));
    const ImVec2 divPos = ImGui::GetCursorScreenPos();
    railDraw->AddLine(ImVec2(divPos.x + divPad, divPos.y), ImVec2(divPos.x + width - divPad, divPos.y),
                      toU32(t.border), 1.0f);
    y += 12.0f;

    auto navLink = [&](const char* label, int tabIdx, bool allGamesFlag = false) {
        const bool isActive = (tabIdx == 0) ? (activeTab_ == 0 && showAllGames_ == allGamesFlag && filterSystem_ == SystemId::Unknown) : (activeTab_ == tabIdx);

        ImGui::SetCursorPos(ImVec2(0.0f, y));
        const ImVec2 rowMin = ImGui::GetCursorScreenPos();
        const ImVec2 rowMax(rowMin.x + width, rowMin.y + navRowH);
        if (ImGui::InvisibleButton(label, ImVec2(width, navRowH))) {
            activeTab_ = tabIdx;
            if (tabIdx == 0) {
                showAllGames_ = allGamesFlag;
                if (allGamesFlag) filterSystem_ = SystemId::Unknown;
            }
        }
        if (ImGui::IsItemHovered() && !isActive) {
            railDraw->AddRectFilled(rowMin, rowMax,
                                    toU32(t.isLight ? t.surfaceHover : ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.04f)));
        }
        if (isActive) {
            railDraw->AddRectFilled(rowMin, ImVec2(rowMin.x + 3.0f, rowMax.y), toU32(t.accent, 0.90f));
        }
        railDraw->PushClipRect(rowMin, ImVec2(rowMax.x - 8.0f, rowMax.y), true);
        ImGui::PushFont(fontSmall_);
        railDraw->AddText(ImVec2(rowMin.x + navTextX, rowMin.y + 8.0f),
                          toU32(isActive ? t.accent : t.text, isActive ? 1.0f : (t.isLight ? 0.88f : 0.80f)), label);
        ImGui::PopFont();
        railDraw->PopClipRect();
        y += 32.0f;
    };

    navLink("TODOS OS JOGOS", 0, true);
    navLink(isSwiss ? "CONQUISTAS RA" : "RETROACHIEVEMENTS", 1);
    navLink("ESTATISTICAS", 6);
    navLink("CORES & BIOS", 2);
    navLink("PERSONALIZAR", 3);
    navLink("CONFIGURACOES", 4);
    navLink("LOG", 5);

    if (host_.isGameLoaded()) {
        y += 12.0f;
        ImGui::SetCursorPos(ImVec2(0.0f, y));
        const ImVec2 gDivPos = ImGui::GetCursorScreenPos();
        railDraw->AddLine(ImVec2(gDivPos.x + divPad, gDivPos.y), ImVec2(gDivPos.x + width - divPad, gDivPos.y),
                          toU32(t.border), 1.0f);
        y += 12.0f;
        const float btnW = width - divPad * 2.0f;
        ImGui::SetCursorPos(ImVec2(divPad, y));
        if (ImGui::Button("Continuar Jogo", ImVec2(btnW, 34.0f))) showMenu_ = false;
        ImGui::SetCursorPosX(divPad);
        if (ImGui::Button(paused_ ? "Retomar" : "Pausar", ImVec2(btnW, 30.0f))) paused_ = !paused_;
        ImGui::SetCursorPosX(divPad);
        if (ImGui::Button("Fechar Jogo", ImVec2(btnW, 30.0f))) stopGame();
    }

    ImGui::EndChild();
}

void App::renderAllGamesView() {
    const ThemeTokens t = buildThemeTokens(config_);

    ImGui::SetCursorPos(ImVec2(32.0f, 22.0f));
    ImGui::BeginChild("all_games_inner", ImVec2(ImGui::GetContentRegionAvail().x - 32.0f, ImGui::GetContentRegionAvail().y - 24.0f), false, ImGuiWindowFlags_NoBackground);

    ImGui::PushFont(fontBrand_);
    ImGui::TextColored(t.accent, "ARQUIVO COMPLETO");
    ImGui::PopFont();
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 240.0f);
    if (ImGui::Button("Voltar ao Destaque", ImVec2(130, 32))) {
        showAllGames_ = false;
    }
    ImGui::SameLine();
    if (ImGui::Button("Atualizar", ImVec2(100, 32))) {
        rescanLibrary();
    }

    ImGui::Spacing();
    if (ImGui::Button("Abrir Pasta ROMs", ImVec2(148, 28))) {
        openFolderWithToast(config_.romsDir, config_.romsDir);
    }
    ImGui::SameLine();
    if (ImGui::Button("Abrir Capas", ImVec2(118, 28))) {
        const std::string cDir = config_.coversDir.empty() ? "covers" : config_.coversDir;
        openFolderWithToast(cDir, cDir);
    }
    if (filterSystem_ != SystemId::Unknown) {
        if (const SystemInfo* fSys = findSystemInfo(filterSystem_)) {
            ImGui::SameLine();
            const std::string btnLbl = "Abrir Pasta " + fSys->shortName;
            if (ImGui::Button(btnLbl.c_str(), ImVec2(150, 28))) {
                const auto sysDir = std::filesystem::path(config_.romsDir) / fSys->romSubdir;
                openFolderWithToast(sysDir, sysDir.string());
            }
        }
    }
    ImGui::Spacing();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 130.0f);
    ImGui::InputTextWithHint("##customrom", "Abrir ROM diretamente (.sfc, .gba, .iso, .chd, .3ds, .wbfs, .rvz, ...)", customRomBuf_, sizeof(customRomBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Abrir ROM", ImVec2(120, 0)) && customRomBuf_[0] != '\0') {
        launchGame(std::filesystem::path(customRomBuf_));
    }
    ImGui::Spacing();
    ImGui::Separator();

    const std::string needle = uiToLower(searchBuf_);
    if (ImGui::BeginTable("roms_table", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupColumn("Sistema", ImGuiTableColumnFlags_WidthFixed, 92.0f);
        ImGui::TableSetupColumn("Jogo", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Tamanho", ImGuiTableColumnFlags_WidthFixed, 95.0f);
        ImGui::TableSetupColumn("Core", ImGuiTableColumnFlags_WidthFixed, 100.0f);
        ImGui::TableSetupColumn("Acao", ImGuiTableColumnFlags_WidthFixed, 90.0f);
        ImGui::TableHeadersRow();

        for (size_t i = 0; i < library_.size(); ++i) {
            const auto& entry = library_[i];
            if (filterSystem_ != SystemId::Unknown && entry.system != filterSystem_) continue;
            if (!needle.empty() && uiToLower(entry.title).find(needle) == std::string::npos) continue;

            const SystemInfo* sys = findSystemInfo(entry.system);
            const bool coreOk = sys && !findCoreBinary(*sys, config_.coresDir).empty();

            ImGui::TableNextRow(0, 36.0f);
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(t.systemColor(entry.system), "%s", sys ? sys->shortName.c_str() : "?");
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(entry.title.c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::TextDisabled("%s", formatFileSize(entry.sizeBytes).c_str());
            ImGui::TableSetColumnIndex(3);
            ImGui::TextColored(coreOk ? t.success : t.warning, coreOk ? "Pronto" : "Sem core");
            ImGui::TableSetColumnIndex(4);
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Button("Jogar", ImVec2(-1, 0))) {
                launchGame(entry.romPath);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    ImGui::EndChild();
}

void App::renderLibraryTab() {
    if (showAllGames_) {
        renderAllGamesView();
        return;
    }

    switch (clampUiLayout(config_.uiLayout)) {
        case UiLayout::IvoryGallery:
            renderIvoryGalleryLayout();
            return;
        case UiLayout::CinemaCarousel:
            renderCinemaCarouselLayout();
            return;
        case UiLayout::SwissAtelier:
            renderSwissAtelierLayout();
            return;
        case UiLayout::Editorial:
        default:
            break;
    }

    const ThemeTokens t = buildThemeTokens(config_);

    // Build filtered game list
    std::vector<const GameEntry*> visible;
    for (const auto& entry : library_) {
        if (filterSystem_ != SystemId::Unknown && entry.system != filterSystem_) continue;
        visible.push_back(&entry);
    }

    const ImVec2 areaOrigin = ImGui::GetCursorScreenPos();
    const float areaW = ImGui::GetContentRegionAvail().x;
    const float areaH = ImGui::GetContentRegionAvail().y;
    const float heroH = std::clamp(areaH * 0.58f, 300.0f, 460.0f);

    ImDrawList* draw = ImGui::GetWindowDrawList();

    // Determine featured item (real ROM or elegant system showcase)
    const bool hasGame = !visible.empty();
    if (selectedGameIdx_ >= static_cast<int>(visible.size())) selectedGameIdx_ = 0;
    const GameEntry* featured = hasGame ? visible[selectedGameIdx_] : nullptr;
    const SystemInfo* featSys = featured
        ? findSystemInfo(featured->system)
        : (filterSystem_ != SystemId::Unknown ? findSystemInfo(filterSystem_) : findSystemInfo(SystemId::PS2));
    if (!featSys) featSys = &getSupportedSystems().front();

    const ImVec4 featSysCol = t.systemColor(featSys->id);
    const bool coreOk = !findCoreBinary(*featSys, config_.coresDir).empty();

    // --- HERO BACKDROP (right side fading seamlessly into t.bg) ---
    const float heroImgX = areaOrigin.x + areaW * 0.36f;
    int coverW = 0, coverH = 0;
    const GLuint heroTex = featured ? getCoverTexture(featured->title, &coverW, &coverH) : 0;

    if (heroTex != 0) {
        draw->AddImage(static_cast<ImTextureID>(heroTex),
                       ImVec2(heroImgX, areaOrigin.y),
                       ImVec2(areaOrigin.x + areaW, areaOrigin.y + heroH));
    } else {
        // Luminance-aware atmospheric gradient + subtle architectural horizon
        const ImU32 cLeft = toU32(t.bg, 1.0f);
        const ImVec4 rightTint = t.isLight
            ? lerpColor(lerpColor(t.bg, featSysCol, 0.14f, 1.0f), t.accent, 0.06f, 1.0f)
            : lerpColor(lerpColor(t.bg, featSysCol, 0.22f, 1.0f), t.accent, 0.06f, 1.0f);
        const ImU32 cRight = toU32(rightTint, 1.0f);
        draw->AddRectFilledMultiColor(ImVec2(areaOrigin.x, areaOrigin.y),
                                      ImVec2(areaOrigin.x + areaW, areaOrigin.y + heroH),
                                      cLeft, cRight, cRight, cLeft);
        // Subtle elegant concentric arcs on the right side
        const ImVec2 arcCenter(areaOrigin.x + areaW * 0.80f, areaOrigin.y + heroH * 0.50f);
        draw->AddCircle(arcCenter, heroH * 0.62f, toU32(t.accent, t.isLight ? 0.11f : 0.06f), 64, 1.2f);
        draw->AddCircle(arcCenter, heroH * 0.44f, toU32(featSysCol, t.isLight ? 0.14f : 0.08f), 64, 1.0f);
        draw->AddCircle(arcCenter, heroH * 0.26f, toU32(t.accent, t.isLight ? 0.16f : 0.10f), 64, 1.0f);
        drawSystemIcon(draw, featSys->id, arcCenter, 72.0f, toU32(t.accent, t.isLight ? 0.28f : 0.16f));
    }

    // Smooth horizontal fade mask from background left -> transparent right
    const ImU32 fadeSolid = toU32(t.bg, 1.0f);
    const ImU32 fadeClear = toU32(t.bg, 0.0f);
    draw->AddRectFilledMultiColor(ImVec2(areaOrigin.x, areaOrigin.y),
                                  ImVec2(areaOrigin.x + areaW * 0.72f, areaOrigin.y + heroH),
                                  fadeSolid, fadeClear, fadeClear, fadeSolid);
    // Subtle bottom fade into divider
    draw->AddRectFilledMultiColor(ImVec2(areaOrigin.x, areaOrigin.y + heroH - 90.0f),
                                  ImVec2(areaOrigin.x + areaW, areaOrigin.y + heroH),
                                  fadeClear, fadeClear, fadeSolid, fadeSolid);

    // Hero Left Foreground Content
    ImGui::SetCursorScreenPos(ImVec2(areaOrigin.x + 42.0f, areaOrigin.y + 42.0f));
    ImGui::BeginGroup();

    const GameStats* featStats = featured ? stats_.find(featured->system, featured->title) : nullptr;
    const bool featFav = featStats && featStats->favorite;

    std::string eyebrow = "DESTAQUE  \xC2\xB7  " + uiToUpper(featSys->displayName);
    if (featFav) {
        eyebrow += "  \xC2\xB7  \xE2\x98\x85 FAVORITO";
    }
    ImGui::PushFont(fontSmall_);
    ImGui::TextColored(t.accent, "%s", eyebrow.c_str());
    ImGui::PopFont();

    ImGui::Spacing();
    const std::string heroTitle = featured
        ? uiToUpper(featured->title)
        : uiToUpper(featSys->displayName);
    ImGui::PushFont(fontHero_);
    ImGui::PushTextWrapPos(areaOrigin.x + areaW * 0.56f);
    ImGui::TextColored(t.text, "%s", heroTitle.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopFont();

    ImGui::Spacing();
    ImGui::PushFont(fontSmall_);
    if (featured) {
        const std::string extUpper = uiToUpper(featured->romPath.extension().string());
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

    ImGui::Dummy(ImVec2(0, 14.0f));
    ImGui::PushFont(fontSmall_);
    ImGui::TextColored(t.muted, "PROGRESSO RETROACHIEVEMENTS");
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, 4.0f));

    // Accent Progress Ring + Trophy Count (live if loaded, else cached offline stats)
    float achPct = 0.0f;
    size_t achDone = 0, achTotal = 0;
    bool usingCachedAch = false;
    if (ra_.isGameLoaded() && featured && activeGameTitle_ == featured->title && activeSystem_ && activeSystem_->id == featured->system) {
        const auto achs = ra_.getAchievements();
        achTotal = achs.size();
        for (const auto& a : achs) {
            if (a.unlocked) ++achDone;
        }
        achPct = achTotal > 0 ? static_cast<float>(achDone) / static_cast<float>(achTotal) : 0.0f;
    } else if (featStats && featStats->achTotal > 0) {
        achDone = featStats->achUnlocked;
        achTotal = featStats->achTotal;
        achPct = static_cast<float>(featStats->achievementPercent() / 100.0);
        usingCachedAch = true;
    }
    char pctText[16];
    std::snprintf(pctText, sizeof(pctText), "%d%%", static_cast<int>(std::round(achPct * 100.0f)));
    renderCompletionRing(achPct, 28.0f, pctText);

    ImGui::SameLine(0, 18.0f);
    ImGui::BeginGroup();
    ImGui::Dummy(ImVec2(0, 6.0f));
    ImGui::PushFont(fontBrand_);
    char countBuf[32];
    std::snprintf(countBuf, sizeof(countBuf), "%zu / %zu", achDone, achTotal);
    ImGui::TextColored(t.text, "%s", countBuf);
    ImGui::PopFont();
    const ImVec2 trophyBase = ImGui::GetItemRectMax();
    drawTrophyIcon(draw, ImVec2(trophyBase.x + 18.0f, trophyBase.y - 13.0f), 16.0f, toU32(t.accent));
    ImGui::PushFont(fontSmall_);
    const char* achSub = !featSys->raOfficiallyActive
        ? "AGUARDANDO ROLLOUT RA"
        : (usingCachedAch ? "CACHE OFFLINE" : "DESBLOQUEADAS");
    ImGui::TextColored(t.muted, "%s", achSub);
    ImGui::PopFont();
    ImGui::EndGroup();

    ImGui::Dummy(ImVec2(0, 18.0f));

    // Solid Accent Pill "JOGAR" Button
    const ImVec2 playPos = ImGui::GetCursorScreenPos();
    const float playW = 138.0f, playH = 42.0f;
    if (ImGui::InvisibleButton("##hero_play", ImVec2(playW, playH))) {
        if (featured) {
            launchGame(featured->romPath);
        } else {
            showAllGames_ = true;
        }
    }
    const bool playHover = ImGui::IsItemHovered();
    draw->AddRectFilled(playPos, ImVec2(playPos.x + playW, playPos.y + playH),
                        toU32(playHover ? shiftColor(t.accent, t.isLight ? -0.06f : 0.08f) : t.accent), playH * 0.5f);
    drawPlayTriangle(draw, ImVec2(playPos.x + 34.0f, playPos.y + playH * 0.5f), 11.0f, toU32(t.onAccent));
    ImGui::PushFont(fontBodyBold_);
    draw->AddText(ImVec2(playPos.x + 50.0f, playPos.y + (playH - 16.0f) * 0.5f), toU32(t.onAccent),
                  featured ? "JOGAR" : "ABRIR ROM");
    ImGui::PopFont();

    ImGui::SameLine(0, 14.0f);

    // Outlined Ghost Pill "DETALHES" Button
    const ImVec2 detPos = ImGui::GetCursorScreenPos();
    const float detW = 132.0f, detH = 42.0f;
    if (ImGui::InvisibleButton("##hero_details", ImVec2(detW, detH))) {
        activeTab_ = featured ? 1 : 2;
    }
    const bool detHover = ImGui::IsItemHovered();
    draw->AddRectFilled(detPos, ImVec2(detPos.x + detW, detPos.y + detH),
                        toU32(t.accent, detHover ? 0.14f : (t.isLight ? 0.06f : 0.04f)), detH * 0.5f);
    draw->AddRect(detPos, ImVec2(detPos.x + detW, detPos.y + detH),
                  toU32(t.accent, detHover ? 0.78f : (t.isLight ? 0.45f : 0.34f)), detH * 0.5f, 0, 1.2f);
    ImGui::PushFont(fontSmall_);
    const char* detLabel = featured ? "CONQUISTAS" : "CORES & BIOS";
    const ImVec2 detSz = ImGui::CalcTextSize(detLabel);
    draw->AddText(ImVec2(detPos.x + (detW - detSz.x) * 0.5f, detPos.y + (detH - detSz.y) * 0.5f),
                  toU32(t.text), detLabel);
    ImGui::PopFont();

    if (featured) {
        auto compactPill = [&](const char* id, const char* lbl, float wPill, bool highlighted) -> bool {
            ImGui::SameLine(0, 8.0f);
            const ImVec2 pPos = ImGui::GetCursorScreenPos();
            const float pH = 32.0f;
            ImGui::SetCursorScreenPos(ImVec2(pPos.x, playPos.y + (playH - pH) * 0.5f));
            const ImVec2 qPos = ImGui::GetCursorScreenPos();
            const bool clicked = ImGui::InvisibleButton(id, ImVec2(wPill, pH));
            const bool hov = ImGui::IsItemHovered();
            draw->AddRectFilled(qPos, ImVec2(qPos.x + wPill, qPos.y + pH),
                                toU32(t.accent, highlighted ? 0.22f : (hov ? 0.14f : 0.04f)), pH * 0.5f);
            draw->AddRect(qPos, ImVec2(qPos.x + wPill, qPos.y + pH),
                          toU32(t.accent, (highlighted || hov) ? 0.78f : (t.isLight ? 0.38f : 0.28f)), pH * 0.5f, 0, 1.0f);
            ImGui::PushFont(fontSmall_);
            const ImVec2 tSz = ImGui::CalcTextSize(lbl);
            draw->AddText(ImVec2(qPos.x + (wPill - tSz.x) * 0.5f, qPos.y + (pH - tSz.y) * 0.5f),
                          toU32(highlighted ? t.accent : t.text), lbl);
            ImGui::PopFont();
            ImGui::SetCursorScreenPos(ImVec2(qPos.x + wPill, playPos.y));
            return clicked;
        };

        if (compactPill("##hero_cover", "Capa", 62.0f, false)) {
            const std::string cDir = config_.coversDir.empty() ? "covers" : config_.coversDir;
            std::string err;
            openFolderInExplorer(cDir, err);
            ra_.pushToast("Pasta de capas aberta", "Salve como: " + featured->title + ".png", 4.5, false);
        }
        if (compactPill("##hero_copy", "Copiar Nome", 98.0f, false)) {
            copyTextToClipboard(featured->title);
            ra_.pushToast("Nome copiado", featured->title, 2.5, false);
        }
        if (compactPill("##hero_fav", featFav ? "Favorito *" : "Favorito", 84.0f, featFav)) {
            stats_.toggleFavorite(featured->system, featured->title);
            stats_.save("stats.ini");
        }
        ImGui::SetCursorScreenPos(ImVec2(playPos.x, playPos.y + playH));
    }

    if (!lastError_.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(t.danger, "%s", lastError_.c_str());
    }

    ImGui::EndGroup();

    // --- HAIRLINE DIVIDER ---
    const float divY = areaOrigin.y + heroH;
    draw->AddLine(ImVec2(areaOrigin.x, divY), ImVec2(areaOrigin.x + areaW, divY), toU32(t.border), 1.0f);

    // --- BOTTOM SECTION: CURATED ARCHIVE CARDS ---
    ImGui::SetCursorScreenPos(ImVec2(areaOrigin.x + 36.0f, divY + 22.0f));
    ImGui::PushFont(fontSmall_);
    ImGui::TextColored(t.text, "ARQUIVO CURADO & JOGOS RECENTES");
    ImGui::PopFont();

    char viewAllBuf[48];
    std::snprintf(viewAllBuf, sizeof(viewAllBuf), "VER TODOS (%zu)", library_.size());
    ImGui::PushFont(fontSmall_);
    const float vaW = ImGui::CalcTextSize(viewAllBuf).x;
    ImGui::SetCursorScreenPos(ImVec2(areaOrigin.x + areaW - 36.0f - vaW, divY + 20.0f));
    if (ImGui::InvisibleButton("##view_all", ImVec2(vaW + 8.0f, 20.0f))) {
        showAllGames_ = true;
    }
    draw->AddText(ImVec2(areaOrigin.x + areaW - 36.0f - vaW, divY + 22.0f),
                  toU32(ImGui::IsItemHovered() ? t.accent : t.muted), viewAllBuf);
    ImGui::PopFont();

    const float cardsTop = divY + 50.0f;
    const float cardsAvailW = areaW - 72.0f;
    const float cardsAvailH = std::max(145.0f, areaH - heroH - 72.0f);
    const int maxCards = 6;
    const float gap = 14.0f;
    const float cardW = (cardsAvailW - gap * (maxCards - 1)) / static_cast<float>(maxCards);
    const float cardH = std::min(cardsAvailH, 224.0f);

    if (!visible.empty()) {
        const int count = std::min(static_cast<int>(visible.size()), maxCards);
        for (int i = 0; i < count; ++i) {
            const GameEntry* g = visible[i];
            const SystemInfo* s = findSystemInfo(g->system);
            const ImVec4 sysCol = t.systemColor(g->system);
            const bool isSel = (i == selectedGameIdx_);
            const ImVec2 cMin(areaOrigin.x + 36.0f + i * (cardW + gap), cardsTop);
            const ImVec2 cMax(cMin.x + cardW, cMin.y + cardH);

            ImGui::SetCursorScreenPos(cMin);
            ImGui::PushID(i);
            const bool clicked = ImGui::InvisibleButton("##card", ImVec2(cardW, cardH));
            const bool hovered = ImGui::IsItemHovered();
            const bool dblClicked = hovered && ImGui::IsMouseDoubleClicked(0);
            ImGui::PopID();

            if (clicked) selectedGameIdx_ = i;
            if (dblClicked) launchGame(g->romPath);

            // Card container
            draw->AddRectFilled(cMin, cMax, toU32(isSel ? t.surfaceSelected : (hovered ? t.surfaceHover : t.surface)), 10.0f);
            draw->AddRect(cMin, cMax, toU32((isSel || hovered) ? t.borderStrong : t.border), 10.0f, 0, isSel ? 1.5f : 1.0f);

            // Art thumbnail
            const float artPad = 7.0f;
            const float artH = cardH * 0.60f;
            const ImVec2 aMin(cMin.x + artPad, cMin.y + artPad);
            const ImVec2 aMax(cMax.x - artPad, cMin.y + artPad + artH);
            const GLuint tex = getCoverTexture(g->title);
            if (tex != 0) {
                draw->AddImageRounded(static_cast<ImTextureID>(tex),
                                      aMin, aMax, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 6.0f);
            } else {
                const ImU32 gTop = t.isLight
                    ? toU32(lerpColor(t.bgAlt, sysCol, 0.16f, 1.0f))
                    : toU32(ImVec4(sysCol.x * 0.28f, sysCol.y * 0.26f, sysCol.z * 0.32f, 1.0f));
                const ImU32 gBot = t.isLight ? toU32(t.bgAlt) : toU32(shiftColor(t.bg, 0.02f));
                draw->AddRectFilledMultiColor(aMin, aMax, gTop, gTop, gBot, gBot);
                drawSystemIcon(draw, g->system, ImVec2((aMin.x + aMax.x) * 0.5f, (aMin.y + aMax.y) * 0.5f),
                               34.0f, toU32(t.isLight ? sysCol : t.accent, t.isLight ? 0.80f : 0.52f));
            }

            // Title & metadata
            draw->PushClipRect(cMin, cMax, true);
            ImGui::PushFont(fontSmall_);
            const std::string shortTitle = uiToUpper(g->title.size() > 22 ? g->title.substr(0, 20) + "..." : g->title);
            draw->AddText(ImVec2(cMin.x + 12.0f, aMax.y + 10.0f), toU32(t.text), shortTitle.c_str());

            const std::string meta = (s ? s->shortName : "?") + std::string("  \xC2\xB7  ") + formatFileSize(g->sizeBytes);
            draw->AddText(ImVec2(cMin.x + 12.0f, cMax.y - 24.0f), toU32(t.muted), meta.c_str());
            ImGui::PopFont();
            draw->PopClipRect();
        }
    } else {
        // Show system placeholder cards when no ROMs are added yet
        const auto& allSys = getSupportedSystems();
        const int sysCount = static_cast<int>(allSys.size());
        const float wideCardW = (cardsAvailW - gap * static_cast<float>(sysCount - 1)) / static_cast<float>(sysCount);
        for (int i = 0; i < sysCount; ++i) {
            const auto& sys = allSys[i];
            const ImVec4 sysCol = t.systemColor(sys.id);
            const bool sysCoreOk = !findCoreBinary(sys, config_.coresDir).empty();
            const ImVec2 cMin(areaOrigin.x + 36.0f + i * (wideCardW + gap), cardsTop);
            const ImVec2 cMax(cMin.x + wideCardW, cMin.y + cardH);

            ImGui::SetCursorScreenPos(cMin);
            ImGui::PushID(100 + i);
            const bool clicked = ImGui::InvisibleButton("##syscard", ImVec2(wideCardW, cardH));
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            if (clicked) {
                filterSystem_ = sys.id;
            }

            draw->AddRectFilled(cMin, cMax, toU32(hovered ? t.surfaceHover : t.surface), 10.0f);
            draw->AddRect(cMin, cMax, toU32(hovered ? t.borderStrong : t.border), 10.0f, 0, 1.0f);

            const float artH = cardH * 0.56f;
            const ImVec2 aMin(cMin.x + 8.0f, cMin.y + 8.0f);
            const ImVec2 aMax(cMax.x - 8.0f, cMin.y + 8.0f + artH);
            const ImU32 gTop = t.isLight
                ? toU32(lerpColor(t.bgAlt, sysCol, 0.16f, 1.0f))
                : toU32(ImVec4(sysCol.x * 0.24f, sysCol.y * 0.22f, sysCol.z * 0.28f, 1.0f));
            const ImU32 gBot = t.isLight ? toU32(t.bgAlt) : toU32(shiftColor(t.bg, 0.015f));
            draw->AddRectFilledMultiColor(aMin, aMax, gTop, gTop, gBot, gBot);
            drawSystemIcon(draw, sys.id, ImVec2((aMin.x + aMax.x) * 0.5f, (aMin.y + aMax.y) * 0.5f),
                           36.0f, toU32(t.isLight ? sysCol : t.accent, t.isLight ? 0.88f : 0.72f));

            draw->PushClipRect(cMin, cMax, true);
            ImGui::PushFont(fontBodyBold_);
            const std::string cardTitle = uiToUpper(sysCount > 4 ? sys.shortName : sys.displayName);
            draw->AddText(ImVec2(cMin.x + 12.0f, aMax.y + 10.0f), toU32(t.text), cardTitle.c_str());
            ImGui::PopFont();

            ImGui::PushFont(fontSmall_);
            const std::string sub = (sysCount > 4)
                ? ("roms/" + sys.romSubdir + "/  \xC2\xB7  " + (sysCoreOk ? "OK" : "PEND."))
                : ("roms/" + sys.romSubdir + "/  \xC2\xB7  " + (sysCoreOk ? "CORE PRONTO" : "AGUARDANDO CORE"));
            draw->AddText(ImVec2(cMin.x + 12.0f, cMax.y - 24.0f), toU32(sysCoreOk ? t.success : t.warning), sub.c_str());
            ImGui::PopFont();
            draw->PopClipRect();
        }
    }
}

void App::renderRetroAchievementsTab() {
    const ThemeTokens t = buildThemeTokens(config_);

    ImGui::SetCursorPos(ImVec2(36.0f, 26.0f));
    ImGui::BeginChild("ra_inner", ImVec2(ImGui::GetContentRegionAvail().x - 36.0f, ImGui::GetContentRegionAvail().y - 28.0f), false, ImGuiWindowFlags_NoBackground);

    ImGui::PushFont(fontBrand_);
    ImGui::TextColored(t.accent, "RETROACHIEVEMENTS");
    ImGui::PopFont();
    ImGui::TextDisabled("Status: %s", ra_.statusText().c_str());
    ImGui::Spacing();

    if (ImGui::Checkbox("Ativar RetroAchievements", &config_.raEnabled)) {
        config_.save(configPath_);
    }
    ImGui::SameLine(0, 24.0f);
    bool hardcore = ra_.isHardcoreEnabled();
    if (ImGui::Checkbox("Modo Hardcore", &hardcore)) {
        config_.raHardcore = hardcore;
        ra_.setHardcoreEnabled(hardcore);
        config_.save(configPath_);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (!ra_.isLoggedIn()) {
        ImGui::Text("Entrar na sua conta RetroAchievements:");
        ImGui::SetNextItemWidth(340.0f);
        ImGui::InputText("Usuario", raUserBuf_, sizeof(raUserBuf_));
        ImGui::SetNextItemWidth(340.0f);
        ImGui::InputText("Senha", raPassBuf_, sizeof(raPassBuf_), ImGuiInputTextFlags_Password);
        ImGui::BeginDisabled(ra_.isLoginPending());
        if (ImGui::Button(ra_.isLoginPending() ? "Conectando..." : "Entrar", ImVec2(140, 36))) {
            config_.raUsername = raUserBuf_;
            ra_.loginWithPassword(raUserBuf_, raPassBuf_);
            std::memset(raPassBuf_, 0, sizeof(raPassBuf_));
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled("A senha nunca e gravada em disco; apenas o token de sessao e salvo em config.ini.");
    } else {
        ImGui::TextColored(t.success, "Conectado: %s", ra_.username().c_str());
        ImGui::SameLine();
        ImGui::TextColored(t.accent, "  |  %u pontos", ra_.userScore());
        ImGui::SameLine(0, 20.0f);
        if (ImGui::Button("Sair", ImVec2(90, 30))) {
            ra_.logout();
            config_.raToken.clear();
            lastSavedToken_.clear();
            config_.save(configPath_);
        }
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (ra_.isGameLoaded()) {
        const auto achs = ra_.getAchievements();
        size_t unlockedCount = 0;
        for (const auto& a : achs) {
            if (a.unlocked) ++unlockedCount;
        }
        const float pct = achs.empty() ? 0.0f : (static_cast<float>(unlockedCount) / static_cast<float>(achs.size()));
        char pctLabel[16];
        std::snprintf(pctLabel, sizeof(pctLabel), "%d%%", static_cast<int>(std::round(pct * 100.0f)));

        renderCompletionRing(pct, 30.0f, pctLabel);
        ImGui::SameLine(0, 18.0f);
        ImGui::BeginGroup();
        ImGui::PushFont(fontBrand_);
        ImGui::TextColored(t.accent, "%s", uiToUpper(ra_.gameTitle()).c_str());
        ImGui::PopFont();
        ImGui::TextDisabled("ID %u  |  %zu / %zu conquistas desbloqueadas", ra_.gameId(), unlockedCount, achs.size());
        const std::string rp = ra_.richPresence();
        if (!rp.empty()) {
            ImGui::TextColored(t.secondary, "Rich Presence: %s", rp.c_str());
        }
        ImGui::EndGroup();

        ImGui::Spacing();
        if (achs.empty()) {
            ImGui::TextDisabled("Este jogo nao possui conquistas listadas.");
        } else if (ImGui::BeginChild("ach_list", ImVec2(0, 0), false)) {
            for (const auto& ach : achs) {
                ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
                ImGui::BeginChild(("ach_" + std::to_string(ach.id)).c_str(), ImVec2(0, ach.progress.empty() ? 64.0f : 86.0f), true);
                ImGui::SetCursorPos(ImVec2(14.0f, 10.0f));
                ImGui::PushFont(fontBodyBold_);
                if (ach.unlocked) {
                    ImGui::TextColored(t.success, "%s  (%u pts)%s", ach.title.c_str(), ach.points, ach.hardcoreUnlocked ? "  [HARDCORE]" : "");
                } else {
                    ImGui::Text("%s  (%u pts)", ach.title.c_str(), ach.points);
                }
                ImGui::PopFont();
                ImGui::SetCursorPosX(14.0f);
                ImGui::TextDisabled("%s", ach.description.c_str());
                if (!ach.progress.empty()) {
                    ImGui::SetCursorPosX(14.0f);
                    ImGui::ProgressBar(ach.measuredPercent / 100.0f, ImVec2(ImGui::GetContentRegionAvail().x - 14.0f, 12.0f), ach.progress.c_str());
                }
                ImGui::EndChild();
                ImGui::PopStyleVar();
                ImGui::Spacing();
            }
            ImGui::EndChild();
        }
    } else if (activeSystem_ && !activeSystem_->raOfficiallyActive) {
        ImGui::TextColored(t.warning, "%s", activeSystem_->raStatusNote.c_str());
    } else {
        ImGui::TextDisabled("Carregue um jogo de SNES, GBA, PS2 ou Wii conectado ao RA para acompanhar o anel de progresso e as conquistas.");
    }

    ImGui::EndChild();
}

void App::renderCoresTab() {
    const ThemeTokens t = buildThemeTokens(config_);

    ImGui::SetCursorPos(ImVec2(36.0f, 26.0f));
    ImGui::BeginChild("cores_inner", ImVec2(ImGui::GetContentRegionAvail().x - 36.0f, ImGui::GetContentRegionAvail().y - 28.0f), false, ImGuiWindowFlags_NoBackground);

    ImGui::PushFont(fontBrand_);
    ImGui::TextColored(t.accent, "CORES LIBRETRO & BIOS");
    ImGui::PopFont();
    ImGui::TextDisabled("Baixe automaticamente do Libretro Buildbot ou coloque os cores (%s) em '%s/'.",
                       coreSharedLibExtension().c_str(), config_.coresDir.c_str());
    ImGui::Spacing();

    const bool downloading = downloader_.isDownloading();
    ImGui::BeginDisabled(downloading);
    if (ImGui::Button(downloading ? "Baixando cores..." : "Baixar Todos os Cores Ausentes", ImVec2(270, 36))) {
        downloader_.downloadAllMissingAsync(config_.coresDir);
    }
    ImGui::EndDisabled();
    ImGui::Spacing();
    const std::string dlStatus = downloader_.statusText();
    const bool dlIsError = dlStatus.rfind("Erro", 0) == 0;
    if (dlIsError) {
        ImGui::PushStyleColor(ImGuiCol_Text, t.danger);
        ImGui::TextWrapped("%s", dlStatus.c_str());
        ImGui::PopStyleColor();
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", dlStatus.c_str());
        ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    if (ImGui::Button("Abrir cores/", ImVec2(126, 28))) {
        openFolderWithToast(config_.coresDir, config_.coresDir);
    }
    ImGui::SameLine();
    if (ImGui::Button("Abrir system/", ImVec2(132, 28))) {
        openFolderWithToast(config_.systemDir, config_.systemDir);
    }

    if (downloading || downloader_.progress() > 0.0f) {
        ImGui::Spacing();
        ImGui::ProgressBar(downloader_.progress(), ImVec2(-1, 12.0f), "");
    }
    ImGui::Spacing();

    if (ImGui::BeginTable("cores_table", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("Sistema", ImGuiTableColumnFlags_WidthFixed, 165.0f);
        ImGui::TableSetupColumn("ID RA", ImGuiTableColumnFlags_WidthFixed, 55.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 95.0f);
        ImGui::TableSetupColumn("Core esperado", ImGuiTableColumnFlags_WidthFixed, 195.0f);
        ImGui::TableSetupColumn("Observacoes", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Acao", ImGuiTableColumnFlags_WidthFixed, 105.0f);
        ImGui::TableHeadersRow();

        for (const auto& sys : getSupportedSystems()) {
            const auto found = findCoreBinary(sys, config_.coresDir);
            ImGui::TableNextRow(0, 48.0f);
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(t.systemColor(sys.id), "%s", sys.shortName.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("(%s)", sys.displayName.c_str());
            ImGui::TableSetColumnIndex(1);
            if (sys.rcSystemId > 0) ImGui::Text("%u", sys.rcSystemId);
            else ImGui::TextDisabled("Ext");
            ImGui::TableSetColumnIndex(2);
            ImGui::TextColored(!found.empty() ? t.success : t.warning, !found.empty() ? "Instalado" : "Ausente");
            ImGui::TableSetColumnIndex(3);
            if (!found.empty()) {
                ImGui::TextUnformatted(found.filename().string().c_str());
            } else {
                ImGui::Text("%s%s", sys.coreCandidates.front().c_str(), coreSharedLibExtension().c_str());
            }
            ImGui::TableSetColumnIndex(4);
            ImGui::TextWrapped("%s", sys.raStatusNote.c_str());
            if (sys.id == SystemId::PS2) {
                ImGui::TextColored(hasPs2Bios(config_.systemDir) ? t.success : t.warning, "%s",
                                   hasPs2Bios(config_.systemDir) ? "BIOS PS2 detectada em system/." : sys.biosHint.c_str());
            }
            ImGui::TableSetColumnIndex(5);
            ImGui::PushID(static_cast<int>(sys.id));
            ImGui::BeginDisabled(downloading);
            if (ImGui::Button(found.empty() ? "Baixar" : "Atualizar", ImVec2(-1, 28))) {
                downloader_.downloadCoreAsync(sys, config_.coresDir);
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    ImGui::EndChild();
}

void App::renderCustomizeTab() {
    const ThemeTokens t = buildThemeTokens(config_);
    bool changed = false;

    ImGui::SetCursorPos(ImVec2(36.0f, 26.0f));
    ImGui::BeginChild("custom_inner", ImVec2(ImGui::GetContentRegionAvail().x - 36.0f, ImGui::GetContentRegionAvail().y - 28.0f), false, ImGuiWindowFlags_NoBackground);
    const float innerW = std::max(600.0f, ImGui::GetContentRegionAvail().x - 12.0f);
    ImDrawList* draw = ImGui::GetWindowDrawList();

    auto drawClaroBadge = [&](ImVec2 rightTop) {
        const ImVec4 badgeBg = hexToColor("#faf8f4", 0.96f);
        const ImVec4 badgeBorder = hexToColor("#8c6d3f", 0.78f);
        const ImVec4 badgeText = hexToColor("#1f1d1a", 1.0f);
        ImGui::PushFont(fontSmall_);
        const char* lbl = "CLARO";
        const ImVec2 sz = ImGui::CalcTextSize(lbl);
        const float bw = sz.x + 12.0f;
        const float bh = sz.y + 4.0f;
        const ImVec2 bMin(rightTop.x - bw, rightTop.y);
        const ImVec2 bMax(rightTop.x, rightTop.y + bh);
        draw->AddRectFilled(bMin, bMax, toU32(badgeBg), bh * 0.5f);
        draw->AddRect(bMin, bMax, toU32(badgeBorder), bh * 0.5f, 0, 1.0f);
        draw->AddText(ImVec2(bMin.x + 6.0f, bMin.y + 2.0f), toU32(badgeText), lbl);
        ImGui::PopFont();
    };

    // --- 1. DESIGN & LAYOUT COMPLETO ---
    ImGui::PushFont(fontBrand_);
    ImGui::TextColored(t.accent, "DESIGN & LAYOUT COMPLETO");
    ImGui::PopFont();
    ImGui::TextDisabled("Escolha uma arquitetura visual completa. A troca e instantanea.");
    ImGui::Spacing();

    const float layoutGap = 14.0f;
    const float layoutCardW = std::max(170.0f, (innerW - layoutGap * static_cast<float>(kUiLayoutCount - 1)) / static_cast<float>(kUiLayoutCount));
    const float layoutCardH = 196.0f;
    const ImVec2 layoutRowOrigin = ImGui::GetCursorScreenPos();
    const UiLayout activeLayout = clampUiLayout(config_.uiLayout);

    for (int i = 0; i < kUiLayoutCount; ++i) {
        const UiLayout layout = static_cast<UiLayout>(i);
        const bool selected = (activeLayout == layout);
        const ImVec2 cMin(layoutRowOrigin.x + static_cast<float>(i) * (layoutCardW + layoutGap), layoutRowOrigin.y);
        const ImVec2 cMax(cMin.x + layoutCardW, cMin.y + layoutCardH);

        ImGui::SetCursorScreenPos(cMin);
        ImGui::PushID(2000 + i);
        const bool clicked = ImGui::InvisibleButton("##layout_card", ImVec2(layoutCardW, layoutCardH));
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();

        if (clicked) {
            config_.uiLayout = i;
            carouselOffset_ = 0;
            if (config_.linkLayoutPalette) {
                config_.applyThemePreset(defaultPresetForLayout(layout));
            }
            changed = true;
            config_.save(configPath_);
            ra_.pushToast("Design atualizado", layoutName(layout), 2.8, false);
        }

        draw->AddRectFilled(cMin, cMax,
                            toU32(selected ? t.surfaceSelected : (hovered ? t.surfaceHover : t.surface)), 10.0f);
        draw->AddRect(cMin, cMax,
                      toU32(selected ? t.accent : (hovered ? t.borderStrong : t.border)),
                      10.0f, 0, selected ? 2.0f : 1.0f);

        const ImVec2 pMin(cMin.x + 10.0f, cMin.y + 10.0f);
        const ImVec2 pMax(cMax.x - 10.0f, cMin.y + 114.0f);
        drawLayoutMiniPreview(draw, layout, pMin, pMax, selected);

        if (themePresetIsLight(defaultPresetForLayout(layout))) {
            drawClaroBadge(ImVec2(pMax.x - 6.0f, pMin.y + 6.0f));
        }

        draw->PushClipRect(ImVec2(cMin.x + 10.0f, pMax.y + 4.0f), ImVec2(cMax.x - 10.0f, cMax.y - 8.0f), true);
        ImGui::SetCursorScreenPos(ImVec2(cMin.x + 12.0f, pMax.y + 10.0f));
        ImGui::PushFont(fontBodyBold_);
        ImGui::TextColored(selected ? t.accent : t.text, "%s", layoutName(layout));
        ImGui::PopFont();

        ImGui::SetCursorScreenPos(ImVec2(cMin.x + 12.0f, pMax.y + 32.0f));
        ImGui::PushFont(fontSmall_);
        ImGui::PushTextWrapPos(cMax.x - 12.0f);
        ImGui::TextColored(t.muted, "%s", layoutSubtitle(layout));
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
        draw->PopClipRect();
    }

    ImGui::SetCursorScreenPos(ImVec2(layoutRowOrigin.x, layoutRowOrigin.y + layoutCardH));
    ImGui::Dummy(ImVec2(innerW, 4.0f));

    if (ImGui::Checkbox("Aplicar paleta assinatura ao trocar design", &config_.linkLayoutPalette)) {
        config_.save(configPath_);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    // --- 2. PALETAS DE COR (9 presets, 3 per row) ---
    ImGui::PushFont(fontBrand_);
    ImGui::TextColored(t.accent, "PALETAS DE COR");
    ImGui::PopFont();
    ImGui::TextDisabled("Alterne entre paletas sofisticadas claras e escuras ou ajuste cada cor manualmente.");
    ImGui::Spacing();

    constexpr int kPresetsPerRow = 3;
    const float presetGapX = 12.0f;
    const float presetGapY = 10.0f;
    const float presetW = std::max(180.0f, (innerW - presetGapX * static_cast<float>(kPresetsPerRow - 1)) / static_cast<float>(kPresetsPerRow));
    const float presetH = 44.0f;
    const ImVec2 presetOrigin = ImGui::GetCursorScreenPos();
    const int presetRows = (kThemePresetCount + kPresetsPerRow - 1) / kPresetsPerRow;

    for (int i = 0; i < kThemePresetCount; ++i) {
        const int col = i % kPresetsPerRow;
        const int row = i / kPresetsPerRow;
        const ImVec2 bMin(presetOrigin.x + static_cast<float>(col) * (presetW + presetGapX),
                          presetOrigin.y + static_cast<float>(row) * (presetH + presetGapY));
        const ImVec2 bMax(bMin.x + presetW, bMin.y + presetH);

        AppConfig preview;
        preview.applyThemePreset(i);
        const ImVec4 pBg = hexToColor(preview.colorBg);
        const ImVec4 pAccent = hexToColor(preview.colorAccent);
        const ImVec4 pSec = hexToColor(preview.colorSecondary);

        ImGui::SetCursorScreenPos(bMin);
        ImGui::PushID(i);
        const bool selected = (config_.themePreset == i);
        const bool clicked = ImGui::InvisibleButton("##preset_card", ImVec2(presetW, presetH));
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();

        if (clicked) {
            config_.applyThemePreset(i);
            changed = true;
        }

        draw->AddRectFilled(bMin, bMax,
                            toU32(selected ? t.surfaceSelected : (hovered ? t.surfaceHover : t.surface)), 8.0f);
        draw->AddRect(bMin, bMax,
                      toU32(selected ? pAccent : (hovered ? t.borderStrong : t.border)),
                      8.0f, 0, selected ? 2.0f : 1.0f);

        // Dual color swatches + tiny background chip
        draw->AddCircleFilled(ImVec2(bMin.x + 18.0f, bMin.y + presetH * 0.5f), 7.5f, toU32(pBg));
        draw->AddCircle(ImVec2(bMin.x + 18.0f, bMin.y + presetH * 0.5f), 7.5f, toU32(t.border), 16, 1.0f);
        draw->AddCircleFilled(ImVec2(bMin.x + 34.0f, bMin.y + presetH * 0.5f), 7.0f, toU32(pAccent));
        draw->AddCircleFilled(ImVec2(bMin.x + 48.0f, bMin.y + presetH * 0.5f), 5.5f, toU32(pSec));

        const bool isLightPreset = themePresetIsLight(i);
        const float textMaxX = isLightPreset ? (bMax.x - 58.0f) : (bMax.x - 10.0f);
        draw->PushClipRect(ImVec2(bMin.x + 60.0f, bMin.y), ImVec2(textMaxX, bMax.y), true);
        ImGui::PushFont(selected ? fontBodyBold_ : fontBody_);
        const char* pName = themePresetName(i);
        const ImVec2 nameSz = ImGui::CalcTextSize(pName);
        draw->AddText(ImVec2(bMin.x + 62.0f, bMin.y + (presetH - nameSz.y) * 0.5f),
                      toU32(selected ? t.accent : t.text), pName);
        ImGui::PopFont();
        draw->PopClipRect();

        if (isLightPreset) {
            drawClaroBadge(ImVec2(bMax.x - 8.0f, bMin.y + (presetH - 18.0f) * 0.5f));
        }
    }

    const float presetsTotalH = static_cast<float>(presetRows) * presetH + static_cast<float>(presetRows - 1) * presetGapY;
    ImGui::SetCursorScreenPos(ImVec2(presetOrigin.x, presetOrigin.y + presetsTotalH));
    ImGui::Dummy(ImVec2(innerW, 4.0f));

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::TextColored(t.secondary, "Cores Personalizadas:");

    if (ImGui::BeginTable("color_grid", 2, ImGuiTableFlags_None)) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (editHexColor("Destaque Principal (Ouro)", config_.colorAccent)) { config_.themePreset = kThemePresetCustom; changed = true; }
        if (editHexColor("Fundo Principal (Obsidiana)", config_.colorBg)) { config_.themePreset = kThemePresetCustom; changed = true; }
        if (editHexColor("Texto Principal (Marfim)", config_.colorText)) { config_.themePreset = kThemePresetCustom; changed = true; }
        if (editHexColor("Alerta / Pendente", config_.colorWarning)) { config_.themePreset = kThemePresetCustom; changed = true; }

        ImGui::TableSetColumnIndex(1);
        if (editHexColor("Destaque Secundario (Safira)", config_.colorSecondary)) { config_.themePreset = kThemePresetCustom; changed = true; }
        if (editHexColor("Paineis / Cartoes", config_.colorPanel)) { config_.themePreset = kThemePresetCustom; changed = true; }
        if (editHexColor("Sucesso / Conquista", config_.colorSuccess)) { config_.themePreset = kThemePresetCustom; changed = true; }
        if (editHexColor("Erro / Perigo (Rubi)", config_.colorDanger)) { config_.themePreset = kThemePresetCustom; changed = true; }
        ImGui::EndTable();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::TextColored(t.secondary, "Proporcoes & Acabamento:");
    if (ImGui::SliderFloat("Escala da Interface", &config_.uiScale, 0.85f, 1.35f, "%.2fx")) changed = true;
    if (ImGui::SliderFloat("Arredondamento", &config_.uiRounding, 0.0f, 16.0f, "%.0f px")) changed = true;
    if (ImGui::SliderFloat("Largura da Barra Lateral", &config_.sidebarWidth, 200.0f, 300.0f, "%.0f px")) changed = true;
    if (ImGui::SliderFloat("Opacidade dos Paineis", &config_.panelOpacity, 0.72f, 1.00f, "%.2f")) changed = true;

    ImGui::Spacing();
    if (ImGui::Button("Salvar Tema", ImVec2(170, 36))) {
        config_.save(configPath_);
        ra_.pushToast("Tema salvo", themePresetName(std::clamp(config_.themePreset, 0, kThemePresetCustom)), 3.0, false);
    }
    ImGui::SameLine();
    if (ImGui::Button("Restaurar Obsidiana & Ouro", ImVec2(230, 36))) {
        config_.uiLayout = 0;
        carouselOffset_ = 0;
        config_.applyThemePreset(0);
        config_.uiScale = 1.0f;
        config_.uiRounding = 10.0f;
        config_.sidebarWidth = 236.0f;
        config_.panelOpacity = 0.97f;
        changed = true;
        config_.save(configPath_);
        ra_.pushToast("Visual restaurado", "Editorial Classico + Obsidiana & Ouro", 2.8, false);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    ImGui::PushFont(fontBrand_);
    ImGui::TextColored(t.accent, "ICONE DO SOFTWARE & CAPAS");
    ImGui::PopFont();
    ImGui::TextDisabled("Personalize o icone da janela (.png/.jpg) ou gerencie as capas da biblioteca.");
    ImGui::Spacing();

    if (iconPreviewTex_ != 0) {
        ImGui::Image(static_cast<ImTextureID>(iconPreviewTex_), ImVec2(64.0f, 64.0f));
        ImGui::SameLine(0, 16.0f);
    }
    ImGui::BeginGroup();
    ImGui::SetNextItemWidth(380.0f);
    ImGui::InputTextWithHint("Caminho do Icone Personalizado", "assets/icon/retrohubemu.png", customIconPathBuf_, sizeof(customIconPathBuf_));
    if (ImGui::Button("Aplicar Icone", ImVec2(140, 30))) {
        config_.customIconPath = customIconPathBuf_;
        applyWindowIcon();
        config_.save(configPath_);
        ra_.pushToast("Icone atualizado", config_.customIconPath.empty() ? "Padrao RetroHubEmu" : config_.customIconPath, 3.0, false);
    }
    ImGui::SameLine();
    if (ImGui::Button("Abrir Pasta assets/icon/", ImVec2(188, 30))) {
        openFolderWithToast("assets/icon", "assets/icon");
    }
    ImGui::SameLine();
    if (ImGui::Button("Restaurar Padrao", ImVec2(148, 30))) {
        config_.customIconPath.clear();
        customIconPathBuf_[0] = '\0';
        applyWindowIcon();
        config_.save(configPath_);
        ra_.pushToast("Icone restaurado", "assets/icon/retrohubemu.png", 2.5, false);
    }
    ImGui::EndGroup();

    ImGui::Spacing();
    if (ImGui::Button("Abrir covers/", ImVec2(140, 30))) {
        const std::string cDir = config_.coversDir.empty() ? "covers" : config_.coversDir;
        openFolderWithToast(cDir, cDir);
    }
    ImGui::SameLine();
    if (ImGui::Button("Recarregar Capas", ImVec2(150, 30))) {
        releaseCoverTextures();
        ra_.pushToast("Capas recarregadas", "Cache de miniaturas limpo.", 2.5, false);
    }

    if (changed) applyTheme();
    ImGui::EndChild();
}

void App::renderSettingsTab() {
    const ThemeTokens t = buildThemeTokens(config_);

    ImGui::SetCursorPos(ImVec2(36.0f, 26.0f));
    ImGui::BeginChild("settings_inner", ImVec2(ImGui::GetContentRegionAvail().x - 36.0f, ImGui::GetContentRegionAvail().y - 28.0f), false, ImGuiWindowFlags_NoBackground);

    ImGui::PushFont(fontBrand_);
    ImGui::TextColored(t.accent, "CONFIGURACOES");
    ImGui::PopFont();
    ImGui::Spacing();

    auto dirRow = [&](const char* label, const char* btnId, char* buf, size_t bufSize) {
        ImGui::SetNextItemWidth(360.0f);
        ImGui::InputText(label, buf, bufSize);
        ImGui::SameLine(0, 8.0f);
        if (ImGui::Button(btnId, ImVec2(64, 0))) {
            const std::string target = buf[0] != '\0' ? std::string(buf) : ".";
            openFolderWithToast(target, target);
        }
    };

    dirRow("Pasta de ROMs", "Abrir##roms", romsDirBuf_, sizeof(romsDirBuf_));
    dirRow("Pasta de Capas", "Abrir##covers", coversDirBuf_, sizeof(coversDirBuf_));
    dirRow("Pasta de Cores", "Abrir##cores", coresDirBuf_, sizeof(coresDirBuf_));
    dirRow("Pasta System/BIOS", "Abrir##system", systemDirBuf_, sizeof(systemDirBuf_));
    dirRow("Pasta de Saves", "Abrir##saves", savesDirBuf_, sizeof(savesDirBuf_));
    ImGui::SetNextItemWidth(420.0f);
    ImGui::InputText("Host RetroAchievements", raHostBuf_, sizeof(raHostBuf_));
    ImGui::Checkbox("Silenciar Audio", &config_.audioMuted);
    ImGui::Checkbox("Login automatico no RA", &config_.raAutoLogin);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    ImGui::PushFont(fontBrand_);
    ImGui::TextColored(t.accent, "GRAFICOS & FPS — 137PC (i7-3770 + GTX 1060 5GB)");
    ImGui::PopFont();
    ImGui::TextDisabled("Perfis otimizados para i7-3770 (4C/8T, sem AVX2), 16GB RAM e GTX 1060 5GB.");
    ImGui::Spacing();

    constexpr const char* kPerfPresetNames[3] = {
        "Qualidade 1080p",
        "Equilibrado 137PC",
        "FPS Maximo",
    };
    for (int i = 0; i < 3; ++i) {
        if (i > 0) ImGui::SameLine();
        const bool selected = (config_.perfProfile == i);
        if (selected) {
            ImGui::PushStyleColor(ImGuiCol_Border, t.accent);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 2.0f);
        }
        if (ImGui::Button(kPerfPresetNames[i], ImVec2(190, 36))) {
            config_.applyPerfProfile(i);
            SDL_GL_SetSwapInterval(config_.vsyncEnabled ? 1 : 0);
            applyVideoFilter();
            ra_.pushToast("Perfil aplicado", kPerfPresetNames[i], 2.5, false);
        }
        if (selected) {
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
        }
    }

    ImGui::Spacing();

    if (ImGui::BeginTable("perf_grid", 2, ImGuiTableFlags_None)) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);

        constexpr const char* kPs2UpscaleLabels[] = {
            "1x (Nativo)", "2x (720p)", "3x (1080p)", "4x (1440p)"
        };
        int ps2Idx = std::clamp(config_.ps2Upscale - 1, 0, 3);
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::Combo("Resolucao Interna PS2", &ps2Idx, kPs2UpscaleLabels, 4)) {
            config_.ps2Upscale = ps2Idx + 1;
        }

        constexpr const char* kN3dsResLabels[] = {
            "1x (Nativo)", "2x (480p)", "3x (720p)", "4x (1080p)"
        };
        int n3dsIdx = std::clamp(config_.n3dsResolution - 1, 0, 3);
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::Combo("Resolucao Interna 3DS", &n3dsIdx, kN3dsResLabels, 4)) {
            config_.n3dsResolution = n3dsIdx + 1;
        }

        constexpr const char* kWiiEfbLabels[] = {
            "1x (Nativo)", "2x (720p)", "3x (1080p)"
        };
        int wiiIdx = std::clamp(config_.wiiEfbScale - 1, 0, 2);
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::Combo("Resolucao EFB Wii", &wiiIdx, kWiiEfbLabels, 3)) {
            config_.wiiEfbScale = wiiIdx + 1;
        }

        constexpr int kAnisoValues[] = {0, 2, 4, 8, 16};
        constexpr const char* kAnisoLabels[] = {"Off (0x)", "2x", "4x", "8x", "16x"};
        int anisoIdx = 3; // default 8x
        for (int i = 0; i < 5; ++i) {
            if (config_.anisotropicLevel == kAnisoValues[i]) {
                anisoIdx = i;
                break;
            }
        }
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::Combo("Filtro Anisotropico", &anisoIdx, kAnisoLabels, 5)) {
            config_.anisotropicLevel = kAnisoValues[anisoIdx];
        }

        ImGui::Checkbox("MTVU (PS2 Multi-Threaded VU)", &config_.mtvuEnabled);
        if (ImGui::Checkbox("VSync", &config_.vsyncEnabled)) {
            SDL_GL_SetSwapInterval(config_.vsyncEnabled ? 1 : 0);
        }
        if (ImGui::Checkbox("Filtro Bilinear (Suavizar Imagem)", &config_.bilinearFilter)) {
            applyVideoFilter();
        }
        ImGui::Checkbox("Mostrar Overlay de FPS", &config_.showFpsOverlay);

        ImGui::TableSetColumnIndex(1);
        ImGui::TextDisabled("Dicas 137PC (i7-3770 + GTX 1060 5GB):");
        ImGui::BulletText("PS2: 3x (1080p) + MTVU ativo mantem 60 FPS.");
        ImGui::BulletText("3DS: 3x (720p) ou 4x (1080p) sem queda.");
        ImGui::BulletText("Wii: 2x (720p) ou 3x (1080p) com Ubershaders async.");
        ImGui::BulletText("SNES/GBA: VSync + Bilinear suave.");
        ImGui::EndTable();
    }

    ImGui::Spacing();
    if (ImGui::Button("Salvar Configuracoes", ImVec2(200, 36))) {
        config_.romsDir = romsDirBuf_;
        config_.coversDir = coversDirBuf_;
        config_.coresDir = coresDirBuf_;
        config_.systemDir = systemDirBuf_;
        config_.savesDir = savesDirBuf_;
        config_.raHost = raHostBuf_;
        config_.controls.stickDeadzone = std::clamp(config_.controls.stickDeadzone, 0.05f, 0.45f);
        host_.setDirectories(config_.systemDir, config_.savesDir);
        ra_.setHost(config_.raHost);
        SDL_GL_SetSwapInterval(config_.vsyncEnabled ? 1 : 0);
        applyVideoFilter();
        releaseCoverTextures();
        config_.save(configPath_);
        rescanLibrary();
        ra_.pushToast("Configuracoes salvas", configPath_.filename().string(), 3.0, false);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    ImGui::PushFont(fontBrand_);
    ImGui::TextColored(t.accent, "CONTROLES (TECLADO & GAMEPAD)");
    ImGui::PopFont();
    ImGui::TextDisabled("Clique em uma tecla ou botao para remapear. Pressione Esc para cancelar a captura.");
    ImGui::Spacing();

    if (connectedControllers_.empty()) {
        ImGui::TextDisabled("Gamepad: nenhum controle conectado (conecte um Xbox, PlayStation ou 8BitDo via USB/Bluetooth).");
    } else {
        int selectedSlot = config_.controls.preferredControllerIndex;
        if (selectedSlot < 0 || selectedSlot >= static_cast<int>(connectedControllers_.size())) {
            selectedSlot = 0;
        }
        ImGui::TextColored(t.success, "Gamepad conectado (%zu): %s",
                           connectedControllers_.size(),
                           connectedControllers_[static_cast<size_t>(selectedSlot)].name.c_str());

        ImGui::SetNextItemWidth(360.0f);
        const char* preview = connectedControllers_[static_cast<size_t>(selectedSlot)].name.c_str();
        if (ImGui::BeginCombo("Controle Preferido", preview)) {
            for (size_t i = 0; i < connectedControllers_.size(); ++i) {
                const bool isSel = (static_cast<int>(i) == selectedSlot);
                if (ImGui::Selectable(connectedControllers_[i].name.c_str(), isSel)) {
                    config_.controls.preferredControllerIndex = static_cast<int>(i);
                    updateController(false);
                }
                if (isSel) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
    }

    ImGui::Checkbox("Analogico esquerdo controla D-Pad", &config_.controls.leftStickToDpad);
    ImGui::SetNextItemWidth(260.0f);
    if (ImGui::SliderFloat("Deadzone do Analogico", &config_.controls.stickDeadzone, 0.05f, 0.45f, "%.2f")) {
        config_.controls.stickDeadzone = std::clamp(config_.controls.stickDeadzone, 0.05f, 0.45f);
    }

    ImGui::Spacing();
    if (ImGui::BeginTable("controls_remap_table", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("Acao", ImGuiTableColumnFlags_WidthFixed, 170.0f);
        ImGui::TableSetupColumn("Teclado", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Gamepad", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

        for (size_t i = 0; i < kRetroButtonCount; ++i) {
            const RetroButton btn = static_cast<RetroButton>(i);
            ImGui::TableNextRow(0, 32.0f);

            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(InputBindings::buttonLabelPtBr(btn));

            ImGui::TableSetColumnIndex(1);
            ImGui::PushID(static_cast<int>(i * 2));
            const bool isCapKey = capturingKeyboard_ && captureButtonIdx_ == i;
            const std::string keyLbl = isCapKey
                ? "Pressione tecla..."
                : InputBindings::scancodeLabel(config_.controls.keyScancodes[i]);
            if (isCapKey) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.45f));
                ImGui::PushStyleColor(ImGuiCol_Border, t.accent);
            }
            if (ImGui::Button(keyLbl.c_str(), ImVec2(-1, 26.0f))) {
                if (isCapKey) {
                    capturingKeyboard_ = false;
                } else {
                    capturingKeyboard_ = true;
                    capturingGamepad_ = false;
                    captureButtonIdx_ = i;
                }
            }
            if (isCapKey) {
                ImGui::PopStyleColor(2);
            }
            ImGui::PopID();

            ImGui::TableSetColumnIndex(2);
            ImGui::PushID(static_cast<int>(i * 2 + 1));
            const bool isCapPad = capturingGamepad_ && captureButtonIdx_ == i;
            const std::string padLbl = isCapPad
                ? "Pressione botao..."
                : InputBindings::padBindingLabel(config_.controls.padButtons[i]);
            if (isCapPad) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.45f));
                ImGui::PushStyleColor(ImGuiCol_Border, t.accent);
            }
            if (ImGui::Button(padLbl.c_str(), ImVec2(-1, 26.0f))) {
                if (isCapPad) {
                    capturingGamepad_ = false;
                } else {
                    capturingGamepad_ = true;
                    capturingKeyboard_ = false;
                    captureButtonIdx_ = i;
                }
            }
            if (isCapPad) {
                ImGui::PopStyleColor(2);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    ImGui::Spacing();
    if (ImGui::Button("Restaurar Teclado", ImVec2(170, 34))) {
        config_.controls.resetKeyboardDefaults();
        capturingKeyboard_ = false;
        ra_.pushToast("Teclado restaurado", "Mapeamento padrao aplicado.", 2.5, false);
    }
    ImGui::SameLine();
    if (ImGui::Button("Restaurar Gamepad", ImVec2(170, 34))) {
        config_.controls.resetGamepadDefaults();
        capturingGamepad_ = false;
        ra_.pushToast("Gamepad restaurado", "Mapeamento padrao aplicado.", 2.5, false);
    }
    ImGui::SameLine();
    if (ImGui::Button("Salvar Controles", ImVec2(170, 34))) {
        config_.controls.stickDeadzone = std::clamp(config_.controls.stickDeadzone, 0.05f, 0.45f);
        config_.save(configPath_);
        capturingKeyboard_ = false;
        capturingGamepad_ = false;
        ra_.pushToast("Controles salvos", configPath_.filename().string(), 3.0, false);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::TextColored(t.accent, "Atalhos & Dicas:");
    ImGui::BulletText("Capas personalizadas: coloque imagens .png/.jpg em covers/<nome_da_rom>.png");
    ImGui::BulletText("F1 ou Esc: abrir/fechar menu   |   F2: reiniciar jogo   |   F11: tela cheia");
    ImGui::BulletText("Padrao teclado: Setas = D-Pad | Z=B | X=A | C=X | V=Y | Q=L | E=R | 1=L2 | 3=R2 | F=L3 | G=R3 | Enter=Start | Backspace=Select");
    ImGui::BulletText("Gamepad SDL: mapeamento automatico (Xbox / PlayStation / 8BitDo) com remapeamento acima");

    ImGui::Spacing();
    ImGui::EndChild();
}

void App::renderStatsTab() {
    const ThemeTokens t = buildThemeTokens(config_);

    ImGui::SetCursorPos(ImVec2(36.0f, 26.0f));
    const float availW = ImGui::GetContentRegionAvail().x - 36.0f;
    const float availH = ImGui::GetContentRegionAvail().y - 28.0f;
    ImGui::BeginChild("stats_inner", ImVec2(availW, availH), false, ImGuiWindowFlags_NoBackground);

    ImGui::PushFont(fontBrand_);
    ImGui::TextColored(t.accent, "ESTATISTICAS & ANALYTICS");
    ImGui::PopFont();
    ImGui::SameLine(std::max(320.0f, availW - 180.0f));
    if (ImGui::Button("Exportar CSV", ImVec2(170, 32))) {
        const std::filesystem::path csvPath = "stats_export.csv";
        if (stats_.exportCsv(csvPath, library_)) {
            appendLog("CSV exportado sob demanda: " + csvPath.string());
            ra_.pushToast("CSV exportado", csvPath.string(), 3.5, false);
        } else {
            ra_.pushToast("Erro ao exportar CSV", "Nao foi possivel gravar " + csvPath.string(), 4.0, true);
        }
    }
    ImGui::TextDisabled("Resumo da biblioteca, tempo de jogo, conquistas e avaliacao pessoal.");
    ImGui::Spacing();

    const LibraryStatsSummary summary = stats_.computeSummary(library_);

    // --- 4 KPI Cards ---
    const float gap = 14.0f;
    const float kpiW = (availW - gap * 3.0f) / 4.0f;
    const float kpiH = 82.0f;
    ImDrawList* draw = ImGui::GetWindowDrawList();

    auto kpiCard = [&](int idx, const char* title, const std::string& value, const std::string& sub) {
        const ImVec2 pMin = ImGui::GetCursorScreenPos();
        const ImVec2 pMax(pMin.x + kpiW, pMin.y + kpiH);
        draw->AddRectFilled(pMin, pMax, toU32(t.surface), 10.0f);
        draw->AddRect(pMin, pMax, toU32(t.border), 10.0f, 0, 1.0f);
        draw->AddRectFilled(ImVec2(pMin.x, pMin.y + 12.0f), ImVec2(pMin.x + 3.0f, pMax.y - 12.0f), toU32(t.accent, 0.85f), 2.0f);

        ImGui::PushFont(fontSmall_);
        draw->AddText(ImVec2(pMin.x + 16.0f, pMin.y + 12.0f), toU32(t.muted), title);
        ImGui::PopFont();

        ImGui::PushFont(fontBrand_);
        draw->AddText(ImVec2(pMin.x + 16.0f, pMin.y + 30.0f), toU32(t.text), value.c_str());
        ImGui::PopFont();

        ImGui::PushFont(fontSmall_);
        draw->AddText(ImVec2(pMin.x + 16.0f, pMin.y + 59.0f), toU32(t.accent, t.isLight ? 0.92f : 0.82f), sub.c_str());
        ImGui::PopFont();

        ImGui::Dummy(ImVec2(kpiW, kpiH));
        if (idx < 3) ImGui::SameLine(0, gap);
    };

    char raAvgBuf[32];
    std::snprintf(raAvgBuf, sizeof(raAvgBuf), "%.0f%%", summary.avgAchievementPercent);
    kpiCard(0, "TEMPO TOTAL", formatDuration(summary.totalPlaySeconds), std::to_string(summary.beatenOrMastered) + " zerados/platinados");
    kpiCard(1, "SESSOES", std::to_string(summary.totalSessions), std::to_string(library_.size()) + " jogos na biblioteca");
    kpiCard(2, "FAVORITOS", std::to_string(summary.favorites), "Marcados com estrela");
    kpiCard(3, "MEDIA RA", raAvgBuf, std::to_string(summary.gamesWithAchData) + " jogos com dados RA");

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    // --- Two-column body: Left (Bar Chart + Most Played), Right (Selected Game Inspector) ---
    const float leftW = std::max(360.0f, availW * 0.56f);
    const float rightW = std::max(260.0f, availW - leftW - 18.0f);

    ImGui::BeginChild("stats_left", ImVec2(leftW, 0.0f), false, ImGuiWindowFlags_NoBackground);

    // Crisp ImDrawList horizontal bar chart by system
    ImGui::PushFont(fontBodyBold_);
    ImGui::TextColored(t.accent, "TEMPO POR SISTEMA");
    ImGui::PopFont();
    ImGui::Spacing();

    uint64_t maxSysSec = 1;
    for (const auto& b : summary.bySystem) {
        if (b.totalPlaySeconds > maxSysSec) maxSysSec = b.totalPlaySeconds;
    }

    const float chartH = static_cast<float>(summary.bySystem.size()) * 34.0f + 16.0f;
    const ImVec2 chartMin = ImGui::GetCursorScreenPos();
    const ImVec2 chartMax(chartMin.x + leftW, chartMin.y + chartH);
    ImDrawList* lDraw = ImGui::GetWindowDrawList();
    lDraw->AddRectFilled(chartMin, chartMax, toU32(t.surface), 10.0f);
    lDraw->AddRect(chartMin, chartMax, toU32(t.border), 10.0f, 0, 1.0f);

    float rowY = chartMin.y + 12.0f;
    const float labelColW = 58.0f;
    const float rightMetaW = 128.0f;
    const float barMaxW = std::max(80.0f, leftW - labelColW - rightMetaW - 36.0f);

    for (const auto& b : summary.bySystem) {
        const SystemInfo* sys = findSystemInfo(b.system);
        const std::string sysName = sys ? sys->shortName : "?";
        const ImVec4 sysCol = t.systemColor(b.system);

        ImGui::PushFont(fontSmall_);
        lDraw->AddText(ImVec2(chartMin.x + 14.0f, rowY + 4.0f), toU32(sysCol), sysName.c_str());

        const ImVec2 barMin(chartMin.x + 14.0f + labelColW, rowY + 5.0f);
        const ImVec2 barMax(barMin.x + barMaxW, rowY + 19.0f);
        lDraw->AddRectFilled(barMin, barMax, toU32(t.accent, t.isLight ? 0.14f : 0.10f), 5.0f);

        const float frac = maxSysSec > 0
            ? static_cast<float>(b.totalPlaySeconds) / static_cast<float>(maxSysSec)
            : 0.0f;
        if (b.totalPlaySeconds > 0 && frac > 0.0f) {
            const float fillW = std::max(6.0f, barMaxW * frac);
            lDraw->AddRectFilled(barMin, ImVec2(barMin.x + fillW, barMax.y), toU32(sysCol, 0.92f), 5.0f);
        }

        const std::string meta = formatDuration(b.totalPlaySeconds) + " (" + std::to_string(b.gameCount) + ")";
        lDraw->AddText(ImVec2(barMax.x + 12.0f, rowY + 4.0f), toU32(t.muted), meta.c_str());
        ImGui::PopFont();
        rowY += 34.0f;
    }
    ImGui::Dummy(ImVec2(leftW, chartH + 8.0f));

    // "Mais Jogados" ranking
    ImGui::Spacing();
    ImGui::PushFont(fontBodyBold_);
    ImGui::TextColored(t.accent, "MAIS JOGADOS");
    ImGui::PopFont();
    ImGui::Spacing();

    struct RankRow {
        const GameEntry* entry = nullptr;
        const GameStats* st = nullptr;
        uint64_t playSec = 0;
        uint32_t sessions = 0;
    };
    std::vector<RankRow> ranked;
    ranked.reserve(library_.size());
    for (const auto& e : library_) {
        const GameStats* st = stats_.find(e.system, e.title);
        ranked.push_back({&e, st, st ? st->totalPlaySeconds : 0, st ? st->sessionCount : 0});
    }
    std::sort(ranked.begin(), ranked.end(), [](const RankRow& a, const RankRow& b) {
        if (a.playSec != b.playSec) return a.playSec > b.playSec;
        if (a.sessions != b.sessions) return a.sessions > b.sessions;
        return uiToLower(a.entry->title) < uiToLower(b.entry->title);
    });

    if (statsSelectedKey_.empty() && !ranked.empty()) {
        statsSelectedKey_ = GameStatsStore::makeKey(ranked.front().entry->system, ranked.front().entry->title);
        const GameStats* st = ranked.front().st;
        copyToBuf(statsNotesBuf_, sizeof(statsNotesBuf_), st ? st->notes : "");
    }

    if (ranked.empty()) {
        ImGui::TextDisabled("Nenhum jogo encontrado em %s/. Adicione ROMs para acompanhar estatisticas.", config_.romsDir.c_str());
    } else if (ImGui::BeginTable("stats_ranking_table", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupColumn("Sistema", ImGuiTableColumnFlags_WidthFixed, 58.0f);
        ImGui::TableSetupColumn("Jogo", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Tempo", ImGuiTableColumnFlags_WidthFixed, 78.0f);
        ImGui::TableSetupColumn("Sessoes", ImGuiTableColumnFlags_WidthFixed, 64.0f);
        ImGui::TableHeadersRow();

        for (size_t i = 0; i < ranked.size(); ++i) {
            const auto& r = ranked[i];
            const std::string key = GameStatsStore::makeKey(r.entry->system, r.entry->title);
            const bool isSel = (key == statsSelectedKey_);
            const SystemInfo* sys = findSystemInfo(r.entry->system);

            ImGui::TableNextRow(0, 30.0f);
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(t.systemColor(r.entry->system), "%s", sys ? sys->shortName.c_str() : "?");
            ImGui::TableSetColumnIndex(1);
            ImGui::PushID(static_cast<int>(i));
            std::string display = r.entry->title;
            if (r.st && r.st->favorite) display = "* " + display;
            if (ImGui::Selectable(display.c_str(), isSel, ImGuiSelectableFlags_SpanAllColumns)) {
                statsSelectedKey_ = key;
                copyToBuf(statsNotesBuf_, sizeof(statsNotesBuf_), r.st ? r.st->notes : "");
            }
            ImGui::PopID();
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(formatDuration(r.playSec).c_str());
            ImGui::TableSetColumnIndex(3);
            ImGui::Text("%u", r.sessions);
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();

    ImGui::SameLine(0, 18.0f);

    // --- Selected Game Inspector ---
    ImGui::BeginChild("stats_inspector", ImVec2(rightW, 0.0f), true);
    ImGui::SetCursorPos(ImVec2(14.0f, 12.0f));
    ImGui::PushFont(fontBodyBold_);
    ImGui::TextColored(t.accent, "DETALHES DO JOGO");
    ImGui::PopFont();
    ImGui::Separator();
    ImGui::Spacing();

    const GameEntry* selEntry = nullptr;
    for (const auto& e : library_) {
        if (GameStatsStore::makeKey(e.system, e.title) == statsSelectedKey_) {
            selEntry = &e;
            break;
        }
    }

    if (!selEntry) {
        ImGui::SetCursorPosX(14.0f);
        ImGui::TextDisabled("Selecione um jogo no ranking para editar favorito, nota, status e observacoes.");
    } else {
        const SystemInfo* selSys = findSystemInfo(selEntry->system);
        const GameStats* st = stats_.find(selEntry->system, selEntry->title);
        const bool isFav = st && st->favorite;
        const int curRating = st ? st->rating : 0;
        const GamePlayStatus curStatus = st ? st->status : GamePlayStatus::Backlog;

        ImGui::Indent(10.0f);
        ImGui::PushFont(fontBodyBold_);
        ImGui::TextWrapped("%s", selEntry->title.c_str());
        ImGui::PopFont();
        ImGui::TextColored(t.systemColor(selEntry->system), "%s", selSys ? selSys->displayName.c_str() : "?");
        ImGui::Spacing();

        ImGui::TextDisabled("Tempo total: %s", formatDuration(st ? st->totalPlaySeconds : 0).c_str());
        ImGui::TextDisabled("Sessoes: %u  |  Ultima vez: %s", st ? st->sessionCount : 0u, formatRelativeDate(st ? st->lastPlayedEpoch : 0).c_str());
        if (st && st->achTotal > 0) {
            ImGui::TextColored(t.success, "RA: %u / %u (%.0f%%)", st->achUnlocked, st->achTotal, st->achievementPercent());
        }
        if (st && st->avgFps > 0.1) {
            ImGui::TextDisabled("FPS Medio: %.1f  (min %.1f / max %.1f)", st->avgFps, st->minFps, st->maxFps);
        }

        ImGui::Spacing();
        if (ImGui::Button(isFav ? "Remover dos Favoritos" : "Marcar como Favorito", ImVec2(200, 30))) {
            stats_.toggleFavorite(selEntry->system, selEntry->title);
            stats_.save("stats.ini");
        }

        ImGui::Spacing();
        ImGui::TextDisabled("Avaliacao (%d/5):", curRating);
        for (int star = 0; star <= 5; ++star) {
            if (star > 0) ImGui::SameLine(0, 4.0f);
            char sLbl[16];
            std::snprintf(sLbl, sizeof(sLbl), "%d##star", star);
            const bool active = (curRating == star);
            if (active) {
                ImGui::PushStyleColor(ImGuiCol_Button, t.accent);
                ImGui::PushStyleColor(ImGuiCol_Text, t.onAccent);
            }
            if (ImGui::Button(sLbl, ImVec2(32, 26))) {
                stats_.setRating(selEntry->system, selEntry->title, star);
                stats_.save("stats.ini");
            }
            if (active) {
                ImGui::PopStyleColor(2);
            }
        }

        ImGui::Spacing();
        constexpr const char* kStatusItems[] = {"Backlog", "Jogando", "Zerado", "Platinado", "Pausado"};
        int statusIdx = std::clamp(static_cast<int>(curStatus), 0, 4);
        ImGui::SetNextItemWidth(200.0f);
        if (ImGui::Combo("Status", &statusIdx, kStatusItems, 5)) {
            stats_.setStatus(selEntry->system, selEntry->title, static_cast<GamePlayStatus>(statusIdx));
            stats_.save("stats.ini");
        }

        ImGui::Spacing();
        ImGui::TextDisabled("Anotacoes:");
        ImGui::InputTextMultiline("##stats_notes", statsNotesBuf_, sizeof(statsNotesBuf_), ImVec2(rightW - 36.0f, 96.0f));
        if (ImGui::Button("Salvar Nota", ImVec2(130, 30))) {
            stats_.setNotes(selEntry->system, selEntry->title, statsNotesBuf_);
            stats_.save("stats.ini");
            ra_.pushToast("Nota salva", selEntry->title, 2.5, false);
        }
        ImGui::Unindent(10.0f);
    }

    ImGui::EndChild();
    ImGui::EndChild();
}

void App::renderLogTab() {
    const ThemeTokens t = buildThemeTokens(config_);
    ImGui::SetCursorPos(ImVec2(36.0f, 26.0f));
    ImGui::BeginChild("log_inner", ImVec2(ImGui::GetContentRegionAvail().x - 36.0f, ImGui::GetContentRegionAvail().y - 28.0f), false, ImGuiWindowFlags_NoBackground);

    ImGui::PushFont(fontBrand_);
    ImGui::TextColored(t.accent, "LOG DE EVENTOS");
    ImGui::PopFont();
    ImGui::SameLine(0, 20.0f);
    if (ImGui::Button("Limpar", ImVec2(90, 28))) {
        std::lock_guard<std::mutex> lock(logMutex_);
        logs_.clear();
    }
    ImGui::Spacing();
    ImGui::Separator();
    if (ImGui::BeginChild("log_scroll", ImVec2(0, 0), true)) {
        std::lock_guard<std::mutex> lock(logMutex_);
        for (const auto& line : logs_) {
            ImGui::TextUnformatted(line.c_str());
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
            ImGui::SetScrollHereY(1.0f);
        }
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

void App::renderUi(int winW, int winH) {
    const float w = static_cast<float>(winW);
    const float h = static_cast<float>(winH);
    const float topBarH = 70.0f;
    const UiLayout layout = clampUiLayout(config_.uiLayout);
    const bool horizNav = layoutUsesHorizontalNav(layout);

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                                   ImGuiWindowFlags_NoScrollWithMouse;

    ImGui::Begin("RetroHubEmuMain", nullptr, flags);

    renderTopBar(w, topBarH);

    float stageX = 0.0f;
    float stageY = topBarH;
    float stageW = w;
    float stageH = h - topBarH;

    if (horizNav) {
        const float navBarH = 44.0f;
        ImGui::SetCursorPos(ImVec2(0.0f, topBarH));
        renderHorizontalNavBar(w, navBarH);
        stageY = topBarH + navBarH;
        stageH = h - stageY;
    } else {
        const float effectiveSidebarW = (layout == UiLayout::SwissAtelier)
            ? 196.0f
            : std::clamp(config_.sidebarWidth, 200.0f, 300.0f);
        ImGui::SetCursorPos(ImVec2(0.0f, topBarH));
        renderSidebar(effectiveSidebarW, h - topBarH);
        stageX = effectiveSidebarW;
        stageW = w - effectiveSidebarW;
    }

    ImGui::SetCursorPos(ImVec2(stageX, stageY));
    ImGui::BeginChild("main_stage", ImVec2(stageW, stageH), false,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (activeTab_ == 0) renderLibraryTab();
    else if (activeTab_ == 1) renderRetroAchievementsTab();
    else if (activeTab_ == 2) renderCoresTab();
    else if (activeTab_ == 3) renderCustomizeTab();
    else if (activeTab_ == 4) renderSettingsTab();
    else if (activeTab_ == 6) renderStatsTab();
    else renderLogTab();
    ImGui::EndChild();

    ImGui::End();
}

void App::renderFpsOverlay() {
    const ThemeTokens t = buildThemeTokens(config_);
    const ImVec4 pillBg(t.bg.x, t.bg.y, t.bg.z, t.isLight ? 0.88f : 0.78f);

    const double fps = host_.currentFps();
    const double frameMs = host_.lastFrameTimeMs();

    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.1f FPS  |  %.2f ms", fps, frameMs);

    ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_Always);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBackground;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    if (ImGui::Begin("##fps_overlay", nullptr, flags)) {
        ImGui::PushFont(fontSmall_);
        const ImVec2 txtSz = ImGui::CalcTextSize(buf);
        const float padX = 14.0f;
        const float padY = 6.0f;
        const float dotArea = 14.0f;
        const float pillW = txtSz.x + padX * 2.0f + dotArea;
        const float pillH = txtSz.y + padY * 2.0f;
        const float rounding = pillH * 0.5f;

        const ImVec2 pMin = ImGui::GetCursorScreenPos();
        const ImVec2 pMax(pMin.x + pillW, pMin.y + pillH);
        ImDrawList* draw = ImGui::GetWindowDrawList();

        draw->AddRectFilled(pMin, pMax, toU32(pillBg), rounding);
        draw->AddRect(pMin, pMax, toU32(t.borderStrong), rounding, 0, 1.2f);
        draw->AddCircleFilled(ImVec2(pMin.x + padX + 3.0f, pMin.y + pillH * 0.5f), 3.2f, toU32(t.accent));
        draw->AddText(ImVec2(pMin.x + padX + dotArea, pMin.y + padY), toU32(t.text), buf);

        ImGui::Dummy(ImVec2(pillW, pillH));
        ImGui::PopFont();
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void App::renderToasts(int winW, double dt) {
    const ThemeTokens t = buildThemeTokens(config_);

    auto dlNotes = downloader_.takeNotifications();
    for (auto& n : dlNotes) {
        activeToasts_.push_back({n.title, n.subtitle, 4.5, n.isError});
    }
    auto incoming = ra_.takeToasts();
    for (auto& toast : incoming) {
        activeToasts_.push_back(std::move(toast));
    }

    const bool uiVisible = (showMenu_ || !host_.isGameLoaded());
    float yOffset = (uiVisible && layoutUsesHorizontalNav(clampUiLayout(config_.uiLayout))) ? 124.0f : 82.0f;
    for (auto it = activeToasts_.begin(); it != activeToasts_.end();) {
        it->remainingSeconds -= dt;
        if (it->remainingSeconds <= 0.0) {
            it = activeToasts_.erase(it);
            continue;
        }

        const float width = 340.0f;
        ImGui::SetNextWindowPos(ImVec2(static_cast<float>(winW) - width - 22.0f, yOffset), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(width, 0));
        ImGui::SetNextWindowBgAlpha(0.97f);

        const std::string winId = "##toast_" + std::to_string(reinterpret_cast<uintptr_t>(&(*it)));
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
        ImGui::PushStyleColor(ImGuiCol_WindowBg, t.surface);
        ImGui::PushStyleColor(ImGuiCol_Border, t.border);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 10));
        if (ImGui::Begin(winId.c_str(), nullptr, flags)) {
            const ImVec4 stripeCol = it->isError ? t.danger : t.accent;
            const ImVec2 pMin = ImGui::GetWindowPos();
            const ImVec2 pMax(pMin.x + 4.0f, pMin.y + ImGui::GetWindowHeight());
            ImGui::GetWindowDrawList()->AddRectFilled(pMin, pMax, toU32(stripeCol), 2.0f);

            ImGui::Indent(6.0f);
            ImGui::PushFont(fontBodyBold_);
            ImGui::TextColored(stripeCol, "%s", it->title.c_str());
            ImGui::PopFont();
            if (!it->subtitle.empty()) {
                ImGui::PushFont(fontSmall_);
                ImGui::TextWrapped("%s", it->subtitle.c_str());
                ImGui::PopFont();
            }
            ImGui::Unindent(6.0f);
            yOffset += ImGui::GetWindowHeight() + 10.0f;
        }
        ImGui::End();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
        ++it;
    }
}

int App::run() {
    auto lastTime = std::chrono::steady_clock::now();

    while (running_) {
        const auto now = std::chrono::steady_clock::now();
        const double dt = std::chrono::duration<double>(now - lastTime).count();
        lastTime = now;

        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL2_ProcessEvent(&event);
            if (event.type == SDL_QUIT) {
                running_ = false;
            } else if (event.type == SDL_CONTROLLERDEVICEADDED || event.type == SDL_CONTROLLERDEVICEREMOVED) {
                updateController(true);
            } else if (capturingKeyboard_) {
                if (event.type == SDL_KEYDOWN && !event.key.repeat) {
                    if (event.key.keysym.sym == SDLK_ESCAPE) {
                        capturingKeyboard_ = false;
                    } else if (captureButtonIdx_ < kRetroButtonCount) {
                        config_.controls.keyScancodes[captureButtonIdx_] = static_cast<int>(event.key.keysym.scancode);
                        capturingKeyboard_ = false;
                    }
                }
            } else if (capturingGamepad_) {
                if (event.type == SDL_KEYDOWN && !event.key.repeat) {
                    if (event.key.keysym.sym == SDLK_ESCAPE) {
                        capturingGamepad_ = false;
                    }
                } else if (event.type == SDL_CONTROLLERBUTTONDOWN && captureButtonIdx_ < kRetroButtonCount) {
                    config_.controls.padButtons[captureButtonIdx_] = static_cast<int>(event.cbutton.button);
                    capturingGamepad_ = false;
                } else if (event.type == SDL_CONTROLLERAXISMOTION && captureButtonIdx_ < kRetroButtonCount) {
                    if (event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT && event.caxis.value > 16000) {
                        config_.controls.padButtons[captureButtonIdx_] = kPadBindTriggerLeft;
                        capturingGamepad_ = false;
                    } else if (event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT && event.caxis.value > 16000) {
                        config_.controls.padButtons[captureButtonIdx_] = kPadBindTriggerRight;
                        capturingGamepad_ = false;
                    }
                }
            } else if (event.type == SDL_KEYDOWN && !event.key.repeat) {
                const SDL_Keycode key = event.key.keysym.sym;
                if (key == SDLK_F1 || (key == SDLK_ESCAPE && host_.isGameLoaded())) {
                    showMenu_ = !showMenu_;
                } else if (key == SDLK_F2 && host_.isGameLoaded()) {
                    host_.resetGame();
                    ra_.reset();
                } else if (key == SDLK_F11) {
                    fullscreen_ = !fullscreen_;
                    SDL_SetWindowFullscreen(window_, fullscreen_ ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                }
            }
        }

        if (host_.isGameLoaded() && !showMenu_ && !paused_) {
            host_.runFrame();
            ra_.doFrame();
            if (sessionActive_ && activeSystem_ && !activeGameTitle_.empty()) {
                sessionFpsAccumTimer_ += dt;
                if (sessionFpsAccumTimer_ >= 1.0) {
                    sessionFpsAccumTimer_ = 0.0;
                    const double fps = host_.currentFps();
                    if (fps > 0.1) {
                        sessionFpsSum_ += fps;
                        ++sessionFpsSamples_;
                        if (sessionFpsSamples_ == 1 || fps < sessionMinFps_) sessionMinFps_ = fps;
                        if (sessionFpsSamples_ == 1 || fps > sessionMaxFps_) sessionMaxFps_ = fps;
                    }
                }
                if (ra_.isGameLoaded()) {
                    achSyncTimer_ += dt;
                    if (achSyncTimer_ >= 2.0) {
                        achSyncTimer_ = 0.0;
                        const auto achs = ra_.getAchievements();
                        uint32_t unlocked = 0;
                        for (const auto& a : achs) {
                            if (a.unlocked) ++unlocked;
                        }
                        const uint32_t total = static_cast<uint32_t>(achs.size());
                        if (unlocked != lastSyncedAchUnlocked_ || total != lastSyncedAchTotal_) {
                            stats_.updateAchievements(activeSystem_->id, activeGameTitle_, unlocked, total);
                            lastSyncedAchUnlocked_ = unlocked;
                            lastSyncedAchTotal_ = total;
                        }
                    }
                }
            }
        } else {
            ra_.idle();
        }
        saveConfigIfTokenChanged();

        uploadVideoTexture();

        int winW = 0, winH = 0;
        SDL_GL_GetDrawableSize(window_, &winW, &winH);
        renderVideoBackground(winW, winH);

        ImGui_ImplOpenGL2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        if (showMenu_ || !host_.isGameLoaded()) {
            renderUi(winW, winH);
        } else if (config_.showFpsOverlay) {
            renderFpsOverlay();
        }
        renderToasts(winW, dt);

        ImGui::Render();
        ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
        SDL_GL_SwapWindow(window_);
    }

    return 0;
}

} // namespace retrohub
