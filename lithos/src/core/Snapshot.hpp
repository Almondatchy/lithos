#pragma once

#include "core/Types.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace lithos {

struct WorldSnapshot {
    uint32_t gridW = 0;
    uint32_t gridH = 0;
    uint32_t seed = 0;
    uint32_t numPlates = 0;
    float timeMa = 0.0f;
    float seasonPhase = 0.0f;
    ClimateParams climate{};
    SliceState slice{};

    std::vector<GpuPlate> plates;
    std::vector<uint8_t> crustBytes;    // RGBA32F (16 bytes/px)
    std::vector<uint8_t> tectonicBytes; // RGBA32F (16 bytes/px)
    std::vector<uint8_t> mantleBytes;   // RGBA16F (8 bytes/px)
    std::vector<uint8_t> atmoBytes;     // RGBA16F (8 bytes/px)
    std::vector<uint8_t> climateBytes;  // RGBA16F (8 bytes/px)
    std::vector<uint8_t> cloudBytes;    // RG16F   (4 bytes/px)
    std::vector<uint8_t> floraBytes;    // RGBA16F (8 bytes/px, optional in v1)
    std::vector<uint8_t> hazardBytes;   // RGBA16F (8 bytes/px, optional in v1)
    std::vector<uint8_t> hydroBytes;    // RGBA16F (8 bytes/px, optional in v1/v2)
    std::vector<uint8_t> provinceBytes; // RGBA16F (8 bytes/px, optional in v1..v3)
    std::vector<uint8_t> oceanBytes;    // RGBA16F (8 bytes/px, optional in v1..v3)
    std::vector<PlanetHistorySample> history;
};

bool saveWorldSnapshot(const std::string& path, const WorldSnapshot& snap);
bool loadWorldSnapshot(const std::string& path, WorldSnapshot& outSnap);

} // namespace lithos
