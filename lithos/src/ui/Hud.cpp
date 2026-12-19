#include "ui/Hud.hpp"

#include "core/FontAtlas.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace lithos {

namespace {

// Lithos observatory theme tokens
constexpr HudColor kBgPanel     { 0.043f, 0.071f, 0.094f, 0.88f }; // #0B1218
constexpr HudColor kBgModal     { 0.043f, 0.068f, 0.092f, 0.96f };
constexpr HudColor kBgHeader    { 0.031f, 0.051f, 0.071f, 0.94f };
constexpr HudColor kBgInput     { 0.024f, 0.040f, 0.058f, 0.98f };
constexpr HudColor kBackdropDim { 0.012f, 0.022f, 0.036f, 0.68f };
constexpr HudColor kBorder      { 0.165f, 0.224f, 0.278f, 0.95f }; // #2A3947
constexpr HudColor kBtnIdle     { 0.082f, 0.125f, 0.165f, 0.92f };
constexpr HudColor kBtnHover    { 0.135f, 0.195f, 0.245f, 0.98f };
constexpr HudColor kAmber       { 0.941f, 0.659f, 0.235f, 1.00f }; // #F0A83C
constexpr HudColor kAmberBg     { 0.340f, 0.220f, 0.075f, 0.96f };
constexpr HudColor kCyan        { 0.302f, 0.769f, 0.878f, 1.00f }; // #4DC4E0
constexpr HudColor kCyanBg      { 0.090f, 0.255f, 0.305f, 0.96f };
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

bool Hud::button(IHudCanvas& r, HudState& st, float x, float y, float w, float h,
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

void Hud::slider(IHudCanvas& r, HudState& st, int id, float x, float y, float w,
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
    // Truncate left side if wider than field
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
    const float cardW = std::min(760.0f, viewW - 48.0f);
    const float cardH = std::min(514.0f, viewH - 48.0f);
    const float cx = (viewW - cardW) * 0.5f;
    const float cy = (viewH - cardH) * 0.5f;

    // Dim backdrop & capture all pointer events underneath modal
    r.pushRect(0.0f, 0.0f, viewW, viewH, kBackdropDim);
    st.wantCaptureMouse = true;

    // Modal frame & header bar
    r.pushRect(cx, cy, cardW, cardH, kBgModal);
    r.pushRect(cx, cy, cardW, 56.0f, kBgHeader);
    r.pushRect(cx, cy + 55.0f, cardW, 1.0f, kBorder);
    r.pushRectOutline(cx, cy, cardW, cardH, 1.0f, kBorder);

    r.pushRect(cx + 18.0f, cy + 16.0f, 6.0f, 24.0f, kAmber);
    r.pushText(cx + 32.0f, cy + 14.0f, 2.0f, kText,
               isLauncher ? "LITHOS" : "CONFIGURATION");
    r.pushText(cx + 32.0f, cy + 35.0f, 1.05f, st.config.isFallbackBackend ? kAmber : kTextMuted,
               st.config.isFallbackBackend ? st.config.fallbackReason.c_str()
               : (isLauncher ? "PLANETARY TECTONICS & CLIMATE SANDBOX  |  3-TIER ENGINE"
                             : "CHANGES APPLY LIVE & SAVE AUTOMATICALLY TO LITHOS.CFG"));

    char gpuTag[96];
    std::snprintf(gpuTag, sizeof(gpuTag), "%s  |  %s",
                  st.config.activeBackendLabel.c_str(), st.config.gpuDriverName.c_str());
    float gw = r.measureText(0.95f, gpuTag);
    r.pushText(cx + cardW - gw - 18.0f, cy + 23.0f, 0.95f,
               st.config.isFallbackBackend ? kAmber : kCyan, gpuTag);

    // Two-column layout
    float padX = 24.0f;
    float colGap = 28.0f;
    float colW = (cardW - padX * 2.0f - colGap) * 0.5f;
    float lx = cx + padX;
    float rx = lx + colW + colGap;
    float y0 = cy + 74.0f;

    // Center divider
    r.pushRect(lx + colW + colGap * 0.5f, y0, 1.0f, cardH - 150.0f, kBorder);

    // ---------------- LEFT COLUMN: WORLD & SIMULATION ----------------
    float y = y0;
    r.pushText(lx, y, 1.2f, kCyan, "WORLD & SIMULATION");
    y += 22.0f;

    // Grid resolution presets (2x2 grid)
    uint32_t vramMB = estimateGridVramMB(st.config.draft.gridWidth, st.config.draft.gridHeight);
    char gridHdr[64];
    std::snprintf(gridHdr, sizeof(gridHdr), "GRID RESOLUTION  (~%u MB VRAM)", vramMB);
    r.pushText(lx, y, 1.05f, kTextMuted, gridHdr);
    y += 16.0f;

    float gBtnW = (colW - 8.0f) * 0.5f;
    for (uint32_t i = 0; i < uint32_t(kGridPresets.size()); ++i) {
        const auto& gp = kGridPresets[i];
        float bx = lx + float(i % 2) * (gBtnW + 8.0f);
        float by = y + float(i / 2) * 32.0f;
        bool active = (st.config.draft.gridWidth == gp.width && st.config.draft.gridHeight == gp.height);
        if (button(r, st, bx, by, gBtnW, 26.0f, gp.label, active, true, 1.15f)) {
            st.config.draft.gridWidth = gp.width;
            st.config.draft.gridHeight = gp.height;
        }
    }
    y += 76.0f;

    // World seed field + Random button
    r.pushText(lx, y, 1.05f, kTextMuted, "WORLD SEED (NUMERIC)");
    y += 16.0f;
    float randW = 84.0f;
    textField(r, st, TextFieldId::Seed, lx, y, colW - randW - 8.0f, 28.0f, st.config.seedText, "1337");
    if (button(r, st, lx + colW - randW, y, randW, 28.0f, "RANDOM", false, false, 1.1f)) {
        st.config.randomizeSeedRequested = true;
    }
    y += 44.0f;

    // Snapshot file slots + editable filename
    r.pushText(lx, y, 1.05f, kTextMuted, "SNAPSHOT FILE (SAVE / LOAD)");
    y += 16.0f;
    float slotW = (colW - 12.0f) / 3.0f;
    const char* slotNames[3] = { "SLOT 1", "SLOT 2", "SLOT 3" };
    const char* slotFiles[3] = { "world_1.bin", "world_2.bin", "world_3.bin" };
    for (int i = 0; i < 3; ++i) {
        bool active = (st.config.snapshotText == slotFiles[i]);
        if (button(r, st, lx + float(i) * (slotW + 6.0f), y, slotW, 24.0f, slotNames[i], active, true, 1.05f)) {
            st.config.snapshotText = slotFiles[i];
            st.config.draft.snapshotPath = slotFiles[i];
        }
    }
    y += 30.0f;
    textField(r, st, TextFieldId::SnapshotPath, lx, y, colW, 28.0f, st.config.snapshotText, "lithos_world.bin");
    y += 40.0f;
    r.pushText(lx, y, 1.05f, kTextMuted, "SIMULATION SPEED MULTIPLIER");
    y += 16.0f;
    float spW = (colW - float(kSimSpeedPresets.size() - 1) * 5.0f) / float(kSimSpeedPresets.size());
    for (uint32_t i = 0; i < uint32_t(kSimSpeedPresets.size()); ++i) {
        float sp = kSimSpeedPresets[i];
        bool active = (std::fabs(st.config.draft.simSpeed - sp) < 0.01f);
        if (button(r, st, lx + float(i) * (spW + 5.0f), y, spW, 24.0f,
                   simSpeedLabel(sp), active, true, 0.98f)) {
            st.config.draft.simSpeed = sp;
        }
    }
    y += 30.0f;
    r.pushText(lx, y, 0.95f, kTextMuted,
               (st.config.activeBackendKind == BackendKind::CPU)
                   ? "CPU DEFAULT: 512x256 (GPU SAVED)"
                   : "DEFAULT GPU PROFILE: 2048x1024");

    // ---------------- RIGHT COLUMN: BACKEND & DISPLAY ----------------
    y = y0;
    r.pushText(rx, y, 1.2f, kCyan, "BACKEND & DISPLAY");
    y += 22.0f;

    // 4-option Compute / Render Backend selector
    r.pushText(rx, y, 1.05f, kTextMuted, "COMPUTE BACKEND (AUTO: VK -> GL -> CPU)");
    y += 16.0f;
    float bkW = (colW - 18.0f) / 4.0f;
    for (uint32_t i = 0; i < kBackendPrefCount; ++i) {
        BackendPref bp = BackendPref(i);
        if (button(r, st, rx + float(i) * (bkW + 6.0f), y, bkW, 26.0f,
                   backendPrefName(bp).data(), st.config.draft.backend == bp, true, 0.98f)) {
            st.config.draft.backend = bp;
        }
    }
    y += 30.0f;
    if (st.config.draft.backend != st.config.startupBackendPref) {
        r.pushText(rx, y, 0.95f, kAmber, "RESTART TO SWITCH BACKEND");
    } else {
        char bkMsg[64];
        std::snprintf(bkMsg, sizeof(bkMsg), "ACTIVE: %s", st.config.activeBackendLabel.c_str());
        r.pushText(rx, y, 0.95f, kTextMuted, bkMsg);
    }
    y += 18.0f;

    // Window Mode
    r.pushText(rx, y, 1.05f, kTextMuted, "WINDOW MODE");
    y += 16.0f;
    float halfW = (colW - 8.0f) * 0.5f;
    if (button(r, st, rx, y, halfW, 28.0f, "WINDOWED", !st.config.draft.fullscreen, true, 1.1f)) {
        st.config.draft.fullscreen = false;
    }
    if (button(r, st, rx + halfW + 8.0f, y, halfW, 28.0f, "FULLSCREEN", st.config.draft.fullscreen, true, 1.1f)) {
        st.config.draft.fullscreen = true;
    }
    y += 44.0f;

    // Present Mode (VSync / Mailbox / Immediate)
    r.pushText(rx, y, 1.05f, kTextMuted, "SWAPCHAIN PRESENT MODE");
    y += 16.0f;
    float pmW = (colW - 12.0f) / 3.0f;
    for (uint32_t i = 0; i < kPresentModeCount; ++i) {
        PresentModePref pm = PresentModePref(i);
        if (button(r, st, rx + float(i) * (pmW + 6.0f), y, pmW, 28.0f,
                   presentModeName(pm).data(), st.config.draft.presentMode == pm, true, 1.02f)) {
            st.config.draft.presentMode = pm;
        }
    }
    y += 44.0f;

    // Vulkan Validation Layers toggle
    r.pushText(rx, y, 1.05f, kTextMuted, "VULKAN VALIDATION LAYERS");
    y += 16.0f;
    if (button(r, st, rx, y, halfW, 28.0f, "OFF", !st.config.draft.enableValidation, true, 1.1f)) {
        st.config.draft.enableValidation = false;
    }
    if (button(r, st, rx + halfW + 8.0f, y, halfW, 28.0f, "ON (DEBUG)", st.config.draft.enableValidation, false, 1.1f)) {
        st.config.draft.enableValidation = true;
    }
    y += 34.0f;
    if (st.config.draft.enableValidation != st.config.validationActiveNow) {
        r.pushText(rx, y, 1.0f, kAmber, "RESTART REQUIRED FOR VALIDATION CHANGE");
    } else {
        r.pushText(rx, y, 1.0f, kTextMuted,
                   st.config.validationActiveNow ? "ACTIVE FOR THIS SESSION" : "DISABLED FOR MAX PERFORMANCE");
    }
    y += 22.0f;

    // Show Launcher on Startup toggle
    r.pushText(rx, y, 1.05f, kTextMuted, "SHOW LAUNCHER ON STARTUP");
    y += 16.0f;
    if (button(r, st, rx, y, halfW, 28.0f, "SHOW", st.config.draft.showLauncherOnStartup, true, 1.1f)) {
        st.config.draft.showLauncherOnStartup = true;
    }
    if (button(r, st, rx + halfW + 8.0f, y, halfW, 28.0f, "SKIP", !st.config.draft.showLauncherOnStartup, true, 1.1f)) {
        st.config.draft.showLauncherOnStartup = false;
    }
    y += 42.0f;

    std::string cfgLabel = st.config.configPathHint;
    if (cfgLabel.size() > 44) cfgLabel = "..." + cfgLabel.substr(cfgLabel.size() - 41);
    r.pushText(rx, y, 0.95f, kTextMuted, "CONFIG FILE:");
    r.pushText(rx, y + 13.0f, 0.95f, kText, cfgLabel);

    // ---------------- FOOTER ACTIONS ----------------
    float footY = cy + cardH - 54.0f;
    r.pushRect(cx, footY - 12.0f, cardW, 1.0f, kBorder);

    if (button(r, st, lx, footY, 126.0f, 34.0f, "RESET DEFAULTS", false, true, 1.02f)) {
        st.config.defaultsRequested = true;
    }
    if (button(r, st, lx + 134.0f, footY, 126.0f, 34.0f, "DESIGN WORLD", false, true, 1.02f)) {
        st.config.designWorldRequested = true;
    }

    if (isLauncher) {
        if (button(r, st, cx + cardW - 294.0f, footY, 92.0f, 34.0f, "QUIT", false, true, 1.15f)) {
            st.config.quitRequested = true;
        }
        if (button(r, st, cx + cardW - 190.0f, footY, 166.0f, 34.0f, "LAUNCH WORLD", true, false, 1.25f)) {
            st.config.launchRequested = true;
        }
    } else {
        if (button(r, st, cx + cardW - 294.0f, footY, 96.0f, 34.0f, "CANCEL", false, true, 1.15f)) {
            st.config.cancelRequested = true;
        }
        if (button(r, st, cx + cardW - 186.0f, footY, 162.0f, 34.0f, "APPLY & SAVE", true, false, 1.2f)) {
            st.config.applyRequested = true;
        }
    }
}

void Hud::buildLauncher(IHudCanvas& r, float viewW, float viewH, HudState& st) {
    st.wantCaptureMouse = true;
    r.beginHudFrame();

    // Subtle observatory grid backdrop behind launcher card
    HudColor gridCol{ 0.10f, 0.16f, 0.22f, 0.32f };
    for (float x = 0.0f; x < viewW; x += 48.0f) r.pushRect(x, 0.0f, 1.0f, viewH, gridCol);
    for (float y = 0.0f; y < viewH; y += 48.0f) r.pushRect(0.0f, y, viewW, 1.0f, gridCol);

    drawConfigCard(r, viewW, viewH, st, true);

    st.mousePressed = false;
    st.mouseReleased = false;
}

void Hud::buildAndHandle(IHudCanvas& r, float viewW, float viewH, HudState& st, const CursorTelemetry& tel) {
    st.wantCaptureMouse = false;
    r.beginHudFrame();

    // When the F10 Settings Modal is open, pause underlying hover/click interaction cleanly
    bool modalOpen = st.config.open;
    float origMX = st.mouseX;
    float origMY = st.mouseY;
    bool origPressed = st.mousePressed;
    if (modalOpen) {
        st.mouseX = -9999.0f;
        st.mouseY = -9999.0f;
        st.mousePressed = false;
    }

    // ------------------------------------------------------------------
    // 1. TOP BAR — Observatory Clock, Time Controls, View Lenses, Actions
    // ------------------------------------------------------------------
    const float topH = 44.0f;
    r.pushRect(0.0f, 0.0f, viewW, topH, kBgHeader);
    r.pushRect(0.0f, topH - 1.0f, viewW, 1.0f, kBorder);
    if (hit(origMX, origMY, 0.0f, 0.0f, viewW, topH)) {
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
    if (button(r, st, cx, 8.0f, 48.0f, 28.0f, simSpeedLabel(st.simSpeed), st.simSpeed > 1.01f || st.simSpeed < 0.99f, false, 1.02f)) {
        st.cycleSimSpeedRequested = true;
    }
    cx += 54.0f;
    slider(r, st, 100, cx, 7.0f, 84.0f, "WARP", st.timeWarp, 0.05f, 2.50f, "%.2fx");
    cx += 96.0f;

    // 8 Diagnostic View Lenses
    for (uint32_t i = 0; i < kLensCount; ++i) {
        ViewLens l = ViewLens(i);
        const char* nm = lensName(l).data();
        float bw = 52.0f;
        if (cx + bw > viewW - 460.0f) break; // keep clear room for right action buttons + backend badge
        if (button(r, st, cx, 8.0f, bw, 28.0f, nm, st.activeLens == l, false, 1.0f)) {
            st.activeLens = l;
        }
        cx += bw + 4.0f;
    }

    // Right Action Buttons
    float rx = viewW - 10.0f;
    char cfgLabel[32];
    std::snprintf(cfgLabel, sizeof(cfgLabel), "CFG [%s]", st.config.activeBackendLabel.c_str());
    float cfgW = std::max(72.0f, r.measureText(0.95f, cfgLabel) + 14.0f);
    rx -= cfgW;
    if (button(r, st, rx, 8.0f, cfgW, 28.0f, cfgLabel, modalOpen, false, 0.95f)) {
        st.openConfigRequested = true;
    }
    rx -= 50.0f;
    if (button(r, st, rx, 8.0f, 46.0f, 28.0f, "LOAD", false, true, 1.02f)) {
        st.loadRequested = true;
    }
    rx -= 50.0f;
    if (button(r, st, rx, 8.0f, 46.0f, 28.0f, "SAVE", false, true, 1.02f)) {
        st.saveRequested = true;
    }
    rx -= 62.0f;
    if (button(r, st, rx, 8.0f, 58.0f, 28.0f, "NEW MAP", false, false, 1.02f)) {
        st.regenerateRequested = true;
    }
    rx -= 54.0f;
    if (button(r, st, rx, 8.0f, 50.0f, 28.0f, "SLICE", st.toggles.sliceOpen, true, 1.02f)) {
        st.toggles.sliceOpen = !st.toggles.sliceOpen;
    }
    rx -= 64.0f;
    if (button(r, st, rx, 8.0f, 60.0f, 28.0f, "CLIMATE", st.toggles.climatePanelOpen, true, 1.02f)) {
        st.toggles.climatePanelOpen = !st.toggles.climatePanelOpen;
    }
    rx -= 68.0f;
    if (button(r, st, rx, 8.0f, 64.0f, 28.0f, "BLUEPRNT", false, true, 0.95f)) {
        st.openBlueprintRequested = true;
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
    if (hit(origMX, origMY, railX, railY, railW, railH)) {
        st.wantCaptureMouse = true;
    }

    float ty = railY + 10.0f;
    r.pushText(railX + 10.0f, ty, 1.15f, kTextMuted, "SANDBOX TOOLS");
    ty += 16.0f;

    for (uint32_t i = 0; i < kBrushCount; ++i) {
        BrushTool bt = BrushTool(i);
#if defined(__ANDROID__) || defined(LITHOS_ANDROID_LITE)
        const float bh = 30.0f;
        const float step = 33.0f;
#else
        const float bh = 24.0f;
        const float step = 27.0f;
#endif
        if (button(r, st, railX + 8.0f, ty, railW - 16.0f, bh, brushName(bt).data(),
                   st.activeBrush == bt, i == 0, 1.05f)) {
            st.activeBrush = bt;
        }
        ty += step;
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
        if (hit(origMX, origMY, cxp, cyp, cw, ch)) {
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
        if (hit(origMX, origMY, sr.x, sr.y - 22.0f, sr.w, sr.h + 22.0f)) {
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
    // 5. CURSOR TELEMETRY CHIP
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

    // Restore pointer state for F10 modal overlay on top
    if (modalOpen) {
        st.mouseX = origMX;
        st.mouseY = origMY;
        st.mousePressed = origPressed;
        drawConfigCard(r, viewW, viewH, st, false);
    }

    // Reset edge-trigger flags after UI evaluation
    st.mousePressed = false;
    st.mouseReleased = false;
}

} // namespace lithos
