#pragma once

#include "core/Snapshot.hpp"
#include "core/TectonicOffload.hpp"
#include "core/Types.hpp"
#include "gpu/GpuContext.hpp"

#include <SDL3/SDL.h>
#include <cstdint>
#include <vector>

namespace lithos {

class WorldBlueprint;

// Compacted single-live + 4-shared-scratch GPU texture pool (~132 B/px Full, ~124 B/px Lite)
struct SimTexPool {
    SDL_GPUTexture* crust       = nullptr; // RGBA32F (16 B/px)
    SDL_GPUTexture* tectonic    = nullptr; // RGBA16F ( 8 B/px)
    SDL_GPUTexture* mantle      = nullptr; // RGBA16F ( 8 B/px)
    SDL_GPUTexture* atmo        = nullptr; // RGBA16F ( 8 B/px)
    SDL_GPUTexture* climate     = nullptr; // RGBA16F ( 8 B/px)
    SDL_GPUTexture* cloud       = nullptr; // RGBA8   ( 4 B/px, or 1x1 dummy in Lite mode)
    SDL_GPUTexture* flora       = nullptr; // RGBA16F ( 8 B/px)
    SDL_GPUTexture* hazard      = nullptr; // RGBA16F ( 8 B/px)
    SDL_GPUTexture* hydro       = nullptr; // RGBA16F ( 8 B/px)
    SDL_GPUTexture* province    = nullptr; // RGBA16F ( 8 B/px)
    SDL_GPUTexture* ocean       = nullptr; // RGBA16F ( 8 B/px)
    SDL_GPUTexture* normalBiome = nullptr; // RGBA8   ( 4 B/px)

    SDL_GPUTexture* scratch32   = nullptr; // RGBA32F (16 B/px)
    SDL_GPUTexture* scratch16A  = nullptr; // RGBA16F ( 8 B/px)
    SDL_GPUTexture* scratch16B  = nullptr; // RGBA16F ( 8 B/px)
    SDL_GPUTexture* scratch8    = nullptr; // RGBA8   ( 4 B/px, or 1x1 dummy in Lite mode)
    bool cloudAllocatedFull = false;
};

class Simulation {
public:
    Simulation() = default;
    ~Simulation();

    Simulation(const Simulation&) = delete;
    Simulation& operator=(const Simulation&) = delete;

    bool init(const GpuContext& gpu, uint32_t gridW, uint32_t gridH, uint32_t seed);
    bool resize(uint32_t gridW, uint32_t gridH, uint32_t seed, const ClimateParams& climate);
    void shutdown();

    void setFullWeatherEnabled(bool enabled);
    bool fullWeatherEnabled() const { return fullWeatherEnabled_; }

    void setWorldBlueprint(const WorldBlueprint* blueprint);
    void regenerate(uint32_t seed, const ClimateParams& climate);

    // Individual GPU passes (explicit separate compute passes for hazard-free Vulkan barriers)
    void applyBrushPass(const SimUniforms& uniforms);
    void stepGeoPass(const SimUniforms& uniforms);
    void stepWeatherPass(const SimUniforms& uniforms);
    void refreshVisualCache(const SimUniforms& uniforms);
    void updateSliceSample(const SimUniforms& uniforms);

    // Non-blocking fenced 1x1 cursor readback & global vitals reduction
    void requestCursorTelemetry(float u, float v, float seaLevelOffset);
    void pollCursorTelemetry();
    const CursorTelemetry& telemetry() const { return telemetry_; }

    void requestPlanetVitals();
    void pollPlanetVitals();
    const PlanetVitals& vitals() const { return vitals_; }

    // Full binary snapshot save/load
    bool exportSnapshot(WorldSnapshot& outSnap, uint32_t seed, float timeMa, float seasonPhase,
                        const ClimateParams& climate, const SliceState& slice) const;
    bool importSnapshot(const WorldSnapshot& snap, const ClimateParams& climate);

    // Accessors for Renderer binding
    uint32_t gridW() const { return gridW_; }
    uint32_t gridH() const { return gridH_; }
    uint32_t numPlates() const { return numPlates_; }

    SDL_GPUTexture* crust() const { return tex_.crust; }
    SDL_GPUTexture* tectonic() const { return tex_.tectonic; }
    SDL_GPUTexture* mantle() const { return tex_.mantle; }
    SDL_GPUTexture* atmo() const { return tex_.atmo; }
    SDL_GPUTexture* climate() const { return tex_.climate; }
    SDL_GPUTexture* cloud() const { return tex_.cloud; }
    SDL_GPUTexture* flora() const { return tex_.flora; }
    SDL_GPUTexture* hazard() const { return tex_.hazard; }
    SDL_GPUTexture* hydro() const { return tex_.hydro; }
    SDL_GPUTexture* province() const { return tex_.province; }
    SDL_GPUTexture* ocean() const { return tex_.ocean; }
    SDL_GPUTexture* normalBiome() const { return tex_.normalBiome; }
    SDL_GPUBuffer* plateBuffer() const { return plateBuffer_; }
    SDL_GPUBuffer* sliceBuffer() const { return sliceBuffer_; }

private:
    bool createPipelines();
    bool createTexPool(uint32_t w, uint32_t h, bool fullWeather, SimTexPool& outPool) const;
    void releaseTexPool(SimTexPool& pool) const;
    void ensureCloudResources();
    bool createResources();
    void releaseResources();
    void generatePlatesCpu(uint32_t seed);
    void seedProvinceAndOcean(const SimUniforms& uniforms, bool seedProvince, bool seedOcean);

    void downloadTextureBytes(SDL_GPUTexture* tex, uint32_t bytesPerPx, std::vector<uint8_t>& outBytes) const;
    void uploadTextureBytes(SDL_GPUTexture* tex, uint32_t bytesPerPx, const std::vector<uint8_t>& bytes) const;

    const GpuContext* gpu_ = nullptr;
    uint32_t gridW_ = kDefaultGridWidth;
    uint32_t gridH_ = kDefaultGridHeight;
    uint32_t numPlates_ = 14;
    uint32_t worldSeed_ = 0;
    float splitAccumMa_ = 0.0f;
    uint32_t splitCount_ = 0;
    bool fullWeatherEnabled_ = true;
    std::vector<GpuPlate> plates_;
    std::vector<float> platePhase_;
    AsyncTectonicWorker tectonicWorker_;

    // Compute pipelines
    SDL_GPUComputePipeline* pipeGenesis_ = nullptr;
    SDL_GPUComputePipeline* pipeBrush_ = nullptr;
    SDL_GPUComputePipeline* pipeTectonics_ = nullptr;
    SDL_GPUComputePipeline* pipePlateHeal_ = nullptr;
    SDL_GPUComputePipeline* pipeIsostasy_ = nullptr;
    SDL_GPUComputePipeline* pipeProvinceRift_ = nullptr;
    SDL_GPUComputePipeline* pipeWeather_ = nullptr;
    SDL_GPUComputePipeline* pipeOcean_ = nullptr;
    SDL_GPUComputePipeline* pipeErosion_ = nullptr;
    SDL_GPUComputePipeline* pipeHydro_ = nullptr;
    SDL_GPUComputePipeline* pipeBioHazard_ = nullptr;
    SDL_GPUComputePipeline* pipeBiome_ = nullptr;
    SDL_GPUComputePipeline* pipeVitals_ = nullptr;
    SDL_GPUComputePipeline* pipeSlice_ = nullptr;

    SimTexPool tex_{};

    // GPU buffers & blueprint input texture
    SDL_GPUBuffer* plateBuffer_ = nullptr;
    SDL_GPUBuffer* sliceBuffer_ = nullptr;
    SDL_GPUBuffer* vitalsBuffer_ = nullptr;
    SDL_GPUTexture* blueprintTex_ = nullptr;
    SDL_GPUSampler* blueprintSampler_ = nullptr;
    const WorldBlueprint* blueprint_ = nullptr;

    // Async cursor & vitals readback
    SDL_GPUTransferBuffer* cursorTB_ = nullptr;
    SDL_GPUFence* cursorFence_ = nullptr;
    float pendingU_ = 0.5f;
    float pendingV_ = 0.5f;
    float pendingSeaLevel_ = 0.0f;
    float lastSeaLevelOffset_ = 0.0f;
    CursorTelemetry telemetry_{};

    SDL_GPUTransferBuffer* vitalsTB_ = nullptr;
    SDL_GPUFence* vitalsFence_ = nullptr;
    PlanetVitals vitals_{};
};

} // namespace lithos
