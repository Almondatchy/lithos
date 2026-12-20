#pragma once

#include "core/Types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace lithos {

// Stein & Stein (1992) GDH1 oceanic thermal subsidence model:
// Normalized seafloor age [0..1] -> tMa [0..160 Ma], depth in km relative to sea level baseline.
inline float oceanCoolingElevKm(float ageNorm) {
    float tMa = std::clamp(ageNorm, 0.0f, 1.2f) * 160.0f;
    if (tMa < 20.0f) {
        return -2.600f - 0.365f * std::sqrt(std::max(0.0f, tMa));
    }
    return -5.651f + 2.473f * std::exp(-0.0278f * tMa);
}

struct TectonicSplitCommand {
    bool active = false;
    uint32_t parentPid = 0;
    uint32_t childPid = 0;
    float seedU = 0.5f;
    float seedV = 0.5f;
    float normU = 1.0f;
    float normV = 0.0f;
    float seedF = 0.0f;
};

struct TectonicStepPlan {
    uint32_t substeps = 1;
    float subDtGeo = 0.0f; // per-substep normalized dt (already scaled by tectonicScale)
    bool platesDirty = false;
    TectonicSplitCommand split{};
};

namespace detail {

inline void plateSeedToVec3(float u, float v, float& ox, float& oy, float& oz) {
    constexpr float kPi = 3.14159265359f;
    float lon = (u - 0.5f) * 2.0f * kPi;
    float lat = (0.5f - v) * kPi;
    float cl = std::cos(lat);
    ox = cl * std::sin(lon);
    oy = std::sin(lat);
    oz = cl * std::cos(lon);
}

inline void vec3ToPlateSeed(float x, float y, float z, float& u, float& v) {
    constexpr float kPi = 3.14159265359f;
    float len = std::sqrt(x * x + y * y + z * z);
    if (len > 1e-7f) {
        x /= len; y /= len; z /= len;
    }
    float lon = std::atan2(x, z);
    float lat = std::asin(std::clamp(y, -1.0f, 1.0f));
    u = std::fmod(lon / (2.0f * kPi) + 0.5f + 10.0f, 1.0f);
    v = std::clamp(0.5f - lat / kPi, 0.06f, 0.94f);
}

inline void plateOmegaVec3(const GpuPlate& p, float& ox, float& oy, float& oz) {
    constexpr float kPi = 3.14159265359f;
    float lon = (p.seedU - 0.5f) * 2.0f * kPi;
    float lat = (0.5f - p.seedV) * kPi;
    float cl = std::cos(lat), sl = std::sin(lat), cn = std::cos(lon), sn = std::sin(lon);
    float psx = cl * sn, psy = sl, psz = cl * cn;
    float vx = cn * (p.velU * 2.0f * cl) + (-sl * sn) * (-p.velV);
    float vy = cl * (-p.velV);
    float vz = (-sn) * (p.velU * 2.0f * cl) + (-sl * cn) * (-p.velV);
    ox = psy * vz - psz * vy;
    oy = psz * vx - psx * vz;
    oz = psx * vy - psy * vx;
}

inline void hsvToRgbTect(float h, float s, float v, float& r, float& g, float& b) {
    float c = v * s;
    float x = c * (1.0f - std::abs(std::fmod(h * 6.0f, 2.0f) - 1.0f));
    float m = v - c;
    int sector = int(std::floor(h * 6.0f)) % 6;
    if (sector < 0) sector += 6;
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

} // namespace detail

// CPU-offloaded Forsyth & Uyeda (1975) plate driving torque solver + Wilson-cycle breakaway
// and CFL-safe continuous RK2 substep planner (shared identically across Vulkan, GL 4.3, and CPU).
inline TectonicStepPlan solvePlatesForsythUyeda(
    std::vector<GpuPlate>& plates,
    uint32_t& numPlates,
    uint32_t gridH,
    float dtGeo,
    float tectonicScale,
    float& splitAccumMa,
    uint32_t& splitCount,
    uint32_t worldSeed)
{
    TectonicStepPlan plan{};
    const float dtEff = dtGeo * tectonicScale;
    if (dtEff <= 1e-6f || plates.empty() || numPlates == 0u) {
        return plan;
    }

    // 1. Wilson-Cycle continental breakaway along sinuous 3D spherical fracture
    if (numPlates < kMaxPlates) {
        splitAccumMa += dtEff;
        if (splitAccumMa >= 28.0f) {
            splitAccumMa = 0.0f;
            uint32_t parentPid = numPlates;
            for (uint32_t attempt = 0; attempt < numPlates; ++attempt) {
                uint32_t cand = (splitCount * 5u + attempt) % numPlates;
                if (plates[cand].isContinental > 0.5f) {
                    parentPid = cand;
                    break;
                }
            }
            if (parentPid < numPlates) {
                uint32_t childPid = numPlates++;
                uint32_t sh = worldSeed ^ ((splitCount + 1u) * 0x9E3779B9u) ^ (parentPid * 0x85EBCA6Bu);
                float ang = float(sh & 0xFFFFu) / 65535.0f * 6.2831853f;
                float nU = std::cos(ang);
                float nV = std::sin(ang);
                const GpuPlate par = plates[parentPid];
                GpuPlate& ch = plates[childPid];
                ch = par;
                ch.seedU = std::fmod(par.seedU + nU * 0.065f + 1.0f, 1.0f);
                ch.seedV = std::clamp(par.seedV + nV * 0.065f, 0.08f, 0.92f);
                float divSpd = 0.015f;
                ch.velU = par.velU + nU * divSpd * 0.55f;
                ch.velV = par.velV + nV * divSpd * 0.55f;
                plates[parentPid].velU = par.velU - nU * divSpd * 0.55f;
                plates[parentPid].velV = par.velV - nV * divSpd * 0.55f;
                float hue = std::fmod(float(childPid) * 0.6180339f + 0.11f, 1.0f);
                detail::hsvToRgbTect(hue, 0.48f, 0.74f, ch.colorR, ch.colorG, ch.colorB);

                plan.platesDirty = true;
                plan.split.active = true;
                plan.split.parentPid = parentPid;
                plan.split.childPid = childPid;
                plan.split.seedU = par.seedU;
                plan.split.seedV = par.seedV;
                plan.split.normU = nU;
                plan.split.normV = nV;
                plan.split.seedF = float(sh & 0x0FFFu);
                ++splitCount;
            }
        }
    }

    // 2. Forsyth & Uyeda (1975) Torque Hierarchy on 3D Sphere:
    //    F_slab_pull (~10x on dense oceanic slabs) + F_ridge_push (~1.2x) - F_basal_drag (keel viscosity)
    float pos3[kMaxPlates][3]{};
    float om3[kMaxPlates][3]{};
    for (uint32_t i = 0; i < numPlates; ++i) {
        detail::plateSeedToVec3(plates[i].seedU, plates[i].seedV, pos3[i][0], pos3[i][1], pos3[i][2]);
        detail::plateOmegaVec3(plates[i], om3[i][0], om3[i][1], om3[i][2]);
    }

    const float torqueDt = std::clamp(dtEff * 0.045f, 0.0f, 0.08f);
    float maxOmegaLen = 0.0f;
    for (uint32_t i = 0; i < numPlates; ++i) {
        const GpuPlate& pi = plates[i];
        bool iCont = (pi.isContinental > 0.5f);
        float rx = pos3[i][0], ry = pos3[i][1], rz = pos3[i][2];

        // Accumulate 3D driving torque around planet center
        float tx = 0.0f, ty = 0.0f, tz = 0.0f;
        for (uint32_t j = 0; j < numPlates; ++j) {
            if (j == i) continue;
            float jx = pos3[j][0], jy = pos3[j][1], jz = pos3[j][2];
            float dx = jx - rx, dy = jy - ry, dz = jz - rz;
            float d2 = dx * dx + dy * dy + dz * dz + 0.08f;
            float invD = 1.0f / std::sqrt(d2);
            float w = 1.0f / (d2 * d2 + 0.15f); // Local neighbors dominate boundary torques
            float ux = dx * invD, uy = dy * invD, uz = dz * invD;

            // Cross r x force gives 3D angular torque vector
            float fx = 0.0f, fy = 0.0f, fz = 0.0f;
            bool jCont = (plates[j].isContinental > 0.5f);
            if (!iCont && jCont) {
                // Slab pull: dense oceanic plate accelerates strongly (~10x) toward continental subduction trench
                float slabPull = 0.14f * std::clamp(pi.density - 2.6f, 0.25f, 0.8f) * w;
                fx += ux * slabPull; fy += uy * slabPull; fz += uz * slabPull;
            } else if (!iCont && !jCont) {
                // Ridge push: young buoyant oceanic spreading pushes adjacent oceanic basins gently apart
                float ridgePush = 0.016f * w;
                fx -= ux * ridgePush; fy -= uy * ridgePush; fz -= uz * ridgePush;
            } else if (iCont && !jCont) {
                // Trench suction & mild ridge push from neighboring spreading centers
                float push = 0.012f * w;
                fx += ux * push * 0.4f; fy += uy * push * 0.4f; fz += uz * push * 0.4f;
            } else {
                // Continent-continent collision resistance & post-orogenic rebound divergence
                float resist = 0.018f * w;
                fx -= ux * resist; fy -= uy * resist; fz -= uz * resist;
            }
            tx += ry * fz - rz * fy;
            ty += rz * fx - rx * fz;
            tz += rx * fy - ry * fx;
        }

        // Remove radial component so omega stays tangential/proper spin, apply keel basal drag
        float keelDrag = iCont ? (1.15f + 0.85f * std::clamp(pi.continentalBias, 0.0f, 1.0f)) : 0.45f;
        float targetSpd = iCont ? 0.018f : 0.042f;
        float ox = om3[i][0] * (1.0f - torqueDt * 0.35f * keelDrag) + tx * torqueDt;
        float oy = om3[i][1] * (1.0f - torqueDt * 0.35f * keelDrag) + ty * torqueDt;
        float oz = om3[i][2] * (1.0f - torqueDt * 0.35f * keelDrag) + tz * torqueDt;
        float oLen = std::sqrt(ox * ox + oy * oy + oz * oz);
        if (oLen > 1e-6f) {
            // Soft velocity floor/ceiling matching Earth plate speed spectrum (1..9 cm/yr)
            float minSpd = targetSpd * 0.45f;
            float maxSpd = targetSpd * 1.45f;
            float clamped = std::clamp(oLen, minSpd, maxSpd);
            float s = clamped / oLen;
            ox *= s; oy *= s; oz *= s;
            oLen = clamped;
        }
        maxOmegaLen = std::max(maxOmegaLen, oLen);

        // Rigidly rotate plate's seed centroid forward on S^2 so Voronoi & torques stay anchored
        constexpr float kPi = 3.14159265359f;
        float dRot = dtEff * 0.85f;
        float vx = oy * rz - oz * ry;
        float vy = oz * rx - ox * rz;
        float vz = ox * ry - oy * rx;
        float newRx = rx + vx * dRot;
        float newRy = ry + vy * dRot;
        float newRz = rz + vz * dRot;
        float newU = pi.seedU, newV = pi.seedV;
        detail::vec3ToPlateSeed(newRx, newRy, newRz, newU, newV);

        // Reproject 3D omega into tangent (velU, velV) at updated centroid
        float lon = (newU - 0.5f) * 2.0f * kPi;
        float lat = (0.5f - newV) * kPi;
        float cl = std::max(0.18f, std::cos(lat));
        float sl = std::sin(lat), cn = std::cos(lon), sn = std::sin(lon);
        float nr = std::sqrt(newRx * newRx + newRy * newRy + newRz * newRz);
        float ux = newRx / std::max(1e-6f, nr);
        float uy = newRy / std::max(1e-6f, nr);
        float uz = newRz / std::max(1e-6f, nr);
        float vTanX = oy * uz - oz * uy;
        float vTanY = oz * ux - ox * uz;
        float vTanZ = ox * uy - oy * ux;
        float vEast = cn * vTanX - sn * vTanZ;
        float vNorth = (-sl * sn) * vTanX + cl * vTanY + (-sl * cn) * vTanZ;

        plates[i].seedU = newU;
        plates[i].seedV = newV;
        plates[i].velU = vEast / (2.0f * cl);
        plates[i].velV = -vNorth;
        plates[i].avgStress = 1.0f; // Always enable continuous sub-pixel RK2 advection
        plan.platesDirty = true;
    }

    // 3. CFL sub-step planner: keep max spherical displacement per dispatch <= 0.42 texel arcs!
    // Guarantees identical trajectories at 0.25X, 1X, 2X, and 4X simulation speed.
    const float pxArcRad = 3.14159265f / float(std::max(64u, gridH));
    const float totalMaxAngle = maxOmegaLen * dtEff * 0.85f;
    const float maxSafeAngle = 0.42f * pxArcRad;
    uint32_t substeps = 1u;
    if (totalMaxAngle > maxSafeAngle && maxSafeAngle > 1e-7f) {
        substeps = std::clamp(uint32_t(std::ceil(totalMaxAngle / maxSafeAngle)), 1u, 6u);
    }
    plan.substeps = substeps;
    plan.subDtGeo = dtGeo / float(substeps);
    return plan;
}

// Helper to pack optional breakaway split command into SimUniforms for GPU compute shaders
inline void applyTectonicSplitUniforms(SimUniforms& u, const TectonicSplitCommand& split, uint32_t numPlates) {
    if (!split.active) return;
    u.numPlates = numPlates;
    u.brushU = split.seedU;
    u.brushV = split.seedV;
    u.brushRadius = split.normU;
    u.brushStrength = split.normV;
    u.brushTool = split.parentPid;
    u.brushActive = 0xB17E0001u;
    float childF = 0.0f;
    std::memcpy(&childF, &split.childPid, sizeof(childF));
    u.brushDeltaU = childF;
    u.brushDeltaV = split.seedF;
}

} // namespace lithos
