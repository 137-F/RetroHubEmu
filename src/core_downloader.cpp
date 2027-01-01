#include "core_downloader.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <thread>

namespace retrohub {

namespace {

struct ProgressContext {
    std::atomic<float>* progress = nullptr;
    int itemIndex = 0;
    int itemCount = 1;
};

size_t writeFileCallback(void* ptr, size_t size, size_t nmemb, void* stream) {
    auto* out = static_cast<std::ofstream*>(stream);
    const size_t bytes = size * nmemb;
    out->write(static_cast<const char*>(ptr), static_cast<std::streamsize>(bytes));
    return out->good() ? bytes : 0;
}

int xferProgressCallback(void* clientp, curl_off_t dltotal, curl_off_t dlnow,
                         curl_off_t /*ultotal*/, curl_off_t /*ulnow*/) {
    auto* ctx = static_cast<ProgressContext*>(clientp);
    if (ctx && ctx->progress && dltotal > 0 && ctx->itemCount > 0) {
        const float itemFrac = std::clamp(static_cast<float>(dlnow) / static_cast<float>(dltotal), 0.0f, 1.0f);
        const float totalFrac = (static_cast<float>(ctx->itemIndex) + itemFrac) / static_cast<float>(ctx->itemCount);
        ctx->progress->store(totalFrac);
    }
    return 0;
}

bool extractZipToDir(const std::filesystem::path& zipPath, const std::filesystem::path& destDir, std::string& outError) {
#if defined(_WIN32)
    // Built-in PowerShell Expand-Archive works on Windows 10/11 without extra libraries
    const std::string cmd =
        "powershell -NoProfile -NonInteractive -Command \"Expand-Archive -LiteralPath '" +
        zipPath.string() + "' -DestinationPath '" + destDir.string() + "' -Force\"";
#else
    const std::string cmd =
        "unzip -o -q \"" + zipPath.string() + "\" -d \"" + destDir.string() + "\"";
#endif
    const int rc = std::system(cmd.c_str());
    if (rc != 0) {
        outError = "Falha ao extrair arquivo zip (" + zipPath.filename().string() + ").";
        return false;
    }
    return true;
}

} // namespace

CoreDownloader::~CoreDownloader() {
    shuttingDown_ = true;
    for (int i = 0; i < 40 && busy_.load(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

std::string CoreDownloader::preferredCoreName(SystemId id) {
    switch (id) {
        case SystemId::SNES: return "snes9x_libretro";
        case SystemId::GBA:  return "mgba_libretro";
        case SystemId::PS2:  return "pcsx2_libretro";
        case SystemId::N3DS: return "azahar_libretro";
        default:             return "";
    }
}

std::string CoreDownloader::buildCoreDownloadUrl(const std::string& coreBaseName) {
#if defined(_WIN32)
    return "https://buildbot.libretro.com/nightly/windows/x86_64/latest/" + coreBaseName + ".dll.zip";
#elif defined(__APPLE__)
    return "https://buildbot.libretro.com/nightly/apple/osx/x86_64/latest/" + coreBaseName + ".dylib.zip";
#else
    return "https://buildbot.libretro.com/nightly/linux/x86_64/latest/" + coreBaseName + ".so.zip";
#endif
}

std::string CoreDownloader::statusText() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return statusText_;
}

void CoreDownloader::setStatus(const std::string& text) {
    std::lock_guard<std::mutex> lock(mutex_);
    statusText_ = text;
}

void CoreDownloader::pushNotification(const std::string& title, const std::string& subtitle, bool isError) {
    std::lock_guard<std::mutex> lock(mutex_);
    notifications_.push_back({title, subtitle, isError});
}

std::vector<DownloadNotification> CoreDownloader::takeNotifications() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<DownloadNotification> out;
    out.swap(notifications_);
    return out;
}

bool CoreDownloader::downloadAndExtractOne(const SystemInfo& sys, const std::filesystem::path& coresDir,
                                           int itemIndex, int itemCount, std::string& outError) {
    const std::string coreName = preferredCoreName(sys.id);
    if (coreName.empty()) {
        outError = "Sistema sem URL de core configurada.";
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(coresDir, ec);

    const std::string url = buildCoreDownloadUrl(coreName);
    const std::filesystem::path zipPath = coresDir / (coreName + ".tmp.zip");

    setStatus("Baixando " + sys.shortName + " (" + coreName + ")...");

    std::ofstream out(zipPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = "Nao foi possivel criar arquivo temporario em " + coresDir.string();
        return false;
    }

    CURL* curl = curl_easy_init();
    if (!curl) {
        out.close();
        std::filesystem::remove(zipPath, ec);
        outError = "Falha ao inicializar libcurl.";
        return false;
    }

    ProgressContext pctx{&progress_, itemIndex, itemCount};
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "RetroHubEmu/0.1 (libretro-downloader)");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeFileCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferProgressCallback);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &pctx);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 300L);

    const CURLcode res = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_easy_cleanup(curl);
    out.close();

    if (res != CURLE_OK || httpCode >= 400) {
        std::filesystem::remove(zipPath, ec);
        outError = "Download falhou (HTTP " + std::to_string(httpCode) + "): " + curl_easy_strerror(res);
        return false;
    }

    setStatus("Extraindo " + sys.shortName + "...");
    if (!extractZipToDir(zipPath, coresDir, outError)) {
        std::filesystem::remove(zipPath, ec);
        return false;
    }

    std::filesystem::remove(zipPath, ec);
    return true;
}

void CoreDownloader::downloadCoreAsync(const SystemInfo& sys, const std::filesystem::path& coresDir) {
    bool expected = false;
    if (!busy_.compare_exchange_strong(expected, true)) {
        return;
    }
    progress_.store(0.0f);

    const SystemInfo sysCopy = sys;
    std::thread([this, sysCopy, coresDir]() {
        std::string err;
        if (downloadAndExtractOne(sysCopy, coresDir, 0, 1, err)) {
            progress_.store(1.0f);
            setStatus("Core instalado: " + sysCopy.shortName + " (" + preferredCoreName(sysCopy.id) + ")");
            if (!shuttingDown_.load()) {
                pushNotification("Core instalado!", sysCopy.shortName + " pronto para jogar.", false);
            }
        } else {
            setStatus("Erro: " + err);
            if (!shuttingDown_.load()) {
                pushNotification("Erro ao baixar " + sysCopy.shortName, err, true);
            }
        }
        busy_.store(false);
    }).detach();
}

void CoreDownloader::downloadAllMissingAsync(const std::filesystem::path& coresDir) {
    bool expected = false;
    if (!busy_.compare_exchange_strong(expected, true)) {
        return;
    }
    progress_.store(0.0f);

    std::thread([this, coresDir]() {
        std::vector<SystemInfo> missing;
        for (const auto& sys : getSupportedSystems()) {
            if (findCoreBinary(sys, coresDir).empty()) {
                missing.push_back(sys);
            }
        }
        if (missing.empty()) {
            progress_.store(1.0f);
            setStatus("Todos os 4 cores ja estao instalados!");
            pushNotification("Cores completos", "SNES, GBA, PS2 e 3DS ja estao prontos.", false);
            busy_.store(false);
            return;
        }

        int okCount = 0;
        int failCount = 0;
        for (size_t i = 0; i < missing.size() && !shuttingDown_.load(); ++i) {
            std::string err;
            if (downloadAndExtractOne(missing[i], coresDir, static_cast<int>(i), static_cast<int>(missing.size()), err)) {
                ++okCount;
            } else {
                ++failCount;
                pushNotification("Erro ao baixar " + missing[i].shortName, err, true);
            }
        }

        progress_.store(1.0f);
        if (failCount == 0) {
            setStatus("Download concluido! " + std::to_string(okCount) + " core(s) instalado(s).");
            pushNotification("Cores instalados!", std::to_string(okCount) + " core(s) pronto(s) em cores/.", false);
        } else {
            setStatus("Concluido com avisos: " + std::to_string(okCount) + " ok, " + std::to_string(failCount) + " erro(s).");
        }
        busy_.store(false);
    }).detach();
}

} // namespace retrohub
