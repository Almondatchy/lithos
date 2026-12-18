#pragma once

#include <cstdint>
#include <cstring>

namespace lithos {

// IEEE-754 half-precision (FP16) -> FP32 decoder
inline float halfToFloat(uint16_t h) {
    uint32_t sign = uint32_t(h & 0x8000u) << 16;
    uint32_t exp  = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    uint32_t bits = 0;

    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            exp = 1;
            while ((mant & 0x0400u) == 0) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            bits = sign | ((exp + 112u) << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 112u) << 23) | (mant << 13);
    }

    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

// IEEE-754 FP32 -> half-precision (FP16) encoder (round-to-nearest-even safe)
inline uint16_t floatToHalf(float f) {
    uint32_t x = 0;
    std::memcpy(&x, &f, sizeof(x));

    uint32_t sign = (x >> 16) & 0x8000u;
    int32_t  exp  = int32_t((x >> 23) & 0xFFu) - 127 + 15;
    uint32_t mant = x & 0x007FFFFFu;

    if (exp <= 0) {
        if (exp < -10) return uint16_t(sign);
        mant |= 0x00800000u;
        uint32_t shift = uint32_t(14 - exp);
        uint32_t halfMant = mant >> shift;
        if ((mant >> (shift - 1)) & 1u) halfMant += 1u;
        return uint16_t(sign | halfMant);
    }
    if (exp >= 31) {
        if (((x >> 23) & 0xFFu) == 0xFFu && mant != 0) {
            return uint16_t(sign | 0x7E00u); // quiet NaN
        }
        return uint16_t(sign | 0x7C00u); // Inf
    }
    uint32_t halfMant = mant >> 13;
    if (mant & 0x00001000u) {
        halfMant += 1u;
        if (halfMant == 0x0400u) {
            halfMant = 0;
            exp += 1;
            if (exp >= 31) return uint16_t(sign | 0x7C00u);
        }
    }
    return uint16_t(sign | (uint32_t(exp) << 10) | halfMant);
}

} // namespace lithos
