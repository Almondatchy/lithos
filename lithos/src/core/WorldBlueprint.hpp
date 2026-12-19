#pragma once

#include "core/Types.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace lithos {

inline constexpr uint32_t kBlueprintW = 512;
inline constexpr uint32_t kBlueprintH = 256;
inline constexpr uint32_t kMaxHotspots = 32;

struct HotspotSeed {
    float u = 0.5f;
    float v = 0.5f;
    float intensity = 0.85f;
    float radius = 0.045f;
};

struct BlueprintUndoEntry {
    std::vector<uint8_t> borderMask;
    std::vector<uint8_t> plateIds;
    std::array<GpuPlate, kMaxPlates> plates{};
    uint32_t numPlates = 0;
    std::vector<HotspotSeed> hotspots;
};

// Editable pre-generation tectonic blueprint (fixed 512x256 working grid).
// Allows players to draw plate boundaries, toggle continental/oceanic plates,
// orient plate drift vectors, and stamp mantle hotspots before planet genesis.
class WorldBlueprint {
public:
    WorldBlueprint();

    uint32_t width() const { return kBlueprintW; }
    uint32_t height() const { return kBlueprintH; }

    void clear();
    void autoSeedRandom(uint32_t seed, uint32_t desiredPlates = 12);

    // Drawing & editing operations
    void paintBorderStroke(float u0, float v0, float u1, float v1, int radiusPx = 2, bool erase = false);
    uint32_t rebuildPlateIdsFromBorders();
    bool togglePlateContinental(float u, float v);
    bool setPlateDrift(float u, float v, float velU, float velV);
    void addOrRemoveHotspot(float u, float v, float intensity = 0.9f, float radius = 0.045f);
    void bakeHotspotField();

    // Undo stack (up to 16 entries)
    void pushUndo();
    bool undo();
    bool canUndo() const { return !undoStack_.empty(); }

    // Queries & metrics
    uint8_t plateIdAt(float u, float v) const;
    uint32_t continentalPercent() const;
    uint32_t numPlates() const { return numPlates_; }
    const std::array<GpuPlate, kMaxPlates>& plates() const { return plates_; }
    const std::vector<HotspotSeed>& hotspots() const { return hotspots_; }
    const std::vector<uint8_t>& borderMask() const { return borderMask_; }
    const std::vector<uint8_t>& plateIds() const { return plateIds_; }
    const std::vector<uint8_t>& hotspotField() const { return hotspotField_; }

    // Packs RGBA8 texture for GPU genesis.comp:
    //   R = plateId (0..31 scaled to 0..255 via id*8)
    //   G = borderMask (0 or 255)
    //   B = hotspotHeat (0..255)
    //   A = isContinental (0 or 255)
    void packRgba8(std::vector<uint8_t>& outRgba) const;

    // Optional stacked 512x512 RGBA8 upload for GPU genesis:
    //   top half    (v in [0..0.5)): standard blueprint (plateId*8, borderMask, hotspot, isCont)
    //   bottom half (v in [0.5..1)): Earth era detail (elev, ridge, ice, moist+valid>=1)
    void setEraDetail(std::vector<uint8_t> rgba512x256);
    void clearEraDetail();
    bool hasEraDetail() const { return hasEraDetail_ && eraDetailRgba_.size() == size_t(kBlueprintW) * size_t(kBlueprintH) * 4u; }
    const std::vector<uint8_t>& eraDetailRgba() const { return eraDetailRgba_; }
    void packRgba8Stacked(std::vector<uint8_t>& outRgba512x512) const;

    bool active = false;
    uint32_t version = 1;

private:
    void computePlateCentroids();
    static float wrapU(float u);
    static int wrapX(int x);

    std::vector<uint8_t> borderMask_;
    std::vector<uint8_t> plateIds_;
    std::vector<uint8_t> hotspotField_;
    std::array<GpuPlate, kMaxPlates> plates_{};
    uint32_t numPlates_ = 0;
    std::vector<HotspotSeed> hotspots_;
    std::vector<BlueprintUndoEntry> undoStack_;
    std::vector<uint8_t> eraDetailRgba_;
    bool hasEraDetail_ = false;
};

} // namespace lithos
