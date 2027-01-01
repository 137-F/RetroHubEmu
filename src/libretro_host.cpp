#include "libretro_host.hpp"
#include "config.hpp"

#include <SDL.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace retrohub {

LibretroHost* LibretroHost::sInstance_ = nullptr;

namespace {

void* openLib(const std::filesystem::path& path, std::string& outErr) {
#if defined(_WIN32)
    HMODULE mod = LoadLibraryW(path.wstring().c_str());
    if (!mod) {
        outErr = "LoadLibrary failed for " + path.string();
    }
    return reinterpret_cast<void*>(mod);
#else
    void* mod = dlopen(path.c_str(), RTLD_LAZY);
    if (!mod) {
        const char* err = dlerror();
        outErr = err ? err : ("dlopen failed for " + path.string());
    }
    return mod;
#endif
}

void* getSym(void* lib, const char* name) {
#if defined(_WIN32)
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(lib), name));
#else
    return dlsym(lib, name);
#endif
}

void closeLib(void* lib) {
    if (!lib) return;
#if defined(_WIN32)
    FreeLibrary(reinterpret_cast<HMODULE>(lib));
#else
    dlclose(lib);
#endif
}

template <typename T>
bool loadSymbol(void* lib, const char* name, T& outFn, std::string& outErr) {
    void* sym = getSym(lib, name);
    if (!sym) {
        outErr = std::string("Simbolo libretro ausente: ") + name;
        return false;
    }
    outFn = reinterpret_cast<T>(sym);
    return true;
}

} // namespace

LibretroHost::LibretroHost() {
    sInstance_ = this;
}

LibretroHost::~LibretroHost() {
    unloadCore();
    if (sInstance_ == this) {
        sInstance_ = nullptr;
    }
}

void LibretroHost::setDirectories(const std::filesystem::path& systemDir, const std::filesystem::path& saveDir) {
    systemDir_ = std::filesystem::absolute(systemDir).string();
    saveDir_ = std::filesystem::absolute(saveDir).string();
    std::error_code ec;
    std::filesystem::create_directories(systemDir_, ec);
    std::filesystem::create_directories(saveDir_, ec);
}

void LibretroHost::setAudioCallback(AudioCallback cb) {
    audioCb_ = std::move(cb);
}

void LibretroHost::setInputStateCallback(InputStateCallback cb) {
    inputStateCb_ = std::move(cb);
}

void LibretroHost::setLogCallback(LogCallback cb) {
    logCb_ = std::move(cb);
}

void LibretroHost::setCoreOption(const std::string& key, const std::string& value) {
    auto it = coreOptions_.find(key);
    if (it == coreOptions_.end() || it->second != value) {
        coreOptions_[key] = value;
        coreOptionsUpdated_ = true;
    }
}

void LibretroHost::applyHardwareProfileOptions(const AppConfig& cfg) {
    // 137PC profile: Intel Core i7-3770 (4C/8T Ivy Bridge, no AVX2), 16GB RAM, GTX 1060 5GB (OpenGL/Vulkan).
    const int ps2Scale = std::clamp(cfg.ps2Upscale, 1, 4);
    const int n3dsScale = std::clamp(cfg.n3dsResolution, 1, 4);
    const int aniso = std::clamp(cfg.anisotropicLevel, 0, 16);
    const std::string ps2ScaleStr = std::to_string(ps2Scale);
    const std::string n3dsScaleStr = std::to_string(n3dsScale);
    const std::string anisoStr = std::to_string(aniso);
    const std::string mtvuStr = cfg.mtvuEnabled ? "enabled" : "disabled";
    const std::string bilinearStr = cfg.bilinearFilter ? "enabled" : "disabled";
    const std::string vsyncStr = cfg.vsyncEnabled ? "enabled" : "disabled";

    // PCSX2 / LRPS2 (OpenGL matches LibretroHost's current SDL GL HW context)
    setCoreOption("pcsx2_renderer", "OpenGL");
    setCoreOption("pcsx2_upscale_multiplier", ps2ScaleStr);
    setCoreOption("pcsx2_speedhacks_mtvu", mtvuStr);
    setCoreOption("pcsx2_anisotropic_filtering", anisoStr);
    setCoreOption("pcsx2_deinterlace_mode", cfg.perfProfile == 2 ? "none" : "automatic");
    setCoreOption("pcsx2_fast_boot", "enabled");
    setCoreOption("pcsx2_enable_hw_hacks", "enabled");
    setCoreOption("pcsx2_trilinear_filtering", cfg.bilinearFilter ? "automatic" : "disabled");
    setCoreOption("pcsx2_speedhacks_presets", cfg.perfProfile == 2 ? "3" : "2");

    // Snes9x
    setCoreOption("snes9x_aspect", "4:3");
    setCoreOption("snes9x_gfx_transp", "enabled");
    setCoreOption("snes9x_gfx_hires", "enabled");
    setCoreOption("snes9x_audio_interpolation", "gaussian");
    setCoreOption("snes9x_overclock_superfx", "100%");
    setCoreOption("snes9x_overclock_cycles", "disabled");
    setCoreOption("snes9x_blargg", "disabled");

    // mGBA (no frameskip on i7-3770)
    setCoreOption("mgba_frameskip", "0");
    setCoreOption("mgba_interframe_blending", cfg.bilinearFilter ? "smart" : "OFF");
    setCoreOption("mgba_idle_optimization", "Remove Known");
    setCoreOption("mgba_use_bios", "ON");
    setCoreOption("mgba_skip_bios", "OFF");

    // Azahar / Citra (3DS)
    for (const char* prefix : {"azahar_", "citra_"}) {
        const std::string p(prefix);
        setCoreOption(p + "resolution_factor", n3dsScaleStr);
        setCoreOption(p + "use_hw_shader", "enabled");
        setCoreOption(p + "use_shader_jit", "enabled");
        setCoreOption(p + "use_cpu_jit", "enabled");
        setCoreOption(p + "linear_filter", bilinearStr);
        setCoreOption(p + "use_vsync_new", vsyncStr);
        setCoreOption(p + "use_vsync", vsyncStr);
        setCoreOption(p + "is_new_3ds", "New 3DS");
        setCoreOption(p + "texture_filter", "none");
    }

    // Dolphin (Wii)
    const int wiiEfbScale = std::clamp(cfg.wiiEfbScale, 1, 3);
    const std::string wiiEfbScaleStr =
        (wiiEfbScale == 1) ? "1x (640x528)" :
        (wiiEfbScale == 2) ? "2x (1280x1056)" : "3x (1920x1584)";
    setCoreOption("dolphin_renderer", "Hardware");
    setCoreOption("dolphin_efb_scale", wiiEfbScaleStr);
    setCoreOption("dolphin_shader_compilation_mode", "asynchronous_ubershaders");
    setCoreOption("dolphin_cpu_thread", "enabled");
    setCoreOption("dolphin_fastmem", "enabled");
    setCoreOption("dolphin_anisotropic_filtering", anisoStr);
}

void LibretroHost::log(const std::string& line) {
    if (logCb_) {
        logCb_(line);
    }
}

bool LibretroHost::loadCore(const std::filesystem::path& corePath, std::string& outError) {
    unloadCore();

    handle_ = openLib(corePath, outError);
    if (!handle_) {
        return false;
    }

    if (!loadSymbol(handle_, "retro_init", fn_retro_init, outError) ||
        !loadSymbol(handle_, "retro_deinit", fn_retro_deinit, outError) ||
        !loadSymbol(handle_, "retro_api_version", fn_retro_api_version, outError) ||
        !loadSymbol(handle_, "retro_get_system_info", fn_retro_get_system_info, outError) ||
        !loadSymbol(handle_, "retro_get_system_av_info", fn_retro_get_system_av_info, outError) ||
        !loadSymbol(handle_, "retro_set_environment", fn_retro_set_environment, outError) ||
        !loadSymbol(handle_, "retro_set_video_refresh", fn_retro_set_video_refresh, outError) ||
        !loadSymbol(handle_, "retro_set_audio_sample", fn_retro_set_audio_sample, outError) ||
        !loadSymbol(handle_, "retro_set_audio_sample_batch", fn_retro_set_audio_sample_batch, outError) ||
        !loadSymbol(handle_, "retro_set_input_poll", fn_retro_set_input_poll, outError) ||
        !loadSymbol(handle_, "retro_set_input_state", fn_retro_set_input_state, outError) ||
        !loadSymbol(handle_, "retro_set_controller_port_device", fn_retro_set_controller_port_device, outError) ||
        !loadSymbol(handle_, "retro_reset", fn_retro_reset, outError) ||
        !loadSymbol(handle_, "retro_run", fn_retro_run, outError) ||
        !loadSymbol(handle_, "retro_load_game", fn_retro_load_game, outError) ||
        !loadSymbol(handle_, "retro_unload_game", fn_retro_unload_game, outError) ||
        !loadSymbol(handle_, "retro_get_memory_data", fn_retro_get_memory_data, outError) ||
        !loadSymbol(handle_, "retro_get_memory_size", fn_retro_get_memory_size, outError)) {
        closeLib(handle_);
        handle_ = nullptr;
        return false;
    }

    if (fn_retro_api_version() != RETRO_API_VERSION) {
        outError = "Versao da API libretro incompativel.";
        closeLib(handle_);
        handle_ = nullptr;
        return false;
    }

    struct retro_system_info info{};
    fn_retro_get_system_info(&info);
    coreInfo_.libraryName = info.library_name ? info.library_name : "Core";
    coreInfo_.libraryVersion = info.library_version ? info.library_version : "";
    coreInfo_.validExtensions = info.valid_extensions ? info.valid_extensions : "";
    coreInfo_.needFullpath = info.need_fullpath;

    pixelFormat_ = RETRO_PIXEL_FORMAT_0RGB1555;
    hwRenderRequested_ = false;
    memDescriptors_.clear();
    loadedCorePath_ = corePath;

    fn_retro_set_environment(&LibretroHost::sEnvironment);
    fn_retro_set_video_refresh(&LibretroHost::sVideoRefresh);
    fn_retro_set_audio_sample(&LibretroHost::sAudioSample);
    fn_retro_set_audio_sample_batch(&LibretroHost::sAudioSampleBatch);
    fn_retro_set_input_poll(&LibretroHost::sInputPoll);
    fn_retro_set_input_state(&LibretroHost::sInputState);

    fn_retro_init();
    coreInitialized_ = true;
    log("Core carregado: " + coreInfo_.libraryName + " " + coreInfo_.libraryVersion);
    return true;
}

void LibretroHost::unloadGame() {
    if (gameLoaded_ && fn_retro_unload_game) {
        fn_retro_unload_game();
    }
    gameLoaded_ = false;
    memDescriptors_.clear();
    loadedRomPath_.clear();
    frameWidth_ = 0;
    frameHeight_ = 0;
    rgbaBuffer_.clear();
    frameDirty_ = false;
    currentFps_ = 0.0;
    lastFrameTimeMs_ = 0.0;
    hasLastFrameTimestamp_ = false;
}

void LibretroHost::unloadCore() {
    unloadGame();
    if (coreInitialized_ && fn_retro_deinit) {
        fn_retro_deinit();
    }
    coreInitialized_ = false;
    if (handle_) {
        closeLib(handle_);
        handle_ = nullptr;
    }
    coreInfo_ = {};
    avInfo_ = {};
    loadedCorePath_.clear();
    hwRenderRequested_ = false;
}

bool LibretroHost::loadGame(const std::filesystem::path& romPath, std::string& outError) {
    if (!handle_ || !fn_retro_load_game) {
        outError = "Nenhum core libretro carregado.";
        return false;
    }
    unloadGame();

    struct retro_game_info gameInfo{};
    const std::string pathStr = romPath.string();
    gameInfo.path = pathStr.c_str();

    std::vector<uint8_t> romData;
    if (!coreInfo_.needFullpath) {
        std::ifstream file(romPath, std::ios::binary | std::ios::ate);
        if (!file.is_open()) {
            outError = "Nao foi possivel abrir a ROM: " + pathStr;
            return false;
        }
        const std::streamsize size = file.tellg();
        if (size <= 0) {
            outError = "Arquivo de ROM vazio: " + pathStr;
            return false;
        }
        file.seekg(0, std::ios::beg);
        romData.resize(static_cast<size_t>(size));
        if (!file.read(reinterpret_cast<char*>(romData.data()), size)) {
            outError = "Falha ao ler a ROM: " + pathStr;
            return false;
        }
        gameInfo.data = romData.data();
        gameInfo.size = romData.size();
    }

    if (!fn_retro_load_game(&gameInfo)) {
        outError = "O core recusou carregar o jogo: " + romPath.filename().string();
        return false;
    }

    fn_retro_get_system_av_info(&avInfo_);
    if (fn_retro_set_controller_port_device) {
        fn_retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
    }

    loadedRomPath_ = romPath;
    gameLoaded_ = true;

    if (hwRenderRequested_ && hwRender_.context_reset) {
        hwRender_.context_reset();
    }

    log("Jogo carregado: " + romPath.filename().string());
    return true;
}

void LibretroHost::notifyHwContextReset() {
    if (gameLoaded_ && hwRenderRequested_ && hwRender_.context_reset) {
        hwRender_.context_reset();
    }
}

void LibretroHost::runFrame() {
    if (gameLoaded_ && fn_retro_run) {
        const auto start = std::chrono::steady_clock::now();
        fn_retro_run();
        const auto end = std::chrono::steady_clock::now();
        lastFrameTimeMs_ = std::chrono::duration<double, std::milli>(end - start).count();

        if (hasLastFrameTimestamp_) {
            const double deltaSec = std::chrono::duration<double>(end - lastFrameTimestamp_).count();
            if (deltaSec > 0.0001 && deltaSec < 2.0) {
                const double instFps = 1.0 / deltaSec;
                constexpr double kAlpha = 0.15;
                currentFps_ = (currentFps_ <= 0.0) ? instFps : (currentFps_ * (1.0 - kAlpha) + instFps * kAlpha);
            }
        }
        lastFrameTimestamp_ = end;
        hasLastFrameTimestamp_ = true;
    }
}

void LibretroHost::resetGame() {
    if (gameLoaded_ && fn_retro_reset) {
        fn_retro_reset();
    }
}

uint32_t LibretroHost::readMemory(uint32_t address, uint8_t* buffer, uint32_t numBytes) const {
    if (!gameLoaded_ || !buffer || numBytes == 0) {
        return 0;
    }

    // Prefer libretro memory maps when the core exposes them
    if (!memDescriptors_.empty()) {
        uint32_t totalRead = 0;
        for (const auto& desc : memDescriptors_) {
            if (!desc.ptr || desc.len == 0) {
                continue;
            }
            const uint32_t start = static_cast<uint32_t>(desc.start);
            const uint32_t len = static_cast<uint32_t>(desc.len);
            if (address >= start && address < start + len) {
                const uint32_t offset = address - start;
                const uint32_t available = len - offset;
                const uint32_t toCopy = (numBytes < available) ? numBytes : available;
                std::memcpy(buffer, desc.ptr + offset, toCopy);
                totalRead = toCopy;
                break;
            }
        }
        if (totalRead > 0) {
            return totalRead;
        }
    }

    if (fn_retro_get_memory_data && fn_retro_get_memory_size) {
        const auto* ram = static_cast<const uint8_t*>(fn_retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        const size_t ramSize = fn_retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM);
        if (ram && address < ramSize) {
            const size_t available = ramSize - address;
            const size_t toCopy = (numBytes < available) ? numBytes : available;
            std::memcpy(buffer, ram + address, toCopy);
            return static_cast<uint32_t>(toCopy);
        }
    }
    return 0;
}

bool LibretroHost::sEnvironment(unsigned cmd, void* data) {
    return sInstance_ ? sInstance_->handleEnvironment(cmd, data) : false;
}

void LibretroHost::sVideoRefresh(const void* data, unsigned width, unsigned height, size_t pitch) {
    if (sInstance_) {
        sInstance_->handleVideoRefresh(data, width, height, pitch);
    }
}

void LibretroHost::sAudioSample(int16_t left, int16_t right) {
    if (sInstance_ && sInstance_->audioCb_) {
        sInstance_->singleAudioScratch_ = {left, right};
        sInstance_->audioCb_(sInstance_->singleAudioScratch_.data(), 1);
    }
}

size_t LibretroHost::sAudioSampleBatch(const int16_t* data, size_t frames) {
    if (sInstance_ && sInstance_->audioCb_ && data && frames > 0) {
        sInstance_->audioCb_(data, frames);
    }
    return frames;
}

void LibretroHost::sInputPoll() {
    // SDL events are polled once per frame in App::run()
}

int16_t LibretroHost::sInputState(unsigned port, unsigned device, unsigned index, unsigned id) {
    if (sInstance_ && sInstance_->inputStateCb_) {
        return sInstance_->inputStateCb_(port, device, index, id);
    }
    return 0;
}

void LibretroHost::sLogPrintf(enum retro_log_level level, const char* fmt, ...) {
    if (!sInstance_ || !fmt) {
        return;
    }
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    std::string line(buf);
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
        line.pop_back();
    }
    if (level >= RETRO_LOG_INFO) {
        sInstance_->log("[core] " + line);
    }
}

uintptr_t LibretroHost::sGetCurrentFramebuffer() {
    return 0;
}

retro_proc_address_t LibretroHost::sGetProcAddress(const char* sym) {
    return reinterpret_cast<retro_proc_address_t>(SDL_GL_GetProcAddress(sym));
}

bool LibretroHost::handleEnvironment(unsigned cmd, void* data) {
    switch (cmd) {
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: {
            auto* cb = static_cast<struct retro_log_callback*>(data);
            cb->log = &LibretroHost::sLogPrintf;
            return true;
        }
        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: {
            *static_cast<const char**>(data) = systemDir_.c_str();
            return true;
        }
        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY: {
            *static_cast<const char**>(data) = saveDir_.c_str();
            return true;
        }
        case RETRO_ENVIRONMENT_GET_CAN_DUPE: {
            *static_cast<bool*>(data) = true;
            return true;
        }
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
            const auto fmt = *static_cast<const enum retro_pixel_format*>(data);
            if (fmt == RETRO_PIXEL_FORMAT_0RGB1555 ||
                fmt == RETRO_PIXEL_FORMAT_XRGB8888 ||
                fmt == RETRO_PIXEL_FORMAT_RGB565) {
                pixelFormat_ = fmt;
                return true;
            }
            return false;
        }
        case RETRO_ENVIRONMENT_SET_HW_RENDER: {
            auto* cb = static_cast<struct retro_hw_render_callback*>(data);
            if (cb->context_type == RETRO_HW_CONTEXT_OPENGL ||
                cb->context_type == RETRO_HW_CONTEXT_OPENGL_CORE ||
                cb->context_type == RETRO_HW_CONTEXT_OPENGLES2 ||
                cb->context_type == RETRO_HW_CONTEXT_OPENGLES3) {
                cb->get_current_framebuffer = &LibretroHost::sGetCurrentFramebuffer;
                cb->get_proc_address = &LibretroHost::sGetProcAddress;
                hwRender_ = *cb;
                hwRenderRequested_ = true;
                return true;
            }
            return false;
        }
        case RETRO_ENVIRONMENT_SET_MEMORY_MAPS: {
            const auto* mmap = static_cast<const struct retro_memory_map*>(data);
            memDescriptors_.clear();
            if (mmap && mmap->descriptors) {
                memDescriptors_.reserve(mmap->num_descriptors);
                for (unsigned i = 0; i < mmap->num_descriptors; ++i) {
                    const auto& d = mmap->descriptors[i];
                    if (!d.ptr || d.len == 0) continue;
                    MemoryDescriptorCopy copy;
                    copy.flags = d.flags;
                    copy.ptr = static_cast<uint8_t*>(d.ptr) + d.offset;
                    copy.offset = d.offset;
                    copy.start = d.start;
                    copy.select = d.select;
                    copy.disconnect = d.disconnect;
                    copy.len = d.len;
                    copy.addrspace = d.addrspace ? d.addrspace : "";
                    memDescriptors_.push_back(std::move(copy));
                }
            }
            return true;
        }
        case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION: {
            if (!data) return false;
            *static_cast<unsigned*>(data) = 2;
            return true;
        }
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2: {
            if (!data) return false;
            const auto* opts = static_cast<const struct retro_core_options_v2*>(data);
            if (opts->definitions) {
                for (size_t i = 0; opts->definitions[i].key != nullptr; ++i) {
                    const auto& def = opts->definitions[i];
                    if (def.default_value && coreOptions_.find(def.key) == coreOptions_.end()) {
                        coreOptions_[def.key] = def.default_value;
                    }
                }
            }
            return true;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE: {
            auto* var = static_cast<struct retro_variable*>(data);
            if (var && var->key) {
                auto it = coreOptions_.find(var->key);
                if (it != coreOptions_.end()) {
                    var->value = it->second.c_str();
                    return true;
                }
            }
            if (var) var->value = nullptr;
            return false;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: {
            if (!data) return false;
            *static_cast<bool*>(data) = coreOptionsUpdated_;
            coreOptionsUpdated_ = false;
            return true;
        }
        case RETRO_ENVIRONMENT_SET_VARIABLES:
        case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
        case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
        case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
            return true;
        default:
            return false;
    }
}

void LibretroHost::handleVideoRefresh(const void* data, unsigned width, unsigned height, size_t pitch) {
    if (!data || data == RETRO_HW_FRAME_BUFFER_VALID || width == 0 || height == 0) {
        return;
    }

    if (width != frameWidth_ || height != frameHeight_) {
        frameWidth_ = width;
        frameHeight_ = height;
        rgbaBuffer_.resize(static_cast<size_t>(width) * height * 4);
    }

    const auto* srcBytes = static_cast<const uint8_t*>(data);
    uint8_t* dst = rgbaBuffer_.data();

    for (unsigned y = 0; y < height; ++y) {
        const uint8_t* row = srcBytes + y * pitch;
        uint8_t* dstRow = dst + static_cast<size_t>(y) * width * 4;

        if (pixelFormat_ == RETRO_PIXEL_FORMAT_XRGB8888) {
            const auto* px = reinterpret_cast<const uint32_t*>(row);
            for (unsigned x = 0; x < width; ++x) {
                const uint32_t v = px[x];
                dstRow[x * 4 + 0] = static_cast<uint8_t>((v >> 16) & 0xFF);
                dstRow[x * 4 + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
                dstRow[x * 4 + 2] = static_cast<uint8_t>(v & 0xFF);
                dstRow[x * 4 + 3] = 255;
            }
        } else if (pixelFormat_ == RETRO_PIXEL_FORMAT_RGB565) {
            const auto* px = reinterpret_cast<const uint16_t*>(row);
            for (unsigned x = 0; x < width; ++x) {
                const uint16_t v = px[x];
                const uint8_t r = static_cast<uint8_t>((v >> 11) & 0x1F);
                const uint8_t g = static_cast<uint8_t>((v >> 5) & 0x3F);
                const uint8_t b = static_cast<uint8_t>(v & 0x1F);
                dstRow[x * 4 + 0] = static_cast<uint8_t>((r << 3) | (r >> 2));
                dstRow[x * 4 + 1] = static_cast<uint8_t>((g << 2) | (g >> 4));
                dstRow[x * 4 + 2] = static_cast<uint8_t>((b << 3) | (b >> 2));
                dstRow[x * 4 + 3] = 255;
            }
        } else { // RETRO_PIXEL_FORMAT_0RGB1555
            const auto* px = reinterpret_cast<const uint16_t*>(row);
            for (unsigned x = 0; x < width; ++x) {
                const uint16_t v = px[x];
                const uint8_t r = static_cast<uint8_t>((v >> 10) & 0x1F);
                const uint8_t g = static_cast<uint8_t>((v >> 5) & 0x1F);
                const uint8_t b = static_cast<uint8_t>(v & 0x1F);
                dstRow[x * 4 + 0] = static_cast<uint8_t>((r << 3) | (r >> 2));
                dstRow[x * 4 + 1] = static_cast<uint8_t>((g << 3) | (g >> 2));
                dstRow[x * 4 + 2] = static_cast<uint8_t>((b << 3) | (b >> 2));
                dstRow[x * 4 + 3] = 255;
            }
        }
    }

    frameDirty_ = true;
}

} // namespace retrohub
