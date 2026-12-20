#include "core/GeodesicMesh.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_map>

namespace lithos {

namespace {

constexpr float kPiG = 3.14159265358979323846f;
constexpr float kTwoPiG = 6.28318530717958647692f;

inline Vec3d vAdd(const Vec3d& a, const Vec3d& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec3d vSub(const Vec3d& a, const Vec3d& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec3d vMul(const Vec3d& a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline float vDot(const Vec3d& a, const Vec3d& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3d vCross(const Vec3d& a, const Vec3d& b) {
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
inline Vec3d vNorm(const Vec3d& a) {
    float l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    if (l < 1e-8f) return { 0.0f, 1.0f, 0.0f };
    float inv = 1.0f / l;
    return { a.x * inv, a.y * inv, a.z * inv };
}

inline uint64_t edgeKey(uint32_t a, uint32_t b) {
    if (a > b) std::swap(a, b);
    return (uint64_t(a) << 32) | uint64_t(b);
}

struct IcoEdgeVerts {
    // Subdivided vertices along directed edge (a -> b), length freq + 1
    std::vector<uint32_t> vids;
};

struct TriKeyHash {
    size_t operator()(uint64_t k) const noexcept {
        k ^= k >> 30;
        k *= 0xbf58476d1ce4e5b9ULL;
        k ^= k >> 27;
        k *= 0x94d049bb133111ebULL;
        k ^= k >> 31;
        return size_t(k);
    }
};

} // namespace

void GeodesicMesh::build(uint32_t frequency, uint32_t lutW, uint32_t lutH) {
    freq_ = std::max(4u, frequency);
    const uint32_t F = freq_;

    // 1. Regular icosahedron (12 vertices, 20 triangular faces, 30 edges)
    const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
    std::array<Vec3d, 12> baseV{{
        vNorm({ -1,  t,  0 }), vNorm({  1,  t,  0 }), vNorm({ -1, -t,  0 }), vNorm({  1, -t,  0 }),
        vNorm({  0, -1,  t }), vNorm({  0,  1,  t }), vNorm({  0, -1, -t }), vNorm({  0,  1, -t }),
        vNorm({  t,  0, -1 }), vNorm({  t,  0,  1 }), vNorm({ -t,  0, -1 }), vNorm({ -t,  0,  1 })
    }};

    static constexpr uint32_t baseF[20][3] = {
        {0, 11, 5},  {0, 5, 1},   {0, 1, 7},   {0, 7, 10},  {0, 10, 11},
        {1, 5, 9},   {5, 11, 4},  {11, 10, 2}, {10, 7, 6},  {7, 1, 8},
        {3, 9, 4},   {3, 4, 2},   {3, 2, 6},   {3, 6, 8},   {3, 8, 9},
        {4, 9, 5},   {2, 4, 11},  {6, 2, 10},  {8, 6, 7},   {9, 8, 1}
    };

    const uint32_t expectedCells = 10u * F * F + 2u;
    pos_.clear();
    pos_.reserve(expectedCells);
    for (uint32_t i = 0; i < 12; ++i) pos_.push_back(baseV[i]);

    // 2. Subdivide each of the 30 unique edges into (F-1) interior vertices
    std::unordered_map<uint64_t, std::vector<uint32_t>, TriKeyHash> edgeMap;
    edgeMap.reserve(64);
    auto getEdgeVerts = [&](uint32_t a, uint32_t b) -> std::vector<uint32_t> {
        bool flipped = (a > b);
        uint64_t k = edgeKey(a, b);
        auto it = edgeMap.find(k);
        if (it == edgeMap.end()) {
            uint32_t lo = flipped ? b : a;
            uint32_t hi = flipped ? a : b;
            std::vector<uint32_t> v(F + 1);
            v[0] = lo;
            v[F] = hi;
            for (uint32_t s = 1; s < F; ++s) {
                float w = float(s) / float(F);
                Vec3d p = vNorm(vAdd(vMul(baseV[lo], 1.0f - w), vMul(baseV[hi], w)));
                v[s] = uint32_t(pos_.size());
                pos_.push_back(p);
            }
            it = edgeMap.emplace(k, std::move(v)).first;
        }
        if (!flipped) return it->second;
        std::vector<uint32_t> rev(it->second.rbegin(), it->second.rend());
        return rev;
    };

    // 3. Build adjacency lists directly from subdivided triangle grid
    const uint32_t maxEdges = expectedCells * 6u;
    std::vector<uint32_t> adj;
    adj.reserve(maxEdges);
    std::vector<std::array<uint32_t, 6>> rawNb(expectedCells);
    std::vector<uint8_t> rawCnt(expectedCells, 0);

    auto addUndirected = [&](uint32_t a, uint32_t b) {
        auto addOne = [&](uint32_t u, uint32_t v) {
            uint8_t c = rawCnt[u];
            for (uint8_t k = 0; k < c; ++k) {
                if (rawNb[u][k] == v) return;
            }
            if (c < 6u) {
                rawNb[u][c] = v;
                rawCnt[u] = uint8_t(c + 1u);
            }
        };
        addOne(a, b);
        addOne(b, a);
    };

    std::vector<std::vector<uint32_t>> rows(F + 1);
    for (uint32_t f = 0; f < 20; ++f) {
        uint32_t ia = baseF[f][0], ib = baseF[f][1], ic = baseF[f][2];
        const Vec3d& va = baseV[ia];
        const Vec3d& vb = baseV[ib];
        const Vec3d& vc = baseV[ic];

        auto eAB = getEdgeVerts(ia, ib);
        auto eAC = getEdgeVerts(ia, ic);
        auto eBC = getEdgeVerts(ib, ic);

        for (uint32_t i = 0; i <= F; ++i) {
            rows[i].resize(F - i + 1);
            if (i == 0) {
                rows[0] = eAB;
            } else if (i == F) {
                rows[F][0] = ic;
            } else {
                rows[i][0] = eAC[i];
                rows[i][F - i] = eBC[i];
                for (uint32_t j = 1; j < F - i; ++j) {
                    float wc = float(i) / float(F);
                    float wb = float(j) / float(F);
                    float wa = 1.0f - wb - wc;
                    Vec3d p = vNorm(vAdd(vAdd(vMul(va, wa), vMul(vb, wb)), vMul(vc, wc)));
                    rows[i][j] = uint32_t(pos_.size());
                    pos_.push_back(p);
                }
            }
        }

        for (uint32_t i = 0; i < F; ++i) {
            uint32_t rowLen = F - i;
            for (uint32_t j = 0; j < rowLen; ++j) {
                uint32_t v00 = rows[i][j];
                uint32_t v01 = rows[i][j + 1];
                uint32_t v10 = rows[i + 1][j];
                addUndirected(v00, v01);
                addUndirected(v00, v10);
                addUndirected(v01, v10);
                if (j + 1 < rowLen) {
                    uint32_t v11 = rows[i + 1][j + 1];
                    addUndirected(v01, v11);
                    addUndirected(v10, v11);
                }
            }
        }
    }

    const uint32_t N = uint32_t(pos_.size());
    east_.resize(N);
    north_.resize(N);
    area_.resize(N);
    latSin_.resize(N);
    latAbs_.resize(N);
    corSign_.resize(N);
    nbCount_.resize(N);
    nbIdx_.assign(size_t(N) * kMaxNeighbors, kInvalidCell);
    nbDirE_.assign(size_t(N) * kMaxNeighbors, 0.0f);
    nbDirN_.assign(size_t(N) * kMaxNeighbors, 0.0f);
    nbLen_.assign(size_t(N) * kMaxNeighbors, 0.0f);

    pentagonCount_ = 0;
    double spacingSum = 0.0;
    uint64_t spacingCnt = 0;
    double areaRawSum = 0.0;

    // 4. Precompute orthonormal tangent frame, ordered neighbor ring, edge vectors & dual cell areas
    for (uint32_t i = 0; i < N; ++i) {
        const Vec3d& p = pos_[i];
        latSin_[i] = std::clamp(p.y, -1.0f, 1.0f);
        latAbs_[i] = std::fabs(std::asin(latSin_[i]));
        corSign_[i] = (p.y >= 0.0f) ? -1.0f : 1.0f;

        // Pole-safe tangent frame (switches reference axis smoothly near poles so no NaN/degeneracy!)
        Vec3d refUp = (std::fabs(p.y) < 0.92f) ? Vec3d{ 0.0f, 1.0f, 0.0f } : Vec3d{ 0.0f, 0.0f, 1.0f };
        Vec3d e = vNorm(vCross(refUp, p));
        Vec3d n = vNorm(vCross(p, e));
        east_[i] = e;
        north_[i] = n;

        uint8_t c = rawCnt[i];
        nbCount_[i] = c;
        if (c == 5u) ++pentagonCount_;

        struct SortNb {
            uint32_t id;
            float angle;
            float de;
            float dn;
            float len;
        };
        std::array<SortNb, 6> sorted{};
        double lenAvg = 0.0;
        for (uint8_t k = 0; k < c; ++k) {
            uint32_t j = rawNb[i][k];
            Vec3d d = vSub(pos_[j], p);
            float de = vDot(d, e);
            float dn = vDot(d, n);
            float len = std::sqrt(de * de + dn * dn);
            float ang = std::atan2(dn, de);
            float invL = (len > 1e-6f) ? (1.0f / len) : 1.0f;
            sorted[k] = { j, ang, de * invL, dn * invL, len };
            lenAvg += double(len);
            spacingSum += double(len);
            ++spacingCnt;
        }
        const uint8_t cnt = (c <= kMaxNeighbors) ? c : uint8_t(kMaxNeighbors);
        for (uint8_t a = 1; a < cnt; ++a) {
            SortNb key = sorted[a];
            uint8_t b = a;
            while (b > 0 && key.angle < sorted[b - 1].angle) {
                sorted[b] = sorted[b - 1];
                --b;
            }
            sorted[b] = key;
        }

        for (uint8_t k = 0; k < c; ++k) {
            size_t slot = size_t(i) * kMaxNeighbors + k;
            nbIdx_[slot] = sorted[k].id;
            nbDirE_[slot] = sorted[k].de;
            nbDirN_[slot] = sorted[k].dn;
            nbLen_[slot] = sorted[k].len;
        }
        // Approximate dual Voronoi cell area proportional to polygon ring area (pentagons ~0.83x hex)
        double r = (c > 0) ? (lenAvg / double(c)) : 0.05;
        double a = (c == 5u ? 0.84 : 1.0) * r * r;
        area_[i] = float(a);
        areaRawSum += a;
    }

    avgSpacingRad_ = (spacingCnt > 0) ? float(spacingSum / double(spacingCnt)) : 0.05f;
    if (areaRawSum > 0.0) {
        float scale = float(1.0 / areaRawSum);
        for (uint32_t i = 0; i < N; ++i) area_[i] *= scale;
    }

    // 5. Build fast equirectangular UV -> Geodesic cell lookup LUT using sphere hill-climbing
    //    Speed-over-memory: guarantees O(1) cell lookup during 2D flat & 3D globe rendering!
    lutW_ = std::max(64u, lutW);
    lutH_ = std::max(32u, lutH);
    uvLut_.assign(size_t(lutW_) * size_t(lutH_), 0u);

    // Build coarse cube/latitude bucket index so LUT construction is near-instant even for 40k+ cells
    constexpr uint32_t kLatBands = 64u;
    std::array<std::vector<uint32_t>, kLatBands> bands;
    for (uint32_t i = 0; i < N; ++i) {
        float v = 0.5f - std::asin(latSin_[i]) / kPiG;
        int b = std::clamp(int(v * float(kLatBands)), 0, int(kLatBands) - 1);
        bands[size_t(b)].push_back(i);
    }

    auto findNearestFromDir = [&](const Vec3d& d, uint32_t seed) -> uint32_t {
        uint32_t best = seed;
        float bestDot = vDot(pos_[best], d);
        for (int iter = 0; iter < 64; ++iter) {
            uint32_t nextBest = best;
            uint8_t c = nbCount_[best];
            size_t row = size_t(best) * kMaxNeighbors;
            for (uint8_t k = 0; k < c; ++k) {
                uint32_t nb = nbIdx_[row + k];
                float dp = vDot(pos_[nb], d);
                if (dp > bestDot + 1e-7f) {
                    bestDot = dp;
                    nextBest = nb;
                }
            }
            if (nextBest == best) break;
            best = nextBest;
        }
        return best;
    };

    uint32_t prevSeed = 0u;
    for (uint32_t y = 0; y < lutH_; ++y) {
        float v = (float(y) + 0.5f) / float(lutH_);
        float lat = (0.5f - v) * kPiG;
        float cy = std::sin(lat);
        float cl = std::cos(lat);
        int bCenter = std::clamp(int(v * float(kLatBands)), 0, int(kLatBands) - 1);
        if (!bands[size_t(bCenter)].empty()) {
            prevSeed = bands[size_t(bCenter)][0];
        }
        for (uint32_t x = 0; x < lutW_; ++x) {
            float u = (float(x) + 0.5f) / float(lutW_);
            float lon = (u - 0.5f) * kTwoPiG;
            Vec3d d{ cl * std::cos(lon), cy, cl * std::sin(lon) };
            uint32_t cell = findNearestFromDir(d, prevSeed);
            uvLut_[size_t(y) * size_t(lutW_) + size_t(x)] = cell;
            prevSeed = cell;
        }
    }
}

uint32_t GeodesicMesh::cellAtUV(float u, float v) const {
    if (uvLut_.empty()) return 0u;
    u -= std::floor(u);
    v = std::clamp(v, 0.0f, 0.999999f);
    uint32_t x = std::min(lutW_ - 1u, uint32_t(u * float(lutW_)));
    uint32_t y = std::min(lutH_ - 1u, uint32_t(v * float(lutH_)));
    return uvLut_[size_t(y) * size_t(lutW_) + size_t(x)];
}

uint32_t GeodesicMesh::cellFromDir(float x, float y, float z) const {
    if (pos_.empty()) return 0u;
    Vec3d d = vNorm({ x, y, z });
    float lon = std::atan2(d.z, d.x);
    float lat = std::asin(std::clamp(d.y, -1.0f, 1.0f));
    float u = lon / kTwoPiG + 0.5f;
    float v = 0.5f - lat / kPiG;
    uint32_t cur = cellAtUV(u, v);
    float bestDot = vDot(pos_[cur], d);
    for (int iter = 0; iter < 8; ++iter) {
        uint32_t nextCur = cur;
        uint8_t c = nbCount_[cur];
        size_t row = size_t(cur) * kMaxNeighbors;
        for (uint8_t k = 0; k < c; ++k) {
            uint32_t nb = nbIdx_[row + k];
            float dp = vDot(pos_[nb], d);
            if (dp > bestDot + 1e-7f) {
                bestDot = dp;
                nextCur = nb;
            }
        }
        if (nextCur == cur) break;
        cur = nextCur;
    }
    return cur;
}

uint32_t GeodesicMesh::neighborInDir(uint32_t i, float dirE, float dirN) const {
    uint8_t c = nbCount_[i];
    if (c == 0) return i;
    uint32_t best = nbIdx_[size_t(i) * kMaxNeighbors];
    float bestDot = -2.0f;
    for (uint8_t k = 0; k < c; ++k) {
        size_t s = size_t(i) * kMaxNeighbors + k;
        float dp = dirE * nbDirE_[s] + dirN * nbDirN_[s];
        if (dp > bestDot) {
            bestDot = dp;
            best = nbIdx_[s];
        }
    }
    return best;
}

} // namespace lithos
