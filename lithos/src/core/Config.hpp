#pragma once

#include "core/Types.hpp"
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace lithos {

enum class PresentModePref : uint32_t {
    VSync = 0,
    Mailbox = 1,
    Immediate = 2
};

inline constexpr uint32_t kPresentModeCount = 3;

inline constexpr std::string_view presentModeName(PresentModePref m) {
    switch (m) {
        case PresentModePref::VSync:     return "VSYNC";
        case PresentModePref::Mailbox:   return "MAILBOX";
        case PresentModePref::Immediate: return "IMMEDIATE";
    }
    return "VSYNC";
}

struct GridPreset {
    uint32_t width;
    uint32_t height;
    const char* label;
    uint32_t approxVramMB;
};

inline constexpr std::array<GridPreset, 4> kGridPresets{{
    {  512,  256,  "512x256",    18 },
    { 1024,  512, "1024x512",    72 },
    { 2048, 1024, "2048x1024",  288 },
    { 4096, 2048, "4096x2048", 1152 }
}};

struct AppSettings {
    uint32_t gridWidth = kDefaultGridWidth;
    uint32_t gridHeight = kDefaultGridHeight;
    uint32_t seed = 1337;
    std::string snapshotPath = "lithos_world.bin";
    bool fullscreen = false;
    PresentModePref presentMode = PresentModePref::VSync;
    bool enableValidation = false;
    bool showLauncherOnStartup = true;
    int windowWidth = 1440;
    int windowHeight = 860;

    static AppSettings defaults() { return AppSettings{}; }
};

std::string resolveConfigPath();
bool loadAppSettings(AppSettings& outSettings);
bool saveAppSettings(const AppSettings& settings);
uint32_t findGridPresetIndex(uint32_t w, uint32_t h);
uint32_t estimateGridVramMB(uint32_t w, uint32_t h);

} // namespace lithos
