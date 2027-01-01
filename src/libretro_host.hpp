#pragma once

#include <libretro.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace retrohub {

struct AppConfig;

struct MemoryDescriptorCopy {
    uint64_t flags = 0;
    uint8_t* ptr = nullptr;
    size_t offset = 0;
    size_t start = 0;
    size_t select = 0;
    size_t disconnect = 0;
    size_t len = 0;
    std::string addrspace;
};

struct CoreMetadata {
    std::string libraryName;
    std::string libraryVersion;
    std::string validExtensions;
    bool needFullpath = false;
};

class LibretroHost {
public:
    using AudioCallback = std::function<void(const int16_t* data, size_t frames)>;
    using InputStateCallback = std::function<int16_t(unsigned port, unsigned device, unsigned index, unsigned id)>;
    using LogCallback = std::function<void(const std::string& line)>;

    LibretroHost();
    ~LibretroHost();

    LibretroHost(const LibretroHost&) = delete;
    LibretroHost& operator=(const LibretroHost&) = delete;

    void setDirectories(const std::filesystem::path& systemDir, const std::filesystem::path& saveDir);
    void setAudioCallback(AudioCallback cb);
    void setInputStateCallback(InputStateCallback cb);
    void setLogCallback(LogCallback cb);

    bool loadCore(const std::filesystem::path& corePath, std::string& outError);
    void unloadCore();
    bool isCoreLoaded() const { return handle_ != nullptr; }

    bool loadGame(const std::filesystem::path& romPath, std::string& outError);
    void unloadGame();
    bool isGameLoaded() const { return gameLoaded_; }

    void runFrame();
    void resetGame();

    uint32_t readMemory(uint32_t address, uint8_t* buffer, uint32_t numBytes) const;

    const CoreMetadata& coreInfo() const { return coreInfo_; }
    const std::filesystem::path& loadedCorePath() const { return loadedCorePath_; }
    const std::filesystem::path& loadedRomPath() const { return loadedRomPath_; }

    double sampleRate() const { return avInfo_.timing.sample_rate > 0.0 ? avInfo_.timing.sample_rate : 48000.0; }
    double targetFps() const { return avInfo_.timing.fps > 0.0 ? avInfo_.timing.fps : 60.0; }
    double currentFps() const { return currentFps_; }
    double lastFrameTimeMs() const { return lastFrameTimeMs_; }
    float aspectRatio() const {
        if (avInfo_.geometry.aspect_ratio > 0.0f) return avInfo_.geometry.aspect_ratio;
        if (frameHeight_ > 0) return static_cast<float>(frameWidth_) / static_cast<float>(frameHeight_);
        return 4.0f / 3.0f;
    }

    const uint8_t* frameRgbaData() const { return rgbaBuffer_.data(); }
    unsigned frameWidth() const { return frameWidth_; }
    unsigned frameHeight() const { return frameHeight_; }
    bool consumeFrameDirty() {
        bool d = frameDirty_;
        frameDirty_ = false;
        return d;
    }

    bool usesHwRender() const { return hwRenderRequested_; }
    void setCoreOption(const std::string& key, const std::string& value);
    void applyHardwareProfileOptions(const AppConfig& cfg);
    void notifyHwContextReset();

private:
    static bool sEnvironment(unsigned cmd, void* data);
    static void sVideoRefresh(const void* data, unsigned width, unsigned height, size_t pitch);
    static void sAudioSample(int16_t left, int16_t right);
    static size_t sAudioSampleBatch(const int16_t* data, size_t frames);
    static void sInputPoll();
    static int16_t sInputState(unsigned port, unsigned device, unsigned index, unsigned id);
    static void sLogPrintf(enum retro_log_level level, const char* fmt, ...);
    static uintptr_t sGetCurrentFramebuffer();
    static retro_proc_address_t sGetProcAddress(const char* sym);

    bool handleEnvironment(unsigned cmd, void* data);
    void handleVideoRefresh(const void* data, unsigned width, unsigned height, size_t pitch);
    void log(const std::string& line);

    void* handle_ = nullptr;
    bool coreInitialized_ = false;
    bool gameLoaded_ = false;
    bool hwRenderRequested_ = false;
    enum retro_pixel_format pixelFormat_ = RETRO_PIXEL_FORMAT_0RGB1555;

    std::filesystem::path loadedCorePath_;
    std::filesystem::path loadedRomPath_;
    std::string systemDir_;
    std::string saveDir_;

    CoreMetadata coreInfo_{};
    struct retro_system_av_info avInfo_{};
    struct retro_hw_render_callback hwRender_{};

    std::vector<MemoryDescriptorCopy> memDescriptors_;
    std::unordered_map<std::string, std::string> coreOptions_;
    bool coreOptionsUpdated_ = false;

    std::vector<uint8_t> rgbaBuffer_;
    unsigned frameWidth_ = 0;
    unsigned frameHeight_ = 0;
    bool frameDirty_ = false;

    double currentFps_ = 0.0;
    double lastFrameTimeMs_ = 0.0;
    std::chrono::steady_clock::time_point lastFrameTimestamp_{};
    bool hasLastFrameTimestamp_ = false;

    std::vector<int16_t> singleAudioScratch_;

    AudioCallback audioCb_;
    InputStateCallback inputStateCb_;
    LogCallback logCb_;

    // Core function pointers
    void (*fn_retro_init)(void) = nullptr;
    void (*fn_retro_deinit)(void) = nullptr;
    unsigned (*fn_retro_api_version)(void) = nullptr;
    void (*fn_retro_get_system_info)(struct retro_system_info* info) = nullptr;
    void (*fn_retro_get_system_av_info)(struct retro_system_av_info* info) = nullptr;
    void (*fn_retro_set_environment)(retro_environment_t) = nullptr;
    void (*fn_retro_set_video_refresh)(retro_video_refresh_t) = nullptr;
    void (*fn_retro_set_audio_sample)(retro_audio_sample_t) = nullptr;
    void (*fn_retro_set_audio_sample_batch)(retro_audio_sample_batch_t) = nullptr;
    void (*fn_retro_set_input_poll)(retro_input_poll_t) = nullptr;
    void (*fn_retro_set_input_state)(retro_input_state_t) = nullptr;
    void (*fn_retro_set_controller_port_device)(unsigned port, unsigned device) = nullptr;
    void (*fn_retro_reset)(void) = nullptr;
    void (*fn_retro_run)(void) = nullptr;
    bool (*fn_retro_load_game)(const struct retro_game_info* game) = nullptr;
    void (*fn_retro_unload_game)(void) = nullptr;
    void* (*fn_retro_get_memory_data)(unsigned id) = nullptr;
    size_t (*fn_retro_get_memory_size)(unsigned id) = nullptr;

    static LibretroHost* sInstance_;
};

} // namespace retrohub
