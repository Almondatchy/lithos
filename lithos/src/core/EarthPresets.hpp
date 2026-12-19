#pragma once

#include "core/Types.hpp"
#include "core/WorldBlueprint.hpp"

#include <cstdint>

namespace lithos {

struct EarthEraConfig {
    EarthEra era = EarthEra::Modern;
    uint32_t seed = 2026;
    ClimateParams climate{};
    float startTimeMa = 0.0f;
};

// Returns climate/seed defaults tailored to each paleogeographic era.
EarthEraConfig getEarthEraConfig(EarthEra era);

// Builds a high-detail precomputed WorldBlueprint (512x256 plates, borders,
// hotspots, AND 512x256 RGBA8 era elevation/ridge/ice/moisture detail map).
// Cached in memory after first build for instant era switching (speed over memory).
void buildEarthEraBlueprint(EarthEra era, WorldBlueprint& outBlueprint, ClimateParams& outClimate, float& outTimeMa);

} // namespace lithos
