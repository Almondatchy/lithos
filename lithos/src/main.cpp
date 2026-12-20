#include "core/BackendFactory.hpp"
#include "core/Camera.hpp"
#include "core/Config.hpp"
#include "core/EarthPresets.hpp"
#include "core/FrameProfiler.hpp"
#include "core/ISandboxBackend.hpp"
#include "core/Snapshot.hpp"
#include "core/Types.hpp"
#include "core/WorldBlueprint.hpp"
#include "ui/BlueprintEditor.hpp"
#include "ui/Hud.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <string>
#include <vector>

using namespace lithos;

namespace {

float computeSliceLengthKm(const SliceState& s) {
    float du = Camera::signedDeltaU(s.endU, s.startU);
    float dv = s.endV - s.startV;
    float midLat = ((0.5f * (s.startV + s.endV)) - 0.5f) * 3.14159265f;
    float kmX = du * 40075.0f * std::max(0.15f, std::cos(midLat));
    float kmY = dv * 20004.0f;
    return std::hypot(kmX, kmY);
}

void regimeRates(TimeRegime r, float warp, float& outGeoRate, float& outWeatherRate, float& outSeasonRate) {
    switch (r) {
        case TimeRegime::Weather:
            outGeoRate = 0.0f;
            outWeatherRate = 1.6f * warp;
            outSeasonRate = 0.08f * warp;
            break;
        case TimeRegime::Seasons:
            outGeoRate = 0.002f * warp;
            outWeatherRate = 1.1f * warp;
            outSeasonRate = 0.65f * warp;
            break;
        case TimeRegime::Glacial:
            outGeoRate = 0.08f * warp;
            outWeatherRate = 0.9f * warp;
            outSeasonRate = 0.35f * warp;
            break;
        case TimeRegime::Tectonic:
            outGeoRate = 0.45f * warp;
            outWeatherRate = 0.8f * warp;
            outSeasonRate = 0.25f * warp;
            break;
    }
}

void handleConfigTextInput(ConfigUiState& cfg, const char* text) {
    if (!text) return;
    if (cfg.focusedField == TextFieldId::Seed) {
        for (const char* p = text; *p; ++p) {
            if (std::isdigit(static_cast<unsigned char>(*p)) && cfg.seedText.size() < 10) {
                cfg.seedText.push_back(*p);
            }
        }
    } else if (cfg.focusedField == TextFieldId::SnapshotPath) {
        for (const char* p = text; *p; ++p) {
            unsigned char c = static_cast<unsigned char>(*p);
            if (c >= 32 && c < 127 && cfg.snapshotText.size() < 64) {
                cfg.snapshotText.push_back(*p);
            }
        }
    }
}

void handleConfigBackspace(ConfigUiState& cfg) {
    if (cfg.focusedField == TextFieldId::Seed && !cfg.seedText.empty()) {
        cfg.seedText.pop_back();
    } else if (cfg.focusedField == TextFieldId::SnapshotPath && !cfg.snapshotText.empty()) {
        cfg.snapshotText.pop_back();
    }
}

struct TouchTracker {
    struct Finger {
        bool active = false;
        SDL_FingerID id = 0;
        float x = 0.0f;
        float y = 0.0f;
    };
    std::array<Finger, 2> fingers{};
    float prevPinchDist = 0.0f;
    float prevMidX = 0.0f;
    float prevMidY = 0.0f;

    int activeCount() const {
        return (fingers[0].active ? 1 : 0) + (fingers[1].active ? 1 : 0);
    }

    int findIndex(SDL_FingerID id) const {
        for (int i = 0; i < 2; ++i) {
            if (fingers[i].active && fingers[i].id == id) return i;
        }
        return -1;
    }

    int addOrUpdate(SDL_FingerID id, float x, float y) {
        int idx = findIndex(id);
        if (idx >= 0) {
            fingers[idx].x = x;
            fingers[idx].y = y;
            return idx;
        }
        for (int i = 0; i < 2; ++i) {
            if (!fingers[i].active) {
                fingers[i] = { true, id, x, y };
                if (activeCount() == 2) {
                    prevPinchDist = std::hypot(fingers[1].x - fingers[0].x, fingers[1].y - fingers[0].y);
                    prevMidX = 0.5f * (fingers[0].x + fingers[1].x);
                    prevMidY = 0.5f * (fingers[0].y + fingers[1].y);
                }
                return i;
            }
        }
        return -1;
    }

    void remove(SDL_FingerID id) {
        int idx = findIndex(id);
        if (idx >= 0) fingers[idx].active = false;
        prevPinchDist = 0.0f;
    }
};

// Runs the interactive pre-generation Blueprint Editor modal loop.
// Returns true if the user clicked GENERATE PLANET, false on BACK/QUIT.
bool runBlueprintEditorModal(ISandboxBackend& backend,
                             WorldBlueprint& blueprint,
                             BlueprintEditor& editor,
                             uint32_t seed,
                             std::mt19937& seedRng,
                             bool& running) {
    if (blueprint.numPlates() == 0) {
        blueprint.autoSeedRandom(seed, 12);
    }

    BlueprintEditorState st{};
    st.open = true;
    st.seed = seed;

    while (running && st.open) {
        int viewWi = 1, viewHi = 1;
        backend.drawableSize(viewWi, viewHi);
        float viewW = float(viewWi);
        float viewH = float(viewHi);
        int winW = 1, winH = 1;
        SDL_GetWindowSize(backend.window(), &winW, &winH);
        float dpiScaleX = (winW > 0) ? (viewW / float(winW)) : 1.0f;
        float dpiScaleY = (winH > 0) ? (viewH / float(winH)) : 1.0f;

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
                case SDL_EVENT_QUIT:
                    running = false;
                    return false;
                case SDL_EVENT_MOUSE_MOTION:
                    st.mouseX = ev.motion.x * dpiScaleX;
                    st.mouseY = ev.motion.y * dpiScaleY;
                    break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                    st.mouseX = ev.button.x * dpiScaleX;
                    st.mouseY = ev.button.y * dpiScaleY;
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        st.mouseDown = true;
                        st.mousePressed = true;
                    }
                    break;
                case SDL_EVENT_MOUSE_BUTTON_UP:
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        st.mouseDown = false;
                        st.mouseReleased = true;
                    }
                    break;
                case SDL_EVENT_FINGER_DOWN:
                    st.mouseX = ev.tfinger.x * viewW;
                    st.mouseY = ev.tfinger.y * viewH;
                    st.mouseDown = true;
                    st.mousePressed = true;
                    break;
                case SDL_EVENT_FINGER_MOTION:
                    st.mouseX = ev.tfinger.x * viewW;
                    st.mouseY = ev.tfinger.y * viewH;
                    break;
                case SDL_EVENT_FINGER_UP:
                    st.mouseDown = false;
                    st.mouseReleased = true;
                    break;
                case SDL_EVENT_KEY_DOWN:
                    if (ev.key.key == SDLK_F1) {
                        st.help.open = !st.help.open;
                        if (st.help.open) st.help.tab = HelpTab::Blueprint;
                    } else if (ev.key.key == SDLK_ESCAPE) {
                        if (st.help.open) st.help.open = false;
                        else st.backRequested = true;
                    } else if (!st.help.open && ev.key.key == SDLK_Z && (ev.key.mod & SDL_KMOD_CTRL)) {
                        st.undoRequested = true;
                    }
                    break;
                default: break;
            }
        }

        const bool* keys = SDL_GetKeyboardState(nullptr);
        st.shiftHeld = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];

        editor.buildAndHandle(backend.hudCanvas(), viewW, viewH, blueprint, st);

        if (st.autoSeedRequested) {
            st.autoSeedRequested = false;
            blueprint.pushUndo();
            st.seed = seedRng();
            blueprint.autoSeedRandom(st.seed, 12);
            st.statusMsg = "GENERATED RANDOM TEMPLATE — EDIT BORDERS, DRIFT & HOTSPOTS";
        }
        if (st.undoRequested) {
            st.undoRequested = false;
            st.statusMsg = blueprint.undo() ? "UNDID LAST EDIT" : "NOTHING TO UNDO";
        }
        if (st.clearRequested) {
            st.clearRequested = false;
            blueprint.pushUndo();
            blueprint.clear();
            st.statusMsg = "CLEARED CANVAS — DRAW CLOSED LOOPS TO CREATE PLATES";
        }
        if (st.backRequested) {
            st.open = false;
            return false;
        }
        if (st.generateRequested) {
            blueprint.active = true;
            blueprint.bakeHotspotField();
            st.open = false;
            return true;
        }

        uint64_t hudStart = SDL_GetPerformanceCounter();
        backend.renderHudOnly();
        double hudMs = double(SDL_GetPerformanceCounter() - hudStart) * 1000.0 / double(SDL_GetPerformanceFrequency());
        if (hudMs < 4.0) {
            SDL_Delay(Uint32(4.0 - hudMs));
        }
    }
    return false;
}

} // namespace

int main(int /*argc*/, char** /*argv*/) {
    // Load persisted user preferences from XDG config file (zero CLI flags)
    AppSettings settings{};
    loadAppSettings(settings);

    // 3-tier backend factory: Auto tries Vulkan -> OpenGL 4.3 Compute -> Multithreaded CPU
    std::unique_ptr<ISandboxBackend> backend =
        createAndInitBackend("Lithos — Planetary Tectonics & Climate Sandbox", settings);
    if (!backend) {
        return 1;
    }

    // Track whether the active CPU session is using a non-destructive 512x256 fallback grid
    // so we NEVER overwrite the user's saved 2048x1024 GPU resolution in lithos.cfg!
    uint32_t sessionGridW = settings.gridWidth;
    uint32_t sessionGridH = settings.gridHeight;
    bool usingCpuFallbackGrid = false;
    if (backend->kind() == BackendKind::CPU && backend->isFallback() &&
        (settings.gridWidth > 512u || settings.gridHeight > 256u)) {
        sessionGridW = backend->defaultGridWidth();
        sessionGridH = backend->defaultGridHeight();
        usingCpuFallbackGrid = true;
    }

    Hud hud;
    BlueprintEditor bpEditor;
    WorldBlueprint blueprint;
    FrameProfiler profiler;
    HudState hudState{};
    hudState.simSpeed = settings.simSpeed;
    hudState.toggles.globeView = settings.globeView;
    hudState.toggles.showRivers = settings.showRivers;
    hudState.toggles.showCurrents = settings.showCurrents;
    hudState.interpMode = settings.interpMode;
    hudState.activeEarthEra = EarthEra(std::min<uint32_t>(settings.lastEarthEra, kEarthEraCount - 1));
    hudState.eraModal.selected = hudState.activeEarthEra;
    hudState.climate.autoDisasters = settings.autoDisasters;
    hudState.climate.autoCO2 = settings.autoCO2;
    hudState.climate.fullWeatherEnabled = settings.fullWeatherEnabled;
    hudState.worldHasFullWeather = settings.fullWeatherEnabled;
    hudState.toggles.clouds = settings.fullWeatherEnabled;
    hudState.config.gpuDriverName = backend->driverName();
    hudState.config.activeBackendLabel = std::string(backendKindShortName(backend->kind()));
    hudState.config.activeBackendKind = backend->kind();
    hudState.config.startupBackendPref = settings.backend;
    hudState.config.isFallbackBackend = backend->isFallback();
    hudState.config.fallbackReason = backend->fallbackReason();
    hudState.config.configPathHint = resolveConfigPath();
    hudState.config.validationActiveNow = backend->validationActive();
    hudState.config.syncFromSettings(settings);
    if (usingCpuFallbackGrid) {
        hudState.config.draft.gridWidth = sessionGridW;
        hudState.config.draft.gridHeight = sessionGridH;
    }

    std::random_device rd;
    std::mt19937 seedRng(rd() ^ settings.seed);

    bool running = true;
    bool textInputActive = false;
    bool launchedWithBlueprint = false;
    bool launchedWithEarthEra = false;
    float initialTimeMa = 0.0f;

    auto syncTextInput = [&](bool needText) {
        if (needText && !textInputActive) {
            SDL_StartTextInput(backend->window());
            textInputActive = true;
        } else if (!needText && textInputActive) {
            SDL_StopTextInput(backend->window());
            textInputActive = false;
        }
    };

    // ----------------------------------------------------------------------
    // Phase 1: Optional Startup Launcher Screen (before allocating sim grid)
    // ----------------------------------------------------------------------
    if (settings.showLauncherOnStartup) {
        hudState.config.open = true;
        hudState.config.isLauncher = true;

        bool launched = false;
        while (running && !launched) {
            int viewWi = 1, viewHi = 1;
            backend->drawableSize(viewWi, viewHi);
            float viewW = float(viewWi);
            float viewH = float(viewHi);
            int winW = 1, winH = 1;
            SDL_GetWindowSize(backend->window(), &winW, &winH);
            float dpiScaleX = (winW > 0) ? (viewW / float(winW)) : 1.0f;
            float dpiScaleY = (winH > 0) ? (viewH / float(winH)) : 1.0f;

            SDL_Event ev;
            while (SDL_PollEvent(&ev)) {
                switch (ev.type) {
                    case SDL_EVENT_QUIT:
                        running = false;
                        break;
                    case SDL_EVENT_MOUSE_MOTION:
                        hudState.mouseX = ev.motion.x * dpiScaleX;
                        hudState.mouseY = ev.motion.y * dpiScaleY;
                        break;
                    case SDL_EVENT_MOUSE_BUTTON_DOWN:
                        hudState.mouseX = ev.button.x * dpiScaleX;
                        hudState.mouseY = ev.button.y * dpiScaleY;
                        if (ev.button.button == SDL_BUTTON_LEFT) {
                            hudState.mouseDown = true;
                            hudState.mousePressed = true;
                        }
                        break;
                    case SDL_EVENT_MOUSE_BUTTON_UP:
                        if (ev.button.button == SDL_BUTTON_LEFT) {
                            hudState.mouseDown = false;
                            hudState.mouseReleased = true;
                        }
                        break;
                    case SDL_EVENT_TEXT_INPUT:
                        if (!hudState.help.open && !hudState.eraModal.open) {
                            handleConfigTextInput(hudState.config, ev.text.text);
                        }
                        break;
                    case SDL_EVENT_KEY_DOWN:
                        if (ev.key.key == SDLK_F1) {
                            hudState.help.open = !hudState.help.open;
                        } else if (ev.key.key == SDLK_ESCAPE) {
                            if (hudState.help.open) hudState.help.open = false;
                            else if (hudState.eraModal.open) hudState.eraModal.open = false;
                            else running = false;
                        } else if (!hudState.help.open && !hudState.eraModal.open && ev.key.key == SDLK_BACKSPACE) {
                            handleConfigBackspace(hudState.config);
                        } else if (!hudState.help.open && !hudState.eraModal.open &&
                                   (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER)) {
                            hudState.config.launchRequested = true;
                        }
                        break;
                    default: break;
                }
            }

            hud.buildLauncher(backend->hudCanvas(), viewW, viewH, hudState);
            syncTextInput(!hudState.help.open && !hudState.eraModal.open &&
                          hudState.config.focusedField != TextFieldId::None);

            if (hudState.config.randomizeSeedRequested) {
                hudState.config.randomizeSeedRequested = false;
                uint32_t s = seedRng();
                hudState.config.draft.seed = s;
                hudState.config.seedText = std::to_string(s);
            }
            if (hudState.config.defaultsRequested) {
                hudState.config.defaultsRequested = false;
                hudState.config.syncFromSettings(AppSettings::defaults());
            }
            if (hudState.eraModal.loadRequested) {
                hudState.eraModal.loadRequested = false;
                hudState.eraModal.open = false;
                EarthEra era = hudState.eraModal.selected;
                buildEarthEraBlueprint(era, blueprint, hudState.climate, initialTimeMa);
                uint32_t eraSeed = getEarthEraConfig(era).seed;
                hudState.config.draft.seed = eraSeed;
                hudState.config.seedText = std::to_string(eraSeed);
                hudState.config.draft.lastEarthEra = uint32_t(era);
                hudState.activeEarthEra = era;
                launchedWithBlueprint = true;
                launchedWithEarthEra = true;
                hudState.config.launchRequested = true;
            }
            if (hudState.config.designWorldRequested) {
                hudState.config.designWorldRequested = false;
                hudState.config.commitTextFields();
                syncTextInput(false);
                if (runBlueprintEditorModal(*backend, blueprint, bpEditor, hudState.config.draft.seed, seedRng, running)) {
                    launchedWithBlueprint = true;
                    launchedWithEarthEra = false;
                    initialTimeMa = 0.0f;
                    hudState.config.launchRequested = true;
                }
            }
            if (hudState.config.quitRequested) {
                running = false;
            }
            if (hudState.config.launchRequested) {
                hudState.config.launchRequested = false;
                hudState.config.commitTextFields();
                uint32_t prevSavedW = settings.gridWidth;
                uint32_t prevSavedH = settings.gridHeight;
                settings = hudState.config.draft;
                sessionGridW = settings.gridWidth;
                sessionGridH = settings.gridHeight;

                // Preserve saved GPU grid if user didn't explicitly change grid during CPU auto-fallback
                if (usingCpuFallbackGrid &&
                    settings.gridWidth == backend->defaultGridWidth() &&
                    settings.gridHeight == backend->defaultGridHeight()) {
                    settings.gridWidth = prevSavedW;
                    settings.gridHeight = prevSavedH;
                }

                settings.presentMode = backend->setPresentMode(settings.presentMode);
                backend->setFullscreen(settings.fullscreen);
                saveAppSettings(settings);
                launched = true;
            }

            uint64_t hudStart = SDL_GetPerformanceCounter();
            backend->renderHudOnly();
            double hudMs = double(SDL_GetPerformanceCounter() - hudStart) * 1000.0 / double(SDL_GetPerformanceFrequency());
            if (hudMs < 4.0) {
                SDL_Delay(Uint32(4.0 - hudMs));
            }
        }
        syncTextInput(false);
    }

    if (!running) {
        backend->shutdown();
        return 0;
    }

    // ----------------------------------------------------------------------
    // Phase 2: Initialize Simulation Grid & Enter Live Sandbox
    // ----------------------------------------------------------------------
    hudState.worldHasFullWeather = settings.fullWeatherEnabled;
    hudState.climate.fullWeatherEnabled = settings.fullWeatherEnabled;
    backend->setFullWeatherEnabled(hudState.worldHasFullWeather);
    if (launchedWithBlueprint) {
        backend->setWorldBlueprint(&blueprint);
    } else {
        backend->setWorldBlueprint(nullptr);
    }
    if (!backend->initSim(sessionGridW, sessionGridH, settings.seed)) {
        // Auto-fallback to safe 2048x1024 or 512x256 if 8K/4K initSim failed OOM
        std::fprintf(stderr, "[Lithos] Init %ux%u failed; falling back to safe grid %ux%u.\n",
                     sessionGridW, sessionGridH, backend->defaultGridWidth(), backend->defaultGridHeight());
        sessionGridW = backend->defaultGridWidth();
        sessionGridH = backend->defaultGridHeight();
        settings.gridWidth = sessionGridW;
        settings.gridHeight = sessionGridH;
        saveAppSettings(settings);
        if (!backend->initSim(sessionGridW, sessionGridH, settings.seed)) {
            std::fprintf(stderr, "[Lithos] Failed to initialize %s simulation backend.\n",
                         backendKindShortName(backend->kind()).data());
            backend->shutdown();
            return 1;
        }
        hudState.showToast("Memory limit hit — fell back to " + std::to_string(sessionGridW) + "x" + std::to_string(sessionGridH), 4.5f);
    }

    hudState.config.open = false;
    hudState.config.isLauncher = false;
    hudState.config.focusedField = TextFieldId::None;
    hudState.config.syncFromSettings(settings);
    hudState.simSpeed = settings.simSpeed;
    hudState.toggles.globeView = settings.globeView;
    hudState.toggles.showRivers = settings.showRivers;
    hudState.toggles.showCurrents = settings.showCurrents;
    hudState.toggles.clouds = hudState.worldHasFullWeather;
    hudState.interpMode = settings.interpMode;
    hudState.activeEarthEra = EarthEra(std::min<uint32_t>(settings.lastEarthEra, kEarthEraCount - 1));
    hudState.eraModal.selected = hudState.activeEarthEra;
    hudState.climate.autoDisasters = settings.autoDisasters;
    hudState.climate.autoCO2 = settings.autoCO2;
    hudState.climate.fullWeatherEnabled = hudState.worldHasFullWeather;
    hudState.seed = settings.seed;
    hudState.gridW = sessionGridW;
    hudState.gridH = sessionGridH;

    if (launchedWithEarthEra) {
        backend->regenerate(hudState.seed, hudState.climate);
        hudState.showToast(std::string("Earth Era: ") + std::string(earthEraName(hudState.activeEarthEra)) +
                           "  |  " + std::to_string(sessionGridW) + "x" + std::to_string(sessionGridH), 4.0f);
    } else if (backend->isFallback()) {
        hudState.showToast(backend->fallbackReason() + "  |  " +
                           std::to_string(sessionGridW) + "x" + std::to_string(sessionGridH) +
                           "  |  F1 Help  F10 Config", 5.0f);
    } else {
        hudState.showToast(std::string(backendKindShortName(backend->kind())) + " Ready  |  " +
                           std::to_string(sessionGridW) + "x" + std::to_string(sessionGridH) +
                           " Grid  |  F1 Help  F10 Config", 3.5f);
    }

    Camera cam{};
    cam.setMode(settings.globeView ? ProjectionMode::Globe3D : ProjectionMode::Flat2D);
    SliceState slice{};
    std::vector<PlanetHistorySample> history;
    history.reserve(kPlanetHistoryCapacity);

    float lensWeights[kLensCount]{ 1, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

    double geoAccum = 0.0;
    double weatherAccum = 0.0;
    double vitalsAccum = 0.25;
    double historyAccum = 0.40;
    const double geoStepInterval = 1.0 / 12.0;
    const double weatherStepInterval = 1.0 / 30.0;

    float simTimeSec = 0.0f;
    float timeMa = initialTimeMa;
    float seasonPhase = 0.3f;
    uint32_t frameIndex = 0;

    bool panning = false;
    bool leftDown = false;
    bool needsVisualRefresh = true;
    float prevSeaLevel = hudState.climate.seaLevelOffset;
    bool prevShowRivers = hudState.toggles.showRivers;
    bool prevShowCurrents = hudState.toggles.showCurrents;
    bool prevSliceOpen = settings.sliceOpen;
    hudState.toggles.sliceOpen = settings.sliceOpen;
    float autoSeaLevelShift = 0.0f;
    bool prevAutoCO2 = hudState.climate.autoCO2;
    float prevMouseU = 0.5f;
    float prevMouseV = 0.5f;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;
    float fpsSmooth = 60.0f;
    TouchTracker touch{};

    backend->requestPlanetVitals();

    uint64_t perfFreq = SDL_GetPerformanceFrequency();
    uint64_t prevCounter = SDL_GetPerformanceCounter();

    auto toggleConfigModal = [&]() {
        if (!hudState.config.open) {
            hudState.config.open = true;
            hudState.config.isLauncher = false;
            hudState.config.focusedField = TextFieldId::None;
            hudState.config.syncFromSettings(settings);
            hudState.config.draft.gridWidth = sessionGridW;
            hudState.config.draft.gridHeight = sessionGridH;
            panning = false;
            leftDown = false;
        } else {
            hudState.config.open = false;
            hudState.config.focusedField = TextFieldId::None;
            syncTextInput(false);
        }
    };

    auto toggleGlobeMode = [&]() {
        ProjectionMode next = (cam.mode == ProjectionMode::Globe3D)
                                  ? ProjectionMode::Flat2D
                                  : ProjectionMode::Globe3D;
        cam.setMode(next);
        hudState.toggles.globeView = (next == ProjectionMode::Globe3D);
        settings.globeView = hudState.toggles.globeView;
        slice.draggingEndpoint = -1;
        saveAppSettings(settings);
        hudState.showToast(hudState.toggles.globeView ? "View: 3D Globe (G to flatten)"
                                                      : "View: 2D Flat Map (G for globe)");
    };

    auto cycleInterpMode = [&]() {
        uint32_t next = (uint32_t(hudState.interpMode) + 1u) % kInterpModeCount;
        hudState.interpMode = InterpMode(next);
        settings.interpMode = hudState.interpMode;
        saveAppSettings(settings);
        std::string label = "Interpolation: ";
        label += interpModeName(hudState.interpMode);
        label += " (I to cycle)";
        hudState.showToast(label);
    };

    auto loadEarthEra = [&](EarthEra era) {
        buildEarthEraBlueprint(era, blueprint, hudState.climate, timeMa);
        uint32_t eraSeed = getEarthEraConfig(era).seed;
        hudState.seed = eraSeed;
        settings.seed = eraSeed;
        hudState.activeEarthEra = era;
        hudState.eraModal.selected = era;
        settings.lastEarthEra = uint32_t(era);
        hudState.worldHasFullWeather = settings.fullWeatherEnabled;
        hudState.climate.fullWeatherEnabled = hudState.worldHasFullWeather;
        hudState.toggles.clouds = hudState.worldHasFullWeather;
        backend->setFullWeatherEnabled(hudState.worldHasFullWeather);
        seasonPhase = 0.3f;
        backend->setWorldBlueprint(&blueprint);
        backend->regenerate(hudState.seed, hudState.climate);
        history.clear();
        vitalsAccum = 0.25;
        historyAccum = 0.40;
        backend->requestPlanetVitals();
        needsVisualRefresh = true;
        saveAppSettings(settings);
        hudState.showToast(std::string("Loaded Earth Era: ") + std::string(earthEraName(era)), 3.2f);
    };

    while (running) {
        FrameProfiler::ScopedStage frameScope(profiler, FrameProfiler::FrameTotal);
        uint64_t nowCounter = SDL_GetPerformanceCounter();
        float frameDt = float(double(nowCounter - prevCounter) / double(perfFreq));
        prevCounter = nowCounter;
        frameDt = std::clamp(frameDt, 0.0001f, 0.1f);
        simTimeSec += frameDt;
        fpsSmooth = fpsSmooth * 0.92f + (1.0f / frameDt) * 0.08f;

        if (hudState.toastTimer > 0.0f) {
            hudState.toastTimer = std::max(0.0f, hudState.toastTimer - frameDt);
        }
        if (hudState.eventToastTimer > 0.0f) {
            hudState.eventToastTimer = std::max(0.0f, hudState.eventToastTimer - frameDt);
            if (hudState.eventToastTimer <= 0.0f) {
                hudState.hasEventToast = false;
            }
        }

        int viewWi = 1, viewHi = 1;
        backend->drawableSize(viewWi, viewHi);
        float viewW = float(viewWi);
        float viewH = float(viewHi);

        int winW = 1, winH = 1;
        SDL_GetWindowSize(backend->window(), &winW, &winH);
        float dpiScaleX = (winW > 0) ? (viewW / float(winW)) : 1.0f;
        float dpiScaleY = (winH > 0) ? (viewH / float(winH)) : 1.0f;

        // ------------------------------------------------------------------
        // Event handling
        // ------------------------------------------------------------------
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
                case SDL_EVENT_QUIT:
                    running = false;
                    break;
                case SDL_EVENT_MOUSE_MOTION: {
                    float mx = ev.motion.x * dpiScaleX;
                    float my = ev.motion.y * dpiScaleY;
                    hudState.mouseX = mx;
                    hudState.mouseY = my;

                    bool dragOrbit = (cam.mode == ProjectionMode::Globe3D && leftDown &&
                                      hudState.activeBrush == BrushTool::Inspect &&
                                      slice.draggingEndpoint < 0 && !hudState.wantCaptureMouse);
                    if ((panning || dragOrbit) && !hudState.config.open && !hudState.help.open && !hudState.eraModal.open) {
                        float dx = mx - lastMouseX;
                        float dy = my - lastMouseY;
                        float aspect = viewW / viewH;
                        float spanU = 1.0f / cam.zoom;
                        float spanV = spanU * (2.0f / aspect);
                        cam.pan(-dx / viewW * spanU, -dy / viewH * spanV);
                    }
                    lastMouseX = mx;
                    lastMouseY = my;
                    break;
                }
                case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                    float mx = ev.button.x * dpiScaleX;
                    float my = ev.button.y * dpiScaleY;
                    hudState.mouseX = mx;
                    hudState.mouseY = my;
                    lastMouseX = mx;
                    lastMouseY = my;
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        leftDown = true;
                        hudState.mouseDown = true;
                        hudState.mousePressed = true;
                    } else if ((ev.button.button == SDL_BUTTON_RIGHT || ev.button.button == SDL_BUTTON_MIDDLE) &&
                               !hudState.config.open && !hudState.help.open && !hudState.eraModal.open) {
                        panning = true;
                    }
                    break;
                }
                case SDL_EVENT_MOUSE_BUTTON_UP: {
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        leftDown = false;
                        hudState.mouseDown = false;
                        hudState.mouseReleased = true;
                        slice.draggingEndpoint = -1;
                    } else if (ev.button.button == SDL_BUTTON_RIGHT || ev.button.button == SDL_BUTTON_MIDDLE) {
                        panning = false;
                    }
                    break;
                }
                case SDL_EVENT_MOUSE_WHEEL: {
                    if (!hudState.wantCaptureMouse && !hudState.config.open && !hudState.help.open && !hudState.eraModal.open) {
                        float anchorU = cam.centerU, anchorV = cam.centerV;
                        if (!cam.screenToUVPick(hudState.mouseX, hudState.mouseY, viewW, viewH, anchorU, anchorV)) {
                            anchorU = cam.centerU;
                            anchorV = cam.centerV;
                        }
                        float factor = (ev.wheel.y > 0) ? 1.18f : (1.0f / 1.18f);
                        cam.zoomBy(factor, anchorU, std::clamp(anchorV, 0.0f, 1.0f));
                    }
                    break;
                }
                case SDL_EVENT_FINGER_DOWN: {
                    float tx = ev.tfinger.x * viewW;
                    float ty = ev.tfinger.y * viewH;
                    touch.addOrUpdate(ev.tfinger.fingerID, tx, ty);
                    if (touch.activeCount() == 1) {
                        bool touchOrbit = (cam.mode == ProjectionMode::Globe3D &&
                                           hudState.activeBrush == BrushTool::Inspect &&
                                           slice.draggingEndpoint < 0 && !hudState.config.open &&
                                           !hudState.help.open && !hudState.eraModal.open && !hudState.wantCaptureMouse);
                        if (touchOrbit) {
                            float dx = tx - lastMouseX;
                            float dy = ty - lastMouseY;
                            float aspect = viewW / viewH;
                            float spanU = 1.0f / cam.zoom;
                            float spanV = spanU * (2.0f / aspect);
                            cam.pan(-dx / viewW * spanU, -dy / viewH * spanV);
                        }
                        hudState.mouseX = tx;
                        hudState.mouseY = ty;
                        lastMouseX = tx;
                        lastMouseY = ty;
                        leftDown = true;
                        hudState.mouseDown = true;
                        hudState.mousePressed = true;
                    } else {
                        leftDown = false;
                        hudState.mouseDown = false;
                    }
                    break;
                }
                case SDL_EVENT_FINGER_MOTION: {
                    float tx = ev.tfinger.x * viewW;
                    float ty = ev.tfinger.y * viewH;
                    touch.addOrUpdate(ev.tfinger.fingerID, tx, ty);
                    if (touch.activeCount() == 1) {
                        hudState.mouseX = tx;
                        hudState.mouseY = ty;
                        lastMouseX = tx;
                        lastMouseY = ty;
                    } else if (touch.activeCount() == 2 && !hudState.config.open && !hudState.help.open && !hudState.eraModal.open) {
                        float dist = std::hypot(touch.fingers[1].x - touch.fingers[0].x,
                                                touch.fingers[1].y - touch.fingers[0].y);
                        float midX = 0.5f * (touch.fingers[0].x + touch.fingers[1].x);
                        float midY = 0.5f * (touch.fingers[0].y + touch.fingers[1].y);
                        if (touch.prevPinchDist > 8.0f && dist > 8.0f) {
                            float anchorU = cam.centerU, anchorV = cam.centerV;
                            if (!cam.screenToUVPick(midX, midY, viewW, viewH, anchorU, anchorV)) {
                                anchorU = cam.centerU;
                                anchorV = cam.centerV;
                            }
                            cam.zoomBy(dist / touch.prevPinchDist, anchorU, std::clamp(anchorV, 0.0f, 1.0f));
                        }
                        float dx = midX - touch.prevMidX;
                        float dy = midY - touch.prevMidY;
                        float aspect = viewW / viewH;
                        float spanU = 1.0f / cam.zoom;
                        float spanV = spanU * (2.0f / aspect);
                        cam.pan(-dx / viewW * spanU, -dy / viewH * spanV);
                        touch.prevPinchDist = dist;
                        touch.prevMidX = midX;
                        touch.prevMidY = midY;
                    }
                    break;
                }
                case SDL_EVENT_FINGER_UP: {
                    touch.remove(ev.tfinger.fingerID);
                    if (touch.activeCount() == 0) {
                        leftDown = false;
                        hudState.mouseDown = false;
                        hudState.mouseReleased = true;
                        slice.draggingEndpoint = -1;
                    }
                    break;
                }
                case SDL_EVENT_TEXT_INPUT:
                    if (hudState.config.open && !hudState.help.open && !hudState.eraModal.open) {
                        handleConfigTextInput(hudState.config, ev.text.text);
                    }
                    break;
                case SDL_EVENT_KEY_DOWN: {
                    SDL_Keycode k = ev.key.key;
                    if (k == SDLK_F1) {
                        hudState.help.open = !hudState.help.open;
                        if (hudState.help.open) {
                            panning = false;
                            leftDown = false;
                        }
                    } else if (k == SDLK_F10) {
                        hudState.help.open = false;
                        hudState.eraModal.open = false;
                        toggleConfigModal();
                    } else if (hudState.help.open) {
                        if (k == SDLK_ESCAPE) {
                            hudState.help.open = false;
                        }
                    } else if (hudState.eraModal.open) {
                        if (k == SDLK_ESCAPE) {
                            hudState.eraModal.open = false;
                        }
                    } else if (hudState.config.open) {
                        if (k == SDLK_ESCAPE) {
                            hudState.config.cancelRequested = true;
                        } else if (k == SDLK_BACKSPACE) {
                            handleConfigBackspace(hudState.config);
                        } else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
                            hudState.config.applyRequested = true;
                        }
                    } else {
                        if (k == SDLK_ESCAPE) running = false;
                        else if (k == SDLK_SPACE) hudState.paused = !hudState.paused;
                        else if (k == SDLK_G) toggleGlobeMode();
                        else if (k == SDLK_I) cycleInterpMode();
                        else if (k == SDLK_V) hudState.toggles.vitalsOpen = !hudState.toggles.vitalsOpen;
                        else if (k == SDLK_TAB) hudState.toggles.sliceOpen = !hudState.toggles.sliceOpen;
                        else if (k == SDLK_C) hudState.toggles.climatePanelOpen = !hudState.toggles.climatePanelOpen;
                        else if (k == SDLK_R) hudState.regenerateRequested = true;
                        else if (k == SDLK_F5) hudState.saveRequested = true;
                        else if (k == SDLK_F9) hudState.loadRequested = true;
                        else if (k == SDLK_EQUALS || k == SDLK_PLUS) cam.zoomBy(1.22f, cam.centerU, cam.centerV);
                        else if (k == SDLK_MINUS) cam.zoomBy(1.0f / 1.22f, cam.centerU, cam.centerV);
                        else if (k >= SDLK_1 && k <= SDLK_9) {
                            hudState.activeLens = ViewLens(uint32_t(k - SDLK_1));
                        } else if (k == SDLK_0) {
                            hudState.activeLens = ViewLens::OceanCurrents;
                        }
                    }
                    break;
                }
                default: break;
            }
        }

        const bool* keys = SDL_GetKeyboardState(nullptr);
        bool shiftHeld = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
        if (!hudState.config.open && !hudState.help.open && !hudState.eraModal.open) {
            float panSpeed = (0.45f / cam.zoom) * frameDt;
            if (keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT])  cam.pan(-panSpeed, 0.0f);
            if (keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT]) cam.pan(panSpeed, 0.0f);
            if (keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP])    cam.pan(0.0f, -panSpeed);
            if (keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN])  cam.pan(0.0f, panSpeed);
        }

        float mouseU = cam.centerU, mouseV = cam.centerV;
        bool hitSphere = cam.screenToUVPick(hudState.mouseX, hudState.mouseY, viewW, viewH, mouseU, mouseV);
        bool pointerOnMap = !hudState.config.open && !hudState.help.open && !hudState.eraModal.open &&
                            !hudState.wantCaptureMouse && hitSphere;

        // ------------------------------------------------------------------
        // HUD Build & Control Handling
        // ------------------------------------------------------------------
        hudState.timeMa = timeMa;
        hudState.seasonPhase = seasonPhase;
        hudState.fps = fpsSmooth;
        hudState.sliceLengthKm = computeSliceLengthKm(slice);

        bool wasMousePressed = hudState.mousePressed;
        {
            FrameProfiler::ScopedStage telScope(profiler, FrameProfiler::Telemetry);
            backend->pollCursorTelemetry();
            backend->pollPlanetVitals();
        }
        PlanetVitals hudVitals = backend->vitals();
        hudVitals.seaLevelShiftKm = autoSeaLevelShift;
        hud.buildAndHandle(backend->hudCanvas(), viewW, viewH, hudState,
                           backend->telemetry(), hudVitals, history);
        syncTextInput(hudState.config.open && !hudState.help.open && !hudState.eraModal.open &&
                      hudState.config.focusedField != TextFieldId::None);

        if (hudState.toggles.showRivers != prevShowRivers) {
            prevShowRivers = hudState.toggles.showRivers;
            settings.showRivers = hudState.toggles.showRivers;
            saveAppSettings(settings);
        }
        if (hudState.toggles.showCurrents != prevShowCurrents) {
            prevShowCurrents = hudState.toggles.showCurrents;
            settings.showCurrents = hudState.toggles.showCurrents;
            saveAppSettings(settings);
        }
        if (hudState.climate.autoCO2 != prevAutoCO2) {
            prevAutoCO2 = hudState.climate.autoCO2;
            settings.autoCO2 = hudState.climate.autoCO2;
            saveAppSettings(settings);
        }
        if (hudState.toggleGlobeRequested) {
            hudState.toggleGlobeRequested = false;
            toggleGlobeMode();
        }
        if (hudState.cycleInterpRequested) {
            hudState.cycleInterpRequested = false;
            cycleInterpMode();
        }
        if (hudState.eraModal.loadRequested) {
            hudState.eraModal.loadRequested = false;
            hudState.eraModal.open = false;
            hudState.config.open = false;
            hudState.config.focusedField = TextFieldId::None;
            syncTextInput(false);
            loadEarthEra(hudState.eraModal.selected);
        }
        if (hudState.jumpToEventRequested) {
            hudState.jumpToEventRequested = false;
            cam.focusUV(hudState.jumpToU, hudState.jumpToV);
        }

        // Handle Config Modal Actions
        if (hudState.openConfigRequested) {
            hudState.openConfigRequested = false;
            hudState.help.open = false;
            toggleConfigModal();
        }
        if (hudState.config.randomizeSeedRequested) {
            hudState.config.randomizeSeedRequested = false;
            uint32_t s = seedRng();
            hudState.config.draft.seed = s;
            hudState.config.seedText = std::to_string(s);
        }
        if (hudState.config.defaultsRequested) {
            hudState.config.defaultsRequested = false;
            hudState.config.syncFromSettings(AppSettings::defaults());
        }
        if (hudState.config.cancelRequested) {
            hudState.config.cancelRequested = false;
            hudState.config.open = false;
            hudState.config.focusedField = TextFieldId::None;
            syncTextInput(false);
        }
        if (hudState.cycleSimSpeedRequested) {
            hudState.cycleSimSpeedRequested = false;
            int idx = (findSimSpeedIndex(settings.simSpeed) + 1) % int(kSimSpeedPresets.size());
            settings.simSpeed = kSimSpeedPresets[size_t(idx)];
            hudState.simSpeed = settings.simSpeed;
            saveAppSettings(settings);
            hudState.showToast(std::string("Sim Speed: ") + simSpeedLabel(settings.simSpeed));
        }
        if (hudState.cycleTargetFpsRequested) {
            hudState.cycleTargetFpsRequested = false;
            size_t curIdx = 0;
            for (size_t i = 0; i < kFpsLockPresets.size(); ++i) {
                if (kFpsLockPresets[i] == settings.targetFps) { curIdx = i; break; }
            }
            size_t nextIdx = (curIdx + 1) % kFpsLockPresets.size();
            settings.targetFps = kFpsLockPresets[nextIdx];
            hudState.targetFps = settings.targetFps;
            saveAppSettings(settings);
            char tBuf[32];
            if (settings.targetFps > 0) std::snprintf(tBuf, sizeof(tBuf), "Frame Lock: %d FPS", settings.targetFps);
            else std::snprintf(tBuf, sizeof(tBuf), "Frame Lock: UNLOCKED (MAX)");
            hudState.showToast(tBuf);
        }
        if (hudState.openBlueprintRequested || hudState.config.designWorldRequested) {
            hudState.openBlueprintRequested = false;
            hudState.config.designWorldRequested = false;
            hudState.config.open = false;
            hudState.config.focusedField = TextFieldId::None;
            syncTextInput(false);
            if (runBlueprintEditorModal(*backend, blueprint, bpEditor, hudState.seed, seedRng, running)) {
                timeMa = 0.0f;
                hudState.worldHasFullWeather = settings.fullWeatherEnabled;
                hudState.climate.fullWeatherEnabled = hudState.worldHasFullWeather;
                hudState.toggles.clouds = hudState.worldHasFullWeather;
                backend->setFullWeatherEnabled(hudState.worldHasFullWeather);
                backend->setWorldBlueprint(&blueprint);
                backend->regenerate(hudState.seed, hudState.climate);
                history.clear();
                vitalsAccum = 0.25;
                historyAccum = 0.40;
                backend->requestPlanetVitals();
                needsVisualRefresh = true;
                hudState.showToast("Generated Planet from Custom Blueprint");
            }
        }
        if (hudState.config.applyRequested) {
            hudState.config.applyRequested = false;
            hudState.config.commitTextFields();

            AppSettings prev = settings;
            uint32_t prevSessionW = sessionGridW;
            uint32_t prevSessionH = sessionGridH;
            settings = hudState.config.draft;
            hudState.simSpeed = settings.simSpeed;
            hudState.climate.autoDisasters = settings.autoDisasters;
            hudState.climate.autoCO2 = settings.autoCO2;
            prevAutoCO2 = settings.autoCO2;
            hudState.interpMode = settings.interpMode;
            hudState.toggles.showRivers = settings.showRivers;
            prevShowRivers = settings.showRivers;
            hudState.toggles.showCurrents = settings.showCurrents;
            prevShowCurrents = settings.showCurrents;
            if (settings.globeView != prev.globeView) {
                cam.setMode(settings.globeView ? ProjectionMode::Globe3D : ProjectionMode::Flat2D);
                hudState.toggles.globeView = settings.globeView;
            }
            sessionGridW = settings.gridWidth;
            sessionGridH = settings.gridHeight;

            // Preserve saved GPU grid if user didn't explicitly pick a new resolution while on CPU fallback
            if (usingCpuFallbackGrid &&
                sessionGridW == prevSessionW &&
                sessionGridH == prevSessionH) {
                settings.gridWidth = prev.gridWidth;
                settings.gridHeight = prev.gridHeight;
            } else {
                usingCpuFallbackGrid = false;
            }

            settings.presentMode = backend->setPresentMode(settings.presentMode);
            if (settings.fullscreen != prev.fullscreen) {
                backend->setFullscreen(settings.fullscreen);
            }
            if (!settings.fullscreen) {
                int cw = 0, ch = 0;
                SDL_GetWindowSize(backend->window(), &cw, &ch);
                if (cw >= 800 && ch >= 500) {
                    settings.windowWidth = cw;
                    settings.windowHeight = ch;
                }
            }

            bool gridChanged = (sessionGridW != prevSessionW || sessionGridH != prevSessionH);
            bool seedChanged = (settings.seed != prev.seed);

            if (gridChanged) {
                // Creating a fresh resized world picks up Next New World Full Weather preference
                bool prevWeather = hudState.worldHasFullWeather;
                hudState.worldHasFullWeather = settings.fullWeatherEnabled;
                hudState.climate.fullWeatherEnabled = hudState.worldHasFullWeather;
                backend->setFullWeatherEnabled(hudState.worldHasFullWeather);
                if (backend->resize(sessionGridW, sessionGridH, settings.seed, hudState.climate)) {
                    timeMa = 0.0f;
                    hudState.gridW = sessionGridW;
                    hudState.gridH = sessionGridH;
                    hudState.seed = settings.seed;
                    hudState.toggles.clouds = hudState.worldHasFullWeather;
                    history.clear();
                    vitalsAccum = 0.25;
                    historyAccum = 0.40;
                    backend->requestPlanetVitals();
                    needsVisualRefresh = true;
                    hudState.showToast("Resized Grid to " + std::to_string(sessionGridW) + "x" +
                                       std::to_string(sessionGridH));
                } else {
                    // OOM rollback: preserve previous active grid & settings
                    sessionGridW = prevSessionW;
                    sessionGridH = prevSessionH;
                    settings.gridWidth = prev.gridWidth;
                    settings.gridHeight = prev.gridHeight;
                    hudState.worldHasFullWeather = prevWeather;
                    hudState.climate.fullWeatherEnabled = prevWeather;
                    backend->setFullWeatherEnabled(prevWeather);
                    hudState.showToast("Insufficient RAM/VRAM — Kept Previous Grid", 3.8f);
                }
            } else if (seedChanged) {
                timeMa = 0.0f;
                hudState.seed = settings.seed;
                hudState.worldHasFullWeather = settings.fullWeatherEnabled;
                hudState.climate.fullWeatherEnabled = hudState.worldHasFullWeather;
                hudState.toggles.clouds = hudState.worldHasFullWeather;
                backend->setFullWeatherEnabled(hudState.worldHasFullWeather);
                backend->setWorldBlueprint(nullptr);
                blueprint.active = false;
                backend->regenerate(settings.seed, hudState.climate);
                history.clear();
                vitalsAccum = 0.25;
                historyAccum = 0.40;
                backend->requestPlanetVitals();
                needsVisualRefresh = true;
                hudState.showToast("Regenerated Seed #" + std::to_string(settings.seed));
            } else if (settings.fullWeatherEnabled != hudState.worldHasFullWeather) {
                hudState.showToast("Saved — Full Weather Toggle Applies to Next New World", 3.4f);
            } else if (settings.backend != hudState.config.startupBackendPref) {
                hudState.showToast("Saved — Restart to Switch Backend", 3.4f);
            } else if (settings.enableValidation != backend->validationActive() &&
                       backend->kind() == BackendKind::Vulkan) {
                hudState.showToast("Saved — Restart to Apply Vulkan Validation", 3.4f);
            } else {
                hudState.showToast("Settings Saved to lithos.cfg");
            }

            saveAppSettings(settings);
            hudState.config.open = false;
            hudState.config.focusedField = TextFieldId::None;
            syncTextInput(false);
        }

        // Handle HUD action buttons
        if (hudState.regenerateRequested) {
            hudState.regenerateRequested = false;
            hudState.seed = seedRng();
            settings.seed = hudState.seed;
            saveAppSettings(settings);
            timeMa = 0.0f;
            hudState.worldHasFullWeather = settings.fullWeatherEnabled;
            hudState.climate.fullWeatherEnabled = hudState.worldHasFullWeather;
            hudState.toggles.clouds = hudState.worldHasFullWeather;
            backend->setFullWeatherEnabled(hudState.worldHasFullWeather);
            backend->setWorldBlueprint(nullptr);
            blueprint.active = false;
            backend->regenerate(hudState.seed, hudState.climate);
            history.clear();
            vitalsAccum = 0.25;
            historyAccum = 0.40;
            backend->requestPlanetVitals();
            needsVisualRefresh = true;
            hudState.showToast("Generated Planet Seed #" + std::to_string(hudState.seed));
        }
        if (hudState.saveRequested) {
            hudState.saveRequested = false;
            WorldSnapshot snap;
            snap.history = history;
            if (backend->exportSnapshot(snap, hudState.seed, timeMa, seasonPhase, hudState.climate, slice) &&
                saveWorldSnapshot(settings.snapshotPath, snap)) {
                hudState.showToast("Saved: " + settings.snapshotPath);
            } else {
                hudState.showToast("Save Failed");
            }
        }
        if (hudState.loadRequested) {
            hudState.loadRequested = false;
            WorldSnapshot snap;
            if (loadWorldSnapshot(settings.snapshotPath, snap)) {
                bool ok = true;
                bool prevWeather = hudState.worldHasFullWeather;
                backend->setFullWeatherEnabled(snap.climate.fullWeatherEnabled);
                if (snap.gridW != backend->gridW() || snap.gridH != backend->gridH()) {
                    ok = backend->resize(snap.gridW, snap.gridH, snap.seed, snap.climate);
                    if (ok) {
                        sessionGridW = snap.gridW;
                        sessionGridH = snap.gridH;
                        hudState.gridW = snap.gridW;
                        hudState.gridH = snap.gridH;
                    } else {
                        backend->setFullWeatherEnabled(prevWeather);
                    }
                }
                if (ok && backend->importSnapshot(snap, hudState.climate)) {
                    hudState.seed = snap.seed;
                    settings.seed = snap.seed;
                    timeMa = snap.timeMa;
                    seasonPhase = snap.seasonPhase;
                    hudState.climate = snap.climate;
                    hudState.worldHasFullWeather = snap.climate.fullWeatherEnabled;
                    hudState.toggles.clouds = snap.climate.fullWeatherEnabled;
                    prevAutoCO2 = hudState.climate.autoCO2;
                    slice = snap.slice;
                    history = snap.history;
                    if (history.size() > kPlanetHistoryCapacity) {
                        history.erase(history.begin(),
                                      history.begin() + (history.size() - kPlanetHistoryCapacity));
                    }
                    vitalsAccum = 0.25;
                    historyAccum = 0.0;
                    backend->requestPlanetVitals();
                    needsVisualRefresh = true;
                    hudState.showToast("Loaded: " + settings.snapshotPath);
                } else {
                    hudState.showToast("Load Failed");
                }
            } else {
                hudState.showToast("Snapshot Not Found: " + settings.snapshotPath);
            }
        }

        // ------------------------------------------------------------------
        // Slice Endpoint Dragging
        // ------------------------------------------------------------------
        bool sliceChanged = false;
        slice.active = hudState.toggles.sliceOpen;
        if (slice.active && hitSphere && !hudState.config.open && !hudState.help.open && !hudState.eraModal.open &&
            !hudState.wantCaptureMouse && hudState.activeSliderId < 0) {
            float dA = std::hypot(Camera::signedDeltaU(mouseU, slice.startU) * 2.0f, mouseV - slice.startV);
            float dB = std::hypot(Camera::signedDeltaU(mouseU, slice.endU) * 2.0f, mouseV - slice.endV);
            float pickR = std::max(0.015f, 0.025f / cam.zoom);

            if (wasMousePressed && (dA < pickR || dB < pickR)) {
                slice.draggingEndpoint = (dA <= dB) ? 0 : 1;
            }
            if (leftDown && slice.draggingEndpoint >= 0) {
                if (slice.draggingEndpoint == 0) {
                    slice.startU = mouseU;
                    slice.startV = std::clamp(mouseV, 0.01f, 0.99f);
                } else {
                    slice.endU = mouseU;
                    slice.endV = std::clamp(mouseV, 0.01f, 0.99f);
                }
                sliceChanged = true;
            }
        }

        // ------------------------------------------------------------------
        // Prepare Simulation Uniforms
        // ------------------------------------------------------------------
        SimUniforms simU{};
        simU.gridW = backend->gridW();
        simU.gridH = backend->gridH();
        simU.numPlates = backend->numPlates();
        simU.seed = hudState.seed;
        simU.timeMa = timeMa;
        simU.seasonPhase = seasonPhase;
        simU.axialTiltRad = hudState.climate.axialTiltDeg * 3.14159265f / 180.0f;
        simU.solarLuminosity = hudState.climate.solarLuminosity;
        simU.greenhouseCO2 = hudState.climate.greenhouseCO2;
        if (hudState.toggles.sliceOpen != prevSliceOpen) {
            prevSliceOpen = hudState.toggles.sliceOpen;
            settings.sliceOpen = prevSliceOpen;
            saveAppSettings(settings);
        }
        // Automatic coupled glacio-eustatic sea level from integrated land-ice volume
        const PlanetVitals& pvSea = backend->vitals();
        if (!hudState.toggles.riftLabMode && pvSea.valid) {
            float targetShift = std::clamp(0.14f - pvSea.landIceFraction * 2.2f, -0.85f, 0.35f);
            autoSeaLevelShift += (targetShift - autoSeaLevelShift) * 0.04f;
        } else if (hudState.toggles.riftLabMode) {
            autoSeaLevelShift = 0.0f;
        }
        simU.seaLevelOffset = hudState.climate.seaLevelOffset + autoSeaLevelShift;
        simU.erosionRate = hudState.toggles.riftLabMode ? 0.15f : hudState.climate.erosionRate;
        simU.tectonicScale = hudState.climate.tectonicScale;
        simU.simTimeSec = simTimeSec;
        simU.frameIndex = frameIndex;

        simU.brushU = mouseU;
        simU.brushV = std::clamp(mouseV, 0.0f, 1.0f);
        simU.brushRadius = hudState.brushRadius;
        simU.brushStrength = hudState.brushStrength;
        simU.brushTool = packBrushTool(hudState.activeBrush, hudState.paintBiomeId);
        simU.brushDeltaU = Camera::signedDeltaU(mouseU, prevMouseU);
        simU.brushDeltaV = mouseV - prevMouseV;
        simU.shiftHeld = shiftHeld ? 1.0f : 0.0f;
        simU.autoDisasters = hudState.climate.autoDisasters ? 1.0f : 0.0f;
        simU.disasterSeed = float(frameIndex & 0xFFFFu);
        simU.isGlobe = ((cam.mode == ProjectionMode::Globe3D) ? 1.0f : 0.0f) +
                       (hudState.worldHasFullWeather ? 2.0f : 0.0f);

        simU.sliceStartU = slice.startU;
        simU.sliceStartV = slice.startV;
        simU.sliceEndU = slice.endU;
        simU.sliceEndV = slice.endV;

        bool sculpting = leftDown && pointerOnMap && (slice.draggingEndpoint < 0) &&
                         (hudState.activeBrush != BrushTool::Inspect);
        if (sculpting) {
            simU.brushActive = 1u;
            backend->applyBrushPass(simU);
            sliceChanged = true;
            if (isDisasterTool(hudState.activeBrush) && wasMousePressed) {
                DisasterEvent ev{};
                ev.u = mouseU;
                ev.v = std::clamp(mouseV, 0.0f, 1.0f);
                ev.magnitude = hudState.brushStrength;
                switch (hudState.activeBrush) {
                    case BrushTool::Eruption: ev.kind = DisasterKind::Eruption; ev.label = "VOLCANIC ERUPTION"; break;
                    case BrushTool::Quake:    ev.kind = DisasterKind::Quake;    ev.label = "SEISMIC RUPTURE";   break;
                    case BrushTool::Tsunami:  ev.kind = DisasterKind::Tsunami;  ev.label = "TSUNAMI SURGE";     break;
                    case BrushTool::Cyclone:  ev.kind = DisasterKind::Cyclone;  ev.label = "TROPICAL CYCLONE";  break;
                    default: break;
                }
                hudState.showDisasterAlert(ev, 5.0f);
            }
        }

        // ------------------------------------------------------------------
        // Dual-Timescale Simulation Stepping (scaled by global simSpeed)
        // ------------------------------------------------------------------
        float geoRate = 0.0f, weatherRate = 0.0f, seasonRate = 0.0f;
        regimeRates(hudState.regime, hudState.timeWarp * settings.simSpeed, geoRate, weatherRate, seasonRate);

        bool didAnyStep = false;
        float dtGeoLastStep = 0.0f;
        if ((!hudState.paused && !hudState.config.open && !hudState.help.open && !hudState.eraModal.open) ||
            hudState.stepOnceRequested) {
            float dtEff = hudState.stepOnceRequested ? float(geoStepInterval) : frameDt;
            weatherAccum += double(dtEff);
            vitalsAccum += double(dtEff);
            historyAccum += double(dtEff);
            seasonPhase = std::fmod(seasonPhase + dtEff * seasonRate, 6.2831853f);

            if (weatherAccum >= weatherStepInterval || hudState.stepOnceRequested) {
                simU.dtGeo = 0.0f;
                simU.dtWeather = float(std::min(weatherStepInterval * 1.5, weatherAccum)) * weatherRate;
                FrameProfiler::ScopedStage wScope(profiler, FrameProfiler::SimWeather);
                backend->stepWeatherPass(simU);
                weatherAccum = std::fmod(weatherAccum, weatherStepInterval);
                didAnyStep = true;
            }
            constexpr double kFixedGeoDt = 0.20;
            if (hudState.stepOnceRequested) {
                geoAccum = std::max(geoAccum, kFixedGeoDt);
            } else if (geoRate > 1e-6f) {
                geoAccum = std::min(geoAccum + double(dtEff) * double(geoRate), kFixedGeoDt * 4.0);
            } else {
                geoAccum = 0.0;
            }
            int geoSubsteps = 0;
            while ((geoAccum >= kFixedGeoDt || hudState.stepOnceRequested) && geoSubsteps < 4) {
                const float dtGeoStep = float(kFixedGeoDt);
                simU.dtGeo = dtGeoStep;
                simU.dtWeather = 0.0f;
                {
                    FrameProfiler::ScopedStage gScope(profiler, FrameProfiler::SimGeo);
                    backend->stepGeoPass(simU);
                }
                timeMa += dtGeoStep * 0.25f;
                dtGeoLastStep += dtGeoStep;
                didAnyStep = true;
                geoAccum = std::max(0.0, geoAccum - kFixedGeoDt);
                ++geoSubsteps;
                if (hudState.stepOnceRequested) break;
            }
            hudState.stepOnceRequested = false;
        }

        if (vitalsAccum >= 0.25 || didAnyStep) {
            if (vitalsAccum >= 0.25 || dtGeoLastStep > 0.0f) {
                backend->requestPlanetVitals();
                vitalsAccum = 0.0;
            }
        }
        const PlanetVitals& pv = backend->vitals();
        if (didAnyStep && hudState.climate.autoCO2 && pv.valid) {
            float dtCarbon = std::clamp(dtGeoLastStep * 0.09f + 0.0025f * frameDt * hudState.simSpeed, 0.0f, 0.08f);
            float netCO2 = pv.co2OutgasRate - pv.silicateWeathering;
            hudState.climate.greenhouseCO2 = std::clamp(
                hudState.climate.greenhouseCO2 + netCO2 * dtCarbon, 0.25f, 6.00f);
        }
        if (pv.valid && (history.empty() || historyAccum >= 0.45)) {
            historyAccum = 0.0;
            PlanetHistorySample sample{};
            sample.timeMa = timeMa;
            sample.meanTempC = pv.meanTempC;
            sample.co2Ratio = hudState.climate.greenhouseCO2;
            sample.seaLevelKm = hudState.climate.seaLevelOffset + autoSeaLevelShift;
            sample.landPct = pv.landFraction * 100.0f;
            sample.icePct = (pv.seaIceFraction + pv.landIceFraction) * 100.0f;
            sample.floraPct = pv.floraFraction * 100.0f;
            sample.magmaFlux = pv.volcanicFlux;
            if (history.size() >= kPlanetHistoryCapacity) {
                history.erase(history.begin());
            }
            history.push_back(sample);
        }

        {
            DisasterEvent dev{};
            while (backend->consumeDisasterEvent(dev)) {
                hudState.showDisasterAlert(dev, 6.0f);
            }
        }

        bool seaLevelChanged = std::fabs(hudState.climate.seaLevelOffset - prevSeaLevel) > 1e-4f;
        if (didAnyStep || sculpting || seaLevelChanged || needsVisualRefresh) {
            FrameProfiler::ScopedStage vScope(profiler, FrameProfiler::VisualCache);
            backend->refreshVisualCache(simU);
            needsVisualRefresh = false;
            prevSeaLevel = hudState.climate.seaLevelOffset;
        }
        if (slice.active && (didAnyStep || sculpting || sliceChanged || seaLevelChanged)) {
            FrameProfiler::ScopedStage sScope(profiler, FrameProfiler::SliceSample);
            backend->updateSliceSample(simU);
        }

        if (pointerOnMap && (frameIndex % 4 == 0)) {
            backend->requestCursorTelemetry(mouseU, mouseV, hudState.climate.seaLevelOffset);
        }

        float blendRate = std::min(1.0f, frameDt * 12.0f);
        for (uint32_t i = 0; i < kLensCount; ++i) {
            float target = (uint32_t(hudState.activeLens) == i) ? 1.0f : 0.0f;
            lensWeights[i] += (target - lensWeights[i]) * blendRate;
        }

        float geoAlpha = (hudState.paused || hudState.config.open || hudState.help.open || hudState.eraModal.open) ? 1.0f : std::clamp(float(geoAccum / 0.20), 0.0f, 1.0f);
        float weatherAlpha = (hudState.paused || hudState.config.open || hudState.help.open || hudState.eraModal.open) ? 1.0f : std::clamp(float(weatherAccum / weatherStepInterval), 0.0f, 1.0f);

        WorldRenderUniforms worldU{};
        worldU.camCenterU = cam.centerU;
        worldU.camCenterV = cam.centerV;
        worldU.camZoom = cam.zoom;
        worldU.viewportAspect = viewW / viewH;
        worldU.interpGeoAlpha = geoAlpha;
        worldU.interpWeatherAlpha = weatherAlpha;
        worldU.seaLevelOffset = hudState.climate.seaLevelOffset;
        worldU.timeSec = simTimeSec;
        worldU.sunDirX = 0.62f;
        worldU.sunDirY = -0.45f;
        worldU.sunDirZ = 0.64f;
        worldU.gridW = float(backend->gridW());
        worldU.gridH = float(backend->gridH());
        worldU.showClouds = (hudState.worldHasFullWeather && hudState.toggles.clouds) ? 1.0f : 0.0f;
        worldU.showWindArrows = hudState.toggles.windArrows ? 1.0f : 0.0f;
        worldU.showBoundaries = hudState.toggles.plateBoundaries ? 1.0f : 0.0f;
        worldU.showGrid = hudState.toggles.gridLines ? 1.0f : 0.0f;
        worldU.sliceActive = slice.active ? 1.0f : 0.0f;
        worldU.sliceStartU = slice.startU;
        worldU.sliceStartV = slice.startV;
        worldU.sliceEndU = slice.endU;
        worldU.sliceEndV = slice.endV;
        worldU.brushU = mouseU;
        worldU.brushV = std::clamp(mouseV, 0.0f, 1.0f);
        worldU.brushRadius = hudState.brushRadius;
        worldU.brushVisible = (pointerOnMap && hudState.activeBrush != BrushTool::Inspect) ? 1.0f : 0.0f;
        worldU.brushActive = sculpting ? 1.0f : 0.0f;
        worldU.lensW0 = { lensWeights[0], lensWeights[1], lensWeights[2], lensWeights[3] };
        worldU.lensW1 = { lensWeights[4], lensWeights[5], lensWeights[6], lensWeights[7] };
        worldU.lensW2 = { lensWeights[8], 0.0f, float(hudState.interpMode), hudState.toggles.showRivers ? 1.0f : 0.0f };
        cam.writeGlobeUniforms(worldU);
        worldU.globeRight[3] = lensWeights[9];
        worldU.globeUp[3] = hudState.toggles.showCurrents ? 1.0f : 0.0f;
        worldU.globeFwd[3] = hudState.worldHasFullWeather ? 1.0f : 0.0f;

        SliceDrawerRect sliceRect = hud.computeSliceRect(viewW, viewH, hudState.toggles);
        SliceRenderUniforms sliceU{};
        sliceU.rectX = sliceRect.x;
        sliceU.rectY = sliceRect.y;
        sliceU.rectW = sliceRect.w;
        sliceU.rectH = sliceRect.h;
        sliceU.seaLevelOffset = hudState.climate.seaLevelOffset;
        sliceU.timeSec = simTimeSec;
        sliceU.sliceLengthKm = hudState.sliceLengthKm;
        sliceU.interpGeoAlpha = geoAlpha;
        sliceU.viewportW = viewW;
        sliceU.viewportH = viewH;
        sliceU.numSamples = float(kSliceSamples);

        {
            FrameProfiler::ScopedStage rScope(profiler, FrameProfiler::Render);
            backend->renderFrame(worldU, slice.active, sliceRect, sliceU);
        }
        profiler.endFrame(backendKindShortName(backend->kind()).data());

        // Precise Frame Rate Lock / Cap pacing
        if (settings.targetFps > 0) {
            double targetFrameMs = 1000.0 / double(settings.targetFps);
            double workMs = double(SDL_GetPerformanceCounter() - nowCounter) * 1000.0 / double(perfFreq);
            if (workMs < targetFrameMs) {
                double sleepMs = targetFrameMs - workMs;
                if (sleepMs > 2.0) {
                    SDL_Delay(Uint32(sleepMs - 1.0));
                }
                // Busy-wait for remainder to guarantee sub-millisecond frame lock accuracy
                while (double(SDL_GetPerformanceCounter() - nowCounter) * 1000.0 / double(perfFreq) < targetFrameMs) {
                    // spin lock
                }
            }
        } else if (settings.presentMode != PresentModePref::Immediate) {
            double workMs = double(SDL_GetPerformanceCounter() - nowCounter) * 1000.0 / double(perfFreq);
            if (workMs < 4.0) {
                SDL_Delay(Uint32(4.0 - workMs));
            }
        }

        prevMouseU = mouseU;
        prevMouseV = mouseV;
        ++frameIndex;
    }

    syncTextInput(false);
    backend->shutdown();
    return 0;
}
