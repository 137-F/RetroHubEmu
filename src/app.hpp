#pragma once

#include "config.hpp"
#include "core_downloader.hpp"
#include "game_stats.hpp"
#include "input_config.hpp"
#include "libretro_host.hpp"
#include "ra_client.hpp"
#include "systems.hpp"
#include "ui_theme.hpp"

#include <SDL.h>
#include <SDL_opengl.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

struct ImFont;

namespace retrohub {

struct CoverTexture {
    GLuint id = 0;
    int width = 0;
    int height = 0;
    bool attempted = false;
};

struct ConnectedController {
    int deviceIndex = -1;
    std::string name;
};

class App {
public:
    App(const std::filesystem::path& configPath, const std::filesystem::path& initialRom);
    ~App();

    bool init();
    int run();

private:
    void loadFonts();
    void applyTheme();
    void applyWindowIcon();
    void releaseIconPreview();
    void openFolderWithToast(const std::filesystem::path& dir, const std::string& label);
    void rescanLibrary();
    void setupAudio(double sampleRate);
    void closeAudio();
    void handleAudioSamples(const int16_t* data, size_t frames);
    int16_t pollInputState(unsigned port, unsigned device, unsigned index, unsigned id);
    void updateController(bool notifyToasts = true);
    void launchGame(const std::filesystem::path& romPath);
    void stopGame();
    void uploadVideoTexture();
    void renderVideoBackground(int winW, int winH);
    void renderUi(int winW, int winH);
    void renderTopBar(float winW, float barH);
    void renderHorizontalNavBar(float winW, float barH);
    void renderSidebar(float width, float height);
    void renderLibraryTab();
    void renderIvoryGalleryLayout();
    void renderCinemaCarouselLayout();
    void renderSwissAtelierLayout();
    void drawLayoutMiniPreview(ImDrawList* draw, UiLayout layout, ImVec2 pMin, ImVec2 pMax, bool selected) const;
    void renderAllGamesView();
    void renderRetroAchievementsTab();
    void renderCoresTab();
    void renderCustomizeTab();
    void renderSettingsTab();
    void renderStatsTab();
    void renderLogTab();
    void renderFpsOverlay();
    void renderToasts(int winW, double dt);
    void applyVideoFilter();
    void renderCompletionRing(float progress, float radius, const char* label);
    GLuint getCoverTexture(const std::string& stem, int* outW = nullptr, int* outH = nullptr);
    void releaseCoverTextures();
    void appendLog(const std::string& line);
    void saveConfigIfTokenChanged();
    std::string resolveGameTitle(const SystemInfo& sys, const std::filesystem::path& romPath) const;

    std::filesystem::path configPath_;
    std::filesystem::path initialRom_;
    AppConfig config_;
    GameStatsStore stats_;

    SDL_Window* window_ = nullptr;
    SDL_GLContext glContext_ = nullptr;
    SDL_AudioDeviceID audioDevice_ = 0;
    double currentSampleRate_ = 0.0;
    SDL_GameController* controller_ = nullptr;
    int activeControllerDeviceIndex_ = -1;
    std::vector<ConnectedController> connectedControllers_;
    bool capturingKeyboard_ = false;
    bool capturingGamepad_ = false;
    size_t captureButtonIdx_ = 0;

    GLuint videoTexture_ = 0;
    unsigned texWidth_ = 0;
    unsigned texHeight_ = 0;
    GLuint iconPreviewTex_ = 0;
    int iconPreviewW_ = 0;
    int iconPreviewH_ = 0;
    std::unordered_map<std::string, CoverTexture> coverCache_;

    // Crisp bundled TTF fonts (Cinzel serif + Lato sans)
    ImFont* fontBody_ = nullptr;
    ImFont* fontBodyBold_ = nullptr;
    ImFont* fontSmall_ = nullptr;
    ImFont* fontBrand_ = nullptr;
    ImFont* fontHero_ = nullptr;

    LibretroHost host_;
    RaClient ra_;
    CoreDownloader downloader_;

    bool running_ = true;
    bool showMenu_ = true;
    bool paused_ = false;
    bool fullscreen_ = false;
    bool showAllGames_ = false;
    bool showOpenRomModal_ = false;
    bool raLoginSynced_ = false;
    int activeTab_ = 0; // 0=Home/Biblioteca, 1=RA, 2=Cores, 3=Personalizar, 4=Config, 5=Log, 6=Estatisticas
    int selectedGameIdx_ = 0;
    int carouselOffset_ = 0;
    SystemId filterSystem_ = SystemId::Unknown;
    const SystemInfo* activeSystem_ = nullptr;
    std::string activeGameTitle_;

    // Lightweight libretro session telemetry (sampled at 1 Hz only while playing)
    bool sessionActive_ = false;
    std::chrono::steady_clock::time_point sessionStartTime_{};
    double sessionFpsAccumTimer_ = 0.0;
    double sessionFpsSum_ = 0.0;
    uint32_t sessionFpsSamples_ = 0;
    double sessionMinFps_ = 0.0;
    double sessionMaxFps_ = 0.0;
    uint32_t lastSyncedAchUnlocked_ = 0;
    uint32_t lastSyncedAchTotal_ = 0;
    double achSyncTimer_ = 0.0;

    std::vector<GameEntry> library_;
    char searchBuf_[256] = {};
    char customRomBuf_[512] = {};
    char raUserBuf_[128] = {};
    char raPassBuf_[128] = {};
    char raHostBuf_[256] = {};
    char romsDirBuf_[256] = {};
    char coversDirBuf_[256] = {};
    char coresDirBuf_[256] = {};
    char systemDirBuf_[256] = {};
    char savesDirBuf_[256] = {};
    char customIconPathBuf_[512] = {};
    std::string statsSelectedKey_;
    char statsNotesBuf_[512] = {};
    std::string lastSavedToken_;
    std::string lastError_;

    std::vector<RaToast> activeToasts_;

    std::mutex logMutex_;
    std::vector<std::string> logs_;
};

} // namespace retrohub
