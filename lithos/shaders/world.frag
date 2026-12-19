#version 450

layout(location = 0) in vec2 vScreenUV;
layout(location = 0) out vec4 fragColor;

struct Plate {
    vec4 seedVel;
    vec4 phys;
    vec4 colorType;
};

// Set 2: Fragment read-only resources (samplers 0..11, then storage buffer 12)
layout(set = 2, binding = 0) uniform sampler2D texCrustPrev;
layout(set = 2, binding = 1) uniform sampler2D texCrustCurr;
layout(set = 2, binding = 2) uniform sampler2D texTectPrev;
layout(set = 2, binding = 3) uniform sampler2D texTectCurr;
layout(set = 2, binding = 4) uniform sampler2D texMantle;
layout(set = 2, binding = 5) uniform sampler2D texAtmoPrev;
layout(set = 2, binding = 6) uniform sampler2D texAtmoCurr;
layout(set = 2, binding = 7) uniform sampler2D texClimatePrev;
layout(set = 2, binding = 8) uniform sampler2D texClimateCurr;
layout(set = 2, binding = 9) uniform sampler2D texCloudPrev;
layout(set = 2, binding = 10) uniform sampler2D texCloudCurr;
layout(set = 2, binding = 11) uniform sampler2D texNormalBiome;

layout(set = 2, binding = 12, std430) readonly buffer PlateBuffer {
    Plate plates[];
} plateBuf;

// Set 3: Fragment uniform buffer (matches WorldRenderUniforms = 144 bytes)
layout(set = 3, binding = 0, std140) uniform WorldUniforms {
    vec4 cam;          // x=centerU, y=centerV, z=zoom, w=aspect
    vec4 interp;       // x=geoAlpha, y=weatherAlpha, z=seaLevelOffset, w=timeSec
    vec4 sunGrid;      // xyz=sunDir, w=gridW
    vec4 toggles0;     // x=gridH, y=showClouds, z=showWindArrows, w=showBoundaries
    vec4 toggles1;     // x=showGrid, y=sliceActive, z=sliceStartU, w=sliceStartV
    vec4 sliceBrush;   // x=sliceEndU, y=sliceEndV, z=brushU, w=brushV
    vec4 brushMeta;    // x=brushRadius, y=brushVisible, z=brushActive, w=pad
    vec4 lensW0;       // Relief, Tectonics, Elevation, Temp
    vec4 lensW1;       // Moisture, Wind, Crust, Volcanism
} u;

const float PI = 3.14159265359;

ivec2 wrapTex(ivec2 p, int W, int H) {
    int x = p.x % W;
    if (x < 0) x += W;
    int y = clamp(p.y, 0, H - 1);
    return ivec2(x, y);
}

// Guaranteed Vulkan-portable wraparound bilinear sampling via texelFetch
vec4 sampleWrapBilinear(sampler2D tex, vec2 uv, int W, int H) {
    vec2 p = vec2(uv.x * float(W) - 0.5, uv.y * float(H) - 0.5);
    ivec2 i0 = ivec2(floor(p));
    vec2 f = fract(p);
    vec4 a = texelFetch(tex, wrapTex(i0, W, H), 0);
    vec4 b = texelFetch(tex, wrapTex(i0 + ivec2(1, 0), W, H), 0);
    vec4 c = texelFetch(tex, wrapTex(i0 + ivec2(0, 1), W, H), 0);
    vec4 d = texelFetch(tex, wrapTex(i0 + ivec2(1, 1), W, H), 0);
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

vec4 sampleWrapNearest(sampler2D tex, vec2 uv, int W, int H) {
    ivec2 c = wrapTex(ivec2(floor(vec2(uv.x * float(W), uv.y * float(H)))), W, H);
    return texelFetch(tex, c, 0);
}

vec3 biomeColor(float elev, float temp, float precip, float ice, float river, float seedVar) {
    // Rich cartographic palette matching Lithos design tokens
    if (elev < 0.0) {
        float depth = clamp(-elev / 8.0, 0.0, 1.0);
        vec3 shallow = vec3(0.235, 0.561, 0.639); // #3C8FA3
        vec3 shelf   = vec3(0.122, 0.357, 0.471); // #1F5B78
        vec3 abyss   = vec3(0.035, 0.102, 0.180); // #091A2E
        vec3 c = (depth < 0.22) ? mix(shallow, shelf, depth / 0.22)
                                : mix(shelf, abyss, pow((depth - 0.22) / 0.78, 0.72));
        // Subtle shallow coastal foam tint
        c = mix(vec3(0.42, 0.74, 0.79), c, smoothstep(0.0, 0.14, -elev));
        if (ice > 0.35) {
            c = mix(c, vec3(0.84, 0.91, 0.95), smoothstep(0.35, 0.78, ice));
        }
        return c;
    }

    vec3 coastalOlive = vec3(0.365, 0.478, 0.278); // #5D7A47
    vec3 tempForest   = vec3(0.208, 0.369, 0.231); // #355E3B
    vec3 rainforest   = vec3(0.118, 0.302, 0.212); // #1E4D36
    vec3 boreal       = vec3(0.195, 0.295, 0.245);
    vec3 grassland    = vec3(0.470, 0.560, 0.300);
    vec3 savanna      = vec3(0.585, 0.545, 0.290);
    vec3 desert       = vec3(0.769, 0.643, 0.420); // #C4A46B
    vec3 tundra       = vec3(0.435, 0.455, 0.385);
    vec3 alpine       = vec3(0.431, 0.424, 0.408); // #6E6C68
    vec3 snow         = vec3(0.918, 0.949, 0.969); // #EAF2F7

    // Smooth continuous biome blending
    float moist = clamp(precip + (river * 0.25), 0.0, 1.0);
    vec3 warm = mix(desert, mix(savanna, rainforest, smoothstep(0.32, 0.72, moist)), smoothstep(0.14, 0.42, moist));
    vec3 mid  = mix(desert * 0.92, mix(grassland, tempForest, smoothstep(0.32, 0.68, moist)), smoothstep(0.12, 0.34, moist));
    vec3 cold = mix(tundra, boreal, smoothstep(0.22, 0.52, moist));

    vec3 col = mix(cold, mid, smoothstep(3.0, 12.0, temp));
    col = mix(col, warm, smoothstep(16.0, 26.0, temp));

    // Gentle lush lowlands near sea level
    col = mix(coastalOlive * 0.9 + col * 0.1, col, smoothstep(0.0, 0.35, elev));
    // Subtle micro-variation
    col *= (0.94 + 0.12 * seedVar);

    // Alpine rock & high snowline
    col = mix(col, alpine, smoothstep(2.4, 4.1, elev));
    float snowMask = max(smoothstep(0.25, 0.75, ice), smoothstep(3.6, 5.4, elev) * smoothstep(6.0, -4.0, temp));
    col = mix(col, snow, snowMask);

    // Crisp river channels
    if (river > 0.22) {
        vec3 riverCol = vec3(0.18, 0.47, 0.64);
        col = mix(col, riverCol, smoothstep(0.22, 0.65, river) * (1.0 - snowMask * 0.75));
    }

    return col;
}

vec3 heatmapTemp(float tC) {
    float n = clamp((tC + 40.0) / 85.0, 0.0, 1.0);
    vec3 c0 = vec3(0.12, 0.18, 0.55); // freezing indigo
    vec3 c1 = vec3(0.15, 0.62, 0.85); // cold cyan
    vec3 c2 = vec3(0.28, 0.78, 0.42); // temperate green
    vec3 c3 = vec3(0.95, 0.78, 0.22); // warm gold
    vec3 c4 = vec3(0.88, 0.20, 0.16); // hot crimson
    if (n < 0.25) return mix(c0, c1, n / 0.25);
    if (n < 0.50) return mix(c1, c2, (n - 0.25) / 0.25);
    if (n < 0.75) return mix(c2, c3, (n - 0.50) / 0.25);
    return mix(c3, c4, (n - 0.75) / 0.25);
}

vec3 heatmapRain(float p) {
    float n = clamp(p, 0.0, 1.0);
    vec3 dry = vec3(0.76, 0.63, 0.39);
    vec3 mid = vec3(0.25, 0.66, 0.58);
    vec3 wet = vec3(0.08, 0.28, 0.72);
    return (n < 0.45) ? mix(dry, mid, n / 0.45) : mix(mid, wet, (n - 0.45) / 0.55);
}

vec3 heatmapElev(float elev) {
    if (elev < 0.0) {
        float d = clamp(-elev / 8.5, 0.0, 1.0);
        return mix(vec3(0.32, 0.72, 0.82), vec3(0.04, 0.09, 0.22), pow(d, 0.75));
    }
    float h = clamp(elev / 7.5, 0.0, 1.0);
    if (h < 0.25) return mix(vec3(0.22, 0.56, 0.29), vec3(0.74, 0.72, 0.36), h / 0.25);
    if (h < 0.60) return mix(vec3(0.74, 0.72, 0.36), vec3(0.55, 0.34, 0.22), (h - 0.25) / 0.35);
    return mix(vec3(0.55, 0.34, 0.22), vec3(0.95, 0.96, 0.98), (h - 0.60) / 0.40);
}

float signedDeltaU(float a, float b) {
    float d = a - b;
    d -= floor(d + 0.5);
    return d;
}

float distToSegmentWrap(vec2 p, vec2 a, vec2 b) {
    float dbx = signedDeltaU(b.x, a.x);
    vec2 ab = vec2(dbx * 2.0, b.y - a.y);
    float dpx = signedDeltaU(p.x, a.x);
    vec2 ap = vec2(dpx * 2.0, p.y - a.y);
    float t = clamp(dot(ap, ab) / max(dot(ab, ab), 1e-6), 0.0, 1.0);
    vec2 proj = ab * t;
    return length(ap - proj);
}

void main() {
    int W = int(u.sunGrid.w);
    int H = int(u.toggles0.x);

    // Camera mapping (matches Camera::screenToUV in Camera.hpp)
    float aspect = max(0.1, u.cam.w);
    float spanU = 1.0 / u.cam.z;
    float spanV = spanU * (2.0 / aspect);
    vec2 ndc = vScreenUV * 2.0 - 1.0;
    float mapU = fract(u.cam.x + ndc.x * 0.5 * spanU + 1.0);
    float mapV = u.cam.y + ndc.y * 0.5 * spanV;

    // Deep space background beyond ±90° poles
    if (mapV < 0.0 || mapV > 1.0) {
        float poleEdge = min(abs(mapV), abs(mapV - 1.0));
        vec3 space = mix(vec3(0.055, 0.095, 0.145), vec3(0.015, 0.025, 0.042), smoothstep(0.0, 0.18, poleEdge));
        fragColor = vec4(space, 1.0);
        return;
    }

    vec2 uv = vec2(mapU, mapV);
    float aGeo = clamp(u.interp.x, 0.0, 1.0);
    float aWth = clamp(u.interp.y, 0.0, 1.0);
    float seaLevel = u.interp.z;
    float tSec = u.interp.w;

    // Temporally interpolated state sampling (hardware 1-tap bilinear on continuous fields)
    bool blendGeo = (aGeo < 0.999);
    bool blendWth = (aWth < 0.999);
    vec4 crust   = blendGeo ? mix(texture(texCrustPrev, uv), texture(texCrustCurr, uv), aGeo) : texture(texCrustCurr, uv);
    vec4 tectN   = sampleWrapNearest(texTectCurr, uv, W, H);
    vec4 tectS   = blendGeo ? mix(sampleWrapBilinear(texTectPrev, uv, W, H), sampleWrapBilinear(texTectCurr, uv, W, H), aGeo)
                            : sampleWrapBilinear(texTectCurr, uv, W, H);
    vec4 mantle  = texture(texMantle, uv);
    vec4 atmo    = blendWth ? mix(texture(texAtmoPrev, uv), texture(texAtmoCurr, uv), aWth) : texture(texAtmoCurr, uv);
    vec4 clim    = blendWth ? mix(texture(texClimatePrev, uv), texture(texClimateCurr, uv), aWth) : texture(texClimateCurr, uv);
    vec2 cloud   = blendWth ? mix(texture(texCloudPrev, uv).xy, texture(texCloudCurr, uv).xy, aWth) : texture(texCloudCurr, uv).xy;
    vec4 normBio = texture(texNormalBiome, uv);

    float elev = crust.w - seaLevel;
    vec3 normal = normalize(vec3(normBio.xy, max(0.08, normBio.z)));
    vec3 sunDir = normalize(u.sunGrid.xyz);

    // Directional hillshading with subtle ocean specular sheen
    float ndl = clamp(dot(normal, sunDir), 0.0, 1.0);
    float shade = (elev < 0.0) ? (0.80 + 0.28 * ndl) : (0.42 + 0.72 * ndl);

    // Plate ID & crisp boundary detection
    int pid = int(clamp(round(tectN.x), 0.0, 31.0));
    float bEdge = 0.0;
    bool needBoundary = (u.lensW0.y > 0.005) || (u.toggles0.w > 0.5 && u.lensW0.y < 0.85);
    if (needBoundary) {
        float pxU = 1.5 / float(W);
        float pxV = 1.5 / float(H);
        if (int(round(sampleWrapNearest(texTectCurr, vec2(fract(uv.x + pxU), uv.y), W, H).x)) != pid ||
            int(round(sampleWrapNearest(texTectCurr, vec2(uv.x, min(0.999, uv.y + pxV)), W, H).x)) != pid) {
            bEdge = 1.0;
        }
    }

    // ------------------------------------------------------------------
    // Compute only active diagnostic lenses (major fragment ALU savings)
    // ------------------------------------------------------------------
    vec3 lavaCol = mix(vec3(0.910, 0.365, 0.165), vec3(1.0, 0.682, 0.259), clamp(smoothstep(0.32, 1.0, tectS.w), 0.0, 1.0));
    float flicker = 0.85 + 0.15 * sin(tSec * 7.0 + uv.x * 120.0 + uv.y * 80.0);

    vec3 lRelief = vec3(0.0);
    if (u.lensW0.x > 0.005) {
        float seedVar = fract(sin(dot(floor(uv * 256.0), vec2(12.9898, 78.233))) * 43758.5453);
        lRelief = biomeColor(elev, clim.x, clim.y, clim.z, clim.w, seedVar) * shade;

        if (elev < 0.0 && clim.z < 0.4) {
            vec3 halfVec = normalize(sunDir + vec3(0.0, 0.0, 1.0));
            float spec = pow(max(dot(normal, halfVec), 0.0), 32.0);
            lRelief += vec3(0.18, 0.25, 0.30) * spec * (1.0 - clim.z);
        }

        float magmaGlow = smoothstep(0.32, 1.0, tectS.w);
        lRelief += lavaCol * magmaGlow * 0.42 * flicker;

        if (u.toggles0.y > 0.5) {
            vec2 shadowUV = vec2(fract(uv.x - 0.004 + 1.0), clamp(uv.y - 0.004, 0.001, 0.999));
            vec2 shCld = blendWth ? mix(texture(texCloudPrev, shadowUV).xy, texture(texCloudCurr, shadowUV).xy, aWth)
                                  : texture(texCloudCurr, shadowUV).xy;
            float shDensity = clamp(shCld.x * 0.72 + shCld.y * 0.42, 0.0, 1.0);
            lRelief *= (1.0 - shDensity * 0.30);

            float cDensity = clamp(cloud.x * 0.76 + cloud.y * 0.55, 0.0, 0.94);
            vec3 cloudWhite = mix(vec3(0.79, 0.84, 0.90), vec3(0.953, 0.969, 0.984), ndl * 0.65 + 0.35);
            lRelief = mix(lRelief, cloudWhite, smoothstep(0.18, 0.92, cDensity) * 0.74);
        }
    }

    vec3 lTect = vec3(0.0);
    if (u.lensW0.y > 0.005) {
        vec3 plateTint = plateBuf.plates[pid].colorType.rgb;
        lTect = mix(plateTint * (0.62 + 0.42 * ndl), vec3(0.08, 0.11, 0.15), (elev < 0.0) ? 0.25 : 0.0);
        lTect = mix(lTect, vec3(0.85, 0.22, 0.22), clamp(tectS.y * 0.85, 0.0, 1.0));
        lTect = mix(lTect, vec3(0.96, 0.75, 0.22), clamp(bEdge * 0.85, 0.0, 1.0));
        if (tectS.z < -0.15) lTect = mix(lTect, vec3(0.22, 0.78, 0.95), clamp(-tectS.z, 0.0, 1.0) * 0.6);
    }

    vec3 lElev = vec3(0.0);
    if (u.lensW0.z > 0.005) {
        lElev = heatmapElev(elev) * (0.72 + 0.38 * ndl);
        float contour = abs(fract(elev * 1.25) - 0.5);
        if (contour < 0.04) lElev *= 0.82;
        if (abs(elev) < 0.06) lElev = vec3(0.96, 0.98, 1.0);
    }

    vec3 lTemp = vec3(0.0);
    if (u.lensW0.w > 0.005) {
        lTemp = heatmapTemp(clim.x) * (0.78 + 0.28 * ndl);
        if (abs(elev) < 0.05) lTemp = mix(lTemp, vec3(0.08), 0.55);
    }

    vec3 lRain = vec3(0.0);
    if (u.lensW1.x > 0.005) {
        lRain = heatmapRain(clim.y) * (0.76 + 0.28 * ndl);
        if (abs(elev) < 0.05) lRain = mix(lRain, vec3(0.06, 0.12, 0.18), 0.6);
    }

    vec3 lWind = vec3(0.0);
    if (u.lensW1.y > 0.005) {
        float wSpd = clamp(length(atmo.xy) / 1.1, 0.0, 1.0);
        lWind = mix(vec3(0.08, 0.16, 0.28), vec3(0.18, 0.78, 0.86), wSpd);
        lWind = mix(lWind, vec3(0.98, 0.84, 0.28), smoothstep(0.55, 0.95, wSpd));
        float iso = abs(fract(atmo.z * 14.0) - 0.5);
        if (iso < 0.045) lWind = mix(lWind, vec3(1.0), 0.42);
        if (abs(elev) < 0.05) lWind = mix(lWind, vec3(0.95), 0.35);
    }

    vec3 lCrust = vec3(0.0);
    if (u.lensW1.z > 0.005) {
        lCrust = (crust.x > 4.0)
            ? mix(vec3(0.32, 0.24, 0.18), vec3(0.96, 0.78, 0.42), clamp((crust.x - 15.0) / 50.0, 0.0, 1.0))
            : mix(vec3(0.94, 0.38, 0.18), vec3(0.08, 0.22, 0.52), clamp(mantle.z, 0.0, 1.0));
        lCrust *= (0.76 + 0.30 * ndl);
    }

    vec3 lMagma = vec3(0.0);
    if (u.lensW1.w > 0.005) {
        lMagma = vec3(0.05, 0.06, 0.09) + heatmapTemp((mantle.x - 0.15) * 90.0 - 25.0) * (0.28 + 0.72 * clamp(mantle.x, 0.0, 1.0));
        lMagma += lavaCol * clamp(tectS.w * 1.15, 0.0, 1.3) * flicker;
        lMagma += vec3(0.95, 0.95, 1.0) * clamp(mantle.w, 0.0, 1.0) * 0.75;
    }

    // Cross-fade all lens weights smoothly
    float wSum = max(0.0001,
        u.lensW0.x + u.lensW0.y + u.lensW0.z + u.lensW0.w +
        u.lensW1.x + u.lensW1.y + u.lensW1.z + u.lensW1.w);
    vec3 color = (
        lRelief * u.lensW0.x +
        lTect   * u.lensW0.y +
        lElev   * u.lensW0.z +
        lTemp   * u.lensW0.w +
        lRain   * u.lensW1.x +
        lWind   * u.lensW1.y +
        lCrust  * u.lensW1.z +
        lMagma  * u.lensW1.w
    ) / wSum;

    // ------------------------------------------------------------------
    // Subtle Overlays
    // ------------------------------------------------------------------
    // Plate boundary overlay
    if (u.toggles0.w > 0.5 && u.lensW0.y < 0.85) {
        vec3 bCol = mix(vec3(0.85, 0.22, 0.23), vec3(0.95, 0.65, 0.22), clamp(tectS.w + 0.2, 0.0, 1.0));
        color = mix(color, bCol, bEdge * 0.58);
    }

    // Active earthquake pulse ring glow
    if (mantle.w > 0.08) {
        float pulse = 0.65 + 0.35 * sin(tSec * 14.0);
        color += vec3(1.0, 0.32, 0.20) * mantle.w * 0.55 * pulse;
    }

    // Animated wind vector arrow glyphs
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

    // Latitude / longitude graticule grid
    if (u.toggles1.x > 0.5) {
        float gx = abs(fract(uv.x * 12.0) - 0.5);
        float gy = abs(fract(uv.y * 6.0) - 0.5);
        float gMask = (gx < 0.006 || gy < 0.008) ? 1.0 : 0.0;
        color = mix(color, vec3(0.65, 0.80, 0.92), gMask * 0.25);
        // Equator subtle accent
        if (abs(uv.y - 0.5) < 0.0016) {
            color = mix(color, vec3(0.95, 0.72, 0.30), 0.38);
        }
    }

    // Cross-section slice transect line & draggable endpoint markers
    if (u.toggles1.y > 0.5) {
        vec2 sA = vec2(u.toggles1.z, u.toggles1.w);
        vec2 sB = vec2(u.sliceBrush.x, u.sliceBrush.y);
        float dLine = distToSegmentWrap(uv, sA, sB);
        float aa = max(0.0012, 0.0028 / u.cam.z);
        if (dLine < aa * 2.2) {
            color = mix(color, vec3(0.05, 0.08, 0.12), smoothstep(aa * 2.2, aa * 1.1, dLine) * 0.75);
        }
        if (dLine < aa * 1.1) {
            color = mix(color, vec3(0.302, 0.769, 0.878), 0.92); // #4DC4E0 cyan transect
        }
        float dA = length(vec2(signedDeltaU(uv.x, sA.x) * 2.0, uv.y - sA.y));
        float dB = length(vec2(signedDeltaU(uv.x, sB.x) * 2.0, uv.y - sB.y));
        float rPt = max(0.008, 0.014 / u.cam.z);
        if (dA < rPt || dB < rPt) {
            float d = min(dA, dB);
            vec3 ptCol = (dA < dB) ? vec3(0.941, 0.659, 0.235) : vec3(0.302, 0.769, 0.878);
            if (d > rPt * 0.62) color = mix(color, vec3(0.05, 0.08, 0.12), 0.88);
            else color = ptCol;
        }
    }

    // World-space wraparound brush ring cursor
    if (u.brushMeta.y > 0.5) {
        vec2 bp = u.sliceBrush.zw;
        float dist = length(vec2(signedDeltaU(uv.x, bp.x) * 2.0, uv.y - bp.y));
        float r = u.brushMeta.x;
        float thickness = max(0.0018, 0.0032 / u.cam.z);
        if (abs(dist - r) < thickness) {
            vec3 ringCol = (u.brushMeta.z > 0.5) ? vec3(0.96, 0.70, 0.25) : vec3(0.90, 0.95, 1.0);
            color = mix(color, ringCol, 0.88);
        }
    }

    // Subtle edge vignette for polished observatory framing
    float vig = length(vScreenUV - 0.5);
    color *= (1.0 - smoothstep(0.55, 0.92, vig) * 0.16);

    fragColor = vec4(clamp(color, 0.0, 1.0), 1.0);
}
