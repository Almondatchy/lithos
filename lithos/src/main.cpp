#include "core/BackendFactory.hpp"
#include "core/Camera.hpp"
#include "core/Config.hpp"
#include "core/ISandboxBackend.hpp"
#include "core/Snapshot.hpp"
#include "core/Types.hpp"
#include "ui/Hud.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <string>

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
    HudState hudState{};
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
                        handleConfigTextInput(hudState.config, ev.text.text);
                        break;
                    case SDL_EVENT_KEY_DOWN:
                        if (ev.key.key == SDLK_ESCAPE) {
                            running = false;
                        } else if (ev.key.key == SDLK_BACKSPACE) {
                            handleConfigBackspace(hudState.config);
                        } else if (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER) {
                            hudState.config.launchRequested = true;
                        }
                        break;
                    default: break;
                }
            }

            hud.buildLauncher(backend->hudCanvas(), viewW, viewH, hudState);
            syncTextInput(hudState.config.focusedField != TextFieldId::None);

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

            backend->renderHudOnly();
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
    if (!backend->initSim(sessionGridW, sessionGridH, settings.seed)) {
        std::fprintf(stderr, "[Lithos] Failed to initialize %s simulation backend.\n",
                     backendKindShortName(backend->kind()).data());
        backend->shutdown();
        return 1;
    }

    hudState.config.open = false;
    hudState.config.isLauncher = false;
    hudState.config.focusedField = TextFieldId::None;
    hudState.config.syncFromSettings(settings);
    hudState.seed = settings.seed;
    hudState.gridW = sessionGridW;
    hudState.gridH = sessionGridH;

    if (backend->isFallback()) {
        hudState.showToast(backend->fallbackReason() + "  |  " +
                           std::to_string(sessionGridW) + "x" + std::to_string(sessionGridH) +
                           "  |  F10 Config", 5.0f);
    } else {
        hudState.showToast(std::string(backendKindShortName(backend->kind())) + " Ready  |  " +
                           std::to_string(sessionGridW) + "x" + std::to_string(sessionGridH) +
                           " Grid  |  F10 Config", 3.5f);
    }

    Camera cam{};
    SliceState slice{};

    float lensWeights[kLensCount]{ 1, 0, 0, 0, 0, 0, 0, 0 };

    double geoAccum = 0.0;
    double weatherAccum = 0.0;
    const double geoStepInterval = 1.0 / 12.0;
    const double weatherStepInterval = 1.0 / 30.0;

    float simTimeSec = 0.0f;
    float timeMa = 0.0f;
    float seasonPhase = 0.3f;
    uint32_t frameIndex = 0;

    bool panning = false;
    bool leftDown = false;
    float prevMouseU = 0.5f;
    float prevMouseV = 0.5f;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;
    float fpsSmooth = 60.0f;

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

    while (running) {
        uint64_t nowCounter = SDL_GetPerformanceCounter();
        float frameDt = float(double(nowCounter - prevCounter) / double(perfFreq));
        prevCounter = nowCounter;
        frameDt = std::clamp(frameDt, 0.0001f, 0.1f);
        simTimeSec += frameDt;
        fpsSmooth = fpsSmooth * 0.92f + (1.0f / frameDt) * 0.08f;

        if (hudState.toastTimer > 0.0f) {
            hudState.toastTimer = std::max(0.0f, hudState.toastTimer - frameDt);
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

                    if (panning && !hudState.config.open) {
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
                               !hudState.config.open) {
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
                    if (!hudState.wantCaptureMouse && !hudState.config.open) {
                        float anchorU = 0.5f, anchorV = 0.5f;
                        cam.screenToUV(hudState.mouseX, hudState.mouseY, viewW, viewH, anchorU, anchorV);
                        float factor = (ev.wheel.y > 0) ? 1.18f : (1.0f / 1.18f);
                        cam.zoomBy(factor, anchorU, std::clamp(anchorV, 0.0f, 1.0f));
                    }
                    break;
                }
                case SDL_EVENT_TEXT_INPUT:
                    if (hudState.config.open) {
                        handleConfigTextInput(hudState.config, ev.text.text);
                    }
                    break;
                case SDL_EVENT_KEY_DOWN: {
                    SDL_Keycode k = ev.key.key;
                    if (k == SDLK_F10) {
                        toggleConfigModal();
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
                        else if (k == SDLK_TAB) hudState.toggles.sliceOpen = !hudState.toggles.sliceOpen;
                        else if (k == SDLK_C) hudState.toggles.climatePanelOpen = !hudState.toggles.climatePanelOpen;
                        else if (k == SDLK_R) hudState.regenerateRequested = true;
                        else if (k == SDLK_F5) hudState.saveRequested = true;
                        else if (k == SDLK_F9) hudState.loadRequested = true;
                        else if (k == SDLK_EQUALS || k == SDLK_PLUS) cam.zoomBy(1.22f, cam.centerU, cam.centerV);
                        else if (k == SDLK_MINUS) cam.zoomBy(1.0f / 1.22f, cam.centerU, cam.centerV);
                        else if (k >= SDLK_1 && k <= SDLK_8) {
                            hudState.activeLens = ViewLens(uint32_t(k - SDLK_1));
                        }
                    }
                    break;
                }
                default: break;
            }
        }

        const bool* keys = SDL_GetKeyboardState(nullptr);
        bool shiftHeld = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
        if (!hudState.config.open) {
            float panSpeed = (0.45f / cam.zoom) * frameDt;
            if (keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT])  cam.pan(-panSpeed, 0.0f);
            if (keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT]) cam.pan(panSpeed, 0.0f);
            if (keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP])    cam.pan(0.0f, -panSpeed);
            if (keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN])  cam.pan(0.0f, panSpeed);
        }

        float mouseU = 0.5f, mouseV = 0.5f;
        cam.screenToUV(hudState.mouseX, hudState.mouseY, viewW, viewH, mouseU, mouseV);
        bool pointerOnMap = !hudState.config.open && !hudState.wantCaptureMouse && mouseV >= 0.0f && mouseV <= 1.0f;

        // ------------------------------------------------------------------
        // HUD Build & Control Handling
        // ------------------------------------------------------------------
        hudState.timeMa = timeMa;
        hudState.seasonPhase = seasonPhase;
        hudState.fps = fpsSmooth;
        hudState.sliceLengthKm = computeSliceLengthKm(slice);

        bool wasMousePressed = hudState.mousePressed;
        backend->pollCursorTelemetry();
        hud.buildAndHandle(backend->hudCanvas(), viewW, viewH, hudState, backend->telemetry());
        syncTextInput(hudState.config.open && hudState.config.focusedField != TextFieldId::None);

        // Handle Config Modal Actions
        if (hudState.openConfigRequested) {
            hudState.openConfigRequested = false;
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
        if (hudState.config.applyRequested) {
            hudState.config.applyRequested = false;
            hudState.config.commitTextFields();

            AppSettings prev = settings;
            uint32_t prevSessionW = sessionGridW;
            uint32_t prevSessionH = sessionGridH;
            settings = hudState.config.draft;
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
                if (backend->resize(sessionGridW, sessionGridH, settings.seed, hudState.climate)) {
                    timeMa = 0.0f;
                    hudState.gridW = sessionGridW;
                    hudState.gridH = sessionGridH;
                    hudState.seed = settings.seed;
                    hudState.showToast("Resized Grid to " + std::to_string(sessionGridW) + "x" +
                                       std::to_string(sessionGridH));
                } else {
                    hudState.showToast("Grid Resize Failed");
                }
            } else if (seedChanged) {
                timeMa = 0.0f;
                hudState.seed = settings.seed;
                backend->regenerate(settings.seed, hudState.climate);
                hudState.showToast("Regenerated Seed #" + std::to_string(settings.seed));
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
            backend->regenerate(hudState.seed, hudState.climate);
            hudState.showToast("Generated Planet Seed #" + std::to_string(hudState.seed));
        }
        if (hudState.saveRequested) {
            hudState.saveRequested = false;
            WorldSnapshot snap;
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
                if (snap.gridW != backend->gridW() || snap.gridH != backend->gridH()) {
                    ok = backend->resize(snap.gridW, snap.gridH, snap.seed, snap.climate);
                    if (ok) {
                        sessionGridW = snap.gridW;
                        sessionGridH = snap.gridH;
                        hudState.gridW = snap.gridW;
                        hudState.gridH = snap.gridH;
                    }
                }
                if (ok && backend->importSnapshot(snap, hudState.climate)) {
                    hudState.seed = snap.seed;
                    settings.seed = snap.seed;
                    timeMa = snap.timeMa;
                    seasonPhase = snap.seasonPhase;
                    hudState.climate = snap.climate;
                    slice = snap.slice;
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
        if (slice.active && !hudState.config.open && !hudState.wantCaptureMouse && hudState.activeSliderId < 0) {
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
        simU.seaLevelOffset = hudState.climate.seaLevelOffset;
        simU.erosionRate = hudState.climate.erosionRate;
        simU.tectonicScale = hudState.climate.tectonicScale;
        simU.simTimeSec = simTimeSec;
        simU.frameIndex = frameIndex;

        simU.brushU = mouseU;
        simU.brushV = std::clamp(mouseV, 0.0f, 1.0f);
        simU.brushRadius = hudState.brushRadius;
        simU.brushStrength = hudState.brushStrength;
        simU.brushTool = uint32_t(hudState.activeBrush);
        simU.brushDeltaU = Camera::signedDeltaU(mouseU, prevMouseU);
        simU.brushDeltaV = mouseV - prevMouseV;
        simU.shiftHeld = shiftHeld ? 1.0f : 0.0f;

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
        }

        // ------------------------------------------------------------------
        // Dual-Timescale Simulation Stepping
        // ------------------------------------------------------------------
        float geoRate = 0.0f, weatherRate = 0.0f, seasonRate = 0.0f;
        regimeRates(hudState.regime, hudState.timeWarp, geoRate, weatherRate, seasonRate);

        bool didAnyStep = false;
        if ((!hudState.paused && !hudState.config.open) || hudState.stepOnceRequested) {
            float dtEff = hudState.stepOnceRequested ? float(geoStepInterval) : frameDt;
            geoAccum += double(dtEff);
            weatherAccum += double(dtEff);
            seasonPhase = std::fmod(seasonPhase + dtEff * seasonRate, 6.2831853f);

            if (weatherAccum >= weatherStepInterval || hudState.stepOnceRequested) {
                simU.dtGeo = 0.0f;
                simU.dtWeather = float(std::min(weatherStepInterval * 1.5, weatherAccum)) * weatherRate;
                backend->stepWeatherPass(simU);
                weatherAccum = std::fmod(weatherAccum, weatherStepInterval);
                didAnyStep = true;
            }
            if (geoAccum >= geoStepInterval || hudState.stepOnceRequested) {
                float dtGeoStep = float(std::min(geoStepInterval * 1.5, geoAccum)) * geoRate;
                if (dtGeoStep > 1e-6f) {
                    simU.dtGeo = dtGeoStep;
                    simU.dtWeather = 0.0f;
                    backend->stepGeoPass(simU);
                    timeMa += dtGeoStep * 0.25f;
                    didAnyStep = true;
                }
                geoAccum = std::fmod(geoAccum, geoStepInterval);
            }
            hudState.stepOnceRequested = false;
        }

        if (didAnyStep || sculpting || (frameIndex % 15 == 0)) {
            backend->refreshVisualCache(simU);
        }
        if (slice.active && (didAnyStep || sculpting || sliceChanged || frameIndex % 6 == 0)) {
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

        float geoAlpha = (hudState.paused || hudState.config.open) ? 1.0f : std::clamp(float(geoAccum / geoStepInterval), 0.0f, 1.0f);
        float weatherAlpha = (hudState.paused || hudState.config.open) ? 1.0f : std::clamp(float(weatherAccum / weatherStepInterval), 0.0f, 1.0f);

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
        worldU.showClouds = hudState.toggles.clouds ? 1.0f : 0.0f;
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

        backend->renderFrame(worldU, slice.active, sliceRect, sliceU);

        prevMouseU = mouseU;
        prevMouseV = mouseV;
        ++frameIndex;
    }

    syncTextInput(false);
    backend->shutdown();
    return 0;
}
