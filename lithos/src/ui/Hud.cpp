#include "ui/Hud.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace lithos {

namespace {

// Lithos observatory theme tokens
constexpr HudColor kBgPanel     { 0.043f, 0.071f, 0.094f, 0.86f }; // #0B1218
constexpr HudColor kBgHeader    { 0.031f, 0.051f, 0.071f, 0.92f };
constexpr HudColor kBorder      { 0.165f, 0.224f, 0.278f, 0.95f }; // #2A3947
constexpr HudColor kBtnIdle     { 0.082f, 0.125f, 0.165f, 0.90f };
constexpr HudColor kBtnHover    { 0.135f, 0.195f, 0.245f, 0.96f };
constexpr HudColor kAmber       { 0.941f, 0.659f, 0.235f, 1.00f }; // #F0A83C
constexpr HudColor kAmberBg     { 0.340f, 0.220f, 0.075f, 0.95f };
constexpr HudColor kCyan        { 0.302f, 0.769f, 0.878f, 1.00f }; // #4DC4E0
constexpr HudColor kCyanBg      { 0.090f, 0.255f, 0.305f, 0.95f };
constexpr HudColor kText        { 0.902f, 0.929f, 0.953f, 1.00f }; // #E6EDF3
constexpr HudColor kTextMuted   { 0.560f, 0.640f, 0.715f, 1.00f };
constexpr HudColor kTrack       { 0.145f, 0.200f, 0.250f, 1.00f };

const char* seasonLabel(float phase) {
    float p = std::fmod(phase, 6.2831853f);
    if (p < 0.0f) p += 6.2831853f;
    if (p < 1.5707963f) return "SPR";
    if (p < 3.1415926f) return "SUM";
    if (p < 4.7123889f) return "AUT";
    return "WIN";
}

} // namespace

bool Hud::hit(float mx, float my, float x, float y, float w, float h) const {
    return mx >= x && mx <= (x + w) && my >= y && my <= (y + h);
}

SliceDrawerRect Hud::computeSliceRect(float viewW, float viewH, const LayerToggles& toggles) const {
    if (!toggles.sliceOpen) return {};
    float leftMargin = 166.0f;
    float rightMargin = toggles.climatePanelOpen ? 236.0f : 16.0f;
    float w = std::max(280.0f, viewW - leftMargin - rightMargin);
    float h = std::clamp(viewH * 0.21f, 140.0f, 220.0f);
    return { leftMargin, viewH - h - 12.0f, w, h };
}

bool Hud::button(Renderer& r, HudState& st, float x, float y, float w, float h,
                 const char* label, bool active, bool accentCyan, float textScale) {
    bool hovered = hit(st.mouseX, st.mouseY, x, y, w, h);
    if (hovered) st.wantCaptureMouse = true;

    HudColor bg = active ? (accentCyan ? kCyanBg : kAmberBg) : (hovered ? kBtnHover : kBtnIdle);
    HudColor br = active ? (accentCyan ? kCyan : kAmber) : (hovered ? kTextMuted : kBorder);
    HudColor tx = active ? (accentCyan ? kCyan : kAmber) : kText;

    r.pushRect(x, y, w, h, bg);
    r.pushRectOutline(x, y, w, h, 1.0f, br);

    float tw = r.measureText(textScale, label);
    float th = float(FontAtlasData::kGlyphH) * textScale;
    r.pushText(x + (w - tw) * 0.5f, y + (h - th) * 0.5f, textScale, tx, label);

    return hovered && st.mousePressed;
}

void Hud::slider(Renderer& r, HudState& st, int id, float x, float y, float w,
                 const char* label, float& value, float minV, float maxV, const char* fmtStr) {
    float trackY = y + 16.0f;
    float trackH = 8.0f;
    bool hovered = hit(st.mouseX, st.mouseY, x - 2.0f, y, w + 4.0f, 28.0f);
    if (hovered) st.wantCaptureMouse = true;

    if (st.mousePressed && hovered) {
        st.activeSliderId = id;
    }
    if (st.activeSliderId == id) {
        st.wantCaptureMouse = true;
        if (st.mouseDown) {
            float t = std::clamp((st.mouseX - x) / std::max(1.0f, w), 0.0f, 1.0f);
            value = minV + t * (maxV - minV);
        } else {
            st.activeSliderId = -1;
        }
    }

    char valBuf[48];
    std::snprintf(valBuf, sizeof(valBuf), fmtStr, value);

    r.pushText(x, y, 1.15f, kTextMuted, label);
    float vw = r.measureText(1.15f, valBuf);
    r.pushText(x + w - vw, y, 1.15f, kText, valBuf);

    r.pushRect(x, trackY, w, trackH, kTrack);
    float norm = std::clamp((value - minV) / std::max(1e-5f, maxV - minV), 0.0f, 1.0f);
    r.pushRect(x, trackY, w * norm, trackH, (st.activeSliderId == id) ? kAmber : kCyan);
    r.pushRectOutline(x, trackY, w, trackH, 1.0f, kBorder);

    float kx = x + w * norm - 3.0f;
    r.pushRect(kx, trackY - 2.0f, 6.0f, trackH + 4.0f, kText);
}

void Hud::buildAndHandle(Renderer& r, float viewW, float viewH, HudState& st, const CursorTelemetry& tel) {
    st.wantCaptureMouse = false;
    r.beginHudFrame();

    // ------------------------------------------------------------------
    // 1. TOP BAR — Observatory Clock, Time Controls, View Lenses, Actions
    // ------------------------------------------------------------------
    const float topH = 44.0f;
    r.pushRect(0.0f, 0.0f, viewW, topH, kBgHeader);
    r.pushRect(0.0f, topH - 1.0f, viewW, 1.0f, kBorder);
    if (hit(st.mouseX, st.mouseY, 0.0f, 0.0f, viewW, topH)) {
        st.wantCaptureMouse = true;
    }

    // Brand mark + age readout
    r.pushRect(10.0f, 11.0f, 6.0f, 22.0f, kAmber);
    r.pushText(22.0f, 10.0f, 1.75f, kText, "LITHOS");
    char ageBuf[64];
    std::snprintf(ageBuf, sizeof(ageBuf), "%.2f Ma | %s | %.0f FPS",
                  st.timeMa, seasonLabel(st.seasonPhase), st.fps);
    r.pushText(22.0f, 28.0f, 1.05f, kTextMuted, ageBuf);

    // Playback & Time regime controls
    float cx = 198.0f;
    if (button(r, st, cx, 8.0f, 52.0f, 28.0f, st.paused ? "PLAY" : "PAUSE", st.paused, false, 1.15f)) {
        st.paused = !st.paused;
    }
    cx += 56.0f;
    if (button(r, st, cx, 8.0f, 44.0f, 28.0f, "STEP", false, true, 1.15f)) {
        st.stepOnceRequested = true;
    }
    cx += 50.0f;
    const char* rShort = (st.regime == TimeRegime::Weather)  ? "DAY/S" :
                         (st.regime == TimeRegime::Seasons)  ? "YR/S"  :
                         (st.regime == TimeRegime::Glacial)  ? "KYR/S" : "MYR/S";
    if (button(r, st, cx, 8.0f, 60.0f, 28.0f, rShort, true, true, 1.15f)) {
        st.regime = TimeRegime((uint32_t(st.regime) + 1u) % 4u);
        st.showToast(std::string("Time Regime: ") + std::string(regimeName(st.regime)));
    }
    cx += 66.0f;
    slider(r, st, 100, cx, 7.0f, 92.0f, "WARP", st.timeWarp, 0.05f, 2.50f, "%.2fx");
    cx += 106.0f;

    // 8 Diagnostic View Lenses
    for (uint32_t i = 0; i < kLensCount; ++i) {
        ViewLens l = ViewLens(i);
        const char* nm = lensName(l).data();
        float bw = 54.0f;
        if (cx + bw > viewW - 295.0f) break; // keep room for right actions on small windows
        if (button(r, st, cx, 8.0f, bw, 28.0f, nm, st.activeLens == l, false, 1.05f)) {
            st.activeLens = l;
        }
        cx += bw + 4.0f;
    }

    // Right Action Buttons
    float rx = viewW - 10.0f;
    rx -= 50.0f;
    if (button(r, st, rx, 8.0f, 50.0f, 28.0f, "LOAD", false, true, 1.05f)) {
        st.loadRequested = true;
    }
    rx -= 54.0f;
    if (button(r, st, rx, 8.0f, 50.0f, 28.0f, "SAVE", false, true, 1.05f)) {
        st.saveRequested = true;
    }
    rx -= 64.0f;
    if (button(r, st, rx, 8.0f, 60.0f, 28.0f, "NEW MAP", false, false, 1.05f)) {
        st.regenerateRequested = true;
    }
    rx -= 56.0f;
    if (button(r, st, rx, 8.0f, 52.0f, 28.0f, "SLICE", st.toggles.sliceOpen, true, 1.05f)) {
        st.toggles.sliceOpen = !st.toggles.sliceOpen;
    }
    rx -= 66.0f;
    if (button(r, st, rx, 8.0f, 62.0f, 28.0f, "CLIMATE", st.toggles.climatePanelOpen, true, 1.05f)) {
        st.toggles.climatePanelOpen = !st.toggles.climatePanelOpen;
    }

    // ------------------------------------------------------------------
    // 2. LEFT TOOL RAIL — God-Mode Brushes & Layer Toggles
    // ------------------------------------------------------------------
    const float railW = 148.0f;
    const float railX = 10.0f;
    const float railY = topH + 10.0f;
    const float railH = std::min(viewH - railY - 12.0f, 478.0f);

    r.pushRect(railX, railY, railW, railH, kBgPanel);
    r.pushRectOutline(railX, railY, railW, railH, 1.0f, kBorder);
    if (hit(st.mouseX, st.mouseY, railX, railY, railW, railH)) {
        st.wantCaptureMouse = true;
    }

    float ty = railY + 10.0f;
    r.pushText(railX + 10.0f, ty, 1.15f, kTextMuted, "SANDBOX TOOLS");
    ty += 16.0f;

    for (uint32_t i = 0; i < kBrushCount; ++i) {
        BrushTool bt = BrushTool(i);
        if (button(r, st, railX + 8.0f, ty, railW - 16.0f, 24.0f, brushName(bt).data(),
                   st.activeBrush == bt, i == 0, 1.05f)) {
            st.activeBrush = bt;
        }
        ty += 27.0f;
    }

    ty += 6.0f;
    slider(r, st, 200, railX + 10.0f, ty, railW - 20.0f, "RADIUS", st.brushRadius, 0.01f, 0.16f, "%.2f");
    ty += 34.0f;
    slider(r, st, 201, railX + 10.0f, ty, railW - 20.0f, "STRENGTH", st.brushStrength, 0.05f, 1.00f, "%.2f");
    ty += 36.0f;

    r.pushRect(railX + 8.0f, ty - 4.0f, railW - 16.0f, 1.0f, kBorder);
    ty += 4.0f;
    r.pushText(railX + 10.0f, ty, 1.15f, kTextMuted, "OVERLAYS");
    ty += 16.0f;

    float halfW = (railW - 20.0f) * 0.5f;
    if (button(r, st, railX + 8.0f, ty, halfW, 22.0f, "CLOUDS", st.toggles.clouds, true, 1.0f)) {
        st.toggles.clouds = !st.toggles.clouds;
    }
    if (button(r, st, railX + 12.0f + halfW, ty, halfW, 22.0f, "WINDS", st.toggles.windArrows, true, 1.0f)) {
        st.toggles.windArrows = !st.toggles.windArrows;
    }
    ty += 26.0f;
    if (button(r, st, railX + 8.0f, ty, halfW, 22.0f, "FAULTS", st.toggles.plateBoundaries, true, 1.0f)) {
        st.toggles.plateBoundaries = !st.toggles.plateBoundaries;
    }
    if (button(r, st, railX + 12.0f + halfW, ty, halfW, 22.0f, "GRID", st.toggles.gridLines, true, 1.0f)) {
        st.toggles.gridLines = !st.toggles.gridLines;
    }

    // ------------------------------------------------------------------
    // 3. RIGHT COLLAPSIBLE CLIMATE DRAWER
    // ------------------------------------------------------------------
    if (st.toggles.climatePanelOpen) {
        const float cw = 216.0f;
        const float cxp = viewW - cw - 10.0f;
        const float cyp = topH + 10.0f;
        const float ch = 264.0f;

        r.pushRect(cxp, cyp, cw, ch, kBgPanel);
        r.pushRectOutline(cxp, cyp, cw, ch, 1.0f, kBorder);
        if (hit(st.mouseX, st.mouseY, cxp, cyp, cw, ch)) {
            st.wantCaptureMouse = true;
        }

        float sy = cyp + 10.0f;
        r.pushText(cxp + 10.0f, sy, 1.15f, kCyan, "PLANETARY FORCING");
        sy += 20.0f;
        slider(r, st, 300, cxp + 10.0f, sy, cw - 20.0f, "AXIAL TILT",   st.climate.axialTiltDeg,    0.0f, 45.0f, "%.1f deg"); sy += 36.0f;
        slider(r, st, 301, cxp + 10.0f, sy, cw - 20.0f, "SOLAR LUM",    st.climate.solarLuminosity, 0.7f, 1.35f, "%.2fx");    sy += 36.0f;
        slider(r, st, 302, cxp + 10.0f, sy, cw - 20.0f, "CO2 / GHG",    st.climate.greenhouseCO2,   0.3f, 3.00f, "%.2fx");    sy += 36.0f;
        slider(r, st, 303, cxp + 10.0f, sy, cw - 20.0f, "SEA LEVEL",    st.climate.seaLevelOffset, -1.5f, 1.50f, "%+.2f km"); sy += 36.0f;
        slider(r, st, 304, cxp + 10.0f, sy, cw - 20.0f, "EROSION",      st.climate.erosionRate,     0.0f, 3.00f, "%.2fx");    sy += 36.0f;
        slider(r, st, 305, cxp + 10.0f, sy, cw - 20.0f, "TECTONICS",    st.climate.tectonicScale,   0.0f, 3.00f, "%.2fx");
    }

    // ------------------------------------------------------------------
    // 4. BOTTOM CROSS-SECTION SLICE HEADER & DEPTH TICKS
    // ------------------------------------------------------------------
    if (st.toggles.sliceOpen) {
        SliceDrawerRect sr = computeSliceRect(viewW, viewH, st.toggles);
        if (hit(st.mouseX, st.mouseY, sr.x, sr.y - 22.0f, sr.w, sr.h + 22.0f)) {
            st.wantCaptureMouse = true;
        }
        r.pushRect(sr.x, sr.y - 22.0f, sr.w, 22.0f, kBgHeader);
        r.pushRectOutline(sr.x, sr.y - 22.0f, sr.w, 22.0f, 1.0f, kBorder);

        char sliceHdr[96];
        std::snprintf(sliceHdr, sizeof(sliceHdr), "CRUST CROSS-SECTION  |  %.0f KM  |  A (AMBER) -> B (CYAN)",
                      st.sliceLengthKm);
        r.pushText(sr.x + 8.0f, sr.y - 16.0f, 1.15f, kCyan, sliceHdr);

        // Depth scale ticks along left edge of slice
        const char* depthLabels[5] = { "+14", "  0", "-25", "-50", "-100" };
        const float depthFrac[5]   = { 0.03f, 0.11f, 0.29f, 0.48f, 0.85f };
        for (int i = 0; i < 5; ++i) {
            float ly = sr.y + sr.h * depthFrac[i];
            r.pushRect(sr.x + 3.0f, ly, 34.0f, 12.0f, { 0.02f, 0.04f, 0.06f, 0.72f });
            r.pushText(sr.x + 5.0f, ly + 2.0f, 1.0f, kText, depthLabels[i]);
        }

        // Compact strata legend on right side of header
        float lx = sr.x + sr.w - 308.0f;
        if (lx > sr.x + 360.0f) {
            struct Leg { const char* name; HudColor c; };
            Leg legs[5] = {
                { "ICE",  { 0.88f, 0.94f, 0.98f, 1.0f } },
                { "SED",  { 0.62f, 0.52f, 0.35f, 1.0f } },
                { "CONT", { 0.54f, 0.48f, 0.42f, 1.0f } },
                { "OCN",  { 0.18f, 0.22f, 0.27f, 1.0f } },
                { "MAG",  { 0.95f, 0.36f, 0.12f, 1.0f } }
            };
            for (const auto& l : legs) {
                r.pushRect(lx, sr.y - 16.0f, 10.0f, 10.0f, l.c);
                r.pushText(lx + 14.0f, sr.y - 15.0f, 1.0f, kTextMuted, l.name);
                lx += 60.0f;
            }
        }
    }

    // ------------------------------------------------------------------
    // 5. CURSOR TELEMETRY CHIP (top-right under top bar or next to climate)
    // ------------------------------------------------------------------
    if (tel.valid) {
        float cw = 216.0f;
        float ch = 76.0f;
        float tx = viewW - cw - 10.0f;
        float ty2 = st.toggles.climatePanelOpen ? (topH + 284.0f) : (topH + 10.0f);
        r.pushRect(tx, ty2, cw, ch, kBgPanel);
        r.pushRectOutline(tx, ty2, cw, ch, 1.0f, kBorder);

        float lonDeg = (tel.u - 0.5f) * 360.0f;
        float latDeg = (0.5f - tel.v) * 180.0f;

        char l1[64], l2[64], l3[64], l4[64];
        std::snprintf(l1, sizeof(l1), "%+06.1fE %+05.1fN  P%02u", lonDeg, latDeg, tel.plateId);
        std::snprintf(l2, sizeof(l2), "ELV %+5.2fkm  %s", tel.elevationKm, biomeName(tel.biomeId).data());
        std::snprintf(l3, sizeof(l3), "TMP %+5.1fC  RN %02.0f%%  IC %02.0f%%",
                      tel.tempC, tel.precip * 100.0f, tel.iceThick * 100.0f);
        std::snprintf(l4, sizeof(l4), "C:%4.1f O:%3.1f S:%3.1fkm",
                      tel.continentalKm, tel.oceanicKm, tel.sedimentKm);

        r.pushText(tx + 8.0f, ty2 + 8.0f,  1.05f, kCyan, l1);
        r.pushText(tx + 8.0f, ty2 + 24.0f, 1.05f, kText, l2);
        r.pushText(tx + 8.0f, ty2 + 40.0f, 1.05f, kTextMuted, l3);
        r.pushText(tx + 8.0f, ty2 + 56.0f, 1.05f, kAmber, l4);
    }

    // ------------------------------------------------------------------
    // 6. TOAST NOTIFICATION
    // ------------------------------------------------------------------
    if (st.toastTimer > 0.0f && !st.toastMsg.empty()) {
        float alpha = std::clamp(st.toastTimer, 0.0f, 1.0f);
        float tw = r.measureText(1.25f, st.toastMsg) + 28.0f;
        float tx = (viewW - tw) * 0.5f;
        float ty3 = topH + 14.0f;
        r.pushRect(tx, ty3, tw, 28.0f, { 0.043f, 0.071f, 0.094f, 0.90f * alpha });
        r.pushRectOutline(tx, ty3, tw, 28.0f, 1.0f, { 0.941f, 0.659f, 0.235f, alpha });
        r.pushText(tx + 14.0f, ty3 + 9.0f, 1.25f, { 0.941f, 0.659f, 0.235f, alpha }, st.toastMsg);
    }

    // Reset edge-trigger flags after UI evaluation
    st.mousePressed = false;
    st.mouseReleased = false;
}

} // namespace lithos
