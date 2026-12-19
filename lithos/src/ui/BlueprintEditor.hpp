#pragma once

#include "core/ISandboxBackend.hpp"
#include "core/WorldBlueprint.hpp"
#include "ui/Hud.hpp"

#include <cstdint>
#include <string>

namespace lithos {

enum class BlueprintTool : uint32_t {
    Border = 0,
    TypeToggle = 1,
    Drift = 2,
    Hotspot = 3
};

struct BlueprintEditorState {
    bool open = false;
    BlueprintTool tool = BlueprintTool::Border;
    int brushRadiusPx = 3;
    bool eraseBorders = false;
    HelpModalState help{};
    std::string tooltipText;
    float tooltipAnchorX = 0.0f;
    float tooltipAnchorY = 0.0f;

    // Pointer / drag state (in drawable pixel coordinates)
    float mouseX = 0.0f;
    float mouseY = 0.0f;
    bool mouseDown = false;
    bool mousePressed = false;
    bool mouseReleased = false;
    bool shiftHeld = false;

    // Active stroke / drift vector drag
    bool painting = false;
    float lastU = 0.0f;
    float lastV = 0.0f;

    bool draggingDrift = false;
    float driftStartU = 0.0f;
    float driftStartV = 0.0f;
    float driftCurrU = 0.0f;
    float driftCurrV = 0.0f;

    // One-shot UI requests
    bool generateRequested = false;
    bool backRequested = false;
    bool autoSeedRequested = false;
    bool undoRequested = false;
    bool clearRequested = false;
    uint32_t seed = 1337;

    std::string statusMsg = "DRAW CLOSED LOOPS TO DEFINE PLATES, THEN SET TYPE, DRIFT & HOTSPOTS";
};

class BlueprintEditor {
public:
    void buildAndHandle(IHudCanvas& r, float viewW, float viewH,
                        WorldBlueprint& bp, BlueprintEditorState& st);

private:
    bool hit(float mx, float my, float x, float y, float w, float h) const;
    bool button(IHudCanvas& r, BlueprintEditorState& st,
                float x, float y, float w, float h,
                const char* label, bool active, bool accentCyan, float textScale,
                bool& wantCapture);
    void drawLine(IHudCanvas& r, float x0, float y0, float x1, float y1,
                  float thickness, HudColor col) const;
    void drawBlueprintMap(IHudCanvas& r, float mx, float my, float mw, float mh,
                          const WorldBlueprint& bp) const;
};

} // namespace lithos
