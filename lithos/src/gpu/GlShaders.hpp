#pragma once

namespace lithos::gl::shaders {

// ==============================================================================
// 1. genesis.comp (GLSL 430 core)
//    SSBO binding=0: PlateBuffer (readonly)
//    Sampler binding=0: texBlueprint
//    Images 0..7: outCrust, outTectonic, outMantle, outAtmosphere, outClimate, outCloud, outFlora, outHazard
//    UBO binding=0: SimUniforms (128B)
// ==============================================================================
inline constexpr const char* kGenesisComp = R"GLSL(#version 430 core
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

struct Plate {
    vec4 seedVel;
    vec4 phys;
    vec4 colorType;
};

layout(std430, binding = 0) readonly buffer PlateBuffer {
    Plate plates[];
} plateBuf;

layout(binding = 0) uniform sampler2D texBlueprint;

layout(binding = 0, rgba32f) uniform writeonly image2D outCrust;
layout(binding = 1, rgba16f) uniform writeonly image2D outTectonic;
layout(binding = 2, rgba16f) uniform writeonly image2D outMantle;
layout(binding = 3, rgba16f) uniform writeonly image2D outAtmosphere;
layout(binding = 4, rgba16f) uniform writeonly image2D outClimate;
layout(binding = 5, rgba8)   uniform writeonly image2D outCloud;
layout(binding = 6, rgba16f) uniform writeonly image2D outFlora;
layout(binding = 7, rgba16f) uniform writeonly image2D outHazard;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra; // x=shiftHeld, y=useBlueprint (in genesis)
} u;

const float PI = 3.14159265359;

uint hashU(uint x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float hash21(vec2 p, uint seed) {
    uvec2 q = uvec2(ivec2(floor(p)) + 32768);
    uint h = hashU(q.x * 1973u + q.y * 9277u + seed * 26699u);
    return float(h & 0x00FFFFFFu) / float(0x01000000u);
}

float periodicNoise(vec2 p, float periodX, uint seed) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float x0 = mod(i.x, periodX);
    float x1 = mod(i.x + 1.0, periodX);
    float a = hash21(vec2(x0, i.y), seed);
    float b = hash21(vec2(x1, i.y), seed);
    float c = hash21(vec2(x0, i.y + 1.0), seed);
    float d = hash21(vec2(x1, i.y + 1.0), seed);
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float periodicFbm(vec2 uv, float baseFreqX, uint seed) {
    float val = 0.0;
    float amp = 0.5;
    float fx = baseFreqX;
    for (int i = 0; i < 6; ++i) {
        vec2 p = vec2(uv.x * fx, uv.y * (fx * 0.5));
        val += amp * periodicNoise(p, fx, seed + uint(i) * 1013u);
        fx *= 2.0;
        amp *= 0.5;
    }
    return val;
}

float sphereWrapDist(vec2 a, vec2 b) {
    float du = abs(a.x - b.x);
    du = min(du, 1.0 - du);
    float midLat = (0.5 * (a.y + b.y) - 0.5) * PI;
    float latScale = max(0.28, cos(midLat));
    float dx = du * 2.0 * latScale;
    float dy = (a.y - b.y);
    return sqrt(dx * dx + dy * dy);
}

void main() {
    ivec2 gid = ivec2(gl_GlobalInvocationID.xy);
    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    if (gid.x >= W || gid.y >= H) return;

    vec2 uv = (vec2(gid) + 0.5) / vec2(float(W), float(H));
    uint seed = u.gridInfo.w;
    uint numPlates = u.gridInfo.z;

    bool useBlueprint = (u.extra.y > 0.5);
    uint bestId = 0u;
    uint secondId = 0u;
    float bestDist = 1e9;
    float secondDist = 1e9;
    float edgeDist = 0.08;
    float boundaryMask = 0.0;
    float hotspotBoost = 0.0;
    vec4 eraDetail = vec4(0.0);

    if (useBlueprint) {
        ivec2 bpSize = textureSize(texBlueprint, 0);
        int bpW = bpSize.x;
        int bpH = bpSize.y / 3; // stacked 512x768: 0=blueprint, 1=era detail, 2=province detail
        ivec2 bpC = ivec2(int(floor(uv.x * float(bpW))) % bpW, clamp(int(floor(uv.y * float(bpH))), 0, bpH - 1));
        vec4 bp = texelFetch(texBlueprint, bpC, 0);
        // Bilinear sample era detail from bottom half
        vec2 dp = vec2(uv.x * float(bpW) - 0.5, uv.y * float(bpH) - 0.5);
        ivec2 di = ivec2(floor(dp));
        vec2 df = fract(dp);
        int x0 = (di.x % bpW + bpW) % bpW;
        int x1 = (x0 + 1) % bpW;
        int y0 = clamp(di.y, 0, bpH - 1) + bpH;
        int y1 = clamp(di.y + 1, 0, bpH - 1) + bpH;
        vec4 d00 = texelFetch(texBlueprint, ivec2(x0, y0), 0);
        vec4 d10 = texelFetch(texBlueprint, ivec2(x1, y0), 0);
        vec4 d01 = texelFetch(texBlueprint, ivec2(x0, y1), 0);
        vec4 d11 = texelFetch(texBlueprint, ivec2(x1, y1), 0);
        eraDetail = mix(mix(d00, d10, df.x), mix(d01, d11, df.x), df.y);

        bestId = min(uint(round(bp.r * 255.0 / 8.0)), numPlates - 1u);
        boundaryMask = (bp.g > 0.5) ? 0.92 : 0.0;
        hotspotBoost = bp.b;
        secondId = bestId;
        for (int dy = -2; dy <= 2 && secondId == bestId; ++dy) {
            int yy = clamp(bpC.y + dy, 0, bpH - 1);
            for (int dx = -2; dx <= 2; ++dx) {
                int xx = (bpC.x + dx + bpW) % bpW;
                uint nb = min(uint(round(texelFetch(texBlueprint, ivec2(xx, yy), 0).r * 255.0 / 8.0)), numPlates - 1u);
                if (nb != bestId) {
                    secondId = nb;
                    boundaryMask = max(boundaryMask, clamp(1.0 - length(vec2(float(dx), float(dy))) / 3.2, 0.0, 1.0) * 0.85);
                    break;
                }
            }
        }
        edgeDist = (1.0 - boundaryMask) * 0.14;
    } else {
        float warpX = (periodicFbm(uv + vec2(0.17, 0.31), 6.0, seed + 17u) - 0.5) * 0.085;
        float warpY = (periodicFbm(uv + vec2(0.63, 0.09), 6.0, seed + 53u) - 0.5) * 0.065;
        vec2 wuv = vec2(fract(uv.x + warpX + 1.0), clamp(uv.y + warpY, 0.001, 0.999));

        for (uint i = 0u; i < numPlates; ++i) {
            vec2 pSeed = plateBuf.plates[i].seedVel.xy;
            float d = sphereWrapDist(wuv, pSeed);
            if (d < bestDist) {
                secondDist = bestDist;
                secondId = bestId;
                bestDist = d;
                bestId = i;
            } else if (d < secondDist) {
                secondDist = d;
                secondId = i;
            }
        }
        edgeDist = secondDist - bestDist;
        boundaryMask = exp(-edgeDist * 52.0);
    }

    Plate pA = plateBuf.plates[bestId];
    Plate pB = plateBuf.plates[secondId];

    vec2 pAuv = pA.seedVel.xy;
    vec2 pBuv = pB.seedVel.xy;
    float du = pBuv.x - pAuv.x;
    du -= floor(du + 0.5);
    vec2 nAB = vec2(du * 2.0, pBuv.y - pAuv.y);
    nAB /= max(length(nAB), 1e-4);
    float convergence = (secondId == bestId) ? 0.0 : dot(pA.seedVel.zw - pB.seedVel.zw, nAB) * 40.0;

    float contNoise = periodicFbm(uv, 6.0, seed + 211u);
    float detailNoise = periodicFbm(uv, 24.0, seed + 409u);
    float ridgeNoise = 1.0 - abs(periodicFbm(uv, 16.0, seed + 701u) * 2.0 - 1.0);
    float lat = abs(uv.y - 0.5) * 2.0;

    // Two-stage curved domain warp for organic, consistent continents, peninsulas, and archipelagos
    float cwU1 = (periodicFbm(uv + vec2(0.11, 0.43), 6.0, seed + 307u) - 0.5) * 0.095;
    float cwV1 = (periodicFbm(uv + vec2(0.71, 0.19), 6.0, seed + 613u) - 0.5) * 0.070;
    vec2 cuv1 = vec2(fract(uv.x + cwU1 + 1.0), clamp(uv.y + cwV1, 0.002, 0.998));
    float cwU2 = (periodicFbm(cuv1 + vec2(0.29, 0.67), 12.0, seed + 811u) - 0.5) * 0.042;
    float cwV2 = (periodicFbm(cuv1 + vec2(0.83, 0.13), 12.0, seed + 947u) - 0.5) * 0.032;
    vec2 cuv = vec2(fract(cuv1.x + cwU2 + 1.0), clamp(cuv1.y + cwV2, 0.002, 0.998));
    float cratonMacro = periodicFbm(cuv, 6.0, seed + 211u);
    float cratonCluster = periodicFbm(cuv + vec2(0.37, 0.61), 14.0, seed + 521u);
    float beltRidge = 1.0 - abs(periodicFbm(cuv, 10.0, seed + 1301u) * 2.0 - 1.0);
    float arcSplinter = (convergence > 0.06 && pA.colorType.w < 0.5)
        ? boundaryMask * clamp(convergence, 0.0, 1.4) * (0.14 + 0.18 * ridgeNoise)
        : 0.0;

    // Coherent protocratons + curved coastal shelves + oceanic basin spacing
    float contScore = pA.phys.y * 0.38 + cratonMacro * 0.44 + cratonCluster * 0.22 + (beltRidge - 0.5) * 0.14 + (detailNoise - 0.5) * 0.14 - 0.15 + arcSplinter;
    if (useBlueprint) {
        contScore = ((pA.colorType.w > 0.5) ? 0.72 : 0.18) + (contNoise - 0.5) * 0.28 + (detailNoise - 0.5) * 0.14;
    }
    contScore += smoothstep(0.78, 1.0, lat) * 0.06 * (detailNoise - 0.40);

    float contMask = smoothstep(0.41, 0.51, contScore);
    float shelfMask = smoothstep(0.29, 0.43, contScore);
    float sunkenMask = shelfMask * (1.0 - contMask);

    float contThick = contMask * (27.0 + 17.0 * smoothstep(0.46, 0.78, contScore) + 7.5 * ridgeNoise)
                    + sunkenMask * (6.0 + 12.0 * shelfMask);
    float oceanThick = mix(6.5 + 2.5 * detailNoise, 0.0, clamp(contMask + sunkenMask * 0.75, 0.0, 1.0));
    float sediment = mix(0.55 * shelfMask, 0.28 + 0.50 * (1.0 - ridgeNoise), contMask);

    float uplift = 0.0;
    float magma = 0.0;
    float stress = boundaryMask * clamp(abs(convergence) * 0.65, 0.0, 1.0);

    if (convergence > 0.05) {
        bool bothCont = (pA.colorType.w > 0.5 && pB.colorType.w > 0.5);
        if (bothCont) {
            contThick += boundaryMask * clamp(convergence, 0.0, 1.8) * (10.0 + 12.0 * ridgeNoise);
            uplift = boundaryMask * clamp(convergence, 0.0, 1.5) * 0.85;
            magma = boundaryMask * 0.25;
        } else {
            uplift = -boundaryMask * clamp(convergence, 0.0, 1.5) * 0.75;
            magma = boundaryMask * clamp(convergence, 0.0, 1.5) * 0.75;
            if (pA.colorType.w > 0.5) contThick += boundaryMask * 9.0 * ridgeNoise;
            else oceanThick = max(2.2, oceanThick - boundaryMask * 2.2);
        }
    } else if (convergence < -0.05) {
        float divStr = clamp(-convergence, 0.0, 1.6);
        oceanThick = max(2.4, oceanThick - boundaryMask * divStr * 2.4);
        magma = boundaryMask * divStr * 0.85;
        uplift = boundaryMask * divStr * 0.25;
    }

    float plumeField = periodicFbm(uv + vec2(0.41, 0.73), 8.0, seed + 997u);
    float mantleHeat = smoothstep(0.68, 0.88, plumeField) * (useBlueprint ? 0.35 : 0.92) + magma * 0.45 + hotspotBoost * 1.15;
    if (hotspotBoost > 0.15) {
        magma = clamp(magma + hotspotBoost * 0.85, 0.0, 1.4);
        contThick += hotspotBoost * 8.0;
        uplift += hotspotBoost * 0.35;
    }
    float lithoTemp = clamp(0.28 + 0.55 * mantleHeat + (1.0 - contMask) * 0.12, 0.0, 1.0);
    // All new procedural worlds begin as a molten Hadean Magma Earth cooling rapidly into crust & rain
    if (!useBlueprint) {
        float crackNet = smoothstep(0.40, 0.78, ridgeNoise);
        mantleHeat = clamp(0.74 + 0.24 * plumeField + 0.18 * (1.0 - contMask), 0.72, 1.15);
        lithoTemp = clamp(0.84 + 0.14 * (1.0 - contMask) + 0.08 * crackNet, 0.80, 1.0);
        magma = clamp(max(magma, 0.48 + 0.58 * crackNet * (1.0 - contMask * 0.55) + 0.25 * boundaryMask), 0.38, 1.38);
    }

    float crustAge = mix(clamp(edgeDist * 5.2 + detailNoise * 0.15, 0.02, 0.98), 0.75, contMask);
    if (convergence < -0.05) crustAge *= smoothstep(0.0, 0.09, edgeDist);

    // Shaped undersea geology: orthogonal transform fracture zones, seamount/guyot chains & abyssal hills
    float fractPhase = (uv.y - 0.5) * 28.0 + sin(uv.x * PI * 2.0) * 1.2 + (periodicFbm(uv, 8.0, seed + 619u) - 0.5) * 2.8;
    float fractDist = abs(fract(fractPhase) - 0.5);
    float fractureSeam = exp(-fractDist * fractDist * 46.0) * (1.0 - contMask);
    float seamountRaw = periodicFbm(uv + vec2(0.19, 0.57), 18.0, seed + 911u);
    float seamountPeak = pow(clamp((seamountRaw - 0.62) / 0.38, 0.0, 1.0), 1.65);
    float guyotCap = mix(2.35, 1.45, crustAge);
    float seamountRelief = min(seamountPeak * 2.65, guyotCap) * (1.0 - clamp(contMask + sunkenMask * 0.6, 0.0, 1.0));
    float abyssHills = (1.0 - abs(periodicFbm(uv, 32.0, seed + 1217u) * 2.0 - 1.0)) * 0.44 * (1.0 - contMask);

    float rhoM = 3.32;
    float rhoC = 2.72;
    float cElev = (contThick * (rhoM - rhoC) / rhoM) - 4.45 + sediment * 0.48;
    float tMa = clamp(crustAge, 0.0, 1.2) * 160.0;
    float gdh1 = (tMa < 20.0) ? (-2.600 - 0.365 * sqrt(max(0.0, tMa))) : (-5.651 + 2.473 * exp(-0.0278 * tMa));
    float oElev = gdh1 + (oceanThick - 6.5) * 0.35 + sediment * 0.22
                + abyssHills + seamountRelief - fractureSeam * 0.72;
    float elev = mix(oElev, cElev, clamp(contMask + sunkenMask * 0.92, 0.0, 1.0));
    if (convergence > 0.05 && pA.colorType.w < 0.5) elev -= boundaryMask * clamp(convergence, 0.0, 1.4) * 3.9;
    if (convergence < -0.05 && contMask < 0.5) {
        float ridgeGain = boundaryMask * clamp(-convergence, 0.0, 1.4) * 1.85;
        float axialValley = exp(-edgeDist * edgeDist * 6400.0) * clamp(-convergence, 0.0, 1.4) * 0.88;
        elev += ridgeGain - axialValley;
    }
    elev += (detailNoise - 0.5) * mix(0.65, 1.35, contMask);
    elev = clamp(elev, -10.5, 8.8);

    float eraIce = -1.0;
    float eraMoist = -1.0;
    if (useBlueprint && eraDetail.a > 0.002) {
        float baseEraElev = eraDetail.r * 18.0 - 9.5;
        float ridgeAdd = eraDetail.g * (0.45 + 0.55 * ridgeNoise) * 1.15;
        elev = clamp(baseEraElev + (detailNoise - 0.5) * 0.45 + ridgeAdd * 0.35, -10.5, 8.8);
        if (elev >= -0.05) {
            contMask = smoothstep(-0.35, 0.35, elev);
            contThick = clamp(26.0 + max(0.0, elev) * 5.2 + eraDetail.g * 12.0, 18.0, 72.0);
            oceanThick = mix(6.5, 0.0, contMask);
            sediment = clamp(0.28 + 0.55 * (1.0 - eraDetail.g) * smoothstep(2.5, 0.0, elev), 0.05, 1.4);
        } else if (elev >= -2.1 && pA.colorType.w > 0.5) {
            float snk = clamp((elev + 2.1) / 2.05, 0.0, 1.0);
            contMask = 0.25 * snk;
            contThick = clamp(5.0 + snk * 13.0, 4.5, 19.0);
            oceanThick = mix(5.8, 1.8, snk);
            sediment = clamp(0.45 + 0.45 * snk, 0.2, 1.1);
        } else {
            contMask = 0.0;
            contThick = 0.0;
            oceanThick = clamp(6.5 + elev * 0.25, 3.0, 9.5);
            sediment = clamp(0.45 * smoothstep(-2.8, -0.2, elev), 0.0, 0.85);
        }
        eraIce = eraDetail.b;
        eraMoist = clamp((eraDetail.a * 255.0 - 1.0) / 254.0, 0.02, 1.0);
    }

    float signedLat = (uv.y - 0.5) * PI;
    float absLatDeg = abs(signedLat) * (180.0 / PI);
    float windU = -cos(absLatDeg * 0.05235988 * 3.0) * 0.55;
    float windV = -sin(signedLat * 6.0) * 0.22;
    float pressure = 0.5 + 0.16 * cos(absLatDeg * (PI / 30.0)) + (contNoise - 0.5) * 0.08;
    float moisture = (eraMoist >= 0.0) ? eraMoist : (mix(0.72, 0.38, contMask) * (0.45 + 0.55 * cos(signedLat * 1.2)));

    float baseTemp = 30.0 * cos(signedLat * 1.08) - 18.0 * pow(abs(sin(signedLat)), 2.2) + 9.5 * log(max(0.15, u.climate0.z));
    float surfTemp = baseTemp - max(0.0, elev) * 6.4;
    float precip = (eraMoist >= 0.0) ? clamp(eraMoist, 0.02, 1.0) : clamp(moisture * (0.5 + 0.5 * smoothstep(-0.2, 0.8, cos(signedLat * 3.0))), 0.0, 1.0);
    float ice = (eraIce >= 0.0) ? eraIce : (smoothstep(0.0, -10.0, surfTemp) * (0.6 + 0.4 * precip));
    if (elev < -0.1 && surfTemp > -2.5 && eraIce < 0.4) ice = 0.0;

    // Hadean Magma Earth: superheated steam atmosphere, zero ice, rain begins once crust cools below ~100C
    if (!useBlueprint) {
        surfTemp = clamp(165.0 + 75.0 * lithoTemp + 35.0 * (1.0 - contMask) - max(0.0, elev) * 4.0, 155.0, 290.0);
        moisture = clamp(0.96 + 0.24 * detailNoise, 0.90, 1.28);
        precip = 0.0;
        ice = 0.0;
    }

    vec4 cloudOut = vec4(0.0);
    if (useBlueprint) {
        cloudOut = vec4(clamp(precip * 0.72 + smoothstep(0.58, 0.9, detailNoise) * 0.25, 0.0, 1.0),
                        clamp(precip * 0.55, 0.0, 1.0),
                        clamp(smoothstep(0.50, 0.88, periodicFbm(uv + vec2(0.25, 0.5), 10.0, seed + 1423u)) * (0.25 + 0.65 * moisture), 0.0, 1.0),
                        clamp(max(0.0, precip - 0.72) * 1.4, 0.0, 1.0));
    }

    // Dynamic flora seeding (R=biomass, G=health, B=ash, A=scar) — sterile on molten Hadean Earth
    vec4 flora = vec4(0.0);
    float relElev = elev - u.climate0.w;
    if (useBlueprint && relElev > 0.02 && ice <= 0.45) {
        float tempFit = smoothstep(-4.0, 10.0, surfTemp) * (1.0 - smoothstep(38.0, 52.0, surfTemp));
        float moistFit = smoothstep(0.08, 0.65, precip);
        float elevFit = 1.0 - smoothstep(2.2, 4.2, relElev);
        float bio = clamp(tempFit * moistFit * elevFit * (1.0 - ice), 0.0, 1.0);
        float health = clamp(moistFit * 0.8 + tempFit * 0.2, 0.0, 1.0);
        flora = vec4(bio, health, 0.0, 0.0);
    }

    imageStore(outCrust, gid, vec4(contThick, oceanThick, sediment, elev));
    imageStore(outTectonic, gid, vec4(float(bestId), stress, uplift, magma));
    imageStore(outMantle, gid, vec4(mantleHeat, lithoTemp, crustAge, 0.0));
    imageStore(outAtmosphere, gid, vec4(windU, windV, pressure, moisture));
    imageStore(outClimate, gid, vec4(surfTemp, precip, ice, 0.0));
    if (u.extra.w >= 1.5 || (gid.x == 0 && gid.y == 0)) {
        imageStore(outCloud, gid, (u.extra.w >= 1.5) ? cloudOut : vec4(0.0));
    }
    imageStore(outFlora, gid, flora);
    imageStore(outHazard, gid, vec4(0.0));
}
)GLSL";

// ==============================================================================
// 2. brush.comp (GLSL 430 core)
//    Images 0..7 (READ_WRITE): ioCrust..ioHazard (zero scratch allocation)
// ==============================================================================
inline constexpr const char* kBrushComp = R"GLSL(#version 430 core
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(binding = 0, rgba32f) uniform image2D ioCrust;
layout(binding = 1, rgba16f) uniform image2D ioTectonic;
layout(binding = 2, rgba16f) uniform image2D ioMantle;
layout(binding = 3, rgba16f) uniform image2D ioAtmosphere;
layout(binding = 4, rgba16f) uniform image2D ioClimate;
layout(binding = 5, rgba8)   uniform image2D ioCloud;
layout(binding = 6, rgba16f) uniform image2D ioFlora;
layout(binding = 7, rgba16f) uniform image2D ioHazard;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra;
} u;

const float PI = 3.14159265359;

float sphereWrapDist(vec2 a, vec2 b) {
    float du = abs(a.x - b.x);
    du = min(du, 1.0 - du);
    float midLat = (0.5 * (a.y + b.y) - 0.5) * PI;
    float latScale = max(0.28, cos(midLat));
    float dx = du * 2.0 * latScale;
    float dy = (a.y - b.y);
    return sqrt(dx * dx + dy * dy);
}

float hashB(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

float ridgeNoiseB(vec2 uv) {
    vec2 p = uv * vec2(32.0, 16.0);
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hashB(i);
    float b = hashB(i + vec2(1.0, 0.0));
    float c = hashB(i + vec2(0.0, 1.0));
    float d = hashB(i + vec2(1.0, 1.0));
    float v = mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
    return 1.0 - abs(v * 2.0 - 1.0);
}

// Target biome params: vec4(elevKm, tempC, moist, ice), second: vec4(canopy, wet, isAquatic, riverHint)
void getBiomeTarget(uint bid, out vec4 p0, out vec4 p1) {
    switch (bid) {
        case 0u:  p0 = vec4(-4.5,   4.0, 0.50, 0.00); p1 = vec4(0.00, 0.00, 1.0, 0.00); break;
        case 1u:  p0 = vec4(-7.8,   2.0, 0.50, 0.00); p1 = vec4(0.00, 0.00, 1.0, 0.00); break;
        case 2u:  p0 = vec4(-0.35, 14.0, 0.60, 0.00); p1 = vec4(0.00, 0.00, 1.0, 0.00); break;
        case 3u:  p0 = vec4(-0.14, 27.0, 0.72, 0.00); p1 = vec4(0.05, 0.00, 1.0, 0.00); break;
        case 4u:  p0 = vec4(-1.2,  -9.0, 0.30, 0.68); p1 = vec4(0.00, 0.00, 1.0, 0.00); break;
        case 5u:  p0 = vec4( 1.2, -22.0, 0.18, 0.96); p1 = vec4(0.00, 0.02, 0.0, 0.00); break;
        case 6u:  p0 = vec4( 0.4,  -3.5, 0.34, 0.20); p1 = vec4(0.18, 0.28, 0.0, 0.00); break;
        case 7u:  p0 = vec4( 0.5,   2.5, 0.52, 0.05); p1 = vec4(0.64, 0.42, 0.0, 0.00); break;
        case 8u:  p0 = vec4( 0.8,   9.5, 0.62, 0.00); p1 = vec4(0.74, 0.50, 0.0, 0.00); break;
        case 9u:  p0 = vec4( 0.35, 13.5, 0.66, 0.00); p1 = vec4(0.80, 0.56, 0.0, 0.00); break;
        case 10u: p0 = vec4( 0.40, 12.5, 0.92, 0.00); p1 = vec4(0.94, 0.82, 0.0, 0.00); break;
        case 11u: p0 = vec4( 0.30, 18.5, 0.34, 0.00); p1 = vec4(0.38, 0.22, 0.0, 0.00); break;
        case 12u: p0 = vec4( 0.35, 23.5, 0.44, 0.00); p1 = vec4(0.58, 0.32, 0.0, 0.00); break;
        case 13u: p0 = vec4( 0.25, 27.0, 0.95, 0.00); p1 = vec4(0.99, 0.88, 0.0, 0.00); break;
        case 14u: p0 = vec4( 0.30, 26.0, 0.78, 0.00); p1 = vec4(0.86, 0.70, 0.0, 0.00); break;
        case 15u: p0 = vec4( 0.35, 26.5, 0.36, 0.00); p1 = vec4(0.34, 0.26, 0.0, 0.00); break;
        case 16u: p0 = vec4( 0.45, 12.5, 0.32, 0.00); p1 = vec4(0.32, 0.26, 0.0, 0.00); break;
        case 17u: p0 = vec4( 2.6,   4.0, 0.56, 0.04); p1 = vec4(0.28, 0.44, 0.0, 0.00); break;
        case 18u: p0 = vec4( 0.09, 19.0, 0.86, 0.00); p1 = vec4(0.66, 0.92, 0.0, 0.22); break;
        case 19u: p0 = vec4( 0.05, 26.5, 0.86, 0.00); p1 = vec4(0.78, 0.90, 0.0, 0.16); break;
        case 20u: p0 = vec4( 0.07, 19.5, 0.80, 0.00); p1 = vec4(0.60, 0.96, 0.0, 0.65); break;
        case 21u: p0 = vec4( 0.18, 13.0, 0.72, 0.00); p1 = vec4(0.00, 1.00, 1.0, 0.78); break;
        case 22u: p0 = vec4( 0.65, 22.0, 0.19, 0.00); p1 = vec4(0.14, 0.12, 0.0, 0.00); break;
        case 23u: p0 = vec4( 0.45, 31.0, 0.05, 0.00); p1 = vec4(0.02, 0.02, 0.0, 0.00); break;
        case 24u: p0 = vec4( 3.8,  -1.5, 0.26, 0.14); p1 = vec4(0.05, 0.18, 0.0, 0.00); break;
        default:  p0 = vec4( 5.6, -14.0, 0.38, 0.88); p1 = vec4(0.00, 0.06, 0.0, 0.00); break;
    }
}

void main() {
    ivec2 gid = ivec2(gl_GlobalInvocationID.xy);
    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    if (gid.x >= W || gid.y >= H) return;

    bool fullWeather = (u.extra.w >= 1.5);
    vec4 crust = imageLoad(ioCrust, gid);
    vec4 tect  = imageLoad(ioTectonic, gid);
    vec4 mant  = imageLoad(ioMantle, gid);
    vec4 atmo  = imageLoad(ioAtmosphere, gid);
    vec4 clim  = imageLoad(ioClimate, gid);
    vec4 cld   = fullWeather ? imageLoad(ioCloud, gid) : vec4(0.0);
    vec4 flora = imageLoad(ioFlora, gid);
    vec4 haz   = imageLoad(ioHazard, gid);

    uint brushActive = floatBitsToUint(u.brush1.y);
    uint packedTool  = floatBitsToUint(u.brush1.x);
    uint tool        = packedTool & 0xFFu;
    uint paintId     = min((packedTool >> 8u) & 0xFFu, 25u);

    if (brushActive != 0u && tool != 0u) {
        vec2 uv = (vec2(gid) + 0.5) / vec2(float(W), float(H));
        vec2 bp = u.brush0.xy;
        float dist = sphereWrapDist(uv, bp);
        float r = max(0.005, u.brush0.z);

        if (dist < r) {
            float t = 1.0 - dist / r;
            float falloff = t * t * (3.0 - 2.0 * t);
            float str = u.brush0.w * falloff;
            float signDir = (u.extra.x > 0.5) ? -1.0 : 1.0;
            float corSign = (uv.y >= 0.5) ? -1.0 : 1.0;

            if (tool == 1u) {
                crust.x = clamp(crust.x + str * 2.8 * signDir, 0.0, 72.0);
                crust.w = clamp(crust.w + str * 0.55 * signDir, -10.5, 9.0);
                tect.z = clamp(tect.z + str * 0.25 * signDir, -1.0, 1.0);
            } else if (tool == 2u) {
                crust.x = max(0.0, crust.x - str * 3.2);
                crust.y = clamp(crust.y + str * 0.6, 2.0, 10.0);
                crust.w = clamp(crust.w - str * 0.72, -10.8, 9.0);
                tect.z = clamp(tect.z - str * 0.4, -1.0, 1.0);
                flora.x *= (1.0 - str * 0.5);
            } else if (tool == 3u) {
                crust.x = mix(crust.x, 42.0, str * 0.35);
                crust.z = max(crust.z, 0.5 * falloff);
                crust.w = mix(crust.w, 1.15, str * 0.3);
                tect.y *= (1.0 - str * 0.4);
            } else if (tool == 4u) {
                mant.x = clamp(mant.x + str * 0.45, 0.0, 1.5);
                mant.y = clamp(mant.y + str * 0.28, 0.0, 1.2);
                tect.w = clamp(tect.w + str * 0.55, 0.0, 1.5);
                mant.w = clamp(mant.w + str * 0.35, 0.0, 1.2);
                crust.w = clamp(crust.w + str * 0.28, -10.5, 9.2);
            } else if (tool == 5u) {
                atmo.w = clamp(atmo.w + str * 0.55 * signDir, 0.0, 1.5);
                atmo.z = clamp(atmo.z - str * 0.14 * signDir, 0.1, 0.9);
                clim.y = clamp(clim.y + str * 0.35 * signDir, 0.0, 1.0);
            } else if (tool == 6u) {
                clim.x = clamp(clim.x + str * 9.0 * signDir, -65.0, 60.0);
                mant.y = clamp(mant.y + str * 0.12 * signDir, 0.0, 1.2);
            } else if (tool == 7u) {
                clim.z = clamp(clim.z + str * 0.45 * signDir, 0.0, 1.0);
                clim.x = clamp(clim.x - str * 4.5 * signDir, -65.0, 60.0);
                if (signDir > 0.0) flora.x *= (1.0 - str * 0.35);
            } else if (tool == 8u) {
                atmo.x = clamp(atmo.x + u.brush1.z * str * 14.0, -1.2, 1.2);
                atmo.y = clamp(atmo.y + u.brush1.w * str * 14.0, -1.2, 1.2);
                tect.y = clamp(tect.y + str * 0.22, 0.0, 1.2);
            } else if (tool == 9u) {
                // Volcanic eruption + ash plume
                haz.w = clamp(haz.w + str * 0.95, 0.0, 1.25);
                haz.x = clamp(haz.x + str * 0.42, 0.0, 1.5);
                tect.w = clamp(tect.w + str * 0.78, 0.0, 1.5);
                mant.x = clamp(mant.x + str * 0.38, 0.0, 1.5);
                flora.z = clamp(flora.z + str * 0.65, 0.0, 1.0);
                flora.w = clamp(flora.w + str * 0.50, 0.0, 1.0);
                flora.x *= (1.0 - str * 0.45);
            } else if (tool == 10u) {
                // Earthquake + fault rupture (+ tsunami offshore)
                haz.x = clamp(haz.x + str * 1.15, 0.0, 1.5);
                mant.w = clamp(mant.w + str * 0.95, 0.0, 1.3);
                tect.y = clamp(tect.y + str * 0.40, 0.0, 1.4);
                flora.w = clamp(flora.w + str * 0.18, 0.0, 1.0);
                if (crust.w - u.climate0.w < -0.15) {
                    haz.y = clamp(haz.y + str * 0.85, -1.0, 1.5);
                }
            } else if (tool == 11u) {
                // Tsunami / coastal surge wave
                if (crust.w - u.climate0.w < 0.35) {
                    haz.y = clamp(haz.y + str * 1.15, -1.0, 1.5);
                }
            } else if (tool == 12u) {
                // Rotating hurricane / cyclone vortex
                float du = uv.x - bp.x; du -= floor(du + 0.5);
                float rx = du * 2.0 * max(0.22, cos(uv.y * PI - PI * 0.5));
                float ry = uv.y - bp.y;
                float rl = max(0.002, length(vec2(rx, ry)));
                float tx = -ry / rl * corSign;
                float ty =  rx / rl * corSign;
                haz.z = clamp(haz.z + str * 0.92, 0.0, 1.25);
                atmo.x = clamp(mix(atmo.x, tx * 1.15, str * 0.65), -1.4, 1.4);
                atmo.y = clamp(mix(atmo.y, ty * 1.15, str * 0.65), -1.4, 1.4);
                atmo.z = clamp(atmo.z - str * 0.30, 0.06, 0.9);
                atmo.w = clamp(atmo.w + str * 0.55, 0.0, 1.5);
                cld.g = clamp(cld.g + str * 0.65, 0.0, 1.0);
                cld.a = clamp(cld.a + str * 0.75, 0.0, 1.0);
                if (crust.w - u.climate0.w < 0.25) {
                    haz.y = clamp(haz.y + str * 0.28, -1.0, 1.5);
                }
            } else if (tool == 13u) {
                // Mountain Builder (ridged orogenic uplift + lapse cooling + snowline)
                float ridge = ridgeNoiseB(uv);
                float lift = str * (0.45 + 0.85 * ridge) * signDir;
                crust.x = clamp(crust.x + lift * 4.5, 0.0, 72.0);
                crust.w = clamp(crust.w + lift * 1.15, -10.5, 9.0);
                tect.z = clamp(tect.z + str * 0.45 * signDir, -1.0, 1.0);
                if (signDir > 0.0) {
                    clim.x = clamp(clim.x - lift * 3.8, -65.0, 60.0);
                    float er = crust.w - u.climate0.w;
                    if (er > 3.6) clim.z = clamp(clim.z + str * 0.35, 0.0, 1.0);
                    flora.x *= (1.0 - smoothstep(2.4, 4.4, er) * str * 0.6);
                }
            } else if (tool == 14u) {
                // Rainforest Builder (humidify, warm cold pockets, dense lush canopy)
                float wStr = clamp(str * 0.72, 0.0, 1.0);
                if (crust.w - u.climate0.w < 0.12 && signDir > 0.0) {
                    crust.x = mix(crust.x, 28.0, wStr * 0.45);
                    crust.w = mix(crust.w, u.climate0.w + 0.25, wStr * 0.45);
                }
                if (signDir > 0.0) {
                    atmo.w = clamp(mix(atmo.w, 1.05, wStr * 0.65), 0.0, 1.5);
                    clim.y = clamp(mix(clim.y, 0.94, wStr * 0.75), 0.0, 1.0);
                    clim.x = clamp(mix(clim.x, max(clim.x, 26.0), wStr * 0.55), -65.0, 60.0);
                    clim.z = max(0.0, clim.z - wStr * 0.65);
                    flora.x = clamp(mix(flora.x, 0.99, wStr * 0.80), 0.0, 1.0);
                    flora.y = clamp(mix(flora.y, 0.98, wStr * 0.80), 0.0, 1.0);
                    flora.z *= (1.0 - wStr * 0.65);
                    flora.w *= (1.0 - wStr * 0.55);
                } else {
                    flora.x *= (1.0 - wStr * 0.65);
                    clim.y = max(0.02, clim.y - wStr * 0.55);
                }
            } else if (tool == 15u) {
                // Biome Painter (26 Earth biomes)
                vec4 p0, p1;
                getBiomeTarget(paintId, p0, p1);
                float pStr = clamp(str * 0.68, 0.0, 1.0);
                crust.w = mix(crust.w, u.climate0.w + p0.x, pStr * 0.55);
                if (p1.z < 0.5) {
                    crust.x = mix(crust.x, clamp(26.0 + max(0.0, p0.x) * 5.0, 18.0, 70.0), pStr * 0.55);
                } else if (paintId != 21u) {
                    crust.x = mix(crust.x, 0.0, pStr * 0.55);
                    crust.y = mix(crust.y, 6.2, pStr * 0.55);
                }
                clim.x = mix(clim.x, p0.y, pStr * 0.65);
                clim.y = mix(clim.y, p0.z, pStr * 0.72);
                clim.z = mix(clim.z, p0.w, pStr * 0.72);
                if (p1.w > 0.05) clim.w = clamp(mix(clim.w, p1.w, pStr * 0.75), 0.0, 1.5);
                atmo.w = mix(atmo.w, p0.z * 1.1, pStr * 0.65);
                flora.x = mix(flora.x, p1.x, pStr * 0.78);
                flora.y = mix(flora.y, clamp(p0.z * 0.85 + 0.15, 0.0, 1.0), pStr * 0.75);
                flora.z *= (1.0 - pStr * 0.5);
            } else if (tool == 18u && signDir > 0.0) {
                // Igneous LIP basalt pulse ash + eruption aura
                flora.z = clamp(flora.z + str * 0.25, 0.0, 1.0);
                haz.w   = clamp(haz.w   + str * 0.42, 0.0, 1.25);
            } else if (tool == 19u) {
                // Sunken Continental Crust (submerged granite plateau / Shift restores oceanic basalt)
                if (signDir > 0.0) {
                    float targetElev = u.climate0.w - (0.45 + 0.75 * (1.0 - falloff));
                    crust.x = mix(crust.x, 14.5 + 3.5 * falloff, str * 0.62);
                    crust.y = mix(crust.y, 1.8, str * 0.60);
                    crust.z = clamp(mix(crust.z, 0.55, str * 0.45), 0.0, 6.0);
                    crust.w = mix(crust.w, targetElev, str * 0.60);
                    tect.z = clamp(tect.z - str * 0.12, -1.0, 1.0);
                    flora.x *= (1.0 - str * 0.75);
                } else {
                    crust.x = max(0.0, crust.x - str * 4.5);
                    crust.y = mix(crust.y, 6.8, str * 0.55);
                    crust.w = mix(crust.w, u.climate0.w - 3.8, str * 0.55);
                }
            }
        }
    }

    imageStore(ioCrust, gid, crust);
    imageStore(ioTectonic, gid, tect);
    imageStore(ioMantle, gid, mant);
    imageStore(ioAtmosphere, gid, atmo);
    imageStore(ioClimate, gid, clim);
    if (fullWeather) {
        imageStore(ioCloud, gid, clamp(cld, 0.0, 1.0));
    }
    imageStore(ioFlora, gid, flora);
    imageStore(ioHazard, gid, haz);
}
)GLSL";

// ==============================================================================
// 3. tectonics.comp (GLSL 430 core)
//    Cross-polar spherical wraparound, cos(lat) metric scaling, CFL cap,
//    and divergence-aware plate-ID guard writing candidate tectonic to plateScratch_
//    Images 0..5: inCrust, inTectonic, inMantle, outCrust, outTectonic(scratch), outMantle
// ==============================================================================
inline constexpr const char* kTectonicsComp = R"GLSL(#version 430 core
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

struct Plate {
    vec4 seedVel;
    vec4 phys;
    vec4 colorType;
};

layout(binding = 0, rgba32f) uniform readonly image2D inCrust;
layout(binding = 1, rgba16f) uniform readonly image2D inTectonic;
layout(binding = 2, rgba16f) uniform readonly image2D inMantle;

layout(std430, binding = 0) readonly buffer PlateBuffer {
    Plate plates[];
} plateBuf;

layout(binding = 3, rgba32f) uniform writeonly image2D outCrust;
layout(binding = 4, rgba16f) uniform writeonly image2D outTectonic;
layout(binding = 5, rgba16f) uniform writeonly image2D outMantle;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra;
} u;

const float PI = 3.14159265359;

ivec2 wrapSphere(ivec2 p, int W, int H) {
    int x = p.x;
    int y = p.y;
    if (y < 0) {
        y = min(H - 1, -1 - y);
        x += W / 2;
    } else if (y >= H) {
        y = max(0, 2 * H - 1 - y);
        x += W / 2;
    }
    x %= W;
    if (x < 0) x += W;
    return ivec2(x, y);
}

vec2 wrapSphereUV(vec2 uv) {
    float u = uv.x;
    float v = uv.y;
    if (v < 0.0) {
        v = min(0.9999, -v);
        u += 0.5;
    } else if (v > 1.0) {
        v = max(0.0001, 2.0 - v);
        u += 0.5;
    }
    u = fract(u + 10.0);
    return vec2(u, v);
}

vec4 catmullRomWeights(float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    return vec4(
        -0.5 * t + t2 - 0.5 * t3,
        1.0 - 2.5 * t2 + 1.5 * t3,
        0.5 * t + 2.0 * t2 - 1.5 * t3,
        -0.5 * t2 + 0.5 * t3
    );
}

vec4 fetchCatmullRomMonoCrust(vec2 uv, int W, int H) {
    vec2 p = vec2(uv.x * float(W) - 0.5, uv.y * float(H) - 0.5);
    ivec2 i0 = ivec2(floor(p));
    vec2 f = fract(p);
    vec4 wx = catmullRomWeights(f.x);
    vec4 wy = catmullRomWeights(f.y);
    vec4 lo = vec4(1e9);
    vec4 hi = vec4(-1e9);
    vec4 sum = vec4(0.0);
    for (int dy = -1; dy <= 2; ++dy) {
        vec4 row = vec4(0.0);
        float wRow = (dy == -1) ? wy.x : ((dy == 0) ? wy.y : ((dy == 1) ? wy.z : wy.w));
        for (int dx = -1; dx <= 2; ++dx) {
            float wCol = (dx == -1) ? wx.x : ((dx == 0) ? wx.y : ((dx == 1) ? wx.z : wx.w));
            vec4 v = imageLoad(inCrust, wrapSphere(i0 + ivec2(dx, dy), W, H));
            row += v * wCol;
            if ((dx == 0 || dx == 1) && (dy == 0 || dy == 1)) {
                lo = min(lo, v);
                hi = max(hi, v);
            }
        }
        sum += row * wRow;
    }
    return clamp(sum, lo, hi);
}

vec4 fetchCatmullRomMonoMantle(vec2 uv, int W, int H) {
    vec2 p = vec2(uv.x * float(W) - 0.5, uv.y * float(H) - 0.5);
    ivec2 i0 = ivec2(floor(p));
    vec2 f = fract(p);
    vec4 wx = catmullRomWeights(f.x);
    vec4 wy = catmullRomWeights(f.y);
    vec4 lo = vec4(1e9);
    vec4 hi = vec4(-1e9);
    vec4 sum = vec4(0.0);
    for (int dy = -1; dy <= 2; ++dy) {
        vec4 row = vec4(0.0);
        float wRow = (dy == -1) ? wy.x : ((dy == 0) ? wy.y : ((dy == 1) ? wy.z : wy.w));
        for (int dx = -1; dx <= 2; ++dx) {
            float wCol = (dx == -1) ? wx.x : ((dx == 0) ? wx.y : ((dx == 1) ? wx.z : wx.w));
            vec4 v = imageLoad(inMantle, wrapSphere(i0 + ivec2(dx, dy), W, H));
            row += v * wCol;
            if ((dx == 0 || dx == 1) && (dy == 0 || dy == 1)) {
                lo = min(lo, v);
                hi = max(hi, v);
            }
        }
        sum += row * wRow;
    }
    return clamp(sum, lo, hi);
}

void samplePlatePlurality(vec2 uv, int W, int H, uint numPlates, out uint bestPid, out float bestPidF) {
    vec2 p = vec2(uv.x * float(W) - 0.5, uv.y * float(H) - 0.5);
    ivec2 i0 = ivec2(floor(p));
    vec2 f = fract(p);
    float maxPid = float(numPlates - 1u);

    uint ids[4];
    float ws[4];
    ids[0] = uint(clamp(round(imageLoad(inTectonic, wrapSphere(i0, W, H)).x), 0.0, maxPid));
    ids[1] = uint(clamp(round(imageLoad(inTectonic, wrapSphere(i0 + ivec2(1, 0), W, H)).x), 0.0, maxPid));
    ids[2] = uint(clamp(round(imageLoad(inTectonic, wrapSphere(i0 + ivec2(0, 1), W, H)).x), 0.0, maxPid));
    ids[3] = uint(clamp(round(imageLoad(inTectonic, wrapSphere(i0 + ivec2(1, 1), W, H)).x), 0.0, maxPid));
    ws[0] = (1.0 - f.x) * (1.0 - f.y);
    ws[1] = f.x * (1.0 - f.y);
    ws[2] = (1.0 - f.x) * f.y;
    ws[3] = f.x * f.y;

    uint winId = ids[0];
    float winW = -1.0;
    for (int a = 0; a < 4; ++a) {
        float tot = 0.0;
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

float hash21(vec2 p, uint seed) {
    uint h = uint(p.x * 374761393.0 + p.y * 668265263.0) + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xFFFFu) / 65535.0;
}

vec3 uvToSphere(vec2 uv) {
    float lon = (uv.x - 0.5) * 2.0 * PI;
    float lat = (0.5 - uv.y) * PI;
    float cl = cos(lat);
    return vec3(cl * sin(lon), sin(lat), cl * cos(lon));
}

vec2 sphereToUV(vec3 p) {
    p = normalize(p);
    float lon = atan(p.x, p.z);
    float lat = asin(clamp(p.y, -1.0, 1.0));
    float u = fract(lon / (2.0 * PI) + 0.5 + 10.0);
    float v = clamp(0.5 - lat / PI, 0.0005, 0.9995);
    return vec2(u, v);
}

vec3 plateSeedVec3(Plate pl) {
    float lon = (pl.seedVel.x - 0.5) * 2.0 * PI;
    float lat = (0.5 - pl.seedVel.y) * PI;
    float cl = cos(lat);
    return vec3(cl * sin(lon), sin(lat), cl * cos(lon));
}

uint findNearestPlateSeed(vec3 p3, uint numPlates) {
    uint bestId = 0u;
    float bestDot = -2.0;
    for (uint k = 0u; k < numPlates; ++k) {
        vec3 s3 = plateSeedVec3(plateBuf.plates[k]);
        float d = dot(p3, s3) + 0.035 * sin(p3.x * 6.0 + p3.y * 4.0 + float(k * 7u));
        if (d > bestDot) {
            bestDot = d;
            bestId = k;
        }
    }
    return bestId;
}

vec3 plateOmega(Plate pl) {
    float lon = (pl.seedVel.x - 0.5) * 2.0 * PI;
    float lat = (0.5 - pl.seedVel.y) * PI;
    float cl = cos(lat), sl = sin(lat), cn = cos(lon), sn = sin(lon);
    vec3 ps = vec3(cl * sn, sl, cl * cn);
    vec3 eEast = vec3(cn, 0.0, -sn);
    vec3 eNorth = vec3(-sl * sn, cl, -sl * cn);
    vec3 vs = eEast * (pl.seedVel.z * 2.0 * cl) + eNorth * (-pl.seedVel.w);
    return cross(ps, vs);
}

float organicSplitNoise(vec3 p, float seedF) {
    float a = sin(p.x * 5.2 + p.y * 3.1 + seedF * 0.017) * cos(p.z * 4.7 - p.x * 2.3 + seedF * 0.029);
    float b = sin(p.y * 9.3 - p.z * 6.4 + seedF * 0.043) * cos(p.x * 8.1 + p.z * 5.2 + seedF * 0.061);
    return a * 0.14 + b * 0.065;
}

void main() {
    ivec2 gid = ivec2(gl_GlobalInvocationID.xy);
    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    if (gid.x >= W || gid.y >= H) return;

    vec2 uv = (vec2(gid) + 0.5) / vec2(float(W), float(H));
    vec3 p3 = uvToSphere(uv);
    float dtGeo = u.timeInfo.x * u.climate1.y;

    vec4 tectC = imageLoad(inTectonic, gid);
    uint pid = uint(clamp(round(tectC.x), 0.0, float(u.gridInfo.z - 1u)));
    Plate myPlate = plateBuf.plates[pid];

    vec3 omSelf = plateOmega(myPlate);
    vec3 vSelf = cross(omSelf, p3);
    bool advect = (dtGeo > 1e-6 && myPlate.phys.w > 0.5);
    float dRot = dtGeo * 0.85;
    vec3 pMid = advect ? normalize(p3 - 0.5 * dRot * vSelf) : p3;
    vec3 pSrc = advect ? normalize(p3 - dRot * cross(omSelf, pMid)) : p3;
    vec2 srcUV = advect ? sphereToUV(pSrc) : uv;

    vec4 curCrust = imageLoad(inCrust, gid);
    vec4 curMant  = imageLoad(inMantle, gid);
    vec4 crust = advect ? fetchCatmullRomMonoCrust(srcUV, W, H) : curCrust;
    vec4 mant  = advect ? fetchCatmullRomMonoMantle(srcUV, W, H) : curMant;

    uint srcPid = pid;
    float srcPidF = tectC.x;
    if (advect) {
        samplePlatePlurality(srcUV, W, H, u.gridInfo.z, srcPid, srcPidF);
    }

    // Zero-VRAM automatic plate breakaway along curved 3D organic fracture (magic tag 0xB17E0001u)
    uint splitTag = floatBitsToUint(u.brush1.y);
    bool splitActive = (dtGeo > 1e-6 && splitTag == 0xB17E0001u);
    uint splitParent = floatBitsToUint(u.brush1.x);
    uint splitChild  = floatBitsToUint(u.brush1.z);
    float splitSeedF = u.brush1.w;

    float newPidF = tectC.x;
    uint newPid = pid;
    bool onSplitSeam = false;
    bool justSplit = false;
    if (splitActive && pid == splitParent && splitChild < u.gridInfo.z) {
        vec2 sp = u.brush0.xy;
        vec2 sn = u.brush0.zw;
        float sLon = (sp.x - 0.5) * 2.0 * PI;
        float sLat = (0.5 - sp.y) * PI;
        vec3 sEast = vec3(cos(sLon), 0.0, -sin(sLon));
        vec3 sNorth = vec3(-sin(sLat) * sin(sLon), cos(sLat), -sin(sLat) * cos(sLon));
        vec3 splitN3 = normalize(sEast * sn.x + sNorth * (-sn.y));
        float side = dot(p3, splitN3) + organicSplitNoise(p3, splitSeedF);
        if (side > 0.0) {
            newPid = splitChild;
            newPidF = float(splitChild);
        }
        if (abs(side) < 0.042) {
            onSplitSeam = true;
        }
        justSplit = true;
    }
    if (!justSplit && advect) {
        bool curCont = (curCrust.x >= 10.0);
        bool srcCont = (crust.x >= 10.0);
        if (srcCont && !curCont) {
            // Buoyant continental crust advancing into ocean: continent overrides oceanic lithosphere
            newPid = srcPid;
            newPidF = srcPidF;
        } else if (curCont && srcCont && srcPid != pid) {
            // Continent-continent collision suture: assign based on proximity to respective plate seeds
            vec3 sSelf = plateSeedVec3(plateBuf.plates[pid]);
            vec3 sSrc  = plateSeedVec3(plateBuf.plates[srcPid]);
            if (dot(p3, sSrc) > dot(p3, sSelf)) {
                newPid = srcPid;
                newPidF = srcPidF;
            } else {
                newPid = pid;
                newPidF = tectC.x;
            }
        } else if (curCont && !srcCont) {
            // Trailing continental margin vacated into oceanic rift: assign to closest drifting plate seed
            uint bestPid = findNearestPlateSeed(p3, u.gridInfo.z);
            newPid = bestPid;
            newPidF = float(bestPid);
        } else if (srcCont) {
            // Interior of drifting continent: carries plate ID with it!
            newPid = srcPid;
            newPidF = srcPidF;
        } else {
            // Oceanic lithosphere: tracks the drifting 3D Euler plate seeds
            uint bestPid = findNearestPlateSeed(p3, u.gridInfo.z);
            newPid = bestPid;
            newPidF = float(bestPid);
        }
    }
    Plate pA = plateBuf.plates[newPid];
    vec3 vA = cross(plateOmega(pA), p3);

    float maxConv = 0.0, maxDiv = 0.0, maxShear = 0.0;
    bool isBoundary = false, subductingHere = false, bothContinental = false;
    const ivec2 offs[8] = ivec2[8](
        ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1),
        ivec2(1, 1), ivec2(-1, 1), ivec2(1, -1), ivec2(-1, -1)
    );

    for (int i = 0; i < 8; ++i) {
        ivec2 nb = wrapSphere(gid + offs[i], W, H);
        uint nbPid = uint(clamp(round(imageLoad(inTectonic, nb).x), 0.0, float(u.gridInfo.z - 1u)));
        if (nbPid != newPid) {
            isBoundary = true;
            Plate pB = plateBuf.plates[nbPid];
            vec2 nbUV = (vec2(nb) + 0.5) / vec2(float(W), float(H));
            vec3 pNb = uvToSphere(nbUV);
            vec3 dVec = pNb - p3;
            float dl = max(length(dVec), 1e-5);
            vec3 dir = dVec / dl;
            vec3 dv = vA - cross(plateOmega(pB), p3);
            float conv = dot(dv, dir) * 42.0;
            float shear = length(dv - dir * dot(dv, dir)) * 42.0;
            maxConv = max(maxConv, conv);
            maxDiv = max(maxDiv, -conv);
            maxShear = max(maxShear, shear);
            if (conv > 0.04) {
                float nbCont = imageLoad(inCrust, nb).x;
                bool aIsCont = (crust.x >= 10.0);
                bool bIsCont = (nbCont >= 10.0);
                if (aIsCont && bIsCont) bothContinental = true;
                else if (!aIsCont && (bIsCont || pA.phys.x > pB.phys.x + 0.02)) subductingHere = true;
            }
        }
    }

    float stress = tectC.y, uplift = tectC.z, magma = tectC.w;
    float seismic = mant.w * exp(-max(0.02, dtGeo * 4.0 + u.timeInfo.y * 1.4));

    if (dtGeo > 1e-6) {
        mant.z = clamp(mant.z + dtGeo * 0.008, 0.0, 1.0);
        // Fast cooling from Hadean molten earth toward steady geodynamic mantle range
        float heatCool = (mant.y > 0.52) ? 0.14 : 0.012;
        mant.x = max(0.0, mant.x - dtGeo * heatCool);
        float lithoCool = (mant.y > 0.52) ? 0.42 : 0.16;
        mant.y = mix(mant.y, 0.24 + 0.54 * clamp(mant.x, 0.0, 1.0), clamp(dtGeo * lithoCool, 0.0, 0.65));

        if (onSplitSeam) {
            float heal = clamp(dtGeo * 0.85 + 0.05, 0.04, 0.28);
            if (crust.x < 12.0) {
                crust.y = clamp(mix(crust.y, 5.1, heal), 3.2, 9.5);
                mant.z = mix(mant.z, 0.02, heal);
            } else {
                crust.x = max(8.0, crust.x - heal * 5.2);
            }
            mant.x = clamp(mant.x + 0.45, 0.0, 1.25);
            magma = clamp(magma + 0.55, 0.0, 1.35);
            uplift = mix(uplift, 0.18, 0.25);
        }

        if (isBoundary) {
            float targetStress = clamp((maxConv + maxDiv + maxShear * 0.8) * 0.55, 0.0, 1.3);
            stress = clamp(stress + (targetStress - stress) * clamp(dtGeo * 2.5, 0.0, 1.0) + maxShear * dtGeo * 0.25, 0.0, 1.4);
            if (maxConv > 0.04) {
                if (bothContinental) {
                    crust.x = clamp(crust.x + maxConv * dtGeo * 2.2, 0.0, 76.0);
                    uplift = mix(uplift, clamp(maxConv * 0.85, 0.0, 1.35), 0.42);
                    magma = clamp(magma + maxConv * dtGeo * 0.22, 0.0, 1.2);
                } else if (subductingHere) {
                    crust.w -= maxConv * dtGeo * 0.48;
                    mant.z = max(0.0, mant.z - dtGeo * 0.02);
                    uplift = mix(uplift, -clamp(maxConv * 0.72, 0.0, 1.1), 0.4);
                    magma = clamp(magma + maxConv * dtGeo * 0.52, 0.0, 1.25);
                    if (magma > 0.55 && crust.x < 16.0) {
                        crust.x = clamp(crust.x + maxConv * dtGeo * 0.85, 0.0, 28.0);
                    }
                } else {
                    crust.x = clamp(crust.x + maxConv * dtGeo * (0.95 + mant.x * 0.35), 0.0, 72.0);
                    magma = clamp(magma + maxConv * dtGeo * 0.62, 0.0, 1.3);
                    uplift = mix(uplift, clamp(maxConv * 0.58, 0.0, 1.15), 0.38);
                }
            }
            if (maxDiv > 0.04) {
                if (crust.x > 6.0) {
                    crust.x = max(0.0, crust.x - maxDiv * dtGeo * 2.1);
                }
                if (crust.x < 8.0) {
                    float fHeal = clamp(maxDiv * dtGeo * 1.4, 0.0, 0.65);
                    crust.y = clamp(mix(crust.y, 5.0, fHeal), 2.8, 10.0);
                    mant.z = mix(mant.z, 0.02, fHeal);
                }
                magma = clamp(magma + maxDiv * dtGeo * 0.60, 0.0, 1.25);
                mant.x = clamp(mant.x + maxDiv * dtGeo * 0.16, 0.0, 1.25);
                uplift = mix(uplift, clamp(maxDiv * 0.2, 0.0, 1.0), 0.25);
            }
            uint frameIdx = floatBitsToUint(u.climate1.w);
            if (stress > 0.88 && hash21(vec2(gid), frameIdx + u.gridInfo.w) > 0.985) {
                seismic = clamp(seismic + stress * 0.9, 0.0, 1.3);
                stress *= 0.45;
            }
        } else {
            stress *= exp(-dtGeo * 1.2);
            uplift *= exp(-dtGeo * 1.5);
            magma  *= exp(-dtGeo * 1.4);
        }
    }

    imageStore(outCrust, gid, crust);
    imageStore(outTectonic, gid, vec4(newPidF, stress, uplift, magma));
    imageStore(outMantle, gid, vec4(mant.x, mant.y, mant.z, seismic));
}
)GLSL";

// ==============================================================================
// 3B. plate_heal.comp (GLSL 430 core)
//     Dedicated 3x3 majority-vote plate-ID heal & young basaltic seam smoothing.
//     Images 0..5: inScratchT, inCrust, inMantle, outTectonic, outCrust, outMantle
// ==============================================================================
inline constexpr const char* kPlateHealComp = R"GLSL(#version 430 core
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(binding = 0, rgba16f) uniform readonly image2D inScratchT;
layout(binding = 1, rgba32f) uniform readonly image2D inCrust;
layout(binding = 2, rgba16f) uniform readonly image2D inMantle;

layout(binding = 3, rgba16f) uniform writeonly image2D outTectonic;
layout(binding = 4, rgba32f) uniform writeonly image2D outCrust;
layout(binding = 5, rgba16f) uniform writeonly image2D outMantle;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra;
} u;

ivec2 wrapSphere(ivec2 p, int W, int H) {
    int x = p.x;
    int y = p.y;
    if (y < 0) {
        y = min(H - 1, -1 - y);
        x += W / 2;
    } else if (y >= H) {
        y = max(0, 2 * H - 1 - y);
        x += W / 2;
    }
    x %= W;
    if (x < 0) x += W;
    return ivec2(x, y);
}

void main() {
    ivec2 gid = ivec2(gl_GlobalInvocationID.xy);
    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    if (gid.x >= W || gid.y >= H) return;

    vec4 tc = imageLoad(inScratchT, gid);
    vec4 cc = imageLoad(inCrust, gid);
    vec4 mc = imageLoad(inMantle, gid);
    int maxPid = int(u.gridInfo.z) - 1;
    int myPid = clamp(int(round(tc.x)), 0, maxPid);

    int ids[8];
    int sameCount = 0;
    int k = 0;
    int idL = myPid, idR = myPid, idU = myPid, idD = myPid;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) continue;
            ivec2 nc = wrapSphere(gid + ivec2(dx, dy), W, H);
            int nb = clamp(int(round(imageLoad(inScratchT, nc).x)), 0, maxPid);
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
        int bestId = myPid;
        int bestCnt = 0;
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
            if (cc.x < 8.0) {
                cc.y = mix(cc.y, 5.2, 0.20);
                mc.z = mix(mc.z, 0.05, 0.20);
            }
        }
    }

    imageStore(outTectonic, gid, tc);
    imageStore(outCrust, gid, cc);
    imageStore(outMantle, gid, mc);
}
)GLSL";

// ==============================================================================
// 4. isostasy_volcanism.comp (GLSL 430 core)
// ==============================================================================
inline constexpr const char* kIsostasyComp = R"GLSL(#version 430 core
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(binding = 0, rgba32f) uniform readonly  image2D inCrust;
layout(binding = 1, rgba16f) uniform readonly  image2D inMantle;

layout(binding = 2, rgba32f) uniform writeonly image2D outCrust;
layout(binding = 3, rgba16f) uniform           image2D ioTectonic;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra;
} u;

ivec2 wrapSphere(ivec2 p, int W, int H) {
    int x = p.x;
    int y = p.y;
    if (y < 0) { y = min(H - 1, -1 - y); x += W / 2; }
    else if (y >= H) { y = max(0, 2 * H - 1 - y); x += W / 2; }
    x %= W;
    if (x < 0) x += W;
    return ivec2(x, y);
}

const float PI = 3.14159265359;

uint hashP(uint x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float hashUnit(uint s) {
    return float(hashP(s) & 0x00FFFFFFu) / float(0x01000000u);
}

float sphereHotspotDist(vec2 a, vec2 b) {
    float du = abs(a.x - b.x);
    du = min(du, 1.0 - du);
    float midLat = (0.5 * (a.y + b.y) - 0.5) * PI;
    float dx = du * 2.0 * max(0.28, cos(midLat));
    float dy = a.y - b.y;
    return sqrt(dx * dx + dy * dy);
}

float oceanCoolingElevKm(float ageNorm) {
    float tMa = clamp(ageNorm, 0.0, 1.2) * 160.0;
    if (tMa < 20.0) {
        return -2.600 - 0.365 * sqrt(max(0.0, tMa));
    }
    return -5.651 + 2.473 * exp(-0.0278 * tMa);
}

void main() {
    ivec2 gid = ivec2(gl_GlobalInvocationID.xy);
    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    if (gid.x >= W || gid.y >= H) return;

    vec4 crust = imageLoad(inCrust, gid);
    vec4 tect  = imageLoad(ioTectonic, gid);
    vec4 mant  = imageLoad(inMantle, gid);
    float dtGeo = u.timeInfo.x;

    vec2 uvIso = (vec2(gid) + 0.5) / vec2(float(W), float(H));
    float cosLatIso = max(0.22, cos((uvIso.y - 0.5) * PI));
    float wX = cosLatIso * cosLatIso;
    vec4 cAvg = (wX * (
        imageLoad(inCrust, wrapSphere(gid + ivec2(-1, 0), W, H)) +
        imageLoad(inCrust, wrapSphere(gid + ivec2(1, 0), W, H))) +
        imageLoad(inCrust, wrapSphere(gid + ivec2(0, -1), W, H)) +
        imageLoad(inCrust, wrapSphere(gid + ivec2(0, 1), W, H))
    ) / (2.0 * wX + 2.0);

    if (dtGeo > 1e-6) {
        float relax = clamp(dtGeo * 0.045, 0.0, 0.07);
        crust.x = mix(crust.x, cAvg.x, relax);
        crust.y = mix(crust.y, cAvg.y, relax);

        // Persistent deterministic oceanic mantle plumes build permanent buoyant volcanic islands & chains!
        vec2 uv = (vec2(gid) + 0.5) / vec2(float(W), float(H));
        uint seed = u.gridInfo.w;
        float plumeBoost = 0.0;
        for (uint p = 0u; p < 8u; ++p) {
            float pu = fract(hashUnit(seed * 37u + p * 1013u + 17u) + u.timeInfo.z * 0.00022 * (float(p & 1u) * 2.0 - 1.0));
            float pv = 0.14 + 0.72 * hashUnit(seed * 53u + p * 2027u + 41u);
            float d = sphereHotspotDist(uv, vec2(pu, pv));
            if (d < 0.052) {
                float w = 1.0 - d / 0.052;
                plumeBoost = max(plumeBoost, w * w);
            }
        }
        if (plumeBoost > 0.02) {
            tect.w = clamp(tect.w + plumeBoost * dtGeo * 1.45, 0.0, 1.45);
            if (crust.x < 33.0) {
                crust.x = clamp(crust.x + plumeBoost * dtGeo * 6.5, 0.0, 34.0);
            }
            crust.y = clamp(crust.y + plumeBoost * dtGeo * 1.6, 2.0, 10.5);
        }

        if (mant.x > 0.62 && mant.y < 0.72) {
            float plumeDrive = (mant.x - 0.62) * dtGeo * 0.58;
            tect.w = clamp(tect.w + plumeDrive, 0.0, 1.4);
            if (crust.x < 32.0) {
                crust.x = clamp(crust.x + plumeDrive * 2.4, 0.0, 74.0);
            }
        }

        if (crust.z > 2.2) {
            float lithify = min(crust.z - 2.0, dtGeo * 0.14);
            crust.z = max(0.0, crust.z - lithify);
            crust.x = clamp(crust.x + lithify * 0.85, 0.0, 74.0);
        }

        float rhoM = 3.32;
        float rhoC = 2.72;
        float contMask = smoothstep(2.0, 12.0, crust.x);
        float cElev = (crust.x * (rhoM - rhoC) / rhoM) - 4.35 + crust.z * 0.46;
        float oElev = oceanCoolingElevKm(mant.z) + (crust.y - 6.5) * 0.35 + crust.z * 0.22;
        float targetElev = mix(oElev, cElev, contMask) + (mant.x - 0.35) * 0.72 + tect.w * 0.85 + plumeBoost * 1.65;
        if (tect.z < -0.15 && contMask < 0.4) targetElev += tect.z * 3.2;
        else if (tect.z > 0.12 && contMask > 0.45) targetElev += tect.z * 1.25;

        crust.w = mix(crust.w, clamp(targetElev, -10.8, 9.2), clamp(dtGeo * 0.34, 0.0, 0.38));
        tect.w *= exp(-dtGeo * (mant.y > 0.52 ? 0.38 : 0.22));
    }

    imageStore(outCrust, gid, crust);
    imageStore(ioTectonic, gid, tect);
}
)GLSL";

// ==============================================================================
// 4B. province_rift.comp (GLSL 430 core)
//     Handles:
//     - Seed mode (dtGeo < -0.5): reads texBlueprint band 2 [2*bpH..3*bpH) or tectonic heuristics
//     - Brush mode (dtGeo == 0 && brushActive): tools 16=VolcanicArc, 17=RiftZone, 18=LIP
//     - Geo Stage 2B mode (dtGeo > 0): volcanic arc buildup, continental rift -> proto-ocean birth, LIP weathering
//     Samplers 0..1: texBlueprint, texClimate
//     Images 0..3 (READ_WRITE): ioCrust, ioTectonic, ioMantle, ioProvince (zero scratch!)
// ==============================================================================
inline constexpr const char* kProvinceRiftComp = R"GLSL(#version 430 core
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(binding = 0) uniform sampler2D texBlueprint;
layout(binding = 1) uniform sampler2D texClimate;

layout(binding = 0, rgba32f) uniform image2D ioCrust;
layout(binding = 1, rgba16f) uniform image2D ioTectonic;
layout(binding = 2, rgba16f) uniform image2D ioMantle;
layout(binding = 3, rgba16f) uniform image2D ioProvince;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra;
} u;

const float PI = 3.14159265359;

uint hashU(uint x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float hash21(vec2 p, uint seed) {
    uvec2 q = uvec2(ivec2(floor(p)) + 32768);
    uint h = hashU(q.x * 1973u + q.y * 9277u + seed * 26699u);
    return float(h & 0x00FFFFFFu) / float(0x01000000u);
}

float periodicNoise(vec2 p, float periodX, uint seed) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float x0 = mod(i.x, periodX);
    float x1 = mod(i.x + 1.0, periodX);
    return mix(
        mix(hash21(vec2(x0, i.y), seed), hash21(vec2(x1, i.y), seed), f.x),
        mix(hash21(vec2(x0, i.y + 1.0), seed), hash21(vec2(x1, i.y + 1.0), seed), f.x),
        f.y
    );
}

float coneFbm(vec2 uv, float freqX, uint seed) {
    float val = 0.0, amp = 0.5, fx = freqX;
    for (int i = 0; i < 4; ++i) {
        val += amp * periodicNoise(vec2(uv.x * fx, uv.y * (fx * 0.5)), fx, seed + uint(i) * 1013u);
        fx *= 2.0;
        amp *= 0.5;
    }
    return val;
}

float sphereWrapDist(vec2 a, vec2 b) {
    float du = abs(a.x - b.x);
    du = min(du, 1.0 - du);
    float midLat = (0.5 * (a.y + b.y) - 0.5) * PI;
    float latScale = max(0.28, cos(midLat));
    float dx = du * 2.0 * latScale;
    float dy = (a.y - b.y);
    return sqrt(dx * dx + dy * dy);
}

void main() {
    ivec2 gid = ivec2(gl_GlobalInvocationID.xy);
    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    if (gid.x >= W || gid.y >= H) return;

    vec2 uv = (vec2(gid) + 0.5) / vec2(float(W), float(H));
    vec4 crust = imageLoad(ioCrust, gid);
    vec4 tect  = imageLoad(ioTectonic, gid);
    vec4 mant  = imageLoad(ioMantle, gid);
    vec4 prov  = imageLoad(ioProvince, gid);

    // 1. Seed mode (dtGeo < -0.5)
    if (u.timeInfo.x < -0.5) {
        vec4 p = vec4(0.0, 0.0, 0.0, 0.5);
        if (u.extra.y > 0.5) {
            ivec2 bpSize = textureSize(texBlueprint, 0);
            int bpW = bpSize.x;
            int bpH = bpSize.y / 3;
            vec2 dp = vec2(uv.x * float(bpW) - 0.5, uv.y * float(bpH) - 0.5);
            ivec2 di = ivec2(floor(dp));
            vec2 df = fract(dp);
            int x0 = (di.x % bpW + bpW) % bpW;
            int x1 = (x0 + 1) % bpW;
            int y0 = clamp(di.y, 0, bpH - 1) + 2 * bpH;
            int y1 = clamp(di.y + 1, 0, bpH - 1) + 2 * bpH;
            vec4 d00 = texelFetch(texBlueprint, ivec2(x0, y0), 0);
            vec4 d10 = texelFetch(texBlueprint, ivec2(x1, y0), 0);
            vec4 d01 = texelFetch(texBlueprint, ivec2(x0, y1), 0);
            vec4 d11 = texelFetch(texBlueprint, ivec2(x1, y1), 0);
            vec4 pd = mix(mix(d00, d10, df.x), mix(d01, d11, df.x), df.y);
            if (pd.a > 0.002) {
                p = vec4(clamp(pd.r, 0.0, 1.0), clamp(pd.g, 0.0, 1.0), clamp(pd.b * 6.0, 0.0, 6.0), 0.12);
            }
        } else {
            if (tect.w > 0.30 && tect.z < 0.05 && crust.x > 1.0) p.x = clamp((tect.w - 0.25) * 1.15, 0.0, 1.0);
            if (tect.y > 0.25 && crust.w < 0.2 && tect.z > 0.08)   p.y = clamp(tect.y * 0.85, 0.0, 1.0);
            if (mant.x > 0.72 && crust.x > 10.0) {
                p.z = clamp((mant.x - 0.72) * 14.0, 0.0, 4.5);
                p.w = 0.18;
            }
        }
        imageStore(ioProvince, gid, p);
        return;
    }

    // 2. Brush mode for VolcanicArc(16), RiftZone(17), IgneousProvince(18)
    uint brushActive = floatBitsToUint(u.brush1.y);
    uint tool        = floatBitsToUint(u.brush1.x) & 0xFFu;
    if (u.timeInfo.x <= 0.00001 && brushActive != 0u && tool >= 16u && tool <= 18u) {
        vec2 bp = u.brush0.xy;
        float dist = sphereWrapDist(uv, bp);
        float r = max(0.005, u.brush0.z);
        if (dist < r) {
            float t = 1.0 - dist / r;
            float falloff = t * t * (3.0 - 2.0 * t);
            float str = u.brush0.w * falloff;
            float signDir = (u.extra.x > 0.5) ? -1.0 : 1.0;

            if (tool == 16u) {
                if (signDir > 0.0) {
                    prov.x = clamp(prov.x + str * 0.75, 0.0, 1.0);
                    prov.w = mix(prov.w, 0.05, str * 0.5);
                    tect.w = clamp(tect.w + str * 0.62, 0.0, 1.5);
                    mant.x = clamp(mant.x + str * 0.35, 0.0, 1.4);
                    float cone = coneFbm(uv, 28.0, u.gridInfo.w + 823u);
                    crust.w = clamp(crust.w + str * (0.25 + 0.55 * cone), -10.5, 9.0);
                    if (crust.x > 1.0) crust.x = clamp(crust.x + str * 1.4, 0.0, 72.0);
                } else {
                    prov.x = max(0.0, prov.x - str * 0.75);
                }
            } else if (tool == 17u) {
                if (signDir > 0.0) {
                    float rn = dist / r;
                    prov.y = clamp(prov.y + str * 0.78, 0.0, 1.0);
                    prov.w = mix(prov.w, 0.04, str * 0.5);
                    mant.x = clamp(mant.x + str * 0.42, 0.0, 1.4);
                    tect.w = clamp(tect.w + str * 0.48, 0.0, 1.4);
                    if (rn < 0.52) {
                        float graben = (1.0 - rn / 0.52) * str;
                        crust.x = max(0.0, crust.x - graben * 4.5);
                        crust.w = clamp(crust.w - graben * 0.72, -10.5, 9.0);
                    } else {
                        float shoulder = sin(((rn - 0.52) / 0.48) * PI) * str;
                        crust.w = clamp(crust.w + shoulder * 0.45, -10.5, 9.0);
                    }
                } else {
                    prov.y = max(0.0, prov.y - str * 0.75);
                }
            } else if (tool == 18u) {
                if (signDir > 0.0) {
                    prov.z = clamp(prov.z + str * 2.2, 0.0, 6.0);
                    prov.w = mix(prov.w, 0.01, str * 0.85);
                    crust.w = clamp(crust.w + str * 0.35, -10.5, 9.0);
                    if (crust.x > 1.0) crust.x = clamp(crust.x + str * 1.8, 0.0, 72.0);
                    else crust.y = clamp(crust.y + str * 1.2, 2.0, 12.0);
                    tect.w = clamp(tect.w + str * 0.65, 0.0, 1.5);
                    mant.x = clamp(mant.x + str * 0.45, 0.0, 1.5);
                } else {
                    prov.z = max(0.0, prov.z - str * 2.5);
                }
            }
        }
        imageStore(ioCrust, gid, crust);
        imageStore(ioTectonic, gid, tect);
        imageStore(ioMantle, gid, mant);
        imageStore(ioProvince, gid, prov);
        return;
    }

    // 3. Geological Stage 2B mode (dtGeo > 0)
    float dtGeo = u.timeInfo.x * u.climate1.y;
    if (dtGeo > 1e-6) {
        vec4 clim = texelFetch(texClimate, gid, 0);
        float precip = clim.y;
        float tempC  = clim.x;

        prov.w = clamp(prov.w + dtGeo * 0.06, 0.0, 1.0);

        // Volcanic arc sustains magma & builds island/cordillera arc crust
        if (tect.w > 0.48 && tect.y > 0.25) {
            prov.x = clamp(prov.x + dtGeo * 0.14, 0.0, 1.0);
            prov.w = min(prov.w, 0.20);
        }
        if (prov.x > 0.05) {
            tect.w = clamp(tect.w + prov.x * dtGeo * 0.35, 0.0, 1.45);
            if (prov.x > 0.35 && crust.w - u.climate0.w > -1.5) {
                crust.x = clamp(crust.x + prov.x * dtGeo * 0.45, 0.0, 72.0);
            }
            prov.x = max(0.0, prov.x - dtGeo * ((tect.y > 0.15) ? 0.015 : 0.06));
        }

        // Continental Rift Zone -> crust thinning -> proto-ocean basaltic birth
        if (prov.y > 0.06) {
            float rRate = prov.y * dtGeo;
            mant.x = clamp(mant.x + rRate * 0.28, 0.0, 1.4);
            tect.w = clamp(tect.w + rRate * 0.40, 0.0, 1.4);
            if (crust.x > 0.5) {
                crust.x = max(0.0, crust.x - rRate * 3.4);
                crust.w = clamp(crust.w - rRate * 0.58, -10.5, 9.0);
            }
            if (crust.x < 4.5 && (crust.w - u.climate0.w) < -0.15) {
                float birth = clamp(rRate * 1.6, 0.05, 0.45);
                crust.x = mix(crust.x, 0.0, birth);
                crust.y = clamp(mix(crust.y, 4.9 + prov.y * 0.7, birth), 3.6, 7.2);
                mant.z  = mix(mant.z, 0.02, birth);
                crust.w = mix(crust.w, -2.65, birth * 0.5);
            }
            prov.y = max(0.0, prov.y - dtGeo * 0.03);
        }

        // Large Igneous Province flood basalt trap: early thermal boost + silicate weathering decay
        if (prov.z > 0.01) {
            if (prov.w < 0.22) {
                tect.w = clamp(tect.w + (0.22 - prov.w) * prov.z * dtGeo * 0.35, 0.0, 1.45);
                mant.x = clamp(mant.x + (0.22 - prov.w) * dtGeo * 0.25, 0.0, 1.4);
            }
            float weath = max(0.15, u.climate1.x) * (0.35 + precip * 0.9) * exp(clamp((tempC - 10.0) * 0.03, -1.0, 1.0));
            prov.z = max(0.0, prov.z - dtGeo * 0.045 * weath);
        }
    }

    imageStore(ioCrust, gid, crust);
    imageStore(ioTectonic, gid, tect);
    imageStore(ioMantle, gid, mant);
    imageStore(ioProvince, gid, prov);
}
)GLSL";

// ==============================================================================
// 5. weather_climate.comp (GLSL 430 core)
//    Cross-polar wraparound, cos(lat) wind advection, cached normalBiome gradElev,
//    coupled LIP sulfur/ash cooling, SST coupling & cyclones
//    Samplers 0..4: texFlora, texHazard, texNormalBiome, texProvince, texOcean
//    Images 0..7:   inCrust, inTectonic, inAtmosphere, inClimate, inCloud, outAtmo, outClimate, outCloud
// ==============================================================================
inline constexpr const char* kWeatherComp = R"GLSL(#version 430 core
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(binding = 0) uniform sampler2D texFlora;
layout(binding = 1) uniform sampler2D texHazard;
layout(binding = 2) uniform sampler2D texNormalBiome;
layout(binding = 3) uniform sampler2D texProvince;
layout(binding = 4) uniform sampler2D texOcean;

layout(binding = 0, rgba32f) uniform readonly image2D inCrust;
layout(binding = 1, rgba16f) uniform readonly image2D inTectonic;
layout(binding = 2, rgba16f) uniform readonly image2D inAtmosphere;
layout(binding = 3, rgba16f) uniform readonly image2D inClimate;
layout(binding = 4, rgba8)   uniform readonly image2D inCloud;

layout(binding = 5, rgba16f) uniform writeonly image2D outAtmosphere;
layout(binding = 6, rgba16f) uniform writeonly image2D outClimate;
layout(binding = 7, rgba8)   uniform writeonly image2D outCloud;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra;
} u;

const float PI = 3.14159265359;

ivec2 wrapSphere(ivec2 p, int W, int H) {
    int x = p.x;
    int y = p.y;
    if (y < 0) { y = min(H - 1, -1 - y); x += W / 2; }
    else if (y >= H) { y = max(0, 2 * H - 1 - y); x += W / 2; }
    x %= W;
    if (x < 0) x += W;
    return ivec2(x, y);
}

vec2 wrapSphereUV(vec2 uv) {
    float u = uv.x;
    float v = uv.y;
    if (v < 0.0) { v = min(0.9999, -v); u += 0.5; }
    else if (v > 1.0) { v = max(0.0001, 2.0 - v); u += 0.5; }
    u = fract(u + 10.0);
    return vec2(u, v);
}

float hash31(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

float noise3(vec3 x) {
    vec3 i = floor(x);
    vec3 f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    float n000 = hash31(i + vec3(0, 0, 0));
    float n100 = hash31(i + vec3(1, 0, 0));
    float n010 = hash31(i + vec3(0, 1, 0));
    float n110 = hash31(i + vec3(1, 1, 0));
    float n001 = hash31(i + vec3(0, 0, 1));
    float n101 = hash31(i + vec3(1, 0, 1));
    float n011 = hash31(i + vec3(0, 1, 1));
    float n111 = hash31(i + vec3(1, 1, 1));
    return mix(mix(mix(n000, n100, f.x), mix(n010, n110, f.x), f.y),
               mix(mix(n001, n101, f.x), mix(n011, n111, f.x), f.y), f.z);
}

vec4 sampleAtmo(vec2 uv, int W, int H) {
    vec2 p = vec2(uv.x * float(W) - 0.5, uv.y * float(H) - 0.5);
    ivec2 i0 = ivec2(floor(p));
    vec2 f = fract(p);
    return mix(
        mix(imageLoad(inAtmosphere, wrapSphere(i0, W, H)), imageLoad(inAtmosphere, wrapSphere(i0 + ivec2(1, 0), W, H)), f.x),
        mix(imageLoad(inAtmosphere, wrapSphere(i0 + ivec2(0, 1), W, H)), imageLoad(inAtmosphere, wrapSphere(i0 + ivec2(1, 1), W, H)), f.x),
        f.y
    );
}

vec4 sampleCloud(vec2 uv, int W, int H) {
    vec2 p = vec2(uv.x * float(W) - 0.5, uv.y * float(H) - 0.5);
    ivec2 i0 = ivec2(floor(p));
    vec2 f = fract(p);
    return mix(
        mix(imageLoad(inCloud, wrapSphere(i0, W, H)), imageLoad(inCloud, wrapSphere(i0 + ivec2(1, 0), W, H)), f.x),
        mix(imageLoad(inCloud, wrapSphere(i0 + ivec2(0, 1), W, H)), imageLoad(inCloud, wrapSphere(i0 + ivec2(1, 1), W, H)), f.x),
        f.y
    );
}

void main() {
    ivec2 gid = ivec2(gl_GlobalInvocationID.xy);
    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    if (gid.x >= W || gid.y >= H) return;

    vec2 uv = (vec2(gid) + 0.5) / vec2(float(W), float(H));
    float dtW = u.timeInfo.y;
    float season = u.timeInfo.w;
    float tilt = u.climate0.x;
    float solar = u.climate0.y;
    float co2 = u.climate0.z;
    float seaLevel = u.climate0.w;
    bool fullWeather = (u.extra.w >= 1.5);

    vec4 crust = imageLoad(inCrust, gid);
    vec4 tect  = imageLoad(inTectonic, gid);
    vec4 atmoC = imageLoad(inAtmosphere, gid);
    vec4 climC = imageLoad(inClimate, gid);
    vec4 flora = texelFetch(texFlora, gid, 0);
    vec4 haz   = texelFetch(texHazard, gid, 0);
    vec4 nb    = texelFetch(texNormalBiome, gid, 0);
    vec4 prov  = texelFetch(texProvince, gid, 0);
    vec4 oc    = texelFetch(texOcean, gid, 0);

    float elev = crust.w - seaLevel;
    bool isOcean = (elev < 0.0);

    float signedLat = (uv.y - 0.5) * PI;
    float cosLat = max(0.22, cos(signedLat));
    float invCosLat = 1.0 / cosLat;
    float subsolarLat = sin(season) * tilt;
    float effLat = clamp(signedLat - subsolarLat, -PI * 0.5, PI * 0.5);
    float absLat = abs(signedLat);
    float coriolisSign = (signedLat >= 0.0) ? -1.0 : 1.0;

    vec2 wind = atmoC.xy;
    float advScale = dtW * 0.014;
    vec2 srcUV = wrapSphereUV(vec2(uv.x - wind.x * advScale * invCosLat, uv.y - wind.y * advScale));
    vec4 atmoAdv = sampleAtmo(srcUV, W, H);
    vec4 cloudAdv = vec4(0.0);
    if (fullWeather) {
        vec2 cloudUV = wrapSphereUV(vec2(uv.x - wind.x * advScale * 1.15 * invCosLat, uv.y - wind.y * advScale * 1.15));
        cloudAdv = sampleCloud(cloudUV, W, H);
    }

    float insolation = solar * max(0.05, cos(effLat));
    float co2Boost = 9.5 * log(max(0.15, co2));
    float iceAlbedo = climC.z * (isOcean ? 7.5 : 10.5);
    float freshLipSulfur = (prov.z > 0.4 && prov.w < 0.12) ? (prov.z * (0.12 - prov.w) * 1.6) : 0.0;
    float ashCool = flora.z * 4.5 + min(3.5, freshLipSulfur);
    float sstCoupling = isOcean ? (oc.z * 0.85) : (oc.z * 0.25);
    float thermalInertia = isOcean ? 0.55 : 1.0;
    float hadeanHeat = (climC.x > 58.0) ? 0.0 : max(0.0, (tect.w - 0.55) * 18.0);
    float targetTemp = clamp((insolation * 54.0 - 20.0) + co2Boost - iceAlbedo - max(0.0, elev) * 6.4 + tect.w * 4.2 + hadeanHeat - ashCool + sstCoupling, -65.0, 320.0);
    float coolRate = (climC.x > 58.0) ? clamp(dtW * 0.92 + u.timeInfo.x * 1.85, 0.05, 0.72) : clamp(dtW * 0.55 * thermalInertia, 0.0, 0.6);
    float surfTemp = mix(climC.x, targetTemp, coolRate);

    float pL = imageLoad(inAtmosphere, wrapSphere(gid + ivec2(-2, 0), W, H)).z;
    float pR = imageLoad(inAtmosphere, wrapSphere(gid + ivec2(2, 0), W, H)).z;
    float pD = imageLoad(inAtmosphere, wrapSphere(gid + ivec2(0, -2), W, H)).z;
    float pU = imageLoad(inAtmosphere, wrapSphere(gid + ivec2(0, 2), W, H)).z;
    vec2 gradP = vec2(pR - pL, pU - pD);

    float latC = signedLat - subsolarLat * 0.65;
    float absLatC = abs(latC);
    float itczTrough = exp(-pow(absLatC / 0.22, 2.0));
    float subtropHigh = exp(-pow((absLatC - 0.50) / 0.17, 2.0));
    float polarFront = exp(-pow((absLatC - 1.05) / 0.19, 2.0));
    float rossbyEnv = exp(-pow((absLatC - 0.80) / 0.30, 2.0));
    float lon = uv.x * 6.28318530718;
    float rossbyPhase = u.climate1.z * 0.22 + u.timeInfo.z * 0.08;
    float rossbyWave = fullWeather
        ? (sin(lon * 5.0 - rossbyPhase + 0.50 * sin(latC * 3.0)) * 0.65 + cos(lon * 3.0 + rossbyPhase * 0.6 + latC * 2.0) * 0.35)
        : 0.0;
    float rossbyMerid = fullWeather
        ? (cos(lon * 5.0 - rossbyPhase + 0.50 * sin(latC * 3.0)) * rossbyEnv * 0.26)
        : 0.0;

    float beltPressure = 0.50 - 0.12 * itczTrough + 0.16 * subtropHigh - 0.14 * polarFront - rossbyWave * rossbyEnv * 0.13;
    float thermalP = -(surfTemp - 10.0) * 0.0028 * (isOcean ? 0.45 : 1.0);
    float pressure = mix(atmoAdv.z, clamp(beltPressure + thermalP - haz.z * 0.28, 0.06, 0.9), clamp(dtW * 0.35, 0.0, 0.5));

    float hadleyW = exp(-pow(absLatC / 0.36, 2.2));
    float ferrelW = exp(-pow((absLatC - 0.80) / 0.30, 2.0));
    float polarW  = exp(-pow((absLatC - 1.28) / 0.28, 2.0));
    float targetWindU = -0.68 * hadleyW + 0.82 * ferrelW - 0.52 * polarW;
    float targetWindV = -sin((signedLat - subsolarLat * 0.5) * 6.0) * 0.22 + rossbyMerid;
    vec2 geostrophic = vec2(-gradP.y, gradP.x) * coriolisSign * 2.2 - gradP * 0.9;
    vec2 newWind = mix(atmoAdv.xy, vec2(targetWindU, targetWindV) + geostrophic, clamp(dtW * 0.42, 0.0, 0.6));
    newWind = clamp(newWind * (1.0 - smoothstep(0.5, 6.0, elev) * 0.32), vec2(-1.35), vec2(1.35));

    if (haz.z > 0.15) {
        float hL = texelFetch(texHazard, wrapSphere(gid + ivec2(-1, 0), W, H), 0).z;
        float hR = texelFetch(texHazard, wrapSphere(gid + ivec2(1, 0), W, H), 0).z;
        float hD = texelFetch(texHazard, wrapSphere(gid + ivec2(0, -1), W, H), 0).z;
        float hU = texelFetch(texHazard, wrapSphere(gid + ivec2(0, 1), W, H), 0).z;
        vec2 curl = vec2((hU - hD), -(hR - hL)) * coriolisSign * 3.2;
        newWind = clamp(newWind + curl * haz.z, vec2(-1.45), vec2(1.45));
    }

    vec4 nbRaw = texelFetch(texNormalBiome, gid, 0);
    vec3 nbN = vec3(nbRaw.x * 2.0 - 1.0, nbRaw.y * 2.0 - 1.0, nbRaw.z);
    float invGradScale = 1.0 / (1.15 * max(0.15, nbN.z));
    vec2 gradElev = vec2(-nbN.x * invGradScale, -nbN.y * invGradScale);
    float orographicLift = max(0.0, dot(newWind, gradElev)) * 2.2;
    float rainShadow = max(0.0, -dot(newWind, gradElev)) * 1.1;

    float evap = 0.0;
    if (isOcean && climC.z < 0.7) evap = (0.14 + 0.55 * smoothstep(-5.0, 32.0, surfTemp + oc.z * 0.35)) * dtW * 0.35;
    else if (!isOcean && climC.w > 0.05) evap = min(0.15, climC.w * 0.12) * dtW * 0.25;

    float convLift = max(0.0, 0.52 - pressure) * 1.8 + itczTrough * 0.24 + polarFront * 0.14 + haz.z * 0.85;
    float monsoonLift = (elev > 0.0 && absLat < 0.58 && surfTemp > 22.0) ? 0.16 : 0.0;
    float moisture = atmoAdv.w + evap + haz.z * dtW * 0.18;
    float precipRate = 0.0;
    if (surfTemp > 100.0) {
        moisture = clamp(moisture + dtW * 0.06, 0.85, 1.35);
    } else {
        float deluge = smoothstep(100.0, 62.0, surfTemp) * smoothstep(26.0, 52.0, surfTemp) * 0.55;
        precipRate = clamp(moisture * (0.28 + convLift + monsoonLift + orographicLift - rainShadow * 0.58) + deluge, 0.0, 1.0);
        moisture = clamp(moisture - precipRate * dtW * 0.28, 0.02, 1.4);
    }
    float precip = mix(climC.y, precipRate, clamp(dtW * 0.45, 0.0, 0.6));

    vec4 newCloud = vec4(0.0);
    if (fullWeather && surfTemp < 98.0) {
        float stormCore = clamp(haz.z * 0.92 + max(0.0, precip - 0.70) * 1.65, 0.0, 1.0);
        vec3 sp = vec3(cos(signedLat) * cos(lon), sin(signedLat), cos(signedLat) * sin(lon));
        vec3 drift = vec3(newWind.x * 0.16 + u.climate1.z * 0.025, 0.0, newWind.y * 0.16 - u.climate1.z * 0.015);
        float cLow = noise3(sp * 8.5 + drift);
        float cFine = noise3(sp * 21.0 + drift * 1.4);
        float mAvail = smoothstep(0.16, 0.62, moisture);
        float cumPot = (cLow * 0.70 + cFine * 0.30) + convLift * 0.15 + max(0.0, orographicLift) * 0.18 - subtropHigh * 0.18;
        float tradeCum = smoothstep(0.54, 0.82, cumPot) * mAvail * smoothstep(2.0, 18.0, surfTemp);

        float frontNoise = noise3(sp * 4.8 + vec3(rossbyPhase * 0.12, 0.0, -rossbyPhase * 0.09) + drift * 0.6);
        float frontLift = clamp(rossbyEnv * max(0.0, -rossbyWave) * 0.95 + polarFront * 0.55 + smoothstep(0.49, 0.33, pressure) * 0.75 + haz.z * 0.95, 0.0, 1.25);
        float midCyclone = smoothstep(0.48, 0.82, frontNoise * 0.56 + frontLift * 0.50) * smoothstep(0.16, 0.52, moisture);

        float cirrusN = noise3(sp * vec3(4.2, 10.5, 4.2) + drift * 1.8);
        float jetZone = exp(-pow((absLatC - 0.55) / 0.24, 2.0)) * 0.58 + itczTrough * 0.52 + stormCore * 0.45;
        float cirrusAnvil = smoothstep(0.54, 0.85, cirrusN * 0.66 + jetZone * 0.38) * smoothstep(0.12, 0.45, moisture);

        vec4 tgtCloud = vec4(tradeCum, midCyclone, cirrusAnvil, stormCore);
        newCloud = mix(cloudAdv, tgtCloud, clamp(dtW * 0.48, 0.0, 0.62));
    }

    imageStore(outAtmosphere, gid, vec4(newWind.x, newWind.y, pressure, moisture));
    imageStore(outClimate, gid, vec4(surfTemp, precip, climC.z, climC.w));
    if (fullWeather) {
        imageStore(outCloud, gid, clamp(newCloud, 0.0, 1.0));
    }
}
)GLSL";

// ==============================================================================
// 6. erosion_hydro.comp (GLSL 430 core)
// ==============================================================================
inline constexpr const char* kErosionComp = R"GLSL(#version 430 core
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(binding = 0, rgba32f) uniform readonly image2D inCrust;
layout(binding = 1, rgba16f) uniform readonly image2D inClimate;

layout(binding = 2, rgba32f) uniform writeonly image2D outCrust;
layout(binding = 3, rgba16f) uniform writeonly image2D outClimate;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra;
} u;

ivec2 wrapSphere(ivec2 p, int W, int H) {
    int x = p.x;
    int y = p.y;
    if (y < 0) { y = min(H - 1, -1 - y); x += W / 2; }
    else if (y >= H) { y = max(0, 2 * H - 1 - y); x += W / 2; }
    x %= W;
    if (x < 0) x += W;
    return ivec2(x, y);
}

void main() {
    ivec2 gid = ivec2(gl_GlobalInvocationID.xy);
    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    if (gid.x >= W || gid.y >= H) return;

    vec4 crust = imageLoad(inCrust, gid);
    vec4 clim  = imageLoad(inClimate, gid);
    float dtGeo = u.timeInfo.x;
    float dtW = u.timeInfo.y;
    float seaLevel = u.climate0.w;
    float erosionRate = u.climate1.x;

    float elev = crust.w - seaLevel;
    float eL = imageLoad(inCrust, wrapSphere(gid + ivec2(-1, 0), W, H)).w;
    float eR = imageLoad(inCrust, wrapSphere(gid + ivec2(1, 0), W, H)).w;
    float eD = imageLoad(inCrust, wrapSphere(gid + ivec2(0, -1), W, H)).w;
    float eU = imageLoad(inCrust, wrapSphere(gid + ivec2(0, 1), W, H)).w;
    float avgN = 0.25 * (eL + eR + eD + eU);
    float maxHigher = max(max(eL, eR), max(eD, eU)) - crust.w;
    float slope = max(0.0, length(vec2(eR - eL, eU - eD)) * 0.5);

    float inflow = 0.0;
    if (elev > 0.0) {
        if (eL > crust.w + 0.005) inflow += imageLoad(inClimate, wrapSphere(gid + ivec2(-1, 0), W, H)).w * 0.35;
        if (eR > crust.w + 0.005) inflow += imageLoad(inClimate, wrapSphere(gid + ivec2(1, 0), W, H)).w * 0.35;
        if (eD > crust.w + 0.005) inflow += imageLoad(inClimate, wrapSphere(gid + ivec2(0, -1), W, H)).w * 0.35;
        if (eU > crust.w + 0.005) inflow += imageLoad(inClimate, wrapSphere(gid + ivec2(0, 1), W, H)).w * 0.35;
    }

    float targetRiver = (elev > 0.0) ? clamp(clim.y * 0.28 + inflow * 0.88, 0.0, 1.5) : 0.0;
    float river = mix(clim.w, targetRiver, clamp(dtW * 0.22 + dtGeo * 0.8, 0.0, 0.5));

    float temp = clim.x, precip = clim.y, ice = clim.z;
    if (temp > 55.0) ice = 0.0;
    else if (temp < 0.0) ice = clamp(ice + smoothstep(0.0, -12.0, temp) * (0.25 + 0.75 * precip) * (dtW * 0.08 + dtGeo * 0.45), 0.0, 1.0);
    else ice = clamp(ice - smoothstep(0.0, 12.0, temp) * (dtW * 0.12 + dtGeo * 0.65), 0.0, 1.0);
    if (elev < 0.0 && temp > -1.8) ice = max(0.0, ice - (dtW * 0.2 + dtGeo * 0.8));

    if (dtGeo > 1e-6 && erosionRate > 0.001 && temp < 110.0) {
        float stepE = min(0.18, dtGeo * erosionRate * 0.35);
        if (elev > 0.0) {
            float sedFrac = clamp(crust.z / max(0.35, crust.z + crust.x * 0.15), 0.0, 1.0);
            float erodibility = mix(0.48, 1.62, sedFrac);
            if (crust.x >= 12.0 && crust.x <= 30.0 && crust.z < 0.6) {
                erodibility *= 0.62;
            }
            float hydroCut = slope * (0.28 + precip * 0.65 + river * 0.80) * erodibility;
            float glacialCut = (ice > 0.28) ? (ice * (0.20 + slope * 0.82)) : 0.0;
            float lowCut = (seaLevel < -0.05 && crust.x >= 4.0 && crust.x <= 22.0 && river > 0.20)
                         ? (river * abs(seaLevel) * 0.55) : 0.0;
            float cut = (hydroCut + glacialCut + lowCut) * stepE;

            float sedCut = min(crust.z, cut * 0.80);
            crust.z = max(0.0, crust.z - sedCut);
            crust.x = max(0.0, crust.x - (cut - sedCut) * 0.58);
            float isoGlacial = (ice > 0.35) ? (ice * 0.08 * stepE) : (-0.03 * stepE);
            crust.w = clamp(crust.w - cut * 0.42 - isoGlacial, -10.5, 9.2);

            if (crust.w < avgN - 0.015 || (elev < 0.65 && slope < 0.30 && river > 0.22)) {
                float basinDiff = max(0.0, avgN - crust.w);
                float alluvial = (elev < 0.65 && slope < 0.30 && river > 0.22) ? (river * 0.18) : 0.0;
                float dep = (basinDiff * 0.60 + alluvial) * stepE;
                crust.z = clamp(crust.z + dep, 0.0, 9.0);
                crust.w = clamp(crust.w + dep * 0.42, -10.5, 9.2);
            }
            if (ice > 0.10 && ice < 0.52 && temp > -3.5 && maxHigher > 0.04) {
                float moraine = clamp(maxHigher * 0.35, 0.0, 0.4) * stepE * 0.45;
                crust.z = clamp(crust.z + moraine, 0.0, 9.0);
                crust.w = clamp(crust.w + moraine * 0.35, -10.5, 9.2);
            }
        } else if (maxHigher > 0.05 && elev > -3.5) {
            float dep = clamp(maxHigher * 0.25, 0.0, 0.5) * stepE * 0.45;
            crust.z = clamp(crust.z + dep, 0.0, 9.0);
            crust.w = min(crust.w + dep * 0.25, seaLevel + 0.05);
        }

        if (abs(elev) < 0.35 && river > 0.28) {
            float deltaDep = (river - 0.22) * stepE * 0.65;
            crust.z = clamp(crust.z + deltaDep, 0.0, 9.0);
            crust.x = clamp(crust.x + deltaDep * 0.35, 0.0, 72.0);
            crust.w = min(crust.w + deltaDep * 0.30, seaLevel + 0.14);
        }
    }

    imageStore(outCrust, gid, crust);
    imageStore(outClimate, gid, vec4(temp, precip, ice, river));
}
)GLSL";

// ==============================================================================
// 6B. bio_hazard.comp (GLSL 430 core)
//     Dynamic greenery (R=biomass, G=health, B=ash, A=scar) &
//     disaster propagation (R=seismic, G=tsunami, B=cyclone, A=eruption).
//     Samplers 0..3: texCrust, texTectonic, texAtmo, texClimate
//     Images 0..3:   inFlora, inHazard, outFlora, outHazard (only 4 image units!)
// ==============================================================================
inline constexpr const char* kBioHazardComp = R"GLSL(#version 430 core
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(binding = 0) uniform sampler2D texCrust;
layout(binding = 1) uniform sampler2D texTectonic;
layout(binding = 2) uniform sampler2D texAtmo;
layout(binding = 3) uniform sampler2D texClimate;
layout(binding = 4) uniform sampler2D texProvince;

layout(binding = 0, rgba16f) uniform readonly image2D inFlora;
layout(binding = 1, rgba16f) uniform readonly image2D inHazard;
layout(binding = 2, rgba16f) uniform writeonly image2D outFlora;
layout(binding = 3, rgba16f) uniform writeonly image2D outHazard;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra; // y = autoDisasters, z = disasterSeed
} u;

const float PI = 3.14159265359;

ivec2 wrapSphere(ivec2 p, int W, int H) {
    int x = p.x;
    int y = p.y;
    if (y < 0) { y = min(H - 1, -1 - y); x += W / 2; }
    else if (y >= H) { y = max(0, 2 * H - 1 - y); x += W / 2; }
    x %= W;
    if (x < 0) x += W;
    return ivec2(x, y);
}

vec2 wrapSphereUV(vec2 uv) {
    float u = uv.x;
    float v = uv.y;
    if (v < 0.0) { v = min(0.9999, -v); u += 0.5; }
    else if (v > 1.0) { v = max(0.0001, 2.0 - v); u += 0.5; }
    u = fract(u + 10.0);
    return vec2(u, v);
}

vec4 sampleFlora(vec2 uv, int W, int H) {
    vec2 p = vec2(uv.x * float(W) - 0.5, uv.y * float(H) - 0.5);
    ivec2 i0 = ivec2(floor(p));
    vec2 f = fract(p);
    return mix(
        mix(imageLoad(inFlora, wrapSphere(i0, W, H)), imageLoad(inFlora, wrapSphere(i0 + ivec2(1, 0), W, H)), f.x),
        mix(imageLoad(inFlora, wrapSphere(i0 + ivec2(0, 1), W, H)), imageLoad(inFlora, wrapSphere(i0 + ivec2(1, 1), W, H)), f.x),
        f.y
    );
}

vec4 sampleHazard(vec2 uv, int W, int H) {
    vec2 p = vec2(uv.x * float(W) - 0.5, uv.y * float(H) - 0.5);
    ivec2 i0 = ivec2(floor(p));
    vec2 f = fract(p);
    return mix(
        mix(imageLoad(inHazard, wrapSphere(i0, W, H)), imageLoad(inHazard, wrapSphere(i0 + ivec2(1, 0), W, H)), f.x),
        mix(imageLoad(inHazard, wrapSphere(i0 + ivec2(0, 1), W, H)), imageLoad(inHazard, wrapSphere(i0 + ivec2(1, 1), W, H)), f.x),
        f.y
    );
}

float hashU(uint x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return float(x & 0x00FFFFFFu) / float(0x01000000u);
}

void main() {
    ivec2 gid = ivec2(gl_GlobalInvocationID.xy);
    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    if (gid.x >= W || gid.y >= H) return;

    vec2 uv = (vec2(gid) + 0.5) / vec2(float(W), float(H));
    float dtW = u.timeInfo.y;
    float seaLevel = u.climate0.w;
    float co2 = u.climate0.z;
    float sLat = (uv.y - 0.5) * PI;
    float absLat = abs(sLat);
    float invCosLat = 1.0 / max(0.22, cos(sLat));

    vec4 crust = texelFetch(texCrust, gid, 0);
    vec4 tect  = texelFetch(texTectonic, gid, 0);
    vec4 atmo  = texelFetch(texAtmo, gid, 0);
    vec4 clim  = texelFetch(texClimate, gid, 0);
    vec4 fC = imageLoad(inFlora, gid);
    vec4 hC = imageLoad(inHazard, gid);

    float elev = crust.w - seaLevel;
    bool isOcean = (elev < 0.0);

    float adv = dtW * 0.014;
    vec2 srcUV = wrapSphereUV(vec2(uv.x - atmo.x * adv * invCosLat, uv.y - atmo.y * adv));
    vec4 fAdv = sampleFlora(srcUV, W, H);
    vec4 hAdv = sampleHazard(srcUV, W, H);

    vec4 hL = imageLoad(inHazard, wrapSphere(gid + ivec2(-1, 0), W, H));
    vec4 hR = imageLoad(inHazard, wrapSphere(gid + ivec2(1, 0), W, H));
    vec4 hD = imageLoad(inHazard, wrapSphere(gid + ivec2(0, -1), W, H));
    vec4 hU = imageLoad(inHazard, wrapSphere(gid + ivec2(0, 1), W, H));

    // Seismic wave ring propagation & decay
    float seisAvg = 0.25 * (hL.x + hR.x + hD.x + hU.x);
    float nextSeis = max(hC.x * exp(-dtW * 1.15), seisAvg * exp(-dtW * 0.55));

    // Shallow-water tsunami & storm surge
    float nextWave = 0.0;
    if (elev < 0.35) {
        float depth = clamp(-elev / 6.0, 0.08, 1.0);
        float waveAvg = 0.25 * (hL.y + hR.y + hD.y + hU.y);
        float shoal = (elev > -1.2 && elev < 0.25) ? 1.18 : 1.0;
        nextWave = mix(hC.y, waveAvg * shoal, clamp(0.32 + depth * 0.38, 0.2, 0.72));
        nextWave *= exp(-dtW * (elev < 0.0 ? 0.22 : 1.10));
        if (hC.z > 0.25 && elev > -1.6 && elev < 0.25) {
            nextWave += hC.z * dtW * 0.45;
        }
        nextWave = clamp(nextWave, -1.0, 1.5);
    }

    // Cyclone vortex advection, warm-ocean fueling, land/cold decay
    float cycDiff = 0.25 * (hL.z + hR.z + hD.z + hU.z);
    float nextCyc = mix(hAdv.z, cycDiff, 0.14);
    if (isOcean && clim.x > 22.0 && absLat > 0.09 && absLat < 0.62) {
        nextCyc *= (1.0 + dtW * 0.08 * smoothstep(22.0, 30.0, clim.x));
    } else {
        nextCyc *= exp(-dtW * (isOcean ? 0.25 : 0.72));
    }
    nextCyc = clamp(nextCyc, 0.0, 1.25);

    // Volcanic eruption column decay
    float nextErupt = hC.w * exp(-dtW * 0.45);

    // Autonomous natural disasters gated by physical state (biased by arcs & rifts)
    if (u.extra.y > 0.5 && dtW > 1e-4) {
        vec4 prov = texelFetch(texProvince, gid, 0);
        uint frameIdx = floatBitsToUint(u.climate1.w);
        uint cellHash = uint(gid.x) * 747796405u + uint(gid.y) * 2891336453u + frameIdx * 1013904223u + u.gridInfo.w;
        float r = hashU(cellHash);
        if ((tect.w > 0.65 || prov.x > 0.48) && r > 0.99992) {
            nextErupt = max(nextErupt, 0.92);
            nextSeis = max(nextSeis, 0.48);
        } else if ((tect.y > 0.85 || prov.y > 0.48) && r > 0.99990) {
            nextSeis = max(nextSeis, 1.05);
            if (elev < -0.15) nextWave = max(nextWave, 0.88);
        } else if (isOcean && clim.x > 26.5 && absLat > 0.12 && absLat < 0.52 && atmo.z < 0.42 && r > 0.99996) {
            nextCyc = max(nextCyc, 0.86);
        }
    }

    // Dynamic greenery, ash fallout & burn scar
    float co2Fert = clamp(0.85 + 0.22 * log(max(0.25, co2)), 0.55, 1.35);
    float nextAsh = clamp(fAdv.z * exp(-dtW * (0.14 + clim.y * 0.55)) + nextErupt * dtW * 0.85, 0.0, 1.0);
    float nextScar = clamp(fC.w * exp(-dtW * 0.10) + ((nextErupt > 0.25) ? dtW * 0.35 : 0.0) + ((nextSeis > 0.55) ? dtW * 0.08 : 0.0), 0.0, 1.0);
    float nextBio = 0.0;
    float nextHealth = 0.0;
    if (!isOcean) {
        float tempFit = smoothstep(-4.0, 10.0, clim.x) * (1.0 - smoothstep(38.0, 52.0, clim.x));
        float moistFit = smoothstep(0.08, 0.65, clim.y + clim.w * 0.25);
        float elevFit = 1.0 - smoothstep(2.2, 4.2, elev);
        float targetBio = clamp(tempFit * moistFit * elevFit * co2Fert * (1.0 - clim.z) * (1.0 - clamp(tect.w, 0.0, 0.9)), 0.0, 1.0);
        targetBio *= (1.0 - nextAsh * 0.68) * (1.0 - nextScar * 0.55);
        float gRate = clamp(dtW * 0.24, 0.0, 0.35);
        nextBio = mix(fC.x, targetBio, gRate);
        nextHealth = mix(fC.y, clamp(moistFit * 0.82 + tempFit * 0.18 - nextAsh * 0.4, 0.0, 1.0), gRate * 1.4);
    }

    imageStore(outFlora, gid, vec4(nextBio, nextHealth, nextAsh, nextScar));
    imageStore(outHazard, gid, vec4(nextSeis, nextWave, nextCyc, nextErupt));
}
)GLSL";

// ==============================================================================
// 6C. hydro_river.comp (GLSL 430 core)
//     Dedicated river accumulation (R), precip rate (G), wetness (B), snowPhase (A)
//     Samplers 0..4: texCrust, texAtmo, texClimate, texHazard, texNormalBiome
//     Images 0..1:   inHydro, outHydro (only 2 image units!)
// ==============================================================================
inline constexpr const char* kHydroComp = R"GLSL(#version 430 core
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(binding = 0) uniform sampler2D texCrust;
layout(binding = 1) uniform sampler2D texAtmo;
layout(binding = 2) uniform sampler2D texClimate;
layout(binding = 3) uniform sampler2D texHazard;
layout(binding = 4) uniform sampler2D texNormalBiome;

layout(binding = 0, rgba16f) uniform readonly image2D inHydro;
layout(binding = 1, rgba16f) uniform writeonly image2D outHydro;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra;
} u;

const float PI = 3.14159265359;

ivec2 wrapSphere(ivec2 p, int W, int H) {
    int x = p.x;
    int y = p.y;
    if (y < 0) { y = min(H - 1, -1 - y); x += W / 2; }
    else if (y >= H) { y = max(0, 2 * H - 1 - y); x += W / 2; }
    x %= W;
    if (x < 0) x += W;
    return ivec2(x, y);
}

void main() {
    ivec2 gid = ivec2(gl_GlobalInvocationID.xy);
    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    if (gid.x >= W || gid.y >= H) return;

    float dtW = u.timeInfo.y;
    float seaLevel = u.climate0.w;
    vec4 crust = texelFetch(texCrust, gid, 0);
    vec4 atmo  = texelFetch(texAtmo, gid, 0);
    vec4 clim  = texelFetch(texClimate, gid, 0);
    vec4 haz   = texelFetch(texHazard, gid, 0);
    float elev = crust.w - seaLevel;
    float snowPhase = smoothstep(2.5, -2.5, clim.x);

    // Seed mode on planet genesis / regenerate (dtW <= 0)
    if (dtW <= 0.00001) {
        if (elev <= 0.0) {
            imageStore(outHydro, gid, vec4(0.0, clamp(clim.y, 0.0, 1.0), 0.0, 0.0));
        } else {
            float flow = clamp(clim.w + clim.y * 0.16, 0.0, 1.5);
            float wet = clamp(clim.y * 0.72 + flow * 0.35, 0.0, 1.0);
            imageStore(outHydro, gid, vec4(flow, clamp(clim.y, 0.0, 1.0), wet, 0.0));
        }
        return;
    }

    vec2 uv = (vec2(gid) + 0.5) / vec2(float(W), float(H));
    float sLat = (uv.y - 0.5) * PI;
    float absLat = abs(sLat);
    vec4 nbRaw = texelFetch(texNormalBiome, gid, 0);
    vec3 nbN = vec3(nbRaw.x * 2.0 - 1.0, nbRaw.y * 2.0 - 1.0, nbRaw.z);
    float invGradScale = 1.0 / (1.15 * max(0.15, nbN.z));
    vec2 gradE = vec2(-nbN.x * invGradScale, -nbN.y * invGradScale);
    float oro = max(0.0, dot(atmo.xy, gradE)) * 2.2;
    float rSh = max(0.0, -dot(atmo.xy, gradE)) * 1.1;
    float itcz = exp(-pow(sLat * 5.0, 2.0)) * 0.22;
    float monsoon = (elev > 0.0 && absLat < 0.58 && clim.x > 22.0) ? 0.16 : 0.0;
    float pRate = clamp(atmo.w * (0.28 + max(0.0, 0.52 - atmo.z) * 1.8 + itcz + monsoon + haz.z * 0.85 + oro - rSh * 0.58), 0.0, 1.0);

    vec4 prevH = imageLoad(inHydro, gid);
    float inflow = 0.0;
    if (elev > 0.0) {
        const ivec2 nOff[8] = ivec2[8](
            ivec2(-1, 0), ivec2(1, 0), ivec2(0, -1), ivec2(0, 1),
            ivec2(-1, -1), ivec2(1, -1), ivec2(-1, 1), ivec2(1, 1)
        );
        const float nW[8] = float[8](0.42, 0.42, 0.42, 0.42, 0.28, 0.28, 0.28, 0.28);
        for (int k = 0; k < 8; ++k) {
            ivec2 nc = wrapSphere(gid + nOff[k], W, H);
            float nElev = texelFetch(texCrust, nc, 0).w;
            if (nElev > crust.w + 0.002) {
                float nFlow = imageLoad(inHydro, nc).x;
                float slopeW = clamp((nElev - crust.w) * 1.6 + 0.35, 0.35, 1.35);
                inflow += nFlow * nW[k] * slopeW;
            }
        }
    }

    float meltwater = clim.z * smoothstep(-3.0, 8.0, clim.x) * 0.45;
    float baseSeed = max(clim.y * 0.30 * (1.0 - snowPhase * 0.45) + meltwater, clim.w * 0.28);
    float slopeMag = length(gradE);
    float meanderWave = 1.0;
    if (elev > 0.0 && elev < 0.75 && slopeMag < 0.35) {
        meanderWave = 1.0 + 0.28 * smoothstep(0.35, 0.04, slopeMag) * sin((uv.x * 96.0 + uv.y * 48.0) * PI);
    }
    float deltaBoost = (elev > 0.0 && elev < 0.22 && inflow > 0.25) ? 1.12 : 1.0;
    float runoff = (elev > 0.0) ? clamp((baseSeed + inflow * 0.86 * deltaBoost) * meanderWave, 0.0, 1.5) : 0.0;
    float river = mix(prevH.x, runoff, clamp(dtW * 0.22, 0.0, 0.5));

    float lakeDepth = prevH.w;
    bool onContinent = (elev > 0.0 || crust.x >= 12.0);
    if (onContinent) {
        float minNb = 1e9;
        const ivec2 lOff[4] = ivec2[4](ivec2(-1, 0), ivec2(1, 0), ivec2(0, -1), ivec2(0, 1));
        for (int k = 0; k < 4; ++k) {
            ivec2 nc = wrapSphere(gid + lOff[k], W, H);
            float nSurf = texelFetch(texCrust, nc, 0).w + imageLoad(inHydro, nc).w;
            minNb = min(minNb, nSurf);
        }
        float evap = 0.015 + 0.065 * smoothstep(0.0, 35.0, clim.x);
        float supply = (pRate * 0.09 + river * 0.14 + meltwater * 0.12);
        if (minNb > crust.w + 0.015) {
            float maxCap = clamp((minNb - crust.w) + 0.05, 0.0, 3.2);
            float nextL = lakeDepth + (supply - evap) * clamp(dtW * 1.8, 0.02, 0.45);
            if (nextL > maxCap) {
                river = clamp(river + (nextL - maxCap) * 1.8, 0.0, 1.5);
                nextL = maxCap;
            }
            lakeDepth = clamp(nextL, 0.0, 3.2);
        } else {
            lakeDepth = max(0.0, lakeDepth - max(0.01, evap) * clamp(dtW * 1.4, 0.02, 0.35));
        }
    } else {
        lakeDepth = 0.0;
    }

    float deltaWet = (elev > 0.0 && elev < 0.24 && river > 0.24) ? 0.22 : 0.0;
    float wetTarget = onContinent ? clamp(pRate * 0.62 + river * 0.55 + ((elev > 0.0 && elev < 0.28) ? 0.14 : 0.0) + deltaWet + ((lakeDepth > 0.04) ? 0.38 : 0.0), 0.0, 1.0) : 0.0;
    float wetness = mix(prevH.z, wetTarget, clamp(dtW * 0.28, 0.0, 0.5));

    imageStore(outHydro, gid, vec4(river, pRate, wetness, lakeDepth));
}
)GLSL";

// ==============================================================================
// 6D. ocean_currents.comp (GLSL 430 core)
//     Surface ocean gyres (R=currU, G=currV), thermal SST anomaly (B), upwelling (A)
//     Samplers 0..2: texCrust, texAtmo, texNormalBiome
//     Images 0..1:   inOcean, outOcean
// ==============================================================================
inline constexpr const char* kOceanComp = R"GLSL(#version 430 core
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(binding = 0) uniform sampler2D texCrust;
layout(binding = 1) uniform sampler2D texAtmo;
layout(binding = 2) uniform sampler2D texNormalBiome;

layout(binding = 0, rgba16f) uniform readonly  image2D inOcean;
layout(binding = 1, rgba16f) uniform writeonly image2D outOcean;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra;
} u;

const float PI = 3.14159265359;

ivec2 wrapSphere(ivec2 p, int W, int H) {
    int x = p.x;
    int y = p.y;
    if (y < 0) { y = min(H - 1, -1 - y); x += W / 2; }
    else if (y >= H) { y = max(0, 2 * H - 1 - y); x += W / 2; }
    x %= W;
    if (x < 0) x += W;
    return ivec2(x, y);
}

vec2 wrapSphereUV(vec2 uv) {
    float u = uv.x;
    float v = uv.y;
    if (v < 0.0) { v = min(0.9999, -v); u += 0.5; }
    else if (v > 1.0) { v = max(0.0001, 2.0 - v); u += 0.5; }
    u = fract(u + 10.0);
    return vec2(u, v);
}

vec4 sampleOcean(vec2 uv, int W, int H) {
    vec2 p = vec2(uv.x * float(W) - 0.5, uv.y * float(H) - 0.5);
    ivec2 i0 = ivec2(floor(p));
    vec2 f = fract(p);
    return mix(
        mix(imageLoad(inOcean, wrapSphere(i0, W, H)), imageLoad(inOcean, wrapSphere(i0 + ivec2(1, 0), W, H)), f.x),
        mix(imageLoad(inOcean, wrapSphere(i0 + ivec2(0, 1), W, H)), imageLoad(inOcean, wrapSphere(i0 + ivec2(1, 1), W, H)), f.x),
        f.y
    );
}

void main() {
    ivec2 gid = ivec2(gl_GlobalInvocationID.xy);
    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    if (gid.x >= W || gid.y >= H) return;

    vec2 uv = (vec2(gid) + 0.5) / vec2(float(W), float(H));
    float dtW = u.timeInfo.y;
    float elev = texelFetch(texCrust, gid, 0).w - u.climate0.w;
    vec4 atmo = texelFetch(texAtmo, gid, 0);

    float sLat = (uv.y - 0.5) * PI;
    float absLat = abs(sLat);
    float cosLat = max(0.22, cos(sLat));
    float corSign = (sLat >= 0.0) ? -1.0 : 1.0;

    if (elev >= 0.0) {
        imageStore(outOcean, gid, vec4(0.0));
        return;
    }

    // Seed mode on genesis / reset
    if (dtW <= 0.00001) {
        float gyreZonal = -cos(absLat * 2.9) * 0.45;
        float cu = clamp(atmo.x * 0.55 + gyreZonal, -1.2, 1.2);
        float cv = clamp(atmo.y * 0.45 + sin(sLat * 4.0) * 0.12, -1.2, 1.2);
        float sst = clamp(cos(sLat * 2.0) * 1.4, -6.0, 6.0);
        imageStore(outOcean, gid, vec4(cu, cv, sst, 0.05));
        return;
    }

    vec4 oC = imageLoad(inOcean, gid);
    vec2 srcUV = wrapSphereUV(vec2(uv.x - oC.x * dtW * 0.008 / cosLat, uv.y - oC.y * dtW * 0.008));
    vec4 oAdv = sampleOcean(srcUV, W, H);

    float gyreDriveU = atmo.x * 0.72 - cos(absLat * 2.9) * 0.28;
    float gyreDriveV = atmo.y * 0.62 + corSign * atmo.x * 0.22;
    float rawU = mix(oAdv.x, gyreDriveU, clamp(dtW * 0.35, 0.0, 0.55));
    float rawV = mix(oAdv.y, gyreDriveV, clamp(dtW * 0.35, 0.0, 0.55));

    // Recover coastline slope gradient from cached normalBiome
    vec4 nbRaw = texelFetch(texNormalBiome, gid, 0);
    vec3 nbN = vec3(nbRaw.x * 2.0 - 1.0, nbRaw.y * 2.0 - 1.0, nbRaw.z);
    float invGradScale = 1.0 / (1.15 * max(0.15, nbN.z));
    vec2 gradE = vec2(-nbN.x * invGradScale, -nbN.y * invGradScale);
    float slopeMag = length(gradE);
    float nextUpwell = oAdv.w * exp(-dtW * 0.45);
    if (elev > -1.8 && slopeMag > 0.05) {
        vec2 n = gradE / slopeMag;
        float intoCoast = rawU * n.x + rawV * n.y;
        if (intoCoast > 0.0) {
            rawU -= n.x * intoCoast * 0.90;
            rawV -= n.y * intoCoast * 0.90;
        }
        float offshore = max(0.0, -intoCoast);
        nextUpwell = clamp(mix(oAdv.w, offshore * smoothstep(-2.2, -0.05, elev) * 1.4, clamp(dtW * 0.4, 0.0, 0.6)), 0.0, 1.0);
    }

    float nextCurU = clamp(rawU, -1.25, 1.25);
    float nextCurV = clamp(rawV, -1.25, 1.25);
    float polewardMove = -nextCurV * ((sLat >= 0.0) ? 1.0 : -1.0);
    float eqGain = (1.0 - smoothstep(0.15, 1.15, absLat)) * 0.45;
    float advSst = oAdv.z + (polewardMove * 3.8 + eqGain - nextUpwell * 6.2) * dtW * 0.25;
    float nextSst = clamp(advSst * exp(-dtW * 0.14), -7.5, 7.5);

    imageStore(outOcean, gid, vec4(nextCurU, nextCurV, nextSst, nextUpwell));
}
)GLSL";

// ==============================================================================
// 6E. vitals_reduce.comp (GLSL 430 core)
//     Single-workgroup 64x32 cos(lat)-weighted reduction of planetary vitals.
//     Samplers 0..5: texCrust, texTectonic, texClimate, texCloud, texFlora, texProvince
//     SSBO binding=2: writeonly VitalsOut (vec4 data[3] = 48B)
// ==============================================================================
inline constexpr const char* kVitalsReduceComp = R"GLSL(#version 430 core
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(binding = 0) uniform sampler2D texCrust;
layout(binding = 1) uniform sampler2D texTectonic;
layout(binding = 2) uniform sampler2D texClimate;
layout(binding = 3) uniform sampler2D texCloud;
layout(binding = 4) uniform sampler2D texFlora;
layout(binding = 5) uniform sampler2D texProvince;

layout(std430, binding = 2) writeonly buffer VitalsOut {
    vec4 data[3];
} outBuf;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra;
} u;

const float PI = 3.14159265359;

shared vec4 sA[256];
shared vec4 sB[256];
shared vec4 sC[256];

void main() {
    uint lx = gl_LocalInvocationID.x;
    uint ly = gl_LocalInvocationID.y;
    uint tid = ly * 16u + lx;

    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    int sx = max(1, W / 64);
    int sy = max(1, H / 32);
    float seaLevel = u.climate0.w;

    vec4 accA = vec4(0.0); // wSum, tSum, albSum, landW
    vec4 accB = vec4(0.0); // seaIceW, landIceW, floraW, magmaW
    vec4 accC = vec4(0.0); // lipW, arcRiftW, weatherSum, 0

    for (uint ry = 0u; ry < 2u; ++ry) {
        int y = min(H - 1, (sy / 2) + int(ly + ry * 16u) * sy);
        float v = (float(y) + 0.5) / float(H);
        float wLat = max(0.22, cos((v - 0.5) * PI));
        for (uint rx = 0u; rx < 4u; ++rx) {
            int x = min(W - 1, (sx / 2) + int(lx + rx * 16u) * sx);
            ivec2 p = ivec2(x, y);
            vec4 c = texelFetch(texCrust, p, 0);
            vec4 t = texelFetch(texTectonic, p, 0);
            vec4 l = texelFetch(texClimate, p, 0);
            vec4 cl = (u.extra.w >= 1.5) ? texelFetch(texCloud, p, 0) : vec4(0.0);
            vec4 fl = texelFetch(texFlora, p, 0);
            vec4 pv = texelFetch(texProvince, p, 0);

            float elev = c.w - seaLevel;
            bool isLand = (elev >= 0.0);
            float tempC = l.x;
            float precip = l.y;
            float ice = clamp(l.z, 0.0, 1.0);
            float cloudCov = clamp(max(cl.a, max(cl.g, cl.r * 0.72 + cl.b * 0.45)), 0.0, 1.0);
            float bio = clamp(fl.x, 0.0, 1.0);
            float lip = pv.z;

            float surfAlb = isLand ? mix(0.24, 0.13, bio) : 0.07;
            surfAlb = mix(surfAlb, 0.80, ice);
            float cellAlb = mix(surfAlb, 0.56, cloudCov * 0.72);

            accA.x += wLat;
            accA.y += wLat * tempC;
            accA.z += wLat * cellAlb;
            if (isLand) {
                accA.w += wLat;
                accB.y += wLat * ice;
                accB.z += wLat * bio;
                float tempFactor = exp(clamp((tempC - 14.0) * 0.045, -1.6, 1.8));
                float basaltMult = (lip > 0.25) ? (1.0 + min(1.5, lip * 0.30)) : 1.0;
                float bioAssist = 0.65 + 0.55 * bio;
                accC.z += wLat * tempFactor * (0.25 + 0.95 * precip) * basaltMult * bioAssist;
            } else {
                accB.x += wLat * ice;
            }
            float mag = max(t.w, pv.x * 0.65 + pv.y * 0.45);
            accB.w += wLat * mag;
            if (lip > 0.25) {
                accC.x += wLat;
                if (pv.w < 0.18) accC.y += wLat * (0.18 - pv.w) * 4.0 * lip;
            }
            accC.y += wLat * (pv.x * 0.55 + pv.y * 0.40);
        }
    }

    sA[tid] = accA;
    sB[tid] = accB;
    sC[tid] = accC;
    barrier();

    for (uint s = 128u; s > 0u; s >>= 1u) {
        if (tid < s) {
            sA[tid] += sA[tid + s];
            sB[tid] += sB[tid + s];
            sC[tid] += sC[tid + s];
        }
        barrier();
    }

    if (tid == 0u) {
        float w = max(1e-4, sA[0].x);
        float landW = sA[0].w;
        float meanT = sA[0].y / w;
        float globAlb = sA[0].z / w;
        float landF = landW / w;
        float seaIceF = sB[0].x / w;
        float landIceF = sB[0].y / w;
        float floraF = (landW > 1e-4) ? (sB[0].z / landW) : 0.0;
        float volF = sB[0].w / w;
        float lipF = sC[0].x / w;
        float outgas = (sB[0].w * 1.15 + sC[0].y * 0.85) / w;
        float weath = sC[0].z / w;
        outBuf.data[0] = vec4(meanT, globAlb, landF, seaIceF);
        outBuf.data[1] = vec4(landIceF, floraF, volF, lipF);
        outBuf.data[2] = vec4(outgas, weath, 1.0, 0.0);
    }
}
)GLSL";

// ==============================================================================
// 7. biome_relief.comp (GLSL 430 core) — All 26 Earth biomes
//    Sampler 0: texHydro
//    Images 0..2: inCrust, inClimate, outNormalBiome
// ==============================================================================
inline constexpr const char* kBiomeComp = R"GLSL(#version 430 core
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(binding = 0) uniform sampler2D texHydro;

layout(binding = 0, rgba32f) uniform readonly image2D inCrust;
layout(binding = 1, rgba16f) uniform readonly image2D inClimate;
layout(binding = 2, rgba8)   uniform writeonly image2D outNormalBiome;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra;
} u;

ivec2 wrapSphere(ivec2 p, int W, int H) {
    int x = p.x;
    int y = p.y;
    if (y < 0) { y = min(H - 1, -1 - y); x += W / 2; }
    else if (y >= H) { y = max(0, 2 * H - 1 - y); x += W / 2; }
    x %= W;
    if (x < 0) x += W;
    return ivec2(x, y);
}

float classifyBiome(float elev, float temp, float precip, float ice,
                    float riverFlow, float wetness, float absLat, float lakeDepth, float contThick) {
    float moist = clamp(max(precip, wetness * 0.85) + riverFlow * 0.22, 0.0, 1.0);
    if (lakeDepth > 0.04 && (elev > 0.0 || contThick >= 12.0)) return 21.0;
    if (elev < -5.8) return 1.0;
    if (elev < 0.0) {
        if (ice > 0.42 || (temp < -2.2 && absLat > 0.62)) return 4.0;
        if (elev > -0.35 && temp > 21.5 && absLat < 0.42 && riverFlow < 0.22) return 3.0;
        if (elev > -0.65) return 2.0;
        return 0.0;
    }
    if (elev > 4.4 && (temp < 1.5 || ice > 0.35)) return 25.0;
    if (ice > 0.52 || temp < -10.5) return 5.0;
    if (elev > 3.2) return (temp < 3.5 || moist < 0.36) ? 24.0 : 17.0;
    if (elev > 2.2 && temp < 11.0 && moist > 0.28) return 17.0;

    if (wetness > 0.88 && elev < 0.30 && riverFlow > 0.55) return 21.0;
    if (elev < 0.16 && riverFlow > 0.28) return 20.0;
    if (elev < 0.12 && temp > 20.5 && absLat < 0.38 && moist > 0.52) return 19.0;
    if (elev < 0.35 && wetness > 0.72 && temp > 1.5) return 18.0;

    if (temp < -0.5) return 6.0;
    if (temp < 6.0) return (moist > 0.26) ? 7.0 : 6.0;

    if (temp < 18.0) {
        if (moist > 0.78) return 10.0;
        if (moist > 0.48) return (temp < 11.5) ? 8.0 : 9.0;
        if (moist > 0.28 && temp > 13.5 && absLat > 0.28 && absLat < 0.52) return 11.0;
        if (moist > 0.24) return 16.0;
        if (moist > 0.12) return 22.0;
        return 23.0;
    }
    if (moist > 0.78) return 13.0;
    if (moist > 0.60) return 14.0;
    if (moist > 0.40) return 12.0;
    if (moist > 0.26) return 15.0;
    if (moist > 0.12) return 22.0;
    return 23.0;
}

void main() {
    ivec2 gid = ivec2(gl_GlobalInvocationID.xy);
    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    if (gid.x >= W || gid.y >= H) return;

    float seaLevel = u.climate0.w;
    float eL = imageLoad(inCrust, wrapSphere(gid + ivec2(-1, 0), W, H)).w - seaLevel;
    float eR = imageLoad(inCrust, wrapSphere(gid + ivec2(1, 0), W, H)).w - seaLevel;
    float eD = imageLoad(inCrust, wrapSphere(gid + ivec2(0, -1), W, H)).w - seaLevel;
    float eU = imageLoad(inCrust, wrapSphere(gid + ivec2(0, 1), W, H)).w - seaLevel;

    vec3 n = normalize(vec3(-(eR - eL) * 1.15, -(eU - eD) * 1.15, 1.0));
    vec4 crust = imageLoad(inCrust, gid);
    float elev = crust.w - seaLevel;
    vec4 clim = imageLoad(inClimate, gid);
    vec4 hydro = texelFetch(texHydro, gid, 0);
    float absLat = abs((float(gid.y) + 0.5) / float(H) - 0.5) * 2.0;
    float bid = classifyBiome(elev, clim.x, clim.y, clim.z, hydro.x, hydro.z, absLat, hydro.w, crust.x);
    imageStore(outNormalBiome, gid, vec4(n.x * 0.5 + 0.5, n.y * 0.5 + 0.5, clamp(n.z, 0.0, 1.0), bid / 255.0));
}
)GLSL";

// ==============================================================================
// 8. slice_sample.comp (GLSL 430 core)
// ==============================================================================
inline constexpr const char* kSliceSampleComp = R"GLSL(#version 430 core
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

struct SliceColumn {
    vec4 crust;
    vec4 tect;
    vec4 mantle;
    vec4 climate;
};

layout(binding = 0, rgba32f) uniform readonly image2D inCrust;
layout(binding = 1, rgba16f) uniform readonly image2D inTectonic;
layout(binding = 2, rgba16f) uniform readonly image2D inMantle;
layout(binding = 3, rgba16f) uniform readonly image2D inClimate;
layout(binding = 4, rgba8)   uniform readonly image2D inCloud;

layout(std430, binding = 1) buffer SliceBuffer {
    SliceColumn cols[];
} sliceBuf;

layout(std140, binding = 0) uniform SimUniforms {
    uvec4 gridInfo;
    vec4 timeInfo;
    vec4 climate0;
    vec4 climate1;
    vec4 brush0;
    vec4 brush1;
    vec4 sliceInfo;
    vec4 extra;
} u;

ivec2 wrapSphere(ivec2 p, int W, int H) {
    int x = p.x;
    int y = p.y;
    if (y < 0) { y = min(H - 1, -1 - y); x += W / 2; }
    else if (y >= H) { y = max(0, 2 * H - 1 - y); x += W / 2; }
    x %= W;
    if (x < 0) x += W;
    return ivec2(x, y);
}

void main() {
    uint idx = gl_GlobalInvocationID.x;
    if (idx >= 256u) return;

    int W = int(u.gridInfo.x);
    int H = int(u.gridInfo.y);
    float t = float(idx) / 255.0;
    float du = u.sliceInfo.z - u.sliceInfo.x;
    du -= floor(du + 0.5);
    float su = fract(u.sliceInfo.x + du * t + 1.0);
    float sv = clamp(mix(u.sliceInfo.y, u.sliceInfo.w, t), 0.001, 0.999);

    ivec2 coord = wrapSphere(ivec2(floor(vec2(su * float(W), sv * float(H)))), W, H);
    vec4 crust = imageLoad(inCrust, coord);
    vec4 tect  = imageLoad(inTectonic, coord);
    vec4 mant  = imageLoad(inMantle, coord);
    vec4 clim  = imageLoad(inClimate, coord);
    vec4 cld   = (u.extra.w >= 1.5) ? imageLoad(inCloud, coord) : vec4(0.0);

    SliceColumn col;
    col.crust   = crust;
    col.tect    = tect;
    col.mantle  = mant;
    col.climate = vec4(clim.x, clim.y, clim.z, clamp(max(cld.a, max(cld.g, cld.r * 0.75 + cld.b * 0.48)), 0.0, 1.0));
    sliceBuf.cols[idx] = col;
}
)GLSL";

// ==============================================================================
// 9. World vertex + fragment (GLSL 430 core)
//    Supports Flat2D & analytic raycasted Globe3D, 9 lenses incl. FLORA,
//    canopy/ash/scar shading, live disaster overlays, and coherent fault guard.
// ==============================================================================
inline constexpr const char* kWorldVert = R"GLSL(#version 430 core
layout(location = 0) out vec2 vScreenUV;
void main() {
    vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0,
                    (gl_VertexID == 2) ? 3.0 : -1.0);
    vScreenUV = pos * 0.5 + 0.5;
    vScreenUV.y = 1.0 - vScreenUV.y;
    gl_Position = vec4(pos, 0.0, 1.0);
}
)GLSL";

inline constexpr const char* kWorldFrag = R"GLSL(#version 430 core
layout(location = 0) in vec2 vScreenUV;
layout(location = 0) out vec4 fragColor;

struct Plate {
    vec4 seedVel;
    vec4 phys;
    vec4 colorType;
};

layout(binding = 0)  uniform sampler2D texCrustPrev;
layout(binding = 1)  uniform sampler2D texCrustCurr;
layout(binding = 2)  uniform sampler2D texProvince;
layout(binding = 3)  uniform sampler2D texTectCurr;
layout(binding = 4)  uniform sampler2D texMantle;
layout(binding = 5)  uniform sampler2D texAtmoPrev;
layout(binding = 6)  uniform sampler2D texAtmoCurr;
layout(binding = 7)  uniform sampler2D texClimatePrev;
layout(binding = 8)  uniform sampler2D texClimateCurr;
layout(binding = 9)  uniform sampler2D texOcean;
layout(binding = 10) uniform sampler2D texCloudCurr;
layout(binding = 11) uniform sampler2D texNormalBiome;
layout(binding = 12) uniform sampler2D texFlora;
layout(binding = 13) uniform sampler2D texHazard;
layout(binding = 14) uniform sampler2D texHydro;

layout(std430, binding = 0) readonly buffer PlateBuffer {
    Plate plates[];
} plateBuf;

layout(std140, binding = 0) uniform WorldUniforms {
    vec4 cam;
    vec4 interp;
    vec4 sunGrid;
    vec4 toggles0;
    vec4 toggles1;
    vec4 sliceBrush;
    vec4 brushMeta;  // x=radius, y=visible, z=active, w=isGlobe
    vec4 lensW0;     // Relief, Tectonics, Elevation, Temp
    vec4 lensW1;     // Moisture, Wind, Crust, Volcanism
    vec4 lensW2;     // x=Flora, y=globeDist, z=interpMode(0..2), w=showRivers
    vec4 globeRight; // w = lens OceanCurrents
    vec4 globeUp;    // w = showCurrents overlay
    vec4 globeFwd;
} u;

const float PI = 3.14159265359;

ivec2 wrapSphere(ivec2 p, int W, int H) {
    int x = p.x;
    int y = p.y;
    if (y < 0) { y = min(H - 1, -1 - y); x += W / 2; }
    else if (y >= H) { y = max(0, 2 * H - 1 - y); x += W / 2; }
    x %= W;
    if (x < 0) x += W;
    return ivec2(x, y);
}

vec4 sampleWrapBilinear(sampler2D tex, vec2 uv, int W, int H) {
    vec2 p = vec2(uv.x * float(W) - 0.5, uv.y * float(H) - 0.5);
    ivec2 i0 = ivec2(floor(p));
    vec2 f = fract(p);
    return mix(
        mix(texelFetch(tex, wrapSphere(i0, W, H), 0), texelFetch(tex, wrapSphere(i0 + ivec2(1, 0), W, H), 0), f.x),
        mix(texelFetch(tex, wrapSphere(i0 + ivec2(0, 1), W, H), 0), texelFetch(tex, wrapSphere(i0 + ivec2(1, 1), W, H), 0), f.x),
        f.y
    );
}

vec4 sampleWrapNearest(sampler2D tex, vec2 uv, int W, int H) {
    return texelFetch(tex, wrapSphere(ivec2(floor(vec2(uv.x * float(W), uv.y * float(H)))), W, H), 0);
}

float signedDeltaU(float a, float b) {
    float d = a - b;
    d -= floor(d + 0.5);
    return d;
}

float sphereWrapDist(vec2 a, vec2 b) {
    float du = abs(a.x - b.x);
    du = min(du, 1.0 - du);
    float midLat = (0.5 * (a.y + b.y) - 0.5) * PI;
    float latScale = max(0.28, cos(midLat));
    float dx = du * 2.0 * latScale;
    float dy = (a.y - b.y);
    return sqrt(dx * dx + dy * dy);
}

// Fast 4-tap Catmull-Rom bicubic upsampler using hardware bilinear taps
vec4 sampleBicubicFast(sampler2D tex, vec2 uv, vec2 texSize) {
    vec2 samplePos = uv * texSize;
    vec2 tc1 = floor(samplePos - 0.5) + 0.5;
    vec2 f = samplePos - tc1;
    vec2 f2 = f * f;
    vec2 f3 = f2 * f;

    vec2 w0 = f2 - 0.5 * (f3 + f);
    vec2 w1 = 1.5 * f3 - 2.5 * f2 + 1.0;
    vec2 w3 = 0.5 * (f3 - f2);
    vec2 w2 = 1.0 - w0 - w1 - w3;

    vec2 w12 = w1 + w2;
    vec2 offset12 = w2 / max(w12, vec2(1e-4));

    vec2 uv0 = (tc1 - 1.0) / texSize;
    vec2 uv3 = (tc1 + 2.0) / texSize;
    vec2 uv12 = (tc1 + offset12) / texSize;

    vec4 c00 = texture(tex, vec2(uv12.x, uv0.y)) * (w12.x * w0.y);
    vec4 c10 = texture(tex, vec2(uv0.x,  uv12.y)) * (w0.x * w12.y);
    vec4 c11 = texture(tex, vec2(uv12.x, uv12.y)) * (w12.x * w12.y);
    vec4 c12 = texture(tex, vec2(uv3.x,  uv12.y)) * (w3.x * w12.y);
    vec4 c20 = texture(tex, vec2(uv12.x, uv3.y)) * (w12.x * w3.y);
    float wSum = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return (c00 + c10 + c11 + c12 + c20) / max(wSum, 1e-4);
}

vec4 sampleMode(sampler2D tex, vec2 uv, int W, int H, int mode) {
    if (mode <= 0) return sampleWrapNearest(tex, uv, W, H);
    if (mode == 1) return texture(tex, uv);
    return sampleBicubicFast(tex, uv, vec2(float(W), float(H)));
}

// 26 Earth Biome Base Albedo LUT (exact match to kBiomeSpecs in Types.hpp)
vec3 getBiomeBaseColor(int bid) {
    switch (bid) {
        case 0:  return vec3(0.028, 0.095, 0.215); // Abyssal Ocean
        case 1:  return vec3(0.014, 0.045, 0.125); // Ocean Trench
        case 2:  return vec3(0.075, 0.285, 0.445); // Continental Shelf
        case 3:  return vec3(0.095, 0.560, 0.620); // Tropical Coral Reef
        case 4:  return vec3(0.340, 0.485, 0.595); // Polar Pack Sea
        case 5:  return vec3(0.865, 0.905, 0.945); // Polar Ice Sheet
        case 6:  return vec3(0.445, 0.470, 0.350); // Arctic Tundra
        case 7:  return vec3(0.165, 0.295, 0.205); // Boreal Taiga
        case 8:  return vec3(0.145, 0.335, 0.190); // Temp Conifer Forest
        case 9:  return vec3(0.220, 0.425, 0.195); // Temp Broadleaf
        case 10: return vec3(0.085, 0.365, 0.175); // Temp Rainforest
        case 11: return vec3(0.480, 0.455, 0.265); // Mediterranean Scrub
        case 12: return vec3(0.340, 0.420, 0.195); // Subtrop Dry Forest
        case 13: return vec3(0.065, 0.315, 0.115); // Tropical Rainforest
        case 14: return vec3(0.130, 0.395, 0.135); // Monsoon Forest
        case 15: return vec3(0.585, 0.530, 0.235); // Tropical Savanna
        case 16: return vec3(0.470, 0.520, 0.250); // Temp Grassland
        case 17: return vec3(0.415, 0.460, 0.285); // Montane Grassland
        case 18: return vec3(0.195, 0.385, 0.275); // Flooded Wetland
        case 19: return vec3(0.135, 0.350, 0.235); // Mangrove Coast
        case 20: return vec3(0.245, 0.450, 0.330); // River Delta
        case 21: return vec3(0.105, 0.385, 0.575); // Inland Lake
        case 22: return vec3(0.630, 0.515, 0.330); // Semi-Arid Shrubland
        case 23: return vec3(0.780, 0.655, 0.435); // Hot Sand Desert
        case 24: return vec3(0.495, 0.475, 0.455); // Cold Rock Alpine
        default: return vec3(0.905, 0.930, 0.965); // Glacial Snow Peak
    }
}

vec3 biomeColor(float elev, float temp, float ice, float river, float seedVar,
                float floraBio, float floraHealth, float ash, float scar,
                int bid, float wetness, bool showRivers,
                float contThick, float sedDepth, vec2 uv) {
    vec3 base = getBiomeBaseColor(bid);
    if (elev < 0.0) {
        float depth = clamp(-elev / 8.0, 0.0, 1.0);
        vec3 shallow = (bid == 3) ? vec3(0.11, 0.64, 0.69) : vec3(0.20, 0.54, 0.65);
        vec3 shelf   = vec3(0.085, 0.30, 0.45);
        vec3 abyss   = vec3(0.022, 0.078, 0.165);
        vec3 c = (depth < 0.22) ? mix(shallow, shelf, depth / 0.22) : mix(shelf, abyss, pow((depth - 0.22) / 0.78, 0.72));
        c = mix(c, base, (bid == 3) ? 0.58 : 0.24);
        if (contThick >= 4.0) {
            float sunkenW = smoothstep(4.0, 16.0, contThick) * (1.0 - smoothstep(-0.3, -3.2, elev) * 0.45);
            vec3 sunkenShelf = mix(vec3(0.135, 0.425, 0.545), vec3(0.085, 0.285, 0.395), clamp(-elev / 2.5, 0.0, 1.0));
            c = mix(c, sunkenShelf, sunkenW * 0.68);
        }
        if (showRivers && river > 0.20 && elev > -0.22) {
            float plumeW = smoothstep(0.20, 0.65, river) * smoothstep(-0.22, -0.01, elev);
            c = mix(c, vec3(0.22, 0.48, 0.44), plumeW * 0.55);
        }
        c = mix(vec3(0.36, 0.78, 0.84), c, smoothstep(0.0, 0.16, -elev));
        if (ice > 0.32) c = mix(c, vec3(0.84, 0.91, 0.95), smoothstep(0.32, 0.76, ice));
        if (ash > 0.08) c = mix(c, vec3(0.26, 0.25, 0.26), clamp(ash * 0.48, 0.0, 0.55));
        return c;
    }

    vec3 col = base * (0.93 + 0.14 * seedVar);
    if (sedDepth > 0.85 && floraBio < 0.45 && ice < 0.25) {
        float strata = smoothstep(0.30, 0.85, fract(elev * 3.2 + seedVar * 0.15));
        vec3 sedCol = mix(vec3(0.68, 0.51, 0.33), vec3(0.54, 0.34, 0.22), strata);
        float sedVis = smoothstep(0.85, 2.8, sedDepth) * (1.0 - floraBio * 1.4) * 0.42;
        col = mix(col, sedCol, clamp(sedVis, 0.0, 0.42));
    }
    if (wetness > 0.62 && bid != 21) {
        col = mix(col, vec3(0.16, 0.36, 0.34), smoothstep(0.62, 0.95, wetness) * 0.32);
    }
    if (floraBio > 0.04 && bid != 5 && bid != 21 && bid != 25) {
        vec3 lush = mix(vec3(0.46, 0.50, 0.22), (temp > 18.0) ? vec3(0.06, 0.30, 0.13) : vec3(0.13, 0.35, 0.18), clamp(floraHealth, 0.0, 1.0));
        col = mix(col, lush, clamp(floraBio * 0.58, 0.0, 0.62));
    }
    if (showRivers && river > 0.22 && elev < 0.18) {
        float dFan = smoothstep(0.22, 0.62, river) * smoothstep(0.18, 0.01, elev);
        col = mix(col, vec3(0.26, 0.52, 0.36), dFan * 0.48);
    }
    col = mix(col, vec3(0.48, 0.46, 0.44), smoothstep(2.6, 4.3, elev) * 0.55);
    float snowMask = max(smoothstep(0.26, 0.74, ice), smoothstep(3.7, 5.4, elev) * smoothstep(6.0, -4.0, temp));
    if (bid == 5 || bid == 25) snowMask = max(snowMask, 0.78);
    float crevasse = 0.97 + 0.03 * sin(elev * 3.1 + seedVar * 4.0);
    col = mix(col, vec3(0.918, 0.949, 0.969) * crevasse, snowMask);
    if (scar > 0.06) col = mix(col, vec3(0.19, 0.16, 0.14), clamp(scar * 0.72, 0.0, 0.75));
    if (ash > 0.06)  col = mix(col, vec3(0.38, 0.36, 0.35), clamp(ash * 0.78, 0.0, 0.80));
    if (showRivers && river > 0.13) {
        vec3 rivCol = mix(vec3(0.20, 0.65, 0.98), vec3(0.40, 0.92, 1.0), smoothstep(0.25, 0.90, river));
        float rivCore = smoothstep(0.13, 0.38, river);
        col = mix(col, rivCol, rivCore * (1.0 - snowMask * 0.55) * 0.92);
        if (river > 0.45) {
            float trunkCore = smoothstep(0.45, 0.85, river);
            col = mix(col, vec3(0.85, 0.96, 1.0), trunkCore * 0.65);
        }
    }
    return col;
}

vec3 heatmapTemp(float tC) {
    float n = clamp((tC + 40.0) / 85.0, 0.0, 1.0);
    vec3 c0 = vec3(0.12, 0.18, 0.55), c1 = vec3(0.15, 0.62, 0.85), c2 = vec3(0.28, 0.78, 0.42), c3 = vec3(0.95, 0.78, 0.22), c4 = vec3(0.88, 0.20, 0.16);
    if (n < 0.25) return mix(c0, c1, n / 0.25);
    if (n < 0.50) return mix(c1, c2, (n - 0.25) / 0.25);
    if (n < 0.75) return mix(c2, c3, (n - 0.50) / 0.25);
    return mix(c3, c4, (n - 0.75) / 0.25);
}

vec3 heatmapRain(float p) {
    float n = clamp(p, 0.0, 1.0);
    vec3 dry = vec3(0.76, 0.63, 0.39), mid = vec3(0.25, 0.66, 0.58), wet = vec3(0.08, 0.28, 0.72);
    return (n < 0.45) ? mix(dry, mid, n / 0.45) : mix(mid, wet, (n - 0.45) / 0.55);
}

vec3 heatmapElev(float elev) {
    if (elev < 0.0) return mix(vec3(0.32, 0.72, 0.82), vec3(0.04, 0.09, 0.22), pow(clamp(-elev / 8.5, 0.0, 1.0), 0.75));
    float h = clamp(elev / 7.5, 0.0, 1.0);
    if (h < 0.25) return mix(vec3(0.22, 0.56, 0.29), vec3(0.74, 0.72, 0.36), h / 0.25);
    if (h < 0.60) return mix(vec3(0.74, 0.72, 0.36), vec3(0.55, 0.34, 0.22), (h - 0.25) / 0.35);
    return mix(vec3(0.55, 0.34, 0.22), vec3(0.95, 0.96, 0.98), (h - 0.60) / 0.40);
}

vec3 heatmapFlora(float bio, float health, float ash, float scar) {
    vec3 bare = vec3(0.42, 0.35, 0.25);
    vec3 grass = vec3(0.54, 0.66, 0.22);
    vec3 canopy = mix(vec3(0.16, 0.48, 0.22), vec3(0.06, 0.34, 0.16), clamp(health, 0.0, 1.0));
    vec3 col = (bio < 0.42) ? mix(bare, grass, bio / 0.42) : mix(grass, canopy, (bio - 0.42) / 0.58);
    if (scar > 0.06) col = mix(col, vec3(0.28, 0.14, 0.10), clamp(scar * 0.75, 0.0, 0.75));
    if (ash > 0.06)  col = mix(col, vec3(0.52, 0.50, 0.52), clamp(ash * 0.72, 0.0, 0.75));
    return col;
}

float distToSegmentWrap(vec2 p, vec2 a, vec2 b) {
    vec2 ab = vec2(signedDeltaU(b.x, a.x) * 2.0, b.y - a.y);
    vec2 ap = vec2(signedDeltaU(p.x, a.x) * 2.0, p.y - a.y);
    float t = clamp(dot(ap, ab) / max(dot(ab, ab), 1e-6), 0.0, 1.0);
    return length(ap - ab * t);
}

void main() {
    int W = int(u.sunGrid.w);
    int H = int(u.toggles0.x);
    float aspect = max(0.1, u.cam.w);
    bool isGlobe = (u.brushMeta.w > 0.5);
    vec2 ndc = vScreenUV * 2.0 - 1.0;

    float mapU = 0.5;
    float mapV = 0.5;
    float globeLimb = 0.0;
    float globeSunShade = 1.0;
    vec3 sunDir = normalize(u.sunGrid.xyz);

    if (isGlobe) {
        float dist = max(1.08, u.lensW2.y);
        vec3 gRight = u.globeRight.xyz;
        vec3 gUp    = u.globeUp.xyz;
        vec3 gFwd   = u.globeFwd.xyz;
        vec3 ro = gFwd * dist;
        float fovTan = 0.44;
        float rpx = ndc.x * aspect * fovTan;
        float rpy = -ndc.y * fovTan;
        vec3 rd = normalize(gRight * rpx + gUp * rpy - gFwd);
        float b = dot(ro, rd);
        float c = dot(ro, ro) - 1.0;
        float disc = b * b - c;
        if (disc < 0.0) {
            float minDist = sqrt(max(0.0, c - b * b));
            float halo = exp(-max(0.0, minDist - 1.0) * 14.0);
            vec3 space = vec3(0.012, 0.020, 0.036) + vec3(0.18, 0.52, 0.85) * halo * 0.55;
            fragColor = vec4(clamp(space, 0.0, 1.0), 1.0);
            return;
        }
        float tHit = -b - sqrt(disc);
        vec3 hit = ro + rd * tHit;
        float lon = atan(hit.x, hit.z);
        float lat = asin(clamp(hit.y, -1.0, 1.0));
        mapU = fract(lon / (2.0 * PI) + 0.5);
        mapV = clamp(0.5 - lat / PI, 0.0005, 0.9995);
        float ndv = clamp(-dot(hit, rd), 0.0, 1.0);
        globeLimb = pow(1.0 - ndv, 3.0);
        globeSunShade = 0.72 + 0.36 * clamp(dot(hit, normalize(gFwd * 0.65 + sunDir * 0.55)), 0.0, 1.0);
    } else {
        float spanU = 1.0 / u.cam.z;
        float spanV = spanU * (2.0 / aspect);
        mapU = fract(u.cam.x + ndc.x * 0.5 * spanU + 1.0);
        mapV = u.cam.y + ndc.y * 0.5 * spanV;
        if (mapV < 0.0 || mapV > 1.0) {
            float poleEdge = min(abs(mapV), abs(mapV - 1.0));
            fragColor = vec4(mix(vec3(0.055, 0.095, 0.145), vec3(0.015, 0.025, 0.042), smoothstep(0.0, 0.18, poleEdge)), 1.0);
            return;
        }
    }

    vec2 uv = vec2(mapU, mapV);
    float aGeo = clamp(u.interp.x, 0.0, 1.0);
    float aWth = clamp(u.interp.y, 0.0, 1.0);
    float seaLevel = u.interp.z;
    float tSec = u.interp.w;

    bool blendGeo = (aGeo < 0.999);
    bool blendWth = (aWth < 0.999);
    bool needRelief = (u.lensW0.x > 0.005);
    bool needTect   = (u.lensW0.y > 0.005);
    bool needElev   = (u.lensW0.z > 0.005);
    bool needTemp   = (u.lensW0.w > 0.005);
    bool needRain   = (u.lensW1.x > 0.005);
    bool needWind   = (u.lensW1.y > 0.005);
    bool needCrust  = (u.lensW1.z > 0.005);
    bool needMagma  = (u.lensW1.w > 0.005);
    bool needFlora  = (u.lensW2.x > 0.005);
    bool needCurr   = (u.globeRight.w > 0.005);
    bool showCurr   = (u.globeUp.w > 0.5);
    bool needProv   = (needRelief || needTect || needCrust || needMagma);
    bool needOcean  = (needCurr || showCurr);
    int interpMode  = int(clamp(round(u.lensW2.z), 0.0, 2.0));
    bool showRivers = (u.lensW2.w > 0.5);
    bool smoothAA   = (interpMode == 2);

    vec4 crust   = blendGeo ? mix(sampleMode(texCrustPrev, uv, W, H, interpMode), sampleMode(texCrustCurr, uv, W, H, interpMode), aGeo)
                            : sampleMode(texCrustCurr, uv, W, H, interpMode);
    vec4 tectN   = sampleWrapNearest(texTectCurr, uv, W, H);
    vec4 tectS   = sampleWrapBilinear(texTectCurr, uv, W, H);
    vec4 mantle  = sampleMode(texMantle, uv, W, H, (interpMode == 0) ? 0 : 1);
    vec4 flora   = sampleMode(texFlora, uv, W, H, interpMode);
    vec4 haz     = sampleMode(texHazard, uv, W, H, (interpMode == 0) ? 0 : 1);
    vec4 hydro   = sampleMode(texHydro, uv, W, H, interpMode);
    vec4 pv      = needProv  ? sampleMode(texProvince, uv, W, H, interpMode) : vec4(0.0);
    vec4 oc      = needOcean ? sampleMode(texOcean, uv, W, H, (interpMode == 0) ? 0 : 1) : vec4(0.0);
    vec4 atmo    = needWind ? (blendWth ? mix(sampleMode(texAtmoPrev, uv, W, H, (interpMode == 0) ? 0 : 1), sampleMode(texAtmoCurr, uv, W, H, (interpMode == 0) ? 0 : 1), aWth)
                                        : sampleMode(texAtmoCurr, uv, W, H, (interpMode == 0) ? 0 : 1))
                            : vec4(0.0);
    vec4 clim    = (needRelief || needTemp || needRain)
                 ? (blendWth ? mix(sampleMode(texClimatePrev, uv, W, H, interpMode), sampleMode(texClimateCurr, uv, W, H, interpMode), aWth)
                             : sampleMode(texClimateCurr, uv, W, H, interpMode))
                 : vec4(0.0);
    bool fullWeather = (u.globeFwd.w > 0.5);
    vec4 cloud   = (needRelief && u.toggles0.y > 0.5 && fullWeather)
                 ? sampleMode(texCloudCurr, uv, W, H, interpMode)
                 : vec4(0.0);
    vec4 normBioRaw = sampleMode(texNormalBiome, uv, W, H, (interpMode == 0) ? 0 : 1);
    vec3 normBioN = vec3(normBioRaw.x * 2.0 - 1.0, normBioRaw.y * 2.0 - 1.0, normBioRaw.z);
    int biomeIdN = clamp(int(round(sampleWrapNearest(texNormalBiome, uv, W, H).w * 255.0)), 0, 25);

    float elev = crust.w - seaLevel;
    vec3 normal = normalize(vec3(normBioN.xy, max(0.08, normBioN.z)));
    float ndl = clamp(dot(normal, sunDir), 0.0, 1.0);
    float shade = (elev < 0.0) ? (0.68 + 0.48 * ndl) : (0.42 + 0.72 * ndl);

    int pid = int(clamp(round(tectN.x), 0.0, 31.0));
    ivec2 nc = wrapSphere(ivec2(floor(vec2(uv.x * float(W), uv.y * float(H)))), W, H);
    float bEdge = 0.0;
    if (u.toggles0.w > 0.5 || needTect) {
        // Coherent-edge guard suppresses isolated 1-px noise from drawing amber stripes
        int pidL = int(round(texelFetch(texTectCurr, wrapSphere(nc + ivec2(-1, 0), W, H), 0).x));
        int pidR = int(round(texelFetch(texTectCurr, wrapSphere(nc + ivec2(1, 0), W, H), 0).x));
        int pidU = int(round(texelFetch(texTectCurr, wrapSphere(nc + ivec2(0, -1), W, H), 0).x));
        int pidD = int(round(texelFetch(texTectCurr, wrapSphere(nc + ivec2(0, 1), W, H), 0).x));
        int diffCnt = int(pidL != pid) + int(pidR != pid) + int(pidU != pid) + int(pidD != pid);
        bool sandwiched = (pidL != pid && pidL == pidR) || (pidU != pid && pidU == pidD);
        if (!sandwiched && diffCnt >= 1 && diffCnt <= 2 && (pidR != pid || pidD != pid)) {
            bEdge = 1.0;
        }
    }

    float magmaGlow = smoothstep(0.32, 1.0, max(tectS.w, haz.w));
    vec3 lavaCol = mix(vec3(0.910, 0.365, 0.165), vec3(1.0, 0.682, 0.259), clamp(magmaGlow, 0.0, 1.0));
    float flicker = (magmaGlow > 0.01 || needMagma) ? (0.85 + 0.15 * sin(tSec * 7.0 + uv.x * 120.0 + uv.y * 80.0)) : 1.0;

    vec3 color = vec3(0.0);
    if (needRelief) {
        // Smooth seamless periodic value noise (eliminates 256x256 square checkerboard tiles!)
        vec2 np = vec2(uv.x * 96.0, uv.y * 48.0);
        vec2 ni = floor(np);
        vec2 nf = fract(np);
        nf = nf * nf * (3.0 - 2.0 * nf);
        float nx0 = mod(ni.x, 96.0);
        float nx1 = mod(ni.x + 1.0, 96.0);
        float h00 = fract(sin(dot(vec2(nx0, ni.y), vec2(12.9898, 78.233))) * 43758.5453);
        float h10 = fract(sin(dot(vec2(nx1, ni.y), vec2(12.9898, 78.233))) * 43758.5453);
        float h01 = fract(sin(dot(vec2(nx0, ni.y + 1.0), vec2(12.9898, 78.233))) * 43758.5453);
        float h11 = fract(sin(dot(vec2(nx1, ni.y + 1.0), vec2(12.9898, 78.233))) * 43758.5453);
        float seedVar = mix(mix(h00, h10, nf.x), mix(h01, h11, nf.x), nf.y);
        vec3 baseBiom = biomeColor(elev, clim.x, clim.z, hydro.x, seedVar, flora.x, flora.y, flora.z, flora.w, biomeIdN, hydro.z, showRivers, crust.x, crust.z, uv);
        if (pv.z > 0.45 && elev > 0.0) baseBiom = mix(baseBiom, vec3(0.22, 0.20, 0.23), clamp((pv.z - 0.45) * 0.14, 0.0, 0.48));
        if (pv.y > 0.35 && elev > -0.8) baseBiom = mix(baseBiom, vec3(0.45, 0.26, 0.18), clamp((pv.y - 0.35) * 0.35, 0.0, 0.28));
        vec3 lRelief = baseBiom * shade;
        float coastBevel = 1.0 - smoothstep(0.0, 0.055, abs(elev));
        lRelief = mix(lRelief, vec3(0.05, 0.10, 0.14), coastBevel * (smoothAA ? 0.28 : 0.36));
        if (smoothAA) {
            float fwElev = max(fwidth(elev), 0.015);
            float coastAA = 1.0 - smoothstep(0.0, fwElev * 1.3, abs(elev));
            lRelief = mix(lRelief, vec3(0.32, 0.66, 0.74) * (0.76 + 0.28 * ndl), coastAA * 0.22);
        }
        if (elev < 0.0 && clim.z < 0.4) {
            vec3 halfVec = normalize(sunDir + vec3(0.0, 0.0, 1.0));
            lRelief += vec3(0.18, 0.25, 0.30) * pow(max(dot(normal, halfVec), 0.0), 32.0) * (1.0 - clim.z);
        }
        if (hydro.w > 0.04 && (elev > 0.0 || crust.x >= 12.0)) {
            float lFrac = smoothstep(0.04, 0.45, hydro.w);
            vec3 lakeCol = mix(vec3(0.11, 0.42, 0.62), vec3(0.06, 0.24, 0.44), lFrac);
            lRelief = mix(lRelief, lakeCol * (0.82 + 0.24 * ndl), clamp(0.45 + 0.48 * lFrac, 0.0, 0.94));
        }
        lRelief += lavaCol * smoothstep(0.32, 1.0, tectS.w) * 0.48 * flicker;
        // Hadean Magma Earth cooling transition: dark basaltic scum veined with incandescent lava
        float molten = smoothstep(0.56, 0.94, mantle.y) * clamp(0.45 + 0.55 * (1.0 - smoothstep(10.0, 34.0, crust.x)), 0.0, 1.0);
        if (molten > 0.02) {
            float vein = smoothstep(0.36, 0.78, max(tectS.w, mantle.x * 0.78));
            vec3 basaltScum = mix(vec3(0.10, 0.08, 0.09), vec3(0.24, 0.12, 0.08), vein) * (0.72 + 0.35 * ndl);
            vec3 magmaOcean = mix(basaltScum, lavaCol * flicker, vein * 0.92);
            lRelief = mix(lRelief, magmaOcean, molten * 0.92);
        }

        // Distinct 3-layer clouds + storm towers when fullWeather & Clouds toggle are enabled (zero ocean mist)
        if (fullWeather && u.toggles0.y > 0.5) {
            vec2 shUV = vec2(fract(uv.x - sunDir.x * 0.0038 + 1.0), clamp(uv.y - sunDir.y * 0.0038, 0.001, 0.999));
            vec4 shCld = sampleMode(texCloudCurr, shUV, W, H, (interpMode == 0) ? 0 : 1);
            float shAlpha = clamp(smoothstep(0.22, 0.85, shCld.r) * 0.28 +
                                  smoothstep(0.20, 0.82, shCld.g) * 0.36 +
                                  smoothstep(0.20, 0.82, shCld.a) * 0.45, 0.0, 0.48);
            lRelief *= (1.0 - shAlpha * 0.50);

            float cCum   = smoothstep(0.18, 0.78, cloud.r);
            float cFront = smoothstep(0.16, 0.74, cloud.g);
            float cCir   = smoothstep(0.18, 0.82, cloud.b);
            float cStorm = smoothstep(0.16, 0.70, max(haz.z * 0.85, cloud.a));

            if (cCum > 0.01) {
                vec3 cumCol = mix(vec3(0.76, 0.82, 0.89), vec3(0.99, 0.99, 0.97), ndl * 0.65 + 0.35);
                lRelief = mix(lRelief, cumCol, cCum * 0.84);
            }
            if (cFront > 0.01) {
                vec3 frCol = mix(vec3(0.66, 0.73, 0.82), vec3(0.95, 0.97, 1.00), ndl * 0.58 + 0.42);
                lRelief = mix(lRelief, frCol, cFront * 0.88);
            }
            if (cCir > 0.01) {
                lRelief = mix(lRelief, vec3(0.93, 0.96, 1.00), cCir * 0.52);
            }
            if (cStorm > 0.01) {
                vec3 stCol = mix(vec3(0.84, 0.88, 0.94), vec3(1.00, 1.00, 1.00), ndl * 0.50 + 0.50);
                lRelief = mix(lRelief, stCol, cStorm * 0.94);
            }
        }
        color += lRelief * u.lensW0.x;
    }
    if (needTect) {
        vec3 plateTint = plateBuf.plates[pid].colorType.rgb;
        vec3 lTect = mix(plateTint * (0.62 + 0.42 * ndl), vec3(0.08, 0.11, 0.15), (elev < 0.0) ? 0.25 : 0.0);
        lTect = mix(lTect, vec3(0.85, 0.22, 0.22), clamp(tectS.y * 0.85, 0.0, 1.0));
        if (pv.x > 0.25) lTect = mix(lTect, vec3(1.0, 0.46, 0.16), clamp(pv.x * 0.65, 0.0, 0.75));
        if (pv.y > 0.25) lTect = mix(lTect, vec3(0.28, 0.88, 0.96), clamp(pv.y * 0.65, 0.0, 0.75));
        lTect = mix(lTect, vec3(0.96, 0.75, 0.22), clamp(bEdge * 0.85, 0.0, 1.0));
        if (tectS.z < -0.15) lTect = mix(lTect, vec3(0.22, 0.78, 0.95), clamp(-tectS.z, 0.0, 1.0) * 0.6);
        color += lTect * u.lensW0.y;
    }
    if (needElev) {
        vec3 lElev = heatmapElev(elev) * (0.72 + 0.38 * ndl);
        if (abs(fract(elev * 1.25) - 0.5) < 0.04) lElev *= 0.82;
        if (abs(elev) < 0.06) lElev = vec3(0.96, 0.98, 1.0);
        color += lElev * u.lensW0.z;
    }
    if (needTemp) {
        vec3 lTemp = heatmapTemp(clim.x) * (0.78 + 0.28 * ndl);
        if (abs(elev) < 0.05) lTemp = mix(lTemp, vec3(0.08), 0.55);
        color += lTemp * u.lensW0.w;
    }
    if (needRain) {
        vec3 lRain = heatmapRain(max(clim.y, hydro.y)) * (0.76 + 0.28 * ndl);
        float snowPhase = smoothstep(2.5, -2.5, clim.x);
        if (snowPhase > 0.15) lRain = mix(lRain, vec3(0.84, 0.91, 0.99), smoothstep(0.15, 0.85, snowPhase) * 0.45);
        if (hydro.w > 0.04 && (elev > 0.0 || crust.x >= 12.0)) {
            lRain = mix(lRain, vec3(0.10, 0.48, 0.82), smoothstep(0.04, 0.40, hydro.w) * 0.88);
        }
        if (showRivers && elev > 0.0 && hydro.x > 0.14) {
            lRain = mix(lRain, vec3(0.28, 0.88, 1.0), smoothstep(0.14, 0.62, hydro.x) * 0.85);
        }
        if (abs(elev) < 0.05) lRain = mix(lRain, vec3(0.06, 0.12, 0.18), 0.6);
        color += lRain * u.lensW1.x;
    }
    if (needWind) {
        float wSpd = clamp(length(atmo.xy) / 1.1, 0.0, 1.0);
        vec3 lWind = mix(vec3(0.08, 0.16, 0.28), vec3(0.18, 0.78, 0.86), wSpd);
        lWind = mix(lWind, vec3(0.98, 0.84, 0.28), smoothstep(0.55, 0.95, wSpd));
        if (abs(fract(atmo.z * 14.0) - 0.5) < 0.045) lWind = mix(lWind, vec3(1.0), 0.42);
        if (abs(elev) < 0.05) lWind = mix(lWind, vec3(0.95), 0.35);
        color += lWind * u.lensW1.y;
    }
    if (needCrust) {
        vec3 lCrust;
        if (crust.x >= 4.0) {
            if (elev < 0.0) {
                lCrust = mix(vec3(0.18, 0.48, 0.56), vec3(0.46, 0.66, 0.52), clamp((crust.x - 4.0) / 22.0, 0.0, 1.0));
            } else {
                lCrust = mix(vec3(0.32, 0.24, 0.18), vec3(0.96, 0.78, 0.42), clamp((crust.x - 15.0) / 50.0, 0.0, 1.0));
            }
        } else {
            lCrust = mix(vec3(0.94, 0.38, 0.18), vec3(0.08, 0.22, 0.52), clamp(mantle.z, 0.0, 1.0));
        }
        if (crust.z > 1.4) {
            lCrust = mix(lCrust, vec3(0.76, 0.60, 0.34), clamp((crust.z - 1.4) * 0.22, 0.0, 0.52));
        }
        if (pv.z > 0.25) lCrust = mix(lCrust, vec3(0.46, 0.24, 0.62), clamp(pv.z / 5.0, 0.0, 0.85));
        color += lCrust * (0.72 + 0.36 * ndl) * u.lensW1.z;
    }
    if (needMagma) {
        vec3 lMagma = vec3(0.05, 0.06, 0.09) + heatmapTemp((mantle.x - 0.15) * 90.0 - 25.0) * (0.28 + 0.72 * clamp(mantle.x, 0.0, 1.0));
        if (pv.z > 0.25) lMagma = mix(lMagma, vec3(0.55, 0.24, 0.78), clamp(pv.z / 5.0, 0.0, 0.72));
        if (pv.y > 0.15) lMagma += vec3(0.24, 0.86, 0.96) * clamp(pv.y, 0.0, 1.0) * 0.72;
        if (pv.x > 0.15) lMagma += vec3(1.00, 0.42, 0.14) * clamp(pv.x, 0.0, 1.0) * 0.85 * flicker;
        lMagma += lavaCol * clamp(max(tectS.w, haz.w) * 1.15, 0.0, 1.3) * flicker;
        lMagma += vec3(0.95, 0.95, 1.0) * clamp(max(mantle.w, haz.x), 0.0, 1.0) * 0.75;
        color += lMagma * u.lensW1.w;
    }
    if (needFlora) {
        vec3 lFlora = (elev < 0.0)
            ? mix(vec3(0.06, 0.14, 0.22), vec3(0.24, 0.25, 0.27), clamp(flora.z * 0.5, 0.0, 0.5))
            : heatmapFlora(flora.x, flora.y, flora.z, flora.w) * (0.76 + 0.32 * ndl);
        color += lFlora * u.lensW2.x;
    }
    if (needCurr) {
        vec3 lCurr;
        if (elev >= 0.0) {
            lCurr = vec3(0.20, 0.23, 0.26) * (0.58 + 0.42 * ndl);
        } else {
            float sp = clamp(length(oc.xy) / 0.85, 0.0, 1.0);
            float sstN = clamp(oc.z / 5.5, -1.0, 1.0);
            vec3 baseSea = mix(vec3(0.04, 0.12, 0.24), vec3(0.09, 0.46, 0.68), sp);
            if (sstN >= 0.0) baseSea = mix(baseSea, vec3(0.96, 0.44, 0.18), sstN * 0.78);
            else             baseSea = mix(baseSea, vec3(0.14, 0.38, 0.92), (-sstN) * 0.72);
            if (oc.w > 0.12) baseSea = mix(baseSea, vec3(0.32, 0.95, 0.78), clamp(oc.w * 0.85, 0.0, 0.75));
            lCurr = baseSea;
        }
        color += lCurr * u.globeRight.w;
    }

    float wSum = max(0.0001, u.lensW0.x + u.lensW0.y + u.lensW0.z + u.lensW0.w +
                             u.lensW1.x + u.lensW1.y + u.lensW1.z + u.lensW1.w + u.lensW2.x + u.globeRight.w);
    color /= wSum;

    if (u.toggles0.w > 0.5 && u.lensW0.y < 0.85) {
        color = mix(color, mix(vec3(0.85, 0.22, 0.23), vec3(0.95, 0.65, 0.22), clamp(tectS.w + 0.2, 0.0, 1.0)), bEdge * (smoothAA ? 0.66 : 0.58));
    }
    if (showRivers && !needRelief && !needRain && elev > 0.0 && hydro.x > 0.22) {
        color = mix(color, vec3(0.22, 0.74, 0.94), smoothstep(0.22, 0.72, hydro.x) * 0.45);
    }

    // Live disaster visual overlays (Flat & Globe)
    float seisTotal = max(mantle.w, haz.x);
    if (seisTotal > 0.09) {
        float ring = 0.55 + 0.45 * sin(seisTotal * 22.0 - tSec * 12.0);
        color += vec3(1.0, 0.34, 0.22) * clamp(seisTotal, 0.0, 1.2) * 0.52 * ring * (0.65 + 0.35 * sin(tSec * 14.0));
    }
    if (haz.y > 0.08 && elev < 0.35) {
        float crest = smoothstep(0.08, 0.85, haz.y);
        color = mix(color, vec3(0.72, 0.93, 1.0), crest * 0.76);
    }
    if (haz.z > 0.14) {
        float spiral = smoothstep(0.14, 0.90, haz.z);
        color = mix(color, vec3(0.84, 0.92, 1.0), spiral * 0.42);
    }
    if (haz.w > 0.12) {
        color += lavaCol * clamp(haz.w, 0.0, 1.2) * 0.85 * flicker;
    }

    if (showCurr && elev < -0.02) {
        vec2 cScale = vec2(36.0, 18.0);
        vec2 cId = floor(uv * cScale);
        vec2 cUV = fract(uv * cScale) - 0.5;
        vec2 cCenter = (cId + 0.5) / cScale;
        vec4 cv = texture(texOcean, cCenter);
        float sp = length(cv.xy);
        if (sp > 0.06) {
            vec2 dir = cv.xy / sp;
            vec2 perp = vec2(-dir.y, dir.x);
            float along = dot(cUV, dir);
            float across = abs(dot(cUV, perp));
            float len = min(0.38, sp * 0.44);
            float pulse = fract(along * 1.4 - tSec * 0.8);
            float shaft = (along > -len && along < len && across < 0.036) ? 1.0 : 0.0;
            float head = (along > len * 0.40 && along < len && across < (len - along) * 0.62) ? 1.0 : 0.0;
            if (max(shaft, head) > 0.5) {
                vec3 curCol = (cv.z >= 0.0) ? vec3(0.98, 0.72, 0.36) : vec3(0.40, 0.92, 1.00);
                color = mix(color, curCol, 0.58 + 0.25 * pulse);
            }
        }
    }
    if (u.toggles0.z > 0.5) {
        vec2 cellScale = vec2(44.0, 22.0);
        vec2 cellId = floor(uv * cellScale);
        vec2 cellUV = fract(uv * cellScale) - 0.5;
        vec2 cellCenter = (cellId + 0.5) / cellScale;
        vec2 wv = blendWth ? mix(texture(texAtmoPrev, cellCenter).xy, texture(texAtmoCurr, cellCenter).xy, aWth)
                           : texture(texAtmoCurr, cellCenter).xy;
        float sp = length(wv);
        if (sp > 0.08) {
            vec2 dir = wv / sp;
            vec2 perp = vec2(-dir.y, dir.x);
            float along = dot(cellUV, dir);
            float across = abs(dot(cellUV, perp));
            float len = min(0.36, sp * 0.38);
            float shaft = (along > -len && along < len && across < 0.032) ? 1.0 : 0.0;
            float head = (along > len * 0.45 && along < len && across < (len - along) * 0.55) ? 1.0 : 0.0;
            color = mix(color, vec3(0.88, 0.96, 1.0), max(shaft, head) * 0.72);
        }
    }
    if (u.toggles1.x > 0.5) {
        float gx = abs(fract(uv.x * 12.0) - 0.5);
        float gy = abs(fract(uv.y * 6.0) - 0.5);
        float gMask = smoothAA
            ? max(1.0 - smoothstep(0.004, 0.004 + max(fwidth(uv.x * 12.0), 0.002) * 1.4, gx),
                  1.0 - smoothstep(0.006, 0.006 + max(fwidth(uv.y * 6.0), 0.002) * 1.4, gy))
            : ((gx < 0.006 || gy < 0.008) ? 1.0 : 0.0);
        color = mix(color, vec3(0.65, 0.80, 0.92), gMask * 0.25);
        if (abs(uv.y - 0.5) < 0.0016) color = mix(color, vec3(0.95, 0.72, 0.30), 0.38);
    }
    if (u.toggles1.y > 0.5) {
        vec2 sA = vec2(u.toggles1.z, u.toggles1.w);
        vec2 sB = vec2(u.sliceBrush.x, u.sliceBrush.y);
        float dLine = distToSegmentWrap(uv, sA, sB);
        float aa = max(0.0012, 0.0028 / u.cam.z);
        if (dLine < aa * 2.2) color = mix(color, vec3(0.05, 0.08, 0.12), smoothstep(aa * 2.2, aa * 1.1, dLine) * 0.75);
        if (dLine < aa * 1.1) color = mix(color, vec3(0.302, 0.769, 0.878), 0.92);
        float dA = sphereWrapDist(uv, sA);
        float dB = sphereWrapDist(uv, sB);
        float rPt = max(0.008, 0.014 / u.cam.z);
        if (dA < rPt || dB < rPt) {
            float d = min(dA, dB);
            vec3 ptCol = (dA < dB) ? vec3(0.941, 0.659, 0.235) : vec3(0.302, 0.769, 0.878);
            color = (d > rPt * 0.62) ? mix(color, vec3(0.05, 0.08, 0.12), 0.88) : ptCol;
        }
    }
    if (u.brushMeta.y > 0.5) {
        vec2 bp = u.sliceBrush.zw;
        float dist = sphereWrapDist(uv, bp);
        float thickness = max(0.0018, 0.0032 / u.cam.z);
        if (abs(dist - u.brushMeta.x) < thickness) {
            color = mix(color, (u.brushMeta.z > 0.5) ? vec3(0.96, 0.70, 0.25) : vec3(0.90, 0.95, 1.0), 0.88);
        }
    }

    if (isGlobe) {
        color = color * globeSunShade + vec3(0.20, 0.56, 0.88) * (globeLimb * 0.65);
    }

    float vig = length(vScreenUV - 0.5);
    color *= (1.0 - smoothstep(0.55, 0.92, vig) * 0.16);
    fragColor = vec4(clamp(color, 0.0, 1.0), 1.0);
}
)GLSL";

// ==============================================================================
// 10. Slice vertex + fragment (GLSL 430 core)
// ==============================================================================
inline constexpr const char* kSliceVert = R"GLSL(#version 430 core
layout(location = 0) out vec2 vLocalUV;

layout(std140, binding = 1) uniform SliceRect {
    vec4 rect;
    vec4 viewport;
} v;

void main() {
    vec2 corners[6] = vec2[6](
        vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0),
        vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0)
    );
    vec2 c = corners[gl_VertexID];
    vLocalUV = c;
    vec2 px = v.rect.xy + c * v.rect.zw;
    vec2 ndc = (px / max(v.viewport.xy, vec2(1.0))) * 2.0 - 1.0;
    ndc.y = -ndc.y;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)GLSL";

inline constexpr const char* kSliceFrag = R"GLSL(#version 430 core
layout(location = 0) in vec2 vLocalUV;
layout(location = 0) out vec4 fragColor;

struct SliceColumn {
    vec4 crust;
    vec4 tect;
    vec4 mantle;
    vec4 climate;
};

layout(std430, binding = 1) readonly buffer SliceBuffer {
    SliceColumn cols[];
} sliceBuf;

layout(std140, binding = 0) uniform SliceUniforms {
    vec4 rect;
    vec4 params;
    vec4 viewInfo;
} u;

SliceColumn fetchSample(float t) {
    float f = clamp(t, 0.0, 1.0) * (u.viewInfo.z - 1.0);
    int i0 = int(floor(f));
    int i1 = min(int(u.viewInfo.z) - 1, i0 + 1);
    float w = fract(f);
    SliceColumn a = sliceBuf.cols[i0];
    SliceColumn b = sliceBuf.cols[i1];
    SliceColumn o;
    o.crust   = mix(a.crust,   b.crust,   w);
    o.tect    = mix(a.tect,    b.tect,    w);
    o.mantle  = mix(a.mantle,  b.mantle,  w);
    o.climate = mix(a.climate, b.climate, w);
    return o;
}

void main() {
    float x = vLocalUV.x;
    float y = vLocalUV.y;
    float depthKm = mix(14.0, -120.0, y);

    SliceColumn col = fetchSample(x);
    float elev = col.crust.w - u.params.x;
    float tSec = u.params.y;
    float contThick = col.crust.x;
    float oceanThick = col.crust.y;
    float sedDepth = col.crust.z;
    float magma = col.tect.w;
    float stress = col.tect.y;
    float mHeat = col.mantle.x;
    float precip = col.climate.y;
    float ice = col.climate.z;
    float cloud = col.climate.w;

    float iceTop = elev + ice * 2.2;
    float sedBottom = elev - sedDepth * 1.4;
    float mohoDepth = (contThick > 4.0) ? (elev - contThick * 1.08) : (elev - oceanThick * 1.35);

    vec3 outCol;
    if (depthKm > max(0.0, iceTop)) {
        outCol = mix(vec3(0.11, 0.19, 0.28), vec3(0.04, 0.08, 0.13), clamp(depthKm / 14.0, 0.0, 1.0));
        if (cloud > 0.15 && depthKm > 5.5 && depthKm < 12.2) {
            float band = sin((depthKm - 5.5) / 6.7 * 3.14159);
            outCol = mix(outCol, vec3(0.84, 0.90, 0.95), smoothstep(0.15, 0.85, cloud) * band * 0.72);
        }
        if (precip > 0.25 && depthKm < 7.0) {
            float streak = sin(x * 380.0 + depthKm * 3.5 + tSec * 9.0) * 0.5 + 0.5;
            outCol = mix(outCol, vec3(0.42, 0.72, 0.92), smoothstep(0.7, 1.0, streak) * precip * 0.45);
        }
    } else if (elev < 0.0 && depthKm <= 0.0 && depthKm > elev) {
        float wt = clamp(-depthKm / max(0.5, -elev), 0.0, 1.0);
        outCol = mix(vec3(0.18, 0.55, 0.69), vec3(0.04, 0.14, 0.26), pow(wt, 0.7));
        if (depthKm > -0.8) outCol = mix(outCol, vec3(0.52, 0.82, 0.90), 0.35);
    } else if (ice > 0.1 && depthKm <= iceTop && depthKm > elev) {
        float it = smoothstep(elev, iceTop, depthKm);
        outCol = mix(vec3(0.58, 0.78, 0.92), vec3(0.95, 0.98, 1.00), it);
    } else if (sedDepth > 0.05 && depthKm <= elev && depthKm > sedBottom) {
        float bed = fract(depthKm * 1.4 + x * 4.0);
        float stripe = sin(depthKm * 4.5 + x * 18.0) * 0.5 + 0.5;
        vec3 sandstone = mix(vec3(0.70, 0.56, 0.36), vec3(0.52, 0.40, 0.26), step(0.45, bed));
        outCol = mix(sandstone, vec3(0.38, 0.30, 0.24), stripe * 0.35);
    } else if (depthKm <= elev && depthKm > mohoDepth) {
        float cT = clamp((elev - depthKm) / max(1.0, elev - mohoDepth), 0.0, 1.0);
        if (contThick >= 4.0) {
            vec3 topC = (elev < 0.0) ? vec3(0.38, 0.50, 0.54) : vec3(0.54, 0.48, 0.42);
            vec3 botC = (elev < 0.0) ? vec3(0.24, 0.32, 0.36) : vec3(0.36, 0.29, 0.26);
            outCol = mix(topC, botC, cT) * (0.92 + 0.14 * (sin(depthKm * 0.48 + x * 9.0) * 0.5 + 0.5));
        } else {
            outCol = mix(vec3(0.18, 0.22, 0.27), vec3(0.10, 0.13, 0.17), cT);
        }
        if (stress > 0.35 && abs(sin(x * 160.0 + depthKm * 0.6)) > 0.94) {
            outCol = mix(outCol, vec3(0.92, 0.26, 0.24), stress * 0.8);
        }
    } else {
        float mt = clamp((-depthKm - 20.0) / 100.0, 0.0, 1.0);
        float convWave = sin(x * 24.0 + depthKm * 0.11 - tSec * 0.6) * 0.5 + 0.5;
        vec3 astheno = mix(vec3(0.56, 0.16, 0.08), vec3(0.82, 0.30, 0.10), mt * 0.7 + convWave * 0.3);
        outCol = mix(vec3(0.24, 0.16, 0.14), astheno, smoothstep(0.0, 0.55, mt));
        for (int s = -8; s <= 8; ++s) {
            float sx = x + float(s) * 0.012;
            if (sx < 0.0 || sx > 1.0) continue;
            SliceColumn sc = fetchSample(sx);
            if (sc.tect.z < -0.22 && abs(depthKm - (-10.0 - float(abs(s)) * 9.5)) < 5.5) {
                outCol = mix(outCol, vec3(0.13, 0.22, 0.30), 0.72 * clamp(-sc.tect.z, 0.0, 1.0));
            }
        }
        if (mHeat > 0.35) outCol = mix(outCol, vec3(1.0, 0.58, 0.16), smoothstep(0.35, 1.0, mHeat) * (0.45 + 0.55 * mt) * 0.8);
    }

    if (magma > 0.25 && depthKm < elev + 0.4) {
        float glow = smoothstep(0.25, 0.95, magma) * (0.85 + 0.15 * sin(tSec * 6.0 + depthKm * 0.25));
        float conduitFade = smoothstep(0.0, 1.0, (0.22 + clamp(magma, 0.0, 1.2) * 0.4) * 2.0) * smoothstep(-115.0, -25.0, depthKm);
        outCol = mix(outCol, mix(vec3(0.95, 0.32, 0.10), vec3(1.0, 0.78, 0.26), glow * 0.8), glow * 0.65 * max(0.35, conduitFade));
    }
    if (abs(depthKm - mohoDepth) < 0.75) outCol = mix(outCol, vec3(0.86, 0.68, 0.42), 0.55);
    if (abs(depthKm) < 0.45 && elev > 0.0) outCol = mix(outCol, vec3(0.30, 0.77, 0.88), step(0.5, fract(x * 80.0)) * 0.35);
    float gridY = abs(mod(-depthKm, 25.0));
    if (depthKm < -5.0 && (gridY < 0.45 || gridY > 24.55)) outCol = mix(outCol, vec3(0.85, 0.92, 0.98), 0.16);
    vec2 pxPos = vLocalUV * u.rect.zw;
    if (pxPos.x < 1.0 || pxPos.x > u.rect.z - 1.0 || pxPos.y < 1.0 || pxPos.y > u.rect.w - 1.0) outCol = vec3(0.165, 0.224, 0.278);

    fragColor = vec4(clamp(outCol, 0.0, 1.0), 0.96);
}
)GLSL";

// ==============================================================================
// 11. HUD vertex + fragment (GLSL 430 core)
// ==============================================================================
inline constexpr const char* kHudVert = R"GLSL(#version 430 core
layout(location = 0) in vec2 inPos;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec4 inColor;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColor;

layout(std140, binding = 0) uniform HudUniforms {
    vec4 viewSize;
} u;

void main() {
    vUV = inUV;
    vColor = inColor;
    vec2 ndc = (inPos / max(u.viewSize.xy, vec2(1.0))) * 2.0 - 1.0;
    ndc.y = -ndc.y;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)GLSL";

inline constexpr const char* kHudFrag = R"GLSL(#version 430 core
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 fragColor;

layout(binding = 0) uniform sampler2D fontAtlas;

void main() {
    float dist = texture(fontAtlas, vUV).a;
    float edgeW = clamp(fwidth(dist) * 0.72, 0.015, 0.24);
    float alpha = (dist >= 0.995) ? 1.0 : smoothstep(0.5 - edgeW, 0.5 + edgeW, dist);
    fragColor = vec4(vColor.rgb, vColor.a * alpha);
}
)GLSL";

} // namespace lithos::gl::shaders
