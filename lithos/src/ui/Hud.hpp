#pragma once

#include "core/Config.hpp"
#include "core/ISandboxBackend.hpp"
#include "core/Types.hpp"

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace lithos {

enum class TextFieldId : int {
    None = -1,
    Seed = 1,
    SnapshotPath = 2
};

enum class HelpTab : uint32_t {
    Controls = 0,
    Tools = 1,
    Lenses = 2,
    Blueprint = 3,
    Science = 4
};

struct HelpModalState {
    bool open = false;
    HelpTab tab = HelpTab::Controls;
};

struct EraModalState {
    bool open = false;
    EarthEra selected = EarthEra::Modern;
    bool loadRequested = false;
};

struct ConfigUiState {
    bool open = false;
    bool isLauncher = false;

    AppSettings draft{};
    std::string seedText = "1337";
    std::string snapshotText = "lithos_world.bin";
    TextFieldId focusedField = TextFieldId::None;

    bool applyRequested = false;
    bool cancelRequested = false;
    bool launchRequested = false;
    bool designWorldRequested = false;
    bool quitRequested = false;
    bool randomizeSeedRequested = false;
    bool defaultsRequested = false;

    std::string gpuDriverName = "vulkan";
    std::string activeBackendLabel = "VULKAN";
    BackendPref startupBackendPref = BackendPref::Auto;
    BackendKind activeBackendKind = BackendKind::Vulkan;
    bool isFallbackBackend = false;
    std::string fallbackReason;
    std::string configPathHint = "~/.config/lithos/lithos.cfg";
    bool validationActiveNow = false;
    bool overBudgetArmed = false;

    void syncFromSettings(const AppSettings& s) {
        draft = s;
        seedText = std::to_string(s.seed);
        snapshotText = s.snapshotPath;
    }

    void commitTextFields() {
        if (!seedText.empty()) {
            uint64_t parsed = std::strtoull(seedText.c_str(), nullptr, 10);
            draft.seed = uint32_t(parsed & 0xFFFFFFFFu);
        }
        if (!snapshotText.empty()) {
            draft.snapshotPath = snapshotText;
        }
    }
};

struct HudState {
    // Interactive simulation controls bound directly to HUD widgets
    bool paused = false;
    bool stepOnceRequested = false;
    bool regenerateRequested = false;
    bool saveRequested = false;
    bool loadRequested = false;
    bool openConfigRequested = false;
    bool openBlueprintRequested = false;
    bool cycleSimSpeedRequested = false;
    bool cycleTargetFpsRequested = false;
    bool toggleGlobeRequested = false;
    bool cycleInterpRequested = false;

    TimeRegime regime = TimeRegime::Seasons;
    float timeWarp = 0.50f;     // 0.05..2.0 multiplier within active regime
    float simSpeed = 1.0f;      // Global speed multiplier (0.25x..4x)
    int targetFps = 0;          // 0 = unlimited / VSync / display rate; or 30, 60, 120, 144, 240

    ViewLens activeLens = ViewLens::Relief;
    BrushTool activeBrush = BrushTool::Inspect;
    uint32_t paintBiomeId = 13; // Default: Tropical Rainforest
    InterpMode interpMode = InterpMode::BicubicAA;
    EarthEra activeEarthEra = EarthEra::Modern;
    float brushRadius = 0.045f;   // 0.01..0.16
    float brushStrength = 0.55f;  // 0.05..1.0

    LayerToggles toggles{};
    ClimateParams climate{};
    bool worldHasFullWeather = true; // Frozen per active world; Config changes apply to next new world only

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

    // Quick hover/tap tooltip state (rendered last on top of HUD)
    std::string tooltipText;
    float tooltipAnchorX = 0.0f;
    float tooltipAnchorY = 0.0f;

    // Configuration UI state (Startup Launcher + F10 Settings modal)
    ConfigUiState config{};

    // In-game Documentation / Help modal (F1 or HELP button)
    HelpModalState help{};

    // Earth Era Preset Picker modal (EARTH button)
    EraModalState eraModal{};

    // Toast feedback
    std::string toastMsg;
    float toastTimer = 0.0f;

    // Clickable Disaster Event alert toast
    bool hasEventToast = false;
    DisasterEvent activeEvent{};
    float eventToastTimer = 0.0f;
    bool jumpToEventRequested = false;
    float jumpToU = 0.5f;
    float jumpToV = 0.5f;

    void showToast(const std::string& msg, float seconds = 2.6f) {
        toastMsg = msg;
        toastTimer = seconds;
    }

    void showDisasterAlert(const DisasterEvent& ev, float seconds = 6.0f) {
        hasEventToast = true;
        activeEvent = ev;
        eventToastTimer = seconds;
    }
};

class Hud {
public:
    SliceDrawerRect computeSliceRect(float viewW, float viewH, const LayerToggles& toggles) const;
    void buildAndHandle(IHudCanvas& r, float viewW, float viewH, HudState& st,
                        const CursorTelemetry& tel, const PlanetVitals& vitals,
                        const std::vector<PlanetHistorySample>& history);
    void buildLauncher(IHudCanvas& r, float viewW, float viewH, HudState& st);

    // Shared help modal & quick tooltip helpers (reused by BlueprintEditor)
    static void drawHelpModal(IHudCanvas& r, float viewW, float viewH,
                              HelpModalState& help, float mouseX, float mouseY,
                              bool mousePressed, bool& wantCapture);
    static void drawTooltip(IHudCanvas& r, float viewW, float viewH,
                            float anchorX, float anchorY, const std::string& text);

private:
    bool hit(float mx, float my, float x, float y, float w, float h) const;
    bool button(IHudCanvas& r, HudState& st, float x, float y, float w, float h,
                const char* label, bool active, bool accentCyan = false, float textScale = 1.25f,
                const char* tooltip = nullptr);
    bool helpChip(IHudCanvas& r, HudState& st, float x, float y, float w, float h,
                  const char* tooltip);
    void slider(IHudCanvas& r, HudState& st, int id, float x, float y, float w,
                const char* label, float& value, float minV, float maxV, const char* fmtStr,
                const char* tooltip = nullptr);
    void textField(IHudCanvas& r, HudState& st, TextFieldId fieldId, float x, float y, float w, float h,
                   std::string& value, const char* placeholder);
    void drawConfigCard(IHudCanvas& r, float viewW, float viewH, HudState& st, bool isLauncher);
    void drawEraModal(IHudCanvas& r, float viewW, float viewH, HudState& st);
};

} // namespace lithos
