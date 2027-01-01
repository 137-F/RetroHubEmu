#pragma once

#include <filesystem>
#include <string>

namespace retrohub {

bool launchExternalGame(const std::filesystem::path& emulatorExe,
                        const std::filesystem::path& romPath,
                        bool noGui,
                        std::string& outError);

bool launchSwitchGame(const std::filesystem::path& emulatorExe,
                      const std::filesystem::path& romPath,
                      bool fullscreen,
                      std::string& outError);

void openUrlInBrowser(const std::string& url);

bool openFolderInExplorer(const std::filesystem::path& dir, std::string& outError);

void copyTextToClipboard(const std::string& text);

} // namespace retrohub
