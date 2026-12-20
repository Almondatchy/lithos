#include "cpu/CpuBackend.hpp"
#include "core/HalfFloat.hpp"
#include "core/TectonicSolver.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <random>
#include <thread>

namespace lithos {

namespace {

constexpr float kPi = 3.14159265359f;

inline float clampf(float x, float lo, float hi) { return std::clamp(x, lo, hi); }
inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
inline float fractf(float x) { return x - std::floor(x); }
inline float smoothstepf(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline Vec4f mix4(const Vec4f& a, const Vec4f& b, float t) {
    return { mixf(a.x, b.x, t), mixf(a.y, b.y, t), mixf(a.z, b.z, t), mixf(a.w, b.w, t) };
}

struct Vec3f { float x = 0, y = 0, z = 0; };
inline Vec3f v3(float x, float y, float z) { return { x, y, z }; }
inline Vec3f add3(Vec3f a, Vec3f b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec3f sub3(Vec3f a, Vec3f b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec3f mul3(Vec3f a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline Vec3f mix3(Vec3f a, Vec3f b, float t) {
    return { mixf(a.x, b.x, t), mixf(a.y, b.y, t), mixf(a.z, b.z, t) };
}
inline float dot3(Vec3f a, Vec3f b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3f cross3(Vec3f a, Vec3f b) {
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
inline Vec3f norm3(Vec3f a) {
    float l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    return (l > 1e-6f) ? Vec3f{ a.x / l, a.y / l, a.z / l } : Vec3f{ 0, 0, 1 };
}

inline int wrapX(int x, int W) {
    if ((W & (W - 1)) == 0) return x & (W - 1);
    int r = x % W;
    return (r < 0) ? (r + W) : r;
}
inline int clampY(int y, int H) { return std::clamp(y, 0, H - 1); }

// True spherical pole reflection + half-turn longitude flip (eliminates polar clamping bars)
inline void wrapSphere(int x, int y, int W, int H, int& outX, int& outY) {
    if (y < 0) {
        y = -1 - y;
        x += (W >> 1);
    } else if (y >= H) {
        y = (2 * H - 1) - y;
        x += (W >> 1);
    }
    outY = clampY(y, H);
    outX = wrapX(x, W);
}

inline void wrapSphereUV(float u, float v, float& outU, float& outV) {
    if (v < 0.0f) {
        v = -v;
        u += 0.5f;
    } else if (v > 1.0f) {
        v = 2.0f - v;
        u += 0.5f;
    }
    outV = clampf(v, 0.0005f, 0.9995f);
    outU = fractf(u + 1.0f);
}

inline const Vec4f& fetch(const std::vector<Vec4f>& buf, int x, int y, int W, int H) {
    int wx, wy;
    wrapSphere(x, y, W, H, wx, wy);
    return buf[size_t(wy) * size_t(W) + size_t(wx)];
}

inline Vec4f sampleBilinear(const std::vector<Vec4f>& buf, float u, float v, int W, int H) {
    const float px = u * float(W) - 0.5f;
    const float py = v * float(H) - 0.5f;
    const int ix = int(std::floor(px));
    const int iy = int(std::floor(py));
    const float fx = px - float(ix);
    const float fy = py - float(iy);
    int x00, y00, x10, y10, x01, y01, x11, y11;
    wrapSphere(ix, iy, W, H, x00, y00);
    wrapSphere(ix + 1, iy, W, H, x10, y10);
    wrapSphere(ix, iy + 1, W, H, x01, y01);
    wrapSphere(ix + 1, iy + 1, W, H, x11, y11);
    const Vec4f& a = buf[size_t(y00) * size_t(W) + size_t(x00)];
    const Vec4f& b = buf[size_t(y10) * size_t(W) + size_t(x10)];
    const Vec4f& c = buf[size_t(y01) * size_t(W) + size_t(x01)];
    const Vec4f& d = buf[size_t(y11) * size_t(W) + size_t(x11)];
    const float ix1 = 1.0f - fx;
    const float iy1 = 1.0f - fy;
    const float w00 = ix1 * iy1, w10 = fx * iy1, w01 = ix1 * fy, w11 = fx * fy;
    return {
        a.x * w00 + b.x * w10 + c.x * w01 + d.x * w11,
        a.y * w00 + b.y * w10 + c.y * w01 + d.y * w11,
        a.z * w00 + b.z * w10 + c.z * w01 + d.z * w11,
        a.w * w00 + b.w * w10 + c.w * w01 + d.w * w11
    };
}

inline const Vec4f& sampleNearest(const std::vector<Vec4f>& buf, float u, float v, int W, int H) {
    int ix = int(std::floor(u * float(W)));
    int iy = int(std::floor(v * float(H)));
    return fetch(buf, ix, iy, W, H);
}

inline float cubicWeight(float x) {
    float a = -0.5f;
    float ax = std::abs(x);
    if (ax <= 1.0f) return (a + 2.0f) * ax * ax * ax - (a + 3.0f) * ax * ax + 1.0f;
    if (ax < 2.0f)  return a * ax * ax * ax - 5.0f * a * ax * ax + 8.0f * a * ax - 4.0f * a;
    return 0.0f;
}

inline Vec4f sampleBicubic(const std::vector<Vec4f>& buf, float u, float v, int W, int H) {
    const float px = u * float(W) - 0.5f;
    const float py = v * float(H) - 0.5f;
    const int ix = int(std::floor(px));
    const int iy = int(std::floor(py));
    const float fx = px - float(ix);
    const float fy = py - float(iy);

    float wx[4], wy[4];
    for (int i = 0; i < 4; ++i) {
        wx[i] = cubicWeight(fx - float(i - 1));
        wy[i] = cubicWeight(fy - float(i - 1));
    }

    Vec4f acc{ 0.0f, 0.0f, 0.0f, 0.0f };
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    float minZ = 1e9f, maxZ = -1e9f, minW = 1e9f, maxW = -1e9f;
    for (int j = 0; j < 4; ++j) {
        int rowY = iy + j - 1;
        float rowW = wy[j];
        for (int i = 0; i < 4; ++i) {
            const Vec4f& s = fetch(buf, ix + i - 1, rowY, W, H);
            float w = wx[i] * rowW;
            acc.x += s.x * w; acc.y += s.y * w;
            acc.z += s.z * w; acc.w += s.w * w;
            if (i >= 1 && i <= 2 && j >= 1 && j <= 2) {
                minX = std::min(minX, s.x); maxX = std::max(maxX, s.x);
                minY = std::min(minY, s.y); maxY = std::max(maxY, s.y);
                minZ = std::min(minZ, s.z); maxZ = std::max(maxZ, s.z);
                minW = std::min(minW, s.w); maxW = std::max(maxW, s.w);
            }
        }
    }
    // Monotonic 4x4 Catmull-Rom cubic (clamped strictly to inner 2x2 min/max to prevent ringing)
    return {
        clampf(acc.x, minX, maxX),
        clampf(acc.y, minY, maxY),
        clampf(acc.z, minZ, maxZ),
        clampf(acc.w, minW, maxW)
    };
}

inline void samplePlatePluralityCpu(const std::vector<Vec4f>& buf, float u, float v, int W, int H,
                                    uint32_t numPlates, uint32_t& bestPid, float& bestPidF) {
    const float px = u * float(W) - 0.5f;
    const float py = v * float(H) - 0.5f;
    const int ix = int(std::floor(px));
    const int iy = int(std::floor(py));
    const float fx = px - float(ix);
    const float fy = py - float(iy);
    const long maxPid = long(numPlates > 0u ? numPlates - 1u : 0u);
    uint32_t ids[4] = {
        uint32_t(std::clamp(std::lround(fetch(buf, ix,     iy,     W, H).x), 0l, maxPid)),
        uint32_t(std::clamp(std::lround(fetch(buf, ix + 1, iy,     W, H).x), 0l, maxPid)),
        uint32_t(std::clamp(std::lround(fetch(buf, ix,     iy + 1, W, H).x), 0l, maxPid)),
        uint32_t(std::clamp(std::lround(fetch(buf, ix + 1, iy + 1, W, H).x), 0l, maxPid))
    };
    float ws[4] = {
        (1.0f - fx) * (1.0f - fy),
        fx * (1.0f - fy),
        (1.0f - fx) * fy,
        fx * fy
    };
    uint32_t winId = ids[0];
    float winW = -1.0f;
    for (int a = 0; a < 4; ++a) {
        float tot = 0.0f;
        for (int b = 0; b < 4; ++b) {
            if (ids[b] == ids[a]) tot += ws[b];
        }
        if (tot > winW) {
            winW = tot;
            winId = ids[a];
        }
    }
    bestPid = winId;
    bestPidF = float(winId);
}

inline Vec4f sampleFiltered(const std::vector<Vec4f>& buf, float u, float v, int W, int H, int interpMode) {
    if (interpMode <= 0) return sampleNearest(buf, u, v, W, H);
    if (interpMode == 1) return sampleBilinear(buf, u, v, W, H);
    return sampleBicubic(buf, u, v, W, H);
}

inline Vec4f sampleEraDetailBilinear(const std::vector<uint8_t>& rgba, float u, float v) {
    const int W = int(kBlueprintW);
    const int H = int(kBlueprintH);
    const float px = u * float(W) - 0.5f;
    const float py = v * float(H) - 0.5f;
    const int ix = int(std::floor(px));
    const int iy = int(std::floor(py));
    const float fx = px - float(ix);
    const float fy = py - float(iy);
    auto tap = [&](int tx, int ty) -> Vec4f {
        int cx = wrapX(tx, W);
        int cy = clampY(ty, H);
        size_t o = (size_t(cy) * size_t(W) + size_t(cx)) * 4u;
        return {
            float(rgba[o + 0]) * (1.0f / 255.0f),
            float(rgba[o + 1]) * (1.0f / 255.0f),
            float(rgba[o + 2]) * (1.0f / 255.0f),
            float(rgba[o + 3]) * (1.0f / 255.0f)
        };
    };
    Vec4f a = tap(ix, iy), b = tap(ix + 1, iy), c = tap(ix, iy + 1), d = tap(ix + 1, iy + 1);
    return mix4(mix4(a, b, fx), mix4(c, d, fx), fy);
}

inline uint32_t hashU(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

inline float hash21(float px, float py, uint32_t seed) {
    uint32_t qx = uint32_t(int32_t(std::floor(px)) + 32768);
    uint32_t qy = uint32_t(int32_t(std::floor(py)) + 32768);
    uint32_t h = hashU(qx * 1973u + qy * 9277u + seed * 26699u);
    return float(h & 0x00FFFFFFu) / float(0x01000000u);
}

inline float periodicNoise(float px, float py, float periodX, uint32_t seed) {
    float ix = std::floor(px), iy = std::floor(py);
    float fx = px - ix, fy = py - iy;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    float x0 = std::fmod(ix, periodX); if (x0 < 0.0f) x0 += periodX;
    float x1 = std::fmod(ix + 1.0f, periodX); if (x1 < 0.0f) x1 += periodX;
    float a = hash21(x0, iy, seed);
    float b = hash21(x1, iy, seed);
    float c = hash21(x0, iy + 1.0f, seed);
    float d = hash21(x1, iy + 1.0f, seed);
    return mixf(mixf(a, b, fx), mixf(c, d, fx), fy);
}

inline float periodicFbm(float u, float v, float baseFreqX, uint32_t seed) {
    float val = 0.0f, amp = 0.5f, fx = baseFreqX;
    for (int i = 0; i < 5; ++i) {
        val += amp * periodicNoise(u * fx, v * (fx * 0.5f), fx, seed + uint32_t(i) * 1013u);
        fx *= 2.0f;
        amp *= 0.5f;
    }
    return val;
}

inline float sphereWrapDist(float ax, float ay, float bx, float by) {
    float du = std::abs(ax - bx);
    du = std::min(du, 1.0f - du);
    float midLat = (0.5f * (ay + by) - 0.5f) * kPi;
    float latScale = std::max(0.28f, std::cos(midLat));
    float dx = du * 2.0f * latScale;
    float dy = ay - by;
    return std::sqrt(dx * dx + dy * dy);
}

inline float hashStorm(float px, float py) {
    float x = fractf(px * 123.34f);
    float y = fractf(py * 456.21f);
    float d = x * (x + 45.32f) + y * (y + 45.32f);
    x += d; y += d;
    return fractf(x * y);
}

inline float stormNoise(float u, float v, float t) {
    float px = u * 14.0f + t * 0.25f;
    float py = v * 7.0f;
    float ix = std::floor(px), iy = std::floor(py);
    float fx = px - ix, fy = py - iy;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    float x0 = std::fmod(ix, 14.0f); if (x0 < 0.0f) x0 += 14.0f;
    float x1 = std::fmod(ix + 1.0f, 14.0f); if (x1 < 0.0f) x1 += 14.0f;
    float a = hashStorm(x0, iy), b = hashStorm(x1, iy);
    float c = hashStorm(x0, iy + 1.0f), d = hashStorm(x1, iy + 1.0f);
    return mixf(mixf(a, b, fx), mixf(c, d, fx), fy);
}

// All 26 Earth biomes (IDs 0..25 matching kBiomeSpecs in Types.hpp)
inline float classifyBiomeCpu(float elev, float temp, float precip, float ice,
                              float riverFlow, float wetness, float lakeDepth,
                              float contThick, float absLat) {
    const float moist = clampf(std::max(precip, wetness * 0.85f) + riverFlow * 0.22f, 0.0f, 1.0f);
    // Persistent inland lakes above or below sea level
    if (lakeDepth > 0.04f && (elev > 0.0f || contThick >= 12.0f)) return 21.0f; // Inland Lake
    // Marine & coastal (0..4)
    if (elev < -5.8f) return 1.0f; // Ocean Trench
    if (elev < 0.0f) {
        if (ice > 0.42f || (temp < -2.2f && absLat > 0.62f)) return 4.0f; // Polar Pack Sea
        if (elev > -0.35f && temp > 21.5f && absLat < 0.42f && riverFlow < 0.22f) return 3.0f; // Tropical Coral Reef
        if (elev > -0.65f) return 2.0f; // Continental Shelf
        return 0.0f; // Abyssal Ocean
    }
    // Polar & high-alpine extremes (5, 25, 24, 17)
    if (elev > 4.4f && (temp < 1.5f || ice > 0.35f)) return 25.0f; // Glacial Snow Peak
    if (ice > 0.52f || temp < -10.5f) return 5.0f; // Polar Ice Sheet
    if (elev > 3.2f) return (temp < 3.5f || moist < 0.36f) ? 24.0f : 17.0f; // Cold Rock Alpine / Montane Grassland
    if (elev > 2.2f && temp < 11.0f && moist > 0.28f) return 17.0f; // Montane Grassland

    // Wetlands & inland freshwater (18..21)
    if (wetness > 0.88f && elev < 0.30f && riverFlow > 0.55f) return 21.0f; // Inland Lake
    if (elev < 0.16f && riverFlow > 0.28f) return 20.0f; // River Delta
    if (elev < 0.12f && temp > 20.5f && absLat < 0.38f && moist > 0.52f) return 19.0f; // Mangrove Coast
    if (elev < 0.35f && wetness > 0.72f && temp > 1.5f) return 18.0f; // Flooded Wetland

    // Tundra & boreal (6..7)
    if (temp < -0.5f) return 6.0f; // Arctic Tundra
    if (temp < 6.0f) return (moist > 0.26f) ? 7.0f : 6.0f; // Boreal Taiga / Tundra

    // Temperate band (8..11, 16, 22..23)
    if (temp < 18.0f) {
        if (moist > 0.78f) return 10.0f; // Temperate Rainforest
        if (moist > 0.48f) return (temp < 11.5f) ? 8.0f : 9.0f; // Temp Conifer / Broadleaf
        if (moist > 0.28f && temp > 13.5f && absLat > 0.28f && absLat < 0.52f) return 11.0f; // Mediterranean Scrub
        if (moist > 0.24f) return 16.0f; // Temperate Grassland
        if (moist > 0.12f) return 22.0f; // Semi-Arid Shrubland
        return 23.0f; // Hot Sand Desert
    }

    // Tropical / subtropical band (12..15, 22..23)
    if (moist > 0.78f) return 13.0f; // Tropical Rainforest
    if (moist > 0.60f) return 14.0f; // Monsoon Forest
    if (moist > 0.40f) return 12.0f; // Subtropical Dry Forest
    if (moist > 0.26f) return 15.0f; // Tropical Savanna
    if (moist > 0.12f) return 22.0f; // Semi-Arid Shrubland
    return 23.0f; // Hot Sand Desert
}

inline Vec3f heatmapFloraCpu(float biomass, float health, float ash, float scar) {
    Vec3f bare = v3(0.46f, 0.38f, 0.28f);
    Vec3f dry  = v3(0.68f, 0.62f, 0.24f);
    Vec3f mid  = v3(0.24f, 0.58f, 0.26f);
    Vec3f lush = v3(0.06f, 0.34f, 0.16f);
    Vec3f canopy = mix3(dry, mix3(mid, lush, smoothstepf(0.35f, 0.85f, health)), smoothstepf(0.15f, 0.65f, health));
    Vec3f c = mix3(bare, canopy, clampf(biomass, 0.0f, 1.0f));
    c = mix3(c, v3(0.36f, 0.22f, 0.15f), clampf(scar * 0.72f, 0.0f, 0.85f));
    c = mix3(c, v3(0.24f, 0.23f, 0.22f), clampf(ash * 0.85f, 0.0f, 0.90f));
    return c;
}

inline Vec3f biomeColorCpu(float elev, float temp, float precip, float ice, float river, float seedVar,
                           float biomass = 0.5f, float health = 0.5f, float ash = 0.0f, float scar = 0.0f,
                           float biomeIdF = 0.0f, float wetness = 0.0f, bool showRivers = true,
                           float contThick = 0.0f, float sedDepth = 0.0f, float mapU = 0.5f, float mapV = 0.5f) {
    (void)mapU; (void)mapV;
    uint32_t bid = uint32_t(std::clamp(int(biomeIdF + 0.5f), 0, int(kBiomeCount - 1u)));
    const BiomeSpec& spec = kBiomeSpecs[bid];
    Vec3f base = v3(spec.r, spec.g, spec.b);

    if (elev < 0.0f) {
        float depth = clampf(-elev / 8.0f, 0.0f, 1.0f);
        Vec3f shallow = (bid == 3u) ? v3(0.11f, 0.64f, 0.69f) : v3(0.20f, 0.54f, 0.65f);
        Vec3f shelf   = v3(0.085f, 0.30f, 0.45f);
        Vec3f abyss   = v3(0.022f, 0.078f, 0.165f);
        Vec3f c = (depth < 0.22f) ? mix3(shallow, shelf, depth / 0.22f)
                                  : mix3(shelf, abyss, std::pow((depth - 0.22f) / 0.78f, 0.72f));
        c = mix3(c, base, (bid == 3u) ? 0.58f : 0.24f);
        if (contThick >= 4.0f) {
            float sunkenW = smoothstepf(4.0f, 16.0f, contThick) * (1.0f - smoothstepf(-0.3f, -3.2f, elev) * 0.45f);
            Vec3f sunkenShelf = mix3(v3(0.135f, 0.425f, 0.545f), v3(0.085f, 0.285f, 0.395f), clampf(-elev / 2.5f, 0.0f, 1.0f));
            c = mix3(c, sunkenShelf, sunkenW * 0.68f);
        }
        if (showRivers && river > 0.20f && elev > -0.22f) {
            float plumeW = smoothstepf(0.20f, 0.65f, river) * smoothstepf(-0.22f, -0.01f, elev);
            c = mix3(c, v3(0.22f, 0.48f, 0.44f), plumeW * 0.55f);
        }
        c = mix3(v3(0.36f, 0.78f, 0.84f), c, smoothstepf(0.0f, 0.16f, -elev));
        if (ice > 0.32f) c = mix3(c, v3(0.84f, 0.91f, 0.95f), smoothstepf(0.32f, 0.76f, ice));
        if (ash > 0.05f) c = mix3(c, v3(0.24f, 0.25f, 0.27f), clampf(ash * 0.42f, 0.0f, 0.5f));
        return c;
    }

    Vec3f col = mul3(base, 0.93f + 0.14f * seedVar);

    if (sedDepth > 0.85f && biomass < 0.45f && ice < 0.25f) {
        float strata = smoothstepf(0.30f, 0.85f, fractf(elev * 3.2f + seedVar * 0.15f));
        Vec3f sedCol = mix3(v3(0.68f, 0.51f, 0.33f), v3(0.54f, 0.34f, 0.22f), strata);
        float sedVis = smoothstepf(0.85f, 2.8f, sedDepth) * (1.0f - biomass * 1.4f) * 0.42f;
        col = mix3(col, sedCol, clampf(sedVis, 0.0f, 0.42f));
    }

    // Subtle wetland sheen where soil is saturated
    if (wetness > 0.62f && bid != 21u) {
        col = mix3(col, v3(0.16f, 0.36f, 0.34f), smoothstepf(0.62f, 0.95f, wetness) * 0.32f);
    }

    // Blend dynamic greenery canopy over vegetated terrain
    if (biomass > 0.03f && !spec.isAquatic && bid != 5u && bid != 25u) {
        Vec3f dryFlora = v3(0.46f, 0.50f, 0.22f);
        Vec3f lushFlora = (temp > 18.0f) ? v3(0.06f, 0.30f, 0.13f) : v3(0.13f, 0.35f, 0.18f);
        Vec3f canopyCol = mix3(dryFlora, lushFlora, smoothstepf(0.20f, 0.85f, health));
        canopyCol = mul3(canopyCol, 0.88f + 0.22f * seedVar);
        float blendW = smoothstepf(0.04f, 0.88f, biomass) * (0.42f + 0.28f * spec.canopy);
        col = mix3(col, canopyCol, clampf(blendW, 0.0f, 0.68f));
    }

    if (showRivers && river > 0.22f && elev < 0.18f) {
        float dFan = smoothstepf(0.22f, 0.62f, river) * smoothstepf(0.18f, 0.01f, elev);
        col = mix3(col, v3(0.26f, 0.52f, 0.36f), dFan * 0.48f);
    }

    // Highland rock & snowline transitions
    col = mix3(col, v3(0.48f, 0.46f, 0.44f), smoothstepf(2.6f, 4.3f, elev) * 0.55f);
    if (scar > 0.04f) col = mix3(col, v3(0.28f, 0.21f, 0.16f), clampf(scar * 0.65f, 0.0f, 0.72f));
    float snowMask = std::max(smoothstepf(0.26f, 0.74f, ice), smoothstepf(3.7f, 5.4f, elev) * smoothstepf(6.0f, -4.0f, temp));
    if (bid == 5u || bid == 25u) snowMask = std::max(snowMask, 0.78f);
    float crevasse = 0.97f + 0.03f * std::sin(elev * 3.1f + seedVar * 4.0f);
    col = mix3(col, mul3(v3(0.918f, 0.949f, 0.969f), crevasse), snowMask);
    if (ash > 0.04f) col = mix3(col, v3(0.24f, 0.23f, 0.22f), clampf(ash * 0.78f, 0.0f, 0.85f));
    if (showRivers && river > 0.14f) {
        Vec3f rivCol = mix3(v3(0.16f, 0.58f, 0.84f), v3(0.30f, 0.82f, 0.98f), smoothstepf(0.18f, 0.85f, river));
        col = mix3(col, rivCol, smoothstepf(0.14f, 0.52f, river) * (1.0f - snowMask * 0.65f));
    }
    (void)precip;
    return col;
}

inline Vec3f heatmapTempCpu(float tC) {
    float n = clampf((tC + 40.0f) / 85.0f, 0.0f, 1.0f);
    Vec3f c0 = v3(0.12f, 0.18f, 0.55f), c1 = v3(0.15f, 0.62f, 0.85f),
          c2 = v3(0.28f, 0.78f, 0.42f), c3 = v3(0.95f, 0.78f, 0.22f),
          c4 = v3(0.88f, 0.20f, 0.16f);
    if (n < 0.25f) return mix3(c0, c1, n / 0.25f);
    if (n < 0.50f) return mix3(c1, c2, (n - 0.25f) / 0.25f);
    if (n < 0.75f) return mix3(c2, c3, (n - 0.50f) / 0.25f);
    return mix3(c3, c4, (n - 0.75f) / 0.25f);
}

inline Vec3f heatmapRainCpu(float p) {
    float n = clampf(p, 0.0f, 1.0f);
    Vec3f dry = v3(0.76f, 0.63f, 0.39f), mid = v3(0.25f, 0.66f, 0.58f), wet = v3(0.08f, 0.28f, 0.72f);
    return (n < 0.45f) ? mix3(dry, mid, n / 0.45f) : mix3(mid, wet, (n - 0.45f) / 0.55f);
}

inline Vec3f heatmapElevCpu(float elev) {
    if (elev < 0.0f) return mix3(v3(0.32f, 0.72f, 0.82f), v3(0.04f, 0.09f, 0.22f), std::pow(clampf(-elev / 8.5f, 0.0f, 1.0f), 0.75f));
    float h = clampf(elev / 7.5f, 0.0f, 1.0f);
    if (h < 0.25f) return mix3(v3(0.22f, 0.56f, 0.29f), v3(0.74f, 0.72f, 0.36f), h / 0.25f);
    if (h < 0.60f) return mix3(v3(0.74f, 0.72f, 0.36f), v3(0.55f, 0.34f, 0.22f), (h - 0.25f) / 0.35f);
    return mix3(v3(0.55f, 0.34f, 0.22f), v3(0.95f, 0.96f, 0.98f), (h - 0.60f) / 0.40f);
}

inline float signedDeltaUCpu(float a, float b) {
    float d = a - b;
    d -= std::floor(d + 0.5f);
    return d;
}

inline float distToSegmentWrapCpu(float px, float py, float ax, float ay, float bx, float by) {
    float abx = signedDeltaUCpu(bx, ax) * 2.0f, aby = by - ay;
    float apx = signedDeltaUCpu(px, ax) * 2.0f, apy = py - ay;
    float denom = std::max(abx * abx + aby * aby, 1e-6f);
    float t = clampf((apx * abx + apy * aby) / denom, 0.0f, 1.0f);
    float dx = apx - abx * t, dy = apy - aby * t;
    return std::sqrt(dx * dx + dy * dy);
}

inline uint32_t packRGBA(float r, float g, float b, float a = 1.0f) {
    uint32_t ri = uint32_t(clampf(r, 0.0f, 1.0f) * 255.0f + 0.5f);
    uint32_t gi = uint32_t(clampf(g, 0.0f, 1.0f) * 255.0f + 0.5f);
    uint32_t bi = uint32_t(clampf(b, 0.0f, 1.0f) * 255.0f + 0.5f);
    uint32_t ai = uint32_t(clampf(a, 0.0f, 1.0f) * 255.0f + 0.5f);
    return ri | (gi << 8) | (bi << 16) | (ai << 24);
}

inline uint32_t blendRGBA(uint32_t dst, float sr, float sg, float sb, float sa) {
    if (sa <= 0.001f) return dst;
    if (sa >= 0.999f) return packRGBA(sr, sg, sb, 1.0f);
    float dr = float(dst & 0xFFu) * (1.0f / 255.0f);
    float dg = float((dst >> 8) & 0xFFu) * (1.0f / 255.0f);
    float db = float((dst >> 16) & 0xFFu) * (1.0f / 255.0f);
    float inv = 1.0f - sa;
    return packRGBA(sr * sa + dr * inv, sg * sa + dg * inv, sb * sa + db * inv, 1.0f);
}

void hsvToRgbCpu(float h, float s, float v, float& r, float& g, float& b) {
    float c = v * s;
    float x = c * (1.0f - std::abs(std::fmod(h * 6.0f, 2.0f) - 1.0f));
    float m = v - c;
    int sector = int(std::floor(h * 6.0f)) % 6;
    switch (sector) {
        case 0: r = c; g = x; b = 0; break;
        case 1: r = x; g = c; b = 0; break;
        case 2: r = 0; g = c; b = x; break;
        case 3: r = 0; g = x; b = c; break;
        case 4: r = x; g = 0; b = c; break;
        default: r = c; g = 0; b = x; break;
    }
    r += m; g += m; b += m;
}

} // namespace

CpuBackend::~CpuBackend() {
    shutdown();
}

void CpuBackend::startThreadPool(uint32_t numThreads) {
    stopThreadPool();
    numThreads_ = std::max(1u, numThreads);
    if (numThreads_ <= 1) return;
    poolStop_ = false;
    uint32_t workerCount = numThreads_ - 1u;
    workers_.reserve(workerCount);
    for (uint32_t tid = 0; tid < workerCount; ++tid) {
        workers_.emplace_back([this, tid]() {
            uint64_t seenEpoch = 0;
            for (;;) {
                std::function<void(int, int)> task;
                int y0 = 0, y1 = 0;
                {
                    std::unique_lock<std::mutex> lock(poolMutex_);
                    poolWorkCv_.wait(lock, [&]() { return poolStop_ || poolEpoch_ != seenEpoch; });
                    if (poolStop_) return;
                    seenEpoch = poolEpoch_;
                    if (tid < poolActiveWorkers_) {
                        y0 = int(tid) * poolChunk_;
                        y1 = std::min(poolHeight_, y0 + poolChunk_);
                        task = poolTask_;
                    }
                }
                if (task && y0 < y1) {
                    task(y0, y1);
                }
                if (tid < poolActiveWorkers_) {
                    std::lock_guard<std::mutex> lock(poolMutex_);
                    if (poolRemaining_ > 0 && --poolRemaining_ == 0) {
                        poolDoneCv_.notify_one();
                    }
                }
            }
        });
    }
}

void CpuBackend::stopThreadPool() {
    if (workers_.empty()) return;
    {
        std::lock_guard<std::mutex> lock(poolMutex_);
        poolStop_ = true;
    }
    poolWorkCv_.notify_all();
    for (auto& th : workers_) {
        if (th.joinable()) th.join();
    }
    workers_.clear();
}

template <typename Fn>
void CpuBackend::parallelRows(int height, Fn&& fn) const {
    if (height <= 0) return;
    if (workers_.empty() || height < 32) {
        fn(0, height);
        return;
    }
    uint32_t threads = std::min<uint32_t>(numThreads_, uint32_t(height));
    if (threads <= 1) {
        fn(0, height);
        return;
    }
    int chunk = (height + int(threads) - 1) / int(threads);
    uint32_t bgWorkers = threads - 1u;
    {
        std::lock_guard<std::mutex> lock(poolMutex_);
        poolTask_ = [&](int y0, int y1) { fn(y0, y1); };
        poolHeight_ = height;
        poolChunk_ = chunk;
        poolActiveWorkers_ = bgWorkers;
        poolRemaining_ = bgWorkers;
        ++poolEpoch_;
    }
    poolWorkCv_.notify_all();

    int mainY0 = int(bgWorkers) * chunk;
    if (mainY0 < height) {
        fn(mainY0, height);
    }

    std::unique_lock<std::mutex> lock(poolMutex_);
    poolDoneCv_.wait(lock, [&]() { return poolRemaining_ == 0; });
    poolTask_ = nullptr;
}

void CpuBackend::buildStaticLuts() {
    if (stormNoiseLut_.empty()) {
        stormNoiseLut_.resize(size_t(kStormLutW) * size_t(kStormLutH));
        for (int y = 0; y < kStormLutH; ++y) {
            float v = (float(y) + 0.5f) / float(kStormLutH);
            for (int x = 0; x < kStormLutW; ++x) {
                float u = (float(x) + 0.5f) / float(kStormLutW);
                stormNoiseLut_[size_t(y) * size_t(kStormLutW) + size_t(x)] = stormNoise(u, v, 0.0f);
            }
        }
    }
    if (ditherLut_.empty()) {
        ditherLut_.resize(256u * 256u);
        for (int y = 0; y < 256; ++y) {
            for (int x = 0; x < 256; ++x) {
                float s = fractf(std::sin(float(x) * 12.9898f + float(y) * 78.233f) * 43758.5453f);
                ditherLut_[size_t(y) * 256u + size_t(x)] = uint8_t(clampf(s, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
        }
    }
}

void CpuBackend::rebuildLatLut() {
    latLut_.resize(gridH_);
    for (uint32_t y = 0; y < gridH_; ++y) {
        float v = (float(y) + 0.5f) / float(gridH_);
        float sLat = (v - 0.5f) * kPi;
        float absLat = std::abs(sLat);
        latLut_[y].sLat = sLat;
        latLut_[y].absLat = absLat;
        latLut_[y].cosLat = std::max(0.22f, std::cos(sLat));
        latLut_[y].corSign = (sLat >= 0.0f) ? -1.0f : 1.0f;
        latLut_[y].polarThin = mixf(1.0f, 0.72f, smoothstepf(1.1f, 1.5f, absLat));
        latLut_[y].poleFade = smoothstepf(0.0f, 0.055f, v) * smoothstepf(1.0f, 0.945f, v);
    }
}

void CpuBackend::pushDisasterEvent(DisasterKind kind, float u, float v, float magnitude, const char* label) {
    if (eventQueue_.size() >= 8) eventQueue_.erase(eventQueue_.begin());
    DisasterEvent ev;
    ev.kind = kind;
    ev.u = fractf(u + 1.0f);
    ev.v = clampf(v, 0.01f, 0.99f);
    ev.magnitude = magnitude;
    ev.ageSec = 0.0f;
    ev.label = label;
    eventQueue_.push_back(std::move(ev));
}

bool CpuBackend::consumeDisasterEvent(DisasterEvent& outEvent) {
    if (eventQueue_.empty()) return false;
    outEvent = std::move(eventQueue_.front());
    eventQueue_.erase(eventQueue_.begin());
    return true;
}

void CpuBackend::seedFloraFromClimate(float seaLevelOffset) {
    const size_t n = size_t(gridW_) * size_t(gridH_);
    const auto& cc = crust_;
    const auto& lc = climate_;
    for (size_t i = 0; i < n; ++i) {
        float elev = cc[i].w - seaLevelOffset;
        if (elev <= 0.02f || lc[i].z > 0.45f) {
            flora_[i] = { 0.0f, 0.0f, 0.0f, 0.0f };
            continue;
        }
        float tempFit = smoothstepf(-4.0f, 10.0f, lc[i].x) * (1.0f - smoothstepf(38.0f, 52.0f, lc[i].x));
        float moistFit = smoothstepf(0.08f, 0.65f, lc[i].y + lc[i].w * 0.25f);
        float elevFit = 1.0f - smoothstepf(2.2f, 4.2f, elev);
        float bio = clampf(tempFit * moistFit * elevFit * (1.0f - lc[i].z), 0.0f, 1.0f);
        float health = clampf(moistFit * 0.8f + tempFit * 0.2f, 0.0f, 1.0f);
        flora_[i] = { bio, health, 0.0f, 0.0f };
    }
}

void CpuBackend::seedHydroFromClimate(float seaLevelOffset) {
    const size_t n = size_t(gridW_) * size_t(gridH_);
    const auto& cc = crust_;
    const auto& lc = climate_;
    for (size_t i = 0; i < n; ++i) {
        float elev = cc[i].w - seaLevelOffset;
        float precip = clampf(lc[i].y, 0.0f, 1.0f);
        if (elev <= 0.0f) {
            hydro_[i] = { 0.0f, precip, 0.0f, 0.0f };
        } else {
            float flow = clampf(lc[i].w + precip * 0.16f, 0.0f, 1.5f);
            float wet = clampf(precip * 0.72f + flow * 0.35f, 0.0f, 1.0f);
            hydro_[i] = { flow, precip, wet, 0.0f };
        }
    }
}

void CpuBackend::seedProvinceFromBlueprint() {
    const int W = int(gridW_), H = int(gridH_);
    const bool useProv = (blueprint_ != nullptr && blueprint_->active && blueprint_->hasProvinceDetail());
    const auto& tc = tectonic_;
    const auto& mc = mantle_;
    const auto& cc = crust_;
    parallelRows(H, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float v = (float(y) + 0.5f) / float(H);
            for (int x = 0; x < W; ++x) {
                float u = (float(x) + 0.5f) / float(W);
                size_t i = size_t(y) * size_t(W) + size_t(x);
                Vec4f p{ 0.0f, 0.0f, 0.0f, 0.5f };
                if (useProv) {
                    Vec4f pd = sampleEraDetailBilinear(blueprint_->provinceDetailRgba(), u, v);
                    if (pd.w > 0.002f) {
                        p.x = clampf(pd.x, 0.0f, 1.0f);
                        p.y = clampf(pd.y, 0.0f, 1.0f);
                        p.z = clampf(pd.z * 6.0f, 0.0f, 6.0f);
                        p.w = 0.12f;
                    }
                } else {
                    float stress = tc[i].y;
                    float uplift = tc[i].z;
                    float magma  = tc[i].w;
                    float plume  = mc[i].x;
                    if (magma > 0.30f && uplift < 0.05f && cc[i].x > 1.0f) {
                        p.x = clampf((magma - 0.25f) * 1.15f, 0.0f, 1.0f);
                    }
                    if (stress > 0.25f && cc[i].w < 0.2f && uplift > 0.08f) {
                        p.y = clampf(stress * 0.85f, 0.0f, 1.0f);
                    }
                    if (plume > 0.72f && cc[i].x > 10.0f) {
                        p.z = clampf((plume - 0.72f) * 14.0f, 0.0f, 4.5f);
                        p.w = 0.18f;
                    }
                }
                province_[i] = p;
            }
        }
    });
}

void CpuBackend::seedOceanFromClimate(float seaLevelOffset) {
    const int W = int(gridW_), H = int(gridH_);
    const auto& cc = crust_;
    const auto& ac = atmo_;
    parallelRows(H, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const LatLutRow& lr = latLut_[size_t(y)];
            float gyreZonal = -std::cos(lr.absLat * 2.9f) * 0.45f;
            for (int x = 0; x < W; ++x) {
                size_t i = size_t(y) * size_t(W) + size_t(x);
                if (cc[i].w - seaLevelOffset >= 0.0f) {
                    ocean_[i] = { 0.0f, 0.0f, 0.0f, 0.0f };
                } else {
                    float cu = clampf(ac[i].x * 0.55f + gyreZonal, -1.2f, 1.2f);
                    float cv = clampf(ac[i].y * 0.45f + std::sin(lr.sLat * 4.0f) * 0.12f, -1.2f, 1.2f);
                    float sst = clampf(std::cos(lr.sLat * 2.0f) * 1.4f, -6.0f, 6.0f);
                    ocean_[i] = { cu, cv, sst, 0.05f };
                }
            }
        }
    });
}

void CpuBackend::updateVitals(float seaLevelOffset) {
    if (!simInitialized_ && crust_.empty()) return;
    lastSeaLevelOffset_ = seaLevelOffset;
    const int W = int(gridW_), H = int(gridH_);
    const int sx = std::max(1, W / 64);
    const int sy = std::max(1, H / 32);
    const bool useCloud = (fullWeatherEnabled_ && cloud_.size() == size_t(W) * size_t(H));

    double wSum = 0.0, tSum = 0.0, albSum = 0.0, landW = 0.0;
    double seaIceW = 0.0, landIceW = 0.0, floraW = 0.0, lakeW = 0.0;
    double magmaW = 0.0, lipW = 0.0, arcRiftW = 0.0, weatherSum = 0.0;

    for (int y = sy / 2; y < H; y += sy) {
        double wLat = double(latLut_[size_t(y)].cosLat);
        for (int x = sx / 2; x < W; x += sx) {
            size_t i = size_t(y) * size_t(W) + size_t(x);
            float elev = crust_[i].w - seaLevelOffset;
            bool isLand = (elev >= 0.0f);
            float tempC = climate_[i].x;
            float precip = climate_[i].y;
            float ice = clampf(climate_[i].z, 0.0f, 1.0f);
            float cloudCov = 0.0f;
            if (useCloud) {
                const Vec4f& clv = cloud_[i];
                cloudCov = clampf(std::max(clv.w, std::max(clv.y, clv.x * 0.72f + clv.z * 0.45f)), 0.0f, 1.0f);
            }
            float bio = clampf(flora_[i].x, 0.0f, 1.0f);
            float lip = province_[i].z;

            // Surface + cloud albedo estimate
            float surfAlb = isLand ? mixf(0.24f, 0.13f, bio) : 0.07f;
            surfAlb = mixf(surfAlb, 0.80f, ice);
            float cellAlb = mixf(surfAlb, 0.56f, cloudCov * 0.72f);

            wSum += wLat;
            tSum += wLat * double(tempC);
            albSum += wLat * double(cellAlb);
            if (hydro_[i].w > 0.04f && (isLand || crust_[i].x >= 12.0f)) {
                lakeW += wLat;
            }
            if (isLand) {
                landW += wLat;
                landIceW += wLat * double(ice);
                floraW += wLat * double(bio);
                // Silicate weathering grows with temperature, runoff/rain, slope/mountain uplift, and basalt
                float tempFactor = std::exp(clampf((tempC - 14.0f) * 0.045f, -1.6f, 1.8f));
                float basaltMult = (lip > 0.25f) ? (1.0f + std::min(1.5f, lip * 0.30f)) : 1.0f;
                float bioAssist = 0.65f + 0.55f * bio;
                weatherSum += wLat * double(tempFactor * (0.25f + 0.95f * precip) * basaltMult * bioAssist);
            } else {
                seaIceW += wLat * double(ice);
            }
            float mag = std::max(tectonic_[i].w, province_[i].x * 0.65f + province_[i].y * 0.45f);
            magmaW += wLat * double(mag);
            if (lip > 0.25f) {
                lipW += wLat;
                if (province_[i].w < 0.18f) arcRiftW += wLat * double((0.18f - province_[i].w) * 4.0f * lip);
            }
            arcRiftW += wLat * double(province_[i].x * 0.55f + province_[i].y * 0.40f);
        }
    }

    if (wSum > 0.0) {
        vitals_.valid = true;
        vitals_.meanTempC = float(tSum / wSum);
        vitals_.globalAlbedo = float(albSum / wSum);
        vitals_.landFraction = float(landW / wSum);
        vitals_.seaIceFraction = float(seaIceW / wSum);
        vitals_.landIceFraction = float(landIceW / wSum);
        vitals_.floraFraction = (landW > 1e-4) ? float(floraW / landW) : 0.0f;
        vitals_.volcanicFlux = float(magmaW / wSum);
        vitals_.lipBasaltFrac = float(lipW / wSum);
        vitals_.co2OutgasRate = float((magmaW * 1.15 + arcRiftW * 0.85) / wSum);
        vitals_.silicateWeathering = float(weatherSum / wSum);
        vitals_.lakeFraction = float(lakeW / wSum);
        vitals_.seaLevelShiftKm = seaLevelOffset;
    }
}

void CpuBackend::requestPlanetVitals() {
    updateVitals(lastSeaLevelOffset_);
}

float CpuBackend::sampleStormLut(float u, float v, float t) const {
    float su = u + t * (0.25f / 14.0f);
    su -= std::floor(su);
    int x = int(su * float(kStormLutW)) & (kStormLutW - 1);
    int y = std::clamp(int(v * float(kStormLutH)), 0, kStormLutH - 1);
    return stormNoiseLut_[size_t(y) * size_t(kStormLutW) + size_t(x)];
}

bool CpuBackend::initDevice(const char* title, int width, int height, bool fullscreen,
                            PresentModePref presentMode, bool /*enableValidation*/) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "[Lithos][CPU] SDL_Init(VIDEO) failed: %s\n", SDL_GetError());
        return false;
    }

    window_ = SDL_CreateWindow(title, width, height, SDL_WINDOW_RESIZABLE);
    if (!window_) {
        std::fprintf(stderr, "[Lithos][CPU] SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return false;
    }

    // Try default SDL renderer first, then force pure software renderer
    sdlRenderer_ = SDL_CreateRenderer(window_, nullptr);
    if (!sdlRenderer_) {
        std::fprintf(stderr, "[Lithos][CPU] Default SDL_Renderer failed (%s); retrying software...\n", SDL_GetError());
        sdlRenderer_ = SDL_CreateRenderer(window_, "software");
    }
    if (!sdlRenderer_) {
        std::fprintf(stderr, "[Lithos][CPU] Software SDL_Renderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(window_);
        window_ = nullptr;
        SDL_Quit();
        return false;
    }

    const char* rName = SDL_GetRendererName(sdlRenderer_);
    numThreads_ = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    startThreadPool(numThreads_);
    buildStaticLuts();
    driverName_ = std::string("CPU (") + std::to_string(numThreads_) + "T, " + (rName ? rName : "sw") + ")";
    std::printf("[Lithos][CPU] Initialized %s | video=%s\n",
                driverName_.c_str(),
                SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "unknown");

    fontAtlas_ = FontAtlasData::build();
    hudCmds_.reserve(4096);
    setPresentMode(presentMode);
    if (fullscreen) setFullscreen(true);
    return true;
}

void CpuBackend::shutdown() {
    tectonicWorker_.shutdown();
    stopThreadPool();
    releaseSimPool();
    if (fbTex_) { SDL_DestroyTexture(fbTex_); fbTex_ = nullptr; }
    if (sdlRenderer_) { SDL_DestroyRenderer(sdlRenderer_); sdlRenderer_ = nullptr; }
    if (window_) { SDL_DestroyWindow(window_); window_ = nullptr; SDL_Quit(); }
    std::vector<uint32_t>().swap(framebuffer_);
    fbW_ = fbH_ = 0;
    simInitialized_ = false;
}

void CpuBackend::drawableSize(int& outW, int& outH) const {
    if (!window_) { outW = outH = 1; return; }
    SDL_GetWindowSize(window_, &outW, &outH);
    outW = std::max(1, outW);
    outH = std::max(1, outH);
}

bool CpuBackend::setFullscreen(bool fullscreen) {
    if (!window_) return false;
    return SDL_SetWindowFullscreen(window_, fullscreen);
}

PresentModePref CpuBackend::setPresentMode(PresentModePref requested) {
    if (!sdlRenderer_) return PresentModePref::VSync;
    int vsync = (requested == PresentModePref::Immediate) ? 0 : 1;
    SDL_SetRenderVSync(sdlRenderer_, vsync);
    return (vsync == 0) ? PresentModePref::Immediate : PresentModePref::VSync;
}

void CpuBackend::setWorldBlueprint(const WorldBlueprint* blueprint) {
    blueprint_ = blueprint;
}

void CpuBackend::releaseSimPool() {
    auto releaseVec = [](std::vector<Vec4f>& v) { std::vector<Vec4f>().swap(v); };
    releaseVec(crust_);
    releaseVec(tectonic_);
    releaseVec(mantle_);
    releaseVec(atmo_);
    releaseVec(climate_);
    releaseVec(cloud_);
    releaseVec(flora_);
    releaseVec(hazard_);
    releaseVec(hydro_);
    releaseVec(province_);
    releaseVec(ocean_);
    releaseVec(normalBiome_);
    releaseVec(scratchA_);
    releaseVec(scratchB_);
    releaseVec(scratchC_);
    releaseVec(scratchD_);
}

void CpuBackend::ensureCloudBuffer() {
    const size_t n = size_t(gridW_) * size_t(gridH_);
    const size_t target = fullWeatherEnabled_ ? n : 1u;
    if (cloud_.size() != target) {
        cloud_.assign(target, Vec4f{});
    }
}

bool CpuBackend::allocateSim() {
    const size_t n = size_t(gridW_) * size_t(gridH_);
    try {
        crust_.assign(n, Vec4f{});
        tectonic_.assign(n, Vec4f{});
        mantle_.assign(n, Vec4f{});
        atmo_.assign(n, Vec4f{});
        climate_.assign(n, Vec4f{});
        cloud_.assign(fullWeatherEnabled_ ? n : 1u, Vec4f{});
        flora_.assign(n, Vec4f{});
        hazard_.assign(n, Vec4f{});
        hydro_.assign(n, Vec4f{});
        province_.assign(n, Vec4f{});
        ocean_.assign(n, Vec4f{});
        normalBiome_.assign(n, Vec4f{});
        scratchA_.assign(n, Vec4f{});
        scratchB_.assign(n, Vec4f{});
        scratchC_.assign(n, Vec4f{});
        scratchD_.assign(n, Vec4f{});
    } catch (const std::bad_alloc&) {
        releaseSimPool();
        return false;
    }
    sliceCols_.assign(kSliceSamples, GpuSliceColumn{});
    eventQueue_.clear();
    naturalEventCooldown_ = 4.0f;
    vitals_ = PlanetVitals{};
    buildStaticLuts();
    rebuildLatLut();
    return true;
}

void CpuBackend::generatePlates(uint32_t seed) {
    std::mt19937 rng(seed ^ 0xA5A53C3Cu);
    std::uniform_real_distribution<float> dist01(0.0f, 1.0f);
    std::uniform_int_distribution<uint32_t> distCount(12, 16);
    numPlates_ = distCount(rng);
    plates_.assign(kMaxPlates, GpuPlate{});
    for (uint32_t i = 0; i < numPlates_; ++i) {
        GpuPlate& p = plates_[i];
        float u = (float(i) + 0.15f + 0.7f * dist01(rng)) / float(numPlates_);
        u = std::fmod(u + 0.13f * dist01(rng), 1.0f);
        float v = 0.10f + 0.80f * dist01(rng);
        bool cont = (dist01(rng) < 0.44f);
        float ang = dist01(rng) * 6.2831853f;
        float spd = 0.010f + 0.018f * dist01(rng);
        p.seedU = u; p.seedV = v;
        p.velU = std::cos(ang) * spd; p.velV = std::sin(ang) * spd;
        p.density = cont ? (2.68f + 0.12f * dist01(rng)) : (3.12f + 0.18f * dist01(rng));
        p.continentalBias = cont ? (0.58f + 0.34f * dist01(rng)) : (0.12f + 0.25f * dist01(rng));
        p.mantleDrag = 0.85f + 0.30f * dist01(rng);
        p.isContinental = cont ? 1.0f : 0.0f;
        float hue = std::fmod(float(i) * 0.6180339f + dist01(rng) * 0.06f, 1.0f);
        hsvToRgbCpu(hue, cont ? 0.46f : 0.52f, cont ? 0.72f : 0.52f, p.colorR, p.colorG, p.colorB);
    }
}

bool CpuBackend::initSim(uint32_t gridW, uint32_t gridH, uint32_t seed) {
    gridW_ = gridW;
    gridH_ = gridH;
    if (!allocateSim()) return false;
    tectonicWorker_.start();
    regenerate(seed, ClimateParams{});
    simInitialized_ = true;
    return true;
}

bool CpuBackend::resize(uint32_t gridW, uint32_t gridH, uint32_t seed, const ClimateParams& climate) {
    tectonicWorker_.invalidate();
    telemetry_.valid = false;
    const uint32_t prevW = gridW_;
    const uint32_t prevH = gridH_;
    releaseSimPool();
    gridW_ = gridW;
    gridH_ = gridH;
    if (!allocateSim()) {
        std::fprintf(stderr, "[Lithos][CPU] Resize to %ux%u failed (out of RAM); restoring %ux%u.\n",
                     gridW, gridH, prevW, prevH);
        gridW_ = prevW;
        gridH_ = prevH;
        if (allocateSim()) {
            regenerate(seed, climate);
            simInitialized_ = true;
        } else {
            simInitialized_ = false;
        }
        return false;
    }
    regenerate(seed, climate);
    simInitialized_ = true;
    return true;
}

void CpuBackend::regenerate(uint32_t seed, const ClimateParams& climate) {
    tectonicWorker_.invalidate();
    ensureCloudBuffer();
    worldSeed_ = seed;
    splitAccumMa_ = 0.0f;
    splitCount_ = 0;
    platePhase_.assign(kMaxPlates, 0.0f);
    const bool useBp = (blueprint_ != nullptr && blueprint_->active && blueprint_->numPlates() > 0);
    const bool useEraDetail = (useBp && blueprint_->hasEraDetail());
    if (useBp) {
        numPlates_ = std::min(blueprint_->numPlates(), kMaxPlates);
        plates_.assign(kMaxPlates, GpuPlate{});
        for (uint32_t i = 0; i < numPlates_; ++i) {
            plates_[i] = blueprint_->plates()[i];
        }
    } else {
        generatePlates(seed);
    }
    const int W = int(gridW_), H = int(gridH_);
    const float co2 = climate.greenhouseCO2;
    const bool useCloud = (fullWeatherEnabled_ && cloud_.size() == size_t(W) * size_t(H));
    if (!useCloud && !cloud_.empty()) cloud_[0] = {};

    parallelRows(H, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float v = (float(y) + 0.5f) / float(H);
            int bpY = std::clamp(int(v * float(kBlueprintH)), 0, int(kBlueprintH) - 1);
            for (int x = 0; x < W; ++x) {
                float u = (float(x) + 0.5f) / float(W);
                size_t idx = size_t(y) * size_t(W) + size_t(x);

                uint32_t bestId = 0, secondId = 0;
                float bestDist = 1e9f, secondDist = 1e9f;
                float edgeDist = 0.08f;
                float bMask = 0.0f;
                float hotspotBoost = 0.0f;

                if (useBp) {
                    int bpX = int(u * float(kBlueprintW)) & int(kBlueprintW - 1u);
                    size_t bi = size_t(bpY) * size_t(kBlueprintW) + size_t(bpX);
                    bestId = std::min<uint32_t>(blueprint_->plateIds()[bi], numPlates_ - 1u);
                    bMask = blueprint_->borderMask()[bi] ? 0.92f : 0.0f;
                    // Check small radius around bp cell for smooth boundary stress & neighbor plate
                    secondId = bestId;
                    for (int dy = -3; dy <= 3 && secondId == bestId; ++dy) {
                        int yy = std::clamp(bpY + dy, 0, int(kBlueprintH) - 1);
                        for (int dx = -3; dx <= 3; ++dx) {
                            int xx = (bpX + dx + int(kBlueprintW)) & int(kBlueprintW - 1u);
                            uint32_t nb = std::min<uint32_t>(blueprint_->plateIds()[size_t(yy) * kBlueprintW + size_t(xx)], numPlates_ - 1u);
                            if (nb != bestId) {
                                secondId = nb;
                                float d = std::hypot(float(dx), float(dy)) / 4.25f;
                                bMask = std::max(bMask, clampf(1.0f - d, 0.0f, 1.0f) * 0.85f);
                                break;
                            }
                        }
                    }
                    edgeDist = (1.0f - bMask) * 0.14f;
                    hotspotBoost = float(blueprint_->hotspotField()[bi]) / 255.0f;
                } else {
                    float warpX = (periodicFbm(u + 0.17f, v + 0.31f, 6.0f, seed + 17u) - 0.5f) * 0.085f;
                    float warpY = (periodicFbm(u + 0.63f, v + 0.09f, 6.0f, seed + 53u) - 0.5f) * 0.065f;
                    float wux = fractf(u + warpX + 1.0f);
                    float wvy = clampf(v + warpY, 0.001f, 0.999f);

                    for (uint32_t i = 0; i < numPlates_; ++i) {
                        float d = sphereWrapDist(wux, wvy, plates_[i].seedU, plates_[i].seedV);
                        if (d < bestDist) {
                            secondDist = bestDist; secondId = bestId;
                            bestDist = d; bestId = i;
                        } else if (d < secondDist) {
                            secondDist = d; secondId = i;
                        }
                    }
                    edgeDist = secondDist - bestDist;
                    bMask = std::exp(-edgeDist * 52.0f);
                }

                const GpuPlate& pA = plates_[bestId];
                const GpuPlate& pB = plates_[secondId];
                float du = pB.seedU - pA.seedU; du -= std::floor(du + 0.5f);
                float nx = du * 2.0f, ny = pB.seedV - pA.seedV;
                float nl = std::max(std::hypot(nx, ny), 1e-4f);
                nx /= nl; ny /= nl;
                float conv = (secondId == bestId) ? 0.0f : ((pA.velU - pB.velU) * nx + (pA.velV - pB.velV) * ny) * 40.0f;

                float contNoise = periodicFbm(u, v, 6.0f, seed + 211u);
                float detailNoise = periodicFbm(u, v, 24.0f, seed + 409u);
                float ridgeNoise = 1.0f - std::abs(periodicFbm(u, v, 16.0f, seed + 701u) * 2.0f - 1.0f);
                float lat = std::abs(v - 0.5f) * 2.0f;

                float cwU1 = (periodicFbm(u + 0.11f, v + 0.43f, 6.0f, seed + 307u) - 0.5f) * 0.095f;
                float cwV1 = (periodicFbm(u + 0.71f, v + 0.19f, 6.0f, seed + 613u) - 0.5f) * 0.070f;
                float cu1 = fractf(u + cwU1 + 1.0f);
                float cv1 = clampf(v + cwV1, 0.002f, 0.998f);
                float cwU2 = (periodicFbm(cu1 + 0.29f, cv1 + 0.67f, 12.0f, seed + 811u) - 0.5f) * 0.042f;
                float cwV2 = (periodicFbm(cu1 + 0.83f, cv1 + 0.13f, 12.0f, seed + 947u) - 0.5f) * 0.032f;
                float cu = fractf(cu1 + cwU2 + 1.0f);
                float cv = clampf(cv1 + cwV2, 0.002f, 0.998f);
                float cratonMacro = periodicFbm(cu, cv, 6.0f, seed + 211u);
                float cratonCluster = periodicFbm(fractf(cu + 0.37f), clampf(cv + 0.61f - std::floor(cv + 0.61f), 0.002f, 0.998f), 14.0f, seed + 521u);
                float beltRidge = 1.0f - std::abs(periodicFbm(cu, cv, 10.0f, seed + 1301u) * 2.0f - 1.0f);
                float arcSplinter = (conv > 0.06f && pA.isContinental < 0.5f)
                    ? bMask * clampf(conv, 0.0f, 1.4f) * (0.14f + 0.18f * ridgeNoise)
                    : 0.0f;

                float contScore = pA.continentalBias * 0.38f + cratonMacro * 0.44f + cratonCluster * 0.22f + (beltRidge - 0.5f) * 0.14f + (detailNoise - 0.5f) * 0.14f - 0.15f + arcSplinter;
                if (useBp) {
                    contScore = (pA.isContinental > 0.5f ? 0.72f : 0.18f) + (contNoise - 0.5f) * 0.28f + (detailNoise - 0.5f) * 0.14f;
                }
                contScore += smoothstepf(0.78f, 1.0f, lat) * 0.06f * (detailNoise - 0.40f);

                float contMask = smoothstepf(0.41f, 0.51f, contScore);
                float shelfMask = smoothstepf(0.29f, 0.43f, contScore);
                float sunkenMask = shelfMask * (1.0f - contMask);

                float contThick = contMask * (27.0f + 17.0f * smoothstepf(0.46f, 0.78f, contScore) + 7.5f * ridgeNoise)
                                + sunkenMask * (6.0f + 12.0f * shelfMask);
                float oceanThick = mixf(6.5f + 2.5f * detailNoise, 0.0f, clampf(contMask + sunkenMask * 0.75f, 0.0f, 1.0f));
                float sediment = mixf(0.55f * shelfMask, 0.28f + 0.50f * (1.0f - ridgeNoise), contMask);
                float uplift = 0.0f, magma = 0.0f;
                float stress = bMask * clampf(std::abs(conv) * 0.65f, 0.0f, 1.0f);

                if (conv > 0.05f) {
                    if (pA.isContinental > 0.5f && pB.isContinental > 0.5f) {
                        contThick += bMask * clampf(conv, 0.0f, 1.8f) * (10.0f + 12.0f * ridgeNoise);
                        uplift = bMask * clampf(conv, 0.0f, 1.5f) * 0.85f;
                        magma = bMask * 0.25f;
                    } else {
                        uplift = -bMask * clampf(conv, 0.0f, 1.5f) * 0.75f;
                        magma = bMask * clampf(conv, 0.0f, 1.5f) * 0.75f;
                        if (pA.isContinental > 0.5f) contThick += bMask * 9.0f * ridgeNoise;
                        else oceanThick = std::max(2.2f, oceanThick - bMask * 2.2f);
                    }
                } else if (conv < -0.05f) {
                    float d = clampf(-conv, 0.0f, 1.6f);
                    oceanThick = std::max(2.4f, oceanThick - bMask * d * 2.4f);
                    magma = bMask * d * 0.85f;
                    uplift = bMask * d * 0.25f;
                }

                float plume = periodicFbm(u + 0.41f, v + 0.73f, 8.0f, seed + 997u);
                float mHeat = smoothstepf(0.68f, 0.88f, plume) * (useBp ? 0.35f : 0.92f) + magma * 0.45f + hotspotBoost * 1.15f;
                if (hotspotBoost > 0.15f) {
                    magma = clampf(magma + hotspotBoost * 0.85f, 0.0f, 1.4f);
                    contThick += hotspotBoost * 8.0f;
                    uplift += hotspotBoost * 0.35f;
                }
                float lithoT = clampf(0.28f + 0.55f * mHeat + (1.0f - contMask) * 0.12f, 0.0f, 1.0f);
                if (!useBp) {
                    float crackNet = smoothstepf(0.40f, 0.78f, ridgeNoise);
                    mHeat = clampf(0.74f + 0.24f * plume + 0.18f * (1.0f - contMask), 0.72f, 1.15f);
                    lithoT = clampf(0.84f + 0.14f * (1.0f - contMask) + 0.08f * crackNet, 0.80f, 1.0f);
                    magma = clampf(std::max(magma, 0.48f + 0.58f * crackNet * (1.0f - contMask * 0.55f) + 0.25f * bMask), 0.38f, 1.38f);
                }
                float age = mixf(clampf(edgeDist * 5.2f + detailNoise * 0.15f, 0.02f, 0.98f), 0.75f, contMask);
                if (conv < -0.05f) age *= smoothstepf(0.0f, 0.09f, edgeDist);

                float fractPhase = (v - 0.5f) * 28.0f + std::sin(u * kPi * 2.0f) * 1.2f + (periodicFbm(u, v, 8.0f, seed + 619u) - 0.5f) * 2.8f;
                float fractDist = std::abs(fractf(fractPhase) - 0.5f);
                float fractureSeam = std::exp(-fractDist * fractDist * 46.0f) * (1.0f - contMask);
                float seamountRaw = periodicFbm(u + 0.19f, v + 0.57f, 18.0f, seed + 911u);
                float seamountPeak = std::pow(clampf((seamountRaw - 0.62f) / 0.38f, 0.0f, 1.0f), 1.65f);
                float guyotCap = mixf(2.35f, 1.45f, age);
                float seamountRelief = std::min(seamountPeak * 2.65f, guyotCap) * (1.0f - clampf(contMask + sunkenMask * 0.6f, 0.0f, 1.0f));
                float abyssHills = (1.0f - std::abs(periodicFbm(u, v, 32.0f, seed + 1217u) * 2.0f - 1.0f)) * 0.44f * (1.0f - contMask);

                float cElev = (contThick * (3.32f - 2.72f) / 3.32f) - 4.45f + sediment * 0.48f;
                float oElev = oceanCoolingElevKm(age) + (oceanThick - 6.5f) * 0.35f + sediment * 0.22f
                            + abyssHills + seamountRelief - fractureSeam * 0.72f;
                float elev = clampf(mixf(oElev, cElev, clampf(contMask + sunkenMask * 0.92f, 0.0f, 1.0f)), -10.5f, 8.8f);
                if (conv > 0.05f && pA.isContinental < 0.5f) elev -= bMask * clampf(conv, 0.0f, 1.4f) * 3.9f;
                if (conv < -0.05f && contMask < 0.5f) {
                    float ridgeGain = bMask * clampf(-conv, 0.0f, 1.4f) * 1.85f;
                    float axialValley = std::exp(-edgeDist * edgeDist * 6400.0f) * clampf(-conv, 0.0f, 1.4f) * 0.88f;
                    elev += ridgeGain - axialValley;
                }
                elev = clampf(elev + (detailNoise - 0.5f) * mixf(0.65f, 1.35f, contMask), -10.5f, 8.8f);

                float eraIce = -1.0f;
                float eraMoist = -1.0f;
                if (useEraDetail) {
                    Vec4f ed = sampleEraDetailBilinear(blueprint_->eraDetailRgba(), u, v);
                    if (ed.w > 0.002f) {
                        float baseEraElev = ed.x * 18.0f - 9.5f;
                        float ridgeAdd = ed.y * (0.45f + 0.55f * ridgeNoise) * 1.15f;
                        elev = clampf(baseEraElev + (detailNoise - 0.5f) * 0.45f + ridgeAdd * 0.35f, -10.5f, 8.8f);
                        if (elev >= -0.05f) {
                            contMask = smoothstepf(-0.35f, 0.35f, elev);
                            contThick = clampf(26.0f + std::max(0.0f, elev) * 5.2f + ed.y * 12.0f, 18.0f, 72.0f);
                            oceanThick = mixf(6.5f, 0.0f, contMask);
                            sediment = clampf(0.28f + 0.55f * (1.0f - ed.y) * smoothstepf(2.5f, 0.0f, elev), 0.05f, 1.4f);
                        } else if (elev >= -2.1f && pA.isContinental > 0.5f) {
                            float snk = clampf((elev + 2.1f) / 2.05f, 0.0f, 1.0f);
                            contMask = 0.25f * snk;
                            contThick = clampf(5.0f + snk * 13.0f, 4.5f, 19.0f);
                            oceanThick = mixf(5.8f, 1.8f, snk);
                            sediment = clampf(0.45f + 0.45f * snk, 0.2f, 1.1f);
                        } else {
                            contMask = 0.0f;
                            contThick = 0.0f;
                            oceanThick = clampf(6.5f + elev * 0.25f, 3.0f, 9.5f);
                            sediment = clampf(0.45f * smoothstepf(-2.8f, -0.2f, elev), 0.0f, 0.85f);
                        }
                        eraIce = ed.z;
                        eraMoist = clampf((ed.w * 255.0f - 1.0f) / 254.0f, 0.02f, 1.0f);
                    }
                }

                float sLat = (v - 0.5f) * kPi;
                float absLatDeg = std::abs(sLat) * (180.0f / kPi);
                float windU = -std::cos(absLatDeg * 0.05235988f * 3.0f) * 0.55f;
                float windV = -std::sin(sLat * 6.0f) * 0.22f;
                float pressure = 0.5f + 0.16f * std::cos(absLatDeg * (kPi / 30.0f)) + (contNoise - 0.5f) * 0.08f;
                float moisture = (eraMoist >= 0.0f)
                    ? eraMoist
                    : (mixf(0.72f, 0.38f, contMask) * (0.45f + 0.55f * std::cos(sLat * 1.2f)));
                float baseTemp = 30.0f * std::cos(sLat * 1.08f) - 18.0f * std::pow(std::abs(std::sin(sLat)), 2.2f) + 9.5f * std::log(std::max(0.15f, co2));
                float surfTemp = baseTemp - std::max(0.0f, elev) * 6.4f;
                float precip = (eraMoist >= 0.0f)
                    ? clampf(eraMoist, 0.02f, 1.0f)
                    : clampf(moisture * (0.5f + 0.5f * smoothstepf(-0.2f, 0.8f, std::cos(sLat * 3.0f))), 0.0f, 1.0f);
                float ice = (eraIce >= 0.0f)
                    ? eraIce
                    : (smoothstepf(0.0f, -10.0f, surfTemp) * (0.6f + 0.4f * precip));
                if (elev < -0.1f && surfTemp > -2.5f && eraIce < 0.4f) ice = 0.0f;
                if (!useBp) {
                    surfTemp = clampf(165.0f + 75.0f * lithoT + 35.0f * (1.0f - contMask) - std::max(0.0f, elev) * 4.0f, 155.0f, 290.0f);
                    moisture = clampf(0.96f + 0.24f * detailNoise, 0.90f, 1.28f);
                    precip = 0.0f;
                    ice = 0.0f;
                }
                Vec4f cloudInit{};
                if (useBp && useCloud) {
                    cloudInit.x = clampf(precip * 0.72f + smoothstepf(0.58f, 0.9f, detailNoise) * 0.25f, 0.0f, 1.0f);
                    cloudInit.y = clampf(precip * 0.55f, 0.0f, 1.0f);
                    cloudInit.z = clampf(smoothstepf(0.50f, 0.88f, periodicFbm(u + 0.25f, v + 0.5f, 10.0f, seed + 1423u)) * (0.25f + 0.65f * moisture), 0.0f, 1.0f);
                    cloudInit.w = clampf(std::max(0.0f, precip - 0.72f) * 1.4f, 0.0f, 1.0f);
                }

                crust_[idx] = { contThick, oceanThick, sediment, elev };
                tectonic_[idx] = { float(bestId), stress, uplift, magma };
                mantle_[idx] = { mHeat, lithoT, age, 0.0f };
                atmo_[idx] = { windU, windV, pressure, moisture };
                climate_[idx] = { surfTemp, precip, ice, 0.0f };
                if (useCloud) cloud_[idx] = cloudInit;
            }
        }
    });

    std::fill(hazard_.begin(), hazard_.end(), Vec4f{});
    lastSeaLevelOffset_ = climate.seaLevelOffset;
    seedHydroFromClimate(climate.seaLevelOffset);
    seedFloraFromClimate(climate.seaLevelOffset);
    seedProvinceFromBlueprint();
    seedOceanFromClimate(climate.seaLevelOffset);
    eventQueue_.clear();
    naturalEventCooldown_ = 4.0f;

    SimUniforms u{};
    u.gridW = gridW_; u.gridH = gridH_; u.numPlates = numPlates_; u.seed = seed;
    u.seaLevelOffset = climate.seaLevelOffset;
    u.isGlobe = fullWeatherEnabled_ ? 2.0f : 0.0f;
    refreshVisualCache(u);
    updateSliceSample(u);
    updateVitals(climate.seaLevelOffset);
}

void CpuBackend::applyBrushPass(const SimUniforms& u) {
    const uint32_t rawTool = uint32_t(unpackBrushTool(u.brushTool));
    const uint32_t paintBiomeId = unpackPaintBiome(u.brushTool);
    if (!u.brushActive || rawTool == 0u) return;
    const int W = int(gridW_), H = int(gridH_);
    const float r = std::max(0.008f, u.brushRadius);
    const float signDir = (u.shiftHeld > 0.5f) ? -1.0f : 1.0f;
    const bool useCloud = (fullWeatherEnabled_ && cloud_.size() == size_t(W) * size_t(H));

    auto& cc = crust_;    auto& tc = tectonic_; auto& mc = mantle_;
    auto& ac = atmo_;     auto& lc = climate_;  auto& cl = cloud_;
    auto& fc = flora_;    auto& hc = hazard_;   auto& hy = hydro_;
    auto& pv = province_;

    const float bLat = (u.brushV - 0.5f) * kPi;
    const float corSign = (bLat >= 0.0f) ? -1.0f : 1.0f;

    parallelRows(H, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float v = (float(y) + 0.5f) / float(H);
            float dv = v - u.brushV;
            if (std::abs(dv) > r * 1.15f) continue;
            for (int x = 0; x < W; ++x) {
                float uPos = (float(x) + 0.5f) / float(W);
                float dist = sphereWrapDist(uPos, v, u.brushU, u.brushV);
                if (dist >= r) continue;

                float t = 1.0f - dist / r;
                float falloff = t * t * (3.0f - 2.0f * t);
                float str = u.brushStrength * falloff;
                size_t i = size_t(y) * size_t(W) + size_t(x);

                switch (rawTool) {
                    case 1u: // Raise Crust
                        cc[i].x = clampf(cc[i].x + str * 2.8f * signDir, 0.0f, 72.0f);
                        cc[i].w = clampf(cc[i].w + str * 0.55f * signDir, -10.5f, 9.0f);
                        tc[i].z = clampf(tc[i].z + str * 0.25f * signDir, -1.0f, 1.0f);
                        break;
                    case 2u: // Carve Trench
                        cc[i].x = std::max(0.0f, cc[i].x - str * 3.2f);
                        cc[i].y = clampf(cc[i].y + str * 0.6f, 2.0f, 10.0f);
                        cc[i].w = clampf(cc[i].w - str * 0.72f, -10.8f, 9.0f);
                        tc[i].z = clampf(tc[i].z - str * 0.4f, -1.0f, 1.0f);
                        fc[i].x *= (1.0f - str * 0.5f);
                        break;
                    case 3u: // Craton
                        cc[i].x = mixf(cc[i].x, 42.0f, str * 0.35f);
                        cc[i].z = std::max(cc[i].z, 0.5f * falloff);
                        cc[i].w = mixf(cc[i].w, 1.15f, str * 0.3f);
                        tc[i].y *= (1.0f - str * 0.4f);
                        break;
                    case 4u: // Hotspot
                        mc[i].x = clampf(mc[i].x + str * 0.45f, 0.0f, 1.5f);
                        mc[i].y = clampf(mc[i].y + str * 0.28f, 0.0f, 1.2f);
                        tc[i].w = clampf(tc[i].w + str * 0.55f, 0.0f, 1.5f);
                        mc[i].w = clampf(mc[i].w + str * 0.35f, 0.0f, 1.2f);
                        cc[i].w = clampf(cc[i].w + str * 0.28f, -10.5f, 9.2f);
                        break;
                    case 5u: // Storm/Rain
                        ac[i].w = clampf(ac[i].w + str * 0.55f * signDir, 0.0f, 1.5f);
                        ac[i].z = clampf(ac[i].z - str * 0.14f * signDir, 0.1f, 0.9f);
                        lc[i].y = clampf(lc[i].y + str * 0.35f * signDir, 0.0f, 1.0f);
                        break;
                    case 6u: // Heat/Cool
                        lc[i].x = clampf(lc[i].x + str * 9.0f * signDir, -65.0f, 60.0f);
                        mc[i].y = clampf(mc[i].y + str * 0.12f * signDir, 0.0f, 1.2f);
                        break;
                    case 7u: // Glacier
                        lc[i].z = clampf(lc[i].z + str * 0.45f * signDir, 0.0f, 1.0f);
                        lc[i].x = clampf(lc[i].x - str * 4.5f * signDir, -65.0f, 60.0f);
                        if (signDir > 0.0f) fc[i].x *= (1.0f - str * 0.35f);
                        break;
                    case 8u: // Plate Push
                        ac[i].x = clampf(ac[i].x + u.brushDeltaU * str * 14.0f, -1.2f, 1.2f);
                        ac[i].y = clampf(ac[i].y + u.brushDeltaV * str * 14.0f, -1.2f, 1.2f);
                        tc[i].y = clampf(tc[i].y + str * 0.22f, 0.0f, 1.2f);
                        break;
                    case 9u: // Manual Volcanic Eruption + Ash Plume
                        hc[i].w = clampf(hc[i].w + str * 0.95f, 0.0f, 1.25f);
                        hc[i].x = clampf(hc[i].x + str * 0.42f, 0.0f, 1.5f);
                        tc[i].w = clampf(tc[i].w + str * 0.78f, 0.0f, 1.5f);
                        mc[i].x = clampf(mc[i].x + str * 0.38f, 0.0f, 1.5f);
                        fc[i].z = clampf(fc[i].z + str * 0.65f, 0.0f, 1.0f); // ash blanket
                        fc[i].w = clampf(fc[i].w + str * 0.50f, 0.0f, 1.0f); // burn scar
                        fc[i].x *= (1.0f - str * 0.45f);
                        break;
                    case 10u: { // Manual Earthquake + Fault Rupture (+ Tsunami if offshore)
                        hc[i].x = clampf(hc[i].x + str * 1.15f, 0.0f, 1.5f);
                        mc[i].w = clampf(mc[i].w + str * 0.95f, 0.0f, 1.3f);
                        tc[i].y = clampf(tc[i].y + str * 0.40f, 0.0f, 1.4f);
                        fc[i].w = clampf(fc[i].w + str * 0.18f, 0.0f, 1.0f);
                        if (cc[i].w - u.seaLevelOffset < -0.15f) {
                            hc[i].y = clampf(hc[i].y + str * 0.85f, -1.0f, 1.5f);
                        }
                        break;
                    }
                    case 11u: // Manual Tsunami / Surge Wave
                        if (cc[i].w - u.seaLevelOffset < 0.35f) {
                            hc[i].y = clampf(hc[i].y + str * 1.15f, -1.0f, 1.5f);
                        }
                        break;
                    case 12u: { // Manual Hurricane / Cyclone Vortex
                        float du = uPos - u.brushU; du -= std::floor(du + 0.5f);
                        float rx = du * 2.0f * std::max(0.22f, std::cos(v * kPi - kPi * 0.5f));
                        float ry = v - u.brushV;
                        float rl = std::max(0.002f, std::hypot(rx, ry));
                        float tx = -ry / rl * corSign;
                        float ty =  rx / rl * corSign;
                        hc[i].z = clampf(hc[i].z + str * 0.92f, 0.0f, 1.25f);
                        ac[i].x = clampf(mixf(ac[i].x, tx * 1.15f, str * 0.65f), -1.4f, 1.4f);
                        ac[i].y = clampf(mixf(ac[i].y, ty * 1.15f, str * 0.65f), -1.4f, 1.4f);
                        ac[i].z = clampf(ac[i].z - str * 0.30f, 0.06f, 0.9f);
                        ac[i].w = clampf(ac[i].w + str * 0.55f, 0.0f, 1.5f);
                        if (useCloud) {
                            cl[i].y = clampf(cl[i].y + str * 0.65f, 0.0f, 1.0f);
                            cl[i].w = clampf(cl[i].w + str * 0.75f, 0.0f, 1.0f);
                        }
                        if (cc[i].w - u.seaLevelOffset < 0.25f) {
                            hc[i].y = clampf(hc[i].y + str * 0.28f, -1.0f, 1.5f);
                        }
                        break;
                    }
                    case 13u: { // Mountain Builder (ridged orogenic uplift + lapse cooling + alpine snowline)
                        float n1 = periodicFbm(uPos, v, 32.0f, u.seed + 511u);
                        float ridge = 1.0f - std::abs(n1 * 2.0f - 1.0f);
                        float lift = str * (0.45f + 0.85f * ridge) * signDir;
                        cc[i].x = clampf(cc[i].x + lift * 4.5f, 0.0f, 72.0f);
                        cc[i].w = clampf(cc[i].w + lift * 1.15f, -10.5f, 9.0f);
                        tc[i].z = clampf(tc[i].z + str * 0.45f * signDir, -1.0f, 1.0f);
                        if (signDir > 0.0f) {
                            lc[i].x = clampf(lc[i].x - lift * 3.8f, -65.0f, 60.0f);
                            float elevRel = cc[i].w - u.seaLevelOffset;
                            if (elevRel > 3.6f) lc[i].z = clampf(lc[i].z + str * 0.35f, 0.0f, 1.0f);
                            fc[i].x *= (1.0f - smoothstepf(2.4f, 4.4f, elevRel) * str * 0.6f);
                        }
                        break;
                    }
                    case 14u: { // Rainforest Builder (humidify, warm cold zones, dense lush canopy + wet soil)
                        float wStr = clampf(str * 0.72f, 0.0f, 1.0f);
                        if (cc[i].w - u.seaLevelOffset < 0.12f && signDir > 0.0f) {
                            cc[i].x = mixf(cc[i].x, 28.0f, wStr * 0.45f);
                            cc[i].w = mixf(cc[i].w, u.seaLevelOffset + 0.25f, wStr * 0.45f);
                        }
                        if (signDir > 0.0f) {
                            ac[i].w = clampf(mixf(ac[i].w, 1.05f, wStr * 0.65f), 0.0f, 1.5f);
                            lc[i].y = clampf(mixf(lc[i].y, 0.94f, wStr * 0.75f), 0.0f, 1.0f);
                            lc[i].x = clampf(mixf(lc[i].x, std::max(lc[i].x, 26.0f), wStr * 0.55f), -65.0f, 60.0f);
                            lc[i].z = std::max(0.0f, lc[i].z - wStr * 0.65f);
                            hy[i].y = clampf(mixf(hy[i].y, 0.92f, wStr * 0.7f), 0.0f, 1.0f);
                            hy[i].z = clampf(mixf(hy[i].z, 0.88f, wStr * 0.65f), 0.0f, 1.0f);
                            fc[i].x = clampf(mixf(fc[i].x, 0.99f, wStr * 0.80f), 0.0f, 1.0f);
                            fc[i].y = clampf(mixf(fc[i].y, 0.98f, wStr * 0.80f), 0.0f, 1.0f);
                            fc[i].z *= (1.0f - wStr * 0.65f);
                            fc[i].w *= (1.0f - wStr * 0.55f);
                        } else {
                            fc[i].x *= (1.0f - wStr * 0.65f);
                            lc[i].y = std::max(0.02f, lc[i].y - wStr * 0.55f);
                            hy[i].z = std::max(0.0f, hy[i].z - wStr * 0.55f);
                        }
                        break;
                    }
                    case 15u: { // Biome Painter (steer crust/climate/flora/hydro toward target Earth biome)
                        const BiomeSpec& bs = kBiomeSpecs[paintBiomeId];
                        float pStr = clampf(str * 0.68f, 0.0f, 1.0f);
                        float targetElev = u.seaLevelOffset + bs.targetElevKm;
                        cc[i].w = mixf(cc[i].w, targetElev, pStr * 0.55f);
                        if (!bs.isAquatic) {
                            cc[i].x = mixf(cc[i].x, clampf(26.0f + std::max(0.0f, bs.targetElevKm) * 5.0f, 18.0f, 70.0f), pStr * 0.55f);
                        } else if (paintBiomeId != 21u) {
                            cc[i].x = mixf(cc[i].x, 0.0f, pStr * 0.55f);
                            cc[i].y = mixf(cc[i].y, 6.2f, pStr * 0.55f);
                        }
                        lc[i].x = mixf(lc[i].x, bs.targetTempC, pStr * 0.65f);
                        lc[i].y = mixf(lc[i].y, bs.targetMoist, pStr * 0.72f);
                        lc[i].z = mixf(lc[i].z, bs.targetIce, pStr * 0.72f);
                        ac[i].w = mixf(ac[i].w, bs.targetMoist * 1.1f, pStr * 0.65f);
                        fc[i].x = mixf(fc[i].x, bs.canopy, pStr * 0.78f);
                        fc[i].y = mixf(fc[i].y, clampf(bs.targetMoist * 0.85f + 0.15f, 0.0f, 1.0f), pStr * 0.75f);
                        fc[i].z *= (1.0f - pStr * 0.5f);
                        hy[i].y = mixf(hy[i].y, bs.targetMoist, pStr * 0.70f);
                        hy[i].z = mixf(hy[i].z, bs.targetWet, pStr * 0.72f);
                        if (paintBiomeId == 20u || paintBiomeId == 21u) {
                            hy[i].x = clampf(mixf(hy[i].x, (paintBiomeId == 21u) ? 0.78f : 0.65f, pStr * 0.75f), 0.0f, 1.5f);
                            lc[i].w = hy[i].x;
                        }
                        break;
                    }
                    case 16u: { // Volcanic Arc Belt
                        if (signDir > 0.0f) {
                            pv[i].x = clampf(pv[i].x + str * 0.75f, 0.0f, 1.0f);
                            pv[i].w = mixf(pv[i].w, 0.05f, str * 0.5f);
                            tc[i].w = clampf(tc[i].w + str * 0.62f, 0.0f, 1.5f);
                            mc[i].x = clampf(mc[i].x + str * 0.35f, 0.0f, 1.4f);
                            float cone = periodicFbm(uPos, v, 28.0f, u.seed + 823u);
                            cc[i].w = clampf(cc[i].w + str * (0.25f + 0.55f * cone), -10.5f, 9.0f);
                            if (cc[i].x > 1.0f) cc[i].x = clampf(cc[i].x + str * 1.4f, 0.0f, 72.0f);
                        } else {
                            pv[i].x = std::max(0.0f, pv[i].x - str * 0.75f);
                        }
                        break;
                    }
                    case 17u: { // Continental Rift Zone (shoulders uplift, graben subsides & thins crust)
                        if (signDir > 0.0f) {
                            float rn = dist / r;
                            pv[i].y = clampf(pv[i].y + str * 0.78f, 0.0f, 1.0f);
                            pv[i].w = mixf(pv[i].w, 0.04f, str * 0.5f);
                            mc[i].x = clampf(mc[i].x + str * 0.42f, 0.0f, 1.4f);
                            tc[i].w = clampf(tc[i].w + str * 0.48f, 0.0f, 1.4f);
                            if (rn < 0.52f) {
                                float graben = (1.0f - rn / 0.52f) * str;
                                cc[i].x = std::max(0.0f, cc[i].x - graben * 4.5f);
                                cc[i].w = clampf(cc[i].w - graben * 0.72f, -10.5f, 9.0f);
                            } else {
                                float shoulder = std::sin(((rn - 0.52f) / 0.48f) * kPi) * str;
                                cc[i].w = clampf(cc[i].w + shoulder * 0.45f, -10.5f, 9.0f);
                            }
                        } else {
                            pv[i].y = std::max(0.0f, pv[i].y - str * 0.75f);
                        }
                        break;
                    }
                    case 18u: { // Large Igneous Province (Flood Basalt Trap Plateau)
                        if (signDir > 0.0f) {
                            pv[i].z = clampf(pv[i].z + str * 2.2f, 0.0f, 6.0f);
                            pv[i].w = mixf(pv[i].w, 0.01f, str * 0.85f); // fresh eruption pulse
                            cc[i].w = clampf(cc[i].w + str * 0.35f, -10.5f, 9.0f);
                            if (cc[i].x > 1.0f) cc[i].x = clampf(cc[i].x + str * 1.8f, 0.0f, 72.0f);
                            else cc[i].y = clampf(cc[i].y + str * 1.2f, 2.0f, 12.0f);
                            tc[i].w = clampf(tc[i].w + str * 0.65f, 0.0f, 1.5f);
                            mc[i].x = clampf(mc[i].x + str * 0.45f, 0.0f, 1.5f);
                            fc[i].z = clampf(fc[i].z + str * 0.25f, 0.0f, 1.0f);
                            hc[i].w = clampf(hc[i].w + str * 0.42f, 0.0f, 1.25f);
                        } else {
                            pv[i].z = std::max(0.0f, pv[i].z - str * 2.5f);
                        }
                        break;
                    }
                    case 19u: { // Sunken Continental Crust (submerged granite plateau / Shift restores ocean basalt)
                        if (signDir > 0.0f) {
                            float targetElev = u.seaLevelOffset - (0.45f + 0.75f * (1.0f - falloff));
                            cc[i].x = mixf(cc[i].x, 14.5f + 3.5f * falloff, str * 0.62f);
                            cc[i].y = mixf(cc[i].y, 1.8f, str * 0.60f);
                            cc[i].z = clampf(mixf(cc[i].z, 0.55f, str * 0.45f), 0.0f, 6.0f);
                            cc[i].w = mixf(cc[i].w, targetElev, str * 0.60f);
                            tc[i].z = clampf(tc[i].z - str * 0.12f, -1.0f, 1.0f);
                            fc[i].x *= (1.0f - str * 0.75f);
                        } else {
                            cc[i].x = std::max(0.0f, cc[i].x - str * 4.5f);
                            cc[i].y = mixf(cc[i].y, 6.8f, str * 0.55f);
                            cc[i].w = mixf(cc[i].w, u.seaLevelOffset - 3.8f, str * 0.55f);
                        }
                        break;
                    }
                    default: break;
                }
            }
        }
    });
}

void CpuBackend::stepGeoPass(const SimUniforms& u) {
    const int W = int(gridW_), H = int(gridH_);
    const float dtGeo = u.dtGeo * u.tectonicScale;
    if (dtGeo <= 1e-6f) return;

    TectonicStepPlan plan = tectonicWorker_.acquirePlan(
        plates_, numPlates_, gridH_, u.dtGeo, u.tectonicScale,
        splitAccumMa_, splitCount_, worldSeed_);

    Vec3f omegas[kMaxPlates]{};
    for (uint32_t i = 0; i < numPlates_; ++i) {
        const GpuPlate& p = plates_[i];
        float lon = (p.seedU - 0.5f) * 2.0f * kPi;
        float lat = (0.5f - p.seedV) * kPi;
        float cl = std::cos(lat), sl = std::sin(lat), cn = std::cos(lon), sn = std::sin(lon);
        Vec3f ps = v3(cl * sn, sl, cl * cn);
        Vec3f vs = v3(cn * (p.velU * 2.0f * cl) + (-sl * sn) * (-p.velV),
                      cl * (-p.velV),
                      (-sn) * (p.velU * 2.0f * cl) + (-sl * cn) * (-p.velV));
        omegas[i] = cross3(ps, vs);
    }

    const bool splitActive = plan.split.active;
    Vec3f splitN3 = v3(1.0f, 0.0f, 0.0f);
    if (splitActive) {
        float sLon = (plan.split.seedU - 0.5f) * 2.0f * kPi;
        float sLat = (0.5f - plan.split.seedV) * kPi;
        Vec3f sEast = v3(std::cos(sLon), 0.0f, -std::sin(sLon));
        Vec3f sNorth = v3(-std::sin(sLat) * std::sin(sLon), std::cos(sLat), -std::sin(sLat) * std::cos(sLon));
        splitN3 = norm3(add3(mul3(sEast, plan.split.normU), mul3(sNorth, -plan.split.normV)));
    }

    auto uvToS = [](float uu, float vv) -> Vec3f {
        float lon = (uu - 0.5f) * 2.0f * kPi;
        float lat = (0.5f - vv) * kPi;
        float cl = std::cos(lat);
        return v3(cl * std::sin(lon), std::sin(lat), cl * std::cos(lon));
    };
    auto sToUV = [](Vec3f p, float& ou, float& ov) {
        p = norm3(p);
        float lon = std::atan2(p.x, p.z);
        float lat = std::asin(clampf(p.y, -1.0f, 1.0f));
        ou = fractf(lon / (2.0f * kPi) + 0.5f + 10.0f);
        ov = clampf(0.5f - lat / kPi, 0.0005f, 0.9995f);
    };

    auto plateSeedVec3Cpu = [](const GpuPlate& pl) -> Vec3f {
        float lon = (pl.seedU - 0.5f) * 2.0f * kPi;
        float lat = (0.5f - pl.seedV) * kPi;
        float cl = std::cos(lat);
        return v3(cl * std::sin(lon), std::sin(lat), cl * std::cos(lon));
    };
    auto findNearestPlateSeedCpu = [&](Vec3f p3, uint32_t numPlates) -> uint32_t {
        uint32_t bestId = 0;
        float bestDot = -2.0f;
        for (uint32_t k = 0; k < numPlates; ++k) {
            Vec3f s3 = plateSeedVec3Cpu(plates_[k]);
            float d = dot3(p3, s3) + 0.035f * std::sin(p3.x * 6.0f + p3.y * 4.0f + float(k * 7u));
            if (d > bestDot) {
                bestDot = d;
                bestId = k;
            }
        }
        return bestId;
    };

    // Stage 1 + 1B: CFL-substepped continuous RK2 advection + monotonic Catmull-Rom + 3x3 Plate-ID Heal
    const float subDt = plan.subDtGeo * u.tectonicScale;
    for (uint32_t sub = 0; sub < plan.substeps; ++sub) {
        const bool applySplitThisSub = (sub == 0u && splitActive);
        {
            const auto& inC = crust_; const auto& inT = tectonic_; const auto& inM = mantle_;
            auto& outC = scratchA_; auto& outM = scratchB_;
            auto& scratchT = scratchC_;
            static constexpr int ox[8] = { 1, -1, 0, 0, 1, -1, 1, -1 };
            static constexpr int oy[8] = { 0, 0, 1, -1, 1, 1, -1, -1 };

            parallelRows(H, [&](int y0, int y1) {
                for (int y = y0; y < y1; ++y) {
                    const float v = (float(y) + 0.5f) / float(H);
                    for (int x = 0; x < W; ++x) {
                        const float uPos = (float(x) + 0.5f) / float(W);
                        const Vec3f p3 = uvToS(uPos, v);
                        const size_t i = size_t(y) * size_t(W) + size_t(x);
                        const Vec4f& tC = inT[i];
                        uint32_t pid = uint32_t(std::clamp(std::lround(tC.x), 0l, long(numPlates_ - 1)));
                        const Vec3f vSelf = cross3(omegas[pid], p3);
                        const bool advect = (subDt > 1e-6f && plates_[pid].avgStress > 0.5f);
                        const float dRot = subDt * 0.85f;
                        Vec3f pSrc = p3;
                        float su = uPos, sv = v;
                        if (advect) {
                            Vec3f pMid = norm3(sub3(p3, mul3(vSelf, 0.5f * dRot)));
                            Vec3f vMid = cross3(omegas[pid], pMid);
                            pSrc = norm3(sub3(p3, mul3(vMid, dRot)));
                            sToUV(pSrc, su, sv);
                        }

                        const Vec4f& curC = inC[i];
                        const Vec4f& curM = inM[i];
                        Vec4f crust = advect ? sampleBicubic(inC, su, sv, W, H) : curC;
                        Vec4f mant  = advect ? sampleBicubic(inM, su, sv, W, H) : curM;

                        uint32_t srcPid = pid;
                        float srcPidF = tC.x;
                        if (advect) {
                            samplePlatePluralityCpu(inT, su, sv, W, H, numPlates_, srcPid, srcPidF);
                        }
                        float newPidF = tC.x;
                        uint32_t newPid = pid;
                        bool onSplitSeam = false;
                        bool justSplit = false;
                        if (applySplitThisSub && pid == plan.split.parentPid && plan.split.childPid < numPlates_) {
                            float sF = plan.split.seedF;
                            float wob = 0.14f * std::sin(p3.x * 5.2f + p3.y * 3.1f + sF * 0.017f) * std::cos(p3.z * 4.7f - p3.x * 2.3f + sF * 0.029f)
                                      + 0.065f * std::sin(p3.y * 9.3f - p3.z * 6.4f + sF * 0.043f) * std::cos(p3.x * 8.1f + p3.z * 5.2f + sF * 0.061f);
                            float side = dot3(p3, splitN3) + wob;
                            if (side > 0.0f) {
                                newPid = plan.split.childPid;
                                newPidF = float(plan.split.childPid);
                            }
                            if (std::abs(side) < 0.042f) {
                                onSplitSeam = true;
                            }
                            justSplit = true;
                        }
                        if (!justSplit && advect) {
                            bool curCont = (curC.x >= 10.0f);
                            bool srcCont = (crust.x >= 10.0f);
                            if (srcCont && !curCont) {
                                // Buoyant continental crust advancing into ocean: continent overrides oceanic lithosphere
                                newPid = srcPid;
                                newPidF = srcPidF;
                            } else if (curCont && srcCont && srcPid != pid) {
                                // Continent-continent collision suture: assign based on proximity to respective plate seeds
                                Vec3f sSelf = plateSeedVec3Cpu(plates_[pid]);
                                Vec3f sSrc  = plateSeedVec3Cpu(plates_[srcPid]);
                                if (dot3(p3, sSrc) > dot3(p3, sSelf)) {
                                    newPid = srcPid;
                                    newPidF = srcPidF;
                                } else {
                                    newPid = pid;
                                    newPidF = tC.x;
                                }
                            } else if (curCont && !srcCont) {
                                // Trailing continental margin vacated into oceanic rift: assign to closest drifting plate seed
                                uint32_t bestPid = findNearestPlateSeedCpu(p3, numPlates_);
                                newPid = bestPid;
                                newPidF = float(bestPid);
                            } else if (srcCont) {
                                // Interior of drifting continent: carries plate ID with it!
                                newPid = srcPid;
                                newPidF = srcPidF;
                            } else {
                                // Oceanic lithosphere: tracks the drifting 3D Euler plate seeds
                                uint32_t bestPid = findNearestPlateSeedCpu(p3, numPlates_);
                                newPid = bestPid;
                                newPidF = float(bestPid);
                            }
                        }

                        const GpuPlate& pA = plates_[newPid];
                        const Vec3f vA = cross3(omegas[newPid], p3);
                        float maxConv = 0, maxDiv = 0, maxShear = 0;
                        bool isB = false, subduct = false, bothCont = false;
                        for (int k = 0; k < 8; ++k) {
                            uint32_t nbPid = uint32_t(std::clamp(std::lround(fetch(inT, x + ox[k], y + oy[k], W, H).x), 0l, long(numPlates_ - 1)));
                            if (nbPid != newPid) {
                                isB = true;
                                const GpuPlate& pB = plates_[nbPid];
                                int nx, ny;
                                wrapSphere(x + ox[k], y + oy[k], W, H, nx, ny);
                                Vec3f pNb = uvToS((float(nx) + 0.5f) / float(W), (float(ny) + 0.5f) / float(H));
                                Vec3f dVec = sub3(pNb, p3);
                                float dl = std::max(1e-5f, std::sqrt(dot3(dVec, dVec)));
                                Vec3f dir = mul3(dVec, 1.0f / dl);
                                Vec3f dv = sub3(vA, cross3(omegas[nbPid], p3));
                                float conv = dot3(dv, dir) * 42.0f;
                                Vec3f perp = sub3(dv, mul3(dir, dot3(dv, dir)));
                                float shear = std::sqrt(dot3(perp, perp)) * 42.0f;
                                maxConv = std::max(maxConv, conv);
                                maxDiv = std::max(maxDiv, -conv);
                                maxShear = std::max(maxShear, shear);
                                if (conv > 0.04f) {
                                    float nbCont = fetch(inC, x + ox[k], y + oy[k], W, H).x;
                                    bool aIsCont = (crust.x >= 10.0f);
                                    bool bIsCont = (nbCont >= 10.0f);
                                    if (aIsCont && bIsCont) bothCont = true;
                                    else if (!aIsCont && (bIsCont || pA.density > pB.density + 0.02f)) subduct = true;
                                }
                            }
                        }

                        float stress = tC.y, uplift = tC.z, magma = tC.w;
                        float seismic = mant.w * std::exp(-std::max(0.02f, subDt * 4.0f));
                        mant.z = clampf(mant.z + subDt * 0.008f, 0.0f, 1.0f);
                        float heatCool = (mant.y > 0.52f) ? 0.14f : 0.012f;
                        mant.x = std::max(0.0f, mant.x - subDt * heatCool);
                        float lithoCool = (mant.y > 0.52f) ? 0.42f : 0.16f;
                        mant.y = mixf(mant.y, 0.24f + 0.54f * clampf(mant.x, 0.0f, 1.0f), clampf(subDt * lithoCool, 0.0f, 0.65f));

                        if (onSplitSeam) {
                            float heal = clampf(subDt * 0.85f + 0.05f, 0.04f, 0.28f);
                            if (crust.x < 12.0f) {
                                crust.y = clampf(mixf(crust.y, 5.1f, heal), 3.2f, 9.5f);
                                mant.z = mixf(mant.z, 0.02f, heal);
                            } else {
                                crust.x = std::max(8.0f, crust.x - heal * 5.2f);
                            }
                            mant.x = clampf(mant.x + 0.45f, 0.0f, 1.25f);
                            magma = clampf(magma + 0.55f, 0.0f, 1.35f);
                            uplift = mixf(uplift, 0.18f, 0.25f);
                        }

                        if (isB) {
                            float ts = clampf((maxConv + maxDiv + maxShear * 0.8f) * 0.55f, 0.0f, 1.3f);
                            stress = clampf(stress + (ts - stress) * clampf(subDt * 2.5f, 0.0f, 1.0f) + maxShear * subDt * 0.25f, 0.0f, 1.4f);
                            if (maxConv > 0.04f) {
                                if (bothCont) {
                                    crust.x = clampf(crust.x + maxConv * subDt * 2.2f, 0.0f, 76.0f);
                                    uplift = mixf(uplift, clampf(maxConv * 0.85f, 0.0f, 1.35f), 0.42f);
                                    magma = clampf(magma + maxConv * subDt * 0.22f, 0.0f, 1.2f);
                                } else if (subduct) {
                                    crust.w -= maxConv * subDt * 0.48f;
                                    mant.z = std::max(0.0f, mant.z - subDt * 0.02f);
                                    uplift = mixf(uplift, -clampf(maxConv * 0.72f, 0.0f, 1.1f), 0.4f);
                                    magma = clampf(magma + maxConv * subDt * 0.52f, 0.0f, 1.25f);
                                    if (magma > 0.55f && crust.x < 16.0f) {
                                        crust.x = clampf(crust.x + maxConv * subDt * 0.85f, 0.0f, 28.0f);
                                    }
                                } else {
                                    crust.x = clampf(crust.x + maxConv * subDt * (0.95f + mant.x * 0.35f), 0.0f, 72.0f);
                                    magma = clampf(magma + maxConv * subDt * 0.62f, 0.0f, 1.3f);
                                    uplift = mixf(uplift, clampf(maxConv * 0.58f, 0.0f, 1.15f), 0.38f);
                                }
                            }
                            if (maxDiv > 0.04f) {
                                if (crust.x > 6.0f) {
                                    crust.x = std::max(0.0f, crust.x - maxDiv * subDt * 2.1f);
                                }
                                if (crust.x < 8.0f) {
                                    float fHeal = clampf(maxDiv * subDt * 1.4f, 0.0f, 0.65f);
                                    crust.y = clampf(mixf(crust.y, 5.0f, fHeal), 2.8f, 10.0f);
                                    mant.z = mixf(mant.z, 0.02f, fHeal);
                                }
                                magma = clampf(magma + maxDiv * subDt * 0.60f, 0.0f, 1.25f);
                                mant.x = clampf(mant.x + maxDiv * subDt * 0.16f, 0.0f, 1.25f);
                                uplift = mixf(uplift, clampf(maxDiv * 0.2f, 0.0f, 1.0f), 0.25f);
                            }
                            if (stress > 0.88f && hash21(float(x), float(y), u.frameIndex + u.seed) > 0.985f) {
                                seismic = clampf(seismic + stress * 0.9f, 0.0f, 1.3f);
                                stress *= 0.45f;
                            }
                        } else {
                            stress *= std::exp(-subDt * 1.2f);
                            uplift *= std::exp(-subDt * 1.5f);
                            magma  *= std::exp(-subDt * 1.4f);
                        }
                        outC[i] = crust;
                        scratchT[i] = { newPidF, stress, uplift, magma };
                        outM[i] = { mant.x, mant.y, mant.z, seismic };
                    }
                }
            });
        }

        // Stage 1B: Dedicated 3x3 Majority-Vote Plate-ID Heal & Sandwiched Sliver Consolidation Pass
        {
            const auto& scratchT = scratchC_;
            const auto& inC = scratchA_;
            const auto& inM = scratchB_;
            auto& outT = tectonic_;
            auto& outC = crust_;
            auto& outM = mantle_;
            parallelRows(H, [&](int y0, int y1) {
                for (int y = y0; y < y1; ++y) {
                    for (int x = 0; x < W; ++x) {
                        const size_t i = size_t(y) * size_t(W) + size_t(x);
                        Vec4f tc = scratchT[i];
                        Vec4f cc = inC[i];
                        Vec4f mc = inM[i];
                        int myPid = int(std::clamp(std::lround(tc.x), 0l, long(numPlates_ - 1)));
                        int ids[8];
                        int sameCount = 0;
                        int k = 0;
                        int idL = myPid, idR = myPid, idU = myPid, idD = myPid;
                        for (int dy = -1; dy <= 1; ++dy) {
                            for (int dx = -1; dx <= 1; ++dx) {
                                if (dx == 0 && dy == 0) continue;
                                int nb = int(std::clamp(std::lround(fetch(scratchT, x + dx, y + dy, W, H).x), 0l, long(numPlates_ - 1)));
                                ids[k++] = nb;
                                if (nb == myPid) ++sameCount;
                                if (dx == -1 && dy == 0) idL = nb;
                                if (dx == 1 && dy == 0) idR = nb;
                                if (dx == 0 && dy == -1) idU = nb;
                                if (dx == 0 && dy == 1) idD = nb;
                            }
                        }
                        bool sandwiched = (idL != myPid && idL == idR) || (idU != myPid && idU == idD);
                        if (sameCount <= 3 || sandwiched) {
                            int bestId = myPid, bestCnt = 0;
                            for (int a = 0; a < 8; ++a) {
                                int cnt = 1;
                                for (int b = a + 1; b < 8; ++b) {
                                    if (ids[b] == ids[a]) ++cnt;
                                }
                                if (cnt > bestCnt) {
                                    bestCnt = cnt;
                                    bestId = ids[a];
                                }
                            }
                            if (bestId != myPid && (bestCnt >= 5 || (sameCount <= 2 && bestCnt >= 4) || (sandwiched && bestCnt >= 3))) {
                                tc.x = float(bestId);
                                if (cc.x < 8.0f) {
                                    cc.y = mixf(cc.y, 5.2f, 0.20f);
                                    mc.z = mixf(mc.z, 0.05f, 0.20f);
                                }
                            }
                        }
                        outT[i] = tc;
                        outC[i] = cc;
                        outM[i] = mc;
                    }
                }
            });
        }
    }

    // Stage 2: Isostasy & Volcanism (cosLat^2 metric-weighted isotropic diffusion + GDH1 oceanic cooling)
    {
        const auto& inC = crust_; const auto& inT = tectonic_; const auto& inM = mantle_;
        auto& outC = scratchA_; auto& outT = scratchC_;
        parallelRows(H, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const float cl = latLut_[size_t(y)].cosLat;
                const float wX = cl * cl;
                const float invW = 1.0f / (2.0f * wX + 2.0f);
                for (int x = 0; x < W; ++x) {
                    size_t i = size_t(y) * size_t(W) + size_t(x);
                    Vec4f c = inC[i], t = inT[i];
                    const Vec4f& m = inM[i];
                    const Vec4f& cL = fetch(inC, x - 1, y, W, H);
                    const Vec4f& cR = fetch(inC, x + 1, y, W, H);
                    const Vec4f& cD = fetch(inC, x, y - 1, W, H);
                    const Vec4f& cU = fetch(inC, x, y + 1, W, H);
                    float relax = clampf(u.dtGeo * 0.045f, 0.0f, 0.07f);
                    c.x = mixf(c.x, (wX * (cL.x + cR.x) + cD.x + cU.x) * invW, relax);
                    c.y = mixf(c.y, (wX * (cL.y + cR.y) + cD.y + cU.y) * invW, relax);

                    // 8 deterministic oceanic mantle plume hotspots build permanent buoyant volcanic islands & chains!
                    float uPos = (float(x) + 0.5f) / float(W);
                    float vPos = (float(y) + 0.5f) / float(H);
                    float plumeBoost = 0.0f;
                    for (uint32_t hp = 0; hp < 8u; ++hp) {
                        uint32_t hu = u.seed * 37u + hp * 1013u + 17u;
                        hu ^= hu >> 16; hu *= 0x7feb352du; hu ^= hu >> 15; hu *= 0x846ca68bu; hu ^= hu >> 16;
                        uint32_t hv = u.seed * 53u + hp * 2027u + 41u;
                        hv ^= hv >> 16; hv *= 0x7feb352du; hv ^= hv >> 15; hv *= 0x846ca68bu; hv ^= hv >> 16;
                        float pu = fractf(float(hu & 0x00FFFFFFu) / float(0x01000000u) + u.timeMa * 0.00022f * ((hp & 1u) ? 1.0f : -1.0f));
                        float pv = 0.14f + 0.72f * (float(hv & 0x00FFFFFFu) / float(0x01000000u));
                        float d = sphereWrapDist(uPos, vPos, pu, pv);
                        if (d < 0.052f) {
                            float w = 1.0f - d / 0.052f;
                            plumeBoost = std::max(plumeBoost, w * w);
                        }
                    }
                    if (plumeBoost > 0.02f) {
                        t.w = clampf(t.w + plumeBoost * u.dtGeo * 1.45f, 0.0f, 1.45f);
                        if (c.x < 33.0f) c.x = clampf(c.x + plumeBoost * u.dtGeo * 6.5f, 0.0f, 34.0f);
                        c.y = clampf(c.y + plumeBoost * u.dtGeo * 1.6f, 2.0f, 10.5f);
                    }

                    if (m.x > 0.62f && m.y < 0.72f) {
                        float p = (m.x - 0.62f) * u.dtGeo * 0.58f;
                        t.w = clampf(t.w + p, 0.0f, 1.4f);
                        if (c.x < 32.0f) c.x = clampf(c.x + p * 2.4f, 0.0f, 74.0f);
                    }
                    if (c.z > 2.2f) {
                        float lithify = std::min(c.z - 2.0f, u.dtGeo * 0.14f);
                        c.z = std::max(0.0f, c.z - lithify);
                        c.x = clampf(c.x + lithify * 0.85f, 0.0f, 74.0f);
                    }
                    float cm = smoothstepf(2.0f, 12.0f, c.x);
                    float cE = (c.x * (3.32f - 2.72f) / 3.32f) - 4.35f + c.z * 0.46f;
                    float oE = oceanCoolingElevKm(m.z) + (c.y - 6.5f) * 0.35f + c.z * 0.22f;
                    float tE = mixf(oE, cE, cm) + (m.x - 0.35f) * 0.72f + t.w * 0.85f + plumeBoost * 1.65f;
                    if (t.z < -0.15f && cm < 0.4f) tE += t.z * 3.2f;
                    else if (t.z > 0.12f && cm > 0.45f) tE += t.z * 1.25f;
                    c.w = mixf(c.w, clampf(tE, -10.8f, 9.2f), clampf(u.dtGeo * 0.34f, 0.0f, 0.38f));
                    t.w *= std::exp(-u.dtGeo * (m.y > 0.52f ? 0.38f : 0.22f));
                    outC[i] = c; outT[i] = t;
                }
            }
        });
        crust_.swap(scratchA_); tectonic_.swap(scratchC_);
    }

    // Stage 2B: Volcanic Arcs, Continental Rifting -> Proto-Ocean Birth, & LIP Weathering (in-place)
    {
        const auto& inL = climate_;
        parallelRows(H, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                for (int x = 0; x < W; ++x) {
                    size_t i = size_t(y) * size_t(W) + size_t(x);
                    Vec4f c = crust_[i], t = tectonic_[i], m = mantle_[i], p = province_[i];
                    float precip = inL[i].y;
                    float tempC = inL[i].x;

                    // Advance province freshness age (0 = active/erupting, 1 = ancient eroded)
                    p.w = clampf(p.w + dtGeo * 0.06f, 0.0f, 1.0f);

                    // Volcanic arc feedback: sustains magma & builds island/cordillera arcs
                    if (t.w > 0.48f && t.y > 0.25f) {
                        p.x = clampf(p.x + dtGeo * 0.14f, 0.0f, 1.0f);
                        p.w = std::min(p.w, 0.20f);
                    }
                    if (p.x > 0.05f) {
                        t.w = clampf(t.w + p.x * dtGeo * 0.35f, 0.0f, 1.45f);
                        if (p.x > 0.35f && c.w - u.seaLevelOffset > -1.5f) {
                            c.x = clampf(c.x + p.x * dtGeo * 0.45f, 0.0f, 72.0f);
                        }
                        p.x = std::max(0.0f, p.x - dtGeo * (t.y > 0.15f ? 0.015f : 0.06f));
                    }

                    // Active Continental Rift Zone -> crust thinning -> proto-ocean basin birth!
                    if (p.y > 0.06f) {
                        float rRate = p.y * dtGeo;
                        m.x = clampf(m.x + rRate * 0.28f, 0.0f, 1.4f);
                        t.w = clampf(t.w + rRate * 0.40f, 0.0f, 1.4f);
                        if (c.x > 0.5f) {
                            c.x = std::max(0.0f, c.x - rRate * 3.4f);
                            c.w = clampf(c.w - rRate * 0.58f, -10.5f, 9.0f);
                        }
                        // Once thinned below ~4.5 km & flooded below sea level, birth young oceanic basalt
                        if (c.x < 4.5f && (c.w - u.seaLevelOffset) < -0.15f) {
                            float birth = clampf(rRate * 1.6f, 0.05f, 0.45f);
                            c.x = mixf(c.x, 0.0f, birth);
                            c.y = clampf(mixf(c.y, 4.9f + p.y * 0.7f, birth), 3.6f, 7.2f);
                            m.z = mixf(m.z, 0.02f, birth); // fresh spreading mid-ocean basalt
                            c.w = mixf(c.w, -2.65f, birth * 0.5f);
                        }
                        p.y = std::max(0.0f, p.y - dtGeo * 0.03f);
                    }

                    // LIP basalt flood trap: early thermal boost + silicate chemical weathering decay
                    if (p.z > 0.01f) {
                        if (p.w < 0.22f) {
                            t.w = clampf(t.w + (0.22f - p.w) * p.z * dtGeo * 0.35f, 0.0f, 1.45f);
                            m.x = clampf(m.x + (0.22f - p.w) * dtGeo * 0.25f, 0.0f, 1.4f);
                        }
                        float weath = std::max(0.15f, u.erosionRate) * (0.35f + precip * 0.9f) * std::exp(clampf((tempC - 10.0f) * 0.03f, -1.0f, 1.0f));
                        p.z = std::max(0.0f, p.z - dtGeo * 0.045f * weath);
                    }

                    crust_[i] = c; tectonic_[i] = t; mantle_[i] = m; province_[i] = p;
                }
            }
        });
    }

    // Stage 3: Erosion & Glacial balance
    {
        const auto& inC = crust_; const auto& inL = climate_;
        auto& outC = scratchA_; auto& outL = scratchB_;
        parallelRows(H, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                for (int x = 0; x < W; ++x) {
                    size_t i = size_t(y) * size_t(W) + size_t(x);
                    Vec4f c = inC[i], cl = inL[i];
                    float elev = c.w - u.seaLevelOffset;
                    float eL = fetch(inC, x - 1, y, W, H).w;
                    float eR = fetch(inC, x + 1, y, W, H).w;
                    float eD = fetch(inC, x, y - 1, W, H).w;
                    float eU = fetch(inC, x, y + 1, W, H).w;
                    float avgN = 0.25f * (eL + eR + eD + eU);
                    float maxH = std::max({ eL, eR, eD, eU }) - c.w;
                    float slope = std::hypot(eR - eL, eU - eD) * 0.5f;
                    if (u.erosionRate > 0.001f && cl.x < 110.0f) {
                        float sE = std::min(0.18f, u.dtGeo * u.erosionRate * 0.35f);
                        if (elev > 0.0f) {
                            float sedFrac = clampf(c.z / std::max(0.35f, c.z + c.x * 0.15f), 0.0f, 1.0f);
                            float erodibility = mixf(0.48f, 1.62f, sedFrac);
                            if (c.x >= 12.0f && c.x <= 30.0f && c.z < 0.6f) erodibility *= 0.62f;
                            float hydroCut = slope * (0.28f + cl.y * 0.65f + cl.w * 0.80f) * erodibility;
                            float glacialCut = (cl.z > 0.28f) ? (cl.z * (0.20f + slope * 0.82f)) : 0.0f;
                            float lowCut = (u.seaLevelOffset < -0.05f && c.x >= 4.0f && c.x <= 22.0f && cl.w > 0.20f)
                                         ? (cl.w * std::fabs(u.seaLevelOffset) * 0.55f) : 0.0f;
                            float cut = (hydroCut + glacialCut + lowCut) * sE;

                            float sc = std::min(c.z, cut * 0.80f);
                            c.z = std::max(0.0f, c.z - sc);
                            c.x = std::max(0.0f, c.x - (cut - sc) * 0.58f);
                            float isoGlacial = (cl.z > 0.35f) ? (cl.z * 0.08f * sE) : (-0.03f * sE);
                            c.w = clampf(c.w - cut * 0.42f - isoGlacial, -10.5f, 9.2f);

                            if (c.w < avgN - 0.015f || (elev < 0.65f && slope < 0.30f && cl.w > 0.22f)) {
                                float basinDiff = std::max(0.0f, avgN - c.w);
                                float alluvial = (elev < 0.65f && slope < 0.30f && cl.w > 0.22f) ? (cl.w * 0.18f) : 0.0f;
                                float dep = (basinDiff * 0.60f + alluvial) * sE;
                                c.z = clampf(c.z + dep, 0.0f, 9.0f);
                                c.w = clampf(c.w + dep * 0.42f, -10.5f, 9.2f);
                            }
                            if (cl.z > 0.10f && cl.z < 0.52f && cl.x > -3.5f && maxH > 0.04f) {
                                float moraine = clampf(maxH * 0.35f, 0.0f, 0.4f) * sE * 0.45f;
                                c.z = clampf(c.z + moraine, 0.0f, 9.0f);
                                c.w = clampf(c.w + moraine * 0.35f, -10.5f, 9.2f);
                            }
                        } else if (maxH > 0.05f && elev > -3.5f) {
                            float dep = clampf(maxH * 0.25f, 0.0f, 0.5f) * sE * 0.45f;
                            c.z = clampf(c.z + dep, 0.0f, 9.0f);
                            c.w = std::min(c.w + dep * 0.25f, u.seaLevelOffset + 0.05f);
                        }

                        if (std::abs(elev) < 0.35f && cl.w > 0.28f) {
                            float deltaDep = (cl.w - 0.22f) * sE * 0.65f;
                            c.z = clampf(c.z + deltaDep, 0.0f, 9.0f);
                            c.x = clampf(c.x + deltaDep * 0.35f, 0.0f, 72.0f);
                            c.w = std::min(c.w + deltaDep * 0.30f, u.seaLevelOffset + 0.14f);
                        }
                    }
                    outC[i] = c; outL[i] = cl;
                }
            }
        });
        crust_.swap(scratchA_); climate_.swap(scratchB_);
    }

    tectonicWorker_.schedulePrefetch(
        plates_, numPlates_, gridH_, u.dtGeo, u.tectonicScale,
        splitAccumMa_, splitCount_, worldSeed_);
}

void CpuBackend::stepWeatherPass(const SimUniforms& u) {
    const int W = int(gridW_), H = int(gridH_);
    const float dtW = u.dtWeather;
    const auto& inC = crust_;   const auto& inT = tectonic_;
    const auto& inA = atmo_;    const auto& inL = climate_;  const auto& inCL = cloud_;
    const auto& inF = flora_;   const auto& inH = hazard_;
    const auto& inHy = hydro_;
    const auto& inP = province_; const auto& inO = ocean_;
    const bool useCloud = (fullWeatherEnabled_ && cloud_.size() == size_t(W) * size_t(H));
    auto& p1Atmo  = scratchA_;
    auto& p1Clim  = scratchB_;
    auto& p1Cloud = scratchC_;
    auto& p1Ocean = scratchD_;

    const float subLat = std::sin(u.seasonPhase) * u.axialTiltRad;
    const float co2Boost = 9.5f * std::log(std::max(0.15f, u.greenhouseCO2));
    const float adv = dtW * 0.014f;
    const float advCld = adv * 1.15f;
    const float pBlend = clampf(dtW * 0.35f, 0.0f, 0.5f);
    const float wBlend = clampf(dtW * 0.42f, 0.0f, 0.6f);
    const float rBlend = clampf(dtW * 0.45f, 0.0f, 0.6f);
    const float rivBlend = clampf(dtW * 0.22f, 0.0f, 0.5f);
    const float cB = clampf(dtW * 0.48f, 0.0f, 0.62f);
    const bool fullWeather = useCloud && ((u.isGlobe >= 1.5f) || fullWeatherEnabled_);
    const float rossbyPhase = u.simTimeSec * 0.22f + u.timeMa * 0.08f;
    const float invW = 1.0f / float(W);
    const float invH = 1.0f / float(H);
    const float co2Fert = clampf(0.85f + 0.22f * std::log(std::max(0.25f, u.greenhouseCO2)), 0.55f, 1.35f);

    auto hash31 = [](float x, float y, float z) -> float {
        auto fr = [](float v) { return v - std::floor(v); };
        float px = fr(x * 0.1031f), py = fr(y * 0.1031f), pz = fr(z * 0.1031f);
        float d = px * (py + 33.33f) + py * (pz + 33.33f) + pz * (px + 33.33f);
        px += d; py += d; pz += d;
        return fr((px + py) * pz);
    };
    auto noise3 = [&](float x, float y, float z) -> float {
        float ix = std::floor(x), iy = std::floor(y), iz = std::floor(z);
        float fx = x - ix, fy = y - iy, fz = z - iz;
        fx = fx * fx * (3.0f - 2.0f * fx);
        fy = fy * fy * (3.0f - 2.0f * fy);
        fz = fz * fz * (3.0f - 2.0f * fz);
        float n000 = hash31(ix, iy, iz),         n100 = hash31(ix + 1.0f, iy, iz);
        float n010 = hash31(ix, iy + 1.0f, iz),  n110 = hash31(ix + 1.0f, iy + 1.0f, iz);
        float n001 = hash31(ix, iy, iz + 1.0f),  n101 = hash31(ix + 1.0f, iy, iz + 1.0f);
        float n011 = hash31(ix, iy + 1.0f, iz + 1.0f), n111 = hash31(ix + 1.0f, iy + 1.0f, iz + 1.0f);
        float x00 = mixf(n000, n100, fx), x10 = mixf(n010, n110, fx);
        float x01 = mixf(n001, n101, fx), x11 = mixf(n011, n111, fx);
        return mixf(mixf(x00, x10, fy), mixf(x01, x11, fy), fz);
    };

    parallelRows(H, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float v = (float(y) + 0.5f) * invH;
            const LatLutRow& lr = latLut_[size_t(y)];
            const float sLat = lr.sLat;
            const float effLat = clampf(sLat - subLat, -kPi * 0.5f, kPi * 0.5f);
            const float latC = sLat - subLat * 0.65f;
            const float absLatC = std::abs(latC);
            const float corSign = lr.corSign;
            const float invCosLat = 1.0f / lr.cosLat;
            const float insol = u.solarLuminosity * std::max(0.05f, std::cos(effLat));
            const float itczTrough = std::exp(-(absLatC / 0.22f) * (absLatC / 0.22f));
            const float subtropHigh = std::exp(-((absLatC - 0.50f) / 0.17f) * ((absLatC - 0.50f) / 0.17f));
            const float polarFront = std::exp(-((absLatC - 1.05f) / 0.19f) * ((absLatC - 1.05f) / 0.19f));
            const float rossbyEnv = std::exp(-((absLatC - 0.80f) / 0.30f) * ((absLatC - 0.80f) / 0.30f));
            const float jetZoneB = std::exp(-((absLatC - 0.55f) / 0.24f) * ((absLatC - 0.55f) / 0.24f)) * 0.58f + itczTrough * 0.52f;
            const float hadleyW = std::exp(-std::pow(absLatC / 0.36f, 2.2f));
            const float ferrelW = std::exp(-((absLatC - 0.80f) / 0.30f) * ((absLatC - 0.80f) / 0.30f));
            const float polarW  = std::exp(-((absLatC - 1.28f) / 0.28f) * ((absLatC - 1.28f) / 0.28f));
            const float tWU = -0.68f * hadleyW + 0.82f * ferrelW - 0.52f * polarW;
            const float tWVBase = -std::sin((sLat - subLat * 0.5f) * 6.0f) * 0.22f;
            const float cosSLat = std::cos(sLat), sinSLat = std::sin(sLat);

            const size_t rowBase = size_t(y) * size_t(W);
            for (int x = 0; x < W; ++x) {
                const float uPos = (float(x) + 0.5f) * invW;
                const size_t i = rowBase + size_t(x);
                const Vec4f& c = inC[i]; const Vec4f& t = inT[i];
                const Vec4f& aC = inA[i]; const Vec4f& lC = inL[i];
                const Vec4f& fC = inF[i]; const Vec4f& hC = inH[i];
                const Vec4f& pC = inP[i]; const Vec4f& oC = inO[i];
                const Vec4f& nb = normalBiome_[i];
                const float elev = c.w - u.seaLevelOffset;
                const bool isOcean = (elev < 0.0f);

                // Spherical advection with cross-polar reflection
                float au, av, cu, cv;
                wrapSphereUV(uPos - aC.x * adv * invCosLat, v - aC.y * adv, au, av);
                const Vec4f aAdv = sampleBilinear(inA, au, av, W, H);
                Vec4f cAdv{};
                if (fullWeather) {
                    wrapSphereUV(uPos - aC.x * advCld * invCosLat, v - aC.y * advCld, cu, cv);
                    cAdv = sampleBilinear(inCL, cu, cv, W, H);
                }

                // Cached terrain elevation gradient recovered directly from normalBiome_.xyz
                const float invGradScale = 1.0f / (1.15f * std::max(0.15f, nb.z));
                const float dEdX = -nb.x * invGradScale;
                const float dEdY = -nb.y * invGradScale;

                // Ocean Surface Currents, Gyre Vorticity & Coastal Upwelling
                float nextCurU = 0.0f, nextCurV = 0.0f, nextSst = 0.0f, nextUpwell = 0.0f;
                if (isOcean) {
                    float ou, ov;
                    wrapSphereUV(uPos - oC.x * dtW * 0.008f * invCosLat, v - oC.y * dtW * 0.008f, ou, ov);
                    const Vec4f oAdv = sampleBilinear(inO, ou, ov, W, H);

                    float gyreDriveU = aC.x * 0.72f - std::cos(lr.absLat * 2.9f) * 0.28f;
                    float gyreDriveV = aC.y * 0.62f + corSign * aC.x * 0.22f;
                    float rawU = mixf(oAdv.x, gyreDriveU, clampf(dtW * 0.35f, 0.0f, 0.55f));
                    float rawV = mixf(oAdv.y, gyreDriveV, clampf(dtW * 0.35f, 0.0f, 0.55f));

                    float slopeMag = std::hypot(dEdX, dEdY);
                    if (elev > -1.8f && slopeMag > 0.05f) {
                        float nx = dEdX / slopeMag, ny = dEdY / slopeMag;
                        float intoCoast = rawU * nx + rawV * ny;
                        if (intoCoast > 0.0f) {
                            rawU -= nx * intoCoast * 0.90f;
                            rawV -= ny * intoCoast * 0.90f;
                        }
                        float offshore = std::max(0.0f, -intoCoast);
                        nextUpwell = clampf(mixf(oAdv.w, offshore * smoothstepf(-2.2f, -0.05f, elev) * 1.4f, clampf(dtW * 0.4f, 0.0f, 0.6f)), 0.0f, 1.0f);
                    } else {
                        nextUpwell = oAdv.w * std::exp(-dtW * 0.45f);
                    }
                    nextCurU = clampf(rawU, -1.25f, 1.25f);
                    nextCurV = clampf(rawV, -1.25f, 1.25f);

                    float polewardMove = -nextCurV * (sLat >= 0.0f ? 1.0f : -1.0f);
                    float eqGain = (1.0f - smoothstepf(0.15f, 1.15f, lr.absLat)) * 0.45f;
                    float advSst = oAdv.z + (polewardMove * 3.8f + eqGain - nextUpwell * 6.2f) * dtW * 0.25f;
                    nextSst = clampf(advSst * std::exp(-dtW * 0.14f), -7.5f, 7.5f);
                }
                p1Ocean[i] = { nextCurU, nextCurV, nextSst, nextUpwell };

                // Sulfur cooling from fresh volcanic arcs / LIP flood basalts + ash
                const float freshLipSulfur = (pC.z > 0.4f && pC.w < 0.12f) ? (pC.z * (0.12f - pC.w) * 1.6f) : 0.0f;
                const float ashCool = fC.z * 4.5f + std::min(3.5f, freshLipSulfur);
                const float sstCoupling = isOcean ? (nextSst * 0.85f) : (oC.z * 0.25f);
                const float hadeanHeat = (lC.x > 58.0f) ? 0.0f : std::max(0.0f, (t.w - 0.55f) * 18.0f);
                const float targetT = clampf((insol * 54.0f - 20.0f) + co2Boost - lC.z * (isOcean ? 7.5f : 10.5f)
                                             - std::max(0.0f, elev) * 6.4f + t.w * 4.2f + hadeanHeat - ashCool + sstCoupling, -65.0f, 320.0f);
                const float coolRate = (lC.x > 58.0f) ? clampf(dtW * 0.92f + u.dtGeo * 1.85f, 0.05f, 0.72f) : clampf(dtW * 0.55f * (isOcean ? 0.55f : 1.0f), 0.0f, 0.6f);
                const float surfT = mixf(lC.x, targetT, coolRate);

                const float lon = uPos * (2.0f * kPi);
                const float rossbyWave = fullWeather
                    ? (std::sin(lon * 5.0f - rossbyPhase + 0.50f * std::sin(latC * 3.0f)) * 0.65f + std::cos(lon * 3.0f + rossbyPhase * 0.6f + latC * 2.0f) * 0.35f)
                    : 0.0f;
                const float rossbyMerid = fullWeather
                    ? (std::cos(lon * 5.0f - rossbyPhase + 0.50f * std::sin(latC * 3.0f)) * rossbyEnv * 0.26f)
                    : 0.0f;
                const float beltP = 0.50f - 0.12f * itczTrough + 0.16f * subtropHigh - 0.14f * polarFront - rossbyWave * rossbyEnv * 0.13f;

                const float gPx = fetch(inA, x + 2, y, W, H).z - fetch(inA, x - 2, y, W, H).z;
                const float gPy = fetch(inA, x, y + 2, W, H).z - fetch(inA, x, y - 2, W, H).z;
                const float tP = beltP - (surfT - 10.0f) * 0.0028f * (isOcean ? 0.45f : 1.0f) - hC.z * 0.28f;
                const float pres = mixf(aAdv.z, clampf(tP, 0.06f, 0.9f), pBlend);

                const float geoX = -gPy * corSign * 2.2f - gPx * 0.9f;
                const float geoY =  gPx * corSign * 2.2f - gPy * 0.9f;
                const float drag = 1.0f - smoothstepf(0.5f, 6.0f, elev) * 0.32f;
                float nWx = clampf(mixf(aAdv.x, tWU + geoX, wBlend) * drag, -1.35f, 1.35f);
                float nWy = clampf(mixf(aAdv.y, (tWVBase + rossbyMerid) + geoY, wBlend) * drag, -1.35f, 1.35f);

                const float wg = nWx * dEdX + nWy * dEdY;
                const float oro = std::max(0.0f, wg) * 2.2f;
                const float rShadow = std::max(0.0f, -wg) * 1.1f;

                float evap = 0.0f;
                if (isOcean && lC.z < 0.7f) evap = (0.14f + 0.55f * smoothstepf(-5.0f, 32.0f, surfT + nextSst * 0.35f)) * dtW * 0.35f;
                else if (!isOcean && lC.w > 0.05f) evap = std::min(0.15f, lC.w * 0.12f) * dtW * 0.25f;

                const float convLift = std::max(0.0f, 0.52f - pres) * 1.8f + itczTrough * 0.24f + polarFront * 0.14f + hC.z * 0.85f;
                const float monsoonLift = (elev > 0.0f && lr.absLat < 0.58f && surfT > 22.0f) ? 0.16f : 0.0f;
                float moist = aAdv.w + evap + hC.z * dtW * 0.18f;
                float pRate = 0.0f;
                if (surfT > 100.0f) {
                    moist = clampf(moist + dtW * 0.06f, 0.85f, 1.35f);
                } else {
                    const float deluge = smoothstepf(100.0f, 62.0f, surfT) * smoothstepf(26.0f, 52.0f, surfT) * 0.55f;
                    pRate = clampf(moist * (0.28f + convLift + monsoonLift + oro - rShadow * 0.58f) + deluge, 0.0f, 1.0f);
                    moist = clampf(moist - pRate * dtW * 0.28f, 0.02f, 1.4f);
                }
                const float precip = mixf(lC.y, pRate, rBlend);

                float ice = lC.z;
                if (surfT > 55.0f) ice = 0.0f;
                else if (surfT < 0.0f) ice = clampf(ice + smoothstepf(0.0f, -12.0f, surfT) * (0.25f + 0.75f * precip) * (dtW * 0.08f), 0.0f, 1.0f);
                else ice = clampf(ice - smoothstepf(0.0f, 12.0f, surfT) * (dtW * 0.12f), 0.0f, 1.0f);
                if (elev < 0.0f && surfT > -1.8f) ice = std::max(0.0f, ice - dtW * 0.2f);

                // Distinct 3-layer clouds + storm tower when fullWeather enabled (ZERO grey ocean mist)
                if (fullWeather) {
                    Vec4f nextCld{};
                    if (surfT < 98.0f) {
                        const float stormCore = clampf(hC.z * 0.92f + std::max(0.0f, precip - 0.70f) * 1.65f, 0.0f, 1.0f);
                        const float spX = cosSLat * std::cos(lon), spY = sinSLat, spZ = cosSLat * std::sin(lon);
                        const float drX = nWx * 0.16f + u.simTimeSec * 0.025f;
                        const float drZ = nWy * 0.16f - u.simTimeSec * 0.015f;
                        const float cLow = noise3(spX * 8.5f + drX, spY * 8.5f, spZ * 8.5f + drZ);
                        const float cFine = noise3(spX * 21.0f + drX * 1.4f, spY * 21.0f, spZ * 21.0f + drZ * 1.4f);
                        const float mAvail = smoothstepf(0.16f, 0.62f, moist);
                        const float cumPot = (cLow * 0.70f + cFine * 0.30f) + convLift * 0.15f + std::max(0.0f, oro) * 0.18f - subtropHigh * 0.18f;
                        const float tradeCum = smoothstepf(0.54f, 0.82f, cumPot) * mAvail * smoothstepf(2.0f, 18.0f, surfT);

                        const float fNoise = noise3(spX * 4.8f + rossbyPhase * 0.12f + drX * 0.6f, spY * 4.8f, spZ * 4.8f - rossbyPhase * 0.09f + drZ * 0.6f);
                        const float fLift = clampf(rossbyEnv * std::max(0.0f, -rossbyWave) * 0.95f + polarFront * 0.55f + smoothstepf(0.49f, 0.33f, pres) * 0.75f + hC.z * 0.95f, 0.0f, 1.25f);
                        const float midCyclone = smoothstepf(0.48f, 0.82f, fNoise * 0.56f + fLift * 0.50f) * smoothstepf(0.16f, 0.52f, moist);

                        const float cirN = noise3(spX * 4.2f + drX * 1.8f, spY * 10.5f, spZ * 4.2f + drZ * 1.8f);
                        const float cirAnvil = smoothstepf(0.54f, 0.85f, cirN * 0.66f + (jetZoneB + stormCore * 0.45f) * 0.38f) * smoothstepf(0.12f, 0.45f, moist);

                        nextCld = {
                            clampf(mixf(cAdv.x, tradeCum, cB), 0.0f, 1.0f),
                            clampf(mixf(cAdv.y, midCyclone, cB), 0.0f, 1.0f),
                            clampf(mixf(cAdv.z, cirAnvil, cB), 0.0f, 1.0f),
                            clampf(mixf(cAdv.w, stormCore, cB), 0.0f, 1.0f)
                        };
                    }
                    p1Cloud[i] = nextCld;
                }

                p1Atmo[i] = { nWx, nWy, pres, moist };
                p1Clim[i] = { surfT, precip, ice, pRate };
            }
        }
    });

    atmo_.swap(p1Atmo);
    if (useCloud) cloud_.swap(p1Cloud);
    ocean_.swap(p1Ocean);

    // Weather Pass 2 (Hydrology + Disasters + Flora) writing to scratchA_, scratchC_, scratchD_
    auto& p2Flora  = scratchA_;
    auto& p2Hazard = scratchC_;
    auto& p2Hydro  = scratchD_;
    parallelRows(H, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float v = (float(y) + 0.5f) * invH;
            const LatLutRow& lr = latLut_[size_t(y)];
            const float corSign = lr.corSign;
            const float invCosLat = 1.0f / lr.cosLat;
            const size_t rowBase = size_t(y) * size_t(W);

            for (int x = 0; x < W; ++x) {
                const float uPos = (float(x) + 0.5f) * invW;
                const size_t i = rowBase + size_t(x);
                const Vec4f& c  = inC[i];
                const Vec4f& t  = inT[i];
                const Vec4f& lC = inL[i];
                const Vec4f& nL = p1Clim[i];
                const Vec4f& fC = inF[i];
                const Vec4f& hC = inH[i];
                const Vec4f& nb = normalBiome_[i];
                const float surfT = nL.x;
                const float precip = nL.y;
                const float ice = nL.z;
                const float pRate = nL.w;
                const float elev = c.w - u.seaLevelOffset;
                const bool isOcean = (elev < 0.0f);
                const float snowPhase = smoothstepf(2.5f, -2.5f, surfT);

                const float invGradScale = 1.0f / (1.15f * std::max(0.15f, nb.z));
                const float dEdX = -nb.x * invGradScale;
                const float dEdY = -nb.y * invGradScale;

                // 8-neighbor downhill steepest-descent river accumulation & soil wetness
                float inflow = 0.0f;
                if (elev > 0.0f) {
                    static constexpr int nOx[8] = { -1, 1, 0, 0, -1, 1, -1, 1 };
                    static constexpr int nOy[8] = { 0, 0, -1, 1, -1, -1, 1, 1 };
                    static constexpr float nW[8] = { 0.42f, 0.42f, 0.42f, 0.42f, 0.28f, 0.28f, 0.28f, 0.28f };
                    for (int k = 0; k < 8; ++k) {
                        const float nElev = fetch(inC, x + nOx[k], y + nOy[k], W, H).w;
                        if (nElev > c.w + 0.002f) {
                            const float nFlow = fetch(inHy, x + nOx[k], y + nOy[k], W, H).x;
                            const float slopeW = clampf((nElev - c.w) * 1.6f + 0.35f, 0.35f, 1.35f);
                            inflow += nFlow * nW[k] * slopeW;
                        }
                    }
                }
                const float hyFlowOld = inHy[i].x;
                const float hyWetOld = inHy[i].z;
                const float meltwater = lC.z * smoothstepf(-3.0f, 8.0f, surfT) * 0.45f;
                const float baseSeed = std::max(precip * 0.30f * (1.0f - snowPhase * 0.45f) + meltwater, lC.w * 0.28f);
                const float slopeMag = std::hypot(dEdX, dEdY);
                float meanderWave = 1.0f;
                if (elev > 0.0f && elev < 0.75f && slopeMag < 0.35f) {
                    meanderWave = 1.0f + 0.28f * smoothstepf(0.35f, 0.04f, slopeMag) * std::sin((uPos * 96.0f + v * 48.0f) * kPi);
                }
                const float deltaBoost = (elev > 0.0f && elev < 0.22f && inflow > 0.25f) ? 1.12f : 1.0f;
                const float runoff = (elev > 0.0f) ? clampf((baseSeed + inflow * 0.86f * deltaBoost) * meanderWave, 0.0f, 1.5f) : 0.0f;
                float river = mixf(hyFlowOld, runoff, rivBlend);

                float lakeDepth = inHy[i].w;
                const bool onCont = (elev > 0.0f || c.x >= 12.0f);
                if (onCont) {
                    const float nSurfL = fetch(inC, x - 1, y, W, H).w + fetch(inHy, x - 1, y, W, H).w;
                    const float nSurfR = fetch(inC, x + 1, y, W, H).w + fetch(inHy, x + 1, y, W, H).w;
                    const float nSurfD = fetch(inC, x, y - 1, W, H).w + fetch(inHy, x, y - 1, W, H).w;
                    const float nSurfU = fetch(inC, x, y + 1, W, H).w + fetch(inHy, x, y + 1, W, H).w;
                    const float minNb = std::min(std::min(nSurfL, nSurfR), std::min(nSurfD, nSurfU));
                    const float evapL = 0.015f + 0.065f * smoothstepf(0.0f, 35.0f, surfT);
                    const float supplyL = pRate * 0.09f + river * 0.14f + meltwater * 0.12f;
                    if (minNb > c.w + 0.015f) {
                        const float maxCap = clampf((minNb - c.w) + 0.05f, 0.0f, 3.2f);
                        float nextL = lakeDepth + (supplyL - evapL) * clampf(dtW * 1.8f, 0.02f, 0.45f);
                        if (nextL > maxCap) {
                            river = clampf(river + (nextL - maxCap) * 1.8f, 0.0f, 1.5f);
                            nextL = maxCap;
                        }
                        lakeDepth = clampf(nextL, 0.0f, 3.2f);
                    } else {
                        lakeDepth = std::max(0.0f, lakeDepth - std::max(0.01f, evapL) * clampf(dtW * 1.4f, 0.02f, 0.35f));
                    }
                } else {
                    lakeDepth = 0.0f;
                }
                const float deltaWet = (elev > 0.0f && elev < 0.24f && river > 0.24f) ? 0.22f : 0.0f;
                const float wetTarget = onCont ? clampf(precip * 0.62f + river * 0.55f + ((elev > 0.0f && elev < 0.28f) ? 0.14f : 0.0f) + deltaWet + (lakeDepth > 0.04f ? 0.38f : 0.0f), 0.0f, 1.0f) : 0.0f;
                const float wetness = mixf(hyWetOld, wetTarget, clampf(dtW * 0.28f, 0.0f, 0.5f));

                float au, av;
                wrapSphereUV(uPos - atmo_[i].x * adv * invCosLat, v - atmo_[i].y * adv, au, av);
                const Vec4f fAdv = sampleBilinear(inF, au, av, W, H);
                const Vec4f hAdv = sampleBilinear(inH, au, av, W, H);

                const Vec4f& hL = fetch(inH, x - 1, y, W, H);
                const Vec4f& hR = fetch(inH, x + 1, y, W, H);
                const Vec4f& hD = fetch(inH, x, y - 1, W, H);
                const Vec4f& hU = fetch(inH, x, y + 1, W, H);

                float seisAvg = 0.25f * (hL.x + hR.x + hD.x + hU.x);
                float nextSeis = std::max(hC.x * std::exp(-dtW * 1.15f), seisAvg * std::exp(-dtW * 0.55f));

                float nextWave = 0.0f;
                if (elev < 0.35f) {
                    float depth = clampf(-elev / 6.0f, 0.08f, 1.0f);
                    float waveAvg = 0.25f * (hL.y + hR.y + hD.y + hU.y);
                    float shoal = (elev > -1.2f && elev < 0.25f) ? 1.18f : 1.0f;
                    nextWave = mixf(hC.y, waveAvg * shoal, clampf(0.32f + depth * 0.38f, 0.2f, 0.72f));
                    nextWave *= std::exp(-dtW * (elev < 0.0f ? 0.22f : 1.10f));
                    if (hC.z > 0.25f && elev > -1.6f && elev < 0.25f) {
                        nextWave += hC.z * dtW * 0.45f;
                    }
                    nextWave = clampf(nextWave, -1.0f, 1.5f);
                }

                float cycDiff = 0.25f * (hL.z + hR.z + hD.z + hU.z);
                float nextCyc = mixf(hAdv.z, cycDiff, 0.14f);
                if (isOcean && surfT > 22.0f && lr.absLat > 0.09f && lr.absLat < 0.62f) {
                    nextCyc *= (1.0f + dtW * 0.08f * smoothstepf(22.0f, 30.0f, surfT));
                } else {
                    nextCyc *= std::exp(-dtW * (isOcean ? 0.25f : 0.72f));
                }
                nextCyc = clampf(nextCyc, 0.0f, 1.25f);
                if (nextCyc > 0.15f) {
                    float curlX = (hU.z - hD.z) * corSign * 3.2f;
                    float curlY = -(hR.z - hL.z) * corSign * 3.2f;
                    atmo_[i].x = clampf(atmo_[i].x + curlX * nextCyc, -1.45f, 1.45f);
                    atmo_[i].y = clampf(atmo_[i].y + curlY * nextCyc, -1.45f, 1.45f);
                }

                float nextErupt = hC.w * std::exp(-dtW * 0.45f);

                float nextAsh = clampf(fAdv.z * std::exp(-dtW * (0.14f + precip * 0.55f)) + nextErupt * dtW * 0.85f, 0.0f, 1.0f);
                float nextScar = clampf(fC.w * std::exp(-dtW * 0.10f) + (nextErupt > 0.25f ? dtW * 0.35f : 0.0f) + (nextSeis > 0.55f ? dtW * 0.08f : 0.0f), 0.0f, 1.0f);
                float nextBio = 0.0f;
                float nextHealth = 0.0f;
                if (!isOcean) {
                    float tempFit = smoothstepf(-4.0f, 10.0f, surfT) * (1.0f - smoothstepf(38.0f, 52.0f, surfT));
                    float moistFit = smoothstepf(0.08f, 0.65f, precip + river * 0.25f);
                    float elevFit = 1.0f - smoothstepf(2.2f, 4.2f, elev);
                    float targetBio = clampf(tempFit * moistFit * elevFit * co2Fert * (1.0f - ice) * (1.0f - clampf(t.w, 0.0f, 0.9f)), 0.0f, 1.0f);
                    targetBio *= (1.0f - nextAsh * 0.68f) * (1.0f - nextScar * 0.55f);
                    float gRate = clampf(dtW * 0.24f, 0.0f, 0.35f);
                    nextBio = mixf(fC.x, targetBio, gRate);
                    nextHealth = mixf(fC.y, clampf(moistFit * 0.82f + tempFit * 0.18f - nextAsh * 0.4f, 0.0f, 1.0f), gRate * 1.4f);
                }

                climate_[i] = { surfT, precip, ice, river };
                p2Flora[i]  = { nextBio, nextHealth, nextAsh, nextScar };
                p2Hazard[i] = { nextSeis, nextWave, nextCyc, nextErupt };
                p2Hydro[i]  = { river, pRate, wetness, lakeDepth };
            }
        }
    });
    flora_.swap(p2Flora);
    hazard_.swap(p2Hazard);
    hydro_.swap(p2Hydro);
    lastSeaLevelOffset_ = u.seaLevelOffset;

    // Autonomous natural disasters gated by physical state & cooldown
    if (u.autoDisasters > 0.5f && dtW > 1e-4f) {
        naturalEventCooldown_ -= dtW * 0.65f;
        if (naturalEventCooldown_ <= 0.0f) {
            naturalEventCooldown_ = 5.5f;
            uint32_t hVal = hashU(u.frameIndex * 747796405u + u.seed * 2891336453u);
            uint32_t kindSel = hVal % 4u;
            int candX = int((hVal >> 4) % uint32_t(W));
            int candY = int(((hVal >> 16) % uint32_t(std::max(1, H - 16))) + 8u);
            bool found = false;
            int bestX = candX, bestY = candY;
            for (int probe = 0; probe < 16; ++probe) {
                uint32_t ph = hashU(hVal + uint32_t(probe) * 2654435761u);
                int tx = int(ph % uint32_t(W));
                int ty = int(((ph >> 12) % uint32_t(std::max(1, H - 16))) + 8u);
                size_t ti = size_t(ty) * size_t(W) + size_t(tx);
                float elev = crust_[ti].w - u.seaLevelOffset;
                const Vec4f& tDat = tectonic_[ti];
                const Vec4f& cDat = climate_[ti];
                const Vec4f& pDat = province_[ti];
                if (kindSel == 0u && (tDat.w > 0.35f || pDat.x > 0.45f || mantle_[ti].x > 0.55f)) {
                    bestX = tx; bestY = ty; found = true; break;
                }
                if (kindSel == 1u && (tDat.y > 0.25f || pDat.y > 0.45f)) {
                    bestX = tx; bestY = ty; found = true; break;
                }
                if (kindSel == 2u && elev < -0.5f && tDat.y > 0.15f) {
                    bestX = tx; bestY = ty; found = true; break;
                }
                if (kindSel == 3u && elev < 0.0f && cDat.x > 22.5f && std::abs(float(ty) / float(H) - 0.5f) > 0.06f && std::abs(float(ty) / float(H) - 0.5f) < 0.24f) {
                    bestX = tx; bestY = ty; found = true; break;
                }
            }
            if (found) {
                float eu = (float(bestX) + 0.5f) * invW;
                float ev = (float(bestY) + 0.5f) * invH;
                float rad = 0.032f;
                int yMin = std::max(0, bestY - int(rad * float(H)));
                int yMax = std::min(H - 1, bestY + int(rad * float(H)));
                for (int y = yMin; y <= yMax; ++y) {
                    float vy = (float(y) + 0.5f) * invH;
                    for (int dx = -int(rad * float(W)); dx <= int(rad * float(W)); ++dx) {
                        int x = wrapX(bestX + dx, W);
                        float ux = (float(x) + 0.5f) * invW;
                        float d = sphereWrapDist(ux, vy, eu, ev);
                        if (d >= rad) continue;
                        float f = 1.0f - d / rad; f = f * f;
                        size_t idx = size_t(y) * size_t(W) + size_t(x);
                        if (kindSel == 0u) {
                            hazard_[idx].w = clampf(hazard_[idx].w + f * 1.05f, 0.0f, 1.25f);
                            hazard_[idx].x = clampf(hazard_[idx].x + f * 0.45f, 0.0f, 1.5f);
                            flora_[idx].z = clampf(flora_[idx].z + f * 0.72f, 0.0f, 1.0f);
                            flora_[idx].w = clampf(flora_[idx].w + f * 0.45f, 0.0f, 1.0f);
                        } else if (kindSel == 1u) {
                            hazard_[idx].x = clampf(hazard_[idx].x + f * 1.25f, 0.0f, 1.5f);
                        } else if (kindSel == 2u) {
                            hazard_[idx].y = clampf(hazard_[idx].y + f * 1.20f, -1.0f, 1.5f);
                            hazard_[idx].x = clampf(hazard_[idx].x + f * 0.75f, 0.0f, 1.5f);
                        } else {
                            hazard_[idx].z = clampf(hazard_[idx].z + f * 1.05f, 0.0f, 1.25f);
                            atmo_[idx].z = clampf(atmo_[idx].z - f * 0.25f, 0.06f, 0.9f);
                            if (useCloud) {
                                cloud_[idx].y = clampf(cloud_[idx].y + f * 0.65f, 0.0f, 1.0f);
                                cloud_[idx].w = clampf(cloud_[idx].w + f * 0.80f, 0.0f, 1.0f);
                            }
                        }
                    }
                }
                const char* labels[4] = { "ERUPTION DETECTED", "QUAKE RUPTURE", "TSUNAMI GENERATED", "CYCLONE FORMED" };
                DisasterKind kinds[4] = { DisasterKind::Eruption, DisasterKind::Quake, DisasterKind::Tsunami, DisasterKind::Cyclone };
                pushDisasterEvent(kinds[kindSel], eu, ev, 0.8f, labels[kindSel]);
            }
        }
    }
}

void CpuBackend::refreshVisualCache(const SimUniforms& u) {
    const int W = int(gridW_), H = int(gridH_);
    const auto& inC = crust_; const auto& inL = climate_;
    const auto& inHy = hydro_;
    parallelRows(H, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float absLat = std::abs((float(y) + 0.5f) / float(H) - 0.5f) * 2.0f;
            for (int x = 0; x < W; ++x) {
                float eL = fetch(inC, x - 1, y, W, H).w - u.seaLevelOffset;
                float eR = fetch(inC, x + 1, y, W, H).w - u.seaLevelOffset;
                float eD = fetch(inC, x, y - 1, W, H).w - u.seaLevelOffset;
                float eU = fetch(inC, x, y + 1, W, H).w - u.seaLevelOffset;
                Vec3f n = norm3(v3(-(eR - eL) * 1.15f, -(eU - eD) * 1.15f, 1.0f));
                size_t i = size_t(y) * size_t(W) + size_t(x);
                float elev = inC[i].w - u.seaLevelOffset;
                float bid = classifyBiomeCpu(elev, inL[i].x, inL[i].y, inL[i].z,
                                             inHy[i].x, inHy[i].z, inHy[i].w, inC[i].x, absLat);
                normalBiome_[i] = { n.x, n.y, n.z, bid };
            }
        }
    });
}

void CpuBackend::updateSliceSample(const SimUniforms& u) {
    const int W = int(gridW_), H = int(gridH_);
    const bool useCloud = (fullWeatherEnabled_ && cloud_.size() == size_t(W) * size_t(H));
    for (uint32_t idx = 0; idx < kSliceSamples; ++idx) {
        float t = float(idx) / float(kSliceSamples - 1u);
        float du = u.sliceEndU - u.sliceStartU; du -= std::floor(du + 0.5f);
        float su = fractf(u.sliceStartU + du * t + 1.0f);
        float sv = clampf(mixf(u.sliceStartV, u.sliceEndV, t), 0.001f, 0.999f);
        const Vec4f& c = sampleNearest(crust_, su, sv, W, H);
        const Vec4f& tc = sampleNearest(tectonic_, su, sv, W, H);
        const Vec4f& m = sampleNearest(mantle_, su, sv, W, H);
        const Vec4f& l = sampleNearest(climate_, su, sv, W, H);
        const Vec4f cl = useCloud ? sampleNearest(cloud_, su, sv, W, H) : Vec4f{};
        GpuSliceColumn col{};
        col.continentalThick = c.x; col.oceanicThick = c.y; col.sedimentDepth = c.z; col.elevation = c.w;
        col.plateId = tc.x; col.stress = tc.y; col.upliftSubduct = tc.z; col.magmaFlux = tc.w;
        col.mantleHeat = m.x; col.lithoTemp = m.y; col.crustAge = m.z; col.seismic = m.w;
        col.surfaceTemp = l.x; col.precip = l.y; col.iceThick = l.z;
        col.cloudDensity = useCloud ? clampf(std::max(cl.w, std::max(cl.y, cl.x * 0.75f + cl.z * 0.48f)), 0.0f, 1.0f) : 0.0f;
        sliceCols_[idx] = col;
    }
}

void CpuBackend::requestCursorTelemetry(float u, float v, float seaLevelOffset) {
    if (!simInitialized_) return;
    lastSeaLevelOffset_ = seaLevelOffset;
    int W = int(gridW_), H = int(gridH_);
    int px = int(std::min(gridW_ - 1u, uint32_t(clampf(u, 0.0f, 0.9999f) * float(W))));
    int py = int(std::min(gridH_ - 1u, uint32_t(clampf(v, 0.0f, 0.9999f) * float(H))));
    size_t i = size_t(py) * size_t(W) + size_t(px);
    const bool useCloud = (fullWeatherEnabled_ && cloud_.size() == size_t(W) * size_t(H));

    const Vec4f& c = crust_[i];
    const Vec4f& t = tectonic_[i];
    const Vec4f& a = atmo_[i];
    const Vec4f& l = climate_[i];
    const Vec4f cl = useCloud ? cloud_[i] : Vec4f{};
    const Vec4f& fl = flora_[i];
    const Vec4f& hz = hazard_[i];
    const Vec4f& hy = hydro_[i];
    const Vec4f& pv = province_[i];
    const Vec4f& oc = ocean_[i];
    const Vec4f& nb = normalBiome_[i];

    telemetry_.valid = true;
    telemetry_.u = u; telemetry_.v = v;
    telemetry_.continentalKm = c.x; telemetry_.oceanicKm = c.y; telemetry_.sedimentKm = c.z;
    telemetry_.elevationKm = c.w - seaLevelOffset;
    telemetry_.plateId = uint32_t(std::clamp(std::lround(t.x), 0l, long(numPlates_ - 1)));
    telemetry_.stress = t.y; telemetry_.magmaFlux = t.w;
    telemetry_.windSpeed = std::hypot(a.x, a.y);
    telemetry_.tempC = l.x; telemetry_.precip = l.y; telemetry_.iceThick = l.z;
    telemetry_.cloud = useCloud ? clampf(std::max(cl.w, std::max(cl.y, cl.x * 0.75f + cl.z * 0.48f)), 0.0f, 1.0f) : 0.0f;
    telemetry_.biomeId = uint32_t(std::clamp(std::lround(nb.w), 0l, long(kBiomeCount - 1u)));
    telemetry_.flora = fl.x;
    telemetry_.ash = fl.z;
    telemetry_.seismic = hz.x;
    telemetry_.waveHeight = hz.y;
    telemetry_.cyclone = hz.z;
    telemetry_.riverFlow = hy.x;
    telemetry_.precipRate = hy.y;
    telemetry_.wetness = hy.z;
    telemetry_.lakeDepthKm = hy.w;
    telemetry_.snowPhase = smoothstepf(2.5f, -2.5f, l.x);
    telemetry_.volcanicArc = pv.x;
    telemetry_.riftIntensity = pv.y;
    telemetry_.lipBasaltKm = pv.z;
    telemetry_.oceanCurrSpeed = std::hypot(oc.x, oc.y);
    telemetry_.sstAnomaly = oc.z;
    telemetry_.upwelling = oc.w;
}

void CpuBackend::pollCursorTelemetry() {
    // Synchronous on CPU; already up-to-date in requestCursorTelemetry.
}

bool CpuBackend::exportSnapshot(WorldSnapshot& outSnap, uint32_t seed, float timeMa, float seasonPhase,
                                const ClimateParams& climate, const SliceState& slice) const {
    if (!simInitialized_) return false;
    size_t n = size_t(gridW_) * size_t(gridH_);
    outSnap.gridW = gridW_; outSnap.gridH = gridH_;
    outSnap.seed = seed; outSnap.numPlates = numPlates_;
    outSnap.timeMa = timeMa; outSnap.seasonPhase = seasonPhase;
    outSnap.climate = climate; outSnap.slice = slice;
    outSnap.plates = plates_;

    outSnap.crustBytes.resize(n * 16);
    outSnap.tectonicBytes.resize(n * 16);
    std::memcpy(outSnap.crustBytes.data(), crust_.data(), n * 16);
    std::memcpy(outSnap.tectonicBytes.data(), tectonic_.data(), n * 16);

    auto packRGBA16 = [&](const std::vector<Vec4f>& src, std::vector<uint8_t>& dst) {
        dst.resize(n * 8);
        uint16_t* out = reinterpret_cast<uint16_t*>(dst.data());
        for (size_t i = 0; i < n; ++i) {
            out[i * 4 + 0] = floatToHalf(src[i].x);
            out[i * 4 + 1] = floatToHalf(src[i].y);
            out[i * 4 + 2] = floatToHalf(src[i].z);
            out[i * 4 + 3] = floatToHalf(src[i].w);
        }
    };
    packRGBA16(mantle_, outSnap.mantleBytes);
    packRGBA16(atmo_, outSnap.atmoBytes);
    packRGBA16(climate_, outSnap.climateBytes);
    packRGBA16(flora_, outSnap.floraBytes);
    packRGBA16(hazard_, outSnap.hazardBytes);
    packRGBA16(hydro_, outSnap.hydroBytes);
    packRGBA16(province_, outSnap.provinceBytes);
    packRGBA16(ocean_, outSnap.oceanBytes);

    if (fullWeatherEnabled_ && cloud_.size() == n) {
        outSnap.cloudBytes.resize(n * 4);
        for (size_t i = 0; i < n; ++i) {
            const Vec4f& cl = cloud_[i];
            outSnap.cloudBytes[i * 4 + 0] = uint8_t(clampf(cl.x, 0.0f, 1.0f) * 255.0f + 0.5f);
            outSnap.cloudBytes[i * 4 + 1] = uint8_t(clampf(cl.y, 0.0f, 1.0f) * 255.0f + 0.5f);
            outSnap.cloudBytes[i * 4 + 2] = uint8_t(clampf(cl.z, 0.0f, 1.0f) * 255.0f + 0.5f);
            outSnap.cloudBytes[i * 4 + 3] = uint8_t(clampf(cl.w, 0.0f, 1.0f) * 255.0f + 0.5f);
        }
    } else {
        outSnap.cloudBytes.clear();
    }
    return true;
}

bool CpuBackend::importSnapshot(const WorldSnapshot& snap, const ClimateParams& climate) {
    if (!simInitialized_ || snap.gridW != gridW_ || snap.gridH != gridH_) return false;
    tectonicWorker_.invalidate();
    ensureCloudBuffer();
    size_t n = size_t(gridW_) * size_t(gridH_);
    worldSeed_ = snap.seed;
    splitAccumMa_ = 0.0f;
    splitCount_ = 0;
    numPlates_ = snap.numPlates;
    plates_ = snap.plates;

    std::memcpy(crust_.data(), snap.crustBytes.data(), std::min(snap.crustBytes.size(), n * 16));
    std::memcpy(tectonic_.data(), snap.tectonicBytes.data(), std::min(snap.tectonicBytes.size(), n * 16));

    auto unpackRGBA16 = [&](const std::vector<uint8_t>& src, std::vector<Vec4f>& dst) {
        if (src.size() < n * 8) return false;
        const uint16_t* in = reinterpret_cast<const uint16_t*>(src.data());
        for (size_t i = 0; i < n; ++i) {
            dst[i] = { halfToFloat(in[i * 4 + 0]), halfToFloat(in[i * 4 + 1]),
                       halfToFloat(in[i * 4 + 2]), halfToFloat(in[i * 4 + 3]) };
        }
        return true;
    };
    unpackRGBA16(snap.mantleBytes, mantle_);
    unpackRGBA16(snap.atmoBytes, atmo_);
    unpackRGBA16(snap.climateBytes, climate_);

    if (!unpackRGBA16(snap.floraBytes, flora_)) {
        seedFloraFromClimate(climate.seaLevelOffset);
    }
    if (!unpackRGBA16(snap.hazardBytes, hazard_)) {
        std::fill(hazard_.begin(), hazard_.end(), Vec4f{});
    }
    if (!unpackRGBA16(snap.hydroBytes, hydro_)) {
        seedHydroFromClimate(climate.seaLevelOffset);
    }
    if (!unpackRGBA16(snap.provinceBytes, province_)) {
        seedProvinceFromBlueprint();
    }
    if (!unpackRGBA16(snap.oceanBytes, ocean_)) {
        seedOceanFromClimate(climate.seaLevelOffset);
    }

    if (fullWeatherEnabled_ && cloud_.size() == n) {
        if (snap.cloudBytes.size() >= n * 4) {
            for (size_t i = 0; i < n; ++i) {
                cloud_[i] = {
                    float(snap.cloudBytes[i * 4 + 0]) / 255.0f,
                    float(snap.cloudBytes[i * 4 + 1]) / 255.0f,
                    float(snap.cloudBytes[i * 4 + 2]) / 255.0f,
                    float(snap.cloudBytes[i * 4 + 3]) / 255.0f
                };
            }
        } else {
            std::fill(cloud_.begin(), cloud_.end(), Vec4f{});
        }
    }

    SimUniforms u{};
    u.gridW = gridW_; u.gridH = gridH_; u.numPlates = numPlates_; u.seed = snap.seed;
    u.seaLevelOffset = climate.seaLevelOffset;
    u.sliceStartU = snap.slice.startU; u.sliceStartV = snap.slice.startV;
    u.sliceEndU = snap.slice.endU; u.sliceEndV = snap.slice.endV;
    u.isGlobe = fullWeatherEnabled_ ? 2.0f : 0.0f;
    lastSeaLevelOffset_ = climate.seaLevelOffset;
    refreshVisualCache(u);
    updateSliceSample(u);
    updateVitals(climate.seaLevelOffset);
    return true;
}

// ------------------------------------------------------------------------------
// IHudCanvas recording
// ------------------------------------------------------------------------------
void CpuBackend::beginHudFrame() { hudCmds_.clear(); }

void CpuBackend::pushRect(float x, float y, float w, float h, HudColor col) {
    hudCmds_.push_back({ false, x, y, w, h, 0, 0, 0, 0, col });
}

void CpuBackend::pushRectOutline(float x, float y, float w, float h, float t, HudColor col) {
    pushRect(x, y, w, t, col);
    pushRect(x, y + h - t, w, t, col);
    pushRect(x, y + t, t, std::max(0.0f, h - 2.0f * t), col);
    pushRect(x + w - t, y + t, t, std::max(0.0f, h - 2.0f * t), col);
}

void CpuBackend::pushText(float x, float y, float scale, HudColor col, std::string_view text) {
    float cx = x;
    float gw = float(FontAtlasData::kGlyphW) * scale;
    float gh = float(FontAtlasData::kGlyphH) * scale;
    for (char ch : text) {
        if (ch == '\n') { cx = x; y += gh + 2.0f * scale; continue; }
        if (ch != ' ') {
            float u0, v0, u1, v1;
            fontAtlas_.glyphUV(ch, u0, v0, u1, v1);
            hudCmds_.push_back({ true, cx, y, gw, gh, u0, v0, u1, v1, col });
        }
        cx += gw;
    }
}

float CpuBackend::measureText(float scale, std::string_view text) const {
    return float(text.size()) * float(FontAtlasData::kGlyphW) * scale;
}

// ------------------------------------------------------------------------------
// Software Rasterizer (World, Slice, HUD) -> SDL_Renderer streaming texture
// ------------------------------------------------------------------------------
void CpuBackend::ensureFramebuffer(int w, int h) {
    if (w == fbW_ && h == fbH_ && fbTex_) return;
    fbW_ = std::max(1, w);
    fbH_ = std::max(1, h);
    framebuffer_.assign(size_t(fbW_) * size_t(fbH_), 0xFF120B06u);
    if (fbTex_) SDL_DestroyTexture(fbTex_);
    fbTex_ = SDL_CreateTexture(sdlRenderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, fbW_, fbH_);
}

void CpuBackend::rasterizeWorld(int fbW, int fbH, const WorldRenderUniforms& u) {
    const int W = int(gridW_), H = int(gridH_);
    const float aspect = std::max(0.1f, u.viewportAspect);
    const float spanU = 1.0f / u.camZoom;
    const float spanV = spanU * (2.0f / aspect);
    const Vec3f sunDir = norm3(v3(u.sunDirX, u.sunDirY, u.sunDirZ));
    const bool isGlobe = (u.isGlobe > 0.5f);
    const bool needRelief = (u.lensW0[0] > 0.005f);
    const bool needTect   = (u.lensW0[1] > 0.005f);
    const bool needElev   = (u.lensW0[2] > 0.005f);
    const bool needTemp   = (u.lensW0[3] > 0.005f);
    const bool needRain   = (u.lensW1[0] > 0.005f);
    const bool needWind   = (u.lensW1[1] > 0.005f);
    const bool needCrust  = (u.lensW1[2] > 0.005f);
    const bool needMagma  = (u.lensW1[3] > 0.005f);
    const bool needFlora  = (u.lensW2[0] > 0.005f);
    const bool needCurr   = (u.globeRight[3] > 0.005f);
    const bool showCurr   = (u.globeUp[3] > 0.5f);
    const bool needBounds = (u.showBoundaries > 0.5f || u.lensW0[1] > 0.01f);
    const bool useCloud = (fullWeatherEnabled_ && cloud_.size() == size_t(W) * size_t(H));
    const bool fullWeather = useCloud && ((u.globeFwd[3] > 0.5f) || fullWeatherEnabled_);
    const bool needClouds = (needRelief && u.showClouds > 0.5f && fullWeather);
    const bool needAtmo   = needWind;
    const bool needClim   = (needRelief || needTemp || needRain);
    const bool needProv   = (needRelief || needTect || needCrust || needMagma);
    const bool needOcean  = (needCurr || showCurr);

    const float invWSum = 1.0f / std::max(0.0001f, u.lensW0[0] + u.lensW0[1] + u.lensW0[2] + u.lensW0[3] +
                                                   u.lensW1[0] + u.lensW1[1] + u.lensW1[2] + u.lensW1[3] + u.lensW2[0] + u.globeRight[3]);
    const float invFbW = 1.0f / float(fbW);
    const float invFbH = 1.0f / float(fbH);
    const float halfSpanU = 0.5f * spanU;
    const float halfSpanV = 0.5f * spanV;
    const float seisPulse = 0.65f + 0.35f * std::sin(u.timeSec * 14.0f);
    const float timeFlick = u.timeSec * 7.0f;

    // Globe basis vectors (matches Camera.hpp)
    const Vec3f gRight = v3(u.globeRight[0], u.globeRight[1], u.globeRight[2]);
    const Vec3f gUp    = v3(u.globeUp[0],    u.globeUp[1],    u.globeUp[2]);
    const Vec3f gFwd   = v3(u.globeFwd[0],   u.globeFwd[1],   u.globeFwd[2]);
    const float gDist  = std::max(1.08f, u.lensW2[1]);
    const int interpMode = std::clamp(int(u.lensW2[2] + 0.5f), 0, 2);
    const bool showRivers = (u.lensW2[3] > 0.5f);
    const bool smoothAA = (interpMode == 2);
    const Vec3f ro     = mul3(gFwd, gDist);
    const float fovTan = 0.44f;

    const auto& crustC = crust_;
    const auto& tectC  = tectonic_;
    const auto& mantC  = mantle_;
    const auto& atmoC  = atmo_;
    const auto& climC  = climate_;
    const auto& cldC   = cloud_;
    const auto& flC    = flora_;
    const auto& hzC    = hazard_;
    const auto& hyC    = hydro_;
    const auto& pvC    = province_;
    const auto& ocC    = ocean_;

    parallelRows(fbH, [&](int y0, int y1) {
        for (int py = y0; py < y1; ++py) {
            float sv = (float(py) + 0.5f) * invFbH;
            float ndcY = (1.0f - sv) * 2.0f - 1.0f;
            float ndcYTop = sv * 2.0f - 1.0f;
            uint32_t* row = framebuffer_.data() + size_t(py) * size_t(fbW);

            if (!isGlobe) {
                float mapV = u.camCenterV + ndcY * halfSpanV;
                if (mapV < 0.0f || mapV > 1.0f) {
                    float poleEdge = std::min(std::abs(mapV), std::abs(mapV - 1.0f));
                    Vec3f space = mix3(v3(0.055f, 0.095f, 0.145f), v3(0.015f, 0.025f, 0.042f), smoothstepf(0.0f, 0.18f, poleEdge));
                    std::fill(row, row + fbW, packRGBA(space.x, space.y, space.z, 1.0f));
                    continue;
                }
            }

            const float syV = (sv - 0.5f) * (sv - 0.5f);

            for (int px = 0; px < fbW; ++px) {
                float su = (float(px) + 0.5f) * invFbW;
                float ndcX = su * 2.0f - 1.0f;

                float mapU = 0.5f, mapV = 0.5f;
                float globeLimb = 0.0f;
                float globeSunShade = 1.0f;

                if (isGlobe) {
                    float rpx = ndcX * aspect * fovTan;
                    float rpy = -ndcYTop * fovTan;
                    Vec3f rd = norm3(add3(add3(mul3(gRight, rpx), mul3(gUp, rpy)), mul3(gFwd, -1.0f)));
                    float b = dot3(ro, rd);
                    float c = dot3(ro, ro) - 1.0f;
                    float disc = b * b - c;
                    if (disc < 0.0f) {
                        // Deep orbital space + atmospheric Fresnel halo around planet limb
                        float minDist = std::sqrt(std::max(0.0f, c - b * b));
                        float halo = std::exp(-std::max(0.0f, minDist - 1.0f) * 14.0f);
                        Vec3f space = add3(v3(0.012f, 0.020f, 0.036f), mul3(v3(0.18f, 0.52f, 0.85f), halo * 0.55f));
                        row[px] = packRGBA(space.x, space.y, space.z, 1.0f);
                        continue;
                    }
                    float tHit = -b - std::sqrt(disc);
                    Vec3f hit = add3(ro, mul3(rd, tHit));
                    float lon = std::atan2(hit.x, hit.z);
                    float lat = std::asin(clampf(hit.y, -1.0f, 1.0f));
                    mapU = fractf(lon / (2.0f * kPi) + 0.5f);
                    mapV = clampf(0.5f - lat / kPi, 0.0005f, 0.9995f);
                    float ndv = clampf(-dot3(hit, rd), 0.0f, 1.0f);
                    globeLimb = std::pow(1.0f - ndv, 3.0f);
                    globeSunShade = 0.72f + 0.36f * clampf(dot3(hit, norm3(add3(mul3(gFwd, 0.65f), mul3(sunDir, 0.55f)))), 0.0f, 1.0f);
                } else {
                    mapU = fractf(u.camCenterU + ndcX * halfSpanU + 1.0f);
                    mapV = u.camCenterV + ndcY * halfSpanV;
                }

                const int nearY = clampY(int(mapV * float(H)), H);
                const int nearX = wrapX(int(mapU * float(W)), W);
                const int dithY = (int(mapV * 256.0f) & 255) << 8;

                const Vec4f crust = sampleFiltered(crustC, mapU, mapV, W, H, interpMode);
                const Vec4f& tectN = tectC[size_t(nearY) * size_t(W) + size_t(nearX)];
                const Vec4f tectS = sampleFiltered(tectC, mapU, mapV, W, H, interpMode);
                const Vec4f mant = sampleFiltered(mantC, mapU, mapV, W, H, interpMode);
                const Vec4f fl   = sampleFiltered(flC, mapU, mapV, W, H, interpMode);
                const Vec4f hz   = sampleFiltered(hzC, mapU, mapV, W, H, interpMode);
                const Vec4f hy   = sampleFiltered(hyC, mapU, mapV, W, H, interpMode);
                const Vec4f pv   = needProv ? sampleFiltered(pvC, mapU, mapV, W, H, interpMode) : Vec4f{};
                const Vec4f oc   = needOcean ? sampleFiltered(ocC, mapU, mapV, W, H, interpMode) : Vec4f{};
                const Vec4f atmo = needAtmo ? sampleFiltered(atmoC, mapU, mapV, W, H, interpMode) : Vec4f{};
                const Vec4f clim = needClim ? sampleFiltered(climC, mapU, mapV, W, H, interpMode) : Vec4f{};
                const Vec4f cld  = needClouds ? sampleFiltered(cldC, mapU, mapV, W, H, interpMode) : Vec4f{};
                const Vec4f nb = sampleFiltered(normalBiome_, mapU, mapV, W, H, (interpMode == 0) ? 0 : 1);
                const float biomeIdNear = normalBiome_[size_t(nearY) * size_t(W) + size_t(nearX)].w;

                const float elev = crust.w - u.seaLevelOffset;
                const float nz = std::max(0.08f, nb.z);
                const float invNL = 1.0f / std::sqrt(nb.x * nb.x + nb.y * nb.y + nz * nz);
                const float ndl = clampf((nb.x * sunDir.x + nb.y * sunDir.y + nz * sunDir.z) * invNL, 0.0f, 1.0f);
                const float shade = (elev < 0.0f) ? (0.68f + 0.48f * ndl) : (0.42f + 0.72f * ndl);

                int pid = int(tectN.x + 0.5f);
                if (pid < 0) pid = 0;
                else if (pid >= int(numPlates_)) pid = int(numPlates_) - 1;

                // Coherent-edge guard prevents isolated single-pixel noise from flood-filling amber stripes
                float bEdge = 0.0f;
                if (needBounds) {
                    const int pidL = int(fetch(tectC, nearX - 1, nearY, W, H).x + 0.5f);
                    const int pidR = int(fetch(tectC, nearX + 1, nearY, W, H).x + 0.5f);
                    const int pidU = int(fetch(tectC, nearX, nearY - 1, W, H).x + 0.5f);
                    const int pidD = int(fetch(tectC, nearX, nearY + 1, W, H).x + 0.5f);
                    int diffCnt = (pidL != pid) + (pidR != pid) + (pidU != pid) + (pidD != pid);
                    bool sandwiched = (pidL != pid && pidL == pidR) || (pidU != pid && pidU == pidD);
                    if (!sandwiched && diffCnt >= 1 && diffCnt <= 2 && (pidR != pid || pidD != pid)) {
                        bEdge = 1.0f;
                    }
                }

                Vec3f color{ 0, 0, 0 };
                Vec3f lavaCol = (tectS.w > 0.32f || hz.w > 0.12f || needMagma)
                    ? mix3(v3(0.910f, 0.365f, 0.165f), v3(1.0f, 0.682f, 0.259f), smoothstepf(0.32f, 1.0f, std::max(tectS.w, hz.w)))
                    : Vec3f{};
                const float flicker = (tectS.w > 0.32f || hz.w > 0.12f || needMagma)
                    ? (0.85f + 0.15f * std::sin(timeFlick + mapU * 120.0f + mapV * 80.0f))
                    : 1.0f;

                if (needRelief) {
                    // Bilinear periodic dither LUT sampling (eliminates 256x256 hard square tiles!)
                    const float dfx = mapU * 96.0f;
                    const float dfy = mapV * 48.0f;
                    const int dx0 = ((int(std::floor(dfx)) % 96) + 96) % 96;
                    const int dx1 = (dx0 + 1) % 96;
                    const int dy0 = ((int(std::floor(dfy)) % 48) + 48) % 48;
                    const int dy1 = (dy0 + 1) % 48;
                    const float sfx = dfx - std::floor(dfx);
                    const float sfy = dfy - std::floor(dfy);
                    const float tx = sfx * sfx * (3.0f - 2.0f * sfx);
                    const float ty = sfy * sfy * (3.0f - 2.0f * sfy);
                    const float d00 = float(ditherLut_[size_t((dy0 << 8) | dx0)]);
                    const float d10 = float(ditherLut_[size_t((dy0 << 8) | dx1)]);
                    const float d01 = float(ditherLut_[size_t((dy1 << 8) | dx0)]);
                    const float d11 = float(ditherLut_[size_t((dy1 << 8) | dx1)]);
                    const float seedVar = mixf(mixf(d00, d10, tx), mixf(d01, d11, tx), ty) * (1.0f / 255.0f);
                    (void)dithY;
                    Vec3f baseBiom = biomeColorCpu(elev, clim.x, clim.y, clim.z, hy.x, seedVar,
                                                   fl.x, fl.y, fl.z, fl.w, biomeIdNear, hy.z, showRivers,
                                                   crust.x, crust.z, mapU, mapV);
                    // Basalt trap & active arc/rift accents on natural relief
                    if (pv.z > 0.45f && elev > 0.0f) {
                        baseBiom = mix3(baseBiom, v3(0.22f, 0.20f, 0.23f), clampf((pv.z - 0.45f) * 0.14f, 0.0f, 0.48f));
                    }
                    if (pv.y > 0.35f && elev > -0.8f) {
                        baseBiom = mix3(baseBiom, v3(0.45f, 0.26f, 0.18f), clampf((pv.y - 0.35f) * 0.35f, 0.0f, 0.28f));
                    }
                    Vec3f lR = mul3(baseBiom, shade);
                    float coastBevel = 1.0f - smoothstepf(0.0f, 0.055f, std::abs(elev));
                    lR = mix3(lR, v3(0.05f, 0.10f, 0.14f), coastBevel * (smoothAA ? 0.28f : 0.36f));
                    if (smoothAA) {
                        float coastBand = 1.0f - smoothstepf(0.0f, 0.09f, std::abs(elev));
                        lR = mix3(lR, mul3(v3(0.32f, 0.66f, 0.74f), 0.78f + 0.25f * ndl), coastBand * 0.22f);
                    }
                    if (hy.w > 0.04f && (elev > 0.0f || crust.x >= 12.0f)) {
                        float lFrac = smoothstepf(0.04f, 0.45f, hy.w);
                        Vec3f lakeCol = mix3(v3(0.11f, 0.42f, 0.62f), v3(0.06f, 0.24f, 0.44f), lFrac);
                        lR = mix3(lR, mul3(lakeCol, 0.82f + 0.24f * ndl), clampf(0.45f + 0.48f * lFrac, 0.0f, 0.94f));
                    }
                    if (tectS.w > 0.32f) lR = add3(lR, mul3(lavaCol, smoothstepf(0.32f, 1.0f, tectS.w) * 0.48f * flicker));
                    const float molten = smoothstepf(0.56f, 0.94f, mant.y) * clampf(0.45f + 0.55f * (1.0f - smoothstepf(10.0f, 34.0f, crust.x)), 0.0f, 1.0f);
                    if (molten > 0.02f) {
                        const float vein = smoothstepf(0.36f, 0.78f, std::max(tectS.w, mant.x * 0.78f));
                        const Vec3f basaltScum = mul3(mix3(v3(0.10f, 0.08f, 0.09f), v3(0.24f, 0.12f, 0.08f), vein), 0.72f + 0.35f * ndl);
                        const Vec3f magmaOcean = mix3(basaltScum, mul3(lavaCol, flicker), vein * 0.92f);
                        lR = mix3(lR, magmaOcean, molten * 0.92f);
                    }
                    if (needClouds) {
                        const float shU = fractf(mapU - sunDir.x * 0.0038f + 1.0f);
                        const float shV = clampf(mapV - sunDir.y * 0.0038f, 0.001f, 0.999f);
                        const Vec4f shCld = sampleFiltered(cldC, shU, shV, W, H, (interpMode == 0) ? 0 : 1);
                        const float shAlpha = clampf(smoothstepf(0.22f, 0.85f, shCld.x) * 0.28f +
                                                     smoothstepf(0.20f, 0.82f, shCld.y) * 0.36f +
                                                     smoothstepf(0.20f, 0.82f, shCld.w) * 0.45f, 0.0f, 0.48f);
                        lR = mul3(lR, 1.0f - shAlpha * 0.50f);

                        const float cCum   = smoothstepf(0.18f, 0.78f, cld.x);
                        const float cFront = smoothstepf(0.16f, 0.74f, cld.y);
                        const float cCir   = smoothstepf(0.18f, 0.82f, cld.z);
                        const float cStorm = smoothstepf(0.16f, 0.70f, std::max(hz.z * 0.85f, cld.w));

                        if (cCum > 0.01f) {
                            Vec3f cumCol = mix3(v3(0.76f, 0.82f, 0.89f), v3(0.99f, 0.99f, 0.97f), ndl * 0.65f + 0.35f);
                            lR = mix3(lR, cumCol, cCum * 0.84f);
                        }
                        if (cFront > 0.01f) {
                            Vec3f frCol = mix3(v3(0.66f, 0.73f, 0.82f), v3(0.95f, 0.97f, 1.00f), ndl * 0.58f + 0.42f);
                            lR = mix3(lR, frCol, cFront * 0.88f);
                        }
                        if (cCir > 0.01f) {
                            lR = mix3(lR, v3(0.93f, 0.96f, 1.00f), cCir * 0.52f);
                        }
                        if (cStorm > 0.01f) {
                            Vec3f stCol = mix3(v3(0.84f, 0.88f, 0.94f), v3(1.00f, 1.00f, 1.00f), ndl * 0.50f + 0.50f);
                            lR = mix3(lR, stCol, cStorm * 0.94f);
                        }
                    }
                    color = add3(color, mul3(lR, u.lensW0[0]));
                }
                if (needTect) {
                    const GpuPlate& p = plates_[size_t(pid)];
                    Vec3f lT = mix3(mul3(v3(p.colorR, p.colorG, p.colorB), 0.62f + 0.42f * ndl), v3(0.08f, 0.11f, 0.15f), (elev < 0.0f) ? 0.25f : 0.0f);
                    lT = mix3(lT, v3(0.85f, 0.22f, 0.22f), clampf(tectS.y * 0.85f, 0.0f, 1.0f));
                    if (pv.x > 0.25f) lT = mix3(lT, v3(1.0f, 0.46f, 0.16f), clampf(pv.x * 0.65f, 0.0f, 0.75f));
                    if (pv.y > 0.25f) lT = mix3(lT, v3(0.28f, 0.88f, 0.96f), clampf(pv.y * 0.65f, 0.0f, 0.75f));
                    lT = mix3(lT, v3(0.96f, 0.75f, 0.22f), bEdge * 0.85f);
                    if (tectS.z < -0.15f) lT = mix3(lT, v3(0.22f, 0.78f, 0.95f), clampf(-tectS.z, 0.0f, 1.0f) * 0.6f);
                    color = add3(color, mul3(lT, u.lensW0[1]));
                }
                if (needElev) {
                    Vec3f lE = mul3(heatmapElevCpu(elev), 0.72f + 0.38f * ndl);
                    if (std::abs(fractf(elev * 1.25f) - 0.5f) < 0.04f) lE = mul3(lE, 0.82f);
                    if (std::abs(elev) < 0.06f) lE = v3(0.96f, 0.98f, 1.0f);
                    color = add3(color, mul3(lE, u.lensW0[2]));
                }
                if (needTemp) {
                    Vec3f lTe = mul3(heatmapTempCpu(clim.x), 0.78f + 0.28f * ndl);
                    if (std::abs(elev) < 0.05f) lTe = mix3(lTe, v3(0.08f, 0.08f, 0.08f), 0.55f);
                    color = add3(color, mul3(lTe, u.lensW0[3]));
                }
                if (needRain) {
                    Vec3f lRa = mul3(heatmapRainCpu(std::max(clim.y, hy.y)), 0.76f + 0.28f * ndl);
                    if (hy.w > 0.15f) lRa = mix3(lRa, v3(0.84f, 0.91f, 0.99f), smoothstepf(0.15f, 0.85f, hy.w) * 0.52f);
                    if (showRivers && elev > 0.0f && hy.x > 0.14f) {
                        lRa = mix3(lRa, v3(0.28f, 0.88f, 1.0f), smoothstepf(0.14f, 0.62f, hy.x) * 0.85f);
                    }
                    if (std::abs(elev) < 0.05f) lRa = mix3(lRa, v3(0.06f, 0.12f, 0.18f), 0.6f);
                    color = add3(color, mul3(lRa, u.lensW1[0]));
                }
                if (needWind) {
                    float ws = clampf(std::sqrt(atmo.x * atmo.x + atmo.y * atmo.y) / 1.1f, 0.0f, 1.0f);
                    Vec3f lW = mix3(v3(0.08f, 0.16f, 0.28f), v3(0.18f, 0.78f, 0.86f), ws);
                    lW = mix3(lW, v3(0.98f, 0.84f, 0.28f), smoothstepf(0.55f, 0.95f, ws));
                    if (std::abs(fractf(atmo.z * 14.0f) - 0.5f) < 0.045f) lW = mix3(lW, v3(1, 1, 1), 0.42f);
                    color = add3(color, mul3(lW, u.lensW1[1]));
                }
                if (needCrust) {
                    Vec3f lC;
                    if (crust.x >= 4.0f) {
                        if (elev < 0.0f) {
                            lC = mix3(v3(0.18f, 0.48f, 0.56f), v3(0.46f, 0.66f, 0.52f), clampf((crust.x - 4.0f) / 22.0f, 0.0f, 1.0f));
                        } else {
                            lC = mix3(v3(0.32f, 0.24f, 0.18f), v3(0.96f, 0.78f, 0.42f), clampf((crust.x - 15.0f) / 50.0f, 0.0f, 1.0f));
                        }
                    } else {
                        lC = mix3(v3(0.94f, 0.38f, 0.18f), v3(0.08f, 0.22f, 0.52f), clampf(mant.z, 0.0f, 1.0f));
                    }
                    if (crust.z > 1.4f) {
                        lC = mix3(lC, v3(0.76f, 0.60f, 0.34f), clampf((crust.z - 1.4f) * 0.22f, 0.0f, 0.52f));
                    }
                    if (pv.z > 0.25f) {
                        lC = mix3(lC, v3(0.46f, 0.24f, 0.62f), clampf(pv.z / 5.0f, 0.0f, 0.85f));
                    }
                    color = add3(color, mul3(mul3(lC, 0.72f + 0.36f * ndl), u.lensW1[2]));
                }
                if (needMagma) {
                    Vec3f lM = add3(v3(0.05f, 0.06f, 0.09f), mul3(heatmapTempCpu((mant.x - 0.15f) * 90.0f - 25.0f), 0.28f + 0.72f * clampf(mant.x, 0.0f, 1.0f)));
                    if (pv.z > 0.25f) lM = mix3(lM, v3(0.55f, 0.24f, 0.78f), clampf(pv.z / 5.0f, 0.0f, 0.72f));
                    if (pv.y > 0.15f) lM = add3(lM, mul3(v3(0.24f, 0.86f, 0.96f), clampf(pv.y, 0.0f, 1.0f) * 0.72f));
                    if (pv.x > 0.15f) lM = add3(lM, mul3(v3(1.00f, 0.42f, 0.14f), clampf(pv.x, 0.0f, 1.0f) * 0.85f * flicker));
                    lM = add3(lM, mul3(lavaCol, clampf(std::max(tectS.w, hz.w) * 1.15f, 0.0f, 1.3f) * flicker));
                    lM = add3(lM, mul3(v3(0.95f, 0.95f, 1.0f), clampf(std::max(mant.w, hz.x), 0.0f, 1.0f) * 0.75f));
                    color = add3(color, mul3(lM, u.lensW1[3]));
                }
                if (needFlora) {
                    Vec3f lFl = (elev < 0.0f)
                        ? mix3(v3(0.06f, 0.14f, 0.22f), v3(0.24f, 0.25f, 0.27f), clampf(fl.z * 0.5f, 0.0f, 0.5f))
                        : mul3(heatmapFloraCpu(fl.x, fl.y, fl.z, fl.w), 0.76f + 0.32f * ndl);
                    color = add3(color, mul3(lFl, u.lensW2[0]));
                }
                if (needCurr) {
                    Vec3f lCu;
                    if (elev >= 0.0f) {
                        lCu = mul3(v3(0.20f, 0.23f, 0.26f), 0.58f + 0.42f * ndl);
                    } else {
                        float sp = clampf(std::hypot(oc.x, oc.y) / 0.85f, 0.0f, 1.0f);
                        float sstN = clampf(oc.z / 5.5f, -1.0f, 1.0f);
                        Vec3f baseSea = mix3(v3(0.04f, 0.12f, 0.24f), v3(0.09f, 0.46f, 0.68f), sp);
                        if (sstN >= 0.0f) baseSea = mix3(baseSea, v3(0.96f, 0.44f, 0.18f), sstN * 0.78f);
                        else              baseSea = mix3(baseSea, v3(0.14f, 0.38f, 0.92f), (-sstN) * 0.72f);
                        if (oc.w > 0.12f) baseSea = mix3(baseSea, v3(0.32f, 0.95f, 0.78f), clampf(oc.w * 0.85f, 0.0f, 0.75f));
                        lCu = baseSea;
                    }
                    color = add3(color, mul3(lCu, u.globeRight[3]));
                }
                color = mul3(color, invWSum);

                if (u.showBoundaries > 0.5f && u.lensW0[1] < 0.85f && bEdge > 0.5f) {
                    color = mix3(color, mix3(v3(0.85f, 0.22f, 0.23f), v3(0.95f, 0.65f, 0.22f), clampf(tectS.w + 0.2f, 0.0f, 1.0f)), smoothAA ? 0.66f : 0.58f);
                }
                if (showRivers && !needRelief && elev > 0.0f && hy.x > 0.22f && !needRain) {
                    color = mix3(color, v3(0.22f, 0.74f, 0.94f), smoothstepf(0.22f, 0.72f, hy.x) * 0.45f);
                }

                // Live disaster visual overlays (visible in both Flat & Globe views)
                float seisTotal = std::max(mant.w, hz.x);
                if (seisTotal > 0.09f) {
                    float ring = 0.55f + 0.45f * std::sin(seisTotal * 22.0f - u.timeSec * 12.0f);
                    color = add3(color, mul3(v3(1.0f, 0.34f, 0.22f), clampf(seisTotal, 0.0f, 1.2f) * 0.52f * ring * seisPulse));
                }
                if (hz.y > 0.08f && elev < 0.35f) {
                    float crest = smoothstepf(0.08f, 0.85f, hz.y);
                    color = mix3(color, v3(0.72f, 0.93f, 1.0f), crest * 0.76f);
                }
                if (hz.z > 0.14f) {
                    float spiral = smoothstepf(0.14f, 0.90f, hz.z);
                    color = mix3(color, v3(0.84f, 0.92f, 1.0f), spiral * 0.42f);
                }
                if (hz.w > 0.12f) {
                    color = add3(color, mul3(lavaCol, clampf(hz.w, 0.0f, 1.2f) * 0.85f * flicker));
                }

                if (showCurr && elev < -0.02f) {
                    float cix = std::floor(mapU * 36.0f), ciy = std::floor(mapV * 18.0f);
                    float cux = fractf(mapU * 36.0f) - 0.5f, cuy = fractf(mapV * 18.0f) - 0.5f;
                    Vec4f cv = sampleBilinear(ocC, (cix + 0.5f) / 36.0f, (ciy + 0.5f) / 18.0f, W, H);
                    float sp = std::hypot(cv.x, cv.y);
                    if (sp > 0.06f) {
                        float dx = cv.x / sp, dy = cv.y / sp;
                        float along = cux * dx + cuy * dy;
                        float across = std::abs(-cux * dy + cuy * dx);
                        float len = std::min(0.38f, sp * 0.44f);
                        float pulse = fractf(along * 1.4f - u.timeSec * 0.8f);
                        if ((along > -len && along < len && across < 0.036f) ||
                            (along > len * 0.40f && along < len && across < (len - along) * 0.62f)) {
                            Vec3f curCol = (cv.z >= 0.0f) ? v3(0.98f, 0.72f, 0.36f) : v3(0.40f, 0.92f, 1.00f);
                            color = mix3(color, curCol, 0.58f + 0.25f * pulse);
                        }
                    }
                }
                if (u.showWindArrows > 0.5f) {
                    float cix = std::floor(mapU * 44.0f), ciy = std::floor(mapV * 22.0f);
                    float cux = fractf(mapU * 44.0f) - 0.5f, cuy = fractf(mapV * 22.0f) - 0.5f;
                    Vec4f wv = sampleBilinear(atmoC, (cix + 0.5f) / 44.0f, (ciy + 0.5f) / 22.0f, W, H);
                    float sp = std::sqrt(wv.x * wv.x + wv.y * wv.y);
                    if (sp > 0.08f) {
                        float dx = wv.x / sp, dy = wv.y / sp;
                        float along = cux * dx + cuy * dy;
                        float across = std::abs(-cux * dy + cuy * dx);
                        float len = std::min(0.36f, sp * 0.38f);
                        if ((along > -len && along < len && across < 0.032f) ||
                            (along > len * 0.45f && along < len && across < (len - along) * 0.55f)) {
                            color = mix3(color, v3(0.88f, 0.96f, 1.0f), 0.72f);
                        }
                    }
                }
                if (u.showGrid > 0.5f) {
                    if (std::abs(fractf(mapU * 12.0f) - 0.5f) < 0.006f || std::abs(fractf(mapV * 6.0f) - 0.5f) < 0.008f) {
                        color = mix3(color, v3(0.65f, 0.80f, 0.92f), 0.25f);
                    }
                    if (std::abs(mapV - 0.5f) < 0.0016f) color = mix3(color, v3(0.95f, 0.72f, 0.30f), 0.38f);
                }
                if (u.sliceActive > 0.5f) {
                    float dLine = distToSegmentWrapCpu(mapU, mapV, u.sliceStartU, u.sliceStartV, u.sliceEndU, u.sliceEndV);
                    float aa = std::max(0.0012f, 0.0028f / u.camZoom);
                    if (dLine < aa * 2.2f) color = mix3(color, v3(0.05f, 0.08f, 0.12f), smoothstepf(aa * 2.2f, aa * 1.1f, dLine) * 0.75f);
                    if (dLine < aa * 1.1f) color = mix3(color, v3(0.302f, 0.769f, 0.878f), 0.92f);
                    float dA = sphereWrapDist(mapU, mapV, u.sliceStartU, u.sliceStartV);
                    float dB = sphereWrapDist(mapU, mapV, u.sliceEndU, u.sliceEndV);
                    float rPt = std::max(0.008f, 0.014f / u.camZoom);
                    if (dA < rPt || dB < rPt) {
                        float d = std::min(dA, dB);
                        Vec3f pt = (dA < dB) ? v3(0.941f, 0.659f, 0.235f) : v3(0.302f, 0.769f, 0.878f);
                        color = (d > rPt * 0.62f) ? mix3(color, v3(0.05f, 0.08f, 0.12f), 0.88f) : pt;
                    }
                }
                if (u.brushVisible > 0.5f) {
                    float d = sphereWrapDist(mapU, mapV, u.brushU, u.brushV);
                    if (std::abs(d - u.brushRadius) < std::max(0.0018f, 0.0032f / u.camZoom)) {
                        color = mix3(color, (u.brushActive > 0.5f) ? v3(0.96f, 0.70f, 0.25f) : v3(0.90f, 0.95f, 1.0f), 0.88f);
                    }
                }

                if (isGlobe) {
                    color = mul3(color, globeSunShade);
                    color = mix3(color, v3(0.30f, 0.68f, 0.98f), globeLimb * 0.52f);
                } else {
                    const float sxU = su - 0.5f;
                    const float vig2 = sxU * sxU + syV;
                    if (vig2 > 0.3025f) {
                        float vig = std::sqrt(vig2);
                        color = mul3(color, 1.0f - smoothstepf(0.55f, 0.92f, vig) * 0.16f);
                    }
                }
                row[px] = packRGBA(color.x, color.y, color.z, 1.0f);
            }
        }
    });
}

void CpuBackend::rasterizeSlice(int fbW, int fbH, const SliceDrawerRect& r, const SliceRenderUniforms& u) {
    int x0 = std::max(0, int(r.x)), y0 = std::max(0, int(r.y));
    int x1 = std::min(fbW, int(r.x + r.w)), y1 = std::min(fbH, int(r.y + r.h));
    if (x0 >= x1 || y0 >= y1 || sliceCols_.empty()) return;

    auto fetchCol = [&](float t) -> GpuSliceColumn {
        float f = clampf(t, 0.0f, 1.0f) * float(sliceCols_.size() - 1);
        int i0 = int(std::floor(f));
        int i1 = std::min(int(sliceCols_.size()) - 1, i0 + 1);
        float w = f - float(i0);
        const auto& a = sliceCols_[size_t(i0)];
        const auto& b = sliceCols_[size_t(i1)];
        GpuSliceColumn o{};
        o.continentalThick = mixf(a.continentalThick, b.continentalThick, w);
        o.oceanicThick = mixf(a.oceanicThick, b.oceanicThick, w);
        o.sedimentDepth = mixf(a.sedimentDepth, b.sedimentDepth, w);
        o.elevation = mixf(a.elevation, b.elevation, w);
        o.stress = mixf(a.stress, b.stress, w);
        o.upliftSubduct = mixf(a.upliftSubduct, b.upliftSubduct, w);
        o.magmaFlux = mixf(a.magmaFlux, b.magmaFlux, w);
        o.mantleHeat = mixf(a.mantleHeat, b.mantleHeat, w);
        o.precip = mixf(a.precip, b.precip, w);
        o.iceThick = mixf(a.iceThick, b.iceThick, w);
        o.cloudDensity = mixf(a.cloudDensity, b.cloudDensity, w);
        return o;
    };

    for (int py = y0; py < y1; ++py) {
        float ly = (float(py) - r.y) / std::max(1.0f, r.h);
        float depthKm = mixf(14.0f, -120.0f, ly);
        uint32_t* row = framebuffer_.data() + size_t(py) * size_t(fbW);
        for (int px = x0; px < x1; ++px) {
            float lx = (float(px) - r.x) / std::max(1.0f, r.w);
            GpuSliceColumn col = fetchCol(lx);
            float elev = col.elevation - u.seaLevelOffset;
            float iceTop = elev + col.iceThick * 2.2f;
            float sedBottom = elev - col.sedimentDepth * 1.4f;
            float moho = (col.continentalThick > 4.0f) ? (elev - col.continentalThick * 1.08f) : (elev - col.oceanicThick * 1.35f);

            Vec3f c;
            if (depthKm > std::max(0.0f, iceTop)) {
                c = mix3(v3(0.11f, 0.19f, 0.28f), v3(0.04f, 0.08f, 0.13f), clampf(depthKm / 14.0f, 0.0f, 1.0f));
                if (col.cloudDensity > 0.15f && depthKm > 5.5f && depthKm < 12.2f) {
                    c = mix3(c, v3(0.84f, 0.90f, 0.95f), smoothstepf(0.15f, 0.85f, col.cloudDensity) * std::sin((depthKm - 5.5f) / 6.7f * kPi) * 0.72f);
                }
                if (col.precip > 0.25f && depthKm < 7.0f) {
                    float st = std::sin(lx * 380.0f + depthKm * 3.5f + u.timeSec * 9.0f) * 0.5f + 0.5f;
                    c = mix3(c, v3(0.42f, 0.72f, 0.92f), smoothstepf(0.7f, 1.0f, st) * col.precip * 0.45f);
                }
            } else if (elev < 0.0f && depthKm <= 0.0f && depthKm > elev) {
                float wt = clampf(-depthKm / std::max(0.5f, -elev), 0.0f, 1.0f);
                c = mix3(v3(0.18f, 0.55f, 0.69f), v3(0.04f, 0.14f, 0.26f), std::pow(wt, 0.7f));
                if (depthKm > -0.8f) c = mix3(c, v3(0.52f, 0.82f, 0.90f), 0.35f);
            } else if (col.iceThick > 0.1f && depthKm <= iceTop && depthKm > elev) {
                float it = smoothstepf(elev, iceTop, depthKm);
                c = mix3(v3(0.58f, 0.78f, 0.92f), v3(0.95f, 0.98f, 1.00f), it);
            } else if (col.sedimentDepth > 0.05f && depthKm <= elev && depthKm > sedBottom) {
                float bed = fractf(depthKm * 1.4f + lx * 4.0f);
                float stripe = std::sin(depthKm * 4.5f + lx * 18.0f) * 0.5f + 0.5f;
                Vec3f sandstone = mix3(v3(0.70f, 0.56f, 0.36f), v3(0.52f, 0.40f, 0.26f), bed >= 0.45f ? 1.0f : 0.0f);
                c = mix3(sandstone, v3(0.38f, 0.30f, 0.24f), stripe * 0.35f);
            } else if (depthKm <= elev && depthKm > moho) {
                float cT = clampf((elev - depthKm) / std::max(1.0f, elev - moho), 0.0f, 1.0f);
                if (col.continentalThick >= 4.0f) {
                    Vec3f topC = (elev < 0.0f) ? v3(0.38f, 0.50f, 0.54f) : v3(0.54f, 0.48f, 0.42f);
                    Vec3f botC = (elev < 0.0f) ? v3(0.24f, 0.32f, 0.36f) : v3(0.36f, 0.29f, 0.26f);
                    c = mix3(topC, botC, cT);
                } else {
                    c = mix3(v3(0.18f, 0.22f, 0.27f), v3(0.10f, 0.13f, 0.17f), cT);
                }
                if (col.stress > 0.35f && std::abs(std::sin(lx * 160.0f + depthKm * 0.6f)) > 0.94f) {
                    c = mix3(c, v3(0.92f, 0.26f, 0.24f), col.stress * 0.8f);
                }
            } else {
                float mt = clampf((-depthKm - 20.0f) / 100.0f, 0.0f, 1.0f);
                float cw = std::sin(lx * 24.0f + depthKm * 0.11f - u.timeSec * 0.6f) * 0.5f + 0.5f;
                c = mix3(v3(0.24f, 0.16f, 0.14f), mix3(v3(0.56f, 0.16f, 0.08f), v3(0.82f, 0.30f, 0.10f), mt * 0.7f + cw * 0.3f), smoothstepf(0.0f, 0.55f, mt));
                if (col.mantleHeat > 0.35f) c = mix3(c, v3(1.0f, 0.58f, 0.16f), smoothstepf(0.35f, 1.0f, col.mantleHeat) * (0.45f + 0.55f * mt) * 0.8f);
            }
            if (col.magmaFlux > 0.25f && depthKm < elev + 0.4f) {
                float g = smoothstepf(0.25f, 0.95f, col.magmaFlux);
                c = mix3(c, mix3(v3(0.95f, 0.32f, 0.10f), v3(1.0f, 0.78f, 0.26f), g * 0.8f), g * 0.55f);
            }
            if (std::abs(depthKm - moho) < 0.75f) c = mix3(c, v3(0.86f, 0.68f, 0.42f), 0.55f);
            if (std::abs(depthKm) < 0.45f && elev > 0.0f && fractf(lx * 80.0f) > 0.5f) c = mix3(c, v3(0.30f, 0.77f, 0.88f), 0.35f);
            float gy = std::abs(std::fmod(-depthKm, 25.0f));
            if (depthKm < -5.0f && (gy < 0.45f || gy > 24.55f)) c = mix3(c, v3(0.85f, 0.92f, 0.98f), 0.16f);
            if (px == x0 || px == x1 - 1 || py == y0 || py == y1 - 1) c = v3(0.165f, 0.224f, 0.278f);

            row[px] = blendRGBA(row[px], c.x, c.y, c.z, 0.96f);
        }
    }
}

void CpuBackend::rasterizeHud(int fbW, int fbH) {
    const int atlasW = int(FontAtlasData::kAtlasW);
    const int atlasH = int(FontAtlasData::kTexH);

    for (const auto& cmd : hudCmds_) {
        int x0 = std::max(0, int(cmd.x));
        int y0 = std::max(0, int(cmd.y));
        int x1 = std::min(fbW, int(cmd.x + cmd.w));
        int y1 = std::min(fbH, int(cmd.y + cmd.h));
        if (x0 >= x1 || y0 >= y1) continue;

        if (!cmd.isText) {
            for (int y = y0; y < y1; ++y) {
                uint32_t* row = framebuffer_.data() + size_t(y) * size_t(fbW);
                for (int x = x0; x < x1; ++x) {
                    row[x] = blendRGBA(row[x], cmd.col.r, cmd.col.g, cmd.col.b, cmd.col.a);
                }
            }
        } else {
            float invW = 1.0f / std::max(1.0f, cmd.w);
            float invH = 1.0f / std::max(1.0f, cmd.h);
            float texSpanH = (cmd.v1 - cmd.v0) * float(atlasH);
            float dScale = texSpanH / std::max(1.0f, cmd.h);
            float edgeW = clampf((dScale / 3.5f) * 0.72f, 0.04f, 0.24f);
            for (int y = y0; y < y1; ++y) {
                float tv = mixf(cmd.v0, cmd.v1, (float(y) + 0.5f - cmd.y) * invH);
                float py = clampf(tv * float(atlasH) - 0.5f, 0.0f, float(atlasH - 1));
                int ay0 = int(std::floor(py));
                int ay1 = std::min(atlasH - 1, ay0 + 1);
                float fy = py - float(ay0);
                uint32_t* row = framebuffer_.data() + size_t(y) * size_t(fbW);
                for (int x = x0; x < x1; ++x) {
                    float tu = mixf(cmd.u0, cmd.u1, (float(x) + 0.5f - cmd.x) * invW);
                    float px = clampf(tu * float(atlasW) - 0.5f, 0.0f, float(atlasW - 1));
                    int ax0 = int(std::floor(px));
                    int ax1 = std::min(atlasW - 1, ax0 + 1);
                    float fx = px - float(ax0);
                    float a00 = float(fontAtlas_.pixels[(size_t(ay0) * size_t(atlasW) + size_t(ax0)) * 4 + 3]) / 255.0f;
                    float a10 = float(fontAtlas_.pixels[(size_t(ay0) * size_t(atlasW) + size_t(ax1)) * 4 + 3]) / 255.0f;
                    float a01 = float(fontAtlas_.pixels[(size_t(ay1) * size_t(atlasW) + size_t(ax0)) * 4 + 3]) / 255.0f;
                    float a11 = float(fontAtlas_.pixels[(size_t(ay1) * size_t(atlasW) + size_t(ax1)) * 4 + 3]) / 255.0f;
                    float sdf = mixf(mixf(a00, a10, fx), mixf(a01, a11, fx), fy);
                    float cov = smoothstepf(0.5f - edgeW, 0.5f + edgeW, sdf);
                    if (cov > 0.004f) {
                        row[x] = blendRGBA(row[x], cmd.col.r, cmd.col.g, cmd.col.b, cmd.col.a * cov);
                    }
                }
            }
        }
    }
}

void CpuBackend::presentFramebuffer(int fbW, int /*fbH*/) {
    if (!fbTex_ || !sdlRenderer_) return;
    SDL_UpdateTexture(fbTex_, nullptr, framebuffer_.data(), fbW * 4);
    SDL_RenderClear(sdlRenderer_);
    SDL_RenderTexture(sdlRenderer_, fbTex_, nullptr, nullptr);
    SDL_RenderPresent(sdlRenderer_);
}

void CpuBackend::renderFrame(const WorldRenderUniforms& worldU,
                             bool drawSlice,
                             const SliceDrawerRect& sliceRect,
                             const SliceRenderUniforms& sliceU) {
    int vw = 1, vh = 1;
    drawableSize(vw, vh);
    ensureFramebuffer(vw, vh);
    rasterizeWorld(fbW_, fbH_, worldU);
    if (drawSlice && sliceRect.w > 10.0f && sliceRect.h > 10.0f) {
        rasterizeSlice(fbW_, fbH_, sliceRect, sliceU);
    }
    rasterizeHud(fbW_, fbH_);
    presentFramebuffer(fbW_, fbH_);
}

void CpuBackend::renderHudOnly() {
    int vw = 1, vh = 1;
    drawableSize(vw, vh);
    ensureFramebuffer(vw, vh);
    std::fill(framebuffer_.begin(), framebuffer_.end(), packRGBA(0.024f, 0.043f, 0.067f, 1.0f));
    rasterizeHud(fbW_, fbH_);
    presentFramebuffer(fbW_, fbH_);
}

} // namespace lithos
