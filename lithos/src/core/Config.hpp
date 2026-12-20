#pragma once

#include "core/Types.hpp"
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace lithos {

enum class BackendPref : uint32_t {
    Auto = 0,
    Vulkan = 1,
    OpenGL = 2,
    CPU = 3
};

inline constexpr uint32_t kBackendPrefCount = 4;

inline constexpr std::string_view backendPrefName(BackendPref b) {
    switch (b) {
        case BackendPref::Auto:   return "AUTO";
        case BackendPref::Vulkan: return "VULKAN";
        case BackendPref::OpenGL: return "GL 4.3";
        case BackendPref::CPU:    return "CPU";
    }
    return "AUTO";
}

inline constexpr std::string_view backendPrefKey(BackendPref b) {
    switch (b) {
        case BackendPref::Auto:   return "auto";
        case BackendPref::Vulkan: return "vulkan";
        case BackendPref::OpenGL: return "gl";
        case BackendPref::CPU:    return "cpu";
    }
    return "auto";
}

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

inline constexpr std::array<GridPreset, 5> kGridPresets{{
    {  512,  256,  "512x256",    19 },
    { 1024,  512, "1024x512",    71 },
    { 2048, 1024, "2048x1024",  282 },
    { 4096, 2048, "4096x2048", 1130 },
    { 8192, 4096, "8192x4096", 4520 }
}};

enum class MemorySafety : uint8_t {
    Safe = 0,
    Tight = 1,
    OverBudget = 2
};

struct SystemMemoryInfo {
    uint64_t totalRamMB = 8192;
    uint64_t availRamMB = 4096;
    uint64_t estVramBudgetMB = 4096;
};

struct GridMemoryCheck {
    uint32_t estVramMB = 0;
    uint32_t estRamMB = 0;
    uint64_t availRamMB = 4096;
    uint64_t budgetVramMB = 4096;
    MemorySafety safety = MemorySafety::Safe;
};

inline constexpr std::array<float, 5> kSimSpeedPresets{{ 0.25f, 0.5f, 1.0f, 2.0f, 4.0f }};

inline constexpr const char* simSpeedLabel(float speed) {
    if (speed < 0.375f) return "0.25X";
    if (speed < 0.75f)  return "0.5X";
    if (speed < 1.5f)   return "1X";
    if (speed < 3.0f)   return "2X";
    return "4X";
}

inline constexpr std::array<int, 6> kFpsLockPresets{{ 0, 30, 60, 120, 144, 240 }};

inline constexpr const char* fpsLockLabel(int fps) {
    if (fps <= 0) return "MAX";
    if (fps == 30) return "30";
    if (fps == 60) return "60";
    if (fps == 120) return "120";
    if (fps == 144) return "144";
    if (fps == 240) return "240";
    return "LOCK";
}

struct AppSettings {
#if defined(__ANDROID__) || defined(LITHOS_ANDROID_LITE)
    BackendPref backend = BackendPref::CPU;
    uint32_t gridWidth = 512;
    uint32_t gridHeight = 256;
    bool fullscreen = true;
#else
    BackendPref backend = BackendPref::Auto;
    uint32_t gridWidth = kDefaultGridWidth;
    uint32_t gridHeight = kDefaultGridHeight;
    bool fullscreen = false;
#endif
    uint32_t seed = 1337;
    std::string snapshotPath = "lithos_world.bin";
    PresentModePref presentMode = PresentModePref::VSync;
    int targetFps = 0; // 0 = unlimited / VSync / display rate; or 30, 60, 120, 144, 240
    bool enableValidation = false;
    bool showLauncherOnStartup = true;
    float simSpeed = 1.0f;
    bool globeView = false;
    bool autoDisasters = true;
    bool autoCO2 = true;
    bool fullWeatherEnabled = true;
    InterpMode interpMode = InterpMode::BicubicAA;
    bool showRivers = true;
    bool showCurrents = false;
    bool sliceOpen = false;
    uint32_t lastEarthEra = uint32_t(EarthEra::Modern);
    int windowWidth = 1440;
    int windowHeight = 860;

    static AppSettings defaults() { return AppSettings{}; }
};

std::string resolveConfigPath();
bool loadAppSettings(AppSettings& outSettings);
bool saveAppSettings(const AppSettings& settings);
uint32_t findGridPresetIndex(uint32_t w, uint32_t h);
uint32_t findSimSpeedIndex(float speed);
uint32_t estimateGridVramMB(uint32_t w, uint32_t h, bool fullWeather = true);
SystemMemoryInfo querySystemMemoryInfo();
GridMemoryCheck evaluateGridMemoryBudget(uint32_t w, uint32_t h, bool fullWeather, bool isCpuBackend);

} // namespace lithos
