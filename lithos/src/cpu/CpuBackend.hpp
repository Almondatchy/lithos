#pragma once

#include "core/FontAtlas.hpp"
#include "core/ISandboxBackend.hpp"
#include "core/TectonicOffload.hpp"
#include "core/WorldBlueprint.hpp"

#include <SDL3/SDL.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace lithos {

struct Vec4f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

struct CpuHudCmd {
    bool isText = false;
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    float u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
    HudColor col{ 1, 1, 1, 1 };
};

class CpuBackend : public ISandboxBackend, public IHudCanvas {
public:
    CpuBackend() = default;
    ~CpuBackend() override;

    bool initDevice(const char* title, int width, int height, bool fullscreen,
                    PresentModePref presentMode, bool enableValidation) override;
    void shutdown() override;

    BackendKind kind() const override { return BackendKind::CPU; }
    const char* driverName() const override { return driverName_.c_str(); }
    bool validationActive() const override { return false; }

    SDL_Window* window() const override { return window_; }
    void drawableSize(int& outW, int& outH) const override;
    bool setFullscreen(bool fullscreen) override;
    PresentModePref setPresentMode(PresentModePref requested) override;

    void setWorldBlueprint(const WorldBlueprint* blueprint) override;
    void setFullWeatherEnabled(bool enabled) override { fullWeatherEnabled_ = enabled; }
    bool fullWeatherEnabled() const { return fullWeatherEnabled_; }
    bool initSim(uint32_t gridW, uint32_t gridH, uint32_t seed) override;
    bool resize(uint32_t gridW, uint32_t gridH, uint32_t seed, const ClimateParams& climate) override;
    void regenerate(uint32_t seed, const ClimateParams& climate) override;

    void applyBrushPass(const SimUniforms& uniforms) override;
    void stepGeoPass(const SimUniforms& uniforms) override;
    void stepWeatherPass(const SimUniforms& uniforms) override;
    void refreshVisualCache(const SimUniforms& uniforms) override;
    void updateSliceSample(const SimUniforms& uniforms) override;

    void requestCursorTelemetry(float u, float v, float seaLevelOffset) override;
    void pollCursorTelemetry() override;
    const CursorTelemetry& telemetry() const override { return telemetry_; }
    void requestPlanetVitals() override;
    void pollPlanetVitals() override {}
    const PlanetVitals& vitals() const override { return vitals_; }
    bool consumeDisasterEvent(DisasterEvent& outEvent) override;

    uint32_t gridW() const override { return gridW_; }
    uint32_t gridH() const override { return gridH_; }
    uint32_t numPlates() const override { return numPlates_; }

    bool exportSnapshot(WorldSnapshot& outSnap, uint32_t seed, float timeMa, float seasonPhase,
                        const ClimateParams& climate, const SliceState& slice) const override;
    bool importSnapshot(const WorldSnapshot& snap, const ClimateParams& climate) override;

    IHudCanvas& hudCanvas() override { return *this; }
    void renderFrame(const WorldRenderUniforms& worldU,
                     bool drawSlice,
                     const SliceDrawerRect& sliceRect,
                     const SliceRenderUniforms& sliceU) override;
    void renderHudOnly() override;

    // IHudCanvas
    void beginHudFrame() override;
    void pushRect(float x, float y, float w, float h, HudColor col) override;
    void pushRectOutline(float x, float y, float w, float h, float thick, HudColor col) override;
    void pushText(float x, float y, float scale, HudColor col, std::string_view text) override;
    float measureText(float scale, std::string_view text) const override;

private:
    struct LatLutRow {
        float sLat = 0.0f;
        float absLat = 0.0f;
        float cosLat = 1.0f;
        float corSign = 1.0f;
        float polarThin = 1.0f;
        float poleFade = 1.0f;
    };

    void startThreadPool(uint32_t numThreads);
    void stopThreadPool();

    template <typename Fn>
    void parallelRows(int height, Fn&& fn) const;

    void buildStaticLuts();
    void rebuildLatLut();
    float sampleStormLut(float u, float v, float t) const;
    void seedFloraFromClimate(float seaLevelOffset);
    void seedHydroFromClimate(float seaLevelOffset);
    void seedProvinceFromBlueprint();
    void seedOceanFromClimate(float seaLevelOffset);
    void updateVitals(float seaLevelOffset);
    void pushDisasterEvent(DisasterKind kind, float u, float v, float magnitude, const char* label);

    bool allocateSim();
    void releaseSimPool();
    void ensureCloudBuffer();
    void generatePlates(uint32_t seed);
    void ensureFramebuffer(int w, int h);
    void rasterizeWorld(int fbW, int fbH, const WorldRenderUniforms& u);
    void rasterizeSlice(int fbW, int fbH, const SliceDrawerRect& rect, const SliceRenderUniforms& u);
    void rasterizeHud(int fbW, int fbH);
    void presentFramebuffer(int fbW, int fbH);

    SDL_Window* window_ = nullptr;
    SDL_Renderer* sdlRenderer_ = nullptr;
    SDL_Texture* fbTex_ = nullptr;
    int fbW_ = 0;
    int fbH_ = 0;
    std::vector<uint32_t> framebuffer_;

    std::string driverName_ = "CPU Software";
    uint32_t numThreads_ = 4;

    // Persistent worker thread pool (eliminates per-pass thread spawn/join overhead)
    mutable std::mutex poolMutex_;
    mutable std::condition_variable poolWorkCv_;
    mutable std::condition_variable poolDoneCv_;
    std::vector<std::thread> workers_;
    mutable std::function<void(int, int)> poolTask_;
    mutable int poolHeight_ = 0;
    mutable int poolChunk_ = 1;
    mutable uint32_t poolActiveWorkers_ = 0;
    mutable uint32_t poolRemaining_ = 0;
    mutable uint64_t poolEpoch_ = 0;
    bool poolStop_ = false;

    // Precomputed LUTs (trading a few MB of RAM for much faster stepping/rasterization)
    static constexpr int kStormLutW = 256;
    static constexpr int kStormLutH = 128;
    std::vector<float> stormNoiseLut_;
    std::vector<LatLutRow> latLut_;
    std::vector<uint8_t> ditherLut_; // 256x256 deterministic relief variation LUT

    FontAtlasData fontAtlas_{};
    std::vector<CpuHudCmd> hudCmds_;

    // Optional pre-generation world blueprint
    const WorldBlueprint* blueprint_ = nullptr;

    // Simulation state
    bool simInitialized_ = false;
    bool fullWeatherEnabled_ = true;
    uint32_t gridW_ = 512;
    uint32_t gridH_ = 256;
    uint32_t numPlates_ = 14;
    uint32_t worldSeed_ = 0;
    float splitAccumMa_ = 0.0f;
    uint32_t splitCount_ = 0;
    std::vector<GpuPlate> plates_;
    std::vector<float> platePhase_;
    std::vector<GpuSliceColumn> sliceCols_;
    AsyncTectonicWorker tectonicWorker_;

    // 12 single-live grids + 4 shared scratch buffers (saves ~33% RAM vs 11 ping-pong pairs)
    std::vector<Vec4f> crust_;
    std::vector<Vec4f> tectonic_;
    std::vector<Vec4f> mantle_;
    std::vector<Vec4f> atmo_;
    std::vector<Vec4f> climate_;
    std::vector<Vec4f> cloud_;        // 1x1 dummy when fullWeatherEnabled_ == false
    std::vector<Vec4f> flora_;        // R=biomass, G=health, B=ash, A=scar
    std::vector<Vec4f> hazard_;       // R=seismic, G=tsunami, B=cyclone, A=eruption
    std::vector<Vec4f> hydro_;        // R=riverFlow, G=precipRate, B=wetness, A=lakeDepthKm
    std::vector<Vec4f> province_;     // R=volcanicArc, G=riftZone, B=lipBasaltKm, A=provinceAge
    std::vector<Vec4f> ocean_;        // R=currU, G=currV, B=sstAnomaly, A=upwelling
    std::vector<Vec4f> normalBiome_;  // RGB=normal, A=biomeId
    std::vector<Vec4f> scratchA_;
    std::vector<Vec4f> scratchB_;
    std::vector<Vec4f> scratchC_;
    std::vector<Vec4f> scratchD_;

    float naturalEventCooldown_ = 4.0f;
    float lastSeaLevelOffset_ = 0.0f;
    std::vector<DisasterEvent> eventQueue_;
    CursorTelemetry telemetry_{};
    PlanetVitals vitals_{};
};

} // namespace lithos
