#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace lithos {

inline constexpr uint32_t kMaxPlates = 32;
inline constexpr uint32_t kSliceSamples = 256;
inline constexpr uint32_t kDefaultGridWidth = 2048;
inline constexpr uint32_t kDefaultGridHeight = 1024;
inline constexpr uint32_t kBiomeCount = 26;

// ------------------------------------------------------------------------------
// Camera projection mode
// ------------------------------------------------------------------------------
enum class ProjectionMode : uint32_t {
    Flat2D = 0,  // Equirectangular wraparound map
    Globe3D = 1  // Analytic raycasted 3D sphere
};

// ------------------------------------------------------------------------------
// Interpolation & Anti-Aliasing quality mode
// ------------------------------------------------------------------------------
enum class InterpMode : uint32_t {
    Off = 0,       // Raw nearest-neighbor texels
    Bilinear = 1,  // Smooth bilinear filtering & soft coastline blend
    BicubicAA = 2  // Catmull-Rom bicubic upsampling + fwidth analytic line/edge AA
};

inline constexpr uint32_t kInterpModeCount = 3;

inline constexpr std::string_view interpModeName(InterpMode m) {
    switch (m) {
        case InterpMode::Off:       return "RAW";
        case InterpMode::Bilinear:  return "BILIN";
        case InterpMode::BicubicAA: return "AA+BC";
    }
    return "AA+BC";
}

// ------------------------------------------------------------------------------
// Built-in Earth Era Presets (5 paleogeographic eras)
// ------------------------------------------------------------------------------
enum class EarthEra : uint32_t {
    Cryogenian = 0,    // 700 Ma Snowball Earth
    Pangaea = 1,       // 250 Ma Supercontinent
    Cretaceous = 2,    // 100 Ma Greenhouse Hothouse
    LastGlacialMax = 3,// 20 ka Ice Age
    Modern = 4         // 0 Ma Present Day
};

inline constexpr uint32_t kEarthEraCount = 5;

inline constexpr std::string_view earthEraName(EarthEra era) {
    switch (era) {
        case EarthEra::Cryogenian:     return "SNOWBALL EARTH";
        case EarthEra::Pangaea:        return "PANGAEA";
        case EarthEra::Cretaceous:     return "CRETACEOUS";
        case EarthEra::LastGlacialMax: return "GLACIAL MAX";
        case EarthEra::Modern:         return "MODERN EARTH";
    }
    return "MODERN EARTH";
}

inline constexpr std::string_view earthEraShortName(EarthEra era) {
    switch (era) {
        case EarthEra::Cryogenian:     return "700MA SNOW";
        case EarthEra::Pangaea:        return "250MA PANG";
        case EarthEra::Cretaceous:     return "100MA CRET";
        case EarthEra::LastGlacialMax: return "20KA LGM";
        case EarthEra::Modern:         return "0MA MODERN";
    }
    return "0MA MODERN";
}

inline constexpr std::string_view earthEraSummary(EarthEra era) {
    switch (era) {
        case EarthEra::Cryogenian:     return "700 Ma  |  Rodinia breakup, low sun (0.94x), deep global sea & land glaciation";
        case EarthEra::Pangaea:        return "250 Ma  |  Unified supercontinent around Tethys Sea, arid interior, monsoons";
        case EarthEra::Cretaceous:     return "100 Ma  |  High sea level, inland seaways, 2.4x CO2, ice-free polar forests";
        case EarthEra::LastGlacialMax: return "20 ka   |  Lowered seas (-0.35), Laurentide & Fennoscandian ice sheets";
        case EarthEra::Modern:         return "0 Ma    |  Present continents, Himalayas/Andes/Alps, reefs, rivers & monsoons";
    }
    return "";
}

// ------------------------------------------------------------------------------
// View lenses (0..9)
// ------------------------------------------------------------------------------
enum class ViewLens : uint32_t {
    Relief = 0,        // Shaded topographic relief + 26 biomes + rivers + clouds
    Tectonics = 1,     // Plate IDs, boundaries, fault stress, subduction arcs, rifts
    Elevation = 2,     // Bathymetry / hypsometric elevation ramp
    Temperature = 3,   // Surface temperature (°C)
    Moisture = 4,      // Precipitation rate, snow phase & river flow
    Wind = 5,          // Wind speed, direction & surface pressure
    Crust = 6,         // Continental vs oceanic thickness, LIP flood basalt & crust age
    Volcanism = 7,     // Mantle plumes, volcanic arcs, rift zones & LIP traps
    Flora = 8,         // Dynamic vegetation biomass, moisture health & ash fallout
    OceanCurrents = 9  // Surface ocean gyre currents, thermal SST anomalies & upwelling
};

inline constexpr uint32_t kLensCount = 10;

inline constexpr std::string_view lensName(ViewLens lens) {
    switch (lens) {
        case ViewLens::Relief:        return "RELIEF";
        case ViewLens::Tectonics:     return "PLATES";
        case ViewLens::Elevation:     return "ELEV";
        case ViewLens::Temperature:   return "TEMP";
        case ViewLens::Moisture:      return "RAIN";
        case ViewLens::Wind:          return "WIND";
        case ViewLens::Crust:         return "CRUST";
        case ViewLens::Volcanism:     return "MAGMA";
        case ViewLens::Flora:         return "FLORA";
        case ViewLens::OceanCurrents: return "CURR";
    }
    return "RELIEF";
}

// ------------------------------------------------------------------------------
// God-mode brush, shaping, province & disaster trigger tools (0..19)
// ------------------------------------------------------------------------------
enum class BrushTool : uint32_t {
    Inspect = 0,        // Read / pan / orbit (or drag slice endpoints)
    RaiseCrust = 1,     // Thicken continental crust / raise elevation
    LowerTrench = 2,    // Carve ocean basin / trench
    SeedCraton = 3,     // Stamp dense stable continental shield
    Hotspot = 4,        // Inject mantle plume & magma flux
    Moisture = 5,       // Spawn humid storm cell / rain
    Heat = 6,           // Thermal anomaly (positive or negative with Shift)
    Ice = 7,            // Paint glacial ice / snowpack
    PlatePush = 8,      // Nudge plate velocity vector
    Eruption = 9,       // Trigger volcanic eruption & downwind ash plume
    Quake = 10,         // Trigger fault rupture & radial seismic shockwave
    Tsunami = 11,       // Inject sea-surface tsunami & coastal surge wave
    Cyclone = 12,       // Spawn rotating hurricane / cyclone vortex
    Mountain = 13,      // Sculpt ridged orogenic mountain range + alpine snowline
    Rainforest = 14,    // Grow dense lush tropical/temperate rainforest + wet soil
    BiomePainter = 15,  // Paint any of the 26 Earth biomes with climate support
    VolcanicArc = 16,   // Establish sustained volcanic arc region / caldera belt
    RiftZone = 17,      // Split continent via active rift valley -> proto-ocean birth
    IgneousProvince = 18,// Emplace Large Igneous Province (flood basalt trap plateau)
    SunkenCrust = 19    // Sculpt submerged granite shelves & sunken continental plateaus
};

inline constexpr uint32_t kBrushCount = 20;

inline constexpr uint32_t packBrushTool(BrushTool tool, uint32_t paintBiomeId) {
    return (uint32_t(tool) & 0xFFu) | ((paintBiomeId & 0xFFu) << 8u);
}

inline constexpr BrushTool unpackBrushTool(uint32_t packed) {
    return BrushTool(packed & 0xFFu);
}

inline constexpr uint32_t unpackPaintBiome(uint32_t packed) {
    uint32_t id = (packed >> 8u) & 0xFFu;
    return (id < kBiomeCount) ? id : 13u;
}

inline constexpr std::string_view brushName(BrushTool tool) {
    switch (tool) {
        case BrushTool::Inspect:         return "SLICE/INSPECT";
        case BrushTool::RaiseCrust:      return "RAISE CRUST";
        case BrushTool::LowerTrench:     return "CARVE TRENCH";
        case BrushTool::SeedCraton:      return "CRATON";
        case BrushTool::Hotspot:         return "HOTSPOT";
        case BrushTool::Moisture:        return "STORM/RAIN";
        case BrushTool::Heat:            return "HEAT/COOL";
        case BrushTool::Ice:             return "GLACIER";
        case BrushTool::PlatePush:       return "PLATE PUSH";
        case BrushTool::Eruption:        return "ERUPTION";
        case BrushTool::Quake:           return "QUAKE";
        case BrushTool::Tsunami:         return "TSUNAMI";
        case BrushTool::Cyclone:         return "CYCLONE";
        case BrushTool::Mountain:        return "MOUNTAIN";
        case BrushTool::Rainforest:      return "RAINFOREST";
        case BrushTool::BiomePainter:    return "BIOME PAINT";
        case BrushTool::VolcanicArc:     return "VOLC ARC";
        case BrushTool::RiftZone:        return "RIFT ZONE";
        case BrushTool::IgneousProvince: return "IGNEOUS LIP";
        case BrushTool::SunkenCrust:     return "SUNKEN CRUST";
    }
    return "INSPECT";
}

inline constexpr bool isDisasterTool(BrushTool tool) {
    return tool == BrushTool::Eruption || tool == BrushTool::Quake ||
           tool == BrushTool::Tsunami  || tool == BrushTool::Cyclone;
}

// ------------------------------------------------------------------------------
// Full 26 Earth Biomes LUT (WWF Terrestrial, Freshwater/Wetland & Marine MHTs)
// ------------------------------------------------------------------------------
struct BiomeSpec {
    uint32_t id;
    const char* name;
    const char* shortName;
    float r, g, b;         // Base Relief albedo
    float canopy;          // Typical foliage canopy density 0..1
    float targetElevKm;    // Preferred elevation for Biome Painter
    float targetTempC;     // Preferred surface temperature (°C)
    float targetMoist;     // Preferred precip/moisture 0..1
    float targetIce;       // Preferred ice thickness 0..1
    float targetWet;       // Preferred soil wetness / river flow 0..1
    bool isAquatic;        // True for oceans/lakes/reefs
};

inline constexpr std::array<BiomeSpec, kBiomeCount> kBiomeSpecs{{
    // Marine & Coastal (0..4)
    {  0, "ABYSSAL OCEAN",       "ABYSSAL",    0.028f, 0.095f, 0.215f, 0.00f, -4.5f,  4.0f, 0.50f, 0.00f, 0.00f, true  },
    {  1, "OCEAN TRENCH",        "TRENCH",     0.014f, 0.045f, 0.125f, 0.00f, -7.8f,  2.0f, 0.50f, 0.00f, 0.00f, true  },
    {  2, "CONTINENTAL SHELF",   "SHELF SEA",  0.075f, 0.285f, 0.445f, 0.00f, -0.35f,14.0f, 0.60f, 0.00f, 0.00f, true  },
    {  3, "TROPICAL CORAL REEF", "CORAL REEF", 0.095f, 0.560f, 0.620f, 0.05f, -0.14f,27.0f, 0.72f, 0.00f, 0.00f, true  },
    {  4, "POLAR PACK SEA",      "POLAR SEA",  0.340f, 0.485f, 0.595f, 0.00f, -1.2f, -9.0f, 0.30f, 0.68f, 0.00f, true  },
    // Ice, Alpine & Desert (5..6, 23..25) — ordered cleanly 0..25
    {  5, "POLAR ICE SHEET",     "ICE SHEET",  0.865f, 0.905f, 0.945f, 0.00f,  1.2f,-22.0f, 0.18f, 0.96f, 0.02f, false },
    {  6, "ARCTIC TUNDRA",       "TUNDRA",     0.445f, 0.470f, 0.350f, 0.18f,  0.4f, -3.5f, 0.34f, 0.20f, 0.28f, false },
    {  7, "BOREAL TAIGA",        "TAIGA",      0.165f, 0.295f, 0.205f, 0.64f,  0.5f,  2.5f, 0.52f, 0.05f, 0.42f, false },
    {  8, "TEMP CONIFER FOREST", "CONIFER",    0.145f, 0.335f, 0.190f, 0.74f,  0.8f,  9.5f, 0.62f, 0.00f, 0.50f, false },
    {  9, "TEMP BROADLEAF",      "BROADLEAF",  0.220f, 0.425f, 0.195f, 0.80f,  0.35f,13.5f, 0.66f, 0.00f, 0.56f, false },
    { 10, "TEMP RAINFOREST",     "TEMP RAINF", 0.085f, 0.365f, 0.175f, 0.94f,  0.40f,12.5f, 0.92f, 0.00f, 0.82f, false },
    { 11, "MEDITERRANEAN SCRUB", "MED SCRUB",  0.480f, 0.455f, 0.265f, 0.38f,  0.30f,18.5f, 0.34f, 0.00f, 0.22f, false },
    { 12, "SUBTROP DRY FOREST",  "DRY FOREST", 0.340f, 0.420f, 0.195f, 0.58f,  0.35f,23.5f, 0.44f, 0.00f, 0.32f, false },
    { 13, "TROPICAL RAINFOREST", "RAINFOREST", 0.065f, 0.315f, 0.115f, 0.99f,  0.25f,27.0f, 0.95f, 0.00f, 0.88f, false },
    { 14, "MONSOON FOREST",      "MONSOON",    0.130f, 0.395f, 0.135f, 0.86f,  0.30f,26.0f, 0.78f, 0.00f, 0.70f, false },
    { 15, "TROPICAL SAVANNA",    "SAVANNA",    0.585f, 0.530f, 0.235f, 0.34f,  0.35f,26.5f, 0.36f, 0.00f, 0.26f, false },
    { 16, "TEMP GRASSLAND",      "STEPPE",     0.470f, 0.520f, 0.250f, 0.32f,  0.45f,12.5f, 0.32f, 0.00f, 0.26f, false },
    { 17, "MONTANE GRASSLAND",   "PARAMO",     0.415f, 0.460f, 0.285f, 0.28f,  2.6f,  4.0f, 0.56f, 0.04f, 0.44f, false },
    { 18, "FLOODED WETLAND",     "WETLAND",    0.195f, 0.385f, 0.275f, 0.66f,  0.09f,19.0f, 0.86f, 0.00f, 0.92f, false },
    { 19, "MANGROVE COAST",      "MANGROVE",   0.135f, 0.350f, 0.235f, 0.78f,  0.05f,26.5f, 0.86f, 0.00f, 0.90f, false },
    { 20, "RIVER DELTA",         "DELTA",      0.245f, 0.450f, 0.330f, 0.60f,  0.07f,19.5f, 0.80f, 0.00f, 0.96f, false },
    { 21, "INLAND LAKE",         "LAKE",       0.105f, 0.385f, 0.575f, 0.00f,  0.18f,13.0f, 0.72f, 0.00f, 1.00f, true  },
    { 22, "SEMI-ARID SHRUBLAND", "SHRUBLAND",  0.630f, 0.515f, 0.330f, 0.14f,  0.65f,22.0f, 0.19f, 0.00f, 0.12f, false },
    { 23, "HOT SAND DESERT",     "SAND DESERT",0.780f, 0.655f, 0.435f, 0.02f,  0.45f,31.0f, 0.05f, 0.00f, 0.02f, false },
    { 24, "COLD ROCK ALPINE",    "ALPINE ROCK",0.495f, 0.475f, 0.455f, 0.05f,  3.8f, -1.5f, 0.26f, 0.14f, 0.18f, false },
    { 25, "GLACIAL SNOW PEAK",   "SNOW PEAK",  0.905f, 0.930f, 0.965f, 0.00f,  5.6f,-14.0f, 0.38f, 0.88f, 0.06f, false }
}};

inline constexpr std::string_view biomeName(uint32_t id) {
    return (id < kBiomeCount) ? std::string_view(kBiomeSpecs[id].name) : std::string_view("UNKNOWN");
}

inline constexpr std::string_view biomeShortName(uint32_t id) {
    return (id < kBiomeCount) ? std::string_view(kBiomeSpecs[id].shortName) : std::string_view("UNKNOWN");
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
    float greenhouseCO2 = 1.00f;   // 0.25..6.00 (1.0 = ~280 ppm baseline)
    float seaLevelOffset = 0.00f;  // -1.5..+1.5 (in km normalized units)
    float erosionRate = 1.00f;     // 0.0..3.0
    float tectonicScale = 1.00f;   // 0.0..3.0
    bool autoDisasters = true;     // Autonomous natural eruptions, quakes, tsunamis, cyclones
    bool autoCO2 = true;           // Coupled volcanic/LIP CO2 degassing vs silicate weathering
    bool fullWeatherEnabled = true; // Locked per-world: GCM-lite cells + 3-layer clouds (new worlds only)
};

struct LayerToggles {
    bool clouds = false;
    bool windArrows = false;
    bool plateBoundaries = true;
    bool gridLines = false;
    bool sliceOpen = false;
    bool climatePanelOpen = false;
    bool globeView = false;
    bool showRivers = true;
    bool showCurrents = false;
    bool vitalsOpen = false;
    bool riftLabMode = false;
};

struct SliceState {
    bool active = false;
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

struct alignas(16) GpuPlate {
    float seedU = 0.0f;
    float seedV = 0.0f;
    float velU = 0.0f;
    float velV = 0.0f;

    float density = 3.0f;
    float continentalBias = 0.5f;
    float mantleDrag = 1.0f;
    float avgStress = 0.0f;

    float colorR = 0.5f;
    float colorG = 0.5f;
    float colorB = 0.5f;
    float isContinental = 0.0f;
};
static_assert(sizeof(GpuPlate) == 48, "GpuPlate must match GLSL std430 layout (48 bytes)");

struct alignas(16) GpuSliceColumn {
    float continentalThick = 0.0f;
    float oceanicThick = 0.0f;
    float sedimentDepth = 0.0f;
    float elevation = 0.0f;

    float plateId = 0.0f;
    float stress = 0.0f;
    float upliftSubduct = 0.0f;
    float magmaFlux = 0.0f;

    float mantleHeat = 0.0f;
    float lithoTemp = 0.0f;
    float crustAge = 0.0f;
    float seismic = 0.0f;

    float surfaceTemp = 0.0f;
    float precip = 0.0f;
    float iceThick = 0.0f;
    float cloudDensity = 0.0f;
};
static_assert(sizeof(GpuSliceColumn) == 64, "GpuSliceColumn must match GLSL std430 layout (64 bytes)");

// Compute simulation uniform block (128 bytes = 8 x vec4)
struct alignas(16) SimUniforms {
    uint32_t gridW = kDefaultGridWidth;
    uint32_t gridH = kDefaultGridHeight;
    uint32_t numPlates = 14;
    uint32_t seed = 42;

    float dtGeo = 0.0f;
    float dtWeather = 0.0f;
    float timeMa = 0.0f;
    float seasonPhase = 0.0f;

    float axialTiltRad = 0.409f;
    float solarLuminosity = 1.0f;
    float greenhouseCO2 = 1.0f;
    float seaLevelOffset = 0.0f;

    float erosionRate = 1.0f;
    float tectonicScale = 1.0f;
    float simTimeSec = 0.0f;
    uint32_t frameIndex = 0;

    float brushU = 0.5f;
    float brushV = 0.5f;
    float brushRadius = 0.04f;
    float brushStrength = 0.5f;

    uint32_t brushTool = 0;        // low byte: BrushTool (0..15), byte 1: paintBiomeId (0..25)
    uint32_t brushActive = 0;
    float brushDeltaU = 0.0f;
    float brushDeltaV = 0.0f;

    float sliceStartU = 0.22f;
    float sliceStartV = 0.42f;
    float sliceEndU = 0.62f;
    float sliceEndV = 0.56f;

    float shiftHeld = 0.0f;
    float autoDisasters = 1.0f;
    float disasterSeed = 0.0f;
    float isGlobe = 0.0f;
};
static_assert(sizeof(SimUniforms) == 128, "SimUniforms must be 128 bytes for std140 alignment");

// World fragment shader uniform block (208 bytes = 13 x vec4)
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

    std::array<float, 4> lensW0{1.0f, 0.0f, 0.0f, 0.0f}; // Relief, Tectonics, Elevation, Temp
    std::array<float, 4> lensW1{0.0f, 0.0f, 0.0f, 0.0f}; // Moisture, Wind, Crust, Volcanism
    std::array<float, 4> lensW2{0.0f, 0.0f, 2.0f, 1.0f}; // x=Flora, y=globeDist, z=interpMode(0..2), w=showRivers

    std::array<float, 4> globeRight{1.0f, 0.0f, 0.0f, 0.0f}; // w = OceanCurrents lens weight
    std::array<float, 4> globeUp{0.0f, 1.0f, 0.0f, 0.0f};    // w = showCurrents toggle
    std::array<float, 4> globeFwd{0.0f, 0.0f, 1.0f, 0.0f};   // w = reserved
};
static_assert(sizeof(WorldRenderUniforms) == 208, "WorldRenderUniforms must match GLSL std140 (208 bytes)");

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
    float riverFlow = 0.0f;
    float precipRate = 0.0f;
    float wetness = 0.0f;
    float snowPhase = 0.0f;

    float volcanicArc = 0.0f;
    float riftIntensity = 0.0f;
    float lipBasaltKm = 0.0f;
    float oceanCurrSpeed = 0.0f;
    float sstAnomaly = 0.0f;
    float upwelling = 0.0f;
    float lakeDepthKm = 0.0f;
    float evaporite = 0.0f;
    float reboundRate = 0.0f;
};

struct PlanetVitals {
    bool valid = false;
    float meanTempC = 14.8f;
    float globalAlbedo = 0.30f;
    float landFraction = 0.29f;
    float seaIceFraction = 0.04f;
    float landIceFraction = 0.04f;
    float floraFraction = 0.40f;
    float volcanicFlux = 0.14f;
    float lipBasaltFrac = 0.02f;
    float co2OutgasRate = 0.0f;
    float silicateWeathering = 0.0f;
    float lakeFraction = 0.0f;
    float seaLevelShiftKm = 0.0f;
    float reboundRate = 0.0f;
};

struct PlanetHistorySample {
    float timeMa = 0.0f;
    float meanTempC = 14.8f;
    float co2Ratio = 1.0f;
    float seaLevelKm = 0.0f;
    float landPct = 29.0f;
    float icePct = 8.0f;
    float floraPct = 40.0f;
    float magmaFlux = 0.14f;
};

inline constexpr size_t kPlanetHistoryCapacity = 180;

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
