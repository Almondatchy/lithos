#pragma once

#include <cstdint>
#include <array>
#include <string>
#include <string_view>

namespace lithos {

inline constexpr uint32_t kMaxPlates = 32;
inline constexpr uint32_t kSliceSamples = 256;
inline constexpr uint32_t kDefaultGridWidth = 2048;
inline constexpr uint32_t kDefaultGridHeight = 1024;

// ------------------------------------------------------------------------------
// Camera projection mode
// ------------------------------------------------------------------------------
enum class ProjectionMode : uint32_t {
    Flat2D = 0,  // Equirectangular wraparound map
    Globe3D = 1  // Analytic raycasted 3D sphere
};

// ------------------------------------------------------------------------------
// View lenses (0..8)
// ------------------------------------------------------------------------------
enum class ViewLens : uint32_t {
    Relief = 0,      // Shaded topographic relief + biomes + foliage + clouds (default)
    Tectonics = 1,   // Plate IDs, boundaries, fault stress, subduction arcs
    Elevation = 2,   // Bathymetry / hypsometric elevation ramp
    Temperature = 3, // Surface temperature (°C)
    Moisture = 4,    // Precipitation & atmospheric moisture
    Wind = 5,        // Wind speed, direction & surface pressure
    Crust = 6,       // Continental vs oceanic thickness & crust age
    Volcanism = 7,   // Mantle plumes, magma flux & seismic pulses
    Flora = 8        // Dynamic vegetation biomass, moisture health & ash fallout
};

inline constexpr uint32_t kLensCount = 9;

inline constexpr std::string_view lensName(ViewLens lens) {
    switch (lens) {
        case ViewLens::Relief:      return "RELIEF";
        case ViewLens::Tectonics:   return "PLATES";
        case ViewLens::Elevation:   return "ELEV";
        case ViewLens::Temperature: return "TEMP";
        case ViewLens::Moisture:    return "RAIN";
        case ViewLens::Wind:        return "WIND";
        case ViewLens::Crust:       return "CRUST";
        case ViewLens::Volcanism:   return "MAGMA";
        case ViewLens::Flora:       return "FLORA";
    }
    return "RELIEF";
}

// ------------------------------------------------------------------------------
// God-mode brush & disaster trigger tools (0..12)
// ------------------------------------------------------------------------------
enum class BrushTool : uint32_t {
    Inspect = 0,     // Read / pan / orbit (or drag slice endpoints)
    RaiseCrust = 1,  // Thicken continental crust / raise elevation
    LowerTrench = 2, // Carve ocean basin / trench
    SeedCraton = 3,  // Stamp dense stable continental shield
    Hotspot = 4,     // Inject mantle plume & magma flux
    Moisture = 5,    // Spawn humid storm cell / rain
    Heat = 6,        // Thermal anomaly (positive or negative with Shift)
    Ice = 7,         // Paint glacial ice / snowpack
    PlatePush = 8,   // Nudge plate velocity vector
    Eruption = 9,    // Trigger volcanic eruption & downwind ash plume
    Quake = 10,      // Trigger fault rupture & radial seismic shockwave
    Tsunami = 11,    // Inject sea-surface tsunami & coastal surge wave
    Cyclone = 12     // Spawn rotating hurricane / cyclone vortex
};

inline constexpr uint32_t kBrushCount = 13;
inline constexpr uint32_t kTerrainBrushCount = 9; // 0..8

inline constexpr std::string_view brushName(BrushTool tool) {
    switch (tool) {
        case BrushTool::Inspect:     return "SLICE/INSPECT";
        case BrushTool::RaiseCrust:  return "RAISE CRUST";
        case BrushTool::LowerTrench: return "CARVE TRENCH";
        case BrushTool::SeedCraton:  return "CRATON";
        case BrushTool::Hotspot:     return "HOTSPOT";
        case BrushTool::Moisture:    return "STORM/RAIN";
        case BrushTool::Heat:        return "HEAT/COOL";
        case BrushTool::Ice:         return "GLACIER";
        case BrushTool::PlatePush:   return "PLATE PUSH";
        case BrushTool::Eruption:    return "ERUPTION";
        case BrushTool::Quake:       return "QUAKE";
        case BrushTool::Tsunami:     return "TSUNAMI";
        case BrushTool::Cyclone:     return "CYCLONE";
    }
    return "INSPECT";
}

inline constexpr bool isDisasterTool(BrushTool tool) {
    return tool == BrushTool::Eruption || tool == BrushTool::Quake ||
           tool == BrushTool::Tsunami  || tool == BrushTool::Cyclone;
}

// ------------------------------------------------------------------------------
// Timescale regimes
// ------------------------------------------------------------------------------
enum class TimeRegime : uint32_t {
    Weather = 0,    // Days/sec: fast clouds, rain, wind, seasons
    Seasons = 1,    // Years/sec: annual cycles & snowline shifts
    Glacial = 2,    // Millennia/sec: ice ages, erosion, sea level
    Tectonic = 3    // Megayears/sec: drifting plates, orogeny, rifting
};

inline constexpr std::string_view regimeName(TimeRegime r) {
    switch (r) {
        case TimeRegime::Weather:  return "WEATHER (DAYS/S)";
        case TimeRegime::Seasons:  return "CLIMATE (YRS/S)";
        case TimeRegime::Glacial:  return "GLACIAL (KYR/S)";
        case TimeRegime::Tectonic: return "TECTONIC (MYR/S)";
    }
    return "CLIMATE";
}

// ------------------------------------------------------------------------------
// Disaster event alert metadata
// ------------------------------------------------------------------------------
enum class DisasterKind : uint8_t {
    Eruption = 0,
    Quake = 1,
    Tsunami = 2,
    Cyclone = 3
};

struct DisasterEvent {
    DisasterKind kind = DisasterKind::Quake;
    float u = 0.5f;
    float v = 0.5f;
    float magnitude = 0.0f;
    float ageSec = 0.0f;
    std::string label;
};

// ------------------------------------------------------------------------------
// Global sandbox parameters (CPU side)
// ------------------------------------------------------------------------------
struct ClimateParams {
    float axialTiltDeg = 23.44f;   // 0..45 deg
    float solarLuminosity = 1.00f; // 0.70..1.35
    float greenhouseCO2 = 1.00f;   // 0.30..3.00 (1.0 = ~280-400 ppm baseline)
    float seaLevelOffset = 0.00f;  // -1.5..+1.5 (in km normalized units)
    float erosionRate = 1.00f;     // 0.0..3.0
    float tectonicScale = 1.00f;   // 0.0..3.0
    bool autoDisasters = true;     // Autonomous natural eruptions, quakes, tsunamis, cyclones
};

struct LayerToggles {
    bool clouds = true;
    bool windArrows = false;
    bool plateBoundaries = true;
    bool gridLines = false;
    bool sliceOpen = true;
    bool climatePanelOpen = false;
    bool globeView = false;
};

struct SliceState {
    bool active = true;
    float startU = 0.22f;
    float startV = 0.42f;
    float endU = 0.62f;
    float endV = 0.56f;
    int draggingEndpoint = -1; // -1 none, 0 start, 1 end, 2 whole bar
    float dragAnchorU = 0.0f;
    float dragAnchorV = 0.0f;
};

// ------------------------------------------------------------------------------
// GPU-aligned structs (std430 / std140)
// ------------------------------------------------------------------------------

// Plate metadata SSBO element (48 bytes -> 3 x vec4)
struct alignas(16) GpuPlate {
    float seedU = 0.0f;
    float seedV = 0.0f;
    float velU = 0.0f;         // drift velocity in UV units / Myr
    float velV = 0.0f;

    float density = 3.0f;      // 2.7 continental .. 3.3 oceanic
    float continentalBias = 0.5f;
    float mantleDrag = 1.0f;
    float avgStress = 0.0f;

    float colorR = 0.5f;
    float colorG = 0.5f;
    float colorB = 0.5f;
    float isContinental = 0.0f; // 1.0 mostly continental, 0.0 oceanic
};
static_assert(sizeof(GpuPlate) == 48, "GpuPlate must match GLSL std430 layout (48 bytes)");

// Cross-section sampled column SSBO element (64 bytes -> 4 x vec4)
struct alignas(16) GpuSliceColumn {
    float continentalThick = 0.0f; // km
    float oceanicThick = 0.0f;     // km
    float sedimentDepth = 0.0f;    // km
    float elevation = 0.0f;        // km above/below sea level

    float plateId = 0.0f;
    float stress = 0.0f;
    float upliftSubduct = 0.0f;    // >0 uplift, <0 subduction
    float magmaFlux = 0.0f;

    float mantleHeat = 0.0f;
    float lithoTemp = 0.0f;
    float crustAge = 0.0f;         // 0..250 Myr
    float seismic = 0.0f;

    float surfaceTemp = 0.0f;      // °C
    float precip = 0.0f;           // 0..1
    float iceThick = 0.0f;         // 0..1
    float cloudDensity = 0.0f;     // 0..1
};
static_assert(sizeof(GpuSliceColumn) == 64, "GpuSliceColumn must match GLSL std430 layout (64 bytes)");

// Compute simulation uniform block (Set 2, binding 0) — 128 bytes (8 x vec4)
struct alignas(16) SimUniforms {
    uint32_t gridW = kDefaultGridWidth;
    uint32_t gridH = kDefaultGridHeight;
    uint32_t numPlates = 14;
    uint32_t seed = 42;

    float dtGeo = 0.0f;            // Myr step
    float dtWeather = 0.0f;        // Normalized atmospheric step
    float timeMa = 0.0f;           // Elapsed geologic time (Myr)
    float seasonPhase = 0.0f;      // 0..2*pi annual phase

    float axialTiltRad = 0.409f;
    float solarLuminosity = 1.0f;
    float greenhouseCO2 = 1.0f;
    float seaLevelOffset = 0.0f;

    float erosionRate = 1.0f;
    float tectonicScale = 1.0f;
    float simTimeSec = 0.0f;
    uint32_t frameIndex = 0;

    // Brush / disaster trigger state
    float brushU = 0.5f;
    float brushV = 0.5f;
    float brushRadius = 0.04f;
    float brushStrength = 0.5f;

    uint32_t brushTool = 0;
    uint32_t brushActive = 0;
    float brushDeltaU = 0.0f;
    float brushDeltaV = 0.0f;

    // Slice line for slice_sample.comp
    float sliceStartU = 0.22f;
    float sliceStartV = 0.42f;
    float sliceEndU = 0.62f;
    float sliceEndV = 0.56f;

    float shiftHeld = 0.0f;
    float autoDisasters = 1.0f;    // 1.0 enabled, 0.0 disabled
    float disasterSeed = 0.0f;     // frame-varying hash perturbation
    float isGlobe = 0.0f;          // 1.0 globe mode active
};
static_assert(sizeof(SimUniforms) == 128, "SimUniforms must be 128 bytes for std140 alignment");

// World fragment shader uniform block (Set 3, binding 0) — 192 bytes (12 x vec4)
struct alignas(16) WorldRenderUniforms {
    float camCenterU = 0.5f;
    float camCenterV = 0.5f;
    float camZoom = 1.0f;
    float viewportAspect = 16.0f / 9.0f;

    float interpGeoAlpha = 1.0f;
    float interpWeatherAlpha = 1.0f;
    float seaLevelOffset = 0.0f;
    float timeSec = 0.0f;

    float sunDirX = 0.62f;
    float sunDirY = -0.45f;
    float sunDirZ = 0.64f;
    float gridW = float(kDefaultGridWidth);

    float gridH = float(kDefaultGridHeight);
    float showClouds = 1.0f;
    float showWindArrows = 0.0f;
    float showBoundaries = 1.0f;

    float showGrid = 0.0f;
    float sliceActive = 1.0f;
    float sliceStartU = 0.22f;
    float sliceStartV = 0.42f;

    float sliceEndU = 0.62f;
    float sliceEndV = 0.56f;
    float brushU = 0.5f;
    float brushV = 0.5f;

    float brushRadius = 0.04f;
    float brushVisible = 0.0f;
    float brushActive = 0.0f;
    float isGlobe = 0.0f;

    // Cross-faded diagnostic lens weights (sum normalized in shader)
    std::array<float, 4> lensW0{1.0f, 0.0f, 0.0f, 0.0f}; // Relief, Tectonics, Elevation, Temp
    std::array<float, 4> lensW1{0.0f, 0.0f, 0.0f, 0.0f}; // Moisture, Wind, Crust, Volcanism
    std::array<float, 4> lensW2{0.0f, 0.0f, 0.0f, 0.0f}; // x=Flora, y=globeDist, z=pad, w=pad

    // Orthonormal 3D globe camera basis (planet-space unit vectors)
    std::array<float, 4> globeRight{1.0f, 0.0f, 0.0f, 0.0f};
    std::array<float, 4> globeUp{0.0f, 1.0f, 0.0f, 0.0f};
    std::array<float, 4> globeFwd{0.0f, 0.0f, 1.0f, 0.0f};
};
static_assert(sizeof(WorldRenderUniforms) == 208, "WorldRenderUniforms must match GLSL std140 (208 bytes)");

// Cross-section slice fragment uniform block (Set 3, binding 0) — 48 bytes
struct alignas(16) SliceRenderUniforms {
    float rectX = 0.0f;
    float rectY = 0.0f;
    float rectW = 1.0f;
    float rectH = 1.0f;

    float seaLevelOffset = 0.0f;
    float timeSec = 0.0f;
    float sliceLengthKm = 8000.0f;
    float interpGeoAlpha = 1.0f;

    float viewportW = 1280.0f;
    float viewportH = 720.0f;
    float numSamples = float(kSliceSamples);
    float pad0 = 0.0f;
};
static_assert(sizeof(SliceRenderUniforms) == 48, "SliceRenderUniforms must be 48 bytes");

// HUD vertex (screen-space pixels + UV + RGBA)
struct HudVertex {
    float x = 0.0f;
    float y = 0.0f;
    float u = 0.0f;
    float v = 0.0f;
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};
static_assert(sizeof(HudVertex) == 32, "HudVertex must be 32 bytes");

struct alignas(16) HudUniforms {
    float viewportW = 1280.0f;
    float viewportH = 720.0f;
    float pad0 = 0.0f;
    float pad1 = 0.0f;
};
static_assert(sizeof(HudUniforms) == 16, "HudUniforms must be 16 bytes");

// Readback telemetry under cursor
struct CursorTelemetry {
    bool valid = false;
    float u = 0.5f;
    float v = 0.5f;
    float elevationKm = 0.0f;
    float continentalKm = 0.0f;
    float oceanicKm = 0.0f;
    float sedimentKm = 0.0f;
    uint32_t plateId = 0;
    float stress = 0.0f;
    float magmaFlux = 0.0f;
    float tempC = 15.0f;
    float precip = 0.0f;
    float windSpeed = 0.0f;
    float iceThick = 0.0f;
    float cloud = 0.0f;
    uint32_t biomeId = 0;
    float flora = 0.0f;
    float ash = 0.0f;
    float waveHeight = 0.0f;
    float seismic = 0.0f;
    float cyclone = 0.0f;
};

inline constexpr std::string_view biomeName(uint32_t id) {
    switch (id) {
        case 0: return "DEEP OCEAN";
        case 1: return "SHELF SEA";
        case 2: return "POLAR ICE";
        case 3: return "TUNDRA";
        case 4: return "BOREAL FOREST";
        case 5: return "TEMP FOREST";
        case 6: return "RAINFOREST";
        case 7: return "GRASSLAND";
        case 8: return "SAVANNA";
        case 9: return "DESERT";
        case 10: return "ALPINE";
        case 11: return "SNOW PEAK";
        default: return "UNKNOWN";
    }
}

struct AppConfig {
    uint32_t gridWidth = kDefaultGridWidth;
    uint32_t gridHeight = kDefaultGridHeight;
    uint32_t seed = 1337;
    bool enableValidation = false;
    bool fullscreen = false;
    int windowWidth = 1440;
    int windowHeight = 860;
    const char* snapshotPath = "lithos_world.bin";
};

} // namespace lithos
