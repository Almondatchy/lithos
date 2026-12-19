#include "core/Snapshot.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>

namespace lithos {

namespace {

// Legacy v1 header layout (frozen for backward compatibility)
struct SnapshotHeaderV1 {
    char magic[4];      // "LITH"
    uint32_t version;   // 1
    uint32_t gridW;
    uint32_t gridH;
    uint32_t seed;
    uint32_t numPlates;
    float timeMa;
    float seasonPhase;
    struct {
        float axialTiltDeg;
        float solarLuminosity;
        float greenhouseCO2;
        float seaLevelOffset;
        float erosionRate;
        float tectonicScale;
    } climate;
    uint32_t sliceActive;
    float sliceStartU;
    float sliceStartV;
    float sliceEndU;
    float sliceEndV;
};

struct SnapshotHeaderV2 {
    SnapshotHeaderV1 base;
    uint32_t autoDisasters;
    uint32_t reserved0;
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

    SnapshotHeaderV2 hdr{};
    std::memcpy(hdr.base.magic, "LITH", 4);
    hdr.base.version = 4;
    hdr.base.gridW = snap.gridW;
    hdr.base.gridH = snap.gridH;
    hdr.base.seed = snap.seed;
    hdr.base.numPlates = snap.numPlates;
    hdr.base.timeMa = snap.timeMa;
    hdr.base.seasonPhase = snap.seasonPhase;
    hdr.base.climate.axialTiltDeg    = snap.climate.axialTiltDeg;
    hdr.base.climate.solarLuminosity = snap.climate.solarLuminosity;
    hdr.base.climate.greenhouseCO2   = snap.climate.greenhouseCO2;
    hdr.base.climate.seaLevelOffset  = snap.climate.seaLevelOffset;
    hdr.base.climate.erosionRate     = snap.climate.erosionRate;
    hdr.base.climate.tectonicScale   = snap.climate.tectonicScale;
    hdr.base.sliceActive = snap.slice.active ? 1u : 0u;
    hdr.base.sliceStartU = snap.slice.startU;
    hdr.base.sliceStartV = snap.slice.startV;
    hdr.base.sliceEndU   = snap.slice.endU;
    hdr.base.sliceEndV   = snap.slice.endV;
    hdr.autoDisasters = snap.climate.autoDisasters ? 1u : 0u;
    hdr.reserved0 = snap.climate.autoCO2 ? 1u : 0u;

    f.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    writeBlob(f, snap.plates);
    writeBlob(f, snap.crustBytes);
    writeBlob(f, snap.tectonicBytes);
    writeBlob(f, snap.mantleBytes);
    writeBlob(f, snap.atmoBytes);
    writeBlob(f, snap.climateBytes);
    writeBlob(f, snap.cloudBytes);
    writeBlob(f, snap.floraBytes);
    writeBlob(f, snap.hazardBytes);
    writeBlob(f, snap.hydroBytes);
    writeBlob(f, snap.provinceBytes);
    writeBlob(f, snap.oceanBytes);
    writeBlob(f, snap.history);

    if (!f.good()) {
        std::fprintf(stderr, "[Lithos] Error while writing snapshot: %s\n", path.c_str());
        return false;
    }
    std::printf("[Lithos] Saved snapshot '%s' (%ux%u, %.2f Ma, v4)\n", path.c_str(), snap.gridW, snap.gridH, snap.timeMa);
    return true;
}

bool loadWorldSnapshot(const std::string& path, WorldSnapshot& outSnap) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        std::fprintf(stderr, "[Lithos] Snapshot not found: %s\n", path.c_str());
        return false;
    }

    SnapshotHeaderV1 base{};
    if (!f.read(reinterpret_cast<char*>(&base), sizeof(base))) return false;
    if (std::memcmp(base.magic, "LITH", 4) != 0 || (base.version < 1 || base.version > 4)) {
        std::fprintf(stderr, "[Lithos] Invalid snapshot format/version: %s\n", path.c_str());
        return false;
    }
    if (base.gridW == 0 || base.gridH == 0 || base.numPlates == 0 || base.numPlates > kMaxPlates) {
        return false;
    }

    bool autoDisasters = true;
    bool autoCO2 = true;
    if (base.version >= 2) {
        uint32_t ext[2]{1u, 1u};
        if (!f.read(reinterpret_cast<char*>(ext), sizeof(ext))) return false;
        autoDisasters = (ext[0] != 0);
        if (base.version >= 4) {
            autoCO2 = ((ext[1] & 1u) != 0u);
        }
    }

    uint64_t pxCount = uint64_t(base.gridW) * uint64_t(base.gridH);
    WorldSnapshot snap;
    snap.gridW = base.gridW;
    snap.gridH = base.gridH;
    snap.seed = base.seed;
    snap.numPlates = base.numPlates;
    snap.timeMa = base.timeMa;
    snap.seasonPhase = base.seasonPhase;
    snap.climate.axialTiltDeg    = base.climate.axialTiltDeg;
    snap.climate.solarLuminosity = base.climate.solarLuminosity;
    snap.climate.greenhouseCO2   = base.climate.greenhouseCO2;
    snap.climate.seaLevelOffset  = base.climate.seaLevelOffset;
    snap.climate.erosionRate     = base.climate.erosionRate;
    snap.climate.tectonicScale   = base.climate.tectonicScale;
    snap.climate.autoDisasters   = autoDisasters;
    snap.climate.autoCO2         = autoCO2;
    snap.slice.active = (base.sliceActive != 0);
    snap.slice.startU = base.sliceStartU;
    snap.slice.startV = base.sliceStartV;
    snap.slice.endU   = base.sliceEndU;
    snap.slice.endV   = base.sliceEndV;

    if (!readBlob(f, snap.plates, uint64_t(kMaxPlates) * sizeof(GpuPlate))) return false;
    if (!readBlob(f, snap.crustBytes, pxCount * 16)) return false;
    if (!readBlob(f, snap.tectonicBytes, pxCount * 16)) return false;
    if (!readBlob(f, snap.mantleBytes, pxCount * 8)) return false;
    if (!readBlob(f, snap.atmoBytes, pxCount * 8)) return false;
    if (!readBlob(f, snap.climateBytes, pxCount * 8)) return false;
    if (!readBlob(f, snap.cloudBytes, pxCount * 4)) return false;

    if (base.version >= 2) {
        if (!readBlob(f, snap.floraBytes, pxCount * 8)) return false;
        if (!readBlob(f, snap.hazardBytes, pxCount * 8)) return false;
    }
    if (base.version >= 3) {
        if (!readBlob(f, snap.hydroBytes, pxCount * 8)) return false;
    }
    if (base.version >= 4) {
        if (!readBlob(f, snap.provinceBytes, pxCount * 8)) return false;
        if (!readBlob(f, snap.oceanBytes, pxCount * 8)) return false;
        if (!readBlob(f, snap.history, 0)) return false;
    }

    outSnap = std::move(snap);
    std::printf("[Lithos] Loaded snapshot '%s' (%ux%u, %.2f Ma, v%u)\n",
                path.c_str(), outSnap.gridW, outSnap.gridH, outSnap.timeMa, base.version);
    return true;
}

} // namespace lithos
