#include "core/GeodesicSim.hpp"
#include "core/TectonicSolver.hpp"

#include <algorithm>
#include <cmath>
#include <queue>
#include <random>

namespace lithos {

namespace {

inline float clampG(float x, float lo, float hi) { return std::max(lo, std::min(hi, x)); }
inline float mixG(float a, float b, float t) { return a + (b - a) * t; }
inline float smoothstepG(float e0, float e1, float x) {
    float t = clampG((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
inline Vec3d crossG(const Vec3d& a, const Vec3d& b) {
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
inline float dotG(const Vec3d& a, const Vec3d& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3d normG(const Vec3d& a) {
    float l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    if (l < 1e-8f) return { 0.0f, 1.0f, 0.0f };
    float inv = 1.0f / l;
    return { a.x * inv, a.y * inv, a.z * inv };
}

// Fast deterministic 3D value noise on unit sphere (zero polar distortion / zero UV seams!)
inline uint32_t hash3(int x, int y, int z, uint32_t seed) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(z) * 2147483647u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
inline float valueNoise3(float x, float y, float z, uint32_t seed) {
    int ix = int(std::floor(x)), iy = int(std::floor(y)), iz = int(std::floor(z));
    float fx = x - float(ix), fy = y - float(iy), fz = z - float(iz);
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    fz = fz * fz * (3.0f - 2.0f * fz);
    auto h = [&](int dx, int dy, int dz) {
        return float(hash3(ix + dx, iy + dy, iz + dz, seed) & 0xFFFFu) / 65535.0f;
    };
    float c00 = mixG(h(0,0,0), h(1,0,0), fx);
    float c10 = mixG(h(0,1,0), h(1,1,0), fx);
    float c01 = mixG(h(0,0,1), h(1,0,1), fx);
    float c11 = mixG(h(0,1,1), h(1,1,1), fx);
    return mixG(mixG(c00, c10, fy), mixG(c01, c11, fy), fz);
}
inline float fbmSphere(const Vec3d& p, float freq, uint32_t seed, int octaves = 4) {
    float sum = 0.0f, amp = 0.5f, norm = 0.0f, f = freq;
    for (int o = 0; o < octaves; ++o) {
        sum += valueNoise3(p.x * f + 7.3f, p.y * f + 13.1f, p.z * f + 5.7f, seed + uint32_t(o) * 97u) * amp;
        norm += amp;
        f *= 2.04f;
        amp *= 0.5f;
    }
    return (norm > 0.0f) ? (sum / norm) : 0.5f;
}

inline void hsvRgb(float h, float s, float v, float& r, float& g, float& b) {
    h = (h - std::floor(h)) * 6.0f;
    int i = int(h);
    float f = h - float(i);
    float p = v * (1.0f - s);
    float q = v * (1.0f - s * f);
    float t = v * (1.0f - s * (1.0f - f));
    switch (i % 6) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
}

// Fast lookup table helper for saturation-vapor / evaporation rate by temperature (°C)
inline float evapRateFromTemp(float tempC) {
    // Baked Clausius-Clapeyron approximation table (-40..+60 C)
    static constexpr float kTable[21] = {
        0.00f, 0.00f, 0.00f, 0.00f, 0.00f, 0.01f, 0.02f, 0.04f, 0.07f, 0.12f,
        0.19f, 0.28f, 0.39f, 0.53f, 0.70f, 0.90f, 1.15f, 1.44f, 1.78f, 2.18f, 2.65f
    };
    float f = clampG((tempC + 40.0f) * 0.2f, 0.0f, 20.0f);
    int i = std::min(19, int(f));
    return mixG(kTable[i], kTable[i + 1], f - float(i));
}

inline float bedrockFromCrust(const GeodesicCellState& c) {
    // Airy isostasy: buoyant granite crust (2.72 g/cm3) vs mantle (3.32 g/cm3)
    constexpr float rhoM = 3.32f;
    constexpr float rhoC = 2.72f;
    float contMask = smoothstepG(2.0f, 14.0f, c.contThick);
    float cElev = (c.contThick * (rhoM - rhoC) / rhoM) - 4.35f + c.sediment * 0.44f;
    float oElev = oceanCoolingElevKm(c.oceanAge) + (c.oceanThick - 6.5f) * 0.35f + c.sediment * 0.20f;
    float base = mixG(oElev, cElev, contMask) + (c.mantleHeat - 0.35f) * 0.65f + c.magma * 0.55f;
    if (c.upliftSubduct < -0.10f && contMask < 0.45f) {
        base += c.upliftSubduct * 3.1f; // subduction trench
    } else if (c.upliftSubduct > 0.10f && contMask > 0.45f) {
        base += c.upliftSubduct * 1.35f; // dynamic orogenic lift
    }
    return clampG(base, -10.5f, 9.2f);
}

inline uint8_t classifyGeoBiome(const GeodesicCellState& c, float seaLevel, float absLatNorm) {
    float relE = c.elev - seaLevel;
    // Dry evaporite salt pan inside arid closed basin
    if (c.evaporite > 0.35f && c.lakeDepth < 0.04f && c.isOpenOcean == 0) return 23; // salt/arid floor
    // Inland lake (ABOVE or BELOW sea level!)
    if (c.isOpenOcean == 0 && c.lakeDepth > 0.03f) return 21; // Inland Lake
    // Open global ocean biomes (only when connected to open ocean!)
    if (c.isOpenOcean == 1 && relE < 0.0f) {
        if (relE < -5.8f) return 1; // Ocean Trench
        if (c.iceThick > 0.45f || (c.tempC < -2.2f && absLatNorm > 0.65f)) return 4; // Polar Pack Sea
        if (relE > -0.35f && c.tempC > 21.5f && absLatNorm < 0.42f && c.riverFlow < 0.22f) return 3; // Coral Reef
        if (relE > -0.68f) return 2; // Continental Shelf
        return 0; // Abyssal Ocean
    }
    // Land biomes
    float moist = clampG(std::max(c.precip, c.wetness * 0.85f) + c.riverFlow * 0.22f, 0.0f, 1.0f);
    if (relE > 4.2f && (c.tempC < 1.5f || c.iceThick > 0.35f)) return 25; // Glacial Snow Peak
    if (c.iceThick > 0.52f || c.tempC < -10.5f) return 5; // Polar Ice Sheet
    if (relE > 3.0f) return (c.tempC < 3.5f || moist < 0.36f) ? 24 : 17; // Alpine Rock / Paramo
    if (relE > 2.1f && c.tempC < 11.0f && moist > 0.28f) return 17;
    if (relE < 0.16f && c.riverFlow > 0.28f) return 20; // River Delta / Drowned Estuary edge
    if (relE < 0.12f && c.tempC > 20.5f && absLatNorm < 0.38f && moist > 0.52f) return 19; // Mangrove
    if (relE < 0.35f && c.wetness > 0.72f && c.tempC > 1.5f) return 18; // Flooded Wetland
    if (c.tempC < -0.5f) return 6; // Tundra
    if (c.tempC < 6.0f) return (moist > 0.26f) ? 7 : 6; // Taiga / Tundra
    if (c.tempC < 18.0f) {
        if (moist > 0.78f) return 10; // Temp Rainforest
        if (moist > 0.48f) return (c.tempC < 11.5f) ? 8 : 9;
        if (moist > 0.28f && c.tempC > 13.5f && absLatNorm > 0.28f && absLatNorm < 0.52f) return 11;
        if (moist > 0.24f) return 16; // Steppe
        if (moist > 0.12f) return 22; // Shrubland
        return 23; // Desert
    }
    if (moist > 0.78f) return 13; // Tropical Rainforest
    if (moist > 0.60f) return 14; // Monsoon Forest
    if (moist > 0.40f) return 12; // Dry Forest
    if (moist > 0.26f) return 15; // Savanna
    if (moist > 0.12f) return 22; // Shrubland
    return 23; // Sand Desert
}

} // namespace

void GeodesicSim::rebuildStaticClimateLuts() {
    const uint32_t N = mesh_.cellCount();
    lutInsolBase_.resize(N);
    lutPrevailWindE_.resize(N);
    lutPrevailWindN_.resize(N);
    lutBeltMoist_.resize(N);

    for (uint32_t i = 0; i < N; ++i) {
        float absLat = mesh_.latAbs(i);
        float sLat = std::asin(mesh_.latSin(i));
        lutInsolBase_[i] = std::max(0.08f, std::cos(absLat));
        // Prevailing zonal wind belts (trade winds easterly, mid-lat westerlies, polar easterlies)
        lutPrevailWindE_[i] = -std::cos(absLat * 3.0f);
        lutPrevailWindN_[i] = -std::sin(sLat * 6.0f) * 0.28f;
        // ITCZ wet belt + mid-lat storm tracks vs subtropical arid belts
        float itcz = std::exp(-sLat * sLat * 18.0f) * 0.45f;
        float subTrop = std::exp(-std::pow((absLat - 0.48f) * 4.5f, 2.0f)) * 0.32f;
        float midLat = std::exp(-std::pow((absLat - 0.92f) * 4.0f, 2.0f)) * 0.24f;
        lutBeltMoist_[i] = clampG(0.42f + itcz + midLat - subTrop, 0.08f, 0.95f);
    }
    bfsQueue_.reserve(N);
    oceanMask_.assign(N, 0);
    plateVoteScratch_.assign(N, 0);
}

void GeodesicSim::init(uint32_t frequency, uint32_t seed, bool riftLabMode, uint32_t lutW, uint32_t lutH) {
    seed_ = seed;
    timeMa_ = 0.0f;
    stepCount_ = 0;
    autoSeaLevelShift_ = 0.0f;
    splitAccumMa_ = 0.0f;
    splitCount_ = 0;
    enableAutoSplit_ = !riftLabMode;
    hotspots_.clear();

    mesh_.build(frequency, lutW, lutH);
    rebuildStaticClimateLuts();

    const uint32_t N = mesh_.cellCount();
    curr_.assign(N, GeodesicCellState{});
    next_.assign(N, GeodesicCellState{});

    std::mt19937 rng(seed ^ 0x5F3759DFu);
    std::uniform_real_distribution<float> u01(0.0f, 1.0f);
    std::uniform_real_distribution<float> uNeg1(-1.0f, 1.0f);

    const uint32_t numPlates = riftLabMode ? 8u : 12u;
    plates_.reserve(32u);
    plates_.resize(numPlates);
    for (uint32_t p = 0; p < numPlates; ++p) {
        GeodesicPlate pl{};
        // Well-distributed spherical Fibonacci seed centers (balanced North & South hemispheres!)
        float y = 1.0f - 2.0f * (float(p) + 0.5f) / float(numPlates);
        float r = std::sqrt(std::max(0.0f, 1.0f - y * y));
        float phi = float(p) * 2.39996323f + u01(rng) * 0.4f;
        pl.seedDir = normG({ r * std::cos(phi), y, r * std::sin(phi) });

        // True 3D Euler angular velocity vector (isotropic across both poles!)
        Vec3d pole = normG({ uNeg1(rng), uNeg1(rng), uNeg1(rng) });
        float spd = 0.06f + 0.07f * u01(rng);
        pl.omega = { pole.x * spd, pole.y * spd, pole.z * spd };

        bool cont = (p % 2u == 0u);
        pl.isContinental = cont ? 1.0f : 0.0f;
        pl.density = cont ? 2.72f : 3.18f;
        hsvRgb(float(p) / float(numPlates), cont ? 0.44f : 0.52f, cont ? 0.78f : 0.52f, pl.r, pl.g, pl.b);
        plates_[p] = pl;
    }

    // Assign geodesic Voronoi plate IDs with 2-stage curved 3D sphere noise warp (ZERO polar stripes!)
    for (uint32_t i = 0; i < N; ++i) {
        const Vec3d& p = mesh_.pos(i);
        Vec3d w1{
            (fbmSphere(p, 2.2f, seed + 17u, 3) - 0.5f) * 0.34f,
            (fbmSphere(p, 2.2f, seed + 53u, 3) - 0.5f) * 0.34f,
            (fbmSphere(p, 2.2f, seed + 89u, 3) - 0.5f) * 0.34f
        };
        Vec3d wp1 = normG({ p.x + w1.x, p.y + w1.y, p.z + w1.z });
        Vec3d w2{
            (fbmSphere(wp1, 3.8f, seed + 131u, 3) - 0.5f) * 0.19f,
            (fbmSphere(wp1, 3.8f, seed + 167u, 3) - 0.5f) * 0.19f,
            (fbmSphere(wp1, 3.8f, seed + 199u, 3) - 0.5f) * 0.19f
        };
        Vec3d wp = normG({ wp1.x + w2.x, wp1.y + w2.y, wp1.z + w2.z });

        uint16_t bestP = 0;
        float bestD = -2.0f;
        for (uint32_t k = 0; k < numPlates; ++k) {
            float d = dotG(wp, plates_[k].seedDir);
            if (d > bestD) { bestD = d; bestP = uint16_t(k); }
        }

        GeodesicCellState& c = curr_[i];
        c.plateId = bestP;
        const GeodesicPlate& pl = plates_[bestP];

        // Natural 2-stage warped cratons + sinuous belt ridge for coherent continents & wide ocean basins
        float macro = fbmSphere(wp, 2.6f, seed + 211u, 4);
        float beltRaw = fbmSphere(wp1, 2.1f, seed + 307u, 3);
        float beltRidge = 1.0f - std::fabs(beltRaw * 2.0f - 1.0f);
        float detail = fbmSphere(p, 7.5f, seed + 409u, 3);
        float cratonScore = pl.isContinental * 0.30f + macro * 0.44f + beltRidge * 0.14f + (detail - 0.5f) * 0.18f;
        float cMask = smoothstepG(0.49f, 0.59f, cratonScore);
        float shelfMask = smoothstepG(0.40f, 0.51f, cratonScore) * (1.0f - cMask);

        c.contThick = cMask * (28.0f + 16.0f * smoothstepG(0.57f, 0.82f, cratonScore)) + shelfMask * 11.0f;
        c.oceanThick = mixG(6.5f + 1.8f * (detail - 0.5f), 0.0f, clampG(cMask + shelfMask * 0.7f, 0.0f, 1.0f));
        c.sediment = mixG(0.15f + 0.35f * shelfMask, 0.32f + 0.42f * (1.0f - detail), cMask);
        c.oceanAge = clampG(0.25f + 0.65f * fbmSphere(p, 4.0f, seed + 701u, 3), 0.05f, 0.98f);

        if (!riftLabMode) {
            // Hadean Magma Earth start: molten crust, glowing lava veins, thick steam atmosphere, zero ice/rain
            c.mantleHeat = 0.78f + 0.34f * fbmSphere(wp, 3.8f, seed + 997u, 3);
            c.lithoTemp = clampG(0.84f + 0.16f * fbmSphere(p, 5.2f, seed + 1231u, 2), 0.80f, 1.0f);
            c.magma = 0.45f + 0.85f * smoothstepG(0.26f, 0.84f, fbmSphere(wp1, 6.2f, seed + 1511u, 3));
            c.bedrock = bedrockFromCrust(c);
            c.elev = c.bedrock;
            c.tempC = mixG(160.0f, 275.0f, c.lithoTemp) - std::max(0.0f, c.elev) * 2.5f;
            c.steamMoist = 0.92f + 0.33f * fbmSphere(p, 3.8f, seed + 1877u, 2);
            c.precip = 0.0f;
            c.iceThick = 0.0f;
            c.wetness = 0.0f;
        } else {
            c.mantleHeat = 0.28f + 0.45f * smoothstepG(0.62f, 0.86f, fbmSphere(p, 3.5f, seed + 997u, 3));
            c.lithoTemp = 0.30f;
            c.magma = 0.0f;
            c.bedrock = bedrockFromCrust(c);
            c.elev = c.bedrock;
            c.tempC = 29.0f * lutInsolBase_[i] - 16.0f * std::pow(std::abs(mesh_.latSin(i)), 2.0f) - std::max(0.0f, c.elev) * 6.0f;
            c.steamMoist = lutBeltMoist_[i];
            c.precip = lutBeltMoist_[i];
            c.iceThick = (c.tempC < -6.0f && c.elev > -0.2f) ? clampG((-c.tempC - 4.0f) * 0.045f, 0.0f, 0.95f) : 0.0f;
            c.wetness = c.precip * 0.7f;
        }
    }

    // Place 8 deterministic slowly-drifting oceanic mantle plume hotspots inside deep ocean basins
    if (!riftLabMode) {
        std::vector<uint32_t> oceanCandidates;
        oceanCandidates.reserve(N / 2);
        for (uint32_t i = 0; i < N; ++i) {
            if (curr_[i].contThick < 4.0f && std::fabs(mesh_.latSin(i)) < 0.88f) {
                oceanCandidates.push_back(i);
            }
        }
        if (!oceanCandidates.empty()) {
            const uint32_t targetHotspots = 8u;
            uint32_t attempts = 0;
            while (hotspots_.size() < targetHotspots && attempts < 2500u) {
                ++attempts;
                uint32_t pick = oceanCandidates[uint32_t(u01(rng) * float(oceanCandidates.size() - 1))];
                Vec3d cand = mesh_.pos(pick);
                bool farEnough = true;
                for (const auto& existing : hotspots_) {
                    if (dotG(cand, existing.dir) > 0.72f) {
                        farEnough = false;
                        break;
                    }
                }
                if (farEnough || attempts > 2000u) {
                    Vec3d randVec = normG({ uNeg1(rng), uNeg1(rng), uNeg1(rng) });
                    Vec3d axis = normG(crossG(cand, randVec));
                    hotspots_.push_back({ cand, axis, 0.0018f + 0.0016f * u01(rng), 0.082f + 0.018f * u01(rng), 0.92f + 0.25f * u01(rng) });
                }
            }
        }
    }

    updateOpenOceanMask(0.0f);
    for (uint32_t i = 0; i < N; ++i) {
        curr_[i].biomeId = classifyGeoBiome(curr_[i], 0.0f, mesh_.latAbs(i) / (3.14159265f * 0.5f));
    }
    computeMetrics(0.0f, 0.0f);
}

void GeodesicSim::initCollisionScenario(uint32_t frequency, uint32_t seed) {
    seed_ = seed;
    timeMa_ = 0.0f;
    stepCount_ = 0;
    autoSeaLevelShift_ = 0.0f;
    splitAccumMa_ = 0.0f;
    splitCount_ = 0;
    enableAutoSplit_ = false;
    hotspots_.clear();
    mesh_.build(frequency, 512, 256);
    rebuildStaticClimateLuts();

    const uint32_t N = mesh_.cellCount();
    curr_.assign(N, GeodesicCellState{});
    next_.assign(N, GeodesicCellState{});

    // Two buoyant continents colliding head-on across the x=0 meridian on the +Z hemisphere
    // omega = (0, ±w, 0) => v = omega x p = (±w*z, 0, ∓w*x) => pure convergence at x=0, z>0!
    plates_.resize(2);
    plates_[0] = { { 1, 0, 0 }, { 0.0f, -0.24f, 0.0f }, 2.72f, 1.0f, 0.85f, 0.58f, 0.30f };
    plates_[1] = { { -1, 0, 0 }, { 0.0f,  0.24f, 0.0f }, 2.72f, 1.0f, 0.30f, 0.68f, 0.85f };

    for (uint32_t i = 0; i < N; ++i) {
        const Vec3d& p = mesh_.pos(i);
        uint16_t pid = (p.x >= 0.0f) ? 0u : 1u;
        GeodesicCellState& c = curr_[i];
        c.plateId = pid;
        bool inCont = (p.z > 0.15f && std::fabs(p.x) < 0.65f && std::fabs(p.y) < 0.58f);
        if (inCont) {
            c.contThick = 34.0f;
            c.oceanThick = 0.0f;
            c.sediment = 0.45f;
        } else {
            c.contThick = 0.0f;
            c.oceanThick = 6.5f;
            c.oceanAge = 0.65f;
        }
        c.bedrock = bedrockFromCrust(c);
        c.elev = c.bedrock;
        c.tempC = 22.0f * lutInsolBase_[i] - std::max(0.0f, c.elev) * 6.0f;
        c.precip = lutBeltMoist_[i];
    }
    updateOpenOceanMask(0.0f);
    computeMetrics(0.0f, 0.0f);
}

void GeodesicSim::initRiftScenario(uint32_t frequency, uint32_t seed) {
    seed_ = seed;
    timeMa_ = 0.0f;
    stepCount_ = 0;
    autoSeaLevelShift_ = 0.0f;
    splitAccumMa_ = 0.0f;
    splitCount_ = 0;
    enableAutoSplit_ = false;
    hotspots_.clear();
    mesh_.build(frequency, 512, 256);
    rebuildStaticClimateLuts();

    const uint32_t N = mesh_.cellCount();
    curr_.assign(N, GeodesicCellState{});
    next_.assign(N, GeodesicCellState{});

    // Unified supercontinent splitting along x=0 meridian on the +Z hemisphere to birth a young ocean basin!
    // omega = (0, ±w, 0) => v = omega x p = (±w*z, 0, ∓w*x) => pure divergence at x=0, z>0!
    plates_.resize(2);
    plates_[0] = { { 1, 0, 0 }, { 0.0f,  0.28f, 0.0f }, 2.72f, 1.0f, 0.86f, 0.54f, 0.28f };
    plates_[1] = { { -1, 0, 0 }, { 0.0f, -0.28f, 0.0f }, 2.72f, 1.0f, 0.26f, 0.72f, 0.82f };

    for (uint32_t i = 0; i < N; ++i) {
        const Vec3d& p = mesh_.pos(i);
        GeodesicCellState& c = curr_[i];
        c.plateId = (p.x >= 0.0f) ? 0u : 1u;
        bool inSuperCont = (p.z > 0.15f && std::fabs(p.x) < 0.72f && std::fabs(p.y) < 0.62f);
        if (inSuperCont) {
            c.contThick = 34.0f;
            c.oceanThick = 0.0f;
            c.sediment = 0.40f;
            if (std::fabs(p.x) < 0.16f) c.riftIntensity = 0.90f;
        } else {
            c.contThick = 0.0f;
            c.oceanThick = 6.5f;
            c.oceanAge = 0.75f;
        }
        c.bedrock = bedrockFromCrust(c);
        c.elev = c.bedrock;
        c.tempC = 24.0f * lutInsolBase_[i] - std::max(0.0f, c.elev) * 6.0f;
        c.precip = lutBeltMoist_[i];
    }
    updateOpenOceanMask(0.0f);
    computeMetrics(0.0f, 0.0f);
}

void GeodesicSim::initLakeBasinScenario(uint32_t frequency, uint32_t seed) {
    seed_ = seed;
    timeMa_ = 0.0f;
    stepCount_ = 0;
    autoSeaLevelShift_ = 0.0f;
    splitAccumMa_ = 0.0f;
    splitCount_ = 0;
    enableAutoSplit_ = false;
    hotspots_.clear();
    mesh_.build(frequency, 512, 256);
    rebuildStaticClimateLuts();

    const uint32_t N = mesh_.cellCount();
    curr_.assign(N, GeodesicCellState{});
    next_.assign(N, GeodesicCellState{});

    plates_.resize(1);
    plates_[0] = { { 1, 0, 0 }, { 0, 0, 0 }, 2.72f, 1.0f, 0.42f, 0.68f, 0.52f };

    for (uint32_t i = 0; i < N; ++i) {
        const Vec3d& p = mesh_.pos(i);
        GeodesicCellState& c = curr_[i];
        c.plateId = 0;
        // Large plateau with 2 deep enclosed depressions:
        // 1) Wet highland basin ABOVE sea level around (x=0.85, y=0.25, z=0.45)
        // 2) Deep rift basin BELOW sea level around (x=0.85, y=-0.10, z=-0.45)
        if (p.x > 0.30f) {
            c.oceanThick = 0.0f;
            c.sediment = 0.55f;
            float dHigh = std::hypot(p.y - 0.20f, p.z - 0.38f);
            float dSubSea = std::hypot(p.y + 0.05f, p.z + 0.38f);
            c.contThick = 38.0f;
            if (dHigh < 0.24f) {
                c.contThick = mixG(28.5f, 38.0f, smoothstepG(0.08f, 0.24f, dHigh));
            }
            if (dSubSea < 0.24f) {
                c.contThick = mixG(16.5f, 38.0f, smoothstepG(0.08f, 0.24f, dSubSea));
            }
            c.bedrock = bedrockFromCrust(c);
            c.elev = c.bedrock;
            c.tempC = 14.0f;
            c.precip = (dHigh < 0.35f) ? 0.85f : 0.72f;
        } else {
            c.contThick = 0.0f;
            c.oceanThick = 6.5f;
            c.bedrock = bedrockFromCrust(c);
            c.elev = c.bedrock;
            c.tempC = 18.0f;
            c.precip = 0.55f;
        }
    }
    updateOpenOceanMask(0.0f);
    computeMetrics(0.0f, 0.0f);
}

void GeodesicSim::updateOpenOceanMask(float seaLevel) {
    const uint32_t N = mesh_.cellCount();
    oceanMask_.assign(N, 0);
    bfsQueue_.clear();

    // Seed flood-fill strictly from open oceanic basaltic basins below sea level
    // so landlocked continental/rift depressions BELOW sea level stay isolated lakes!
    for (uint32_t i = 0; i < N; ++i) {
        const GeodesicCellState& c = curr_[i];
        if (c.elev < seaLevel && c.contThick < 14.0f && c.oceanThick > 1.5f) {
            oceanMask_[i] = 1;
            bfsQueue_.push_back(i);
        }
    }
    size_t head = 0;
    while (head < bfsQueue_.size()) {
        uint32_t u = bfsQueue_[head++];
        uint8_t cnt = mesh_.neighborCount(u);
        for (uint8_t k = 0; k < cnt; ++k) {
            uint32_t v = mesh_.neighbor(u, k);
            if (!oceanMask_[v] && curr_[v].elev < seaLevel) {
                oceanMask_[v] = 1;
                bfsQueue_.push_back(v);
            }
        }
    }
    for (uint32_t i = 0; i < N; ++i) {
        curr_[i].isOpenOcean = oceanMask_[i];
    }
}

void GeodesicSim::trySplitPlate(float dtGeo) {
    if (plates_.size() >= 32u) return;
    splitAccumMa_ += dtGeo * 0.5f;
    if (splitAccumMa_ < 18.0f) return;
    splitAccumMa_ = 0.0f;

    const uint32_t N = mesh_.cellCount();
    const uint32_t numP = uint32_t(plates_.size());
    std::vector<uint32_t> contCount(numP, 0u);
    std::vector<uint32_t> totalCount(numP, 0u);
    std::vector<Vec3d> centroid(numP, { 0.0f, 0.0f, 0.0f });

    for (uint32_t i = 0; i < N; ++i) {
        uint16_t pid = curr_[i].plateId;
        if (pid < numP) {
            totalCount[pid]++;
            if (curr_[i].contThick >= 12.0f) contCount[pid]++;
            const Vec3d& p = mesh_.pos(i);
            centroid[pid].x += p.x;
            centroid[pid].y += p.y;
            centroid[pid].z += p.z;
        }
    }

    // Pick largest continental plate (fallback to largest overall plate)
    uint32_t bestP = 0u;
    uint32_t bestScore = 0u;
    for (uint32_t p = 0; p < numP; ++p) {
        uint32_t score = (contCount[p] >= 25u) ? (contCount[p] * 4u + totalCount[p]) : totalCount[p];
        if (score > bestScore && totalCount[p] >= 60u) {
            bestScore = score;
            bestP = p;
        }
    }
    if (bestScore < 60u) return;

    Vec3d center = normG(centroid[bestP]);
    Vec3d refUp = (std::fabs(center.y) < 0.85f) ? Vec3d{ 0.0f, 1.0f, 0.0f } : Vec3d{ 1.0f, 0.0f, 0.0f };
    Vec3d t1 = normG(crossG(center, refUp));
    Vec3d t2 = normG(crossG(center, t1));
    float angle = float(splitCount_) * 1.17f + float(seed_ % 97u) * 0.064f;
    Vec3d nSplit = normG({ t1.x * std::cos(angle) + t2.x * std::sin(angle),
                           t1.y * std::cos(angle) + t2.y * std::sin(angle),
                           t1.z * std::cos(angle) + t2.z * std::sin(angle) });

    // Create diverging Euler poles perpendicular to split plane
    Vec3d divAxis = normG(crossG(center, nSplit));
    GeodesicPlate parent = plates_[bestP];
    GeodesicPlate child = parent;
    uint16_t childPid = uint16_t(plates_.size());
    float kick = 0.055f;
    plates_[bestP].omega = { parent.omega.x - divAxis.x * kick, parent.omega.y - divAxis.y * kick, parent.omega.z - divAxis.z * kick };
    child.omega = { parent.omega.x + divAxis.x * kick, parent.omega.y + divAxis.y * kick, parent.omega.z + divAxis.z * kick };
    child.seedDir = normG({ center.x + nSplit.x * 0.18f, center.y + nSplit.y * 0.18f, center.z + nSplit.z * 0.18f });
    hsvRgb(float(childPid) / 32.0f + 0.11f, 0.48f, 0.72f, child.r, child.g, child.b);

    uint32_t moved = 0u;
    for (uint32_t i = 0; i < N; ++i) {
        GeodesicCellState& c = curr_[i];
        if (c.plateId != bestP) continue;
        const Vec3d& p = mesh_.pos(i);
        float wobble = (fbmSphere(p, 5.5f, seed_ + 2719u + splitCount_ * 37u, 2) - 0.5f) * 0.16f;
        float side = dotG(p, nSplit) + wobble;
        if (side > 0.0f) {
            c.plateId = childPid;
            ++moved;
        }
        if (std::fabs(side) < 0.085f && dotG(p, center) > 0.15f) {
            c.riftIntensity = std::max(c.riftIntensity, 0.85f);
            c.mantleHeat = clampG(c.mantleHeat + 0.35f, 0.0f, 1.35f);
            c.magma = clampG(c.magma + 0.45f, 0.0f, 1.4f);
        }
    }
    if (moved >= 15u) {
        plates_.push_back(child);
        ++splitCount_;
    } else {
        plates_[bestP].omega = parent.omega;
    }
}

void GeodesicSim::stepTectonics(float dtGeo, float tectScale) {
    if (enableAutoSplit_ && tectScale > 0.05f) {
        trySplitPlate(dtGeo);
    }

    const uint32_t N = mesh_.cellCount();
    const float dt = dtGeo * tectScale;
    const float spacing = mesh_.avgCellSpacingRad();

    // Forsyth & Uyeda (1975) 3D torque hierarchy on free multi-plate planets
    if (plates_.size() > 2u && dt > 1e-6f) {
        const size_t numP = plates_.size();
        const float torqueDt = clampG(dt * 0.045f, 0.0f, 0.08f);
        for (size_t i = 0; i < numP; ++i) {
            bool iCont = (plates_[i].isContinental > 0.5f);
            const Vec3d& r = plates_[i].seedDir;
            Vec3d t{ 0.0f, 0.0f, 0.0f };
            for (size_t j = 0; j < numP; ++j) {
                if (j == i) continue;
                Vec3d d{ plates_[j].seedDir.x - r.x, plates_[j].seedDir.y - r.y, plates_[j].seedDir.z - r.z };
                float d2 = d.x * d.x + d.y * d.y + d.z * d.z + 0.08f;
                float invD = 1.0f / std::sqrt(d2);
                float w = 1.0f / (d2 * d2 + 0.15f);
                bool jCont = (plates_[j].isContinental > 0.5f);
                float fMag = (!iCont && jCont) ? (0.14f * clampG(plates_[i].density - 2.6f, 0.25f, 0.8f) * w)
                           : (!iCont && !jCont) ? (-0.016f * w)
                           : (iCont && !jCont)  ? (0.005f * w)
                                                : (-0.018f * w);
                Vec3d f{ d.x * invD * fMag, d.y * invD * fMag, d.z * invD * fMag };
                Vec3d rxF = crossG(r, f);
                t.x += rxF.x; t.y += rxF.y; t.z += rxF.z;
            }
            float keelDrag = iCont ? 1.45f : 0.45f;
            Vec3d& om = plates_[i].omega;
            om.x = om.x * (1.0f - torqueDt * 0.35f * keelDrag) + t.x * torqueDt;
            om.y = om.y * (1.0f - torqueDt * 0.35f * keelDrag) + t.y * torqueDt;
            om.z = om.z * (1.0f - torqueDt * 0.35f * keelDrag) + t.z * torqueDt;
            float len = std::sqrt(dotG(om, om));
            float target = iCont ? 0.065f : 0.135f;
            if (len > 1e-5f) {
                float cLen = clampG(len, target * 0.45f, target * 1.45f);
                float sc = cLen / len;
                om.x *= sc; om.y *= sc; om.z *= sc;
            }
            Vec3d dr = crossG(om, r);
            plates_[i].seedDir = normG({ r.x + dr.x * dt * 0.5f, r.y + dr.y * dt * 0.5f, r.z + dr.z * dt * 0.5f });
        }
    }

    // CFL substepping: a single semi-Lagrangian step must not move plates more than
    // a quarter cell, otherwise the back-trace skips neighbours and smears continents.
    int nSub = 1;
    if (dt > 1e-6f) {
        float maxSpeed = 0.0f;
        for (uint32_t i = 0; i < N; ++i) {
            Vec3d v = crossG(plates_[curr_[i].plateId].omega, mesh_.pos(i));
            maxSpeed = std::max(maxSpeed, std::sqrt(dotG(v, v)));
        }
        const float travelPerStep = maxSpeed * dt;
        const float limit = std::max(1e-6f, spacing * 0.25f);
        nSub = std::clamp(static_cast<int>(std::ceil(travelPerStep / limit)), 1, 8);
    }
    const float dtSub = dt / float(nSub);
    const float dtGeoSub = dtGeo / float(nSub);
    for (int s = 0; s < nSub; ++s) {
        advectTectonicsSubstep(dtGeoSub, dtSub, spacing);
    }
}

void GeodesicSim::advectTectonicsSubstep(float dtGeo, float dt, float spacing) {
    const uint32_t N = mesh_.cellCount();

    // Stage 1: Semi-Lagrangian spherical advection with BUOYANCY-ORDERED override!
    // Buoyant continental crust ALWAYS overrides dense oceanic crust — NO MORE COLLAPSE!
    for (uint32_t i = 0; i < N; ++i) {
        const GeodesicCellState& self = curr_[i];
        const GeodesicPlate& myP = plates_[self.plateId];
        const Vec3d& pos = mesh_.pos(i);
        Vec3d vel3 = crossG(myP.omega, pos);
        float vE = dotG(vel3, mesh_.east(i));
        float vN = dotG(vel3, mesh_.north(i));

        // Trace back slightly along sphere tangent using precomputed geodesic neighbor frame
        uint32_t srcIdx = i;
        float speed = std::hypot(vE, vN);
        if (speed * dt > spacing * 0.25f) {
            Vec3d back = normG({ pos.x - vel3.x * dt * 0.85f,
                                 pos.y - vel3.y * dt * 0.85f,
                                 pos.z - vel3.z * dt * 0.85f });
            srcIdx = mesh_.cellFromDir(back.x, back.y, back.z);
        }

        const GeodesicCellState& src = curr_[srcIdx];
        GeodesicCellState out = self;

        if (srcIdx != i && dt > 1e-6f) {
            const GeodesicPlate& srcP = plates_[src.plateId];
            Vec3d dPos = { pos.x - mesh_.pos(srcIdx).x, pos.y - mesh_.pos(srcIdx).y, pos.z - mesh_.pos(srcIdx).z };
            Vec3d dv = { srcP.omega.x - myP.omega.x, srcP.omega.y - myP.omega.y, srcP.omega.z - myP.omega.z };
            Vec3d dvTang = crossG(dv, pos);
            float relApproach = dotG(dvTang, dPos);

            const bool selfIsCont = (self.contThick >= 10.0f);
            const bool srcIsCont  = (src.contThick >= 10.0f);

            if (relApproach > 0.0f) {
                // Converging: buoyant continent wins; dense ocean subducts UNDER continent!
                if (srcIsCont && !selfIsCont) {
                    out = src;
                } else if (!srcIsCont && selfIsCont) {
                    // Keep continental crust completely intact; ocean subducts beneath it!
                    out = self;
                    out.contThick = clampG(out.contThick + dt * 1.4f, 0.0f, 76.0f);
                    out.arcStrength = clampG(out.arcStrength + dt * 0.25f, 0.0f, 1.0f);
                } else if (srcIsCont && selfIsCont) {
                    // Continent-continent collision: merge & strongly thicken mountain root!
                    out = self;
                    out.contThick = clampG(std::max(self.contThick, src.contThick) + dt * 4.2f, 0.0f, 76.0f);
                    out.upliftSubduct = clampG(out.upliftSubduct + dt * 0.95f, -1.2f, 1.8f);
                    out.stress = clampG(out.stress + dt * 0.85f, 0.0f, 1.4f);
                } else {
                    out = src;
                }
            } else {
                // Diverging gap: open fresh young oceanic basalt along active rift; preserve thick passive flanks
                if (self.plateId != src.plateId) {
                    if (self.riftIntensity > 0.20f || src.riftIntensity > 0.20f || (!selfIsCont && !srcIsCont)) {
                        out.contThick = std::max(0.0f, out.contThick - dt * 10.5f);
                        if (out.contThick < 10.0f) {
                            out.oceanThick = mixG(out.oceanThick, 5.2f, 0.50f);
                            out.oceanAge = mixG(out.oceanAge, 0.02f, 0.65f);
                        }
                        out.riftIntensity = std::max(out.riftIntensity, 0.55f);
                        out.mantleHeat = clampG(out.mantleHeat + dt * 0.22f, 0.0f, 1.3f);
                        out.magma = clampG(out.magma + dt * 0.32f, 0.0f, 1.4f);
                    }
                }
            }
        }

        // Evaluate 5/6 isotropic geodesic neighbors for boundaries, collisions, rifting & genesis
        float maxConv = 0.0f, maxDiv = 0.0f;
        bool hasContNb = false, hasOceanNb = false;
        uint8_t nbCnt = mesh_.neighborCount(i);
        for (uint8_t k = 0; k < nbCnt; ++k) {
            uint32_t nb = mesh_.neighbor(i, k);
            const GeodesicCellState& nc = curr_[nb];
            if (nc.plateId == out.plateId) continue;

            const GeodesicPlate& pA = plates_[out.plateId];
            const GeodesicPlate& pB = plates_[nc.plateId];
            Vec3d vA = crossG(pA.omega, pos);
            Vec3d vB = crossG(pB.omega, pos);
            Vec3d dir3{
                mesh_.pos(nb).x - pos.x,
                mesh_.pos(nb).y - pos.y,
                mesh_.pos(nb).z - pos.z
            };
            float len = std::sqrt(dotG(dir3, dir3));
            if (len > 1e-6f) {
                float invL = 1.0f / len;
                float conv = ((vA.x - vB.x) * dir3.x + (vA.y - vB.y) * dir3.y + (vA.z - vB.z) * dir3.z) * invL * 4.5f;
                maxConv = std::max(maxConv, conv);
                maxDiv = std::max(maxDiv, -conv);
                if (conv > 0.04f) {
                    if (nc.contThick >= 12.0f) hasContNb = true;
                    else hasOceanNb = true;
                }
            }
        }

        const bool amCont = (out.contThick >= 12.0f);
        const bool isMolten = (out.lithoTemp > 0.52f);
        out.oceanAge = clampG(out.oceanAge + dt * 0.015f, 0.0f, 1.0f);
        float heatCool = isMolten ? 0.14f : 0.010f;
        float lithoCool = isMolten ? 0.42f : 0.025f;
        out.mantleHeat = std::max(0.18f, out.mantleHeat - dtGeo * heatCool);
        out.lithoTemp = std::max(0.22f, out.lithoTemp - dtGeo * lithoCool);
        out.magma *= std::exp(-dtGeo * (isMolten ? 1.35f : 0.85f));
        out.stress *= std::exp(-dt * 0.70f);
        out.upliftSubduct *= std::exp(-dt * 0.55f);

        if (maxConv > 0.04f) {
            out.stress = clampG(out.stress + maxConv * dt * 0.9f, 0.0f, 1.4f);
            if (amCont && hasContNb) {
                // True continent-continent mountain building!
                out.contThick = clampG(out.contThick + maxConv * dt * 5.2f, 0.0f, 76.0f);
                out.upliftSubduct = clampG(out.upliftSubduct + maxConv * dt * 1.15f, -1.2f, 2.0f);
                out.magma = clampG(out.magma + maxConv * dt * 0.25f, 0.0f, 1.2f);
            } else if (amCont && hasOceanNb) {
                // Andean volcanic cordillera & island arc accretion (continental growth!)
                out.contThick = clampG(out.contThick + maxConv * dt * 2.2f, 0.0f, 72.0f);
                out.arcStrength = clampG(out.arcStrength + dt * 0.35f, 0.0f, 1.0f);
                out.magma = clampG(out.magma + maxConv * dt * 0.55f, 0.0f, 1.4f);
                out.upliftSubduct = clampG(out.upliftSubduct + maxConv * dt * 0.65f, -1.2f, 1.6f);
            } else if (!amCont && hasContNb) {
                // Oceanic plate subducting beneath continent -> trench!
                out.upliftSubduct = clampG(out.upliftSubduct - maxConv * dt * 1.15f, -1.4f, 1.2f);
                out.oceanAge = std::max(0.05f, out.oceanAge - dt * 0.04f);
            } else if (!amCont && hasOceanNb) {
                // Ocean-ocean subduction -> ISLAND ARC CONTINENTAL GENESIS!
                out.magma = clampG(out.magma + maxConv * dt * 0.60f, 0.0f, 1.4f);
                out.arcStrength = clampG(out.arcStrength + maxConv * dt * 0.28f, 0.0f, 1.0f);
                if (out.arcStrength > 0.35f) {
                    out.contThick = clampG(out.contThick + maxConv * dt * 2.8f, 0.0f, 34.0f);
                }
            }
        }

        // Active continental rifting & divergent spreading (passive margins preserved!)
        if (maxDiv > 0.04f || out.riftIntensity > 0.15f) {
            float rRate = (maxDiv * 1.15f + out.riftIntensity * 0.75f) * dt;
            out.mantleHeat = clampG(out.mantleHeat + rRate * 0.25f, 0.0f, 1.35f);
            out.magma = clampG(out.magma + rRate * 0.45f, 0.0f, 1.4f);
            if (maxDiv > 0.05f) {
                // Split active divergent margin into young oceanic basalt, keeping far-field continents intact
                out.contThick = std::max(0.0f, out.contThick - rRate * 11.0f);
                if (out.contThick <= 8.0f) {
                    out.oceanThick = clampG(mixG(out.oceanThick, 5.2f, 0.48f), 3.6f, 8.5f);
                    out.oceanAge = mixG(out.oceanAge, 0.02f, 0.65f);
                }
            } else if (!amCont) {
                out.oceanThick = clampG(mixG(out.oceanThick, 5.2f, 0.25f), 3.4f, 8.5f);
                out.oceanAge = mixG(out.oceanAge, 0.02f, 0.35f);
            }
            out.riftIntensity = std::max(0.0f, out.riftIntensity - dt * 0.05f);
        }

        // Mantle plume / oceanic plateau genesis (nucleates buoyant crust once lithosphere cools past molten!)
        if (out.lithoTemp < 0.68f && out.mantleHeat > 0.78f && out.contThick < 18.0f && out.riftIntensity < 0.12f && maxDiv < 0.05f) {
            out.contThick = clampG(out.contThick + (out.mantleHeat - 0.72f) * dt * 2.1f, 0.0f, 28.0f);
            out.magma = clampG(out.magma + dt * 0.25f, 0.0f, 1.3f);
        }

        next_[i] = out;
    }

    // Stage 2: ZERO-LOSS majority-vote plate-ID heal on 5/6-neighbor geodesic ring
    // (fixes isolated speckles WITHOUT erasing a single km of continental crust!)
    for (uint32_t i = 0; i < N; ++i) {
        uint16_t myPid = next_[i].plateId;
        uint8_t nbCnt = mesh_.neighborCount(i);
        int same = 0;
        uint16_t ids[6]{};
        for (uint8_t k = 0; k < nbCnt; ++k) {
            uint16_t np = next_[mesh_.neighbor(i, k)].plateId;
            ids[k] = np;
            if (np == myPid) ++same;
        }
        uint16_t outPid = myPid;
        if (same <= 1 && nbCnt >= 5) {
            uint16_t bestId = myPid;
            int bestCnt = 0;
            for (uint8_t a = 0; a < nbCnt; ++a) {
                int cnt = 1;
                for (uint8_t b = uint8_t(a + 1); b < nbCnt; ++b) {
                    if (ids[b] == ids[a]) ++cnt;
                }
                if (cnt > bestCnt) { bestCnt = cnt; bestId = ids[a]; }
            }
            if (bestCnt >= 3) outPid = bestId;
        }
        plateVoteScratch_[i] = outPid;
    }
    for (uint32_t i = 0; i < N; ++i) {
        next_[i].plateId = plateVoteScratch_[i];
    }
    curr_.swap(next_);
}

void GeodesicSim::stepIsostasyAndRebound(float dtGeo, float seaLevel, bool riftLabOnly) {
    const uint32_t N = mesh_.cellCount();

    // Precompute drifting 3D unit directions for the 8 deterministic oceanic hotspots
    Vec3d hsDirs[8]{};
    const size_t hsCount = std::min<size_t>(hotspots_.size(), 8u);
    for (size_t h = 0; h < hsCount; ++h) {
        const auto& hs = hotspots_[h];
        float ang = hs.driftRate * timeMa_;
        float ca = std::cos(ang), sa = std::sin(ang);
        Vec3d k = hs.driftAxis;
        Vec3d v = hs.dir;
        Vec3d kv = crossG(k, v);
        float kd = dotG(k, v);
        hsDirs[h] = normG({
            v.x * ca + kv.x * sa + k.x * kd * (1.0f - ca),
            v.y * ca + kv.y * sa + k.y * kd * (1.0f - ca),
            v.z * ca + kv.z * sa + k.z * kd * (1.0f - ca)
        });
    }

    for (uint32_t i = 0; i < N; ++i) {
        const GeodesicCellState& c = curr_[i];
        GeodesicCellState out = c;

        // Gentle neighbor crustal smoothing (keeps mountain roots sharp!)
        float avgCont = 0.0f;
        uint8_t cnt = mesh_.neighborCount(i);
        for (uint8_t k = 0; k < cnt; ++k) avgCont += curr_[mesh_.neighbor(i, k)].contThick;
        if (cnt > 0) avgCont /= float(cnt);
        out.contThick = mixG(c.contThick, avgCont, clampG(dtGeo * 0.045f, 0.0f, 0.08f));

        // 8 deterministic drifting oceanic mantle plumes -> permanent buoyant volcanic islands & chains!
        float plumeBoost = 0.0f;
        if (!riftLabOnly && hsCount > 0) {
            const Vec3d& pos = mesh_.pos(i);
            for (size_t h = 0; h < hsCount; ++h) {
                float d = clampG(dotG(pos, hsDirs[h]), -1.0f, 1.0f);
                float cosRad = std::cos(hotspots_[h].radiusRad);
                if (d > cosRad) {
                    float t = smoothstepG(cosRad, 1.0f, d) * hotspots_[h].strength;
                    plumeBoost = std::max(plumeBoost, t);
                }
            }
            if (plumeBoost > 0.02f) {
                out.magma = clampG(out.magma + plumeBoost * dtGeo * 1.45f, 0.0f, 1.5f);
                out.mantleHeat = clampG(out.mantleHeat + plumeBoost * dtGeo * 0.55f, 0.0f, 1.35f);
                if (out.lithoTemp < 0.72f) {
                    // Build permanent buoyant volcanic crust (22..34 km) so islands stay emergent & form chains!
                    out.contThick = clampG(out.contThick + plumeBoost * dtGeo * 5.8f, 0.0f, 34.0f);
                    if (out.contThick >= 12.0f) {
                        out.isHotspotCrust = 1;
                    }
                    out.oceanThick = std::max(0.0f, out.oceanThick - plumeBoost * dtGeo * 1.2f);
                }
            }
        }

        // Deep basin sediment lithification -> accretes into stable granite crust
        if (out.sediment > 2.2f) {
            float lith = std::min(out.sediment - 2.0f, dtGeo * 0.12f);
            out.sediment -= lith;
            out.contThick = clampG(out.contThick + lith * 0.85f, 0.0f, 76.0f);
        }

        float targetBedrock = bedrockFromCrust(out) + plumeBoost * 1.65f;
        out.bedrock = mixG(c.bedrock, targetBedrock, clampG(dtGeo * 0.35f, 0.0f, 0.45f));

        // Viscoelastic Glacial Isostatic Pressure & Post-Glacial Rebound!
        if (!riftLabOnly) {
            // Ice density (~0.92) vs mantle (~3.32) => ~3.5 km ice sheet depresses crust ~1.0 km!
            float iceLoadKm = c.iceThick * 3.5f;
            float targetDeflect = -(iceLoadKm * 0.28f);
            // Mantle relaxation timescale: warmer mantle rebounds faster
            float viscositySpeed = mixG(0.18f, 0.45f, clampG(c.mantleHeat, 0.0f, 1.0f));
            float kRelax = clampG(dtGeo * viscositySpeed, 0.0f, 0.35f);
            float prevDefl = c.iceDeflect;
            out.iceDeflect = mixG(prevDefl, targetDeflect, kRelax);
            out.reboundRate = (dtGeo > 1e-5f) ? ((out.iceDeflect - prevDefl) / dtGeo) : 0.0f;
        } else {
            out.iceDeflect = 0.0f;
            out.reboundRate = 0.0f;
        }

        out.elev = clampG(out.bedrock + out.iceDeflect, -10.8f, 9.2f);
        (void)seaLevel;
        next_[i] = out;
    }
    curr_.swap(next_);
}

void GeodesicSim::stepClimateAndHydro(float dtGeo, const ClimateParams& climate, bool riftLabOnly) {
    if (riftLabOnly) return;
    const uint32_t N = mesh_.cellCount();
    const float co2Boost = 9.5f * std::log(std::max(0.15f, climate.greenhouseCO2));
    const float seaLevel = climate.seaLevelOffset + autoSeaLevelShift_;

    // Update temperature, precipitation (NO grey ocean mist / wind clutter!), ice sheets, and erosion
    for (uint32_t i = 0; i < N; ++i) {
        const GeodesicCellState& c = curr_[i];
        GeodesicCellState out = c;

        float relE = c.elev - seaLevel;
        bool isOcean = (c.isOpenOcean == 1 && relE < 0.0f);

        float insol = climate.solarLuminosity * lutInsolBase_[i];
        float iceAlbedo = c.iceThick * (isOcean ? 6.5f : 10.0f);
        float baseT = insol * 51.0f - 18.0f + co2Boost - iceAlbedo - std::max(0.0f, relE) * 6.2f + c.magma * 3.2f;
        float hadeanHeat = smoothstepG(0.45f, 0.90f, c.lithoTemp) * 210.0f;
        float targetT = clampG(baseT + hadeanHeat, -65.0f, 320.0f);
        float tempMix = (c.tempC > 58.0f) ? clampG(dtGeo * 0.85f, 0.0f, 0.72f) : clampG(dtGeo * 0.45f, 0.0f, 0.65f);
        out.tempC = mixG(c.tempC, targetT, tempMix);

        // Topographic orographic rainfall using baked prevailing wind vectors + isotropic neighbor slopes
        float wE = lutPrevailWindE_[i], wN = lutPrevailWindN_[i];
        float gradE = 0.0f, gradN = 0.0f;
        float maxH = 0.0f, avgN = 0.0f;
        uint8_t cnt = mesh_.neighborCount(i);
        for (uint8_t k = 0; k < cnt; ++k) {
            uint32_t nb = mesh_.neighbor(i, k);
            float de = curr_[nb].elev - c.elev;
            maxH = std::max(maxH, de);
            avgN += curr_[nb].elev;
            gradE += de * mesh_.edgeDirE(i, k);
            gradN += de * mesh_.edgeDirN(i, k);
        }
        if (cnt > 0) avgN /= float(cnt);
        float oro = std::max(0.0f, wE * gradE + wN * gradN) * 0.45f;
        float shadow = std::max(0.0f, -(wE * gradE + wN * gradN)) * 0.25f;
        float normalP = clampG(lutBeltMoist_[i] + oro - shadow + (isOcean ? 0.14f : 0.0f), 0.04f, 1.0f);

        // Hadean steam aloft above 100C -> heavy deluge condensation rain between 100C and 35C!
        if (out.tempC > 100.0f) {
            out.steamMoist = clampG(mixG(c.steamMoist, 1.05f, 0.15f), 0.85f, 1.30f);
            out.precip = 0.0f;
        } else {
            float delugeBand = smoothstepG(100.0f, 68.0f, out.tempC) * smoothstepG(32.0f, 52.0f, out.tempC);
            float deluge = delugeBand * std::max(0.0f, c.steamMoist - 0.35f) * 1.15f;
            float targetP = clampG(std::max(normalP, normalP * 0.45f + deluge), 0.04f, 1.0f);
            out.precip = mixG(c.precip, targetP, clampG(dtGeo * 0.55f, 0.0f, 0.72f));
            out.steamMoist = mixG(c.steamMoist, normalP, clampG(dtGeo * (delugeBand > 0.05f ? 0.24f : 0.18f), 0.0f, 0.45f));
        }

        // Ice sheet mass balance (melts completely above 55C; grows below 0C)
        if (out.tempC > 55.0f) {
            out.iceThick = 0.0f;
        } else if (!isOcean) {
            if (out.tempC < 0.0f) {
                float acc = smoothstepG(0.0f, -12.0f, out.tempC) * (0.25f + 0.75f * out.precip) * dtGeo * 0.55f;
                out.iceThick = clampG(c.iceThick + acc, 0.0f, 1.0f);
            } else {
                float melt = smoothstepG(0.0f, 10.0f, out.tempC) * dtGeo * 0.75f;
                out.iceThick = clampG(c.iceThick - melt, 0.0f, 1.0f);
            }
        } else {
            out.iceThick = (out.tempC < -2.2f)
                ? clampG(c.iceThick + dtGeo * 0.22f, 0.0f, 0.85f)
                : std::max(0.0f, c.iceThick - dtGeo * 0.65f);
        }

        // River accumulation (rain + meltwater + upstream neighbor inflow!)
        float inflow = 0.0f;
        if (!isOcean && out.tempC < 100.0f) {
            for (uint8_t k = 0; k < cnt; ++k) {
                uint32_t nb = mesh_.neighbor(i, k);
                float nSurf = curr_[nb].elev + curr_[nb].lakeDepth;
                float mySurf = c.elev + c.lakeDepth;
                if (nSurf > mySurf + 0.005f) {
                    inflow += curr_[nb].riverFlow * 0.32f;
                }
            }
        }
        float meltwater = c.iceThick * smoothstepG(-2.0f, 8.0f, out.tempC) * 0.45f;
        float runoffSeed = out.precip * 0.26f + meltwater;
        out.riverFlow = (!isOcean && out.tempC < 100.0f)
            ? mixG(c.riverFlow, clampG(runoffSeed + inflow * 0.88f, 0.0f, 2.2f), clampG(dtGeo * 0.5f, 0.0f, 0.6f))
            : 0.0f;
        out.wetness = (!isOcean && out.tempC < 100.0f)
            ? clampG(out.precip * 0.62f + out.riverFlow * 0.45f + (c.lakeDepth > 0.03f ? 0.4f : 0.0f), 0.0f, 1.0f)
            : 0.0f;

        // Differential rock/sediment erosion + glacial U-valley carving + LOWSTAND shelf incision!
        if (climate.erosionRate > 0.001f && !isOcean && out.tempC < 110.0f) {
            float slope = std::hypot(gradE, gradN) * 0.25f;
            float sedFrac = clampG(c.sediment / std::max(0.35f, c.sediment + c.contThick * 0.15f), 0.0f, 1.0f);
            float erod = mixG(0.55f, 1.65f, sedFrac); // Crystalline mountains resist erosion!
            if (c.contThick >= 12.0f && c.contThick <= 30.0f && c.sediment < 0.6f) {
                erod *= 0.62f; // Basaltic mid-ocean volcanic islands resist rapid erosion!
            }
            float stepE = std::min(0.12f, dtGeo * climate.erosionRate * 0.25f);
            float cut = (slope * (0.25f + out.precip * 0.6f + out.riverFlow * 0.75f) * erod + out.iceThick * 0.16f) * stepE;

            // Lowstand river canyon incision on exposed continental shelves during glacial drawdown
            if (autoSeaLevelShift_ < -0.05f && c.contThick >= 4.0f && c.contThick <= 22.0f && relE > 0.0f && out.riverFlow > 0.20f) {
                float lowCut = out.riverFlow * std::fabs(autoSeaLevelShift_) * stepE * 0.85f;
                cut += lowCut;
                out.lowstandCut = clampG(c.lowstandCut + lowCut, 0.0f, 1.5f);
            }

            float sedCut = std::min(out.sediment, cut * 0.78f);
            out.sediment = std::max(0.0f, out.sediment - sedCut);
            out.contThick = std::max(0.0f, out.contThick - (cut - sedCut) * 0.55f);
            out.bedrock = std::max(-10.5f, out.bedrock - cut * 0.42f);

            // Alluvial basin / delta deposition
            if (c.elev < avgN - 0.015f || (relE < 0.45f && out.riverFlow > 0.30f)) {
                float dep = (std::max(0.0f, avgN - c.elev) * 0.5f + out.riverFlow * 0.10f) * stepE;
                out.sediment = clampG(out.sediment + dep, 0.0f, 9.0f);
            }
        }

        // Glacio-eustatic sea level rise turns previously incised lowstand shelf valleys into drowned estuaries!
        out.elev = clampG(out.bedrock + out.iceDeflect, -10.8f, 9.2f);
        next_[i] = out;
    }
    curr_.swap(next_);
}

void GeodesicSim::stepLakesAndEvaporites(float dtGeo, float seaLevel) {
    const uint32_t N = mesh_.cellCount();

    // Step 1: Identify open global ocean vs closed basins (both ABOVE & BELOW sea level!)
    updateOpenOceanMask(seaLevel);

    // Step 2: Fast Barnes Priority-Flood from global ocean to compute EXACT spillway height
    //         for every closed depression on the planet (flat floors, Great Lakes, sub-sea rift lakes!).
    spillElev_.resize(N);
    spillVis_.assign(N, 0);
    struct PqNode {
        float h;
        uint32_t idx;
        bool operator>(const PqNode& o) const { return h > o.h; }
    };
    std::priority_queue<PqNode, std::vector<PqNode>, std::greater<PqNode>> pq;
    for (uint32_t i = 0; i < N; ++i) {
        if (curr_[i].isOpenOcean == 1) {
            spillVis_[i] = 1;
            spillElev_[i] = std::max(seaLevel, curr_[i].elev);
            pq.push({ spillElev_[i], i });
        } else {
            spillElev_[i] = curr_[i].elev;
        }
    }
    while (!pq.empty()) {
        PqNode cur = pq.top();
        pq.pop();
        uint8_t cnt = mesh_.neighborCount(cur.idx);
        for (uint8_t k = 0; k < cnt; ++k) {
            uint32_t nb = mesh_.neighbor(cur.idx, k);
            if (!spillVis_[nb]) {
                spillVis_[nb] = 1;
                float nh = std::max(cur.h, curr_[nb].elev);
                spillElev_[nb] = nh;
                pq.push({ nh, nb });
            }
        }
    }

    // Step 3: Fill closed basins from rain + meltwater + rivers, subtract Clausius-Clapeyron LUT evaporation,
    //         route overflow out the spillway as rivers, and precipitate evaporite salt pans when arid!
    for (uint32_t i = 0; i < N; ++i) {
        GeodesicCellState& c = curr_[i];
        if (c.isOpenOcean == 1 || c.tempC > 95.0f) {
            c.lakeDepth = 0.0f;
            c.evaporite *= 0.90f;
            continue;
        }
        float maxBasinDepth = std::max(0.0f, spillElev_[i] - c.elev);
        float evap = evapRateFromTemp(c.tempC) * dtGeo * 0.08f;
        float supply = (c.precip * 0.30f + c.riverFlow * 0.45f + c.iceThick * smoothstepG(-2.0f, 8.0f, c.tempC) * 0.24f) * dtGeo * 1.25f;
        float netWater = supply - evap;

        if (maxBasinDepth > 0.015f) {
            float nextDepth = c.lakeDepth + netWater;
            if (nextDepth > maxBasinDepth) {
                float overflow = nextDepth - maxBasinDepth;
                c.riverFlow = clampG(c.riverFlow + overflow * 2.5f, 0.0f, 2.5f);
                // Feed lowest downstream neighbor toward ocean
                uint8_t cnt = mesh_.neighborCount(i);
                uint32_t spillNb = i;
                float bestS = spillElev_[i];
                for (uint8_t k = 0; k < cnt; ++k) {
                    uint32_t nb = mesh_.neighbor(i, k);
                    if (spillElev_[nb] < bestS) {
                        bestS = spillElev_[nb];
                        spillNb = nb;
                    }
                }
                if (spillNb != i) {
                    curr_[spillNb].riverFlow = clampG(curr_[spillNb].riverFlow + overflow * 2.0f, 0.0f, 2.5f);
                }
                nextDepth = maxBasinDepth;
            }
            c.lakeDepth = clampG(nextDepth, 0.0f, std::min(4.0f, maxBasinDepth));

            // Hot arid closed basins precipitate bright evaporite salt pans when drying out!
            if (evap > supply * 1.05f && c.lakeDepth < 0.08f) {
                c.evaporite = clampG(c.evaporite + (evap - supply) * 1.15f, 0.0f, 1.0f);
            } else if (c.lakeDepth > 0.20f) {
                c.evaporite = std::max(0.0f, c.evaporite - dtGeo * 0.25f);
            }
        } else {
            // Outside closed depressions: water drains freely to ocean (zero false continent flooding!)
            c.lakeDepth = std::max(0.0f, c.lakeDepth - dtGeo * 0.65f);
            c.evaporite = std::max(0.0f, c.evaporite - dtGeo * 0.05f);
        }
    }
}

void GeodesicSim::computeMetrics(float seaLevel, float autoShift) {
    const uint32_t N = mesh_.cellCount();
    double contA = 0.0, landA = 0.0, oceanA = 0.0, lakeA = 0.0, lakeSubA = 0.0, evapA = 0.0, iceA = 0.0, riftA = 0.0, magmaA = 0.0;
    double tSum = 0.0, pSum = 0.0, rebSum = 0.0, rebCnt = 0.0;
    float maxP = -20.0f, minT = 20.0f;
    uint32_t hsIslands = 0u;

    double npVar = 0.0, npCnt = 0.0;
    double spVar = 0.0, spCnt = 0.0;

    for (uint32_t i = 0; i < N; ++i) {
        const GeodesicCellState& c = curr_[i];
        double a = double(mesh_.area(i));
        float relE = c.elev - seaLevel;
        if (c.contThick >= 12.0f) contA += a;
        if (c.isHotspotCrust == 1 && c.elev > seaLevel) ++hsIslands;
        if (c.magma > 0.35f) magmaA += a;
        if (c.isOpenOcean == 1) oceanA += a;
        else if (c.lakeDepth > 0.03f) {
            lakeA += a;
            if (c.elev < seaLevel) lakeSubA += a;
        } else {
            landA += a;
        }
        if (c.evaporite > 0.35f) evapA += a;
        if (c.isOpenOcean == 0 && c.iceThick > 0.35f) iceA += a * double(c.iceThick);
        if (c.oceanAge < 0.14f && c.contThick < 6.0f) riftA += a;

        tSum += a * double(c.tempC);
        pSum += a * double(c.precip);
        if (std::fabs(c.reboundRate) > 1e-4f) {
            rebSum += a * double(c.reboundRate);
            rebCnt += a;
        }
        if (relE > maxP) maxP = relE;
        if (relE < minT) minT = relE;

        // Polar symmetry diagnostic (smoothness across high latitudes > 72 deg)
        float latY = mesh_.latSin(i);
        if (std::fabs(latY) > 0.95f) {
            float diffSum = 0.0f;
            uint8_t cnt = mesh_.neighborCount(i);
            for (uint8_t k = 0; k < cnt; ++k) {
                diffSum += std::fabs(curr_[mesh_.neighbor(i, k)].elev - c.elev);
            }
            float avgD = (cnt > 0) ? (diffSum / float(cnt)) : 0.0f;
            if (latY > 0.0f) { npVar += avgD; npCnt += 1.0; }
            else             { spVar += avgD; spCnt += 1.0; }
        }
    }

    metrics_.seaLevelShiftKm = autoShift;
    metrics_.effSeaLevelKm = seaLevel;
    metrics_.continentFrac = float(contA);
    metrics_.landFrac = float(landA);
    metrics_.oceanFrac = float(oceanA);
    metrics_.lakeFrac = float(lakeA);
    metrics_.lakeBelowSeaFrac = float(lakeSubA);
    metrics_.evaporiteFrac = float(evapA);
    metrics_.iceFrac = float(iceA);
    metrics_.magmaFrac = float(magmaA);
    metrics_.meanTempC = float(tSum);
    metrics_.meanPrecip = float(pSum);
    metrics_.meanReboundRate = (rebCnt > 0.0) ? float(rebSum / rebCnt) : 0.0f;
    metrics_.maxPeakKm = maxP;
    metrics_.maxTrenchKm = minT;
    metrics_.activeRiftFrac = float(riftA);
    metrics_.northPolarRough = (npCnt > 0.0) ? float(npVar / npCnt) : 0.0f;
    metrics_.southPolarRough = (spCnt > 0.0) ? float(spVar / spCnt) : 0.0f;
    metrics_.plateCount = uint32_t(plates_.size());
    metrics_.hotspotIslandCount = hsIslands;
}

void GeodesicSim::step(float dtGeo, const ClimateParams& climate, bool riftLabOnly) {
    if (dtGeo <= 1e-6f) return;

    // 1. Update glacio-eustatic sea level from integrated land-ice volume (coupled automatic sea level!)
    if (!riftLabOnly) {
        float targetShift = clampG(0.18f - metrics_.iceFrac * 2.4f, -0.85f, 0.35f);
        autoSeaLevelShift_ = mixG(autoSeaLevelShift_, targetShift, clampG(dtGeo * 0.35f, 0.0f, 0.25f));
    } else {
        autoSeaLevelShift_ = 0.0f;
    }
    const float seaLevel = climate.seaLevelOffset + autoSeaLevelShift_;

    // 2. Tectonics (Euler poles, buoyant override, continental genesis, collisions, rifting)
    stepTectonics(dtGeo, std::max(0.0f, climate.tectonicScale));

    // 3. Isostasy, sediment lithification & viscoelastic glacial rebound
    stepIsostasyAndRebound(dtGeo, seaLevel, riftLabOnly);

    // 4. Trimmed climate, ice sheets, rivers & lowstand erosion (NO ocean mist / wind clutter!)
    stepClimateAndHydro(dtGeo, climate, riftLabOnly);

    // 5. Lakes above & below sea level, evaporites & spillways
    if (!riftLabOnly) {
        stepLakesAndEvaporites(dtGeo, seaLevel);
    } else {
        updateOpenOceanMask(seaLevel);
    }

    // 6. Classify biomes & compute global metrics
    const uint32_t N = mesh_.cellCount();
    const float invHalfPi = 1.0f / (3.14159265f * 0.5f);
    for (uint32_t i = 0; i < N; ++i) {
        curr_[i].biomeId = classifyGeoBiome(curr_[i], seaLevel, mesh_.latAbs(i) * invHalfPi);
    }
    timeMa_ += dtGeo * 0.5f;
    ++stepCount_;
    computeMetrics(seaLevel, autoSeaLevelShift_);
}

} // namespace lithos
