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

namespace {

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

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

    const std::filesystem::path exeAbsPath = std::filesystem::absolute(emulatorExe, ec);
    const std::filesystem::path romAbsPath = std::filesystem::absolute(romPath, ec);
    const std::filesystem::path workDirPath = exeAbsPath.parent_path();

#if defined(_WIN32)
    std::wstring args;
    if (noGui) {
        args += L"--no-gui ";
    }
    args += L"\"" + romAbsPath.wstring() + L"\"";

    HINSTANCE res = ShellExecuteW(nullptr, L"open", exeAbsPath.c_str(), args.c_str(),
                                  workDirPath.empty() ? nullptr : workDirPath.c_str(), SW_SHOWNORMAL);
    if (reinterpret_cast<intptr_t>(res) <= 32) {
        outError = "Falha ao iniciar " + emulatorExe.filename().string() + " (codigo " +
                   std::to_string(reinterpret_cast<intptr_t>(res)) + ").";
        return false;
    }
    return true;
#else
    const std::string exeAbs = exeAbsPath.string();
    const std::string romAbs = romAbsPath.string();
    const std::string workDir = workDirPath.string();

    pid_t pid = fork();
    if (pid < 0) {
        outError = "Falha ao criar processo (fork).";
        return false;
    }
    if (pid == 0) {
        if (!workDir.empty()) {
            if (chdir(workDir.c_str()) != 0) {}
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

bool launchSwitchGame(const std::filesystem::path& emulatorExe,
                      const std::filesystem::path& romPath,
                      bool fullscreen,
                      std::string& outError) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(emulatorExe, ec)) {
        outError = "Emulador de Switch nao encontrado: " + emulatorExe.string();
        return false;
    }
    if (!std::filesystem::is_regular_file(romPath, ec)) {
        outError = "Arquivo do jogo nao encontrado: " + romPath.string();
        return false;
    }

    const std::string stem = toLowerCopy(emulatorExe.stem().string());
    const bool isRyujinxFamily =
        (stem.find("ryujinx") != std::string::npos || stem.find("ryubing") != std::string::npos);

    const std::filesystem::path exeAbsPath = std::filesystem::absolute(emulatorExe, ec);
    const std::filesystem::path romAbsPath = std::filesystem::absolute(romPath, ec);
    const std::filesystem::path workDirPath = exeAbsPath.parent_path();

#if defined(_WIN32)
    std::wstring args;
    if (!isRyujinxFamily) {
        if (fullscreen) {
            args += L"-f ";
        }
        args += L"-g ";
    }
    args += L"\"" + romAbsPath.wstring() + L"\"";

    HINSTANCE res = ShellExecuteW(nullptr, L"open", exeAbsPath.c_str(), args.c_str(),
                                  workDirPath.empty() ? nullptr : workDirPath.c_str(), SW_SHOWNORMAL);
    if (reinterpret_cast<intptr_t>(res) <= 32) {
        outError = "Falha ao iniciar " + emulatorExe.filename().string() + " (codigo " +
                   std::to_string(reinterpret_cast<intptr_t>(res)) + ").";
        return false;
    }
    return true;
#else
    const std::string exeAbs = exeAbsPath.string();
    const std::string romAbs = romAbsPath.string();
    const std::string workDir = workDirPath.string();

    pid_t pid = fork();
    if (pid < 0) {
        outError = "Falha ao criar processo (fork).";
        return false;
    }
    if (pid == 0) {
        if (!workDir.empty()) {
            if (chdir(workDir.c_str()) != 0) {}
        }
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(exeAbs.c_str()));
        std::string fFlag = "-f";
        std::string gFlag = "-g";
        if (!isRyujinxFamily) {
            if (fullscreen) {
                argv.push_back(const_cast<char*>(fFlag.c_str()));
            }
            argv.push_back(const_cast<char*>(gFlag.c_str()));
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
