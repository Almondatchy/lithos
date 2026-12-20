#include "gpu/VulkanBackend.hpp"

#include <cstdio>

namespace lithos {

VulkanBackend::~VulkanBackend() {
    shutdown();
}

bool VulkanBackend::initDevice(const char* title, int width, int height, bool fullscreen,
                               PresentModePref presentMode, bool enableValidation) {
    if (!gpu_.init(title, width, height, fullscreen, presentMode, enableValidation)) {
        return false;
    }
    if (!renderer_.init(gpu_)) {
        std::fprintf(stderr, "[Lithos] Vulkan renderer pipeline initialization failed.\n");
        gpu_.shutdown();
        return false;
    }
    deviceInitialized_ = true;
    return true;
}

void VulkanBackend::shutdown() {
    if (simInitialized_) {
        sim_.shutdown();
        simInitialized_ = false;
    }
    if (deviceInitialized_) {
        renderer_.shutdown();
        gpu_.shutdown();
        deviceInitialized_ = false;
    }
}

bool VulkanBackend::initSim(uint32_t gridW, uint32_t gridH, uint32_t seed) {
    if (!deviceInitialized_) return false;
    if (!sim_.init(gpu_, gridW, gridH, seed)) return false;
    simInitialized_ = true;
    return true;
}

bool VulkanBackend::resize(uint32_t gridW, uint32_t gridH, uint32_t seed, const ClimateParams& climate) {
    return simInitialized_ && sim_.resize(gridW, gridH, seed, climate);
}

void VulkanBackend::setFullWeatherEnabled(bool enabled) {
    ISandboxBackend::setFullWeatherEnabled(enabled);
    sim_.setFullWeatherEnabled(enabled);
}

void VulkanBackend::setWorldBlueprint(const WorldBlueprint* blueprint) {
    sim_.setWorldBlueprint(blueprint);
}

void VulkanBackend::regenerate(uint32_t seed, const ClimateParams& climate) {
    if (simInitialized_) sim_.regenerate(seed, climate);
}

void VulkanBackend::applyBrushPass(const SimUniforms& uniforms) {
    if (simInitialized_) sim_.applyBrushPass(uniforms);
}

void VulkanBackend::stepGeoPass(const SimUniforms& uniforms) {
    if (simInitialized_) sim_.stepGeoPass(uniforms);
}

void VulkanBackend::stepWeatherPass(const SimUniforms& uniforms) {
    if (simInitialized_) sim_.stepWeatherPass(uniforms);
}

void VulkanBackend::refreshVisualCache(const SimUniforms& uniforms) {
    if (simInitialized_) sim_.refreshVisualCache(uniforms);
}

void VulkanBackend::updateSliceSample(const SimUniforms& uniforms) {
    if (simInitialized_) sim_.updateSliceSample(uniforms);
}

void VulkanBackend::requestCursorTelemetry(float u, float v, float seaLevelOffset) {
    if (simInitialized_) sim_.requestCursorTelemetry(u, v, seaLevelOffset);
}

void VulkanBackend::pollCursorTelemetry() {
    if (simInitialized_) sim_.pollCursorTelemetry();
}

void VulkanBackend::requestPlanetVitals() {
    if (simInitialized_) sim_.requestPlanetVitals();
}

void VulkanBackend::pollPlanetVitals() {
    if (simInitialized_) sim_.pollPlanetVitals();
}

bool VulkanBackend::exportSnapshot(WorldSnapshot& outSnap, uint32_t seed, float timeMa, float seasonPhase,
                                   const ClimateParams& climate, const SliceState& slice) const {
    return simInitialized_ && sim_.exportSnapshot(outSnap, seed, timeMa, seasonPhase, climate, slice);
}

bool VulkanBackend::importSnapshot(const WorldSnapshot& snap, const ClimateParams& climate) {
    return simInitialized_ && sim_.importSnapshot(snap, climate);
}

void VulkanBackend::renderFrame(const WorldRenderUniforms& worldU,
                                bool drawSlice,
                                const SliceDrawerRect& sliceRect,
                                const SliceRenderUniforms& sliceU) {
    if (deviceInitialized_ && simInitialized_) {
        renderer_.renderFrame(sim_, worldU, drawSlice, sliceRect, sliceU);
    }
}

void VulkanBackend::renderHudOnly() {
    if (deviceInitialized_) {
        renderer_.renderHudOnly();
    }
}

} // namespace lithos
