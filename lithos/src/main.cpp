#include "core/Camera.hpp"
#include "core/Snapshot.hpp"
#include "core/Types.hpp"
#include "gpu/GpuContext.hpp"
#include "gpu/Renderer.hpp"
#include "gpu/Simulation.hpp"
#include "ui/Hud.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>

using namespace lithos;

namespace {

AppConfig parseArgs(int argc, char** argv) {
    AppConfig cfg{};
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--validation") {
            cfg.enableValidation = true;
        } else if (arg == "--fullscreen") {
            cfg.fullscreen = true;
        } else if (arg == "--grid" && i + 1 < argc) {
            uint32_t w = 0, h = 0;
            if (std::sscanf(argv[++i], "%ux%u", &w, &h) == 2 && w >= 128 && h >= 64) {
                cfg.gridWidth = w;
                cfg.gridHeight = h;
            }
        } else if (arg == "--seed" && i + 1 < argc) {
            cfg.seed = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--snapshot" && i + 1 < argc) {
            cfg.snapshotPath = argv[++i];
        } else if (arg == "--help" || arg == "-h") {
            std::printf(
                "Lithos — GPU-Accelerated Planetary Tectonics & Climate Sandbox\n"
                "Usage: lithos [options]\n"
                "  --grid WxH       Simulation grid resolution (default: 2048x1024)\n"
                "  --seed N         Initial world generation seed (default: 1337)\n"
                "  --snapshot PATH  Binary snapshot path for Save/Load (default: lithos_world.bin)\n"
                "  --validation     Enable Vulkan validation layers (requires vulkan-validationlayers)\n"
                "  --fullscreen     Start in fullscreen mode\n"
                "\nControls:\n"
                "  WASD / Right-Drag / Mid-Drag  Pan map (east-west wraparound)\n"
                "  Scroll / + / -                Zoom\n"
                "  Left-Drag on Map              Sculpt with active brush (or drag slice A/B endpoints)\n"
                "  Shift + Left-Drag             Invert brush (lower crust / cool / clear)\n"
                "  1..8                          Switch diagnostic view lens\n"
                "  Space                         Pause / Resume\n"
                "  Tab                           Toggle cross-section slice drawer\n"
                "  C                             Toggle climate forcing panel\n"
                "  R                             Regenerate new random planet\n"
                "  F5 / F9                       Quick Save / Quick Load snapshot\n"
            );
            std::exit(0);
        }
    }
    return cfg;
}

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

} // namespace

int main(int argc, char** argv) {
    AppConfig cfg = parseArgs(argc, argv);

    GpuContext gpu;
    if (!gpu.init("Lithos — Planetary Tectonics & Climate Sandbox",
                  cfg.windowWidth, cfg.windowHeight, cfg.fullscreen, cfg.enableValidation)) {
        return 1;
    }

    Simulation sim;
    if (!sim.init(gpu, cfg.gridWidth, cfg.gridHeight, cfg.seed)) {
        std::fprintf(stderr, "[Lithos] Failed to initialize GPU compute simulation.\n");
        return 1;
    }

    Renderer renderer;
    if (!renderer.init(gpu)) {
        std::fprintf(stderr, "[Lithos] Failed to initialize GPU renderer pipelines.\n");
        return 1;
    }

    Camera cam{};
    SliceState slice{};
    Hud hud;
    HudState hudState{};
    hudState.seed = cfg.seed;
    hudState.gridW = cfg.gridWidth;
    hudState.gridH = cfg.gridHeight;
    hudState.showToast("Lithos Ready  |  " + std::to_string(cfg.gridWidth) + "x" + std::to_string(cfg.gridHeight) + " GPU Grid", 3.5f);

    // Smoothly cross-faded diagnostic lens weights
    float lensWeights[kLensCount]{ 1, 0, 0, 0, 0, 0, 0, 0 };

    // Dual-timescale accumulators + interpolation alphas
    double geoAccum = 0.0;
    double weatherAccum = 0.0;
    const double geoStepInterval = 1.0 / 12.0;      // 12 Hz tectonic compute ticks (interpolated to display FPS)
    const double weatherStepInterval = 1.0 / 30.0;  // 30 Hz atmospheric compute ticks

    float simTimeSec = 0.0f;
    float timeMa = 0.0f;
    float seasonPhase = 0.3f;
    uint32_t frameIndex = 0;

    bool running = true;
    bool panning = false;
    bool leftDown = false;
    float prevMouseU = 0.5f;
    float prevMouseV = 0.5f;
    float lastMouseX = 0.0f;
    float lastMouseY = 0.0f;
    float fpsSmooth = 60.0f;

    uint64_t perfFreq = SDL_GetPerformanceFrequency();
    uint64_t prevCounter = SDL_GetPerformanceCounter();

    std::mt19937 seedRng(cfg.seed + 777u);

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
        gpu.drawableSize(viewWi, viewHi);
        float viewW = float(viewWi);
        float viewH = float(viewHi);

        // Compute DPI scale factor so mouse coords match pixel-density swapchain
        int winW = 1, winH = 1;
        SDL_GetWindowSize(gpu.window(), &winW, &winH);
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

                    if (panning) {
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
                    } else if (ev.button.button == SDL_BUTTON_RIGHT || ev.button.button == SDL_BUTTON_MIDDLE) {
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
                    if (!hudState.wantCaptureMouse) {
                        float anchorU = 0.5f, anchorV = 0.5f;
                        cam.screenToUV(hudState.mouseX, hudState.mouseY, viewW, viewH, anchorU, anchorV);
                        float factor = (ev.wheel.y > 0) ? 1.18f : (1.0f / 1.18f);
                        cam.zoomBy(factor, anchorU, std::clamp(anchorV, 0.0f, 1.0f));
                    }
                    break;
                }
                case SDL_EVENT_KEY_DOWN: {
                    SDL_Keycode k = ev.key.key;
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
                    break;
                }
                default: break;
            }
        }

        // Smooth keyboard panning (WASD / Arrow keys)
        const bool* keys = SDL_GetKeyboardState(nullptr);
        float panSpeed = (0.45f / cam.zoom) * frameDt;
        if (keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT])  cam.pan(-panSpeed, 0.0f);
        if (keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT]) cam.pan(panSpeed, 0.0f);
        if (keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP])    cam.pan(0.0f, -panSpeed);
        if (keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN])  cam.pan(0.0f, panSpeed);
        bool shiftHeld = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];

        // Map cursor position -> world UV
        float mouseU = 0.5f, mouseV = 0.5f;
        cam.screenToUV(hudState.mouseX, hudState.mouseY, viewW, viewH, mouseU, mouseV);
        bool pointerOnMap = !hudState.wantCaptureMouse && mouseV >= 0.0f && mouseV <= 1.0f;

        // ------------------------------------------------------------------
        // HUD Build & Control Handling
        // ------------------------------------------------------------------
        hudState.timeMa = timeMa;
        hudState.seasonPhase = seasonPhase;
        hudState.fps = fpsSmooth;
        hudState.sliceLengthKm = computeSliceLengthKm(slice);

        // Save snapshot for edge comparison
        bool wasMousePressed = hudState.mousePressed;
        sim.pollCursorTelemetry();
        hud.buildAndHandle(renderer, viewW, viewH, hudState, sim.telemetry());

        // Handle HUD action buttons
        if (hudState.regenerateRequested) {
            hudState.regenerateRequested = false;
            hudState.seed = seedRng();
            timeMa = 0.0f;
            sim.regenerate(hudState.seed, hudState.climate);
            hudState.showToast("Generated Planet Seed #" + std::to_string(hudState.seed));
        }
        if (hudState.saveRequested) {
            hudState.saveRequested = false;
            WorldSnapshot snap;
            if (sim.exportSnapshot(snap, hudState.seed, timeMa, seasonPhase, hudState.climate, slice) &&
                saveWorldSnapshot(cfg.snapshotPath, snap)) {
                hudState.showToast(std::string("Saved: ") + cfg.snapshotPath);
            } else {
                hudState.showToast("Save Failed");
            }
        }
        if (hudState.loadRequested) {
            hudState.loadRequested = false;
            WorldSnapshot snap;
            if (loadWorldSnapshot(cfg.snapshotPath, snap) && sim.importSnapshot(snap, hudState.climate)) {
                hudState.seed = snap.seed;
                timeMa = snap.timeMa;
                seasonPhase = snap.seasonPhase;
                hudState.climate = snap.climate;
                slice = snap.slice;
                hudState.showToast(std::string("Loaded: ") + cfg.snapshotPath);
            } else {
                hudState.showToast("Load Failed (no matching snapshot)");
            }
        }

        // ------------------------------------------------------------------
        // Slice Endpoint Dragging (in Inspect mode or near endpoint handles)
        // ------------------------------------------------------------------
        bool sliceChanged = false;
        slice.active = hudState.toggles.sliceOpen;
        if (slice.active && !hudState.wantCaptureMouse && hudState.activeSliderId < 0) {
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
        simU.gridW = sim.gridW();
        simU.gridH = sim.gridH();
        simU.numPlates = sim.numPlates();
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
            sim.applyBrushPass(simU);
            sliceChanged = true;
        }

        // ------------------------------------------------------------------
        // Dual-Timescale Simulation Stepping
        // ------------------------------------------------------------------
        float geoRate = 0.0f, weatherRate = 0.0f, seasonRate = 0.0f;
        regimeRates(hudState.regime, hudState.timeWarp, geoRate, weatherRate, seasonRate);

        bool didAnyStep = false;
        if (!hudState.paused || hudState.stepOnceRequested) {
            float dtEff = hudState.stepOnceRequested ? float(geoStepInterval) : frameDt;
            geoAccum += double(dtEff);
            weatherAccum += double(dtEff);
            seasonPhase = std::fmod(seasonPhase + dtEff * seasonRate, 6.2831853f);

            if (weatherAccum >= weatherStepInterval || hudState.stepOnceRequested) {
                simU.dtGeo = 0.0f;
                simU.dtWeather = float(std::min(weatherStepInterval * 1.5, weatherAccum)) * weatherRate;
                sim.stepWeatherPass(simU);
                weatherAccum = std::fmod(weatherAccum, weatherStepInterval);
                didAnyStep = true;
            }
            if (geoAccum >= geoStepInterval || hudState.stepOnceRequested) {
                float dtGeoStep = float(std::min(geoStepInterval * 1.5, geoAccum)) * geoRate;
                if (dtGeoStep > 1e-6f) {
                    simU.dtGeo = dtGeoStep;
                    simU.dtWeather = 0.0f;
                    sim.stepGeoPass(simU);
                    timeMa += dtGeoStep * 0.25f;
                    didAnyStep = true;
                }
                geoAccum = std::fmod(geoAccum, geoStepInterval);
            }
            hudState.stepOnceRequested = false;
        }

        if (didAnyStep || sculpting || (frameIndex % 15 == 0)) {
            sim.refreshVisualCache(simU);
        }
        if (slice.active && (didAnyStep || sculpting || sliceChanged || frameIndex % 6 == 0)) {
            sim.updateSliceSample(simU);
        }

        // Non-blocking cursor telemetry readback every 4 frames
        if (pointerOnMap && (frameIndex % 4 == 0)) {
            sim.requestCursorTelemetry(mouseU, mouseV, hudState.climate.seaLevelOffset);
        }

        // Smooth lens cross-fading (~200 ms)
        float blendRate = std::min(1.0f, frameDt * 12.0f);
        for (uint32_t i = 0; i < kLensCount; ++i) {
            float target = (uint32_t(hudState.activeLens) == i) ? 1.0f : 0.0f;
            lensWeights[i] += (target - lensWeights[i]) * blendRate;
        }

        // Compute smooth temporal interpolation alphas between prev & curr GPU textures
        float geoAlpha = hudState.paused ? 1.0f : std::clamp(float(geoAccum / geoStepInterval), 0.0f, 1.0f);
        float weatherAlpha = hudState.paused ? 1.0f : std::clamp(float(weatherAccum / weatherStepInterval), 0.0f, 1.0f);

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
        worldU.gridW = float(sim.gridW());
        worldU.gridH = float(sim.gridH());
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

        renderer.renderFrame(sim, worldU, slice.active, sliceRect, sliceU);

        prevMouseU = mouseU;
        prevMouseV = mouseV;
        ++frameIndex;
    }

    renderer.shutdown();
    sim.shutdown();
    gpu.shutdown();
    return 0;
}
