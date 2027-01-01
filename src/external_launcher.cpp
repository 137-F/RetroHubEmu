#include "external_launcher.hpp"

#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#else
#include <sys/types.h>
#include <unistd.h>
#endif

namespace retrohub {

void openUrlInBrowser(const std::string& url) {
    SDL_OpenURL(url.c_str());
}

bool openFolderInExplorer(const std::filesystem::path& dir, std::string& outError) {
    std::error_code ec;
    if (!dir.empty() && !std::filesystem::exists(dir, ec)) {
        std::filesystem::create_directories(dir, ec);
        if (ec) {
            outError = "Falha ao criar pasta: " + dir.string();
            return false;
        }
    }

    const std::filesystem::path absPath = std::filesystem::absolute(dir, ec);
    if (ec || absPath.empty()) {
        outError = "Caminho invalido: " + dir.string();
        return false;
    }

#if defined(_WIN32)
    HINSTANCE res = ShellExecuteW(nullptr, L"open", absPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<intptr_t>(res) <= 32) {
        outError = "Falha ao abrir pasta no Explorer (codigo " +
                   std::to_string(reinterpret_cast<intptr_t>(res)) + ").";
        return false;
    }
    return true;
#elif defined(__APPLE__)
    const std::string absStr = absPath.string();
    pid_t pid = fork();
    if (pid < 0) {
        outError = "Falha ao criar processo (fork).";
        return false;
    }
    if (pid == 0) {
        execlp("open", "open", absStr.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    return true;
#else
    const std::string absStr = absPath.string();
    pid_t pid = fork();
    if (pid < 0) {
        outError = "Falha ao criar processo (fork).";
        return false;
    }
    if (pid == 0) {
        execlp("xdg-open", "xdg-open", absStr.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    return true;
#endif
}

void copyTextToClipboard(const std::string& text) {
    SDL_SetClipboardText(text.c_str());
}

} // namespace retrohub
