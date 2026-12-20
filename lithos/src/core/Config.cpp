#include "core/Config.hpp"

#include <SDL3/SDL_filesystem.h>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#elif defined(__unix__) || defined(__APPLE__)
#  include <unistd.h>
#endif

namespace lithos {

namespace {

std::string trim(std::string s) {
    auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
}

bool parseBool(const std::string& v, bool fallback) {
    if (v == "1" || v == "true" || v == "TRUE" || v == "yes" || v == "on") return true;
    if (v == "0" || v == "false" || v == "FALSE" || v == "no" || v == "off") return false;
    return fallback;
}

} // namespace

std::string resolveConfigPath() {
    std::filesystem::path dir;
#if defined(_WIN32)
    if (const char* appdata = std::getenv("APPDATA"); appdata && appdata[0] != '\0') {
        dir = std::filesystem::path(appdata) / "Lithos";
    } else if (char* pref = SDL_GetPrefPath("lithos", "Lithos"); pref != nullptr) {
        dir = std::filesystem::path(pref);
        SDL_free(pref);
    } else {
        return "lithos.cfg";
    }
#elif defined(__ANDROID__)
    if (char* pref = SDL_GetPrefPath("lithos", "Lithos"); pref != nullptr) {
        dir = std::filesystem::path(pref);
        SDL_free(pref);
    } else {
        return "lithos.cfg";
    }
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && xdg[0] != '\0') {
        dir = std::filesystem::path(xdg) / "lithos";
    } else if (const char* home = std::getenv("HOME"); home && home[0] != '\0') {
        dir = std::filesystem::path(home) / ".config" / "lithos";
    } else if (char* pref = SDL_GetPrefPath("lithos", "Lithos"); pref != nullptr) {
        dir = std::filesystem::path(pref);
        SDL_free(pref);
    } else {
        return "lithos.cfg";
    }
#endif
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        return "lithos.cfg";
    }
    return (dir / "lithos.cfg").string();
}

uint32_t findGridPresetIndex(uint32_t w, uint32_t h) {
    for (uint32_t i = 0; i < uint32_t(kGridPresets.size()); ++i) {
        if (kGridPresets[i].width == w && kGridPresets[i].height == h) return i;
    }
#if defined(__ANDROID__) || defined(LITHOS_ANDROID_LITE)
    return 0; // default 512x256 on Android Lite
#else
    return 2; // default 2048x1024 on desktop
#endif
}

uint32_t findSimSpeedIndex(float speed) {
    uint32_t best = 2; // 1.0x
    float bestDist = 1e9f;
    for (uint32_t i = 0; i < uint32_t(kSimSpeedPresets.size()); ++i) {
        float d = std::fabs(kSimSpeedPresets[i] - speed);
        if (d < bestDist) {
            bestDist = d;
            best = i;
        }
    }
    return best;
}

uint32_t estimateGridVramMB(uint32_t w, uint32_t h, bool fullWeather) {
    // Exact compacted single-live + shared-scratch GPU allocation (~132 B/px fullWeather, ~124 B/px lite) + 7% driver margin
    double bytesPerPx = fullWeather ? 132.0 : 124.0;
    double bytes = double(w) * double(h) * bytesPerPx * 1.07;
    return std::max(1u, uint32_t(std::lround(bytes / (1024.0 * 1024.0))));
}

SystemMemoryInfo querySystemMemoryInfo() {
    static SystemMemoryInfo cached{};
    static auto lastProbe = std::chrono::steady_clock::time_point{};
    auto now = std::chrono::steady_clock::now();
    if (lastProbe.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - lastProbe).count() < 1000) {
        return cached;
    }
    lastProbe = now;

    SystemMemoryInfo info{};
#if defined(_WIN32)
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        info.totalRamMB = uint64_t(ms.ullTotalPhys / (1024ULL * 1024ULL));
        info.availRamMB = uint64_t(ms.ullAvailPhys / (1024ULL * 1024ULL));
    }
#elif defined(__linux__)
    std::ifstream mf("/proc/meminfo");
    if (mf) {
        std::string key;
        uint64_t valKb = 0;
        std::string unit;
        uint64_t totalKb = 0, availKb = 0, freeKb = 0;
        while (mf >> key >> valKb) {
            std::getline(mf, unit);
            if (key == "MemTotal:") totalKb = valKb;
            else if (key == "MemAvailable:") availKb = valKb;
            else if (key == "MemFree:") freeKb = valKb;
        }
        if (totalKb > 0) info.totalRamMB = totalKb / 1024ULL;
        if (availKb > 0) info.availRamMB = availKb / 1024ULL;
        else if (freeKb > 0) info.availRamMB = freeKb / 1024ULL;
    }
#elif defined(_SC_PHYS_PAGES) && defined(_SC_PAGESIZE)
    long pages = sysconf(_SC_PHYS_PAGES);
    long psize = sysconf(_SC_PAGESIZE);
    if (pages > 0 && psize > 0) {
        info.totalRamMB = (uint64_t(pages) * uint64_t(psize)) / (1024ULL * 1024ULL);
        info.availRamMB = (info.totalRamMB * 65ULL) / 100ULL;
    }
#endif
    if (info.totalRamMB == 0) info.totalRamMB = 8192;
    if (info.availRamMB == 0) info.availRamMB = info.totalRamMB / 2ULL;
    // Conservative VRAM+GTT headroom estimate: dedicated/shared GPUs typically handle up to ~60% of total system RAM
    // without driver/pagefile thrash (clamped at 2048..16384 MB when exact DXGI/NVML query isn't present).
    info.estVramBudgetMB = std::clamp<uint64_t>((info.totalRamMB * 55ULL) / 100ULL, 1536ULL, 16384ULL);
    cached = info;
    return info;
}

GridMemoryCheck evaluateGridMemoryBudget(uint32_t w, uint32_t h, bool fullWeather, bool isCpuBackend) {
    SystemMemoryInfo sys = querySystemMemoryInfo();
    GridMemoryCheck out{};
    out.availRamMB = sys.availRamMB;
    out.budgetVramMB = sys.estVramBudgetMB;

    double px = double(w) * double(h);
    if (isCpuBackend) {
        out.estVramMB = 0;
        // Compacted CPU single-live + 4 shared scratch arrays (~256 B/px Weather ON, ~240 B/px Weather OFF) + framebuffer
        double cpuBytes = px * (fullWeather ? 256.0 : 240.0) + 32.0 * 1024.0 * 1024.0;
        out.estRamMB = std::max(8u, uint32_t(std::lround(cpuBytes / (1024.0 * 1024.0))));
        double ratio = double(out.estRamMB) / double(std::max<uint64_t>(256ULL, sys.availRamMB));
        if (ratio > 0.85) out.safety = MemorySafety::OverBudget;
        else if (ratio > 0.62) out.safety = MemorySafety::Tight;
        else out.safety = MemorySafety::Safe;
    } else {
        out.estVramMB = estimateGridVramMB(w, h, fullWeather);
        // Host RAM offload (plate buffers, LUTs, telemetry staging) ~20 B/px + 64 MB base
        double hostBytes = px * 20.0 + 64.0 * 1024.0 * 1024.0;
        out.estRamMB = std::max(64u, uint32_t(std::lround(hostBytes / (1024.0 * 1024.0))));
        double vRatio = double(out.estVramMB) / double(std::max<uint64_t>(512ULL, sys.estVramBudgetMB));
        double rRatio = double(out.estRamMB) / double(std::max<uint64_t>(256ULL, sys.availRamMB));
        double worst = std::max(vRatio, rRatio);
        if (worst > 0.90) out.safety = MemorySafety::OverBudget;
        else if (worst > 0.68) out.safety = MemorySafety::Tight;
        else out.safety = MemorySafety::Safe;
    }
    return out;
}

bool loadAppSettings(AppSettings& outSettings) {
    AppSettings s = AppSettings::defaults();
    std::string path = resolveConfigPath();
    std::ifstream f(path);
    if (!f) {
        outSettings = s;
        return false;
    }

    std::string line;
    while (std::getline(f, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;

        std::string key = trim(line.substr(0, eq));
        std::string val = trim(line.substr(eq + 1));

        if (key == "backend") {
            if (val == "vulkan") s.backend = BackendPref::Vulkan;
            else if (val == "gl" || val == "opengl" || val == "gl43") s.backend = BackendPref::OpenGL;
            else if (val == "cpu" || val == "software") s.backend = BackendPref::CPU;
            else s.backend = BackendPref::Auto;
        } else if (key == "grid_width") {
            uint32_t v = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
            if (v >= 256 && v <= 8192) s.gridWidth = v;
        } else if (key == "grid_height") {
            uint32_t v = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
            if (v >= 128 && v <= 4096) s.gridHeight = v;
        } else if (key == "seed") {
            s.seed = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
        } else if (key == "snapshot_path") {
            if (!val.empty()) s.snapshotPath = val;
        } else if (key == "fullscreen") {
            s.fullscreen = parseBool(val, s.fullscreen);
        } else if (key == "present_mode") {
            if (val == "mailbox") s.presentMode = PresentModePref::Mailbox;
            else if (val == "immediate") s.presentMode = PresentModePref::Immediate;
            else s.presentMode = PresentModePref::VSync;
        } else if (key == "target_fps") {
            int v = std::atoi(val.c_str());
            if (v >= 0 && v <= 1000) s.targetFps = v;
        } else if (key == "vulkan_validation") {
            s.enableValidation = parseBool(val, s.enableValidation);
        } else if (key == "show_launcher") {
            s.showLauncherOnStartup = parseBool(val, s.showLauncherOnStartup);
        } else if (key == "sim_speed") {
            float v = std::strtof(val.c_str(), nullptr);
            if (std::isfinite(v)) {
                s.simSpeed = std::clamp(v, 0.25f, 4.0f);
            }
        } else if (key == "globe_view") {
            s.globeView = parseBool(val, s.globeView);
        } else if (key == "auto_disasters") {
            s.autoDisasters = parseBool(val, s.autoDisasters);
        } else if (key == "auto_co2") {
            s.autoCO2 = parseBool(val, s.autoCO2);
        } else if (key == "full_weather") {
            s.fullWeatherEnabled = parseBool(val, s.fullWeatherEnabled);
        } else if (key == "interp_mode") {
            if (val == "off" || val == "raw" || val == "0") s.interpMode = InterpMode::Off;
            else if (val == "bilinear" || val == "bilin" || val == "1") s.interpMode = InterpMode::Bilinear;
            else s.interpMode = InterpMode::BicubicAA;
        } else if (key == "show_rivers") {
            s.showRivers = parseBool(val, s.showRivers);
        } else if (key == "show_currents") {
            s.showCurrents = parseBool(val, s.showCurrents);
        } else if (key == "slice_open") {
            s.sliceOpen = parseBool(val, s.sliceOpen);
        } else if (key == "last_earth_era") {
            uint32_t v = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
            if (v < kEarthEraCount) s.lastEarthEra = v;
        } else if (key == "window_width") {
            int v = std::atoi(val.c_str());
            if (v >= 800 && v <= 7680) s.windowWidth = v;
        } else if (key == "window_height") {
            int v = std::atoi(val.c_str());
            if (v >= 500 && v <= 4320) s.windowHeight = v;
        }
    }

    outSettings = std::move(s);
    std::printf("[Lithos] Loaded config: %s\n", path.c_str());
    return true;
}

bool saveAppSettings(const AppSettings& s) {
    std::string path = resolveConfigPath();
    std::ofstream f(path, std::ios::trunc);
    if (!f) {
        std::fprintf(stderr, "[Lithos] Failed to save config: %s\n", path.c_str());
        return false;
    }

    const char* pMode = (s.presentMode == PresentModePref::Mailbox)   ? "mailbox" :
                        (s.presentMode == PresentModePref::Immediate) ? "immediate" : "vsync";

    f << "# Lithos configuration (managed automatically by the in-game Configuration UI)\n"
      << "backend=" << backendPrefKey(s.backend) << "\n"
      << "grid_width=" << s.gridWidth << "\n"
      << "grid_height=" << s.gridHeight << "\n"
      << "seed=" << s.seed << "\n"
      << "snapshot_path=" << s.snapshotPath << "\n"
      << "fullscreen=" << (s.fullscreen ? 1 : 0) << "\n"
      << "present_mode=" << pMode << "\n"
      << "target_fps=" << s.targetFps << "\n"
      << "vulkan_validation=" << (s.enableValidation ? 1 : 0) << "\n"
      << "show_launcher=" << (s.showLauncherOnStartup ? 1 : 0) << "\n"
      << "sim_speed=" << s.simSpeed << "\n"
      << "globe_view=" << (s.globeView ? 1 : 0) << "\n"
      << "auto_disasters=" << (s.autoDisasters ? 1 : 0) << "\n"
      << "auto_co2=" << (s.autoCO2 ? 1 : 0) << "\n"
      << "full_weather=" << (s.fullWeatherEnabled ? 1 : 0) << "\n"
      << "interp_mode=" << uint32_t(s.interpMode) << "\n"
      << "show_rivers=" << (s.showRivers ? 1 : 0) << "\n"
      << "show_currents=" << (s.showCurrents ? 1 : 0) << "\n"
      << "slice_open=" << (s.sliceOpen ? 1 : 0) << "\n"
      << "last_earth_era=" << s.lastEarthEra << "\n"
      << "window_width=" << s.windowWidth << "\n"
      << "window_height=" << s.windowHeight << "\n";

    if (!f.good()) {
        std::fprintf(stderr, "[Lithos] Error writing config: %s\n", path.c_str());
        return false;
    }
    std::printf("[Lithos] Saved config: %s\n", path.c_str());
    return true;
}

} // namespace lithos
