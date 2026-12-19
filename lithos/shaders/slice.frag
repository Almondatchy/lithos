#version 450

layout(location = 0) in vec2 vLocalUV;
layout(location = 0) out vec4 fragColor;

struct SliceColumn {
    vec4 crust;   // contThick, oceanThick, sediment, elevation
    vec4 tect;    // plateId, stress, upliftSubduct, magmaFlux
    vec4 mantle;  // mantleHeat, lithoTemp, crustAge, seismic
    vec4 climate; // surfaceTemp, precip, iceThick, cloudDensity
};

// Set 2: Fragment read-only storage buffer
layout(set = 2, binding = 0, std430) readonly buffer SliceBuffer {
    SliceColumn cols[];
} sliceBuf;

// Set 3: Fragment uniform buffer (matches SliceRenderUniforms = 48 bytes)
layout(set = 3, binding = 0, std140) uniform SliceUniforms {
    vec4 rect;     // x, y, w, h
    vec4 params;   // x=seaLevelOffset, y=timeSec, z=sliceLengthKm, w=interpAlpha
    vec4 viewInfo; // x=viewW, y=viewH, z=numSamples, w=pad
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
    float y = vLocalUV.y; // 0 = top (sky), 1 = bottom (deep upper mantle)

    // Map vertical UV to depth in km: top = +14 km altitude, bottom = -120 km depth
    float depthKm = mix(14.0, -120.0, y);

    SliceColumn col = fetchSample(x);
    float seaLevel = u.params.x;
    float tSec = u.params.y;

    float elev = col.crust.w - seaLevel;
    float contThick = col.crust.x;
    float oceanThick = col.crust.y;
    float sedDepth = col.crust.z;
    float magma = col.tect.w;
    float stress = col.tect.y;
    float subduct = col.tect.z;
    float mHeat = col.mantle.x;
    float tempC = col.climate.x;
    float precip = col.climate.y;
    float ice = col.climate.z;
    float cloud = col.climate.w;

    // Layer boundaries (in km relative to sea level)
    float iceTop    = elev + ice * 2.2;
    float sedBottom = elev - sedDepth * 1.4; // slightly exaggerated vertically for clarity
    float mohoDepth = (contThick > 4.0)
        ? (elev - contThick * 1.08)   // deep continental mountain root
        : (elev - oceanThick * 1.35); // thin oceanic basaltic crust

    vec3 outCol;

    // 1. Sky / atmosphere / clouds / rainfall curtains
    if (depthKm > max(0.0, iceTop)) {
        float skyT = clamp((depthKm - 0.0) / 14.0, 0.0, 1.0);
        vec3 horizon = vec3(0.11, 0.19, 0.28);
        vec3 zenith  = vec3(0.04, 0.08, 0.13);
        outCol = mix(horizon, zenith, skyT);

        // Overhead clouds layer around +6..+12 km
        if (cloud > 0.15 && depthKm > 5.5 && depthKm < 12.2) {
            float band = sin((depthKm - 5.5) / 6.7 * 3.14159);
            float cl = smoothstep(0.15, 0.85, cloud) * band;
            outCol = mix(outCol, vec3(0.84, 0.90, 0.95), cl * 0.72);
        }

        // Falling rain streaks beneath heavy precipitation
        if (precip > 0.25 && depthKm < 7.0) {
            float streak = sin(x * 380.0 + depthKm * 3.5 + tSec * 9.0) * 0.5 + 0.5;
            outCol = mix(outCol, vec3(0.42, 0.72, 0.92), smoothstep(0.7, 1.0, streak) * precip * 0.45);
        }
    }
    // 2. Ocean water column
    else if (elev < 0.0 && depthKm <= 0.0 && depthKm > elev) {
        float wt = clamp(-depthKm / max(0.5, -elev), 0.0, 1.0);
        outCol = mix(vec3(0.18, 0.55, 0.69), vec3(0.04, 0.14, 0.26), pow(wt, 0.7));
        if (depthKm > -0.8) outCol = mix(outCol, vec3(0.52, 0.82, 0.90), 0.35);
    }
    // 3. Glacial ice cap / snow
    else if (ice > 0.1 && depthKm <= iceTop && depthKm > elev) {
        float it = smoothstep(elev, iceTop, depthKm);
        outCol = mix(vec3(0.58, 0.78, 0.92), vec3(0.95, 0.98, 1.00), it);
    }
    // 4. Stratified sedimentary rock bedding
    else if (sedDepth > 0.05 && depthKm <= elev && depthKm > sedBottom) {
        float bed = fract(depthKm * 1.4 + x * 4.0);
        float stripe = sin(depthKm * 4.5 + x * 18.0) * 0.5 + 0.5;
        vec3 sandstone = mix(vec3(0.70, 0.56, 0.36), vec3(0.52, 0.40, 0.26), step(0.45, bed));
        outCol = mix(sandstone, vec3(0.38, 0.30, 0.24), stripe * 0.35);
    }
    // 5. Crust (emergent granite vs sunken continental granite shelf vs oceanic basalt)
    else if (depthKm <= elev && depthKm > mohoDepth) {
        float cT = clamp((elev - depthKm) / max(1.0, elev - mohoDepth), 0.0, 1.0);
        if (contThick >= 4.0) {
            float strata = sin(depthKm * 0.48 + x * 9.0) * 0.5 + 0.5;
            vec3 topC = (elev < 0.0) ? vec3(0.38, 0.50, 0.54) : vec3(0.54, 0.48, 0.42);
            vec3 botC = (elev < 0.0) ? vec3(0.24, 0.32, 0.36) : vec3(0.36, 0.29, 0.26);
            outCol = mix(topC, botC, cT) * (0.92 + 0.14 * strata);
        } else {
            outCol = mix(vec3(0.18, 0.22, 0.27), vec3(0.10, 0.13, 0.17), cT);
        }

        // Fault stress fracture veins
        if (stress > 0.35) {
            float vein = abs(sin(x * 160.0 + depthKm * 0.6));
            if (vein > 0.94) outCol = mix(outCol, vec3(0.92, 0.26, 0.24), stress * 0.8);
        }
    }
    // 6. Upper Mantle / Asthenosphere + Subducting Slab + Magma Plumes
    else {
        float mt = clamp((-depthKm - 20.0) / 100.0, 0.0, 1.0);
        float convWave = sin(x * 24.0 + depthKm * 0.11 - tSec * 0.6) * 0.5 + 0.5;
        vec3 litho = vec3(0.24, 0.16, 0.14);
        vec3 astheno = mix(vec3(0.56, 0.16, 0.08), vec3(0.82, 0.30, 0.10), mt * 0.7 + convWave * 0.3);
        outCol = mix(litho, astheno, smoothstep(0.0, 0.55, mt));

        // Hint of cold subducting oceanic slab dipping downward near negative uplift/trench
        for (int s = -8; s <= 8; ++s) {
            float sx = x + float(s) * 0.012;
            if (sx < 0.0 || sx > 1.0) continue;
            SliceColumn sc = fetchSample(sx);
            if (sc.tect.z < -0.22) {
                float expectedDepth = -10.0 - float(abs(s)) * 9.5;
                if (abs(depthKm - expectedDepth) < 5.5) {
                    outCol = mix(outCol, vec3(0.13, 0.22, 0.30), 0.72 * clamp(-sc.tect.z, 0.0, 1.0));
                }
            }
        }

        // Rising mantle plume glow
        if (mHeat > 0.35) {
            float plumeGlow = smoothstep(0.35, 1.0, mHeat) * (0.45 + 0.55 * mt);
            outCol = mix(outCol, vec3(1.0, 0.58, 0.16), plumeGlow * 0.8);
        }
    }

    // Rising magma conduit / volcano chamber beneath active magma flux
    if (magma > 0.25 && depthKm < elev + 0.4) {
        float width = 0.22 + clamp(magma, 0.0, 1.2) * 0.4;
        float glow = smoothstep(0.25, 0.95, magma) * (0.85 + 0.15 * sin(tSec * 6.0 + depthKm * 0.25));
        vec3 magmaCol = mix(vec3(0.95, 0.32, 0.10), vec3(1.0, 0.78, 0.26), glow * 0.8);
        float conduitFade = smoothstep(0.0, 1.0, width * 2.0) * smoothstep(-115.0, -25.0, depthKm);
        outCol = mix(outCol, magmaCol, glow * 0.65 * max(0.35, conduitFade));
    }

    // Crisp Moho boundary line highlight
    if (abs(depthKm - mohoDepth) < 0.75) {
        outCol = mix(outCol, vec3(0.86, 0.68, 0.42), 0.55);
    }

    // Subtle sea-level dashed reference line
    if (abs(depthKm) < 0.45 && elev > 0.0) {
        float dash = step(0.5, fract(x * 80.0));
        outCol = mix(outCol, vec3(0.30, 0.77, 0.88), dash * 0.35);
    }

    // Horizontal depth gridlines every 25 km (-25, -50, -75, -100)
    float gridY = abs(mod(-depthKm, 25.0));
    if (depthKm < -5.0 && (gridY < 0.45 || gridY > 24.55)) {
        outCol = mix(outCol, vec3(0.85, 0.92, 0.98), 0.16);
    }

    // Crisp outer border
    vec2 pxPos = vLocalUV * u.rect.zw;
    if (pxPos.x < 1.0 || pxPos.x > u.rect.z - 1.0 || pxPos.y < 1.0 || pxPos.y > u.rect.w - 1.0) {
        outCol = vec3(0.165, 0.224, 0.278); // #2A3947
    }

    fragColor = vec4(clamp(outCol, 0.0, 1.0), 0.96);
}
