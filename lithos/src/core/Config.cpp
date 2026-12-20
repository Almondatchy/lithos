#include "core/Config.hpp"

#include <SDL3/SDL_filesystem.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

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

uint32_t estimateGridVramMB(uint32_t w, uint32_t h) {
    // 192 B/cell + province ping-pong (16B) + ocean ping-pong (16B) => 224 B/cell + ~7% alignment margin
    double bytes = double(w) * double(h) * 224.0 * 1.07;
    return std::max(1u, uint32_t(std::lround(bytes / (1024.0 * 1024.0))));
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
      << "vulkan_validation=" << (s.enableValidation ? 1 : 0) << "\n"
      << "show_launcher=" << (s.showLauncherOnStartup ? 1 : 0) << "\n"
      << "sim_speed=" << s.simSpeed << "\n"
      << "globe_view=" << (s.globeView ? 1 : 0) << "\n"
      << "auto_disasters=" << (s.autoDisasters ? 1 : 0) << "\n"
      << "auto_co2=" << (s.autoCO2 ? 1 : 0) << "\n"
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
