#include "external_launcher.hpp"

#include <SDL.h>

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
#include <vector>
#endif

namespace retrohub {

bool launchExternalGame(const std::filesystem::path& emulatorExe,
                        const std::filesystem::path& romPath,
                        bool noGui,
                        std::string& outError) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(emulatorExe, ec)) {
        outError = "Executavel nao encontrado: " + emulatorExe.string();
        return false;
    }
    if (!std::filesystem::is_regular_file(romPath, ec)) {
        outError = "Arquivo do jogo nao encontrado: " + romPath.string();
        return false;
    }

    const std::string exeAbs = std::filesystem::absolute(emulatorExe, ec).string();
    const std::string romAbs = std::filesystem::absolute(romPath, ec).string();
    const std::string workDir = std::filesystem::absolute(emulatorExe, ec).parent_path().string();

#if defined(_WIN32)
    std::string args;
    if (noGui) {
        args += "--no-gui ";
    }
    args += "\"" + romAbs + "\"";

    HINSTANCE res = ShellExecuteA(nullptr, "open", exeAbs.c_str(), args.c_str(), workDir.c_str(), SW_SHOWNORMAL);
    if (reinterpret_cast<intptr_t>(res) <= 32) {
        outError = "Falha ao iniciar " + emulatorExe.filename().string() + " (codigo " +
                   std::to_string(reinterpret_cast<intptr_t>(res)) + ").";
        return false;
    }
    return true;
#else
    pid_t pid = fork();
    if (pid < 0) {
        outError = "Falha ao criar processo (fork).";
        return false;
    }
    if (pid == 0) {
        if (!workDir.empty()) {
            (void)chdir(workDir.c_str());
        }
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(exeAbs.c_str()));
        std::string noGuiFlag = "--no-gui";
        if (noGui) {
            argv.push_back(const_cast<char*>(noGuiFlag.c_str()));
        }
        argv.push_back(const_cast<char*>(romAbs.c_str()));
        argv.push_back(nullptr);
        execv(exeAbs.c_str(), argv.data());
        _exit(127);
    }
    return true;
#endif
}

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

    const std::string absPath = std::filesystem::absolute(dir, ec).string();
    if (ec || absPath.empty()) {
        outError = "Caminho invalido: " + dir.string();
        return false;
    }

#if defined(_WIN32)
    HINSTANCE res = ShellExecuteA(nullptr, "open", absPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<intptr_t>(res) <= 32) {
        outError = "Falha ao abrir pasta no Explorer (codigo " +
                   std::to_string(reinterpret_cast<intptr_t>(res)) + ").";
        return false;
    }
    return true;
#elif defined(__APPLE__)
    pid_t pid = fork();
    if (pid < 0) {
        outError = "Falha ao criar processo (fork).";
        return false;
    }
    if (pid == 0) {
        execlp("open", "open", absPath.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    return true;
#else
    pid_t pid = fork();
    if (pid < 0) {
        outError = "Falha ao criar processo (fork).";
        return false;
    }
    if (pid == 0) {
        execlp("xdg-open", "xdg-open", absPath.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    return true;
#endif
}

void copyTextToClipboard(const std::string& text) {
    SDL_SetClipboardText(text.c_str());
}

} // namespace retrohub
