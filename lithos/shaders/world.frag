#version 450

layout(location = 0) in vec2 vScreenUV;
layout(location = 0) out vec4 fragColor;

struct Plate {
    vec4 seedVel;
    vec4 phys;
    vec4 colorType;
};

// Set 2: Fragment read-only resources (samplers 0..13, then storage buffer 14)
layout(set = 2, binding = 0)  uniform sampler2D texCrustPrev;
layout(set = 2, binding = 1)  uniform sampler2D texCrustCurr;
layout(set = 2, binding = 2)  uniform sampler2D texTectPrev;
layout(set = 2, binding = 3)  uniform sampler2D texTectCurr;
layout(set = 2, binding = 4)  uniform sampler2D texMantle;
layout(set = 2, binding = 5)  uniform sampler2D texAtmoPrev;
layout(set = 2, binding = 6)  uniform sampler2D texAtmoCurr;
layout(set = 2, binding = 7)  uniform sampler2D texClimatePrev;
layout(set = 2, binding = 8)  uniform sampler2D texClimateCurr;
layout(set = 2, binding = 9)  uniform sampler2D texCloudPrev;
layout(set = 2, binding = 10) uniform sampler2D texCloudCurr;
layout(set = 2, binding = 11) uniform sampler2D texNormalBiome;
layout(set = 2, binding = 12) uniform sampler2D texFlora;
layout(set = 2, binding = 13) uniform sampler2D texHazard;

layout(set = 2, binding = 14, std430) readonly buffer PlateBuffer {
    Plate plates[];
} plateBuf;

// Set 3: Fragment uniform buffer (matches WorldRenderUniforms = 208 bytes = 13 x vec4)
layout(set = 3, binding = 0, std140) uniform WorldUniforms {
    vec4 cam;
    vec4 interp;
    vec4 sunGrid;
    vec4 toggles0;
    vec4 toggles1;
    vec4 sliceBrush;
    vec4 brushMeta;  // x=radius, y=visible, z=active, w=isGlobe
    vec4 lensW0;     // Relief, Tectonics, Elevation, Temp
    vec4 lensW1;     // Moisture, Wind, Crust, Volcanism
    vec4 lensW2;     // x=Flora, y=globeDist, z=pad, w=pad
    vec4 globeRight;
    vec4 globeUp;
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

vec3 biomeColor(float elev, float temp, float precip, float ice, float river, float seedVar,
                float floraBio, float floraHealth, float ash, float scar) {
    if (elev < 0.0) {
        float depth = clamp(-elev / 8.0, 0.0, 1.0);
        vec3 shallow = vec3(0.235, 0.561, 0.639);
        vec3 shelf   = vec3(0.122, 0.357, 0.471);
        vec3 abyss   = vec3(0.035, 0.102, 0.180);
        vec3 c = (depth < 0.22) ? mix(shallow, shelf, depth / 0.22) : mix(shelf, abyss, pow((depth - 0.22) / 0.78, 0.72));
        c = mix(vec3(0.42, 0.74, 0.79), c, smoothstep(0.0, 0.14, -elev));
        if (ice > 0.35) c = mix(c, vec3(0.84, 0.91, 0.95), smoothstep(0.35, 0.78, ice));
        if (ash > 0.08) c = mix(c, vec3(0.26, 0.25, 0.26), clamp(ash * 0.48, 0.0, 0.55));
        return c;
    }
    vec3 coastalOlive = vec3(0.365, 0.478, 0.278);
    vec3 tempForest   = vec3(0.208, 0.369, 0.231);
    vec3 rainforest   = vec3(0.118, 0.302, 0.212);
    vec3 boreal       = vec3(0.195, 0.295, 0.245);
    vec3 grassland    = vec3(0.470, 0.560, 0.300);
    vec3 savanna      = vec3(0.585, 0.545, 0.290);
    vec3 desert       = vec3(0.769, 0.643, 0.420);
    vec3 tundra       = vec3(0.435, 0.455, 0.385);
    vec3 alpine       = vec3(0.431, 0.424, 0.408);
    vec3 snow         = vec3(0.918, 0.949, 0.969);

    float moist = clamp(precip + (river * 0.25), 0.0, 1.0);
    vec3 warm = mix(desert, mix(savanna, rainforest, smoothstep(0.32, 0.72, moist)), smoothstep(0.14, 0.42, moist));
    vec3 mid  = mix(desert * 0.92, mix(grassland, tempForest, smoothstep(0.32, 0.68, moist)), smoothstep(0.12, 0.34, moist));
    vec3 cold = mix(tundra, boreal, smoothstep(0.22, 0.52, moist));
    vec3 col = mix(cold, mid, smoothstep(3.0, 12.0, temp));
    col = mix(col, warm, smoothstep(16.0, 26.0, temp));
    col = mix(coastalOlive * 0.9 + col * 0.1, col, smoothstep(0.0, 0.35, elev));

    if (floraBio > 0.04) {
        vec3 lush = mix(vec3(0.32, 0.48, 0.20), vec3(0.09, 0.32, 0.14), clamp(floraHealth, 0.0, 1.0));
        col = mix(col, lush, clamp(floraBio * 0.62, 0.0, 0.62));
    }
    col *= (0.94 + 0.12 * seedVar);
    col = mix(col, alpine, smoothstep(2.4, 4.1, elev));
    float snowMask = max(smoothstep(0.25, 0.75, ice), smoothstep(3.6, 5.4, elev) * smoothstep(6.0, -4.0, temp));
    col = mix(col, snow, snowMask);
    if (scar > 0.06) col = mix(col, vec3(0.19, 0.16, 0.14), clamp(scar * 0.72, 0.0, 0.75));
    if (ash > 0.06)  col = mix(col, vec3(0.38, 0.36, 0.35), clamp(ash * 0.78, 0.0, 0.80));
    if (river > 0.22) col = mix(col, vec3(0.18, 0.47, 0.64), smoothstep(0.22, 0.65, river) * (1.0 - snowMask * 0.75));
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

    vec4 crust   = blendGeo ? mix(texture(texCrustPrev, uv), texture(texCrustCurr, uv), aGeo) : texture(texCrustCurr, uv);
    vec4 tectN   = sampleWrapNearest(texTectCurr, uv, W, H);
    vec4 tectS   = blendGeo ? mix(sampleWrapBilinear(texTectPrev, uv, W, H), sampleWrapBilinear(texTectCurr, uv, W, H), aGeo)
                            : sampleWrapBilinear(texTectCurr, uv, W, H);
    vec4 mantle  = texture(texMantle, uv);
    vec4 flora   = texture(texFlora, uv);
    vec4 haz     = texture(texHazard, uv);
    vec4 atmo    = needWind ? (blendWth ? mix(texture(texAtmoPrev, uv), texture(texAtmoCurr, uv), aWth) : texture(texAtmoCurr, uv)) : vec4(0.0);
    vec4 clim    = (needRelief || needTemp || needRain)
                 ? (blendWth ? mix(texture(texClimatePrev, uv), texture(texClimateCurr, uv), aWth) : texture(texClimateCurr, uv))
                 : vec4(0.0);
    vec2 cloud   = (needRelief && u.toggles0.y > 0.5)
                 ? (blendWth ? mix(texture(texCloudPrev, uv).xy, texture(texCloudCurr, uv).xy, aWth) : texture(texCloudCurr, uv).xy)
                 : vec2(0.0);
    vec4 normBio = texture(texNormalBiome, uv);

    float elev = crust.w - seaLevel;
    vec3 normal = normalize(vec3(normBio.xy, max(0.08, normBio.z)));
    float ndl = clamp(dot(normal, sunDir), 0.0, 1.0);
    float shade = (elev < 0.0) ? (0.80 + 0.28 * ndl) : (0.42 + 0.72 * ndl);

    int pid = int(clamp(round(tectN.x), 0.0, 31.0));
    ivec2 nc = wrapSphere(ivec2(floor(vec2(uv.x * float(W), uv.y * float(H)))), W, H);
    float bEdge = 0.0;
    if (u.toggles0.w > 0.5 || needTect) {
        int pidL = int(round(texelFetch(texTectCurr, wrapSphere(nc + ivec2(-1, 0), W, H), 0).x));
        int pidR = int(round(texelFetch(texTectCurr, wrapSphere(nc + ivec2(1, 0), W, H), 0).x));
        int pidU = int(round(texelFetch(texTectCurr, wrapSphere(nc + ivec2(0, -1), W, H), 0).x));
        int pidD = int(round(texelFetch(texTectCurr, wrapSphere(nc + ivec2(0, 1), W, H), 0).x));
        int diffCnt = int(pidL != pid) + int(pidR != pid) + int(pidU != pid) + int(pidD != pid);
        if (diffCnt >= 1 && diffCnt <= 2 && (pidR != pid || pidD != pid)) {
            bEdge = 1.0;
        }
    }

    float magmaGlow = smoothstep(0.32, 1.0, max(tectS.w, haz.w));
    vec3 lavaCol = mix(vec3(0.910, 0.365, 0.165), vec3(1.0, 0.682, 0.259), clamp(magmaGlow, 0.0, 1.0));
    float flicker = (magmaGlow > 0.01 || needMagma) ? (0.85 + 0.15 * sin(tSec * 7.0 + uv.x * 120.0 + uv.y * 80.0)) : 1.0;

    vec3 color = vec3(0.0);
    if (needRelief) {
        float seedVar = fract(sin(dot(floor(uv * 256.0), vec2(12.9898, 78.233))) * 43758.5453);
        vec3 lRelief = biomeColor(elev, clim.x, clim.y, clim.z, clim.w, seedVar, flora.x, flora.y, flora.z, flora.w) * shade;
        if (elev < 0.0 && clim.z < 0.4) {
            vec3 halfVec = normalize(sunDir + vec3(0.0, 0.0, 1.0));
            lRelief += vec3(0.18, 0.25, 0.30) * pow(max(dot(normal, halfVec), 0.0), 32.0) * (1.0 - clim.z);
        }
        lRelief += lavaCol * smoothstep(0.32, 1.0, tectS.w) * 0.42 * flicker;

        if (u.toggles0.y > 0.5) {
            vec2 shadowUV = vec2(fract(uv.x - 0.004 + 1.0), clamp(uv.y - 0.004, 0.001, 0.999));
            vec2 shCld = blendWth ? mix(texture(texCloudPrev, shadowUV).xy, texture(texCloudCurr, shadowUV).xy, aWth)
                                  : texture(texCloudCurr, shadowUV).xy;
            lRelief *= (1.0 - clamp(shCld.x * 0.72 + shCld.y * 0.42, 0.0, 1.0) * 0.30);
            float cDensity = clamp(cloud.x * 0.76 + cloud.y * 0.55 + haz.z * 0.35, 0.0, 0.94);
            if (cDensity > 0.18) {
                vec3 cloudWhite = mix(vec3(0.79, 0.84, 0.90), vec3(0.953, 0.969, 0.984), ndl * 0.65 + 0.35);
                if (flora.z > 0.15) cloudWhite = mix(cloudWhite, vec3(0.38, 0.35, 0.33), clamp(flora.z * 0.65, 0.0, 0.7));
                lRelief = mix(lRelief, cloudWhite, smoothstep(0.18, 0.92, cDensity) * 0.74);
            }
        }
        color += lRelief * u.lensW0.x;
    }
    if (needTect) {
        vec3 plateTint = plateBuf.plates[pid].colorType.rgb;
        vec3 lTect = mix(plateTint * (0.62 + 0.42 * ndl), vec3(0.08, 0.11, 0.15), (elev < 0.0) ? 0.25 : 0.0);
        lTect = mix(lTect, vec3(0.85, 0.22, 0.22), clamp(tectS.y * 0.85, 0.0, 1.0));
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
        vec3 lRain = heatmapRain(clim.y) * (0.76 + 0.28 * ndl);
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
        vec3 lCrust = (crust.x > 4.0)
            ? mix(vec3(0.32, 0.24, 0.18), vec3(0.96, 0.78, 0.42), clamp((crust.x - 15.0) / 50.0, 0.0, 1.0))
            : mix(vec3(0.94, 0.38, 0.18), vec3(0.08, 0.22, 0.52), clamp(mantle.z, 0.0, 1.0));
        color += lCrust * (0.76 + 0.30 * ndl) * u.lensW1.z;
    }
    if (needMagma) {
        vec3 lMagma = vec3(0.05, 0.06, 0.09) + heatmapTemp((mantle.x - 0.15) * 90.0 - 25.0) * (0.28 + 0.72 * clamp(mantle.x, 0.0, 1.0));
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

    float wSum = max(0.0001, u.lensW0.x + u.lensW0.y + u.lensW0.z + u.lensW0.w +
                             u.lensW1.x + u.lensW1.y + u.lensW1.z + u.lensW1.w + u.lensW2.x);
    color /= wSum;

    if (u.toggles0.w > 0.5 && u.lensW0.y < 0.85) {
        color = mix(color, mix(vec3(0.85, 0.22, 0.23), vec3(0.95, 0.65, 0.22), clamp(tectS.w + 0.2, 0.0, 1.0)), bEdge * 0.58);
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
        float gMask = (abs(fract(uv.x * 12.0) - 0.5) < 0.006 || abs(fract(uv.y * 6.0) - 0.5) < 0.008) ? 1.0 : 0.0;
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
