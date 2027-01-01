#include "core_downloader.hpp"

#include <curl/curl.h>
#include <zlib.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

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

size_t writeStringCallback(void* ptr, size_t size, size_t nmemb, void* userdata) {
    const size_t bytes = size * nmemb;
    static_cast<std::string*>(userdata)->append(static_cast<const char*>(ptr), bytes);
    return bytes;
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

uint16_t readU16LE(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) |
           static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool isSafeZipEntryName(const std::string& rawName, std::string& outNormalized) {
    if (rawName.empty() || rawName.find('\0') != std::string::npos) {
        return false;
    }
    if (rawName[0] == '/' || rawName[0] == '\\') {
        return false;
    }
    if (rawName.find(':') != std::string::npos) {
        return false;
    }

    outNormalized = rawName;
    std::replace(outNormalized.begin(), outNormalized.end(), '\\', '/');

    size_t start = 0;
    while (start <= outNormalized.size()) {
        const size_t slash = outNormalized.find('/', start);
        const size_t end = (slash == std::string::npos) ? outNormalized.size() : slash;
        const std::string seg = outNormalized.substr(start, end - start);
        if (seg == "..") {
            return false;
        }
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    return true;
}

std::string findFirstAssetUrl(const std::string& json, const std::string& requiredSuffix) {
    const std::string key = "\"browser_download_url\"";
    size_t pos = 0;
    while ((pos = json.find(key, pos)) != std::string::npos) {
        const size_t colonPos = json.find(':', pos);
        if (colonPos == std::string::npos) break;
        const size_t q1 = json.find('"', colonPos);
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

#if defined(_WIN32)
bool runProcessHiddenW(std::wstring cmdLine, DWORD& outExitCode) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmdLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    outExitCode = 1;
    GetExitCodeProcess(pi.hProcess, &outExitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

bool extract7zToDir(const std::filesystem::path& archivePath, const std::filesystem::path& destDir, std::string& outError) {
    std::error_code ec;
    const std::filesystem::path absArchive = std::filesystem::absolute(archivePath, ec);
    const std::filesystem::path absDest = std::filesystem::absolute(destDir, ec);

    DWORD exitCode = 1;
    const std::wstring tarCmd = L"tar.exe -xf \"" + absArchive.wstring() + L"\" -C \"" + absDest.wstring() + L"\"";
    if (runProcessHiddenW(tarCmd, exitCode) && exitCode == 0) {
        return true;
    }

    const std::wstring sevenCmd = L"7z.exe x -y \"" + absArchive.wstring() + L"\" -o\"" + absDest.wstring() + L"\"";
    if (runProcessHiddenW(sevenCmd, exitCode) && exitCode == 0) {
        return true;
    }

    outError = "RPCS3 baixado em " + archivePath.filename().string() +
               ". Extraia manualmente com 7-Zip ou WinRAR na pasta emulators/rpcs3/.";
    return false;
}
#endif

} // namespace

CoreDownloader::~CoreDownloader() {
    shuttingDown_ = true;
    for (int i = 0; i < 40 && busy_.load(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

void CoreDownloader::setLogCallback(LogFunc cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    logCb_ = std::move(cb);
}

void CoreDownloader::log(const std::string& line) {
    LogFunc cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cb = logCb_;
    }
    if (cb) {
        cb("[Download] " + line);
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

bool CoreDownloader::extractZipFile(const std::filesystem::path& zipPath,
                                    const std::filesystem::path& destDir,
                                    std::string& outError) {
    std::ifstream in(zipPath, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        outError = "Nao foi possivel abrir o arquivo zip: " + zipPath.filename().string();
        return false;
    }

    const std::streamsize fileSize = in.tellg();
    if (fileSize < 22) {
        outError = "Arquivo zip invalido ou truncado: " + zipPath.filename().string();
        return false;
    }

    std::vector<uint8_t> zipBytes(static_cast<size_t>(fileSize));
    in.seekg(0, std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(zipBytes.data()), fileSize)) {
        outError = "Falha ao ler arquivo zip: " + zipPath.filename().string();
        return false;
    }
    in.close();

    const size_t totalSize = zipBytes.size();
    const uint8_t* data = zipBytes.data();

    // Locate End of Central Directory (EOCD) record scanning backwards (max 65535 comment + 22 header)
    const size_t maxBack = std::min<size_t>(totalSize, 65557);
    const size_t minPos = totalSize - maxBack;
    bool foundEocd = false;
    size_t eocdPos = 0;
    for (size_t pos = totalSize - 22;; --pos) {
        if (readU32LE(data + pos) == 0x06054b50U) {
            const uint16_t commentLen = readU16LE(data + pos + 20);
            const uint32_t cdSizeCheck = readU32LE(data + pos + 12);
            const uint32_t cdOffCheck = readU32LE(data + pos + 16);
            if (pos + 22 + commentLen == totalSize ||
                (static_cast<size_t>(cdOffCheck) <= pos &&
                 static_cast<size_t>(cdSizeCheck) <= pos - static_cast<size_t>(cdOffCheck))) {
                eocdPos = pos;
                foundEocd = true;
                break;
            }
        }
        if (pos == minPos) {
            break;
        }
    }

    if (!foundEocd) {
        outError = "Cabecalho central do zip nao encontrado: " + zipPath.filename().string();
        return false;
    }

    const uint16_t totalEntries = readU16LE(data + eocdPos + 10);
    const uint32_t cdSize = readU32LE(data + eocdPos + 12);
    const uint32_t cdOffset = readU32LE(data + eocdPos + 16);

    if (static_cast<size_t>(cdOffset) > totalSize ||
        static_cast<size_t>(cdSize) > totalSize - static_cast<size_t>(cdOffset)) {
        outError = "Diretorio central do zip corrompido.";
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(destDir, ec);
    if (ec) {
        outError = "Nao foi possivel criar a pasta de destino: " + ec.message();
        return false;
    }

    const size_t cdEnd = static_cast<size_t>(cdOffset) + static_cast<size_t>(cdSize);
    size_t cdPos = static_cast<size_t>(cdOffset);
    size_t extractedFiles = 0;

    std::vector<uint8_t> outBuf(65536);

    for (uint16_t i = 0; i < totalEntries; ++i) {
        if (cdPos + 46 > totalSize || cdPos + 46 > cdEnd) {
            outError = "Entrada truncada no diretorio central do zip.";
            return false;
        }
        if (readU32LE(data + cdPos) != 0x02014b50U) {
            outError = "Assinatura invalida no diretorio central do zip.";
            return false;
        }

        const uint16_t method = readU16LE(data + cdPos + 10);
        const uint32_t compSize = readU32LE(data + cdPos + 20);
        // Note: sizes come from Central Directory (safe even when local header uses data descriptor bit 3)
        const uint16_t nameLen = readU16LE(data + cdPos + 28);
        const uint16_t extraLen = readU16LE(data + cdPos + 30);
        const uint16_t commentLen = readU16LE(data + cdPos + 32);
        const uint32_t localOffset = readU32LE(data + cdPos + 42);

        const size_t entryRecordSize = 46U + nameLen + extraLen + commentLen;
        if (entryRecordSize > totalSize - cdPos) {
            outError = "Metadados do zip excedem o tamanho do arquivo.";
            return false;
        }

        const std::string rawName(reinterpret_cast<const char*>(data + cdPos + 46), nameLen);
        cdPos += entryRecordSize;

        if (!rawName.empty() && (rawName.back() == '/' || rawName.back() == '\\')) {
            continue;
        }

        std::string safeRelName;
        if (!isSafeZipEntryName(rawName, safeRelName)) {
            outError = "Entrada insegura rejeitada no zip (path traversal): " + rawName;
            return false;
        }

        if (static_cast<size_t>(localOffset) + 30 > totalSize) {
            outError = "Cabecalho local do zip fora dos limites: " + safeRelName;
            return false;
        }
        if (readU32LE(data + localOffset) != 0x04034b50U) {
            outError = "Assinatura de cabecalho local invalida no zip: " + safeRelName;
            return false;
        }

        const uint16_t localNameLen = readU16LE(data + localOffset + 26);
        const uint16_t localExtraLen = readU16LE(data + localOffset + 28);
        const size_t dataOff = static_cast<size_t>(localOffset) + 30U + localNameLen + localExtraLen;
        if (dataOff > totalSize || static_cast<size_t>(compSize) > totalSize - dataOff) {
            outError = "Dados comprimidos fora dos limites no zip: " + safeRelName;
            return false;
        }

        const std::filesystem::path outPath = destDir / std::filesystem::path(safeRelName);
        if (outPath.has_parent_path()) {
            std::filesystem::create_directories(outPath.parent_path(), ec);
            if (ec) {
                outError = "Falha ao criar subpasta para " + safeRelName + ": " + ec.message();
                return false;
            }
        }

        std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            outError = "Nao foi possivel gravar arquivo extraido: " + safeRelName;
            return false;
        }

        const uint8_t* compPtr = data + dataOff;
        if (method == 0) {
            if (compSize > 0) {
                out.write(reinterpret_cast<const char*>(compPtr), static_cast<std::streamsize>(compSize));
            }
        } else if (method == 8) {
            z_stream zs{};
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
                out.close();
                outError = "Falha ao inicializar descompressor zlib para: " + safeRelName;
                return false;
            }

            zs.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(compPtr));
            zs.avail_in = static_cast<uInt>(compSize);

            int zret = Z_OK;
            while (zret != Z_STREAM_END) {
                zs.next_out = reinterpret_cast<Bytef*>(outBuf.data());
                zs.avail_out = static_cast<uInt>(outBuf.size());

                zret = inflate(&zs, Z_NO_FLUSH);
                const size_t produced = outBuf.size() - zs.avail_out;
                if (produced > 0) {
                    out.write(reinterpret_cast<const char*>(outBuf.data()), static_cast<std::streamsize>(produced));
                    if (!out.good()) {
                        inflateEnd(&zs);
                        out.close();
                        outError = "Erro de escrita ao extrair: " + safeRelName;
                        return false;
                    }
                }
                if (zret != Z_OK && zret != Z_STREAM_END) {
                    inflateEnd(&zs);
                    out.close();
                    outError = "Falha ao descomprimir entrada zip (codigo zlib " + std::to_string(zret) + "): " + safeRelName;
                    return false;
                }
            }
            inflateEnd(&zs);
        } else {
            out.close();
            outError = "Metodo de compressao zip nao suportado (" + std::to_string(method) + "): " + safeRelName;
            return false;
        }

        out.flush();
        const bool writeOk = out.good();
        out.close();
        if (!writeOk) {
            outError = "Falha ao finalizar gravacao do arquivo: " + safeRelName;
            return false;
        }

        ++extractedFiles;
    }

    if (extractedFiles == 0) {
        outError = "Arquivo zip vazio: " + zipPath.filename().string();
        return false;
    }
    return true;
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
        log(sys.shortName + ": " + outError);
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(coresDir, ec);
    if (ec) {
        outError = "Nao foi possivel criar a pasta cores/: " + ec.message();
        log(sys.shortName + ": " + outError);
        return false;
    }

    const std::string url = buildCoreDownloadUrl(coreName);
    const std::filesystem::path zipPath = coresDir / (coreName + ".tmp.zip");

    setStatus("Baixando " + sys.shortName + " (" + coreName + ")...");
    log("Iniciando download: " + url);

    std::ofstream out(zipPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = "Nao foi possivel criar arquivo temporario em " + coresDir.string();
        log(sys.shortName + ": " + outError);
        return false;
    }

    CURL* curl = curl_easy_init();
    if (!curl) {
        out.close();
        std::filesystem::remove(zipPath, ec);
        outError = "Falha ao inicializar libcurl.";
        log(sys.shortName + ": " + outError);
        return false;
    }

    char errBuf[CURL_ERROR_SIZE] = {};
    ProgressContext pctx{&progress_, itemIndex, itemCount};
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "RetroHubEmu/0.1 (libretro-downloader)");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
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
        log(sys.shortName + ": " + outError);
        return false;
    }

    setStatus("Extraindo " + sys.shortName + "...");
    if (!extractZipFile(zipPath, coresDir, outError)) {
        std::filesystem::remove(zipPath, ec);
        log(sys.shortName + ": " + outError);
        return false;
    }

    std::filesystem::remove(zipPath, ec);

    if (findCoreBinary(sys, coresDir).empty()) {
        outError = "Core extraido, mas binario esperado nao encontrado para " + sys.shortName + " (" + coreName + coreSharedLibExtension() + ").";
        log(sys.shortName + ": " + outError);
        return false;
    }

    log("Core instalado com sucesso: " + sys.shortName + " (" + coreName + coreSharedLibExtension() + ")");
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
        std::string lastErr;
        for (size_t i = 0; i < missing.size() && !shuttingDown_.load(); ++i) {
            std::string err;
            if (downloadAndExtractOne(missing[i], coresDir, static_cast<int>(i), static_cast<int>(missing.size()), err)) {
                ++okCount;
            } else {
                ++failCount;
                lastErr = err;
                pushNotification("Erro ao baixar " + missing[i].shortName, err, true);
            }
        }

        progress_.store(1.0f);
        if (failCount == 0) {
            setStatus("Download concluido! " + std::to_string(okCount) + " core(s) instalado(s).");
            pushNotification("Cores instalados!", std::to_string(okCount) + " core(s) pronto(s) em cores/.", false);
        } else {
            setStatus("Erro: " + std::to_string(okCount) + " ok, " + std::to_string(failCount) + " erro(s). Ultimo: " + lastErr);
        }
        busy_.store(false);
    }).detach();
}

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
        log("Consultando release RPCS3: " + rpcs3LatestApiUrl());
        std::string json;
        CURL* apiCurl = curl_easy_init();
        if (!apiCurl) {
            setStatus("Erro: Falha ao inicializar libcurl.");
            log("RPCS3: Falha ao inicializar libcurl.");
            pushNotification("Erro RPCS3", "Falha ao inicializar libcurl.", true);
            busy_.store(false);
            return;
        }
        char apiErrBuf[CURL_ERROR_SIZE] = {};
        curl_easy_setopt(apiCurl, CURLOPT_URL, rpcs3LatestApiUrl().c_str());
        curl_easy_setopt(apiCurl, CURLOPT_USERAGENT, "RetroHubEmu/0.1 (rpcs3-downloader)");
        curl_easy_setopt(apiCurl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(apiCurl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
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
            log("RPCS3: " + err);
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
            log("RPCS3: " + err);
            pushNotification("Erro RPCS3", err, true);
            busy_.store(false);
            return;
        }

        setStatus("Baixando RPCS3 oficial...");
        log("Iniciando download RPCS3: " + assetUrl);
        std::ofstream out(dlPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            const std::string err = "Nao foi possivel gravar em " + destDir.string();
            setStatus("Erro: " + err);
            log("RPCS3: " + err);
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
        curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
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
            log("RPCS3: " + err);
            pushNotification("Erro RPCS3", err, true);
            busy_.store(false);
            return;
        }

#if defined(_WIN32)
        setStatus("Extraindo RPCS3...");
        std::string extractErr;
        if (!extract7zToDir(dlPath, destDir, extractErr)) {
            setStatus(extractErr);
            log("RPCS3: " + extractErr);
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
        log("RPCS3 instalado com sucesso em emulators/rpcs3/.");
        pushNotification("RPCS3 instalado!", "Agora instale o firmware PS3UPDAT.PUP dentro do RPCS3.", false);
        busy_.store(false);
    }).detach();
}

std::string CoreDownloader::edenLatestApiUrl() {
    return "https://git.eden-emu.dev/api/v1/repos/eden-emu/eden/releases?limit=1";
}

void CoreDownloader::downloadEdenAsync(const std::filesystem::path& emulatorsDir) {
    bool expected = false;
    if (!busy_.compare_exchange_strong(expected, true)) {
        return;
    }
    progress_.store(0.0f);

    std::thread([this, emulatorsDir]() {
        const std::filesystem::path destDir = emulatorsDir / "eden";
        std::error_code ec;
        std::filesystem::create_directories(destDir / "user" / "keys", ec);

        setStatus("Consultando ultima versao oficial do Eden (Switch)...");
        log("Consultando release Eden: " + edenLatestApiUrl());
        std::string json;
        CURL* apiCurl = curl_easy_init();
        if (!apiCurl) {
            setStatus("Erro: Falha ao inicializar libcurl.");
            log("Eden: Falha ao inicializar libcurl.");
            pushNotification("Erro Eden", "Falha ao inicializar libcurl.", true);
            busy_.store(false);
            return;
        }
        char apiErrBuf[CURL_ERROR_SIZE] = {};
        curl_easy_setopt(apiCurl, CURLOPT_URL, edenLatestApiUrl().c_str());
        curl_easy_setopt(apiCurl, CURLOPT_USERAGENT, "RetroHubEmu/0.1 (eden-downloader)");
        curl_easy_setopt(apiCurl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(apiCurl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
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
            const std::string err = "Falha ao consultar Eden Releases (HTTP " + std::to_string(apiCode) + "): " + detail;
            setStatus("Erro: " + err);
            log("Eden: " + err);
            pushNotification("Erro Eden (Switch)", err, true);
            busy_.store(false);
            return;
        }

#if defined(_WIN32)
        // Always use MSVC standard build (compatible with Ivy Bridge i7-3770 without AVX2)
        const std::string assetUrl = findFirstAssetUrl(json, "amd64-msvc-standard.zip");
        const std::filesystem::path dlPath = destDir / "eden_latest.zip";
#else
        std::string assetUrl = findFirstAssetUrl(json, "legacy-gcc-standard.AppImage");
        if (assetUrl.empty()) {
            assetUrl = findFirstAssetUrl(json, "amd64-gcc-standard.AppImage");
        }
        const std::filesystem::path dlPath = destDir / "eden";
#endif
        if (assetUrl.empty()) {
            const std::string err = "Nao foi possivel localizar o pacote do Eden na release.";
            setStatus("Erro: " + err);
            log("Eden: " + err);
            pushNotification("Erro Eden (Switch)", err, true);
            busy_.store(false);
            return;
        }

        setStatus("Baixando Eden (Nintendo Switch)...");
        log("Iniciando download Eden: " + assetUrl);
        std::ofstream out(dlPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            const std::string err = "Nao foi possivel gravar em " + destDir.string();
            setStatus("Erro: " + err);
            log("Eden: " + err);
            pushNotification("Erro Eden (Switch)", err, true);
            busy_.store(false);
            return;
        }

        char errBuf[CURL_ERROR_SIZE] = {};
        CURL* curl = curl_easy_init();
        ProgressContext pctx{&progress_, 0, 1};
        curl_easy_setopt(curl, CURLOPT_URL, assetUrl.c_str());
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "RetroHubEmu/0.1 (eden-downloader)");
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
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
            const std::string err = "Download do Eden falhou (HTTP " + std::to_string(httpCode) + "): " + detail;
            setStatus("Erro: " + err);
            log("Eden: " + err);
            pushNotification("Erro Eden (Switch)", err, true);
            busy_.store(false);
            return;
        }

#if defined(_WIN32)
        setStatus("Extraindo Eden (Nintendo Switch)...");
        std::string extractErr;
        if (!extractZipFile(dlPath, destDir, extractErr)) {
            std::filesystem::remove(dlPath, ec);
            setStatus("Erro: " + extractErr);
            log("Eden: " + extractErr);
            pushNotification("Erro ao extrair Eden", extractErr, true);
            busy_.store(false);
            return;
        }
        std::filesystem::remove(dlPath, ec);
        if (!std::filesystem::is_regular_file(destDir / "eden.exe", ec)) {
            const std::string err = "Eden extraido, mas eden.exe nao foi encontrado em emulators/eden/.";
            setStatus("Erro: " + err);
            log("Eden: " + err);
            pushNotification("Erro Eden (Switch)", err, true);
            busy_.store(false);
            return;
        }
#else
        std::filesystem::permissions(
            dlPath,
            std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec | std::filesystem::perms::others_exec,
            std::filesystem::perm_options::add,
            ec
        );
#endif
        progress_.store(1.0f);
        setStatus("Eden (Switch) instalado! Coloque prod.keys em emulators/eden/user/keys/ e instale o firmware.");
        log("Eden (Switch) instalado com sucesso em emulators/eden/.");
        pushNotification("Eden (Switch) instalado!", "Coloque prod.keys em emulators/eden/user/keys/ e instale o firmware no Eden.", false);
        busy_.store(false);
    }).detach();
}

} // namespace retrohub
