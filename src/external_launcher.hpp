#pragma once

#include <filesystem>
#include <string>

namespace retrohub {

bool launchExternalGame(const std::filesystem::path& emulatorExe,
                        const std::filesystem::path& romPath,
                        bool noGui,
                        std::string& outError);

void openUrlInBrowser(const std::string& url);

} // namespace retrohub
