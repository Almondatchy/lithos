#include "ui/Hud.hpp"

#include "core/FontAtlas.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace lithos {

namespace {

// Lithos observatory theme tokens
constexpr HudColor kBgPanel     { 0.043f, 0.071f, 0.094f, 0.88f }; // #0B1218
constexpr HudColor kBgModal     { 0.043f, 0.068f, 0.092f, 0.97f };
constexpr HudColor kBgHeader    { 0.031f, 0.051f, 0.071f, 0.95f };
constexpr HudColor kBgInput     { 0.024f, 0.040f, 0.058f, 0.98f };
constexpr HudColor kBackdropDim { 0.012f, 0.022f, 0.036f, 0.70f };
constexpr HudColor kBorder      { 0.165f, 0.224f, 0.278f, 0.95f }; // #2A3947
constexpr HudColor kBtnIdle     { 0.082f, 0.125f, 0.165f, 0.92f };
constexpr HudColor kBtnHover    { 0.135f, 0.195f, 0.245f, 0.98f };
constexpr HudColor kAmber       { 0.941f, 0.659f, 0.235f, 1.00f }; // #F0A83C
constexpr HudColor kAmberBg     { 0.340f, 0.220f, 0.075f, 0.96f };
constexpr HudColor kCyan        { 0.302f, 0.769f, 0.878f, 1.00f }; // #4DC4E0
constexpr HudColor kCyanBg      { 0.090f, 0.255f, 0.305f, 0.96f };
constexpr HudColor kHazardRed   { 0.950f, 0.340f, 0.240f, 1.00f };
constexpr HudColor kHazardBg    { 0.320f, 0.105f, 0.085f, 0.96f };
constexpr HudColor kGreen       { 0.380f, 0.820f, 0.480f, 1.00f };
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

const char* lensTooltip(ViewLens l) {
    switch (l) {
        case ViewLens::Relief:        return "Crisp coasts, shaded seafloor ridges/seamounts, glaciers, strata & rivers.";
        case ViewLens::Tectonics:     return "Plate IDs, fault stress, subduction arcs & rift seams.";
        case ViewLens::Elevation:     return "Bathymetry & hypsometric elevation contours (km).";
        case ViewLens::Temperature:   return "Surface air temperature heatmap (-40C to +45C).";
        case ViewLens::Moisture:      return "Precipitation rate, snow phase & cyan river channels.";
        case ViewLens::Wind:          return "Wind velocity magnitude & surface pressure isobars.";
        case ViewLens::Crust:         return "Continental thickness, sunken shelves, LIP traps & seafloor age.";
        case ViewLens::Volcanism:     return "Mantle plumes, volcanic arcs, rifts, LIPs & quakes.";
        case ViewLens::Flora:         return "Living canopy biomass, moisture health, ash & scars.";
        case ViewLens::OceanCurrents: return "Ocean surface gyres, SST thermal anomalies & upwelling.";
    }
    return "";
}

const char* brushTooltip(BrushTool b) {
    switch (b) {
        case BrushTool::Inspect:         return "Read / pan / orbit globe or drag slice A/B handles.";
        case BrushTool::RaiseCrust:      return "Thicken continental crust. Hold Shift to lower.";
        case BrushTool::LowerTrench:     return "Carve deep ocean basins & subduction trenches.";
        case BrushTool::SeedCraton:      return "Stamp dense, stable ancient continental shield.";
        case BrushTool::Hotspot:         return "Inject a mantle plume & volcanic magma source.";
        case BrushTool::Moisture:        return "Spawn humid storm clouds. Shift dries air.";
        case BrushTool::Heat:            return "Warm local air & crust. Shift cools surface.";
        case BrushTool::Ice:             return "Paint glaciers & sea ice. Shift melts snowpack.";
        case BrushTool::PlatePush:       return "Drag to shove local winds & fault stress.";
        case BrushTool::Eruption:        return "Trigger volcanic eruption & downwind ash plume.";
        case BrushTool::Quake:           return "Rupture fault; offshore quakes spawn tsunamis.";
        case BrushTool::Tsunami:         return "Inject shallow-water surge wave across oceans.";
        case BrushTool::Cyclone:         return "Spawn Coriolis-spinning hurricane & storm surge.";
        case BrushTool::Mountain:        return "Sculpt ridged mountain ranges with lapse cooling & snowlines.";
        case BrushTool::Rainforest:      return "Warm, humidify & grow dense lush rainforest canopy.";
        case BrushTool::BiomePainter:    return "Paint any of the 26 Earth biomes with matched climate.";
        case BrushTool::VolcanicArc:     return "Paint sustained subduction/hotspot volcanic arc chains.";
        case BrushTool::RiftZone:        return "Split crust via active rifting toward proto-ocean birth.";
        case BrushTool::IgneousProvince: return "Emplace flood basalt Large Igneous Province plateau (Shift erases).";
        case BrushTool::SunkenCrust:     return "Sculpt submerged granite shelves & sunken plateaus (Shift restores ocean).";
    }
    return "";
}

void drawWrappedText(IHudCanvas& r, float x, float y, float maxW, float scale,
                     HudColor col, const std::string& text, float& outHeight) {
    float gw = float(FontAtlasData::kGlyphW) * scale;
    float gh = float(FontAtlasData::kGlyphH) * scale;
    float lineStep = gh + 4.0f * scale;
    size_t maxChars = std::max<size_t>(12, size_t(maxW / std::max(1.0f, gw)));

    float cy = y;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        size_t segEnd = (nl == std::string::npos) ? text.size() : nl;
        size_t cur = pos;
        if (cur == segEnd) {
            cy += lineStep * 0.55f;
        }
        while (cur < segEnd) {
            size_t take = std::min(maxChars, segEnd - cur);
            if (cur + take < segEnd) {
                size_t sp = text.rfind(' ', cur + take);
                if (sp != std::string::npos && sp > cur) {
                    take = sp - cur;
                }
            }
            r.pushText(x, cy, scale, col, text.substr(cur, take));
            cy += lineStep;
            cur += take;
            while (cur < segEnd && text[cur] == ' ') ++cur;
        }
        pos = (nl == std::string::npos) ? text.size() : nl + 1;
    }
    outHeight = cy - y;
}

bool hitRect(float mx, float my, float x, float y, float w, float h) {
    return mx >= x && mx <= (x + w) && my >= y && my <= (y + h);
}

template <typename Getter>
void drawHistorySeries(IHudCanvas& r, float x, float y, float w, float h,
                       const std::vector<PlanetHistorySample>& history,
                       Getter&& getVal, float minV, float maxV, HudColor col) {
    if (history.size() < 2) return;
    float invRange = 1.0f / std::max(1e-4f, maxV - minV);
    size_t n = history.size();
    float stepX = w / float(std::max<size_t>(1, n - 1));
    auto mapY = [&](float val) {
        float t = std::clamp((val - minV) * invRange, 0.0f, 1.0f);
        return y + h - 1.0f - t * (h - 2.0f);
    };
    float prevX = x;
    float prevY = mapY(getVal(history[0]));
    for (size_t i = 1; i < n; ++i) {
        float nx = x + float(i) * stepX;
        float ny = mapY(getVal(history[i]));
        float midX = 0.5f * (prevX + nx);
        float minY = std::min(prevY, ny);
        float segH = std::max(1.5f, std::fabs(ny - prevY) + 1.0f);
        r.pushRect(prevX, prevY - 0.5f, std::max(1.5f, midX - prevX + 0.5f), 1.5f, col);
        r.pushRect(midX - 0.75f, minY, 1.5f, segH, col);
        r.pushRect(midX, ny - 0.5f, std::max(1.5f, nx - midX + 0.5f), 1.5f, col);
        prevX = nx;
        prevY = ny;
    }
}

} // namespace

bool Hud::hit(float mx, float my, float x, float y, float w, float h) const {
    return hitRect(mx, my, x, y, w, h);
}

void Hud::drawTooltip(IHudCanvas& r, float viewW, float viewH,
                      float anchorX, float anchorY, const std::string& text) {
    if (text.empty()) return;
    float scale = 1.0f;
    float maxW = std::min(300.0f, viewW - 24.0f);
    float gw = float(FontAtlasData::kGlyphW) * scale;
    float estW = std::min(maxW, std::max(140.0f, float(text.size()) * gw + 18.0f));
    size_t maxChars = std::max<size_t>(14, size_t((estW - 16.0f) / gw));
    size_t lines = 1 + (text.size() / std::max<size_t>(1, maxChars));
    float boxH = float(lines) * (float(FontAtlasData::kGlyphH) * scale + 4.0f) + 12.0f;

    float bx = std::clamp(anchorX, 10.0f, viewW - estW - 10.0f);
    float by = anchorY;
    if (by + boxH > viewH - 10.0f) {
        by = std::max(10.0f, anchorY - boxH - 10.0f);
    }

    r.pushRect(bx, by, estW, boxH, { 0.025f, 0.045f, 0.068f, 0.96f });
    r.pushRectOutline(bx, by, estW, boxH, 1.0f, kCyan);
    float dummyH = 0.0f;
    drawWrappedText(r, bx + 8.0f, by + 7.0f, estW - 16.0f, scale, kText, text, dummyH);
}

void Hud::drawHelpModal(IHudCanvas& r, float viewW, float viewH,
                        HelpModalState& help, float mouseX, float mouseY,
                        bool mousePressed, bool& wantCapture) {
    if (!help.open) return;
    wantCapture = true;

    const float mw = std::min(820.0f, viewW - 40.0f);
    const float mh = std::min(540.0f, viewH - 40.0f);
    const float mx = (viewW - mw) * 0.5f;
    const float my = (viewH - mh) * 0.5f;

    r.pushRect(0.0f, 0.0f, viewW, viewH, kBackdropDim);
    r.pushRect(mx, my, mw, mh, kBgModal);
    r.pushRect(mx, my, mw, 52.0f, kBgHeader);
    r.pushRect(mx, my + 51.0f, mw, 1.0f, kBorder);
    r.pushRectOutline(mx, my, mw, mh, 1.0f, kBorder);

    r.pushRect(mx + 16.0f, my + 14.0f, 6.0f, 24.0f, kCyan);
    r.pushText(mx + 30.0f, my + 12.0f, 1.85f, kText, "LITHOS FIELD GUIDE");
    r.pushText(mx + 30.0f, my + 32.0f, 1.0f, kTextMuted, "DOCUMENTATION, HOTKEYS & PLANETARY SCIENCE  |  PRESS F1 OR ESC TO CLOSE");

    // Close button
    float closeX = mx + mw - 74.0f;
    float closeY = my + 12.0f;
    bool closeHov = hitRect(mouseX, mouseY, closeX, closeY, 58.0f, 28.0f);
    r.pushRect(closeX, closeY, 58.0f, 28.0f, closeHov ? kBtnHover : kBtnIdle);
    r.pushRectOutline(closeX, closeY, 58.0f, 28.0f, 1.0f, closeHov ? kAmber : kBorder);
    r.pushText(closeX + 14.0f, closeY + 10.0f, 1.05f, kText, "CLOSE");
    if (closeHov && mousePressed) {
        help.open = false;
    }

    // Tabs row
    const char* tabNames[5] = { "CONTROLS", "TOOLS", "LENSES", "BLUEPRINT", "SCIENCE" };
    float tabY = my + 62.0f;
    float tabW = (mw - 32.0f - 24.0f) / 5.0f;
    for (uint32_t i = 0; i < 5; ++i) {
        float tx = mx + 16.0f + float(i) * (tabW + 6.0f);
        bool active = (uint32_t(help.tab) == i);
        bool hov = hitRect(mouseX, mouseY, tx, tabY, tabW, 28.0f);
        r.pushRect(tx, tabY, tabW, 28.0f, active ? kCyanBg : (hov ? kBtnHover : kBtnIdle));
        r.pushRectOutline(tx, tabY, tabW, 28.0f, 1.0f, active ? kCyan : kBorder);
        float tw = r.measureText(1.05f, tabNames[i]);
        r.pushText(tx + (tabW - tw) * 0.5f, tabY + 10.0f, 1.05f, active ? kCyan : kText, tabNames[i]);
        if (hov && mousePressed) help.tab = HelpTab(i);
    }

    // Content area
    float cx = mx + 22.0f;
    float cy = tabY + 42.0f;
    float cw = mw - 44.0f;
    r.pushRect(mx + 14.0f, cy - 6.0f, mw - 28.0f, mh - (cy - my) - 14.0f, kBgInput);
    r.pushRectOutline(mx + 14.0f, cy - 6.0f, mw - 28.0f, mh - (cy - my) - 14.0f, 1.0f, kBorder);

    struct HelpEntry { const char* key; const char* desc; };
    auto renderEntries = [&](const HelpEntry* items, size_t count, HudColor keyCol) {
        float y = cy + 6.0f;
        float colKeyW = 152.0f;
        for (size_t i = 0; i < count; ++i) {
            r.pushText(cx + 4.0f, y, 1.08f, keyCol, items[i].key);
            float usedH = 0.0f;
            drawWrappedText(r, cx + colKeyW, y, cw - colKeyW - 8.0f, 1.02f, kText, items[i].desc, usedH);
            y += std::max(22.0f, usedH + 8.0f);
            if (y > my + mh - 36.0f) break;
        }
    };

    switch (help.tab) {
        case HelpTab::Controls: {
            static const HelpEntry kItems[] = {
                { "G / I / V",      "Toggle 3D Globe (G), cycle Interpolation & AA (I), toggle Planet Vitals & charts (V)." },
                { "ORBIT / PAN",    "Right-drag or middle-drag anywhere. In Globe mode, left-drag orbits when Inspect is active." },
                { "ZOOM",           "Mouse wheel or +/- keys. Touch: two-finger pinch to zoom and drag to pan/orbit." },
                { "WASD / ARROWS",  "Pan map or rotate the 3D Globe seamlessly across both poles." },
                { "1 - 9, 0",       "Lenses: 1 Relief, 2 Plates, 3 Elev, 4 Temp, 5 Rain, 6 Wind, 7 Crust, 8 Magma, 9 Flora, 0 Curr." },
                { "SPACE / TAB / C","Play/Pause (Space), toggle Crust Cross-Section (Tab), toggle Climate drawer (C)." },
                { "SHIFT + BRUSH",  "Invert brush sign (lower crust, dry storms, cool heat, melt glaciers, clear rifts/LIPs)." },
                { "EARTH / BP",     "Load 5 Earth eras with real plate polygons/forces (EARTH) or sketch blueprints (BP)." },
                { "R / F5 / F9",    "New random planet (R), quick-save Snapshot v4 (F5), or quick-load v1-v4 (F9)." },
                { "F10 / F1 / ESC", "Open Settings (F10), toggle Field Guide (F1). ESC closes active modals first." },
                { "EVENT ALERTS",   "Click any amber disaster alert banner to fly straight to the epicenter." }
            };
            renderEntries(kItems, sizeof(kItems) / sizeof(kItems[0]), kAmber);
            break;
        }
        case HelpTab::Tools: {
            static const HelpEntry kItems[] = {
                { "SLICE/INSPECT",  "Read 26-biome, hydrology, province & current telemetry; drag A/B handles or orbit globe." },
                { "RAISE / TRENCH", "Thicken continental crust (Raise) or carve abyssal subduction trenches (Trench)." },
                { "SUNKEN CRUST",   "Sculpt submerged granite shelves & sunken continental plateaus (Shift restores basalt ocean)." },
                { "MOUNTAIN / RFT", "Sculpt ridged mountain belts (Mountain) or split crust via rifting -> proto-ocean (Rift)." },
                { "VOLC ARC / LIP", "Establish sustained volcanic arcs (Volc Arc) or flood basalt plateaus (Igneous LIP)." },
                { "RAINFOREST/BIO", "Grow rainforest canopy (Rainforest) or paint any of the 26 Earth biomes (Biome Paint)." },
                { "CRATON/HOTSPOT", "Stamp dense shield rock (Craton) or inject rising mantle plumes (Hotspot)." },
                { "STORM/HEAT/ICE", "Spawn humid rain bands, thermal anomalies, or glacial ice sheets (Shift inverts)." },
                { "PLATE PUSH",     "Drag across the map to shove local winds and accumulate fault stress." },
                { "ERUPTION / QKE", "Trigger explosive ash eruptions (Eruption) or fault shockwaves & tsunamis (Quake)." },
                { "TSUNAMI / CYC",  "Inject shallow-water ocean surge waves (Tsunami) or rotating cyclones (Cyclone)." }
            };
            renderEntries(kItems, sizeof(kItems) / sizeof(kItems[0]), kCyan);
            break;
        }
        case HelpTab::Lenses: {
            static const HelpEntry kItems[] = {
                { "1: RELIEF",      "Crisp coasts, lit seafloor ridges/seamounts/sunken shelves, crevassed glaciers, strata & deltas." },
                { "2: PLATES",      "Distinct tectonic plate tints, boundary faults, stress heat, volcanic arcs & rift seams." },
                { "3: ELEV",        "Hypsometric land elevations and deep bathymetric contours relative to sea level." },
                { "4: TEMP",        "Surface air temperature from freezing indigo (-40C) to scorching crimson (+45C)." },
                { "5: RAIN",        "Precipitation rate, snow-phase frost tint & cyan meandering river channels." },
                { "6: WIND",        "Wind speed ramp (Hadley/Ferrel/Polar cells + cyclones) with surface pressure isobars." },
                { "7: CRUST",       "Exposed granite (gold), sunken granite shelves (teal), sedimentary strata, LIP traps & ocean age." },
                { "8: MAGMA",       "Mantle plumes, volcanic arcs, active rifts, LIP flood basalts, eruptions & quakes." },
                { "9: FLORA",       "Dynamic vegetation biomass (tan bare -> green canopy), moisture health, burn scars & ash." },
                { "0: CURR",        "Ocean surface gyres, western boundary warm/cold SST anomalies & coastal upwelling." }
            };
            renderEntries(kItems, sizeof(kItems) / sizeof(kItems[0]), kGreen);
            break;
        }
        case HelpTab::Blueprint: {
            static const HelpEntry kItems[] = {
                { "EARTH ERAS",     "Click EARTH for 5 paleogeographic worlds using real plate polygons, force vectors & volcanic belts." },
                { "STEP 1: BORDER", "Drag closed loops on the 2:1 canvas to sketch plate boundaries. Hold Shift or toggle ERASE to remove lines." },
                { "STEP 2: TYPE",   "Select CONT/OCN and click any plate interior to toggle continental land vs oceanic basin." },
                { "STEP 3: DRIFT",  "Select DRIFT and drag inside a plate to paint its drift velocity vector arrow." },
                { "STEP 4: PLUMES", "Select HOTSPOT and click to place or remove mantle hotspots for island chains & rifts." },
                { "GENERATE",       "Click GENERATE PLANET to build your custom world on the live GPU/CPU simulation engine." }
            };
            renderEntries(kItems, sizeof(kItems) / sizeof(kItems[0]), kAmber);
            break;
        }
        case HelpTab::Science: {
            static const HelpEntry kItems[] = {
                { "ARCHEAN START",  "Generated worlds begin with compact shield cratons & island arcs that accrete into continents." },
                { "EROSION & DELTA","Soft sediment erodes faster than granite; glaciers carve valleys; rivers meander into deltas." },
                { "SEAFLOOR & SNK", "Shaded mid-ocean ridges, fracture zones, seamounts & submerged sunken continental crust shelves." },
                { "CARBON & OCEAN", "Auto CO2 balances volcanic/LIP outgassing vs silicate weathering; ocean gyres advect warm/cold SST plumes." },
                { "26 BIOMES",      "Marine (abyssal, trench, shelf, coral reef, polar sea), ice/tundra, 8 forests, 3 grasslands, 4 wetlands & 4 arid." },
                { "SPHERICAL GRID", "True cross-polar reflection wraparound (y<0 flips longitude by 180 deg) and cos(lat) metric scaling." },
                { "SNAPSHOT V4",    "Saves full crust, tectonic, mantle, atmo, climate, flora, hazard, hydro, province, ocean & vitals history." }
            };
            renderEntries(kItems, sizeof(kItems) / sizeof(kItems[0]), kCyan);
            break;
        }
    }
}

SliceDrawerRect Hud::computeSliceRect(float viewW, float viewH, const LayerToggles& toggles) const {
    if (!toggles.sliceOpen) return {};
    float leftMargin = 176.0f;
    float rightMargin = toggles.climatePanelOpen
                            ? 240.0f
                            : ((toggles.vitalsOpen && viewH < 640.0f) ? 302.0f : 16.0f);
    float w = std::max(280.0f, viewW - leftMargin - rightMargin);
    float h = std::clamp(viewH * 0.21f, 140.0f, 220.0f);
    return { leftMargin, viewH - h - 12.0f, w, h };
}

bool Hud::button(IHudCanvas& r, HudState& st, float x, float y, float w, float h,
                 const char* label, bool active, bool accentCyan, float textScale,
                 const char* tooltip) {
    bool hovered = hit(st.mouseX, st.mouseY, x, y, w, h);
    if (hovered) {
        st.wantCaptureMouse = true;
        if (tooltip && tooltip[0]) {
            st.tooltipText = tooltip;
            st.tooltipAnchorX = x;
            st.tooltipAnchorY = y + h + 6.0f;
        }
    }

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

bool Hud::helpChip(IHudCanvas& r, HudState& st, float x, float y, float w, float h,
                   const char* tooltip) {
    bool hovered = hit(st.mouseX, st.mouseY, x, y, w, h);
    if (hovered) {
        st.wantCaptureMouse = true;
        if (tooltip && tooltip[0]) {
            st.tooltipText = tooltip;
            st.tooltipAnchorX = x + w + 8.0f;
            st.tooltipAnchorY = y;
        }
    }
    r.pushRect(x, y, w, h, hovered ? kCyanBg : kBgInput);
    r.pushRectOutline(x, y, w, h, 1.0f, hovered ? kCyan : kBorder);
    float tw = r.measureText(0.95f, "?");
    float th = float(FontAtlasData::kGlyphH) * 0.95f;
    r.pushText(x + (w - tw) * 0.5f, y + (h - th) * 0.5f, 0.95f, hovered ? kCyan : kTextMuted, "?");
    return hovered && st.mousePressed;
}

void Hud::slider(IHudCanvas& r, HudState& st, int id, float x, float y, float w,
                 const char* label, float& value, float minV, float maxV, const char* fmtStr,
                 const char* tooltip) {
    float trackY = y + 16.0f;
    float trackH = 8.0f;
    bool hovered = hit(st.mouseX, st.mouseY, x - 2.0f, y, w + 4.0f, 28.0f);
    if (hovered) {
        st.wantCaptureMouse = true;
        if (tooltip && tooltip[0] && st.activeSliderId < 0) {
            st.tooltipText = tooltip;
            st.tooltipAnchorX = x;
            st.tooltipAnchorY = y + 30.0f;
        }
    }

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

    r.pushText(x, y, 1.05f, kTextMuted, label);
    float vw = r.measureText(1.05f, valBuf);
    r.pushText(x + w - vw, y, 1.05f, kText, valBuf);

    r.pushRect(x, trackY, w, trackH, kTrack);
    float norm = std::clamp((value - minV) / std::max(1e-5f, maxV - minV), 0.0f, 1.0f);
    r.pushRect(x, trackY, w * norm, trackH, (st.activeSliderId == id) ? kAmber : kCyan);
    r.pushRectOutline(x, trackY, w, trackH, 1.0f, kBorder);

    float kx = x + w * norm - 3.0f;
    r.pushRect(kx, trackY - 2.0f, 6.0f, trackH + 4.0f, kText);
}

void Hud::textField(IHudCanvas& r, HudState& st, TextFieldId fieldId, float x, float y, float w, float h,
                    std::string& value, const char* placeholder) {
    bool hovered = hit(st.mouseX, st.mouseY, x, y, w, h);
    if (hovered) st.wantCaptureMouse = true;
    if (st.mousePressed) {
        if (hovered) {
            st.config.focusedField = fieldId;
        } else if (st.config.focusedField == fieldId) {
            st.config.focusedField = TextFieldId::None;
        }
    }

    bool focused = (st.config.focusedField == fieldId);
    r.pushRect(x, y, w, h, kBgInput);
    r.pushRectOutline(x, y, w, h, 1.0f, focused ? kCyan : (hovered ? kTextMuted : kBorder));

    float scale = 1.20f;
    float th = float(FontAtlasData::kGlyphH) * scale;
    float ty = y + (h - th) * 0.5f;

    std::string shown = value.empty() ? std::string(placeholder) : value;
    HudColor col = value.empty() ? kTextMuted : kText;
    size_t maxChars = size_t(std::max(4.0f, (w - 18.0f) / (float(FontAtlasData::kGlyphW) * scale)));
    if (shown.size() > maxChars) {
        shown = shown.substr(shown.size() - maxChars);
    }
    r.pushText(x + 8.0f, ty, scale, col, shown);

    if (focused) {
        float caretX = x + 9.0f + (value.empty() ? 0.0f : r.measureText(scale, shown));
        r.pushRect(caretX, ty - 1.0f, 2.0f, th + 2.0f, kCyan);
    }
}

void Hud::drawConfigCard(IHudCanvas& r, float viewW, float viewH, HudState& st, bool isLauncher) {
    const float cardW = std::min(780.0f, viewW - 36.0f);
    const float cardH = std::min(584.0f, viewH - 28.0f);
    const float cx = (viewW - cardW) * 0.5f;
    const float cy = (viewH - cardH) * 0.5f;

    r.pushRect(0.0f, 0.0f, viewW, viewH, kBackdropDim);
    st.wantCaptureMouse = true;

    r.pushRect(cx, cy, cardW, cardH, kBgModal);
    r.pushRect(cx, cy, cardW, 54.0f, kBgHeader);
    r.pushRect(cx, cy + 53.0f, cardW, 1.0f, kBorder);
    r.pushRectOutline(cx, cy, cardW, cardH, 1.0f, kBorder);

    r.pushRect(cx + 18.0f, cy + 15.0f, 6.0f, 24.0f, kAmber);
    r.pushText(cx + 32.0f, cy + 13.0f, 2.0f, kText,
               isLauncher ? "LITHOS" : "CONFIGURATION");
    r.pushText(cx + 32.0f, cy + 34.0f, 1.02f, st.config.isFallbackBackend ? kAmber : kTextMuted,
               st.config.isFallbackBackend ? st.config.fallbackReason.c_str()
               : (isLauncher ? "PLANETARY TECTONICS, BIOSPHERE & DISASTER SANDBOX"
                             : "CHANGES APPLY LIVE & SAVE AUTOMATICALLY TO LITHOS.CFG"));

    char gpuTag[96];
    std::snprintf(gpuTag, sizeof(gpuTag), "%s  |  %s",
                  st.config.activeBackendLabel.c_str(), st.config.gpuDriverName.c_str());
    float gw = r.measureText(0.95f, gpuTag);
    r.pushText(cx + cardW - gw - 18.0f, cy + 22.0f, 0.95f,
               st.config.isFallbackBackend ? kAmber : kCyan, gpuTag);

    float padX = 24.0f;
    float colGap = 28.0f;
    float colW = (cardW - padX * 2.0f - colGap) * 0.5f;
    float lx = cx + padX;
    float rx = lx + colW + colGap;
    float y0 = cy + 68.0f;

    r.pushRect(lx + colW + colGap * 0.5f, y0, 1.0f, cardH - 138.0f, kBorder);

    float y = y0;
    r.pushText(lx, y, 1.18f, kCyan, "WORLD & SIMULATION");
    y += 20.0f;

    const bool isCpuSel = (st.config.draft.backend == BackendPref::CPU) ||
                          (st.config.draft.backend == BackendPref::Auto && st.config.activeBackendKind == BackendKind::CPU);
    const GridMemoryCheck mem = evaluateGridMemoryBudget(
        st.config.draft.gridWidth, st.config.draft.gridHeight,
        st.config.draft.fullWeatherEnabled, isCpuSel);

    const char* memBadge = (mem.safety == MemorySafety::Safe) ? "SAFE" :
                           (mem.safety == MemorySafety::Tight) ? "TIGHT" : "OVER BUDGET";
    HudColor memCol = (mem.safety == MemorySafety::Safe) ? kGreen :
                      (mem.safety == MemorySafety::Tight) ? kAmber : kHazardRed;

    char gridHdr[80];
    if (isCpuSel) {
        std::snprintf(gridHdr, sizeof(gridHdr), "GRID  (~%u MB RAM | FREE %llu MB)",
                      mem.estRamMB, static_cast<unsigned long long>(mem.availRamMB));
    } else {
        std::snprintf(gridHdr, sizeof(gridHdr), "GRID  (~%u MB VRAM | ~%u MB RAM)",
                      mem.estVramMB, mem.estRamMB);
    }
    r.pushText(lx, y, 1.0f, kTextMuted, gridHdr);
    y += 15.0f;

    // 5 resolution presets: Row 0 -> 512, 1024, 2048 (3 cols); Row 1 -> 4096, 8192 (2 cols)
    float g3W = (colW - 12.0f) / 3.0f;
    for (uint32_t i = 0; i < 3; ++i) {
        const auto& gp = kGridPresets[i];
        float bx = lx + float(i) * (g3W + 6.0f);
        bool active = (st.config.draft.gridWidth == gp.width && st.config.draft.gridHeight == gp.height);
        if (button(r, st, bx, y, g3W, 25.0f, gp.label, active, true, 1.02f)) {
            st.config.draft.gridWidth = gp.width;
            st.config.draft.gridHeight = gp.height;
            st.config.overBudgetArmed = false;
        }
    }
    y += 29.0f;
    float g2W = (colW - 8.0f) * 0.5f;
    for (uint32_t i = 3; i < uint32_t(kGridPresets.size()); ++i) {
        const auto& gp = kGridPresets[i];
        float bx = lx + float(i - 3) * (g2W + 8.0f);
        bool active = (st.config.draft.gridWidth == gp.width && st.config.draft.gridHeight == gp.height);
        const char* tip = (gp.width >= 8192)
            ? "Ultra 8K planetary grid (33.5M cells). Requires ~3.6 GB VRAM + headroom."
            : "High-res 4K planetary grid (8.4M cells). Requires ~0.9 GB VRAM.";
        if (button(r, st, bx, y, g2W, 25.0f, gp.label, active, true, 1.05f, tip)) {
            st.config.draft.gridWidth = gp.width;
            st.config.draft.gridHeight = gp.height;
            st.config.overBudgetArmed = false;
        }
    }
    y += 29.0f;
    char guardMsg[88];
    std::snprintf(guardMsg, sizeof(guardMsg), "MEM GUARD: %s  (RAM FREE %llu MB)",
                  memBadge, static_cast<unsigned long long>(mem.availRamMB));
    r.pushText(lx, y, 0.94f, memCol, guardMsg);
    y += 17.0f;

    // New-World-Only Full Weather & 3-Layer Cloud Simulation Toggle
    r.pushText(lx, y, 1.0f, kTextMuted,
               isLauncher ? "WEATHER & LAYERED CLOUDS (NEW WORLD)"
                          : (st.worldHasFullWeather ? "NEXT NEW WORLD WEATHER (ACTIVE: ON)"
                                                    : "NEXT NEW WORLD WEATHER (ACTIVE: LITE)"));
    y += 15.0f;
    if (button(r, st, lx, y, colW, 26.0f,
               st.config.draft.fullWeatherEnabled
                   ? (isLauncher ? "FULL WEATHER + CLOUDS: ON" : "NEXT NEW WORLD: FULL WEATHER ON")
                   : (isLauncher ? "FULL WEATHER + CLOUDS: OFF" : "NEXT NEW WORLD: LITE CLIMATE"),
               st.config.draft.fullWeatherEnabled, true, 0.98f,
               "Full GCM-lite cells & 3-layer clouds leaving clear oceans. Applies to NEW worlds only.")) {
        st.config.draft.fullWeatherEnabled = !st.config.draft.fullWeatherEnabled;
        st.config.overBudgetArmed = false;
    }
    y += 33.0f;

    r.pushText(lx, y, 1.0f, kTextMuted, "WORLD SEED (NUMERIC)");
    y += 15.0f;
    float randW = 84.0f;
    textField(r, st, TextFieldId::Seed, lx, y, colW - randW - 8.0f, 26.0f, st.config.seedText, "1337");
    if (button(r, st, lx + colW - randW, y, randW, 26.0f, "RANDOM", false, false, 1.05f)) {
        st.config.randomizeSeedRequested = true;
    }
    y += 34.0f;

    r.pushText(lx, y, 1.0f, kTextMuted, "SNAPSHOT FILE (SAVE / LOAD)");
    y += 15.0f;
    float slotW = (colW - 12.0f) / 3.0f;
    const char* slotNames[3] = { "SLOT 1", "SLOT 2", "SLOT 3" };
    const char* slotFiles[3] = { "world_1.bin", "world_2.bin", "world_3.bin" };
    for (int i = 0; i < 3; ++i) {
        bool active = (st.config.snapshotText == slotFiles[i]);
        if (button(r, st, lx + float(i) * (slotW + 6.0f), y, slotW, 22.0f, slotNames[i], active, true, 1.0f)) {
            st.config.snapshotText = slotFiles[i];
            st.config.draft.snapshotPath = slotFiles[i];
        }
    }
    y += 26.0f;
    textField(r, st, TextFieldId::SnapshotPath, lx, y, colW, 26.0f, st.config.snapshotText, "lithos_world.bin");
    y += 34.0f;

    r.pushText(lx, y, 1.0f, kTextMuted, "SIMULATION SPEED MULTIPLIER");
    y += 15.0f;
    float spW = (colW - float(kSimSpeedPresets.size() - 1) * 5.0f) / float(kSimSpeedPresets.size());
    for (uint32_t i = 0; i < uint32_t(kSimSpeedPresets.size()); ++i) {
        float sp = kSimSpeedPresets[i];
        bool active = (std::fabs(st.config.draft.simSpeed - sp) < 0.01f);
        if (button(r, st, lx + float(i) * (spW + 5.0f), y, spW, 24.0f,
                   simSpeedLabel(sp), active, true, 0.96f)) {
            st.config.draft.simSpeed = sp;
        }
    }

    y = y0;
    r.pushText(rx, y, 1.18f, kCyan, "BACKEND & DISPLAY");
    y += 20.0f;

    r.pushText(rx, y, 1.0f, kTextMuted, "COMPUTE BACKEND (AUTO: VK -> GL -> CPU)");
    y += 15.0f;
    float bkW = (colW - 18.0f) / 4.0f;
    for (uint32_t i = 0; i < kBackendPrefCount; ++i) {
        BackendPref bp = BackendPref(i);
        if (button(r, st, rx + float(i) * (bkW + 6.0f), y, bkW, 26.0f,
                   backendPrefName(bp).data(), st.config.draft.backend == bp, true, 0.96f)) {
            st.config.draft.backend = bp;
            st.config.overBudgetArmed = false;
        }
    }
    y += 30.0f;
    if (st.config.draft.backend != st.config.startupBackendPref) {
        r.pushText(rx, y, 0.95f, kAmber, "RESTART TO SWITCH BACKEND");
    } else {
        char bkMsg[64];
        std::snprintf(bkMsg, sizeof(bkMsg), "ACTIVE: %s  (COMPACT VRAM + CPU OFFLOAD)", st.config.activeBackendLabel.c_str());
        r.pushText(rx, y, 0.92f, kTextMuted, bkMsg);
    }
    y += 18.0f;

    r.pushText(rx, y, 1.0f, kTextMuted, "WINDOW MODE");
    y += 15.0f;
    float halfW = (colW - 8.0f) * 0.5f;
    if (button(r, st, rx, y, halfW, 26.0f, "WINDOWED", !st.config.draft.fullscreen, true, 1.08f)) {
        st.config.draft.fullscreen = false;
    }
    if (button(r, st, rx + halfW + 8.0f, y, halfW, 26.0f, "FULLSCREEN", st.config.draft.fullscreen, true, 1.08f)) {
        st.config.draft.fullscreen = true;
    }
    y += 38.0f;

    r.pushText(rx, y, 1.0f, kTextMuted, "SWAPCHAIN PRESENT MODE");
    y += 14.0f;
    float pmW = (colW - 12.0f) / 3.0f;
    for (uint32_t i = 0; i < kPresentModeCount; ++i) {
        PresentModePref pm = PresentModePref(i);
        if (button(r, st, rx + float(i) * (pmW + 6.0f), y, pmW, 25.0f,
                   presentModeName(pm).data(), st.config.draft.presentMode == pm, true, 0.96f)) {
            st.config.draft.presentMode = pm;
        }
    }
    y += 32.0f;

    r.pushText(rx, y, 1.0f, kTextMuted, "FRAME RATE LOCK (FPS CAP)");
    y += 14.0f;
    float fpsBtnW = (colW - 25.0f) / 6.0f;
    for (size_t i = 0; i < kFpsLockPresets.size(); ++i) {
        int mark = kFpsLockPresets[i];
        bool active = (st.config.draft.targetFps == mark);
        const char* lbl = fpsLockLabel(mark);
        if (button(r, st, rx + float(i) * (fpsBtnW + 5.0f), y, fpsBtnW, 25.0f,
                   lbl, active, true, 0.88f,
                   (mark == 0) ? "No FPS cap (unlocked / display VSync)." : "Lock frame rate to exact FPS mark.")) {
            st.config.draft.targetFps = mark;
        }
    }
    y += 32.0f;

    r.pushText(rx, y, 1.0f, kTextMuted, "DEFAULT VIEW & INTERPOLATION");
    y += 14.0f;
    float triW = (colW - 12.0f) / 3.0f;
    if (button(r, st, rx, y, triW, 25.0f, st.config.draft.globeView ? "GLOBE" : "FLAT",
               st.config.draft.globeView, true, 0.94f, "Default camera projection (G).")) {
        st.config.draft.globeView = !st.config.draft.globeView;
    }
    if (button(r, st, rx + triW + 6.0f, y, triW, 25.0f,
               interpModeName(st.config.draft.interpMode).data(),
               st.config.draft.interpMode == InterpMode::BicubicAA, true, 0.94f,
               "Cycle filtering & AA: RAW, BILIN, or AA+BC (I).")) {
        st.config.draft.interpMode = InterpMode((uint32_t(st.config.draft.interpMode) + 1u) % kInterpModeCount);
    }
    if (button(r, st, rx + (triW + 6.0f) * 2.0f, y, triW, 25.0f,
               st.config.draft.showRivers ? "RIV: ON" : "RIV: OFF",
               st.config.draft.showRivers, true, 0.92f, "Show river channels overlay by default.")) {
        st.config.draft.showRivers = !st.config.draft.showRivers;
    }
    y += 32.0f;

    r.pushText(rx, y, 1.0f, kTextMuted, "HAZARDS  |  VALIDATION  |  LAUNCHER");
    y += 15.0f;
    if (button(r, st, rx, y, triW, 26.0f,
               st.config.draft.autoDisasters ? "HAZ: ON" : "HAZ: OFF",
               st.config.draft.autoDisasters, false, 0.94f)) {
        st.config.draft.autoDisasters = !st.config.draft.autoDisasters;
    }
    if (button(r, st, rx + triW + 6.0f, y, triW, 26.0f,
               st.config.draft.enableValidation ? "VAL: ON" : "VAL: OFF",
               st.config.draft.enableValidation, false, 0.94f)) {
        st.config.draft.enableValidation = !st.config.draft.enableValidation;
    }
    if (button(r, st, rx + (triW + 6.0f) * 2.0f, y, triW, 26.0f,
               st.config.draft.showLauncherOnStartup ? "LNCH: ON" : "LNCH: OFF",
               st.config.draft.showLauncherOnStartup, true, 0.92f)) {
        st.config.draft.showLauncherOnStartup = !st.config.draft.showLauncherOnStartup;
    }
    y += 36.0f;

    std::string cfgLabel = st.config.configPathHint;
    if (cfgLabel.size() > 44) cfgLabel = "..." + cfgLabel.substr(cfgLabel.size() - 41);
    r.pushText(rx, y, 0.92f, kTextMuted, "CONFIG FILE:");
    r.pushText(rx, y + 12.0f, 0.92f, kText, cfgLabel);
    if (mem.safety == MemorySafety::OverBudget) {
        r.pushText(rx, y + 28.0f, 0.92f, kHazardRed,
                   st.config.overBudgetArmed ? "ARMED: CLICK AGAIN TO FORCE OVER-BUDGET"
                                             : "WARN: RESOLUTION EXCEEDS SAFE RAM/VRAM");
    }

    // Footer actions
    float footY = cy + cardH - 50.0f;
    r.pushRect(cx, footY - 12.0f, cardW, 1.0f, kBorder);

    if (button(r, st, lx, footY, 88.0f, 32.0f, "DEFAULTS", false, true, 0.98f)) {
        st.config.defaultsRequested = true;
        st.config.overBudgetArmed = false;
    }
    if (button(r, st, lx + 95.0f, footY, 108.0f, 32.0f, "DESIGN WORLD", false, true, 0.95f)) {
        st.config.designWorldRequested = true;
    }
    if (button(r, st, lx + 210.0f, footY, 92.0f, 32.0f, "EARTH ERAS", false, false, 0.95f,
               "Load one of 5 built-in paleogeographic Earth eras.")) {
        st.eraModal.open = true;
        st.eraModal.selected = st.activeEarthEra;
    }
    if (button(r, st, lx + 309.0f, footY, 62.0f, 32.0f, "HELP", false, true, 1.0f,
               "Open Field Guide (F1).")) {
        st.help.open = true;
    }

    if (isLauncher) {
        if (button(r, st, cx + cardW - 270.0f, footY, 84.0f, 32.0f, "QUIT", false, true, 1.1f)) {
            st.config.quitRequested = true;
        }
        const char* launchLabel = (mem.safety == MemorySafety::OverBudget && st.config.overBudgetArmed)
                                      ? "FORCE LAUNCH!" : "LAUNCH WORLD";
        if (button(r, st, cx + cardW - 176.0f, footY, 152.0f, 32.0f, launchLabel, true, false, 1.14f)) {
            if (mem.safety == MemorySafety::OverBudget && !st.config.overBudgetArmed) {
                st.config.overBudgetArmed = true;
            } else {
                st.config.overBudgetArmed = false;
                st.config.launchRequested = true;
            }
        }
    } else {
        if (button(r, st, cx + cardW - 270.0f, footY, 86.0f, 32.0f, "CANCEL", false, true, 1.1f)) {
            st.config.overBudgetArmed = false;
            st.config.cancelRequested = true;
        }
        const char* applyLabel = (mem.safety == MemorySafety::OverBudget && st.config.overBudgetArmed)
                                     ? "FORCE APPLY!" : "APPLY & SAVE";
        if (button(r, st, cx + cardW - 174.0f, footY, 150.0f, 32.0f, applyLabel, true, false, 1.14f)) {
            if (mem.safety == MemorySafety::OverBudget && !st.config.overBudgetArmed) {
                st.config.overBudgetArmed = true;
            } else {
                st.config.overBudgetArmed = false;
                st.config.applyRequested = true;
            }
        }
    }
}

void Hud::drawEraModal(IHudCanvas& r, float viewW, float viewH, HudState& st) {
    if (!st.eraModal.open) return;
    st.wantCaptureMouse = true;

    const float mw = std::min(720.0f, viewW - 40.0f);
    const float mh = std::min(430.0f, viewH - 40.0f);
    const float mx = (viewW - mw) * 0.5f;
    const float my = (viewH - mh) * 0.5f;

    r.pushRect(0.0f, 0.0f, viewW, viewH, kBackdropDim);
    r.pushRect(mx, my, mw, mh, kBgModal);
    r.pushRect(mx, my, mw, 52.0f, kBgHeader);
    r.pushRect(mx, my + 51.0f, mw, 1.0f, kBorder);
    r.pushRectOutline(mx, my, mw, mh, 1.0f, kBorder);

    r.pushRect(mx + 16.0f, my + 14.0f, 6.0f, 24.0f, kAmber);
    r.pushText(mx + 30.0f, my + 12.0f, 1.75f, kText, "EARTH ERA PRESETS");
    r.pushText(mx + 30.0f, my + 32.0f, 1.0f, kTextMuted, "PRECOMPUTED 512x256 PALEOGEOGRAPHY, ELEVATION, ICE & CLIMATE  |  ESC TO CLOSE");

    float closeX = mx + mw - 74.0f;
    float closeY = my + 12.0f;
    bool closeHov = hitRect(st.mouseX, st.mouseY, closeX, closeY, 58.0f, 28.0f);
    r.pushRect(closeX, closeY, 58.0f, 28.0f, closeHov ? kBtnHover : kBtnIdle);
    r.pushRectOutline(closeX, closeY, 58.0f, 28.0f, 1.0f, closeHov ? kAmber : kBorder);
    r.pushText(closeX + 14.0f, closeY + 10.0f, 1.02f, kText, "CLOSE");
    if (closeHov && st.mousePressed) st.eraModal.open = false;

    float y = my + 68.0f;
    const float cardW = mw - 36.0f;
    const float cardH = 52.0f;
    for (uint32_t i = 0; i < kEarthEraCount; ++i) {
        EarthEra era = EarthEra(i);
        bool selected = (st.eraModal.selected == era);
        bool isCurrent = (st.activeEarthEra == era);
        float bx = mx + 18.0f;
        bool hov = hitRect(st.mouseX, st.mouseY, bx, y, cardW, cardH);

        r.pushRect(bx, y, cardW, cardH, selected ? kCyanBg : (hov ? kBtnHover : kBtnIdle));
        r.pushRectOutline(bx, y, cardW, cardH, 1.0f, selected ? kCyan : (isCurrent ? kAmber : kBorder));

        r.pushText(bx + 14.0f, y + 10.0f, 1.25f, selected ? kCyan : kText, earthEraName(era).data());
        float tagX = bx + 180.0f;
        r.pushText(tagX, y + 11.0f, 1.0f, kAmber, earthEraShortName(era).data());
        if (isCurrent) {
            r.pushText(tagX + 94.0f, y + 11.0f, 0.95f, kGreen, "[ACTIVE]");
        }
        r.pushText(bx + 14.0f, y + 30.0f, 0.96f, kTextMuted, earthEraSummary(era).data());

        // Right-aligned quick load button inside each era row
        float lbW = 92.0f;
        float lbX = bx + cardW - lbW - 10.0f;
        float lbY = y + 11.0f;
        bool lbHov = hitRect(st.mouseX, st.mouseY, lbX, lbY, lbW, 30.0f);
        r.pushRect(lbX, lbY, lbW, 30.0f, lbHov ? kAmberBg : kBgInput);
        r.pushRectOutline(lbX, lbY, lbW, 30.0f, 1.0f, lbHov ? kAmber : (selected ? kCyan : kBorder));
        r.pushText(lbX + 16.0f, lbY + 10.0f, 1.02f, lbHov ? kAmber : kText, "LOAD ERA");

        if (lbHov && st.mousePressed) {
            st.eraModal.selected = era;
            st.eraModal.loadRequested = true;
            st.eraModal.open = false;
        } else if (hov && st.mousePressed) {
            st.eraModal.selected = era;
        }
        y += cardH + 8.0f;
    }

    float footY = my + mh - 48.0f;
    if (button(r, st, mx + mw - 180.0f, footY, 162.0f, 32.0f, "LOAD SELECTED ERA", true, false, 1.08f)) {
        st.eraModal.loadRequested = true;
        st.eraModal.open = false;
    }
    if (button(r, st, mx + 18.0f, footY, 92.0f, 32.0f, "CANCEL", false, true, 1.05f)) {
        st.eraModal.open = false;
    }
}

void Hud::buildLauncher(IHudCanvas& r, float viewW, float viewH, HudState& st) {
    st.wantCaptureMouse = true;
    st.tooltipText.clear();
    r.beginHudFrame();

    HudColor gridCol{ 0.10f, 0.16f, 0.22f, 0.32f };
    for (float x = 0.0f; x < viewW; x += 48.0f) r.pushRect(x, 0.0f, 1.0f, viewH, gridCol);
    for (float y = 0.0f; y < viewH; y += 48.0f) r.pushRect(0.0f, y, viewW, 1.0f, gridCol);

    float origMX = st.mouseX;
    float origMY = st.mouseY;
    bool origPressed = st.mousePressed;
    if (st.help.open || st.eraModal.open) {
        st.mouseX = -9999.0f;
        st.mouseY = -9999.0f;
        st.mousePressed = false;
    }

    drawConfigCard(r, viewW, viewH, st, true);

    if (st.eraModal.open && !st.help.open) {
        st.mouseX = origMX;
        st.mouseY = origMY;
        st.mousePressed = origPressed;
        drawEraModal(r, viewW, viewH, st);
    }
    if (st.help.open) {
        st.mouseX = origMX;
        st.mouseY = origMY;
        st.mousePressed = origPressed;
        drawHelpModal(r, viewW, viewH, st.help, origMX, origMY, origPressed, st.wantCaptureMouse);
    } else if (!st.eraModal.open && !st.tooltipText.empty()) {
        drawTooltip(r, viewW, viewH, st.tooltipAnchorX, st.tooltipAnchorY, st.tooltipText);
    }

    st.mousePressed = false;
    st.mouseReleased = false;
}

void Hud::buildAndHandle(IHudCanvas& r, float viewW, float viewH, HudState& st,
                         const CursorTelemetry& tel, const PlanetVitals& vitals,
                         const std::vector<PlanetHistorySample>& history) {
    st.wantCaptureMouse = false;
    st.tooltipText.clear();
    r.beginHudFrame();

    bool modalOpen = st.config.open || st.help.open || st.eraModal.open;
    float origMX = st.mouseX;
    float origMY = st.mouseY;
    bool origPressed = st.mousePressed;
    if (modalOpen) {
        st.mouseX = -9999.0f;
        st.mouseY = -9999.0f;
        st.mousePressed = false;
    }

    // ------------------------------------------------------------------
    // 1. TOP BAR — Fits all 10 lenses + VITALS + GLOBE/FLAT + HELP cleanly at 1280x720
    // ------------------------------------------------------------------
    const float topH = 44.0f;
    r.pushRect(0.0f, 0.0f, viewW, topH, kBgHeader);
    r.pushRect(0.0f, topH - 1.0f, viewW, 1.0f, kBorder);
    if (hit(origMX, origMY, 0.0f, 0.0f, viewW, topH)) {
        st.wantCaptureMouse = true;
    }

    r.pushRect(8.0f, 11.0f, 5.0f, 22.0f, kAmber);
    r.pushText(18.0f, 10.0f, 1.65f, kText, "LITHOS");
    char ageBuf[64];
    if (st.targetFps > 0) {
        std::snprintf(ageBuf, sizeof(ageBuf), "%.2f Ma | %s | %.0f/%d FPS",
                      st.timeMa, seasonLabel(st.seasonPhase), st.fps, st.targetFps);
    } else {
        std::snprintf(ageBuf, sizeof(ageBuf), "%.2f Ma | %s | %.0f FPS",
                      st.timeMa, seasonLabel(st.seasonPhase), st.fps);
    }
    r.pushText(18.0f, 28.0f, 0.94f, kTextMuted, ageBuf);

    // Compact playback controls (sized to fit 10 lenses + VITALS + EARTH cleanly at 1280x720)
    float cx = 166.0f;
    if (button(r, st, cx, 8.0f, 36.0f, 28.0f, st.paused ? "PLAY" : "PAUS", st.paused, false, 0.86f,
               "Play/pause simulation (Space).")) {
        st.paused = !st.paused;
    }
    cx += 38.0f;
    if (button(r, st, cx, 8.0f, 28.0f, 28.0f, "STP", false, true, 0.86f,
               "Advance one simulation step.")) {
        st.stepOnceRequested = true;
    }
    cx += 30.0f;
    const char* rShort = (st.regime == TimeRegime::Weather)  ? "DAY/S" :
                         (st.regime == TimeRegime::Seasons)  ? "YR/S"  :
                         (st.regime == TimeRegime::Glacial)  ? "KYR/S" : "MYR/S";
    if (button(r, st, cx, 8.0f, 38.0f, 28.0f, rShort, true, true, 0.84f,
               "Cycle time regime: Days, Years, Millennia, or Megayears per sec.")) {
        st.regime = TimeRegime((uint32_t(st.regime) + 1u) % 4u);
        st.showToast(std::string("Time Regime: ") + std::string(regimeName(st.regime)));
    }
    cx += 40.0f;
    if (button(r, st, cx, 8.0f, 25.0f, 28.0f, simSpeedLabel(st.simSpeed),
               st.simSpeed > 1.01f || st.simSpeed < 0.99f, false, 0.84f,
               "Cycle global simulation speed multiplier (0.25x - 4x).")) {
        st.cycleSimSpeedRequested = true;
    }
    cx += 27.0f;
    slider(r, st, 100, cx, 7.0f, 52.0f, "WARP", st.timeWarp, 0.05f, 2.50f, "%.1fx",
           "Fine-tune rate within the active time regime.");
    cx += 56.0f;
    char fpsBtn[16];
    std::snprintf(fpsBtn, sizeof(fpsBtn), (st.targetFps > 0) ? "%d" : "MAX", st.targetFps);
    if (button(r, st, cx, 8.0f, 32.0f, 28.0f, fpsBtn, st.targetFps > 0, true, 0.82f,
               "Frame rate lock (Click or F4 to cycle MAX/30/60/120/144/240).")) {
        st.cycleTargetFpsRequested = true;
    }
    cx += 34.0f;

    // Right action buttons (laid out right-to-left first so we know exact lens budget)
    float rx = viewW - 8.0f;
    char cfgLabel[32];
    std::snprintf(cfgLabel, sizeof(cfgLabel), "CFG[%s]", st.config.activeBackendLabel.c_str());
    float cfgW = std::max(54.0f, r.measureText(0.84f, cfgLabel) + 6.0f);
    rx -= cfgW;
    if (button(r, st, rx, 8.0f, cfgW, 28.0f, cfgLabel, st.config.open, false, 0.84f,
               "Open Settings (F10).")) {
        st.openConfigRequested = true;
    }
    rx -= 35.0f;
    if (button(r, st, rx, 8.0f, 32.0f, 28.0f, "HELP", st.help.open, true, 0.84f,
               "Open Field Guide & science docs (F1).")) {
        st.help.open = !st.help.open;
    }
    rx -= 40.0f;
    if (button(r, st, rx, 8.0f, 37.0f, 28.0f, interpModeName(st.interpMode).data(),
               st.interpMode == InterpMode::BicubicAA, true, 0.84f,
               "Cycle Interpolation & AA mode: RAW / BILIN / AA+BC (I).")) {
        st.cycleInterpRequested = true;
    }
    rx -= 41.0f;
    if (button(r, st, rx, 8.0f, 38.0f, 28.0f, st.toggles.globeView ? "GLOBE" : "FLAT",
               st.toggles.globeView, true, 0.84f,
               "Switch between 2D Flat map and 3D Globe view (G).")) {
        st.toggleGlobeRequested = true;
    }
    rx -= 34.0f;
    if (button(r, st, rx, 8.0f, 31.0f, 28.0f, "LOAD", false, true, 0.84f,
               "Load saved snapshot (F9).")) {
        st.loadRequested = true;
    }
    rx -= 34.0f;
    if (button(r, st, rx, 8.0f, 31.0f, 28.0f, "SAVE", false, true, 0.84f,
               "Save world snapshot (F5).")) {
        st.saveRequested = true;
    }
    rx -= 30.0f;
    if (button(r, st, rx, 8.0f, 27.0f, 28.0f, "NEW", false, false, 0.84f,
               "Generate new random planet (R).")) {
        st.regenerateRequested = true;
    }
    rx -= 38.0f;
    if (button(r, st, rx, 8.0f, 35.0f, 28.0f, "SLICE", st.toggles.sliceOpen, true, 0.84f,
               "Toggle crust cross-section drawer (Tab).")) {
        st.toggles.sliceOpen = !st.toggles.sliceOpen;
    }
    rx -= 34.0f;
    if (button(r, st, rx, 8.0f, 31.0f, 28.0f, "RIFT", st.toggles.riftLabMode, true, 0.84f,
               "Toggle minimal Continent & Rift Lab mode (no weather clutter).")) {
        st.toggles.riftLabMode = !st.toggles.riftLabMode;
    }
    rx -= 39.0f;
    if (button(r, st, rx, 8.0f, 36.0f, 28.0f, "VITALS", st.toggles.vitalsOpen, true, 0.82f,
               "Toggle Planet Vitals & Deep-Time History charts (V).")) {
        st.toggles.vitalsOpen = !st.toggles.vitalsOpen;
    }
    rx -= 34.0f;
    if (button(r, st, rx, 8.0f, 31.0f, 28.0f, "CLIM", st.toggles.climatePanelOpen, true, 0.84f,
               "Toggle climate, CO2 & auto-disaster drawer (C).")) {
        st.toggles.climatePanelOpen = !st.toggles.climatePanelOpen;
    }
    rx -= 39.0f;
    if (button(r, st, rx, 8.0f, 36.0f, 28.0f, "EARTH", st.eraModal.open, false, 0.84f,
               "Load one of 5 paleogeographic Earth eras with real plates.")) {
        st.eraModal.open = !st.eraModal.open;
        st.eraModal.selected = st.activeEarthEra;
    }
    rx -= 26.0f;
    if (button(r, st, rx, 8.0f, 23.0f, 28.0f, "BP", false, true, 0.86f,
               "Open World Blueprint Editor to draw plates & hotspots.")) {
        st.openBlueprintRequested = true;
    }

    // All 10 Diagnostic View Lenses (1..9, 0) fill cleanly between cx and rx - 6
    const float lensLimit = rx - 5.0f;
    for (uint32_t i = 0; i < kLensCount; ++i) {
        ViewLens l = ViewLens(i);
        const char* nm = lensName(l).data();
        float bw = std::max(28.0f, r.measureText(0.84f, nm) + 6.0f);
        if (cx + bw > lensLimit) break;
        if (button(r, st, cx, 8.0f, bw, 28.0f, nm, st.activeLens == l, false, 0.84f, lensTooltip(l))) {
            st.activeLens = l;
        }
        cx += bw + 2.0f;
    }

    // ------------------------------------------------------------------
    // 2. LEFT TOOL RAIL — Terrain/Province/Biome Brushes, Disasters & Overlays
    // ------------------------------------------------------------------
    static constexpr BrushTool kSandboxTools[] = {
        BrushTool::Inspect, BrushTool::RaiseCrust, BrushTool::LowerTrench,
        BrushTool::SunkenCrust, BrushTool::Mountain, BrushTool::VolcanicArc,
        BrushTool::RiftZone, BrushTool::IgneousProvince, BrushTool::Rainforest,
        BrushTool::BiomePainter, BrushTool::SeedCraton, BrushTool::Hotspot,
        BrushTool::Moisture, BrushTool::Heat, BrushTool::Ice, BrushTool::PlatePush
    };
    static constexpr BrushTool kDisasterTools[] = {
        BrushTool::Eruption, BrushTool::Quake, BrushTool::Tsunami, BrushTool::Cyclone
    };
    constexpr size_t kNumSandbox = sizeof(kSandboxTools) / sizeof(kSandboxTools[0]);
    constexpr size_t kNumDisaster = sizeof(kDisasterTools) / sizeof(kDisasterTools[0]);

    const float railW = 160.0f;
    const float railX = 10.0f;
    const float railY = topH + 10.0f;
#if defined(__ANDROID__) || defined(LITHOS_ANDROID_LITE)
    const float bh = 18.0f;
    const float step = 19.5f;
#else
    const float bh = 16.0f;
    const float step = 17.5f;
#endif
    const bool showBiomePicker = (st.activeBrush == BrushTool::BiomePainter);
    const float pickerH = showBiomePicker ? 22.0f : 0.0f;
    const float estRailH = 20.0f + float(kNumSandbox) * step + pickerH + 20.0f + float(kNumDisaster) * step + 166.0f;
    const float railH = std::min(viewH - railY - 10.0f, estRailH);

    r.pushRect(railX, railY, railW, railH, kBgPanel);
    r.pushRectOutline(railX, railY, railW, railH, 1.0f, kBorder);
    if (hit(origMX, origMY, railX, railY, railW, railH)) {
        st.wantCaptureMouse = true;
    }

    float ty = railY + 6.0f;
    r.pushText(railX + 8.0f, ty, 0.96f, kTextMuted, "SANDBOX TOOLS");
    ty += 12.0f;

    const float qW = 17.0f;
    const float mainBW = railW - 14.0f - qW - 3.0f;

    for (size_t i = 0; i < kNumSandbox; ++i) {
        BrushTool bt = kSandboxTools[i];
        bool accentCyan = (bt == BrushTool::Inspect || bt == BrushTool::SunkenCrust ||
                           bt == BrushTool::Rainforest || bt == BrushTool::BiomePainter ||
                           bt == BrushTool::RiftZone);
        if (button(r, st, railX + 7.0f, ty, mainBW, bh, brushName(bt).data(),
                   st.activeBrush == bt, accentCyan, 0.84f, brushTooltip(bt))) {
            st.activeBrush = bt;
        }
        helpChip(r, st, railX + 7.0f + mainBW + 3.0f, ty, qW, bh, brushTooltip(bt));
        ty += step;

        if (bt == BrushTool::BiomePainter && showBiomePicker) {
            const float pX = railX + 7.0f;
            const float pW = railW - 14.0f;
            const float arrW = 20.0f;
            if (button(r, st, pX, ty, arrW, 19.0f, "<", false, true, 0.92f, "Previous Earth biome (of 26).")) {
                st.paintBiomeId = (st.paintBiomeId + kBiomeCount - 1u) % kBiomeCount;
            }
            if (button(r, st, pX + pW - arrW, ty, arrW, 19.0f, ">", false, true, 0.92f, "Next Earth biome (of 26).")) {
                st.paintBiomeId = (st.paintBiomeId + 1u) % kBiomeCount;
            }
            const BiomeSpec& bs = kBiomeSpecs[std::min(st.paintBiomeId, kBiomeCount - 1u)];
            r.pushRect(pX + arrW + 2.0f, ty, pW - arrW * 2.0f - 4.0f, 19.0f, { 0.03f, 0.055f, 0.08f, 0.95f });
            r.pushRectOutline(pX + arrW + 2.0f, ty, pW - arrW * 2.0f - 4.0f, 19.0f, 1.0f, kCyan);
            r.pushRect(pX + arrW + 5.0f, ty + 3.5f, 8.0f, 12.0f, { bs.r, bs.g, bs.b, 1.0f });
            r.pushText(pX + arrW + 16.0f, ty + 5.5f, 0.84f, kText, bs.shortName);
            ty += 22.0f;
        }
    }

    ty += 3.0f;
    r.pushRect(railX + 7.0f, ty - 1.5f, railW - 14.0f, 1.0f, kBorder);
    ty += 3.0f;
    r.pushText(railX + 8.0f, ty, 0.96f, kHazardRed, "DISASTERS");
    ty += 12.0f;

    for (size_t i = 0; i < kNumDisaster; ++i) {
        BrushTool bt = kDisasterTools[i];
        bool active = (st.activeBrush == bt);
        float bx = railX + 7.0f;
        bool hov = hit(st.mouseX, st.mouseY, bx, ty, mainBW, bh);
        if (hov) {
            st.wantCaptureMouse = true;
            st.tooltipText = brushTooltip(bt);
            st.tooltipAnchorX = bx;
            st.tooltipAnchorY = ty + bh + 4.0f;
        }
        r.pushRect(bx, ty, mainBW, bh, active ? kHazardBg : (hov ? kBtnHover : kBtnIdle));
        r.pushRectOutline(bx, ty, mainBW, bh, 1.0f, active ? kHazardRed : (hov ? kHazardRed : kBorder));
        float tw = r.measureText(0.86f, brushName(bt).data());
        float th = float(FontAtlasData::kGlyphH) * 0.86f;
        r.pushText(bx + (mainBW - tw) * 0.5f, ty + (bh - th) * 0.5f, 0.86f,
                   active ? kHazardRed : kText, brushName(bt).data());
        if (hov && st.mousePressed) st.activeBrush = bt;

        helpChip(r, st, bx + mainBW + 3.0f, ty, qW, bh, brushTooltip(bt));
        ty += step;
    }

    ty += 3.0f;
    slider(r, st, 200, railX + 8.0f, ty, railW - 16.0f, "RADIUS", st.brushRadius, 0.01f, 0.16f, "%.2f",
           "World-space brush or disaster trigger radius.");
    ty += 27.0f;
    slider(r, st, 201, railX + 8.0f, ty, railW - 16.0f, "STRENGTH", st.brushStrength, 0.05f, 1.00f, "%.2f",
           "Intensity of sculpting or disaster energy injection.");
    ty += 29.0f;

    r.pushRect(railX + 7.0f, ty - 2.0f, railW - 14.0f, 1.0f, kBorder);
    ty += 3.0f;
    r.pushText(railX + 8.0f, ty, 0.92f, kTextMuted, "OVERLAYS");
    ty += 11.0f;

    float halfW = (railW - 18.0f) * 0.5f;
    if (st.worldHasFullWeather) {
        if (button(r, st, railX + 7.0f, ty, halfW, 18.0f, "CLOUDS", st.toggles.clouds, true, 0.84f,
                   "Toggle 3-layer GCM cloud decks & storms (clear oceans preserved).")) {
            st.toggles.clouds = !st.toggles.clouds;
        }
    } else {
        st.toggles.clouds = false;
        button(r, st, railX + 7.0f, ty, halfW, 18.0f, "CLD:OFF", false, false, 0.80f,
               "Full weather & clouds disabled when this world was created (enable in Config for new worlds).");
    }
    if (button(r, st, railX + 11.0f + halfW, ty, halfW, 18.0f, "RIFT LAB", st.toggles.riftLabMode, true, 0.78f,
               "Toggle minimal Continent & Rift Lab simulation mode.")) {
        st.toggles.riftLabMode = !st.toggles.riftLabMode;
    }
    ty += 20.0f;
    if (button(r, st, railX + 7.0f, ty, halfW, 18.0f, "FAULTS", st.toggles.plateBoundaries, true, 0.84f,
               "Toggle coherent tectonic plate boundary overlay.")) {
        st.toggles.plateBoundaries = !st.toggles.plateBoundaries;
    }
    if (button(r, st, railX + 11.0f + halfW, ty, halfW, 18.0f, "GRID", st.toggles.gridLines, true, 0.84f,
               "Toggle latitude/longitude graticule & equator line.")) {
        st.toggles.gridLines = !st.toggles.gridLines;
    }
    ty += 20.0f;
    if (button(r, st, railX + 7.0f, ty, halfW, 18.0f, "RIVERS", st.toggles.showRivers, true, 0.84f,
               "Toggle downhill river channel network overlay.")) {
        st.toggles.showRivers = !st.toggles.showRivers;
    }
    if (button(r, st, railX + 11.0f + halfW, ty, halfW, 18.0f, "CURRENTS", st.toggles.showCurrents, true, 0.80f,
               "Toggle animated ocean surface gyre current streaks.")) {
        st.toggles.showCurrents = !st.toggles.showCurrents;
    }
    ty += 20.0f;
    if (button(r, st, railX + 7.0f, ty, halfW, 18.0f, interpModeName(st.interpMode).data(),
               st.interpMode == InterpMode::BicubicAA, true, 0.84f,
               "Cycle filtering & AA: RAW / BILIN / AA+BC (I).")) {
        st.cycleInterpRequested = true;
    }
    if (button(r, st, railX + 11.0f + halfW, ty, halfW, 18.0f, "VITALS", st.toggles.vitalsOpen, false, 0.84f,
               "Toggle Planet Vitals & Deep-Time History drawer (V).")) {
        st.toggles.vitalsOpen = !st.toggles.vitalsOpen;
    }

    // ------------------------------------------------------------------
    // 3. RIGHT COLLAPSIBLE CLIMATE, AUTO CO2 & AUTO-DISASTER DRAWER
    // ------------------------------------------------------------------
    float rightStackY = topH + 10.0f;
    const float climW = 220.0f;
    if (st.toggles.climatePanelOpen) {
        const float cxp = viewW - climW - 10.0f;
        const float cyp = rightStackY;
        const float ch = 322.0f;

        r.pushRect(cxp, cyp, climW, ch, kBgPanel);
        r.pushRectOutline(cxp, cyp, climW, ch, 1.0f, kBorder);
        if (hit(origMX, origMY, cxp, cyp, climW, ch)) {
            st.wantCaptureMouse = true;
        }

        float sy = cyp + 9.0f;
        r.pushText(cxp + 10.0f, sy, 1.08f, kCyan, "PLANETARY FORCING");
        sy += 18.0f;
        slider(r, st, 300, cxp + 10.0f, sy, climW - 20.0f, "AXIAL TILT", st.climate.axialTiltDeg, 0.0f, 45.0f, "%.1f deg",
               "Controls seasonal strength & ITCZ latitude swing."); sy += 34.0f;
        slider(r, st, 301, cxp + 10.0f, sy, climW - 20.0f, "SOLAR LUM",  st.climate.solarLuminosity, 0.7f, 1.35f, "%.2fx",
               "Incoming solar energy driving global temperature."); sy += 34.0f;
        slider(r, st, 302, cxp + 10.0f, sy, climW - 20.0f, "CO2 / GHG",  st.climate.greenhouseCO2, 0.25f, 6.00f, "%.2fx",
               "Greenhouse warming & CO2 vegetation fertilization."); sy += 34.0f;
        slider(r, st, 303, cxp + 10.0f, sy, climW - 20.0f, "SEA LEVEL",  st.climate.seaLevelOffset, -1.5f, 1.50f, "%+.2f km",
               "Raise or drop global ocean baseline relative to land."); sy += 34.0f;
        slider(r, st, 304, cxp + 10.0f, sy, climW - 20.0f, "EROSION",    st.climate.erosionRate, 0.0f, 3.00f, "%.2fx",
               "Hydraulic, glacial & thermal weathering speed."); sy += 34.0f;
        slider(r, st, 305, cxp + 10.0f, sy, climW - 20.0f, "TECTONICS",  st.climate.tectonicScale, 0.0f, 3.00f, "%.2fx",
               "Global tectonic plate drift & orogeny multiplier."); sy += 36.0f;

        if (button(r, st, cxp + 10.0f, sy, climW - 42.0f, 22.0f,
                   st.climate.autoCO2 ? "AUTO CO2: ON" : "AUTO CO2: OFF",
                   st.climate.autoCO2, true, 0.90f,
                   "Evolve CO2 from volcanic/LIP outgassing vs silicate weathering.")) {
            st.climate.autoCO2 = !st.climate.autoCO2;
        }
        helpChip(r, st, cxp + climW - 28.0f, sy, 18.0f, 22.0f,
                 "Volcanism & flood basalts add CO2; warm rain & basalt weathering draw it down.");
        sy += 27.0f;

        if (button(r, st, cxp + 10.0f, sy, climW - 42.0f, 22.0f,
                   st.climate.autoDisasters ? "AUTO DISASTERS: ON" : "AUTO DISASTERS: OFF",
                   st.climate.autoDisasters, false, 0.90f,
                   "Allow natural eruptions, quakes, tsunamis & cyclones to spawn automatically.")) {
            st.climate.autoDisasters = !st.climate.autoDisasters;
        }
        helpChip(r, st, cxp + climW - 28.0f, sy, 18.0f, 22.0f,
                 "Natural hazards spawn from real magma, fault stress & warm tropical ocean lows.");

        rightStackY = cyp + ch + 8.0f;
    }

    // ------------------------------------------------------------------
    // 3B. PLANET VITALS & DEEP-TIME HISTORY CHARTS DRAWER
    // ------------------------------------------------------------------
    if (st.toggles.vitalsOpen) {
        const float vw = 286.0f;
        const float vh = 266.0f;
        const float vx = st.toggles.climatePanelOpen
                             ? (viewW - climW - 20.0f - vw)
                             : (viewW - vw - 10.0f);
        const float vy = topH + 10.0f;

        r.pushRect(vx, vy, vw, vh, kBgPanel);
        r.pushRectOutline(vx, vy, vw, vh, 1.0f, kBorder);
        if (hit(origMX, origMY, vx, vy, vw, vh)) {
            st.wantCaptureMouse = true;
        }

        r.pushText(vx + 10.0f, vy + 9.0f, 1.04f, kAmber, "PLANET VITALS  |  HISTORY");
        if (button(r, st, vx + vw - 26.0f, vy + 6.0f, 18.0f, 16.0f, "X", false, false, 0.85f,
                   "Close Planet Vitals drawer (V).")) {
            st.toggles.vitalsOpen = false;
        }

        char vRow1[64], vRow2[64], vRow3[64], vRow4[64];
        float totalIcePct = (vitals.seaIceFraction + vitals.landIceFraction) * 100.0f;
        std::snprintf(vRow1, sizeof(vRow1), "TMP %+5.1fC   ALB %.2f", vitals.meanTempC, vitals.globalAlbedo);
        std::snprintf(vRow2, sizeof(vRow2), "LND %4.1f%%   ICE %4.1f%%", vitals.landFraction * 100.0f, totalIcePct);
        std::snprintf(vRow3, sizeof(vRow3), "FLR %4.1f%%   CO2 %.2fx%s",
                      vitals.floraFraction * 100.0f, st.climate.greenhouseCO2,
                      st.climate.autoCO2 ? "*" : "");
        std::snprintf(vRow4, sizeof(vRow4), "VOL %.2f LIP %.1f%% C:%+.2f",
                      vitals.volcanicFlux, vitals.lipBasaltFrac * 100.0f,
                      vitals.co2OutgasRate - vitals.silicateWeathering);

        r.pushText(vx + 10.0f, vy + 27.0f, 0.94f, kText, vRow1);
        r.pushText(vx + 10.0f, vy + 40.0f, 0.94f, kCyan, vRow2);
        r.pushText(vx + 10.0f, vy + 53.0f, 0.94f, kGreen, vRow3);
        r.pushText(vx + 10.0f, vy + 66.0f, 0.90f, kTextMuted, vRow4);

        // Chart 1: Temperature (Amber) & CO2 Ratio (Cyan)
        float c1x = vx + 10.0f;
        float c1y = vy + 82.0f;
        float cw = vw - 20.0f;
        float ch = 78.0f;
        r.pushRect(c1x, c1y, cw, ch, kBgInput);
        r.pushRectOutline(c1x, c1y, cw, ch, 1.0f, kBorder);
        float zeroTempY = c1y + ch - 1.0f - (45.0f / 90.0f) * (ch - 2.0f);
        r.pushRect(c1x + 1.0f, zeroTempY, cw - 2.0f, 1.0f, { 0.25f, 0.34f, 0.42f, 0.6f });
        r.pushText(c1x + 4.0f, c1y + 3.0f, 0.80f, kAmber, "TEMP [-45..+45C]");
        r.pushText(c1x + cw - 92.0f, c1y + 3.0f, 0.80f, kCyan, "CO2 [0.2..6x]");
        drawHistorySeries(r, c1x + 2.0f, c1y + 12.0f, cw - 4.0f, ch - 14.0f, history,
                          [](const PlanetHistorySample& s) { return s.meanTempC; }, -45.0f, 45.0f, kAmber);
        drawHistorySeries(r, c1x + 2.0f, c1y + 12.0f, cw - 4.0f, ch - 14.0f, history,
                          [](const PlanetHistorySample& s) { return s.co2Ratio; }, 0.2f, 6.0f, kCyan);

        // Chart 2: Ice % (Cyan-White), Flora % (Green), Magma Flux (Red)
        float c2y = c1y + ch + 8.0f;
        r.pushRect(c1x, c2y, cw, ch, kBgInput);
        r.pushRectOutline(c1x, c2y, cw, ch, 1.0f, kBorder);
        r.pushText(c1x + 4.0f, c2y + 3.0f, 0.80f, kText, "ICE%");
        r.pushText(c1x + 44.0f, c2y + 3.0f, 0.80f, kGreen, "FLORA%");
        r.pushText(c1x + 100.0f, c2y + 3.0f, 0.80f, kHazardRed, "MAGMA");
        char spanBuf[48];
        if (history.size() >= 2) {
            std::snprintf(spanBuf, sizeof(spanBuf), "%.1f..%.1f Ma",
                          history.front().timeMa, history.back().timeMa);
        } else {
            std::snprintf(spanBuf, sizeof(spanBuf), "%zu PTS", history.size());
        }
        r.pushText(c1x + cw - r.measureText(0.78f, spanBuf) - 4.0f, c2y + 3.0f, 0.78f, kTextMuted, spanBuf);
        drawHistorySeries(r, c1x + 2.0f, c2y + 12.0f, cw - 4.0f, ch - 14.0f, history,
                          [](const PlanetHistorySample& s) { return s.icePct; }, 0.0f, 100.0f, kText);
        drawHistorySeries(r, c1x + 2.0f, c2y + 12.0f, cw - 4.0f, ch - 14.0f, history,
                          [](const PlanetHistorySample& s) { return s.floraPct; }, 0.0f, 100.0f, kGreen);
        drawHistorySeries(r, c1x + 2.0f, c2y + 12.0f, cw - 4.0f, ch - 14.0f, history,
                          [](const PlanetHistorySample& s) { return s.magmaFlux * 100.0f; }, 0.0f, 100.0f, kHazardRed);

        if (!st.toggles.climatePanelOpen) {
            rightStackY = vy + vh + 8.0f;
        }
    }

    // ------------------------------------------------------------------
    // 4. BOTTOM CROSS-SECTION SLICE HEADER & DEPTH TICKS
    // ------------------------------------------------------------------
    if (st.toggles.sliceOpen) {
        SliceDrawerRect sr = computeSliceRect(viewW, viewH, st.toggles);
        if (hit(origMX, origMY, sr.x, sr.y - 22.0f, sr.w, sr.h + 22.0f)) {
            st.wantCaptureMouse = true;
        }
        r.pushRect(sr.x, sr.y - 22.0f, sr.w, 22.0f, kBgHeader);
        r.pushRectOutline(sr.x, sr.y - 22.0f, sr.w, 22.0f, 1.0f, kBorder);

        char sliceHdr[96];
        std::snprintf(sliceHdr, sizeof(sliceHdr), "CRUST CROSS-SECTION  |  %.0f KM  |  A (AMBER) -> B (CYAN)",
                      st.sliceLengthKm);
        r.pushText(sr.x + 8.0f, sr.y - 16.0f, 1.08f, kCyan, sliceHdr);

        const char* depthLabels[5] = { "+14", "  0", "-25", "-50", "-100" };
        const float depthFrac[5]   = { 0.03f, 0.11f, 0.29f, 0.48f, 0.85f };
        for (int i = 0; i < 5; ++i) {
            float ly = sr.y + sr.h * depthFrac[i];
            r.pushRect(sr.x + 3.0f, ly, 34.0f, 12.0f, { 0.02f, 0.04f, 0.06f, 0.72f });
            r.pushText(sr.x + 5.0f, ly + 2.0f, 1.0f, kText, depthLabels[i]);
        }

        // Close (X) button directly on the bottom Cross-Section drawer header
        if (button(r, st, sr.x + sr.w - 24.0f, sr.y - 20.0f, 18.0f, 18.0f, "X", false, false, 0.90f,
                   "Close cross-section drawer (Tab to reopen).")) {
            st.toggles.sliceOpen = false;
        }

        float lx = sr.x + sr.w - 336.0f;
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
    // 5. CURSOR TELEMETRY CHIP (26 Biomes, Hydrology, Provinces, Currents & Hazards)
    // ------------------------------------------------------------------
    if (tel.valid) {
        float cw = 232.0f;
        float ch = 138.0f;
        float tx = viewW - cw - 10.0f;
        float ty2 = rightStackY;
        r.pushRect(tx, ty2, cw, ch, kBgPanel);
        r.pushRectOutline(tx, ty2, cw, ch, 1.0f, kBorder);

        float lonDeg = (tel.u - 0.5f) * 360.0f;
        float latDeg = (0.5f - tel.v) * 180.0f;

        char l1[64], l2[64], l3[64], l4[64], l5[64], l6[64], l7[64], l8[64];
        std::snprintf(l1, sizeof(l1), "%+06.1fE %+05.1fN  P%02u", lonDeg, latDeg, tel.plateId);
        std::snprintf(l2, sizeof(l2), "ELV %+5.2fkm | %s", tel.elevationKm, biomeShortName(tel.biomeId).data());
        std::snprintf(l3, sizeof(l3), "TMP %+5.1fC  RN %02.0f%%  IC %02.0f%%",
                      tel.tempC, tel.precip * 100.0f, tel.iceThick * 100.0f);
        std::snprintf(l4, sizeof(l4), "RIV %3.2f PCP %2.0f%% WET %2.0f%%%s",
                      tel.riverFlow, tel.precipRate * 100.0f, tel.wetness * 100.0f,
                      (tel.snowPhase > 0.5f) ? " *" : "");
        bool isSunkenCont = (tel.continentalKm >= 4.0f && tel.elevationKm < 0.0f);
        std::snprintf(l5, sizeof(l5), "C:%4.1f O:%3.1f S:%3.1fkm%s",
                      tel.continentalKm, tel.oceanicKm, tel.sedimentKm,
                      isSunkenCont ? " [SNK]" : "");
        std::snprintf(l6, sizeof(l6), "ARC %2.0f%% RFT %2.0f%% LIP %3.1fkm",
                      tel.volcanicArc * 100.0f, tel.riftIntensity * 100.0f, tel.lipBasaltKm);
        std::snprintf(l7, sizeof(l7), "CUR %3.2f SST %+4.1fC UPW %2.0f%%",
                      tel.oceanCurrSpeed, tel.sstAnomaly, tel.upwelling * 100.0f);

        HudColor hazCol = kGreen;
        if (tel.seismic > 0.25f) {
            std::snprintf(l8, sizeof(l8), "FLR %2.0f%% ASH %2.0f%% | QUAKE", tel.flora * 100.0f, tel.ash * 100.0f);
            hazCol = kHazardRed;
        } else if (std::fabs(tel.waveHeight) > 0.20f) {
            std::snprintf(l8, sizeof(l8), "FLR %2.0f%% ASH %2.0f%% | SURGE", tel.flora * 100.0f, tel.ash * 100.0f);
            hazCol = kCyan;
        } else if (tel.cyclone > 0.20f) {
            std::snprintf(l8, sizeof(l8), "FLR %2.0f%% ASH %2.0f%% | STORM", tel.flora * 100.0f, tel.ash * 100.0f);
            hazCol = kAmber;
        } else {
            std::snprintf(l8, sizeof(l8), "FLR %2.0f%%  ASH %2.0f%%", tel.flora * 100.0f, tel.ash * 100.0f);
        }

        r.pushText(tx + 8.0f, ty2 + 8.0f,   0.96f, kCyan, l1);
        r.pushText(tx + 8.0f, ty2 + 23.0f,  0.96f, kText, l2);
        r.pushText(tx + 8.0f, ty2 + 38.0f,  0.96f, kTextMuted, l3);
        r.pushText(tx + 8.0f, ty2 + 53.0f,  0.96f, kCyan, l4);
        r.pushText(tx + 8.0f, ty2 + 68.0f,  0.96f, kAmber, l5);
        r.pushText(tx + 8.0f, ty2 + 83.0f,  0.94f, kHazardRed, l6);
        r.pushText(tx + 8.0f, ty2 + 98.0f,  0.94f, kCyan, l7);
        r.pushText(tx + 8.0f, ty2 + 114.0f, 0.96f, hazCol, l8);
    }

    // ------------------------------------------------------------------
    // 6. TOAST & CLICKABLE DISASTER EVENT ALERT BANNER
    // ------------------------------------------------------------------
    float bannerY = topH + 12.0f;
    if (st.toastTimer > 0.0f && !st.toastMsg.empty()) {
        float alpha = std::clamp(st.toastTimer, 0.0f, 1.0f);
        float tw = r.measureText(1.15f, st.toastMsg) + 24.0f;
        float tx = (viewW - tw) * 0.5f;
        r.pushRect(tx, bannerY, tw, 26.0f, { 0.043f, 0.071f, 0.094f, 0.90f * alpha });
        r.pushRectOutline(tx, bannerY, tw, 26.0f, 1.0f, { 0.941f, 0.659f, 0.235f, alpha });
        r.pushText(tx + 12.0f, bannerY + 8.0f, 1.15f, { 0.941f, 0.659f, 0.235f, alpha }, st.toastMsg);
        bannerY += 32.0f;
    }

    if (st.hasEventToast && st.eventToastTimer > 0.0f) {
        float alpha = std::clamp(st.eventToastTimer, 0.0f, 1.0f);
        float lon = (st.activeEvent.u - 0.5f) * 360.0f;
        float lat = (0.5f - st.activeEvent.v) * 180.0f;
        char evText[128];
        std::snprintf(evText, sizeof(evText), "ALERT: %s  (%+04.0fE %+03.0fN)  [FOCUS]",
                      st.activeEvent.label.c_str(), lon, lat);
        float bw = r.measureText(1.05f, evText) + 24.0f;
        float bx = (viewW - bw) * 0.5f;
        bool hov = hit(st.mouseX, st.mouseY, bx, bannerY, bw, 26.0f);
        if (hov) st.wantCaptureMouse = true;
        HudColor accent = (st.activeEvent.kind == DisasterKind::Tsunami) ? kCyan :
                          (st.activeEvent.kind == DisasterKind::Cyclone) ? kAmber : kHazardRed;
        r.pushRect(bx, bannerY, bw, 26.0f, { 0.08f, 0.04f, 0.04f, (hov ? 0.98f : 0.90f) * alpha });
        r.pushRectOutline(bx, bannerY, bw, 26.0f, 1.0f, { accent.r, accent.g, accent.b, alpha });
        r.pushText(bx + 12.0f, bannerY + 8.5f, 1.05f, { accent.r, accent.g, accent.b, alpha }, evText);
        if (hov && st.mousePressed) {
            st.jumpToEventRequested = true;
            st.jumpToU = st.activeEvent.u;
            st.jumpToV = st.activeEvent.v;
        }
    }

    // Restore pointer state for active modal overlays
    if (modalOpen) {
        st.mouseX = origMX;
        st.mouseY = origMY;
        st.mousePressed = origPressed;
        if (st.config.open && !st.help.open && !st.eraModal.open) {
            drawConfigCard(r, viewW, viewH, st, false);
        }
        if (st.eraModal.open && !st.help.open) {
            drawEraModal(r, viewW, viewH, st);
        }
        if (st.help.open) {
            drawHelpModal(r, viewW, viewH, st.help, origMX, origMY, origPressed, st.wantCaptureMouse);
        }
    } else if (!st.tooltipText.empty()) {
        drawTooltip(r, viewW, viewH, st.tooltipAnchorX, st.tooltipAnchorY, st.tooltipText);
    }

    st.mousePressed = false;
    st.mouseReleased = false;
}

} // namespace lithos
