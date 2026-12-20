#pragma once

#include "core/FontAtlas.hpp"
#include "core/ISandboxBackend.hpp"
#include "core/TectonicOffload.hpp"
#include "gpu/GlLoader.hpp"

#include <SDL3/SDL.h>
#include <cstdint>
#include <string>
#include <vector>

namespace lithos {

// Compacted single-live + 4-shared-scratch GL 4.3 texture pool (~132 B/px Full, ~124 B/px Lite)
struct GlTexPool {
    gl::GLuint crust       = 0; // RGBA32F (16 B/px)
    gl::GLuint tectonic    = 0; // RGBA16F ( 8 B/px, NEAREST)
    gl::GLuint mantle      = 0; // RGBA16F ( 8 B/px)
    gl::GLuint atmo        = 0; // RGBA16F ( 8 B/px)
    gl::GLuint climate     = 0; // RGBA16F ( 8 B/px)
    gl::GLuint cloud       = 0; // RGBA8   ( 4 B/px, or 1x1 dummy in Lite mode)
    gl::GLuint flora       = 0; // RGBA16F ( 8 B/px)
    gl::GLuint hazard      = 0; // RGBA16F ( 8 B/px)
    gl::GLuint hydro       = 0; // RGBA16F ( 8 B/px)
    gl::GLuint province    = 0; // RGBA16F ( 8 B/px)
    gl::GLuint ocean       = 0; // RGBA16F ( 8 B/px)
    gl::GLuint normalBiome = 0; // RGBA8   ( 4 B/px)

    gl::GLuint scratch32   = 0; // RGBA32F (16 B/px)
    gl::GLuint scratch16A  = 0; // RGBA16F ( 8 B/px)
    gl::GLuint scratch16B  = 0; // RGBA16F ( 8 B/px)
    gl::GLuint scratch8    = 0; // RGBA8   ( 4 B/px, or 1x1 dummy in Lite mode)
    bool cloudAllocatedFull = false;
};

class GlBackend : public ISandboxBackend, public IHudCanvas {
public:
    GlBackend() = default;
    ~GlBackend() override;

    bool initDevice(const char* title, int width, int height, bool fullscreen,
                    PresentModePref presentMode, bool enableValidation) override;
    void shutdown() override;

    BackendKind kind() const override { return BackendKind::OpenGL; }
    const char* driverName() const override { return driverName_.c_str(); }
    bool validationActive() const override { return false; }

    SDL_Window* window() const override { return window_; }
    void drawableSize(int& outW, int& outH) const override;
    bool setFullscreen(bool fullscreen) override;
    PresentModePref setPresentMode(PresentModePref requested) override;

    void setWorldBlueprint(const WorldBlueprint* blueprint) override;
    void setFullWeatherEnabled(bool enabled) override;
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
    void pollPlanetVitals() override;
    const PlanetVitals& vitals() const override { return vitals_; }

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
    bool tryCreateContext(const char* title, int width, int height, const char* videoDriverHint);
    bool compileAllPrograms();
    gl::GLuint compileStage(gl::GLenum type, const char* src, const char* label);
    gl::GLuint linkCompute(const char* src, const char* label);
    gl::GLuint linkGraphics(const char* vsSrc, const char* fsSrc, const char* label);

    bool createTexPool(uint32_t w, uint32_t h, bool fullWeather, GlTexPool& outPool) const;
    void releaseTexPool(GlTexPool& pool) const;
    void ensureCloudResources();
    bool createSharedBuffers();
    void releaseSharedBuffers();
    bool createSimResources();
    void releaseSimResources();
    gl::GLuint createTex2D(uint32_t w, uint32_t h, gl::GLenum internalFmt, bool wrapRepeat, bool linearFilter = false) const;
    void uploadBlueprintTexture();
    void generatePlatesCpu(uint32_t seed);
    void uploadSimUniforms(const SimUniforms& u) const;
    void computeBarrier(gl::GLbitfield bits = gl::kSHADER_IMAGE_ACCESS_BARRIER_BIT | gl::kTEXTURE_FETCH_BARRIER_BIT) const;

    void downloadTexBytes(gl::GLuint tex, gl::GLenum format, gl::GLenum type, uint32_t bpp,
                          std::vector<uint8_t>& outBytes) const;
    void uploadTexBytes(gl::GLuint tex, gl::GLenum format, gl::GLenum type, uint32_t bpp,
                        const std::vector<uint8_t>& bytes) const;
    void seedProvinceAndOcean(const SimUniforms& u, bool seedProvince, bool seedOcean);
    void drawHudPass(int viewW, int viewH);

    SDL_Window* window_ = nullptr;
    SDL_GLContext glCtx_ = nullptr;
    gl::Functions gl_{};
    std::string driverName_ = "OpenGL 4.3";
    PresentModePref presentMode_ = PresentModePref::VSync;
    int lastVw_ = 0;
    int lastVh_ = 0;

    // Programs
    gl::GLuint progGenesis_ = 0;
    gl::GLuint progBrush_ = 0;
    gl::GLuint progTectonics_ = 0;
    gl::GLuint progPlateHeal_ = 0;
    gl::GLuint progIsostasy_ = 0;
    gl::GLuint progProvinceRift_ = 0;
    gl::GLuint progWeather_ = 0;
    gl::GLuint progErosion_ = 0;
    gl::GLuint progBioHazard_ = 0;
    gl::GLuint progHydro_ = 0;
    gl::GLuint progOcean_ = 0;
    gl::GLuint progVitalsReduce_ = 0;
    gl::GLuint progBiome_ = 0;
    gl::GLuint progSliceSample_ = 0;
    gl::GLuint progCursorSample_ = 0;
    gl::GLuint progWorld_ = 0;
    gl::GLuint progSlice_ = 0;
    gl::GLuint progHud_ = 0;

    // Shared VAOs / UBOs / font
    gl::GLuint emptyVao_ = 0;
    gl::GLuint hudVao_ = 0;
    gl::GLuint hudVbo_ = 0;
    gl::GLuint simUbo_ = 0;
    gl::GLuint worldUbo_ = 0;
    gl::GLuint sliceVertUbo_ = 0;
    gl::GLuint sliceFragUbo_ = 0;
    gl::GLuint hudUbo_ = 0;
    gl::GLuint cursorUbo_ = 0;
    gl::GLuint fontTex_ = 0;

    FontAtlasData fontAtlas_{};
    static constexpr uint32_t kMaxHudVerts = 65536;
    std::vector<HudVertex> hudVerts_;

    // Simulation state
    bool simInitialized_ = false;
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

    GlTexPool tex_{};
    gl::GLuint blueprintTex_ = 0;
    const WorldBlueprint* blueprint_ = nullptr;
    uint32_t uploadedBpVersion_ = 0;

    gl::GLuint plateSsbo_ = 0;
    gl::GLuint sliceSsbo_ = 0;
    gl::GLuint cursorSsbo_[2]{ 0, 0 };
    gl::GLsync cursorFence_[2]{ nullptr, nullptr };
    bool cursorPending_[2]{ false, false };
    float pendingU_[2]{ 0.5f, 0.5f };
    float pendingV_[2]{ 0.5f, 0.5f };
    float pendingSeaLevel_[2]{ 0.0f, 0.0f };
    uint32_t cursorSlot_ = 0;
    CursorTelemetry telemetry_{};

    gl::GLuint vitalsSsbo_[2]{ 0, 0 };
    gl::GLsync vitalsFence_[2]{ nullptr, nullptr };
    bool vitalsPending_[2]{ false, false };
    uint32_t vitalsSlot_ = 0;
    float lastSeaLevelOffset_ = 0.0f;
    PlanetVitals vitals_{};
};

} // namespace lithos
