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
    std::error_code ec;
    const std::string absZip = std::filesystem::absolute(zipPath, ec).string();
    const std::string absDest = std::filesystem::absolute(destDir, ec).string();

#if defined(_WIN32)
    // Prefer built-in tar.exe (Windows 10/11) — fast and avoids PowerShell quoting issues
    const std::string tarCmd = "tar.exe -xf \"" + absZip + "\" -C \"" + absDest + "\"";
    if (std::system(tarCmd.c_str()) == 0) {
        return true;
    }
    // Fallback to PowerShell Expand-Archive
    const std::string psCmd =
        "powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "
        "\"Expand-Archive -LiteralPath '" + absZip + "' -DestinationPath '" + absDest + "' -Force\"";
    const int rc = std::system(psCmd.c_str());
    if (rc == 0) {
        return true;
    }
    outError = "Falha ao extrair " + zipPath.filename().string() + " (codigo " + std::to_string(rc) + ").";
    return false;
#else
    const std::string cmd =
        "unzip -o -q \"" + absZip + "\" -d \"" + absDest + "\"";
    const int rc = std::system(cmd.c_str());
    if (rc != 0) {
        outError = "Falha ao extrair arquivo zip (" + zipPath.filename().string() + ", codigo " + std::to_string(rc) + ").";
        return false;
    }
    return true;
#endif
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

    char errBuf[CURL_ERROR_SIZE] = {};
    ProgressContext pctx{&progress_, itemIndex, itemCount};
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "RetroHubEmu/0.1 (libretro-downloader)");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errBuf);
#if defined(_WIN32)
    curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NO_REVOKE);
#endif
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
        const std::string detail = (errBuf[0] != '\0') ? std::string(errBuf) : std::string(curl_easy_strerror(res));
        outError = "Download falhou (HTTP " + std::to_string(httpCode) + "): " + detail;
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
            if (sys.isExternalLauncher) continue;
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

namespace {

size_t writeStringCallback(void* ptr, size_t size, size_t nmemb, void* userdata) {
    const size_t bytes = size * nmemb;
    static_cast<std::string*>(userdata)->append(static_cast<const char*>(ptr), bytes);
    return bytes;
}

std::string findFirstAssetUrl(const std::string& json, const std::string& requiredSuffix) {
    const std::string key = "\"browser_download_url\"";
    size_t pos = 0;
    while ((pos = json.find(key, pos)) != std::string::npos) {
        const size_t q1 = json.find('"', json.find(':', pos));
        if (q1 == std::string::npos) break;
        const size_t q2 = json.find('"', q1 + 1);
        if (q2 == std::string::npos) break;
        const std::string url = json.substr(q1 + 1, q2 - q1 - 1);
        if (url.size() >= requiredSuffix.size() &&
            url.compare(url.size() - requiredSuffix.size(), requiredSuffix.size(), requiredSuffix) == 0) {
            return url;
        }
        pos = q2 + 1;
    }
    return "";
}

bool extract7zToDir(const std::filesystem::path& archivePath, const std::filesystem::path& destDir, std::string& outError) {
#if defined(_WIN32)
    // Try built-in Windows tar.exe (libarchive) first, then 7z CLI if installed
    const std::string tarCmd = "tar -xf \"" + archivePath.string() + "\" -C \"" + destDir.string() + "\"";
    if (std::system(tarCmd.c_str()) == 0) {
        return true;
    }
    const std::string sevenCmd = "7z x -y \"" + archivePath.string() + "\" -o\"" + destDir.string() + "\"";
    if (std::system(sevenCmd.c_str()) == 0) {
        return true;
    }
    outError = "RPCS3 baixado em " + archivePath.string() + ". Extraia com 7-Zip ou WinRAR para essa mesma pasta.";
    return false;
#else
    const std::string cmd = "7z x -y \"" + archivePath.string() + "\" -o\"" + destDir.string() + "\"";
    if (std::system(cmd.c_str()) == 0) {
        return true;
    }
    outError = "Falha ao extrair " + archivePath.filename().string() + " (instale p7zip).";
    return false;
#endif
}

} // namespace

std::string CoreDownloader::rpcs3LatestApiUrl() {
#if defined(_WIN32)
    return "https://api.github.com/repos/RPCS3/rpcs3-binaries-win/releases/latest";
#else
    return "https://api.github.com/repos/RPCS3/rpcs3-binaries-linux/releases/latest";
#endif
}

void CoreDownloader::downloadRpcs3Async(const std::filesystem::path& emulatorsDir) {
    bool expected = false;
    if (!busy_.compare_exchange_strong(expected, true)) {
        return;
    }
    progress_.store(0.0f);

    std::thread([this, emulatorsDir]() {
        const std::filesystem::path destDir = emulatorsDir / "rpcs3";
        std::error_code ec;
        std::filesystem::create_directories(destDir, ec);

        setStatus("Consultando ultima versao oficial do RPCS3 no GitHub...");
        std::string json;
        CURL* apiCurl = curl_easy_init();
        if (!apiCurl) {
            setStatus("Erro ao inicializar libcurl.");
            pushNotification("Erro RPCS3", "Falha ao inicializar libcurl.", true);
            busy_.store(false);
            return;
        }
        char apiErrBuf[CURL_ERROR_SIZE] = {};
        curl_easy_setopt(apiCurl, CURLOPT_URL, rpcs3LatestApiUrl().c_str());
        curl_easy_setopt(apiCurl, CURLOPT_USERAGENT, "RetroHubEmu/0.1 (rpcs3-downloader)");
        curl_easy_setopt(apiCurl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(apiCurl, CURLOPT_ERRORBUFFER, apiErrBuf);
#if defined(_WIN32)
        curl_easy_setopt(apiCurl, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NO_REVOKE);
#endif
        curl_easy_setopt(apiCurl, CURLOPT_WRITEFUNCTION, writeStringCallback);
        curl_easy_setopt(apiCurl, CURLOPT_WRITEDATA, &json);
        curl_easy_setopt(apiCurl, CURLOPT_TIMEOUT, 20L);
        const CURLcode apiRes = curl_easy_perform(apiCurl);
        long apiCode = 0;
        curl_easy_getinfo(apiCurl, CURLINFO_RESPONSE_CODE, &apiCode);
        curl_easy_cleanup(apiCurl);

        if (apiRes != CURLE_OK || apiCode >= 400) {
            const std::string detail = (apiErrBuf[0] != '\0') ? std::string(apiErrBuf) : std::string(curl_easy_strerror(apiRes));
            const std::string err = "Falha ao consultar GitHub Releases (HTTP " + std::to_string(apiCode) + "): " + detail;
            setStatus("Erro: " + err);
            pushNotification("Erro RPCS3", err, true);
            busy_.store(false);
            return;
        }

#if defined(_WIN32)
        const std::string assetUrl = findFirstAssetUrl(json, ".7z");
        const std::filesystem::path dlPath = destDir / "rpcs3_latest.7z";
#else
        const std::string assetUrl = findFirstAssetUrl(json, ".AppImage");
        const std::filesystem::path dlPath = destDir / "rpcs3";
#endif
        if (assetUrl.empty()) {
            const std::string err = "Nao foi possivel localizar o pacote do RPCS3 na release.";
            setStatus("Erro: " + err);
            pushNotification("Erro RPCS3", err, true);
            busy_.store(false);
            return;
        }

        setStatus("Baixando RPCS3 oficial...");
        std::ofstream out(dlPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            const std::string err = "Nao foi possivel gravar em " + destDir.string();
            setStatus("Erro: " + err);
            pushNotification("Erro RPCS3", err, true);
            busy_.store(false);
            return;
        }

        char errBuf[CURL_ERROR_SIZE] = {};
        CURL* curl = curl_easy_init();
        ProgressContext pctx{&progress_, 0, 1};
        curl_easy_setopt(curl, CURLOPT_URL, assetUrl.c_str());
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "RetroHubEmu/0.1 (rpcs3-downloader)");
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errBuf);
#if defined(_WIN32)
        curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NO_REVOKE);
#endif
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeFileCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferProgressCallback);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &pctx);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 600L);

        const CURLcode res = curl_easy_perform(curl);
        long httpCode = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
        curl_easy_cleanup(curl);
        out.close();

        if (res != CURLE_OK || httpCode >= 400) {
            std::filesystem::remove(dlPath, ec);
            const std::string detail = (errBuf[0] != '\0') ? std::string(errBuf) : std::string(curl_easy_strerror(res));
            const std::string err = "Download do RPCS3 falhou (HTTP " + std::to_string(httpCode) + "): " + detail;
            setStatus("Erro: " + err);
            pushNotification("Erro RPCS3", err, true);
            busy_.store(false);
            return;
        }

#if defined(_WIN32)
        setStatus("Extraindo RPCS3...");
        std::string extractErr;
        if (!extract7zToDir(dlPath, destDir, extractErr)) {
            setStatus(extractErr);
            pushNotification("Extracao manual necessaria", extractErr, false);
            busy_.store(false);
            return;
        }
        std::filesystem::remove(dlPath, ec);
#else
        std::filesystem::permissions(
            dlPath,
            std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec | std::filesystem::perms::others_exec,
            std::filesystem::perm_options::add,
            ec
        );
#endif
        progress_.store(1.0f);
        setStatus("RPCS3 instalado em emulators/rpcs3/! Instale o firmware PS3UPDAT.PUP no RPCS3.");
        pushNotification("RPCS3 instalado!", "Agora instale o firmware PS3UPDAT.PUP dentro do RPCS3.", false);
        busy_.store(false);
    }).detach();
}

} // namespace retrohub
