#include "core/Snapshot.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>

namespace lithos {

namespace {

struct SnapshotHeader {
    char magic[4];      // "LITH"
    uint32_t version;   // 1
    uint32_t gridW;
    uint32_t gridH;
    uint32_t seed;
    uint32_t numPlates;
    float timeMa;
    float seasonPhase;
    ClimateParams climate;
    uint32_t sliceActive;
    float sliceStartU;
    float sliceStartV;
    float sliceEndU;
    float sliceEndV;
};

template <typename T>
void writeBlob(std::ofstream& f, const std::vector<T>& v) {
    uint64_t bytes = static_cast<uint64_t>(v.size()) * sizeof(T);
    f.write(reinterpret_cast<const char*>(&bytes), sizeof(bytes));
    if (bytes > 0) {
        f.write(reinterpret_cast<const char*>(v.data()), static_cast<std::streamsize>(bytes));
    }
}

template <typename T>
bool readBlob(std::ifstream& f, std::vector<T>& v, uint64_t expectedBytes) {
    uint64_t bytes = 0;
    if (!f.read(reinterpret_cast<char*>(&bytes), sizeof(bytes))) return false;
    if (expectedBytes > 0 && bytes != expectedBytes) return false;
    if (bytes % sizeof(T) != 0) return false;
    v.resize(static_cast<size_t>(bytes / sizeof(T)));
    if (bytes > 0 && !f.read(reinterpret_cast<char*>(v.data()), static_cast<std::streamsize>(bytes))) {
        return false;
    }
    return true;
}

} // namespace

bool saveWorldSnapshot(const std::string& path, const WorldSnapshot& snap) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) {
        std::fprintf(stderr, "[Lithos] Could not open snapshot for writing: %s\n", path.c_str());
        return false;
    }

    SnapshotHeader hdr{};
    std::memcpy(hdr.magic, "LITH", 4);
    hdr.version = 1;
    hdr.gridW = snap.gridW;
    hdr.gridH = snap.gridH;
    hdr.seed = snap.seed;
    hdr.numPlates = snap.numPlates;
    hdr.timeMa = snap.timeMa;
    hdr.seasonPhase = snap.seasonPhase;
    hdr.climate = snap.climate;
    hdr.sliceActive = snap.slice.active ? 1u : 0u;
    hdr.sliceStartU = snap.slice.startU;
    hdr.sliceStartV = snap.slice.startV;
    hdr.sliceEndU = snap.slice.endU;
    hdr.sliceEndV = snap.slice.endV;

    f.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    writeBlob(f, snap.plates);
    writeBlob(f, snap.crustBytes);
    writeBlob(f, snap.tectonicBytes);
    writeBlob(f, snap.mantleBytes);
    writeBlob(f, snap.atmoBytes);
    writeBlob(f, snap.climateBytes);
    writeBlob(f, snap.cloudBytes);

    if (!f.good()) {
        std::fprintf(stderr, "[Lithos] Error while writing snapshot: %s\n", path.c_str());
        return false;
    }
    std::printf("[Lithos] Saved snapshot '%s' (%ux%u, %.2f Ma)\n", path.c_str(), snap.gridW, snap.gridH, snap.timeMa);
    return true;
}

bool loadWorldSnapshot(const std::string& path, WorldSnapshot& outSnap) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        std::fprintf(stderr, "[Lithos] Snapshot not found: %s\n", path.c_str());
        return false;
    }

    SnapshotHeader hdr{};
    if (!f.read(reinterpret_cast<char*>(&hdr), sizeof(hdr))) return false;
    if (std::memcmp(hdr.magic, "LITH", 4) != 0 || hdr.version != 1) {
        std::fprintf(stderr, "[Lithos] Invalid snapshot format/version: %s\n", path.c_str());
        return false;
    }
    if (hdr.gridW == 0 || hdr.gridH == 0 || hdr.numPlates == 0 || hdr.numPlates > kMaxPlates) {
        return false;
    }

    uint64_t pxCount = uint64_t(hdr.gridW) * uint64_t(hdr.gridH);
    WorldSnapshot snap;
    snap.gridW = hdr.gridW;
    snap.gridH = hdr.gridH;
    snap.seed = hdr.seed;
    snap.numPlates = hdr.numPlates;
    snap.timeMa = hdr.timeMa;
    snap.seasonPhase = hdr.seasonPhase;
    snap.climate = hdr.climate;
    snap.slice.active = (hdr.sliceActive != 0);
    snap.slice.startU = hdr.sliceStartU;
    snap.slice.startV = hdr.sliceStartV;
    snap.slice.endU = hdr.sliceEndU;
    snap.slice.endV = hdr.sliceEndV;

    if (!readBlob(f, snap.plates, uint64_t(kMaxPlates) * sizeof(GpuPlate))) return false;
    if (!readBlob(f, snap.crustBytes, pxCount * 16)) return false;
    if (!readBlob(f, snap.tectonicBytes, pxCount * 16)) return false;
    if (!readBlob(f, snap.mantleBytes, pxCount * 8)) return false;
    if (!readBlob(f, snap.atmoBytes, pxCount * 8)) return false;
    if (!readBlob(f, snap.climateBytes, pxCount * 8)) return false;
    if (!readBlob(f, snap.cloudBytes, pxCount * 4)) return false;

    outSnap = std::move(snap);
    std::printf("[Lithos] Loaded snapshot '%s' (%ux%u, %.2f Ma)\n", path.c_str(), outSnap.gridW, outSnap.gridH, outSnap.timeMa);
    return true;
}

} // namespace lithos
