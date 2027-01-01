#pragma once

#include <filesystem>
#include <string>

namespace retrohub {

struct Rpcs3TuningParams {
    int resolutionScale = 150;      // 100=720p, 125=900p, 150=1080p, 200=1440p
    int spuThreads = 2;             // Sweet spot for i7-3770 4C/8T
    int anisotropicFilter = 8;      // Free on GTX 1060 5GB
    bool asyncShaders = true;       // Avoids stutter during gameplay
    bool vsync = true;
    int frameLimit = 60;
};

std::string generateRpcs3ConfigYaml(const Rpcs3TuningParams& params);

bool applyRpcs3ConfigProfile(const std::filesystem::path& emulatorsDir,
                             const std::string& rpcs3ExePath,
                             const Rpcs3TuningParams& params,
                             std::filesystem::path& outWrittenPath,
                             std::string& outError);

} // namespace retrohub
