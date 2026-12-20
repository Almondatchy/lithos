#include "core/GeodesicMesh.hpp"
#include "core/GeodesicSim.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>

using namespace lithos;

int main() {
    std::printf("=== Lithos Geodesic Hex-Pentagon High-Res Logic Verification ===\n");

    // Test 1: Goldberg Hex-Pentagon Topology Invariants (exactly 12 pentagons!)
    {
        GeodesicMesh m;
        m.build(32, 512, 256);
        assert(m.cellCount() == 10u * 32u * 32u + 2u);
        assert(m.pentagonCount() == 12u);
        assert(m.hexagonCount() == m.cellCount() - 12u);
        float areaSum = 0.0f;
        for (uint32_t i = 0; i < m.cellCount(); ++i) {
            areaSum += m.area(i);
            uint8_t c = m.neighborCount(i);
            assert(c == 5u || c == 6u);
        }
        assert(std::fabs(areaSum - 1.0f) < 1e-3f);
        std::printf("[PASS] Goldberg f=32 topology: %u cells (12 pentagons, %u hexagons), areaSum=%.5f\n",
                    m.cellCount(), m.hexagonCount(), areaSum);
    }

    // Test 2: High-Res Random World Stability (NO continental collapse & North/South polar symmetry!)
    {
        GeodesicSim sim;
        sim.init(40, 2026, false, 512, 256); // 16,002 geodesic cells
        const float initCont = sim.metrics().continentFrac;
        std::printf("  Initial f=40 (%u cells): cont=%.3f land=%.3f ocean=%.3f lake=%.3f\n",
                    sim.cellCount(), initCont, sim.metrics().landFrac,
                    sim.metrics().oceanFrac, sim.metrics().lakeFrac);

        ClimateParams cp{};
        cp.tectonicScale = 1.0f;
        cp.erosionRate = 1.0f;
        for (int s = 0; s < 120; ++s) {
            sim.step(0.18f, cp, false);
        }
        const auto& m = sim.metrics();
        std::printf("  After 120 steps (%.1f Ma): cont=%.3f land=%.3f ocean=%.3f lake=%.3f subSeaLake=%.3f evap=%.3f ice=%.3f peak=%.2fkm seaShift=%+.3fkm N=%.3f S=%.3f\n",
                    sim.timeMa(), m.continentFrac, m.landFrac, m.oceanFrac,
                    m.lakeFrac, m.lakeBelowSeaFrac, m.evaporiteFrac, m.iceFrac,
                    m.maxPeakKm, m.seaLevelShiftKm, m.northPolarRough, m.southPolarRough);

        // Continental crust must NEVER collapse!
        assert(m.continentFrac >= initCont * 0.72f);
        // Southern pole roughness must stay comparable to North Pole (no chaotic South Pole stripes!)
        assert(m.southPolarRough < m.northPolarRough * 3.0f + 0.65f);
        std::printf("[PASS] Continental preservation & North/South polar symmetry verified!\n");
    }

    // Test 3: Continent-Continent Head-On Collision -> Tall Mountain Building (> 3.5 km!)
    {
        GeodesicSim sim;
        sim.initCollisionScenario(32, 101);
        const float peak0 = sim.metrics().maxPeakKm;
        ClimateParams cp{};
        cp.tectonicScale = 1.2f;
        cp.erosionRate = 0.6f;
        for (int s = 0; s < 80; ++s) {
            sim.step(0.18f, cp, true); // Minimal Rift & Collision Lab mode!
        }
        const float peak1 = sim.metrics().maxPeakKm;
        std::printf("  Collision Lab f=32: initial peak=%.2fkm -> collided peak=%.2fkm (cont=%.3f)\n",
                    peak0, peak1, sim.metrics().continentFrac);
        assert(peak1 > peak0 + 0.8f);
        assert(peak1 > 3.5f);
        std::printf("[PASS] Continent-continent collision built mountain belt (%.2f km)!\n", peak1);
    }

    // Test 4: Continental Rifting -> Opens Young Oceanic Basalt Basin Without Erasing Flanks!
    {
        GeodesicSim sim;
        sim.initRiftScenario(32, 202);
        const float cont0 = sim.metrics().continentFrac;
        ClimateParams cp{};
        cp.tectonicScale = 1.2f;
        for (int s = 0; s < 80; ++s) {
            sim.step(0.18f, cp, true);
        }
        const auto& m = sim.metrics();
        std::printf("  Rift Lab f=32: cont=%.3f->%.3f activeRift=%.3f trench=%.2fkm\n",
                    cont0, m.continentFrac, m.activeRiftFrac, m.maxTrenchKm);
        assert(m.continentFrac > cont0 * 0.55f);
        assert(m.activeRiftFrac > 0.005f);
        std::printf("[PASS] Continental rifting opened young ocean basin while preserving flanking continents!\n");
    }

    // Test 5: Lakes ABOVE and BELOW Sea Level + Evaporite / Glacio-Eustatic Sea Level & Rebound!
    {
        GeodesicSim sim;
        sim.initLakeBasinScenario(28, 303);
        ClimateParams cp{};
        cp.tectonicScale = 0.0f;
        cp.erosionRate = 0.2f;
        cp.greenhouseCO2 = 1.0f;
        for (int s = 0; s < 60; ++s) {
            sim.step(0.20f, cp, false);
        }
        const auto& mWet = sim.metrics();
        std::printf("  Lake Basin f=28: lakeFrac=%.4f subSeaLakeFrac=%.4f (both above & below sea level!)\n",
                    mWet.lakeFrac, mWet.lakeBelowSeaFrac);
        assert(mWet.lakeFrac > 0.004f);
        assert(mWet.lakeBelowSeaFrac > 0.002f);

        // Now freeze the planet (low CO2 & low sun) -> ice grows -> sea level DROPS -> crust depresses!
        cp.greenhouseCO2 = 0.25f;
        cp.solarLuminosity = 0.72f;
        for (int s = 0; s < 50; ++s) {
            sim.step(0.20f, cp, false);
        }
        const float coldSea = sim.metrics().seaLevelShiftKm;
        const float coldIce = sim.metrics().iceFrac;

        // Now warm the planet -> ice melts -> sea level RISES -> crust REBOUNDS UPWARD (+reboundRate)!
        cp.greenhouseCO2 = 5.0f;
        cp.solarLuminosity = 1.25f;
        for (int s = 0; s < 35; ++s) {
            sim.step(0.20f, cp, false);
        }
        const float warmSea = sim.metrics().seaLevelShiftKm;
        const float warmReb = sim.metrics().meanReboundRate;
        std::printf("  Glacio-Eustatic & Rebound: coldIce=%.3f coldSea=%+.3fkm -> warmSea=%+.3fkm rebound=%+.3f km/Myr\n",
                    coldIce, coldSea, warmSea, warmReb);
        assert(coldIce > 0.05f);
        assert(warmSea > coldSea + 0.05f);
        assert(warmReb > 0.005f);
        std::printf("[PASS] Lakes (above+below sea), glacio-eustatic sea level, and post-glacial rebound verified!\n");
    }

    std::printf("ALL_GEODESIC_LOGIC_TESTS_PASSED\n");
    return 0;
}
