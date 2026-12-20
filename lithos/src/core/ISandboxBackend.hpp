#pragma once

#include "core/Config.hpp"
#include "core/Snapshot.hpp"
#include "core/Types.hpp"

#include <SDL3/SDL.h>
#include <cstdint>
#include <string>
#include <string_view>

namespace lithos {

class WorldBlueprint;

struct HudColor {
    float r, g, b, a;
};

struct SliceDrawerRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

enum class BackendKind : uint32_t {
    Vulkan = 0,
    OpenGL = 1,
    CPU    = 2
};

inline constexpr std::string_view backendKindShortName(BackendKind k) {
    switch (k) {
        case BackendKind::Vulkan: return "VULKAN";
        case BackendKind::OpenGL: return "GL 4.3";
        case BackendKind::CPU:    return "CPU";
    }
    return "CPU";
}

// Shared immediate-mode HUD canvas implemented by every backend (Vulkan, GL 4.3, CPU)
class IHudCanvas {
public:
    virtual ~IHudCanvas() = default;
    virtual void beginHudFrame() = 0;
    virtual void pushRect(float x, float y, float w, float h, HudColor col) = 0;
    virtual void pushRectOutline(float x, float y, float w, float h, float thick, HudColor col) = 0;
    virtual void pushText(float x, float y, float scale, HudColor col, std::string_view text) = 0;
    virtual float measureText(float scale, std::string_view text) const = 0;
};

// Unified contract for all 3 simulation + rendering backends
class ISandboxBackend {
public:
    virtual ~ISandboxBackend() = default;

    virtual bool initDevice(const char* title, int width, int height, bool fullscreen,
                            PresentModePref presentMode, bool enableValidation) = 0;
    virtual void shutdown() = 0;

    virtual BackendKind kind() const = 0;
    virtual const char* driverName() const = 0;
    virtual bool validationActive() const = 0;

    virtual SDL_Window* window() const = 0;
    virtual void drawableSize(int& outW, int& outH) const = 0;
    virtual bool setFullscreen(bool fullscreen) = 0;
    virtual PresentModePref setPresentMode(PresentModePref requested) = 0;

    // Simulation lifecycle & stepping
    virtual void setWorldBlueprint(const WorldBlueprint* /*blueprint*/) {}
    virtual bool initSim(uint32_t gridW, uint32_t gridH, uint32_t seed) = 0;
    virtual bool resize(uint32_t gridW, uint32_t gridH, uint32_t seed, const ClimateParams& climate) = 0;
    virtual void regenerate(uint32_t seed, const ClimateParams& climate) = 0;

    virtual void applyBrushPass(const SimUniforms& uniforms) = 0;
    virtual void stepGeoPass(const SimUniforms& uniforms) = 0;
    virtual void stepWeatherPass(const SimUniforms& uniforms) = 0;
    virtual void refreshVisualCache(const SimUniforms& uniforms) = 0;
    virtual void updateSliceSample(const SimUniforms& uniforms) = 0;

    // Telemetry
    virtual void requestCursorTelemetry(float u, float v, float seaLevelOffset) = 0;
    virtual void pollCursorTelemetry() = 0;
    virtual const CursorTelemetry& telemetry() const = 0;
    virtual void requestPlanetVitals() {}
    virtual void pollPlanetVitals() {}
    virtual const PlanetVitals& vitals() const {
        static const PlanetVitals kDefaultVitals{};
        return kDefaultVitals;
    }
    virtual bool consumeDisasterEvent(DisasterEvent& /*outEvent*/) { return false; }

    // Simulation dimensions
    virtual uint32_t gridW() const = 0;
    virtual uint32_t gridH() const = 0;
    virtual uint32_t numPlates() const = 0;

    // Cross-backend binary snapshot I/O
    virtual bool exportSnapshot(WorldSnapshot& outSnap, uint32_t seed, float timeMa, float seasonPhase,
                                const ClimateParams& climate, const SliceState& slice) const = 0;
    virtual bool importSnapshot(const WorldSnapshot& snap, const ClimateParams& climate) = 0;

    // Rendering & HUD
    virtual IHudCanvas& hudCanvas() = 0;
    virtual void renderFrame(const WorldRenderUniforms& worldU,
                             bool drawSlice,
                             const SliceDrawerRect& sliceRect,
                             const SliceRenderUniforms& sliceU) = 0;
    virtual void renderHudOnly() = 0;

    // Fallback metadata populated by the factory
    void setFallbackInfo(bool isFallback, std::string reason) {
        isFallback_ = isFallback;
        fallbackReason_ = std::move(reason);
    }
    bool isFallback() const { return isFallback_; }
    const std::string& fallbackReason() const { return fallbackReason_; }

    // Per-world full weather & cloud simulation toggle (locked once world begins)
    virtual void setFullWeatherEnabled(bool enabled) { fullWeatherEnabled_ = enabled; }
    bool fullWeatherEnabled() const { return fullWeatherEnabled_; }

    // Default grid recommended by this backend when falling back automatically
    uint32_t defaultGridWidth() const { return (kind() == BackendKind::CPU) ? 512u : kDefaultGridWidth; }
    uint32_t defaultGridHeight() const { return (kind() == BackendKind::CPU) ? 256u : kDefaultGridHeight; }

private:
    bool isFallback_ = false;
    bool fullWeatherEnabled_ = true;
    std::string fallbackReason_;
};

} // namespace lithos
