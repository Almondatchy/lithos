#pragma once

#include "core/Types.hpp"
#include <cstdint>
#include <cstring>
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
    std::vector<uint8_t> cloudBytes;    // RGBA8   (4 bytes/px, optional when !fullWeather; v1..4 RG16F upgraded on load)
    std::vector<uint8_t> floraBytes;    // RGBA16F (8 bytes/px, optional in v1)
    std::vector<uint8_t> hazardBytes;   // RGBA16F (8 bytes/px, optional in v1)
    std::vector<uint8_t> hydroBytes;    // RGBA16F (8 bytes/px, optional in v1/v2)
    std::vector<uint8_t> provinceBytes; // RGBA16F (8 bytes/px, optional in v1..v3)
    std::vector<uint8_t> oceanBytes;    // RGBA16F (8 bytes/px, optional in v1..v3)
    std::vector<PlanetHistorySample> history;
};

bool saveWorldSnapshot(const std::string& path, const WorldSnapshot& snap);
bool loadWorldSnapshot(const std::string& path, WorldSnapshot& outSnap);

// Shared IEEE-754 binary16 (FP16) <-> binary32 (FP32) helpers for compact GPU storage <-> portable v5 snapshots
inline float halfBitsToFloat(uint16_t h) {
    uint32_t sign = uint32_t(h & 0x8000u) << 16;
    uint32_t exp  = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    uint32_t bits = 0;
    if (exp == 0u) {
        if (mant == 0u) {
            bits = sign;
        } else {
            exp = 1u;
            while ((mant & 0x0400u) == 0u) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            bits = sign | ((exp + 112u) << 23) | (mant << 13);
        }
    } else if (exp == 31u) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 112u) << 23) | (mant << 13);
    }
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

inline uint16_t floatToHalfBits(float val) {
    uint32_t bits = 0;
    std::memcpy(&bits, &val, sizeof(bits));
    uint32_t sign = (bits >> 16) & 0x8000u;
    uint32_t exp  = (bits >> 23) & 0xFFu;
    uint32_t mant = bits & 0x007FFFFFu;
    if (exp == 0xFFu) {
        return uint16_t(sign | 0x7C00u | (mant ? 0x0200u : 0u));
    }
    int32_t newExp = int32_t(exp) - 112;
    if (newExp >= 31) {
        return uint16_t(sign | 0x7C00u);
    }
    if (newExp <= 0) {
        if (newExp < -10) return uint16_t(sign);
        mant |= 0x00800000u;
        uint32_t shift = uint32_t(14 - newExp);
        uint32_t sub = mant >> shift;
        return uint16_t(sign | sub);
    }
    uint32_t roundMant = mant + 0x00001000u;
    if (roundMant & 0x00800000u) {
        roundMant = 0;
        ++newExp;
        if (newExp >= 31) return uint16_t(sign | 0x7C00u);
    }
    return uint16_t(sign | (uint32_t(newExp) << 10) | (roundMant >> 13));
}

inline void rgba16fToRgba32f(const std::vector<uint8_t>& src, std::vector<uint8_t>& dst) {
    size_t count = src.size() / 2u;
    dst.resize(count * 4u);
    const uint16_t* in16 = reinterpret_cast<const uint16_t*>(src.data());
    float* out32 = reinterpret_cast<float*>(dst.data());
    for (size_t i = 0; i < count; ++i) {
        out32[i] = halfBitsToFloat(in16[i]);
    }
}

inline void rgba32fToRgba16f(const std::vector<uint8_t>& src, std::vector<uint8_t>& dst) {
    size_t count = src.size() / 4u;
    dst.resize(count * 2u);
    const float* in32 = reinterpret_cast<const float*>(src.data());
    uint16_t* out16 = reinterpret_cast<uint16_t*>(dst.data());
    for (size_t i = 0; i < count; ++i) {
        out16[i] = floatToHalfBits(in32[i]);
    }
}

} // namespace lithos
