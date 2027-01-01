#include "app.hpp"

#include <imgui.h>
#include <imgui_impl_opengl2.h>
#include <imgui_impl_sdl2.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace retrohub {

namespace {

constexpr const char* kThemePresetNames[] = {
    "Obsidiana & Ouro",
    "Esmeralda Imperial",
    "Safira & Cobre",
    "Ametista Real",
    "Rubi & Bronze",
    "Personalizado",
};

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

void copyToBuf(char* dst, size_t dstSize, const std::string& src) {
    if (dstSize == 0) return;
    std::strncpy(dst, src.c_str(), dstSize - 1);
    dst[dstSize - 1] = '\0';
}

ImVec4 hexToColor(const std::string& hex, float alpha = 1.0f) {
    unsigned int r = 200, g = 169, b = 110;
    if (hex.size() == 7 && hex[0] == '#') {
        std::sscanf(hex.c_str(), "#%02x%02x%02x", &r, &g, &b);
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

ImVec4 shiftColor(const ImVec4& c, float delta, float alpha = -1.0f) {
    return ImVec4(
        std::clamp(c.x + delta, 0.0f, 1.0f),
        std::clamp(c.y + delta, 0.0f, 1.0f),
        std::clamp(c.z + delta, 0.0f, 1.0f),
        alpha >= 0.0f ? alpha : c.w
    );
}

ImVec4 systemAccentColor(SystemId id) {
    switch (id) {
        case SystemId::SNES: return ImVec4(0.65f, 0.48f, 0.96f, 1.0f); // Ametista / Lavanda
        case SystemId::GBA:  return ImVec4(0.32f, 0.65f, 0.98f, 1.0f); // Safira / Cobalto
        case SystemId::PS2:  return ImVec4(0.20f, 0.80f, 0.64f, 1.0f); // Esmeralda / Turquesa
        case SystemId::N3DS: return ImVec4(0.92f, 0.39f, 0.49f, 1.0f); // Rubi / Coral
        default:             return ImVec4(0.78f, 0.66f, 0.43f, 1.0f); // Champagne Gold
    }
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

} // namespace

App::App(const std::filesystem::path& configPath, const std::filesystem::path& initialRom)
    : configPath_(configPath), initialRom_(initialRom) {
    config_ = AppConfig::load(configPath_);
}

App::~App() {
    stopGame();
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

void App::appendLog(const std::string& line) {
    std::lock_guard<std::mutex> lock(logMutex_);
    logs_.push_back(line);
    if (logs_.size() > 300) {
        logs_.erase(logs_.begin(), logs_.begin() + 50);
    }
}

void App::applyTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    ImGuiIO& io = ImGui::GetIO();

    io.FontGlobalScale = std::clamp(config_.uiScale, 0.85f, 1.40f);

    const float r = std::clamp(config_.uiRounding, 0.0f, 16.0f);
    style.WindowRounding = r;
    style.FrameRounding = std::max(0.0f, r - 2.0f);
    style.ChildRounding = r;
    style.GrabRounding = std::max(0.0f, r - 2.0f);
    style.TabRounding = std::max(0.0f, r - 2.0f);
    style.PopupRounding = r;
    style.ScrollbarRounding = r;
    style.WindowBorderSize = config_.borderThickness;
    style.ChildBorderSize = config_.borderThickness;
    style.FrameBorderSize = config_.borderThickness > 0.0f ? 0.5f : 0.0f;
    style.WindowPadding = ImVec2(14, 12);
    style.FramePadding = ImVec2(10, 6);
    style.ItemSpacing = ImVec2(10, 8);

    const ImVec4 bg = hexToColor(config_.colorBg, 1.0f);
    const ImVec4 panel = hexToColor(config_.colorPanel, config_.panelOpacity);
    const ImVec4 accent = hexToColor(config_.colorAccent, 1.0f);
    const ImVec4 secondary = hexToColor(config_.colorSecondary, 1.0f);
    const ImVec4 text = hexToColor(config_.colorText, 1.0f);
    const ImVec4 textMuted = ImVec4(text.x * 0.72f, text.y * 0.70f, text.z * 0.66f, 0.82f);
    const ImVec4 border = ImVec4(accent.x, accent.y, accent.z, 0.24f);

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = text;
    colors[ImGuiCol_TextDisabled] = textMuted;
    colors[ImGuiCol_WindowBg] = bg;
    colors[ImGuiCol_ChildBg] = panel;
    colors[ImGuiCol_PopupBg] = shiftColor(panel, 0.02f, 0.98f);
    colors[ImGuiCol_Border] = border;
    colors[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.30f);

    colors[ImGuiCol_FrameBg] = shiftColor(panel, 0.045f, 1.0f);
    colors[ImGuiCol_FrameBgHovered] = shiftColor(panel, 0.085f, 1.0f);
    colors[ImGuiCol_FrameBgActive] = shiftColor(panel, 0.11f, 1.0f);

    colors[ImGuiCol_TitleBg] = bg;
    colors[ImGuiCol_TitleBgActive] = shiftColor(panel, 0.02f, 1.0f);
    colors[ImGuiCol_MenuBarBg] = panel;

    colors[ImGuiCol_Button] = ImVec4(accent.x, accent.y, accent.z, 0.22f);
    colors[ImGuiCol_ButtonHovered] = ImVec4(accent.x, accent.y, accent.z, 0.40f);
    colors[ImGuiCol_ButtonActive] = ImVec4(accent.x, accent.y, accent.z, 0.58f);

    colors[ImGuiCol_Header] = ImVec4(accent.x, accent.y, accent.z, 0.20f);
    colors[ImGuiCol_HeaderHovered] = ImVec4(accent.x, accent.y, accent.z, 0.34f);
    colors[ImGuiCol_HeaderActive] = ImVec4(accent.x, accent.y, accent.z, 0.48f);

    colors[ImGuiCol_Separator] = ImVec4(accent.x, accent.y, accent.z, 0.22f);
    colors[ImGuiCol_SeparatorHovered] = accent;
    colors[ImGuiCol_SeparatorActive] = accent;

    colors[ImGuiCol_CheckMark] = accent;
    colors[ImGuiCol_SliderGrab] = accent;
    colors[ImGuiCol_SliderGrabActive] = secondary;

    colors[ImGuiCol_Tab] = shiftColor(panel, 0.03f, 0.95f);
    colors[ImGuiCol_TabHovered] = ImVec4(accent.x, accent.y, accent.z, 0.38f);
    colors[ImGuiCol_TabSelected] = ImVec4(accent.x, accent.y, accent.z, 0.52f);

    colors[ImGuiCol_PlotHistogram] = accent;
    colors[ImGuiCol_PlotHistogramHovered] = secondary;
    colors[ImGuiCol_TableHeaderBg] = shiftColor(panel, 0.04f, 1.0f);
    colors[ImGuiCol_TableBorderLight] = ImVec4(accent.x, accent.y, accent.z, 0.12f);
    colors[ImGuiCol_TableBorderStrong] = ImVec4(accent.x, accent.y, accent.z, 0.26f);
    colors[ImGuiCol_TableRowBgAlt] = ImVec4(1.0f, 1.0f, 1.0f, 0.025f);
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

    window_ = SDL_CreateWindow(
        "RetroHubEmu - Obsidiana & Ouro | SNES | GBA | PS2 | 3DS",
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        config_.windowWidth,
        config_.windowHeight,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI
    );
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
    SDL_GL_SetSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    applyTheme();

    ImGui_ImplSDL2_InitForOpenGL(window_, glContext_);
    ImGui_ImplOpenGL2_Init();

    glGenTextures(1, &videoTexture_);
    glBindTexture(GL_TEXTURE_2D, videoTexture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // Populate UI buffers from config
    copyToBuf(raUserBuf_, sizeof(raUserBuf_), config_.raUsername);
    copyToBuf(raHostBuf_, sizeof(raHostBuf_), config_.raHost);
    copyToBuf(romsDirBuf_, sizeof(romsDirBuf_), config_.romsDir);
    copyToBuf(coresDirBuf_, sizeof(coresDirBuf_), config_.coresDir);
    copyToBuf(systemDirBuf_, sizeof(systemDirBuf_), config_.systemDir);
    copyToBuf(savesDirBuf_, sizeof(savesDirBuf_), config_.savesDir);
    lastSavedToken_ = config_.raToken;

    // Ensure directories exist
    std::error_code ec;
    for (const auto& sys : getSupportedSystems()) {
        std::filesystem::create_directories(std::filesystem::path(config_.romsDir) / sys.romSubdir, ec);
    }
    std::filesystem::create_directories(config_.coresDir, ec);
    std::filesystem::create_directories(config_.systemDir, ec);
    std::filesystem::create_directories(config_.savesDir, ec);

    // Wire libretro host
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

    // Wire RetroAchievements client
    ra_.setReadMemoryCallback([this](uint32_t address, uint8_t* buffer, uint32_t numBytes) {
        return host_.readMemory(address, buffer, numBytes);
    });
    ra_.setLogCallback([this](const std::string& line) {
        appendLog(line);
    });
    ra_.setResetGameCallback([this]() {
        host_.resetGame();
    });
    ra_.setHost(config_.raHost);
    ra_.setHardcoreEnabled(config_.raHardcore);

    if (config_.raEnabled && config_.raAutoLogin && !config_.raUsername.empty() && !config_.raToken.empty()) {
        ra_.loginWithToken(config_.raUsername, config_.raToken);
    }

    updateController();
    rescanLibrary();
    appendLog("RetroHubEmu iniciado. Tema: " + std::string(kThemePresetNames[std::clamp(config_.themePreset, 0, 5)]));

    if (!initialRom_.empty()) {
        launchGame(initialRom_);
    }

    return true;
}

void App::rescanLibrary() {
    library_ = scanRomLibrary(config_.romsDir, SystemId::Unknown);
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

void App::updateController() {
    if (controller_) {
        if (SDL_GameControllerGetAttached(controller_)) {
            return;
        }
        SDL_GameControllerClose(controller_);
        controller_ = nullptr;
    }
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (SDL_IsGameController(i)) {
            controller_ = SDL_GameControllerOpen(i);
            if (controller_) {
                appendLog(std::string("Controle conectado: ") + SDL_GameControllerName(controller_));
                break;
            }
        }
    }
}

int16_t App::pollInputState(unsigned port, unsigned device, unsigned /*index*/, unsigned id) {
    if (port != 0 || device != RETRO_DEVICE_JOYPAD) {
        return 0;
    }
    if (showMenu_) {
        return 0;
    }

    const Uint8* keys = SDL_GetKeyboardState(nullptr);
    auto checkKey = [&](SDL_Scancode sc) { return keys && keys[sc] != 0; };
    auto checkPad = [&](SDL_GameControllerButton btn) {
        return controller_ && SDL_GameControllerGetButton(controller_, btn) != 0;
    };

    switch (id) {
        case RETRO_DEVICE_ID_JOYPAD_UP:     return (checkKey(SDL_SCANCODE_UP) || checkKey(SDL_SCANCODE_W) || checkPad(SDL_CONTROLLER_BUTTON_DPAD_UP)) ? 1 : 0;
        case RETRO_DEVICE_ID_JOYPAD_DOWN:   return (checkKey(SDL_SCANCODE_DOWN) || checkKey(SDL_SCANCODE_S) || checkPad(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) ? 1 : 0;
        case RETRO_DEVICE_ID_JOYPAD_LEFT:   return (checkKey(SDL_SCANCODE_LEFT) || checkKey(SDL_SCANCODE_A) || checkPad(SDL_CONTROLLER_BUTTON_DPAD_LEFT)) ? 1 : 0;
        case RETRO_DEVICE_ID_JOYPAD_RIGHT:  return (checkKey(SDL_SCANCODE_RIGHT) || checkKey(SDL_SCANCODE_D) || checkPad(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) ? 1 : 0;
        case RETRO_DEVICE_ID_JOYPAD_A:      return (checkKey(SDL_SCANCODE_X) || checkPad(SDL_CONTROLLER_BUTTON_B)) ? 1 : 0;
        case RETRO_DEVICE_ID_JOYPAD_B:      return (checkKey(SDL_SCANCODE_Z) || checkPad(SDL_CONTROLLER_BUTTON_A)) ? 1 : 0;
        case RETRO_DEVICE_ID_JOYPAD_X:      return (checkKey(SDL_SCANCODE_C) || checkPad(SDL_CONTROLLER_BUTTON_Y)) ? 1 : 0;
        case RETRO_DEVICE_ID_JOYPAD_Y:      return (checkKey(SDL_SCANCODE_V) || checkPad(SDL_CONTROLLER_BUTTON_X)) ? 1 : 0;
        case RETRO_DEVICE_ID_JOYPAD_L:      return (checkKey(SDL_SCANCODE_Q) || checkPad(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) ? 1 : 0;
        case RETRO_DEVICE_ID_JOYPAD_R:      return (checkKey(SDL_SCANCODE_E) || checkPad(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) ? 1 : 0;
        case RETRO_DEVICE_ID_JOYPAD_START:  return (checkKey(SDL_SCANCODE_RETURN) || checkPad(SDL_CONTROLLER_BUTTON_START)) ? 1 : 0;
        case RETRO_DEVICE_ID_JOYPAD_SELECT: return (checkKey(SDL_SCANCODE_RSHIFT) || checkKey(SDL_SCANCODE_BACKSPACE) || checkPad(SDL_CONTROLLER_BUTTON_BACK)) ? 1 : 0;
        default: return 0;
    }
}

void App::launchGame(const std::filesystem::path& romPath) {
    lastError_.clear();
    const SystemInfo* sys = detectSystemForExtension(romPath);
    if (!sys) {
        lastError_ = "Extensao de ROM nao reconhecida para SNES/GBA/PS2/3DS: " + romPath.extension().string();
        appendLog(lastError_);
        ra_.pushToast("Erro ao abrir ROM", lastError_, 4.5, true);
        return;
    }

    const auto corePath = findCoreBinary(*sys, config_.coresDir);
    if (corePath.empty()) {
        lastError_ = "Core libretro ausente para " + sys->displayName + ". Coloque um core em " + config_.coresDir + "/ (" + sys->coreCandidates.front() + coreSharedLibExtension() + ").";
        appendLog(lastError_);
        ra_.pushToast("Core nao encontrado", sys->shortName + ": " + sys->coreCandidates.front() + coreSharedLibExtension(), 5.5, true);
        return;
    }

    stopGame();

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
    const ImVec2 center(pos.x + radius + 2.0f, pos.y + radius + 2.0f);
    ImDrawList* draw = ImGui::GetWindowDrawList();

    const ImVec4 accent = hexToColor(config_.colorAccent);
    const ImVec4 track(accent.x, accent.y, accent.z, 0.16f);
    const ImU32 colTrack = ImGui::ColorConvertFloat4ToU32(track);
    const ImU32 colArc = ImGui::ColorConvertFloat4ToU32(accent);
    const ImU32 colText = ImGui::ColorConvertFloat4ToU32(hexToColor(config_.colorText));

    draw->AddCircle(center, radius, colTrack, 40, 4.0f);
    if (progress > 0.001f) {
        const float start = -3.14159265f * 0.5f;
        const float end = start + progress * 2.0f * 3.14159265f;
        draw->PathArcTo(center, radius, start, end, 40);
        draw->PathStroke(colArc, false, 4.5f);
    }

    const ImVec2 textSize = ImGui::CalcTextSize(label);
    draw->AddText(ImVec2(center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f), colText, label);
    ImGui::Dummy(ImVec2((radius + 2.0f) * 2.0f, (radius + 2.0f) * 2.0f));
}

void App::renderLibraryTab() {
    const ImVec4 accent = hexToColor(config_.colorAccent);
    const ImVec4 secondary = hexToColor(config_.colorSecondary);
    const ImVec4 success = hexToColor(config_.colorSuccess);
    const ImVec4 warning = hexToColor(config_.colorWarning);
    const ImVec4 danger = hexToColor(config_.colorDanger);

    // Elegant header summary strip
    int coresReady = 0;
    for (const auto& sys : getSupportedSystems()) {
        if (!findCoreBinary(sys, config_.coresDir).empty()) ++coresReady;
    }

    ImGui::BeginChild("lib_header", ImVec2(0, 68), true);
    ImGui::TextColored(accent, "COLECAO MULTI-SISTEMA");
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 190.0f);
    if (ra_.isLoggedIn()) {
        ImGui::TextColored(success, "RA Conectado (%u pts)", ra_.userScore());
    } else {
        ImGui::TextColored(warning, "RA Desconectado");
    }

    ImGui::Text("%zu jogos encontrados  |", library_.size());
    ImGui::SameLine();
    ImGui::TextColored(coresReady == 4 ? success : warning, "%d/4 cores instalados", coresReady);
    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();
    ImGui::TextColored(secondary, "Tema: %s", kThemePresetNames[std::clamp(config_.themePreset, 0, 5)]);
    ImGui::EndChild();

    ImGui::Spacing();

    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 120.0f);
    ImGui::InputTextWithHint("##search", "Buscar jogo na biblioteca...", searchBuf_, sizeof(searchBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Atualizar", ImVec2(110, 0))) {
        rescanLibrary();
    }

    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 120.0f);
    ImGui::InputTextWithHint("##customrom", "Abrir ROM diretamente (.sfc, .gba, .iso, .chd, .3ds, ...)", customRomBuf_, sizeof(customRomBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Abrir ROM", ImVec2(110, 0))) {
        if (customRomBuf_[0] != '\0') {
            launchGame(std::filesystem::path(customRomBuf_));
        }
    }

    if (!lastError_.empty()) {
        ImGui::TextColored(danger, "%s", lastError_.c_str());
    }

    ImGui::Separator();

    const std::string needle = toLowerCopy(searchBuf_);
    int shown = 0;
    const ImGuiTableFlags tFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                   ImGuiTableFlags_ScrollY | (config_.compactTable ? ImGuiTableFlags_PadOuterX : ImGuiTableFlags_None);
    if (ImGui::BeginTable("roms_table", 5, tFlags)) {
        ImGui::TableSetupColumn("Sistema", ImGuiTableColumnFlags_WidthFixed, 86.0f);
        ImGui::TableSetupColumn("Jogo", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Tamanho", ImGuiTableColumnFlags_WidthFixed, 90.0f);
        ImGui::TableSetupColumn("Core", ImGuiTableColumnFlags_WidthFixed, 98.0f);
        ImGui::TableSetupColumn("Acao", ImGuiTableColumnFlags_WidthFixed, 84.0f);
        ImGui::TableHeadersRow();

        for (size_t i = 0; i < library_.size(); ++i) {
            const auto& entry = library_[i];
            if (filterSystem_ != SystemId::Unknown && entry.system != filterSystem_) {
                continue;
            }
            if (!needle.empty() && toLowerCopy(entry.title).find(needle) == std::string::npos) {
                continue;
            }
            const SystemInfo* sys = findSystemInfo(entry.system);
            const bool coreOk = sys && !findCoreBinary(*sys, config_.coresDir).empty();
            const ImVec4 sysCol = systemAccentColor(entry.system);

            ImGui::TableNextRow(0, config_.compactTable ? 22.0f : 32.0f);
            ImGui::TableSetColumnIndex(0);
            if (config_.showSystemBadges) {
                ImGui::TextColored(sysCol, "● %s", sys ? sys->shortName.c_str() : "?");
            } else {
                ImGui::TextUnformatted(sys ? sys->shortName.c_str() : "?");
            }
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(entry.title.c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::TextDisabled("%s", formatFileSize(entry.sizeBytes).c_str());
            ImGui::TableSetColumnIndex(3);
            if (coreOk) {
                ImGui::TextColored(success, "Pronto");
            } else {
                ImGui::TextColored(warning, "Sem core");
            }
            ImGui::TableSetColumnIndex(4);
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Button("Jogar", ImVec2(-1, 0))) {
                launchGame(entry.romPath);
            }
            ImGui::PopID();
            ++shown;
        }
        ImGui::EndTable();
    }

    if (shown == 0) {
        ImGui::Spacing();
        ImGui::TextColored(accent, "Sua galeria esta vazia.");
        ImGui::TextWrapped("Coloque suas ROMs em '%s/snes', '%s/gba', '%s/ps2' e '%s/3ds' e clique em 'Atualizar'.",
                           config_.romsDir.c_str(), config_.romsDir.c_str(),
                           config_.romsDir.c_str(), config_.romsDir.c_str());
    }
}

void App::renderRetroAchievementsTab() {
    const ImVec4 accent = hexToColor(config_.colorAccent);
    const ImVec4 secondary = hexToColor(config_.colorSecondary);
    const ImVec4 success = hexToColor(config_.colorSuccess);
    const ImVec4 warning = hexToColor(config_.colorWarning);

    ImGui::TextColored(accent, "RETROACHIEVEMENTS");
    ImGui::Text("Status: %s", ra_.statusText().c_str());

    if (ImGui::Checkbox("Ativar RetroAchievements", &config_.raEnabled)) {
        config_.save(configPath_);
    }
    ImGui::SameLine();
    bool hardcore = ra_.isHardcoreEnabled();
    if (ImGui::Checkbox("Modo Hardcore", &hardcore)) {
        config_.raHardcore = hardcore;
        ra_.setHardcoreEnabled(hardcore);
        config_.save(configPath_);
    }

    ImGui::Separator();

    if (!ra_.isLoggedIn()) {
        ImGui::Text("Entrar na sua conta RetroAchievements:");
        ImGui::InputText("Usuario", raUserBuf_, sizeof(raUserBuf_));
        ImGui::InputText("Senha", raPassBuf_, sizeof(raPassBuf_), ImGuiInputTextFlags_Password);
        ImGui::BeginDisabled(ra_.isLoginPending());
        if (ImGui::Button(ra_.isLoginPending() ? "Conectando..." : "Entrar")) {
            config_.raUsername = raUserBuf_;
            ra_.loginWithPassword(raUserBuf_, raPassBuf_);
            std::memset(raPassBuf_, 0, sizeof(raPassBuf_));
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled("A senha nunca e gravada em disco; apenas o token de sessao e salvo em config.ini.");
    } else {
        ImGui::TextColored(success, "● Conectado: %s", ra_.username().c_str());
        ImGui::SameLine();
        ImGui::TextColored(accent, "| %u pontos", ra_.userScore());
        ImGui::SameLine();
        if (ImGui::Button("Sair")) {
            ra_.logout();
            config_.raToken.clear();
            lastSavedToken_.clear();
            config_.save(configPath_);
        }
    }

    ImGui::Separator();

    if (ra_.isGameLoaded()) {
        const auto achs = ra_.getAchievements();
        size_t unlockedCount = 0;
        for (const auto& a : achs) {
            if (a.unlocked) ++unlockedCount;
        }
        const float pct = achs.empty() ? 0.0f : (static_cast<float>(unlockedCount) / static_cast<float>(achs.size()));
        char pctLabel[16];
        std::snprintf(pctLabel, sizeof(pctLabel), "%d%%", static_cast<int>(std::round(pct * 100.0f)));

        renderCompletionRing(pct, 26.0f, pctLabel);
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::TextColored(accent, "%s", ra_.gameTitle().c_str());
        ImGui::TextDisabled("ID %u  |  %zu/%zu conquistas desbloqueadas", ra_.gameId(), unlockedCount, achs.size());
        const std::string rp = ra_.richPresence();
        if (!rp.empty()) {
            ImGui::TextColored(secondary, "Rich Presence: %s", rp.c_str());
        }
        ImGui::EndGroup();

        ImGui::Spacing();
        if (achs.empty()) {
            ImGui::TextDisabled("Este jogo nao possui conquistas listadas.");
        } else if (ImGui::BeginChild("ach_list", ImVec2(0, 0), true)) {
            for (const auto& ach : achs) {
                if (ach.unlocked) {
                    ImGui::TextColored(success, "★ %s (%u pts)%s",
                                       ach.title.c_str(), ach.points, ach.hardcoreUnlocked ? " [HARDCORE]" : "");
                } else {
                    ImGui::TextColored(hexToColor(config_.colorText), "○ %s (%u pts)", ach.title.c_str(), ach.points);
                }
                ImGui::TextDisabled("   %s", ach.description.c_str());
                if (!ach.progress.empty()) {
                    ImGui::ProgressBar(ach.measuredPercent / 100.0f, ImVec2(-1, 16), ach.progress.c_str());
                }
                ImGui::Spacing();
            }
            ImGui::EndChild();
        }
    } else if (activeSystem_ && !activeSystem_->raOfficiallyActive) {
        ImGui::TextColored(warning, "%s", activeSystem_->raStatusNote.c_str());
    } else {
        ImGui::TextDisabled("Carregue um jogo de SNES, GBA ou PS2 conectado ao RA para ver o anel de progresso e as conquistas.");
    }
}

void App::renderCoresTab() {
    const ImVec4 accent = hexToColor(config_.colorAccent);
    const ImVec4 success = hexToColor(config_.colorSuccess);
    const ImVec4 warning = hexToColor(config_.colorWarning);

    ImGui::TextColored(accent, "CORES LIBRETRO & BIOS");
    ImGui::TextWrapped("Coloque os cores libretro (%s) dentro da pasta '%s/'.",
                       coreSharedLibExtension().c_str(), config_.coresDir.c_str());
    ImGui::Spacing();

    if (ImGui::BeginTable("cores_table", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders)) {
        ImGui::TableSetupColumn("Sistema", ImGuiTableColumnFlags_WidthFixed, 140.0f);
        ImGui::TableSetupColumn("ID RA", ImGuiTableColumnFlags_WidthFixed, 55.0f);
        ImGui::TableSetupColumn("Status Core", ImGuiTableColumnFlags_WidthFixed, 110.0f);
        ImGui::TableSetupColumn("Core esperado", ImGuiTableColumnFlags_WidthFixed, 210.0f);
        ImGui::TableSetupColumn("Observacoes / RA", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

        for (const auto& sys : getSupportedSystems()) {
            const auto found = findCoreBinary(sys, config_.coresDir);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(systemAccentColor(sys.id), "● %s", sys.shortName.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("(%s)", sys.displayName.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::Text("%u", sys.rcSystemId);
            ImGui::TableSetColumnIndex(2);
            if (!found.empty()) {
                ImGui::TextColored(success, "Instalado");
            } else {
                ImGui::TextColored(warning, "Ausente");
            }
            ImGui::TableSetColumnIndex(3);
            if (!found.empty()) {
                ImGui::TextUnformatted(found.filename().string().c_str());
            } else {
                ImGui::Text("%s%s", sys.coreCandidates.front().c_str(), coreSharedLibExtension().c_str());
            }
            ImGui::TableSetColumnIndex(4);
            ImGui::TextWrapped("%s", sys.raStatusNote.c_str());
            if (sys.id == SystemId::PS2) {
                if (hasPs2Bios(config_.systemDir)) {
                    ImGui::TextColored(success, "BIOS PS2 detectada em system/.");
                } else {
                    ImGui::TextColored(warning, "%s", sys.biosHint.c_str());
                }
            }
        }
        ImGui::EndTable();
    }
}

void App::renderCustomizeTab() {
    const ImVec4 accent = hexToColor(config_.colorAccent);
    const ImVec4 secondary = hexToColor(config_.colorSecondary);
    bool changed = false;

    ImGui::TextColored(accent, "PERSONALIZACAO VISUAL & TEMAS");
    ImGui::TextDisabled("Escolha uma paleta elegante ou ajuste cada cor, proporcao e opacidade em tempo real.");
    ImGui::Spacing();

    // Preset cards with color swatches
    ImGui::Text("Temas Pre-definidos:");
    for (int i = 0; i < 5; ++i) {
        if (i > 0 && i != 3) ImGui::SameLine();
        AppConfig preview;
        preview.applyThemePreset(i);
        const ImVec4 pAccent = hexToColor(preview.colorAccent);
        const ImVec4 pSec = hexToColor(preview.colorSecondary);

        ImGui::PushID(i);
        const bool selected = (config_.themePreset == i);
        if (selected) {
            ImGui::PushStyleColor(ImGuiCol_Border, pAccent);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 2.0f);
        }
        if (ImGui::Button(kThemePresetNames[i], ImVec2(190, 38))) {
            config_.applyThemePreset(i);
            changed = true;
        }
        if (selected) {
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
        }
        // Small color swatch dots under label
        const ImVec2 rectMin = ImGui::GetItemRectMin();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddCircleFilled(ImVec2(rectMin.x + 12, rectMin.y + 8), 4.0f, ImGui::ColorConvertFloat4ToU32(pAccent));
        draw->AddCircleFilled(ImVec2(rectMin.x + 24, rectMin.y + 8), 4.0f, ImGui::ColorConvertFloat4ToU32(pSec));
        ImGui::PopID();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(secondary, "Cores Personalizadas (modo ao vivo):");

    if (ImGui::BeginTable("color_grid", 2, ImGuiTableFlags_None)) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (editHexColor("Destaque Principal (Ouro/Accent)", config_.colorAccent)) { config_.themePreset = 5; changed = true; }
        if (editHexColor("Fundo Principal (Obsidiana)", config_.colorBg)) { config_.themePreset = 5; changed = true; }
        if (editHexColor("Texto Principal (Marfim)", config_.colorText)) { config_.themePreset = 5; changed = true; }
        if (editHexColor("Alerta / Pendente", config_.colorWarning)) { config_.themePreset = 5; changed = true; }

        ImGui::TableSetColumnIndex(1);
        if (editHexColor("Destaque Secundario (Safira)", config_.colorSecondary)) { config_.themePreset = 5; changed = true; }
        if (editHexColor("Paineis / Cartoes", config_.colorPanel)) { config_.themePreset = 5; changed = true; }
        if (editHexColor("Sucesso / Conquista", config_.colorSuccess)) { config_.themePreset = 5; changed = true; }
        if (editHexColor("Erro / Perigo (Rubi)", config_.colorDanger)) { config_.themePreset = 5; changed = true; }
        ImGui::EndTable();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(secondary, "Layout & Proporcoes:");
    if (ImGui::SliderFloat("Escala da Interface", &config_.uiScale, 0.85f, 1.40f, "%.2fx")) changed = true;
    if (ImGui::SliderFloat("Arredondamento de Bordas", &config_.uiRounding, 0.0f, 16.0f, "%.0f px")) changed = true;
    if (ImGui::SliderFloat("Largura da Barra Lateral", &config_.sidebarWidth, 190.0f, 320.0f, "%.0f px")) changed = true;
    if (ImGui::SliderFloat("Espessura de Linhas", &config_.borderThickness, 0.0f, 2.0f, "%.1f px")) changed = true;
    if (ImGui::SliderFloat("Opacidade dos Paineis", &config_.panelOpacity, 0.70f, 1.00f, "%.2f")) changed = true;

    ImGui::Checkbox("Mostrar badges coloridas dos sistemas", &config_.showSystemBadges);
    ImGui::SameLine();
    ImGui::Checkbox("Mostrar rodape de status", &config_.showStatusFooter);
    ImGui::SameLine();
    ImGui::Checkbox("Tabela compacta", &config_.compactTable);

    ImGui::Spacing();
    ImGui::Separator();
    if (ImGui::Button("Salvar Tema no config.ini", ImVec2(210, 34))) {
        config_.save(configPath_);
        ra_.pushToast("Tema salvo", kThemePresetNames[std::clamp(config_.themePreset, 0, 5)], 3.0, false);
    }
    ImGui::SameLine();
    if (ImGui::Button("Restaurar Obsidiana & Ouro", ImVec2(220, 34))) {
        config_.applyThemePreset(0);
        config_.uiScale = 1.0f;
        config_.uiRounding = 10.0f;
        config_.sidebarWidth = 240.0f;
        config_.borderThickness = 1.0f;
        config_.panelOpacity = 0.97f;
        config_.showSystemBadges = true;
        config_.showStatusFooter = true;
        config_.compactTable = false;
        changed = true;
        config_.save(configPath_);
    }

    if (changed) {
        applyTheme();
    }
}

void App::renderSettingsTab() {
    const ImVec4 accent = hexToColor(config_.colorAccent);
    ImGui::TextColored(accent, "CONFIGURACOES GERAIS");
    ImGui::Spacing();

    ImGui::InputText("Pasta de ROMs", romsDirBuf_, sizeof(romsDirBuf_));
    ImGui::InputText("Pasta de Cores", coresDirBuf_, sizeof(coresDirBuf_));
    ImGui::InputText("Pasta System/BIOS", systemDirBuf_, sizeof(systemDirBuf_));
    ImGui::InputText("Pasta de Saves", savesDirBuf_, sizeof(savesDirBuf_));
    ImGui::InputText("Host RetroAchievements", raHostBuf_, sizeof(raHostBuf_));
    ImGui::Checkbox("Silenciar Audio", &config_.audioMuted);
    ImGui::Checkbox("Login automatico no RA", &config_.raAutoLogin);

    if (ImGui::Button("Salvar configuracoes", ImVec2(190, 32))) {
        config_.romsDir = romsDirBuf_;
        config_.coresDir = coresDirBuf_;
        config_.systemDir = systemDirBuf_;
        config_.savesDir = savesDirBuf_;
        config_.raHost = raHostBuf_;
        host_.setDirectories(config_.systemDir, config_.savesDir);
        ra_.setHost(config_.raHost);
        config_.save(configPath_);
        rescanLibrary();
        ra_.pushToast("Configuracoes salvas", configPath_.filename().string(), 3.0, false);
    }

    ImGui::Separator();
    ImGui::TextColored(accent, "Atalhos e Controles:");
    ImGui::BulletText("F1 ou Esc: abrir/fechar menu");
    ImGui::BulletText("F2: reiniciar jogo | F11: tela cheia");
    ImGui::BulletText("Teclado: Setas/WASD = D-Pad | Z=B | X=A | C=X | V=Y | Q=L | E=R | Enter=Start | Backspace=Select");
    ImGui::BulletText("Gamepad SDL: mapeamento automatico (Xbox/PlayStation/8BitDo)");
}

void App::renderLogTab() {
    const ImVec4 accent = hexToColor(config_.colorAccent);
    ImGui::TextColored(accent, "LOG DE EVENTOS");
    ImGui::SameLine();
    if (ImGui::Button("Limpar log")) {
        std::lock_guard<std::mutex> lock(logMutex_);
        logs_.clear();
    }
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
}

void App::renderUi(int winW, int winH) {
    const ImVec4 accent = hexToColor(config_.colorAccent);
    const ImVec4 success = hexToColor(config_.colorSuccess);
    const ImVec4 warning = hexToColor(config_.colorWarning);
    const float footerHeight = config_.showStatusFooter ? 34.0f : 0.0f;

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(static_cast<float>(winW), static_cast<float>(winH)));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;

    ImGui::Begin("RetroHubEmuMain", nullptr, flags);

    // Sidebar
    ImGui::BeginChild("sidebar", ImVec2(config_.sidebarWidth, -footerHeight - (footerHeight > 0.0f ? 6.0f : 0.0f)), true);
    ImGui::TextColored(accent, "RETROHUBEMU");
    ImGui::TextDisabled("Libretro + rcheevos");
    ImGui::Separator();

    if (host_.isGameLoaded()) {
        if (ImGui::Button("Continuar Jogo", ImVec2(-1, 34))) showMenu_ = false;
        if (ImGui::Button(paused_ ? "Retomar Emulacao" : "Pausar Emulacao", ImVec2(-1, 0))) paused_ = !paused_;
        if (ImGui::Button("Reiniciar Jogo", ImVec2(-1, 0))) {
            host_.resetGame();
            ra_.reset();
        }
        if (ImGui::Button("Fechar Jogo", ImVec2(-1, 0))) {
            stopGame();
        }
        ImGui::Separator();
    }

    ImGui::TextDisabled("SISTEMAS");
    if (ImGui::Selectable("Todos os consoles", filterSystem_ == SystemId::Unknown)) {
        filterSystem_ = SystemId::Unknown;
        activeTab_ = 0;
    }
    for (const auto& sys : getSupportedSystems()) {
        const bool ok = !findCoreBinary(sys, config_.coresDir).empty();
        ImGui::PushStyleColor(ImGuiCol_Text, systemAccentColor(sys.id));
        const std::string label = (config_.showSystemBadges ? "● " : "") + sys.shortName + (ok ? "  [OK]" : "  [--]");
        if (ImGui::Selectable(label.c_str(), filterSystem_ == sys.id)) {
            filterSystem_ = sys.id;
            activeTab_ = 0;
        }
        ImGui::PopStyleColor();
    }

    ImGui::Separator();
    ImGui::TextDisabled("NAVEGACAO");
    auto navButton = [&](const char* label, int tabIndex) {
        const bool active = (activeTab_ == tabIndex);
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, 0.45f));
        }
        if (ImGui::Button(label, ImVec2(-1, 30))) {
            activeTab_ = tabIndex;
        }
        if (active) {
            ImGui::PopStyleColor();
        }
    };

    navButton("Biblioteca", 0);
    navButton("RetroAchievements", 1);
    navButton("Cores & BIOS", 2);
    navButton("Personalizar", 3);
    navButton("Configuracoes", 4);
    navButton("Log", 5);

    ImGui::EndChild();

    ImGui::SameLine();

    // Main panel
    ImGui::BeginChild("content", ImVec2(0, -footerHeight - (footerHeight > 0.0f ? 6.0f : 0.0f)), true);
    if (activeTab_ == 0) renderLibraryTab();
    else if (activeTab_ == 1) renderRetroAchievementsTab();
    else if (activeTab_ == 2) renderCoresTab();
    else if (activeTab_ == 3) renderCustomizeTab();
    else if (activeTab_ == 4) renderSettingsTab();
    else renderLogTab();
    ImGui::EndChild();

    // Bottom Status Footer
    if (config_.showStatusFooter) {
        ImGui::BeginChild("footer", ImVec2(0, footerHeight), true, ImGuiWindowFlags_NoScrollbar);
        if (ra_.isLoggedIn()) {
            ImGui::TextColored(success, "● %s", ra_.username().c_str());
            ImGui::SameLine();
            ImGui::TextColored(accent, "(%u pts)", ra_.userScore());
        } else {
            ImGui::TextColored(warning, "○ RA offline");
        }
        ImGui::SameLine();
        ImGui::TextDisabled("|  %s  |  F1: Menu  |  F2: Reset  |  F11: Tela cheia",
                            ra_.isHardcoreEnabled() ? "HARDCORE" : "Softcore");
        ImGui::EndChild();
    }

    ImGui::End();
}

void App::renderToasts(int winW, double dt) {
    auto incoming = ra_.takeToasts();
    for (auto& t : incoming) {
        activeToasts_.push_back(std::move(t));
    }

    float yOffset = 16.0f;
    for (auto it = activeToasts_.begin(); it != activeToasts_.end();) {
        it->remainingSeconds -= dt;
        if (it->remainingSeconds <= 0.0) {
            it = activeToasts_.erase(it);
            continue;
        }

        const float width = 350.0f;
        ImGui::SetNextWindowPos(ImVec2(static_cast<float>(winW) - width - 16.0f, yOffset), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(width, 0));
        ImGui::SetNextWindowBgAlpha(0.95f);

        const std::string winId = "##toast_" + std::to_string(reinterpret_cast<uintptr_t>(&(*it)));
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
        if (ImGui::Begin(winId.c_str(), nullptr, flags)) {
            const ImVec4 stripeCol = it->isError ? hexToColor(config_.colorDanger) : hexToColor(config_.colorAccent);
            const ImVec2 pMin = ImGui::GetWindowPos();
            const ImVec2 pMax(pMin.x + 5.0f, pMin.y + ImGui::GetWindowHeight());
            ImGui::GetWindowDrawList()->AddRectFilled(pMin, pMax, ImGui::ColorConvertFloat4ToU32(stripeCol), 2.0f);

            ImGui::Indent(8.0f);
            ImGui::TextColored(stripeCol, "%s", it->title.c_str());
            if (!it->subtitle.empty()) {
                ImGui::TextWrapped("%s", it->subtitle.c_str());
            }
            ImGui::Unindent(8.0f);
            yOffset += ImGui::GetWindowHeight() + 10.0f;
        }
        ImGui::End();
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
                updateController();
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
        }
        renderToasts(winW, dt);

        ImGui::Render();
        ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
        SDL_GL_SwapWindow(window_);
    }

    return 0;
}

} // namespace retrohub
