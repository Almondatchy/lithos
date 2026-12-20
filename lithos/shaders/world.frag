#version 450

layout(location = 0) in vec2 vScreenUV;
layout(location = 0) out vec4 fragColor;

struct Plate {
    vec4 seedVel;
    vec4 phys;
    vec4 colorType;
};

// Set 2: Fragment read-only resources (samplers 0..14, then storage buffer 15)
layout(set = 2, binding = 0)  uniform sampler2D texCrustPrev;
layout(set = 2, binding = 1)  uniform sampler2D texCrustCurr;
layout(set = 2, binding = 2)  uniform sampler2D texProvince;
layout(set = 2, binding = 3)  uniform sampler2D texTectCurr;
layout(set = 2, binding = 4)  uniform sampler2D texMantle;
layout(set = 2, binding = 5)  uniform sampler2D texAtmoPrev;
layout(set = 2, binding = 6)  uniform sampler2D texAtmoCurr;
layout(set = 2, binding = 7)  uniform sampler2D texClimatePrev;
layout(set = 2, binding = 8)  uniform sampler2D texClimateCurr;
layout(set = 2, binding = 9)  uniform sampler2D texOcean;
layout(set = 2, binding = 10) uniform sampler2D texCloudCurr;
layout(set = 2, binding = 11) uniform sampler2D texNormalBiome;
layout(set = 2, binding = 12) uniform sampler2D texFlora;
layout(set = 2, binding = 13) uniform sampler2D texHazard;
layout(set = 2, binding = 14) uniform sampler2D texHydro;

layout(set = 2, binding = 15, std430) readonly buffer PlateBuffer {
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

// Fast 5-tap Catmull-Rom bicubic upsampler using hardware bilinear taps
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
        // Distinct sunken continental crust shelf/plateau tint (granite beneath ocean)
        if (contThick >= 4.0) {
            float sunkenW = smoothstep(4.0, 16.0, contThick) * (1.0 - smoothstep(-0.3, -3.2, elev) * 0.45);
            vec3 sunkenShelf = mix(vec3(0.135, 0.425, 0.545), vec3(0.085, 0.285, 0.395), clamp(-elev / 2.5, 0.0, 1.0));
            c = mix(c, sunkenShelf, sunkenW * 0.68);
        }
        // Silty delta turbidity plume where major rivers enter shallow sea
        if (showRivers && river > 0.20 && elev > -0.22) {
            float plumeW = smoothstep(0.20, 0.65, river) * smoothstep(-0.22, -0.01, elev);
            c = mix(c, vec3(0.22, 0.48, 0.44), plumeW * 0.55);
        }
        // Turquoise coastal shoal rim
        c = mix(vec3(0.36, 0.78, 0.84), c, smoothstep(0.0, 0.16, -elev));
        if (ice > 0.32) c = mix(c, vec3(0.84, 0.91, 0.95), smoothstep(0.32, 0.76, ice));
        if (ash > 0.08) c = mix(c, vec3(0.26, 0.25, 0.26), clamp(ash * 0.48, 0.0, 0.55));
        return c;
    }

    vec3 col = base * (0.93 + 0.14 * seedVar);
    // Warm sedimentary rock bedding strata on exposed arid/canyon/highland sedimentary aprons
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
    // Prograding coastal deltaic silt apron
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
        // Crisp, high-clarity electric blue river streak lines between cells
        vec3 rivCol = mix(vec3(0.20, 0.65, 0.98), vec3(0.40, 0.92, 1.0), smoothstep(0.25, 0.90, river));
        float rivCore = smoothstep(0.13, 0.38, river);
        col = mix(col, rivCol, rivCore * (1.0 - snowMask * 0.55) * 0.92);
        // Bright white-blue specular core for major trunk rivers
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
        // Crisp coastline outline bevel for high map clarity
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
        // Inland lakes (above and below sea level!) & evaporite salt pans stored in hydro.w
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
                // Sunken continental granite shelf / drowned microcontinent plateau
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
