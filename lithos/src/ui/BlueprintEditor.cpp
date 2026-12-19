#include "ui/BlueprintEditor.hpp"

#include "core/FontAtlas.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace lithos {

namespace {

constexpr HudColor kBgDeep      { 0.024f, 0.043f, 0.067f, 1.00f };
constexpr HudColor kBgHeader    { 0.031f, 0.051f, 0.071f, 0.96f };
constexpr HudColor kBgPanel     { 0.043f, 0.071f, 0.094f, 0.92f };
constexpr HudColor kBorder      { 0.165f, 0.224f, 0.278f, 0.95f };
constexpr HudColor kBtnIdle     { 0.082f, 0.125f, 0.165f, 0.94f };
constexpr HudColor kBtnHover    { 0.135f, 0.195f, 0.245f, 0.98f };
constexpr HudColor kAmber       { 0.941f, 0.659f, 0.235f, 1.00f };
constexpr HudColor kAmberBg     { 0.340f, 0.220f, 0.075f, 0.96f };
constexpr HudColor kCyan        { 0.302f, 0.769f, 0.878f, 1.00f };
constexpr HudColor kCyanBg      { 0.090f, 0.255f, 0.305f, 0.96f };
constexpr HudColor kText        { 0.902f, 0.929f, 0.953f, 1.00f };
constexpr HudColor kTextMuted   { 0.560f, 0.640f, 0.715f, 1.00f };
constexpr HudColor kFaultCol    { 0.980f, 0.860f, 0.380f, 1.00f };
constexpr HudColor kHotspotCol  { 0.980f, 0.380f, 0.160f, 0.96f };
constexpr HudColor kHotspotCore { 1.000f, 0.820f, 0.340f, 1.00f };

#if defined(__ANDROID__) || defined(LITHOS_ANDROID_LITE)
constexpr float kBtnH = 38.0f;
constexpr float kTopH = 56.0f;
constexpr float kFootH = 58.0f;
#else
constexpr float kBtnH = 30.0f;
constexpr float kTopH = 48.0f;
constexpr float kFootH = 46.0f;
#endif

} // namespace

bool BlueprintEditor::hit(float mx, float my, float x, float y, float w, float h) const {
    return mx >= x && mx <= (x + w) && my >= y && my <= (y + h);
}

bool BlueprintEditor::button(IHudCanvas& r, BlueprintEditorState& st,
                             float x, float y, float w, float h,
                             const char* label, bool active, bool accentCyan, float textScale,
                             bool& wantCapture) {
    bool hovered = hit(st.mouseX, st.mouseY, x, y, w, h);
    if (hovered) wantCapture = true;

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

void BlueprintEditor::drawLine(IHudCanvas& r, float x0, float y0, float x1, float y1,
                               float thickness, HudColor col) const {
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = std::hypot(dx, dy);
    if (len < 1.0f) return;
    int steps = std::clamp(int(std::ceil(len / std::max(2.0f, thickness * 0.7f))), 1, 64);
    float half = thickness * 0.5f;
    for (int i = 0; i <= steps; ++i) {
        float t = float(i) / float(steps);
        r.pushRect(x0 + dx * t - half, y0 + dy * t - half, thickness, thickness, col);
    }
}

void BlueprintEditor::drawBlueprintMap(IHudCanvas& r, float mx, float my, float mw, float mh,
                                       const WorldBlueprint& bp) const {
    const uint32_t bpW = bp.width();
    const uint32_t bpH = bp.height();
    const auto& plateIds = bp.plateIds();
    const auto& borders = bp.borderMask();
    const auto& plates = bp.plates();
    const uint32_t numPlates = bp.numPlates();

    // Stride-sampled horizontal run-length coalesced quads keep IHudCanvas vertex count tiny
    constexpr uint32_t kStepX = 4;
    constexpr uint32_t kStepY = 4;
    float cellW = mw / float(bpW);
    float cellH = mh / float(bpH);

    // Base fill backdrop
    r.pushRect(mx, my, mw, mh, { 0.055f, 0.140f, 0.220f, 1.0f });

    auto cellColorKey = [&](uint32_t x, uint32_t y) -> uint32_t {
        uint32_t idx = y * bpW + x;
        if (borders[idx] > 127) return 0xFFFFFFFFu;
        uint8_t pid = plateIds[idx];
        return (pid < numPlates) ? uint32_t(pid) : 0xFFFFFFFEu;
    };

    for (uint32_t y = 0; y < bpH; y += kStepY) {
        float py = my + float(y) * cellH;
        float ph = float(std::min(kStepY, bpH - y)) * cellH + 0.5f;
        uint32_t runStart = 0;
        uint32_t runKey = cellColorKey(0, y);

        auto flushRun = [&](uint32_t xEnd) {
            if (runKey == 0xFFFFFFFEu) return;
            HudColor col{};
            if (runKey == 0xFFFFFFFFu) {
                col = kFaultCol;
            } else {
                const GpuPlate& p = plates[runKey];
                bool isCont = (p.isContinental > 0.5f);
                if (isCont) {
                    col = {
                        std::clamp(p.colorR * 0.65f + 0.22f, 0.0f, 1.0f),
                        std::clamp(p.colorG * 0.65f + 0.20f, 0.0f, 1.0f),
                        std::clamp(p.colorB * 0.55f + 0.12f, 0.0f, 1.0f),
                        1.0f
                    };
                } else {
                    col = {
                        std::clamp(p.colorR * 0.40f + 0.04f, 0.0f, 1.0f),
                        std::clamp(p.colorG * 0.45f + 0.10f, 0.0f, 1.0f),
                        std::clamp(p.colorB * 0.65f + 0.18f, 0.0f, 1.0f),
                        1.0f
                    };
                }
            }
            float px = mx + float(runStart) * cellW;
            float pw = float(xEnd - runStart) * cellW + 0.5f;
            r.pushRect(px, py, pw, ph, col);
        };

        for (uint32_t x = kStepX; x < bpW; x += kStepX) {
            uint32_t key = cellColorKey(x, y);
            if (key != runKey) {
                flushRun(x);
                runStart = x;
                runKey = key;
            }
        }
        flushRun(bpW);
    }

    // Subtle equirectangular graticule overlay
    HudColor gridCol{ 0.72f, 0.84f, 0.94f, 0.14f };
    for (int i = 1; i < 12; ++i) {
        r.pushRect(mx + mw * (float(i) / 12.0f), my, 1.0f, mh, gridCol);
    }
    for (int i = 1; i < 6; ++i) {
        HudColor c = (i == 3) ? HudColor{ 0.94f, 0.66f, 0.24f, 0.28f } : gridCol;
        r.pushRect(mx, my + mh * (float(i) / 6.0f), mw, 1.0f, c);
    }

    // Plate drift vector arrows & type badges
    for (uint32_t i = 0; i < numPlates; ++i) {
        const GpuPlate& p = plates[i];
        float px = mx + p.seedU * mw;
        float py = my + p.seedV * mh;
        bool isCont = (p.isContinental > 0.5f);
        float vx = p.velU * mw * 2.2f;
        float vy = p.velV * mh * 2.2f;
        float vLen = std::hypot(vx, vy);

        // Anchor badge
        r.pushRect(px - 10.0f, py - 8.0f, 20.0f, 16.0f,
                   isCont ? HudColor{ 0.20f, 0.14f, 0.06f, 0.85f } : HudColor{ 0.04f, 0.12f, 0.20f, 0.85f });
        r.pushRectOutline(px - 10.0f, py - 8.0f, 20.0f, 16.0f, 1.0f, isCont ? kAmber : kCyan);
        r.pushText(px - 4.0f, py - 4.5f, 1.0f, isCont ? kAmber : kCyan, isCont ? "C" : "O");

        if (vLen > 4.0f) {
            float tx = std::clamp(px + vx, mx + 4.0f, mx + mw - 4.0f);
            float ty = std::clamp(py + vy, my + 4.0f, my + mh - 4.0f);
            drawLine(r, px, py, tx, ty, 2.5f, kText);
            float nx = vx / vLen;
            float ny = vy / vLen;
            float hx = -ny;
            float hy = nx;
            drawLine(r, tx, ty, tx - nx * 8.0f + hx * 5.0f, ty - ny * 8.0f + hy * 5.0f, 2.0f, kText);
            drawLine(r, tx, ty, tx - nx * 8.0f - hx * 5.0f, ty - ny * 8.0f - hy * 5.0f, 2.0f, kText);
        }
    }

    // Mantle hotspot markers
    for (const HotspotSeed& hs : bp.hotspots()) {
        float hx = mx + hs.u * mw;
        float hy = my + hs.v * mh;
        float rad = std::max(8.0f, hs.radius * mw * 0.45f);
        r.pushRectOutline(hx - rad, hy - rad, rad * 2.0f, rad * 2.0f, 1.5f, kHotspotCol);
        r.pushRect(hx - 6.0f, hy - 6.0f, 12.0f, 12.0f, kHotspotCol);
        r.pushRect(hx - 2.5f, hy - 2.5f, 5.0f, 5.0f, kHotspotCore);
    }

    r.pushRectOutline(mx, my, mw, mh, 1.0f, kBorder);
}

void BlueprintEditor::buildAndHandle(IHudCanvas& r, float viewW, float viewH,
                                     WorldBlueprint& bp, BlueprintEditorState& st) {
    bool wantCapture = false;
    st.tooltipText.clear();
    r.beginHudFrame();
    r.pushRect(0.0f, 0.0f, viewW, viewH, kBgDeep);

    float origMX = st.mouseX;
    float origMY = st.mouseY;
    bool origPressed = st.mousePressed;
    if (st.help.open) {
        st.mouseX = -9999.0f;
        st.mouseY = -9999.0f;
        st.mousePressed = false;
    }

    // Top Header Bar
    r.pushRect(0.0f, 0.0f, viewW, kTopH, kBgHeader);
    r.pushRect(0.0f, kTopH - 1.0f, viewW, 1.0f, kBorder);
    r.pushRect(12.0f, (kTopH - 22.0f) * 0.5f, 6.0f, 22.0f, kAmber);
    r.pushText(26.0f, 9.0f, 1.55f, kText, "WORLD BLUEPRINT EDITOR");

    char metrics[96];
    std::snprintf(metrics, sizeof(metrics), "PLATES: %02u  |  LAND: %02u%%  |  HOTSPOTS: %02u/%u",
                  bp.numPlates(), bp.continentalPercent(),
                  uint32_t(bp.hotspots().size()), kMaxHotspots);
    r.pushText(26.0f, 28.0f, 1.0f, kCyan, metrics);

    // Top-right Mode Buttons
    float btnY = (kTopH - kBtnH) * 0.5f;
    float bx = viewW - 12.0f;
    const char* toolNames[4] = { "BORDER", "CONT/OCN", "DRIFT", "HOTSPOT" };
    const char* toolTips[4] = {
        "Draw closed fault loops to split tectonic plates (Shift or ERASE removes).",
        "Click inside any plate to toggle continental land vs oceanic basin.",
        "Drag inside a plate to paint its drift velocity direction & speed.",
        "Click to place or remove mantle hotspots that spawn islands & rifts."
    };
    float toolWs[4] = { 76.0f, 90.0f, 70.0f, 84.0f };
    for (int i = 3; i >= 0; --i) {
        bx -= toolWs[i];
        BlueprintTool bt = BlueprintTool(i);
        if (hit(st.mouseX, st.mouseY, bx, btnY, toolWs[i], kBtnH)) {
            st.tooltipText = toolTips[i];
            st.tooltipAnchorX = bx;
            st.tooltipAnchorY = btnY + kBtnH + 6.0f;
        }
        if (button(r, st, bx, btnY, toolWs[i], kBtnH, toolNames[i],
                   st.tool == bt, i != 3, 1.08f, wantCapture)) {
            st.tool = bt;
            st.eraseBorders = false;
            if (bt == BlueprintTool::Border) st.statusMsg = "DRAG TO DRAW FAULT BORDERS (SHIFT OR ERASE TO REMOVE)";
            else if (bt == BlueprintTool::TypeToggle) st.statusMsg = "CLICK ANY PLATE INTERIOR TO TOGGLE CONTINENTAL / OCEANIC";
            else if (bt == BlueprintTool::Drift) st.statusMsg = "DRAG FROM A PLATE INTERIOR TO SET ITS DRIFT VECTOR";
            else st.statusMsg = "CLICK TO PLACE OR REMOVE A MANTLE HOTSPOT PLUME";
        }
        bx -= 6.0f;
    }

    // Canvas rect (exact 2:1 equirectangular fit inside safe margin)
    float availW = std::max(260.0f, viewW - 32.0f);
    float availH = std::max(140.0f, viewH - kTopH - kFootH - 36.0f);
    float mapW = availW;
    float mapH = mapW * 0.5f;
    if (mapH > availH) {
        mapH = availH;
        mapW = mapH * 2.0f;
    }
    float mapX = (viewW - mapW) * 0.5f;
    float mapY = kTopH + 12.0f + (availH - mapH) * 0.5f;

    drawBlueprintMap(r, mapX, mapY, mapW, mapH, bp);

    // Live interaction inside map canvas
    bool insideMap = hit(st.mouseX, st.mouseY, mapX, mapY, mapW, mapH);
    float u = std::clamp((st.mouseX - mapX) / std::max(1.0f, mapW), 0.0f, 0.9999f);
    float v = std::clamp((st.mouseY - mapY) / std::max(1.0f, mapH), 0.0f, 0.9999f);

    if (!wantCapture && insideMap && st.mousePressed) {
        if (st.tool == BlueprintTool::Border) {
            bp.pushUndo();
            st.painting = true;
            st.lastU = u;
            st.lastV = v;
            bp.paintBorderStroke(u, v, u, v, st.brushRadiusPx, st.eraseBorders || st.shiftHeld);
        } else if (st.tool == BlueprintTool::TypeToggle) {
            bp.pushUndo();
            bp.togglePlateContinental(u, v);
        } else if (st.tool == BlueprintTool::Drift) {
            st.draggingDrift = true;
            st.driftStartU = u;
            st.driftStartV = v;
            st.driftCurrU = u;
            st.driftCurrV = v;
        } else if (st.tool == BlueprintTool::Hotspot) {
            bp.addOrRemoveHotspot(u, v);
        }
    }

    if (st.painting && st.mouseDown) {
        bp.paintBorderStroke(st.lastU, st.lastV, u, v, st.brushRadiusPx, st.eraseBorders || st.shiftHeld);
        st.lastU = u;
        st.lastV = v;
    }
    if (st.painting && st.mouseReleased) {
        st.painting = false;
        uint32_t count = bp.rebuildPlateIdsFromBorders();
        char msg[80];
        std::snprintf(msg, sizeof(msg), "REBUILT %u PLATES FROM DRAWN BOUNDARIES", count);
        st.statusMsg = msg;
    }

    if (st.draggingDrift && st.mouseDown) {
        st.driftCurrU = u;
        st.driftCurrV = v;
        float x0 = mapX + st.driftStartU * mapW;
        float y0 = mapY + st.driftStartV * mapH;
        float x1 = mapX + st.driftCurrU * mapW;
        float y1 = mapY + st.driftCurrV * mapH;
        drawLine(r, x0, y0, x1, y1, 3.0f, kAmber);
        r.pushRect(x1 - 4.0f, y1 - 4.0f, 8.0f, 8.0f, kAmber);
    }
    if (st.draggingDrift && st.mouseReleased) {
        st.draggingDrift = false;
        float du = st.driftCurrU - st.driftStartU;
        if (du > 0.5f) du -= 1.0f;
        if (du < -0.5f) du += 1.0f;
        float dv = st.driftCurrV - st.driftStartV;
        float velU = std::clamp(du * 0.45f, -0.045f, 0.045f);
        float velV = std::clamp(dv * 0.45f, -0.045f, 0.045f);
        bp.pushUndo();
        bp.setPlateDrift(st.driftStartU, st.driftStartV, velU, velV);
        st.statusMsg = "UPDATED PLATE DRIFT VECTOR";
    }

    // Cursor brush preview for border tool
    if (insideMap && st.tool == BlueprintTool::Border) {
        float rad = float(st.brushRadiusPx) * (mapW / float(bp.width()));
        r.pushRectOutline(st.mouseX - rad, st.mouseY - rad, rad * 2.0f, rad * 2.0f,
                          1.0f, (st.eraseBorders || st.shiftHeld) ? kCyan : kFaultCol);
    }

    // Footer Bar
    float footY = viewH - kFootH;
    r.pushRect(0.0f, footY, viewW, kFootH, kBgPanel);
    r.pushRect(0.0f, footY, viewW, 1.0f, kBorder);

    float fy = footY + (kFootH - kBtnH) * 0.5f;
    float lx = 12.0f;
    if (button(r, st, lx, fy, 92.0f, kBtnH, "AUTO-SEED", false, true, 1.05f, wantCapture)) {
        st.autoSeedRequested = true;
    }
    lx += 98.0f;
    if (button(r, st, lx, fy, 70.0f, kBtnH, "UNDO", false, true, 1.05f, wantCapture)) {
        st.undoRequested = true;
    }
    lx += 76.0f;
    if (button(r, st, lx, fy, 72.0f, kBtnH, "CLEAR", false, true, 1.05f, wantCapture)) {
        st.clearRequested = true;
    }
    if (st.tool == BlueprintTool::Border) {
        lx += 78.0f;
        if (button(r, st, lx, fy, 76.0f, kBtnH, st.eraseBorders ? "ERASING" : "ERASE",
                   st.eraseBorders, false, 1.0f, wantCapture)) {
            st.eraseBorders = !st.eraseBorders;
        }
    }

    // Status message centered if room allows
    float rxGen = viewW - 12.0f - 172.0f;
    float rxBack = rxGen - 8.0f - 82.0f;
    float rxHelp = rxBack - 8.0f - 66.0f;
    float statusX = lx + 92.0f;
    if (rxHelp - statusX > 200.0f) {
        r.pushText(statusX, fy + (kBtnH - 8.0f) * 0.5f, 0.96f, kTextMuted, st.statusMsg);
    }

    if (button(r, st, rxHelp, fy, 66.0f, kBtnH, "HELP", st.help.open, true, 1.08f, wantCapture)) {
        st.help.open = !st.help.open;
        st.help.tab = HelpTab::Blueprint;
    }
    if (button(r, st, rxBack, fy, 82.0f, kBtnH, "BACK", false, true, 1.12f, wantCapture)) {
        st.backRequested = true;
    }
    if (button(r, st, rxGen, fy, 172.0f, kBtnH, "GENERATE PLANET", true, false, 1.18f, wantCapture)) {
        st.generateRequested = true;
    }

    if (st.help.open) {
        st.mouseX = origMX;
        st.mouseY = origMY;
        st.mousePressed = origPressed;
        Hud::drawHelpModal(r, viewW, viewH, st.help, origMX, origMY, origPressed, wantCapture);
    } else if (!st.tooltipText.empty()) {
        Hud::drawTooltip(r, viewW, viewH, st.tooltipAnchorX, st.tooltipAnchorY, st.tooltipText);
    }

    // Reset edge-trigger flags
    st.mousePressed = false;
    st.mouseReleased = false;
}

} // namespace lithos
