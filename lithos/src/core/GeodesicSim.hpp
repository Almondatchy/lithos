#pragma once

#include "core/GeodesicMesh.hpp"
#include "core/Types.hpp"

#include <cstdint>
#include <vector>

namespace lithos {

struct GeodesicPlate {
    Vec3d seedDir{ 1, 0, 0 };
    Vec3d omega{ 0, 0, 0 }; // 3D Euler angular velocity (rad/step) — zero polar singularity!
    float density = 3.1f;
    float isContinental = 0.0f;
    float r = 0.5f, g = 0.5f, b = 0.5f;
};

struct GeodesicCellState {
    // Crust & lithology (all in km except oceanAge 0..1)
    float contThick = 0.0f;     // Buoyant granitic continental crust thickness (km, 0..76)
    float oceanThick = 6.5f;    // Dense basaltic oceanic crust thickness (km, 0..12)
    float sediment = 0.2f;      // Erodible sedimentary strata (km, 0..9)
    float bedrock = -4.2f;      // Unloaded solid-earth surface (km)
    float iceDeflect = 0.0f;    // Viscoelastic glacial deflection memory (negative = depressed, km)
    float reboundRate = 0.0f;   // Instantaneous glacial rebound rate (km/Myr, + = uplifting)
    float elev = -4.2f;         // Loaded surface elevation = bedrock + iceDeflect (km)

    // Tectonics & mantle
    uint16_t plateId = 0;
    float stress = 0.0f;
    float upliftSubduct = 0.0f; // + orogeny / ridge, - subduction trench
    float magma = 0.0f;
    float mantleHeat = 0.35f;
    float oceanAge = 0.5f;      // 0 = brand-new rift basalt, 1 = old cold abyssal crust
    float riftIntensity = 0.0f;
    float arcStrength = 0.0f;

    // Trimmed hydro & climate (NO grey ocean mist / redundant cloud deck)
    float tempC = 14.0f;
    float lithoTemp = 0.30f;    // 0..1 deep lithosphere heat (Hadean > 0.52 -> molten crust)
    float steamMoist = 0.50f;   // 0..1.3 atmospheric steam/vapor reservoir during Hadean cooling
    float precip = 0.45f;       // 0..1
    float iceThick = 0.0f;      // 0..1 normalized (1.0 ~= 3.5 km ice sheet)
    float riverFlow = 0.0f;     // 0..2.5
    float wetness = 0.0f;       // 0..1
    float lakeDepth = 0.0f;     // km of ponded inland water (above OR below global sea level!)
    float evaporite = 0.0f;     // 0..1 evaporite salt pan mineral accumulation in dry closed basins
    float lowstandCut = 0.0f;   // cumulative incised valley depth on continental shelves -> drowned estuaries
    uint8_t isOpenOcean = 1;    // 1 if connected to global ocean below seaLevel, 0 if land/closed basin
    uint8_t isHotspotCrust = 0; // 1 if built by mid-ocean mantle plume volcanic island growth
    uint8_t biomeId = 0;        // 0..25 Earth biome
};

struct GeodesicHotspot {
    Vec3d dir{ 1, 0, 0 };
    Vec3d driftAxis{ 0, 1, 0 };
    float driftRate = 0.002f;   // slow rad/Ma hotspot drift
    float radiusRad = 0.085f;   // angular plume radius
    float strength = 1.0f;
};

struct GeodesicMetrics {
    float seaLevelShiftKm = 0.0f; // Glacio-eustatic sea level shift relative to 0
    float effSeaLevelKm = 0.0f;   // manualOffset + seaLevelShiftKm
    float continentFrac = 0.0f;   // Area fraction with contThick >= 12 km
    float landFrac = 0.0f;        // Area fraction with surface > effSeaLevelKm
    float oceanFrac = 0.0f;       // Area fraction connected to open global ocean
    float lakeFrac = 0.0f;        // Area fraction covered by inland lakes (above or below sea level)
    float lakeBelowSeaFrac = 0.0f;// Area fraction covered by lakes BELOW global sea level
    float evaporiteFrac = 0.0f;   // Area fraction with dry endorheic salt pans
    float iceFrac = 0.0f;         // Area fraction covered by continental ice sheets
    float magmaFrac = 0.0f;       // Area fraction with active molten magma (> 0.35)
    float meanTempC = 14.0f;
    float meanPrecip = 0.45f;     // Area-weighted global precipitation (0..1)
    float meanReboundRate = 0.0f; // Mean active glacial rebound rate (km/Myr)
    float maxPeakKm = 0.0f;       // Highest mountain elevation above sea level (km)
    float maxTrenchKm = 0.0f;     // Deepest oceanic trench below sea level (km)
    float activeRiftFrac = 0.0f;  // Area fraction of active rifting / young ocean basalt
    float northPolarRough = 0.0f; // Diagnostic roughness metric near North Pole
    float southPolarRough = 0.0f; // Diagnostic roughness metric near South Pole
    uint32_t plateCount = 0;      // Current active plate count (grows via auto breakaway up to 32)
    uint32_t hotspotIslandCount = 0; // Emergent mid-ocean volcanic island cells above sea level
};

// High-speed, polar-singularity-free planetary tectonics & hydrology simulation
// operating natively on a Goldberg Geodesic Hex-Pentagon mesh.
class GeodesicSim {
public:
    void init(uint32_t frequency, uint32_t seed, bool riftLabMode = false, uint32_t lutW = 512, uint32_t lutH = 256);

    // Deterministic synthetic test scenarios for the headless high-resolution verification suite
    void initCollisionScenario(uint32_t frequency, uint32_t seed = 101);
    void initRiftScenario(uint32_t frequency, uint32_t seed = 202);
    void initLakeBasinScenario(uint32_t frequency, uint32_t seed = 303);

    void step(float dtGeo, const ClimateParams& climate, bool riftLabOnly = false);

    // Fast metrics & telemetry
    const GeodesicMetrics& metrics() const { return metrics_; }
    const GeodesicMesh& mesh() const { return mesh_; }
    const std::vector<GeodesicCellState>& cells() const { return curr_; }
    std::vector<GeodesicCellState>& cellsMut() { return curr_; }
    const std::vector<GeodesicPlate>& plates() const { return plates_; }

    uint32_t cellCount() const { return mesh_.cellCount(); }
    float timeMa() const { return timeMa_; }
    uint32_t stepCount() const { return stepCount_; }

private:
    void rebuildStaticClimateLuts();
    void updateOpenOceanMask(float seaLevel);
    void trySplitPlate(float dtGeo);
    void stepTectonics(float dtGeo, float tectScale);
    void advectTectonicsSubstep(float dtGeo, float dt, float spacing);
    void stepIsostasyAndRebound(float dtGeo, float seaLevel, bool riftLabOnly);
    void stepClimateAndHydro(float dtGeo, const ClimateParams& climate, bool riftLabOnly);
    void stepLakesAndEvaporites(float dtGeo, float seaLevel);
    void computeMetrics(float seaLevel, float autoShift);

    GeodesicMesh mesh_;
    std::vector<GeodesicPlate> plates_;
    std::vector<GeodesicHotspot> hotspots_;
    std::vector<GeodesicCellState> curr_;
    std::vector<GeodesicCellState> next_;

    // Precomputed speed-over-memory per-cell static LUTs (zero trig during stepping!)
    std::vector<float> lutInsolBase_;
    std::vector<float> lutPrevailWindE_;
    std::vector<float> lutPrevailWindN_;
    std::vector<float> lutBeltMoist_;
    std::vector<uint32_t> bfsQueue_;
    std::vector<uint8_t> oceanMask_;
    std::vector<uint16_t> plateVoteScratch_;
    std::vector<float> spillElev_;
    std::vector<uint8_t> spillVis_;

    float timeMa_ = 0.0f;
    uint32_t stepCount_ = 0;
    uint32_t seed_ = 1337;
    float autoSeaLevelShift_ = 0.0f;
    float splitAccumMa_ = 0.0f;
    uint32_t splitCount_ = 0;
    bool enableAutoSplit_ = false;
    GeodesicMetrics metrics_{};
};

} // namespace lithos
