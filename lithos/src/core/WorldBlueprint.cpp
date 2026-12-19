#include "core/WorldBlueprint.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace lithos {

namespace {

inline float hashF(uint32_t x) {
    x = (x ^ 61u) ^ (x >> 16);
    x += (x << 3);
    x ^= (x >> 4);
    x *= 0x27d4eb2du;
    x ^= (x >> 15);
    return float(x & 0xFFFFFFu) / float(0x1000000u);
}

inline void hsvToRgb(float h, float s, float v, float& r, float& g, float& b) {
    float c = v * s;
    float hp = std::fmod(h * 6.0f, 6.0f);
    if (hp < 0.0f) hp += 6.0f;
    float x = c * (1.0f - std::fabs(std::fmod(hp, 2.0f) - 1.0f));
    float m = v - c;
    if      (hp < 1.0f) { r = c; g = x; b = 0; }
    else if (hp < 2.0f) { r = x; g = c; b = 0; }
    else if (hp < 3.0f) { r = 0; g = c; b = x; }
    else if (hp < 4.0f) { r = 0; g = x; b = c; }
    else if (hp < 5.0f) { r = x; g = 0; b = c; }
    else                { r = c; g = 0; b = x; }
    r += m; g += m; b += m;
}

inline constexpr float kTwoPi = 6.28318530718f;

} // namespace

WorldBlueprint::WorldBlueprint() {
    clear();
}

float WorldBlueprint::wrapU(float u) {
    u = std::fmod(u, 1.0f);
    if (u < 0.0f) u += 1.0f;
    return u;
}

int WorldBlueprint::wrapX(int x) {
    x %= int(kBlueprintW);
    if (x < 0) x += int(kBlueprintW);
    return x;
}

void WorldBlueprint::clear() {
    const size_t N = size_t(kBlueprintW) * size_t(kBlueprintH);
    borderMask_.assign(N, 0);
    plateIds_.assign(N, 0);
    hotspotField_.assign(N, 0);
    plates_.fill(GpuPlate{});
    hotspots_.clear();
    eraDetailRgba_.clear();
    provinceDetailRgba_.clear();
    hasEraDetail_ = false;
    hasProvinceDetail_ = false;

    // Start with one neutral oceanic plate until borders are drawn or auto-seeded
    numPlates_ = 1;
    plates_[0].seedU = 0.5f;
    plates_[0].seedV = 0.5f;
    plates_[0].velU = 0.008f;
    plates_[0].velV = 0.0f;
    plates_[0].density = 3.18f;
    plates_[0].continentalBias = 0.2f;
    plates_[0].mantleDrag = 1.0f;
    plates_[0].isContinental = 0.0f;
    plates_[0].colorR = 0.16f;
    plates_[0].colorG = 0.34f;
    plates_[0].colorB = 0.52f;
    ++version;
}

void WorldBlueprint::autoSeedRandom(uint32_t seed, uint32_t desiredPlates) {
    pushUndo();
    desiredPlates = std::clamp(desiredPlates, 4u, 20u);
    numPlates_ = desiredPlates;

    struct SeedPt { float u, v; };
    std::vector<SeedPt> seeds(desiredPlates);
    for (uint32_t i = 0; i < desiredPlates; ++i) {
        seeds[i].u = hashF(seed * 73u + i * 19u + 3u);
        seeds[i].v = 0.10f + 0.80f * hashF(seed * 131u + i * 29u + 7u);

        GpuPlate p{};
        p.seedU = seeds[i].u;
        p.seedV = seeds[i].v;
        float ang = hashF(seed * 41u + i * 53u) * kTwoPi;
        float spd = 0.006f + 0.018f * hashF(seed * 89u + i * 17u);
        p.velU = std::cos(ang) * spd;
        p.velV = std::sin(ang) * spd * 0.55f;
        bool cont = (hashF(seed * 97u + i * 37u) < 0.45f);
        p.isContinental = cont ? 1.0f : 0.0f;
        p.density = cont ? (2.68f + 0.12f * hashF(seed + i * 11u))
                         : (3.15f + 0.18f * hashF(seed + i * 13u));
        p.continentalBias = cont ? 0.78f : 0.22f;
        p.mantleDrag = 0.7f + 0.6f * hashF(seed + i * 23u);
        float hue = std::fmod(float(i) / float(desiredPlates) + hashF(seed + i) * 0.07f, 1.0f);
        hsvToRgb(hue, cont ? 0.45f : 0.55f, cont ? 0.72f : 0.52f, p.colorR, p.colorG, p.colorB);
        plates_[i] = p;
    }

    // Assign Voronoi plate IDs with slight sinusoidal warp so borders look organic
    const size_t N = size_t(kBlueprintW) * size_t(kBlueprintH);
    borderMask_.assign(N, 0);
    plateIds_.assign(N, 0);
    for (uint32_t y = 0; y < kBlueprintH; ++y) {
        float v = (float(y) + 0.5f) / float(kBlueprintH);
        for (uint32_t x = 0; x < kBlueprintW; ++x) {
            float u = (float(x) + 0.5f) / float(kBlueprintW);
            float wu = u + 0.022f * std::sin(v * 14.0f + float(seed) * 0.13f)
                         + 0.014f * std::cos(u * 18.0f + v * 9.0f);
            float wv = v + 0.018f * std::cos(u * 16.0f + float(seed) * 0.19f)
                         + 0.010f * std::sin(v * 20.0f - u * 10.0f);

            float bestD2 = 1e9f;
            uint8_t bestId = 0;
            for (uint32_t i = 0; i < desiredPlates; ++i) {
                float du = wu - seeds[i].u;
                du -= std::round(du);
                float dv = wv - seeds[i].v;
                float d2 = du * du + dv * dv * 0.85f;
                if (d2 < bestD2) {
                    bestD2 = d2;
                    bestId = uint8_t(i);
                }
            }
            plateIds_[size_t(y) * kBlueprintW + x] = bestId;
        }
    }

    // Extract crisp 2px border mask where neighboring plate IDs differ
    for (uint32_t y = 0; y < kBlueprintH; ++y) {
        for (uint32_t x = 0; x < kBlueprintW; ++x) {
            uint8_t id = plateIds_[size_t(y) * kBlueprintW + x];
            uint8_t rId = plateIds_[size_t(y) * kBlueprintW + ((x + 1) & (kBlueprintW - 1))];
            uint8_t dId = plateIds_[size_t(std::min(y + 1, kBlueprintH - 1)) * kBlueprintW + x];
            if (id != rId || id != dId) {
                borderMask_[size_t(y) * kBlueprintW + x] = 1;
                if (x + 1 < kBlueprintW) borderMask_[size_t(y) * kBlueprintW + x + 1] = 1;
            }
        }
    }

    // Seed 3-5 representative mantle hotspots near plate interiors/edges
    hotspots_.clear();
    uint32_t hsCount = 3u + (seed % 3u);
    for (uint32_t i = 0; i < hsCount; ++i) {
        HotspotSeed hs;
        hs.u = hashF(seed * 59u + i * 101u + 5u);
        hs.v = 0.16f + 0.68f * hashF(seed * 67u + i * 107u + 11u);
        hs.intensity = 0.72f + 0.28f * hashF(seed * 23u + i * 71u);
        hs.radius = 0.036f + 0.020f * hashF(seed * 31u + i * 47u);
        hotspots_.push_back(hs);
    }

    bakeHotspotField();
    ++version;
}

void WorldBlueprint::paintBorderStroke(float u0, float v0, float u1, float v1, int radiusPx, bool erase) {
    u0 = wrapU(u0);
    u1 = wrapU(u1);
    v0 = std::clamp(v0, 0.0f, 1.0f);
    v1 = std::clamp(v1, 0.0f, 1.0f);

    float du = u1 - u0;
    if (du > 0.5f) du -= 1.0f;
    if (du < -0.5f) du += 1.0f;
    float dv = v1 - v0;

    float pxDist = std::hypot(du * float(kBlueprintW), dv * float(kBlueprintH));
    int steps = std::max(1, int(std::ceil(pxDist)));
    uint8_t val = erase ? 0 : 1;
    int r = std::clamp(radiusPx, 1, 6);
    int r2 = r * r;

    for (int s = 0; s <= steps; ++s) {
        float t = float(s) / float(steps);
        float u = wrapU(u0 + du * t);
        float v = std::clamp(v0 + dv * t, 0.0f, 0.9999f);
        int cx = int(u * float(kBlueprintW));
        int cy = int(v * float(kBlueprintH));
        for (int dy = -r; dy <= r; ++dy) {
            int y = cy + dy;
            if (y < 0 || y >= int(kBlueprintH)) continue;
            for (int dx = -r; dx <= r; ++dx) {
                if (dx * dx + dy * dy > r2) continue;
                int x = wrapX(cx + dx);
                borderMask_[size_t(y) * kBlueprintW + size_t(x)] = val;
            }
        }
    }
    ++version;
}

uint32_t WorldBlueprint::rebuildPlateIdsFromBorders() {
    const size_t N = size_t(kBlueprintW) * size_t(kBlueprintH);
    const auto oldIds = plateIds_;
    const auto oldPlates = plates_;
    const uint32_t oldCount = numPlates_;

    std::vector<uint8_t> newIds(N, 255);
    std::vector<uint32_t> queue;
    queue.reserve(N / 4);

    uint32_t nextPlate = 0;
    for (uint32_t sy = 0; sy < kBlueprintH; ++sy) {
        for (uint32_t sx = 0; sx < kBlueprintW; ++sx) {
            size_t sIdx = size_t(sy) * kBlueprintW + sx;
            if (borderMask_[sIdx] != 0 || newIds[sIdx] != 255) continue;

            uint8_t assigned = uint8_t(std::min(nextPlate, kMaxPlates - 1u));
            bool isNewBucket = (nextPlate < kMaxPlates);

            // Tally most frequent previous plate ID inside this region to preserve user settings
            uint32_t voteCounts[kMaxPlates]{};
            uint64_t cellCount = 0;

            queue.clear();
            queue.push_back(uint32_t(sIdx));
            newIds[sIdx] = assigned;

            size_t head = 0;
            while (head < queue.size()) {
                uint32_t cur = queue[head++];
                uint32_t cx = cur & (kBlueprintW - 1u);
                uint32_t cy = cur / kBlueprintW;

                if (oldIds[cur] < oldCount && oldIds[cur] < kMaxPlates) {
                    voteCounts[oldIds[cur]]++;
                }
                ++cellCount;

                const uint32_t nLeft = size_t(cy) * kBlueprintW + ((cx + kBlueprintW - 1u) & (kBlueprintW - 1u));
                const uint32_t nRight = size_t(cy) * kBlueprintW + ((cx + 1u) & (kBlueprintW - 1u));
                if (borderMask_[nLeft] == 0 && newIds[nLeft] == 255) {
                    newIds[nLeft] = assigned; queue.push_back(nLeft);
                }
                if (borderMask_[nRight] == 0 && newIds[nRight] == 255) {
                    newIds[nRight] = assigned; queue.push_back(nRight);
                }
                if (cy > 0) {
                    uint32_t nUp = cur - kBlueprintW;
                    if (borderMask_[nUp] == 0 && newIds[nUp] == 255) {
                        newIds[nUp] = assigned; queue.push_back(nUp);
                    }
                }
                if (cy + 1 < kBlueprintH) {
                    uint32_t nDn = cur + kBlueprintW;
                    if (borderMask_[nDn] == 0 && newIds[nDn] == 255) {
                        newIds[nDn] = assigned; queue.push_back(nDn);
                    }
                }
            }

            // Skip tiny 1-8px pinholes caused by brush overlap by leaving them merged later
            if (isNewBucket && cellCount >= 24) {
                uint32_t bestOld = 0;
                uint32_t bestVotes = 0;
                for (uint32_t i = 0; i < oldCount && i < kMaxPlates; ++i) {
                    if (voteCounts[i] > bestVotes) {
                        bestVotes = voteCounts[i];
                        bestOld = i;
                    }
                }
                if (bestVotes > 0 && bestOld < oldCount) {
                    plates_[assigned] = oldPlates[bestOld];
                } else {
                    GpuPlate p{};
                    bool cont = (assigned % 3 == 0);
                    p.isContinental = cont ? 1.0f : 0.0f;
                    p.density = cont ? 2.74f : 3.20f;
                    p.continentalBias = cont ? 0.78f : 0.22f;
                    float ang = hashF(assigned * 97u + 17u) * kTwoPi;
                    p.velU = std::cos(ang) * 0.012f;
                    p.velV = std::sin(ang) * 0.007f;
                    p.mantleDrag = 1.0f;
                    hsvToRgb(std::fmod(float(assigned) * 0.161803f, 1.0f),
                             cont ? 0.45f : 0.55f, cont ? 0.72f : 0.52f,
                             p.colorR, p.colorG, p.colorB);
                    plates_[assigned] = p;
                }
                ++nextPlate;
            }
        }
    }

    numPlates_ = std::max(1u, std::min(nextPlate, kMaxPlates));

    // Clamp unassigned cells (borders & tiny pinholes) to a valid neighbor plate ID
    for (uint32_t y = 0; y < kBlueprintH; ++y) {
        for (uint32_t x = 0; x < kBlueprintW; ++x) {
            size_t idx = size_t(y) * kBlueprintW + x;
            if (newIds[idx] >= numPlates_) {
                uint8_t picked = 0;
                for (int rad = 1; rad <= 6; ++rad) {
                    bool found = false;
                    for (int dy = -rad; dy <= rad && !found; ++dy) {
                        int yy = std::clamp(int(y) + dy, 0, int(kBlueprintH) - 1);
                        for (int dx = -rad; dx <= rad; ++dx) {
                            int xx = wrapX(int(x) + dx);
                            uint8_t cand = newIds[size_t(yy) * kBlueprintW + size_t(xx)];
                            if (cand < numPlates_) { picked = cand; found = true; break; }
                        }
                    }
                    if (found) break;
                }
                newIds[idx] = picked;
            }
        }
    }

    plateIds_ = std::move(newIds);
    computePlateCentroids();
    ++version;
    return numPlates_;
}

void WorldBlueprint::computePlateCentroids() {
    double sumCos[kMaxPlates]{};
    double sumSin[kMaxPlates]{};
    double sumV[kMaxPlates]{};
    double count[kMaxPlates]{};

    for (uint32_t y = 0; y < kBlueprintH; ++y) {
        float v = (float(y) + 0.5f) / float(kBlueprintH);
        for (uint32_t x = 0; x < kBlueprintW; ++x) {
            uint8_t id = plateIds_[size_t(y) * kBlueprintW + x];
            if (id >= numPlates_) continue;
            float ang = ((float(x) + 0.5f) / float(kBlueprintW)) * kTwoPi;
            sumCos[id] += std::cos(ang);
            sumSin[id] += std::sin(ang);
            sumV[id] += v;
            count[id] += 1.0;
        }
    }

    for (uint32_t i = 0; i < numPlates_; ++i) {
        if (count[i] > 0.0) {
            float ang = float(std::atan2(sumSin[i], sumCos[i]));
            if (ang < 0.0f) ang += kTwoPi;
            plates_[i].seedU = ang / kTwoPi;
            plates_[i].seedV = float(sumV[i] / count[i]);
        }
    }
}

bool WorldBlueprint::togglePlateContinental(float u, float v) {
    uint8_t id = plateIdAt(u, v);
    if (id >= numPlates_) return false;
    pushUndo();
    bool nowCont = (plates_[id].isContinental < 0.5f);
    plates_[id].isContinental = nowCont ? 1.0f : 0.0f;
    plates_[id].density = nowCont ? 2.72f : 3.20f;
    plates_[id].continentalBias = nowCont ? 0.80f : 0.20f;
    ++version;
    return true;
}

bool WorldBlueprint::setPlateDrift(float u, float v, float velU, float velV) {
    uint8_t id = plateIdAt(u, v);
    if (id >= numPlates_) return false;
    float mag = std::hypot(velU, velV);
    const float maxSpd = 0.032f;
    if (mag > maxSpd) {
        velU = velU / mag * maxSpd;
        velV = velV / mag * maxSpd;
    }
    plates_[id].velU = velU;
    plates_[id].velV = velV;
    ++version;
    return true;
}

void WorldBlueprint::addOrRemoveHotspot(float u, float v, float intensity, float radius) {
    u = wrapU(u);
    v = std::clamp(v, 0.05f, 0.95f);
    pushUndo();

    // If clicking near an existing hotspot, remove it (easy toggle!)
    for (size_t i = 0; i < hotspots_.size(); ++i) {
        float du = u - hotspots_[i].u;
        du -= std::round(du);
        float dv = v - hotspots_[i].v;
        if (std::hypot(du, dv) < std::max(0.032f, hotspots_[i].radius * 0.75f)) {
            hotspots_.erase(hotspots_.begin() + std::ptrdiff_t(i));
            bakeHotspotField();
            ++version;
            return;
        }
    }

    if (hotspots_.size() >= kMaxHotspots) {
        hotspots_.erase(hotspots_.begin());
    }
    hotspots_.push_back(HotspotSeed{ u, v, std::clamp(intensity, 0.2f, 1.0f),
                                     std::clamp(radius, 0.02f, 0.12f) });
    bakeHotspotField();
    ++version;
}

void WorldBlueprint::bakeHotspotField() {
    const size_t N = size_t(kBlueprintW) * size_t(kBlueprintH);
    hotspotField_.assign(N, 0);
    if (hotspots_.empty()) return;

    for (uint32_t y = 0; y < kBlueprintH; ++y) {
        float v = (float(y) + 0.5f) / float(kBlueprintH);
        for (uint32_t x = 0; x < kBlueprintW; ++x) {
            float u = (float(x) + 0.5f) / float(kBlueprintW);
            float heat = 0.0f;
            for (const auto& hs : hotspots_) {
                float du = u - hs.u;
                du -= std::round(du);
                float dv = v - hs.v;
                float d2 = du * du + dv * dv;
                float invR2 = 1.0f / std::max(1e-5f, hs.radius * hs.radius);
                if (d2 * invR2 < 5.0f) {
                    heat += hs.intensity * std::exp(-d2 * invR2 * 1.4f);
                }
            }
            float clamped = std::clamp(heat, 0.0f, 1.0f);
            hotspotField_[size_t(y) * kBlueprintW + x] = uint8_t(std::lround(clamped * 255.0f));
        }
    }
}

void WorldBlueprint::pushUndo() {
    if (undoStack_.size() >= 16) {
        undoStack_.erase(undoStack_.begin());
    }
    BlueprintUndoEntry e;
    e.borderMask = borderMask_;
    e.plateIds = plateIds_;
    e.plates = plates_;
    e.numPlates = numPlates_;
    e.hotspots = hotspots_;
    undoStack_.push_back(std::move(e));
}

bool WorldBlueprint::undo() {
    if (undoStack_.empty()) return false;
    BlueprintUndoEntry e = std::move(undoStack_.back());
    undoStack_.pop_back();
    borderMask_ = std::move(e.borderMask);
    plateIds_ = std::move(e.plateIds);
    plates_ = e.plates;
    numPlates_ = e.numPlates;
    hotspots_ = std::move(e.hotspots);
    bakeHotspotField();
    ++version;
    return true;
}

uint8_t WorldBlueprint::plateIdAt(float u, float v) const {
    u = wrapU(u);
    v = std::clamp(v, 0.0f, 0.9999f);
    int x = wrapX(int(u * float(kBlueprintW)));
    int y = std::clamp(int(v * float(kBlueprintH)), 0, int(kBlueprintH) - 1);
    return plateIds_[size_t(y) * kBlueprintW + size_t(x)];
}

uint32_t WorldBlueprint::continentalPercent() const {
    if (plateIds_.empty()) return 0;
    size_t cont = 0;
    for (uint8_t id : plateIds_) {
        if (id < numPlates_ && plates_[id].isContinental > 0.5f) ++cont;
    }
    return uint32_t((cont * 100u) / plateIds_.size());
}

void WorldBlueprint::packRgba8(std::vector<uint8_t>& outRgba) const {
    const size_t N = size_t(kBlueprintW) * size_t(kBlueprintH);
    outRgba.resize(N * 4);
    for (size_t i = 0; i < N; ++i) {
        uint8_t id = std::min<uint8_t>(plateIds_[i], uint8_t(kMaxPlates - 1));
        uint8_t isCont = (id < numPlates_ && plates_[id].isContinental > 0.5f) ? 255 : 0;
        outRgba[i * 4 + 0] = uint8_t(id * 8u);
        outRgba[i * 4 + 1] = borderMask_[i] ? 255 : 0;
        outRgba[i * 4 + 2] = hotspotField_[i];
        outRgba[i * 4 + 3] = isCont;
    }
}

void WorldBlueprint::setEraDetail(std::vector<uint8_t> rgba512x256) {
    if (rgba512x256.size() == size_t(kBlueprintW) * size_t(kBlueprintH) * 4u) {
        eraDetailRgba_ = std::move(rgba512x256);
        hasEraDetail_ = true;
        ++version;
    }
}

void WorldBlueprint::setEraProvinceDetail(std::vector<uint8_t> rgba512x256) {
    if (rgba512x256.size() == size_t(kBlueprintW) * size_t(kBlueprintH) * 4u) {
        provinceDetailRgba_ = std::move(rgba512x256);
        hasProvinceDetail_ = true;
        ++version;
    }
}

void WorldBlueprint::setPrebakedPlates(uint32_t count,
                                       const std::array<GpuPlate, kMaxPlates>& plates,
                                       std::vector<uint8_t> plateIds512x256,
                                       std::vector<uint8_t> borderMask512x256) {
    const size_t N = size_t(kBlueprintW) * size_t(kBlueprintH);
    if (plateIds512x256.size() != N || borderMask512x256.size() != N) return;
    numPlates_ = std::clamp(count, 1u, kMaxPlates);
    plates_ = plates;
    plateIds_ = std::move(plateIds512x256);
    borderMask_ = std::move(borderMask512x256);
    undoStack_.clear();
    ++version;
}

void WorldBlueprint::clearEraDetail() {
    eraDetailRgba_.clear();
    provinceDetailRgba_.clear();
    hasEraDetail_ = false;
    hasProvinceDetail_ = false;
    ++version;
}

void WorldBlueprint::packRgba8Stacked(std::vector<uint8_t>& outRgba512x768) const {
    const size_t bandBytes = size_t(kBlueprintW) * size_t(kBlueprintH) * 4u;
    std::vector<uint8_t> top;
    packRgba8(top);
    outRgba512x768.assign(bandBytes * 3u, 0u);
    std::copy(top.begin(), top.end(), outRgba512x768.begin());
    if (hasEraDetail()) {
        std::copy(eraDetailRgba_.begin(), eraDetailRgba_.end(), outRgba512x768.begin() + std::ptrdiff_t(bandBytes));
    }
    if (hasProvinceDetail()) {
        std::copy(provinceDetailRgba_.begin(), provinceDetailRgba_.end(),
                  outRgba512x768.begin() + std::ptrdiff_t(bandBytes * 2u));
    }
}

} // namespace lithos
