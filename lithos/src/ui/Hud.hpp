#pragma once

#include "core/Types.hpp"
#include "gpu/Renderer.hpp"

#include <cstdint>
#include <string>

namespace lithos {

struct HudState {
    // Interactive simulation controls bound directly to HUD widgets
    bool paused = false;
    bool stepOnceRequested = false;
    bool regenerateRequested = false;
    bool saveRequested = false;
    bool loadRequested = false;

    TimeRegime regime = TimeRegime::Seasons;
    float timeWarp = 0.50f;     // 0.05..2.0 multiplier within active regime

    ViewLens activeLens = ViewLens::Relief;
    BrushTool activeBrush = BrushTool::Inspect;
    float brushRadius = 0.045f;   // 0.01..0.16
    float brushStrength = 0.55f;  // 0.05..1.0

    LayerToggles toggles{};
    ClimateParams climate{};

    // Display telemetry
    float timeMa = 0.0f;
    float seasonPhase = 0.0f;
    uint32_t seed = 1337;
    float fps = 60.0f;
    uint32_t gridW = kDefaultGridWidth;
    uint32_t gridH = kDefaultGridHeight;
    float sliceLengthKm = 8000.0f;

    // Pointer state
    float mouseX = 0.0f;
    float mouseY = 0.0f;
    bool mouseDown = false;
    bool mousePressed = false;
    bool mouseReleased = false;
    bool wantCaptureMouse = false;
    int activeSliderId = -1;

    // Toast feedback
    std::string toastMsg;
    float toastTimer = 0.0f;

    void showToast(const std::string& msg, float seconds = 2.6f) {
        toastMsg = msg;
        toastTimer = seconds;
    }
};

class Hud {
public:
    SliceDrawerRect computeSliceRect(float viewW, float viewH, const LayerToggles& toggles) const;
    void buildAndHandle(Renderer& r, float viewW, float viewH, HudState& st, const CursorTelemetry& tel);

private:
    bool hit(float mx, float my, float x, float y, float w, float h) const;
    bool button(Renderer& r, HudState& st, float x, float y, float w, float h,
                const char* label, bool active, bool accentCyan = false, float textScale = 1.25f);
    void slider(Renderer& r, HudState& st, int id, float x, float y, float w,
                const char* label, float& value, float minV, float maxV, const char* fmtStr);
};

} // namespace lithos
