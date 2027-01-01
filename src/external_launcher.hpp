#pragma once

#include <filesystem>
#include <string>

namespace retrohub {

void openUrlInBrowser(const std::string& url);

bool openFolderInExplorer(const std::filesystem::path& dir, std::string& outError);

void copyTextToClipboard(const std::string& text);

} // namespace retrohub
