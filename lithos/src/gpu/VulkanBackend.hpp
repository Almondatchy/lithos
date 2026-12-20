#pragma once

#include "core/ISandboxBackend.hpp"
#include "gpu/GpuContext.hpp"
#include "gpu/Renderer.hpp"
#include "gpu/Simulation.hpp"

namespace lithos {

class VulkanBackend : public ISandboxBackend {
public:
    VulkanBackend() = default;
    ~VulkanBackend() override;

    bool initDevice(const char* title, int width, int height, bool fullscreen,
                    PresentModePref presentMode, bool enableValidation) override;
    void shutdown() override;

    BackendKind kind() const override { return BackendKind::Vulkan; }
    const char* driverName() const override { return gpu_.driverName(); }
    bool validationActive() const override { return gpu_.validationActive(); }

    SDL_Window* window() const override { return gpu_.window(); }
    void drawableSize(int& outW, int& outH) const override { gpu_.drawableSize(outW, outH); }
    bool setFullscreen(bool fullscreen) override { return gpu_.setFullscreen(fullscreen); }
    PresentModePref setPresentMode(PresentModePref requested) override { return gpu_.setPresentMode(requested); }

    bool initSim(uint32_t gridW, uint32_t gridH, uint32_t seed) override;
    bool resize(uint32_t gridW, uint32_t gridH, uint32_t seed, const ClimateParams& climate) override;
    void setFullWeatherEnabled(bool enabled) override;
    void setWorldBlueprint(const WorldBlueprint* blueprint) override;
    void regenerate(uint32_t seed, const ClimateParams& climate) override;

    void applyBrushPass(const SimUniforms& uniforms) override;
    void stepGeoPass(const SimUniforms& uniforms) override;
    void stepWeatherPass(const SimUniforms& uniforms) override;
    void refreshVisualCache(const SimUniforms& uniforms) override;
    void updateSliceSample(const SimUniforms& uniforms) override;

    void requestCursorTelemetry(float u, float v, float seaLevelOffset) override;
    void pollCursorTelemetry() override;
    const CursorTelemetry& telemetry() const override { return sim_.telemetry(); }

    void requestPlanetVitals() override;
    void pollPlanetVitals() override;
    const PlanetVitals& vitals() const override { return sim_.vitals(); }

    uint32_t gridW() const override { return sim_.gridW(); }
    uint32_t gridH() const override { return sim_.gridH(); }
    uint32_t numPlates() const override { return sim_.numPlates(); }

    bool exportSnapshot(WorldSnapshot& outSnap, uint32_t seed, float timeMa, float seasonPhase,
                        const ClimateParams& climate, const SliceState& slice) const override;
    bool importSnapshot(const WorldSnapshot& snap, const ClimateParams& climate) override;

    IHudCanvas& hudCanvas() override { return renderer_; }
    void renderFrame(const WorldRenderUniforms& worldU,
                     bool drawSlice,
                     const SliceDrawerRect& sliceRect,
                     const SliceRenderUniforms& sliceU) override;
    void renderHudOnly() override;

private:
    GpuContext gpu_;
    Renderer renderer_;
    Simulation sim_;
    bool simInitialized_ = false;
    bool deviceInitialized_ = false;
};

} // namespace lithos
