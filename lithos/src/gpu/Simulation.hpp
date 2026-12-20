#pragma once

#include "core/Snapshot.hpp"
#include "core/Types.hpp"
#include "gpu/GpuContext.hpp"

#include <SDL3/SDL.h>
#include <cstdint>
#include <vector>

namespace lithos {

class WorldBlueprint;

struct PingPongTex {
    SDL_GPUTexture* a = nullptr;
    SDL_GPUTexture* b = nullptr;
    bool curIsA = true;

    SDL_GPUTexture* curr() const { return curIsA ? a : b; }
    SDL_GPUTexture* prev() const { return curIsA ? b : a; }
    void swap() { curIsA = !curIsA; }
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

    const PingPongTex& crust() const { return crust_; }
    const PingPongTex& tectonic() const { return tectonic_; }
    const PingPongTex& mantle() const { return mantle_; }
    const PingPongTex& atmo() const { return atmo_; }
    const PingPongTex& climate() const { return climate_; }
    const PingPongTex& cloud() const { return cloud_; }
    const PingPongTex& flora() const { return flora_; }
    const PingPongTex& hazard() const { return hazard_; }
    const PingPongTex& hydro() const { return hydro_; }
    const PingPongTex& province() const { return province_; }
    const PingPongTex& ocean() const { return ocean_; }
    SDL_GPUTexture* normalBiome() const { return normalBiome_; }
    SDL_GPUBuffer* plateBuffer() const { return plateBuffer_; }
    SDL_GPUBuffer* sliceBuffer() const { return sliceBuffer_; }

private:
    bool createPipelines();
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
    std::vector<GpuPlate> plates_;
    std::vector<float> platePhase_;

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

    // GPU textures (ping-pong prev/curr for smooth temporal interpolation)
    PingPongTex crust_;
    PingPongTex tectonic_;
    PingPongTex mantle_;
    PingPongTex atmo_;
    PingPongTex climate_;
    PingPongTex cloud_;
    PingPongTex flora_;
    PingPongTex hazard_;
    PingPongTex hydro_;
    PingPongTex province_;
    PingPongTex ocean_;
    SDL_GPUTexture* plateScratch_ = nullptr;
    SDL_GPUTexture* normalBiome_ = nullptr;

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
