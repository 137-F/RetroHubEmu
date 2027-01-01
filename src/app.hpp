#pragma once

#include "config.hpp"
#include "libretro_host.hpp"
#include "ra_client.hpp"
#include "systems.hpp"

#include <SDL.h>
#include <SDL_opengl.h>

#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace retrohub {

class App {
public:
    App(const std::filesystem::path& configPath, const std::filesystem::path& initialRom);
    ~App();

    bool init();
    int run();

private:
    void applyTheme();
    void rescanLibrary();
    void setupAudio(double sampleRate);
    void closeAudio();
    void handleAudioSamples(const int16_t* data, size_t frames);
    int16_t pollInputState(unsigned port, unsigned device, unsigned index, unsigned id);
    void updateController();
    void launchGame(const std::filesystem::path& romPath);
    void stopGame();
    void uploadVideoTexture();
    void renderVideoBackground(int winW, int winH);
    void renderUi(int winW, int winH);
    void renderLibraryTab();
    void renderRetroAchievementsTab();
    void renderCoresTab();
    void renderCustomizeTab();
    void renderSettingsTab();
    void renderLogTab();
    void renderToasts(int winW, double dt);
    void renderCompletionRing(float progress, float radius, const char* label);
    void appendLog(const std::string& line);
    void saveConfigIfTokenChanged();

    std::filesystem::path configPath_;
    std::filesystem::path initialRom_;
    AppConfig config_;

    SDL_Window* window_ = nullptr;
    SDL_GLContext glContext_ = nullptr;
    SDL_AudioDeviceID audioDevice_ = 0;
    double currentSampleRate_ = 0.0;
    SDL_GameController* controller_ = nullptr;

    GLuint videoTexture_ = 0;
    unsigned texWidth_ = 0;
    unsigned texHeight_ = 0;

    LibretroHost host_;
    RaClient ra_;

    bool running_ = true;
    bool showMenu_ = true;
    bool paused_ = false;
    bool fullscreen_ = false;
    bool raLoginSynced_ = false;
    int activeTab_ = 0; // 0=Biblioteca, 1=RA, 2=Cores, 3=Personalizar, 4=Config, 5=Log
    SystemId filterSystem_ = SystemId::Unknown;
    const SystemInfo* activeSystem_ = nullptr;

    std::vector<GameEntry> library_;
    char searchBuf_[256] = {};
    char customRomBuf_[512] = {};
    char raUserBuf_[128] = {};
    char raPassBuf_[128] = {};
    char raHostBuf_[256] = {};
    char romsDirBuf_[256] = {};
    char coresDirBuf_[256] = {};
    char systemDirBuf_[256] = {};
    char savesDirBuf_[256] = {};
    std::string lastSavedToken_;
    std::string lastError_;

    std::vector<RaToast> activeToasts_;

    std::mutex logMutex_;
    std::vector<std::string> logs_;
};

} // namespace retrohub
