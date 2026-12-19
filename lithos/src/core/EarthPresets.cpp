#include "core/EarthPresets.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lithos {

namespace {

constexpr float kPi = 3.14159265359f;

struct LonLatPt {
    float lon; // -180..+180
    float lat; // -90..+90 (+North)
};

struct PolyDef {
    const LonLatPt* pts;
    int count;
    float baseElev; // km above sea level
    uint8_t plateId;
};

struct RidgeDef {
    float lon0, lat0, lon1, lat1;
    float widthDeg;
    float heightKm;
};

struct TrenchDef {
    float lon0, lat0, lon1, lat1;
    float widthDeg;
    float depthKm;
};

struct PlateSeedDef {
    float lon, lat;
    float velU, velV;
    float isCont;
    float r, g, b;
};

float hash2f(float x, float y, uint32_t seed) {
    uint32_t hx = uint32_t(int32_t(std::floor(x * 131.0f)) * 374761393);
    uint32_t hy = uint32_t(int32_t(std::floor(y * 131.0f)) * 668265263);
    uint32_t h = hx ^ hy ^ (seed * 2246822519u);
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return float(h & 0xFFFFu) / 65535.0f;
}

float smoothNoise(float x, float y, uint32_t seed) {
    float ix = std::floor(x);
    float iy = std::floor(y);
    float fx = x - ix;
    float fy = y - iy;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    float a = hash2f(ix, iy, seed);
    float b = hash2f(ix + 1.0f, iy, seed);
    float c = hash2f(ix, iy + 1.0f, seed);
    float d = hash2f(ix + 1.0f, iy + 1.0f, seed);
    return (a * (1.0f - fx) + b * fx) * (1.0f - fy) + (c * (1.0f - fx) + d * fx) * fy;
}

float fbmSphere(float lonDeg, float latDeg, uint32_t seed, int oct = 4) {
    float lon = lonDeg * (kPi / 180.0f);
    float lat = latDeg * (kPi / 180.0f);
    float cx = std::cos(lat) * std::cos(lon);
    float cy = std::cos(lat) * std::sin(lon);
    float cz = std::sin(lat);
    float sum = 0.0f, amp = 0.5f, freq = 2.2f;
    for (int i = 0; i < oct; ++i) {
        float n = 0.5f * smoothNoise(cx * freq + cz * freq * 0.7f, cy * freq - cz * freq * 0.5f, seed + uint32_t(i) * 97u)
                + 0.5f * smoothNoise(cy * freq + 4.3f, cx * freq - cz * freq * 0.8f, seed + 51u + uint32_t(i) * 37u);
        sum += amp * (n * 2.0f - 1.0f);
        freq *= 2.05f;
        amp *= 0.5f;
    }
    return sum;
}

float distToSegmentDeg(float lon, float lat, float lon0, float lat0, float lon1, float lat1) {
    float dLon = lon - lon0;
    if (dLon > 180.0f) dLon -= 360.0f;
    if (dLon < -180.0f) dLon += 360.0f;
    float sLon = lon1 - lon0;
    if (sLon > 180.0f) sLon -= 360.0f;
    if (sLon < -180.0f) sLon += 360.0f;
    float dLat = lat - lat0;
    float sLat = lat1 - lat0;
    float cosLat = std::max(0.22f, std::cos((0.5f * (lat0 + lat1)) * kPi / 180.0f));
    float dx = dLon * cosLat, sx = sLon * cosLat;
    float len2 = sx * sx + sLat * sLat;
    float t = (len2 > 1e-5f) ? std::clamp((dx * sx + dLat * sLat) / len2, 0.0f, 1.0f) : 0.0f;
    return std::hypot(dx - sx * t, dLat - sLat * t);
}

bool pointInPoly(float lon, float lat, const LonLatPt* pts, int count) {
    bool inside = false;
    for (int i = 0, j = count - 1; i < count; j = i++) {
        float xi = pts[i].lon, yi = pts[i].lat;
        float xj = pts[j].lon, yj = pts[j].lat;
        if ((yi > lat) != (yj > lat)) {
            float xInt = (xj - xi) * (lat - yi) / ((yj - yi) + 1e-6f) + xi;
            if (lon < xInt) inside = !inside;
        }
    }
    return inside;
}

float signedDistPoly(float lon, float lat, const LonLatPt* pts, int count) {
    bool in = pointInPoly(lon, lat, pts, count);
    float minD = 999.0f;
    for (int i = 0, j = count - 1; i < count; j = i++) {
        float d = distToSegmentDeg(lon, lat, pts[j].lon, pts[j].lat, pts[i].lon, pts[i].lat);
        if (d < minD) minD = d;
    }
    return in ? minD : -minD;
}

// --- Modern Earth / LGM Continent Polygons ---
constexpr LonLatPt kNorthAmerica[] = {
    {-168,66},{-162,70},{-136,70},{-112,69},{-95,69},{-82,64},{-75,58},{-64,60},{-55,51},
    {-66,44},{-72,41},{-76,35},{-81,25},{-83,30},{-90,29},{-97,26},{-95,18},{-87,21},{-84,15},
    {-79,9},{-83,9},{-89,14},{-105,20},{-110,24},{-114,32},{-122,38},{-125,49},{-136,57},{-152,60},{-164,56}
};
constexpr LonLatPt kGreenland[] = {
    {-52,60},{-42,60},{-20,70},{-18,81},{-36,83},{-62,81},{-72,77},{-58,72},{-53,66}
};
constexpr LonLatPt kSouthAmerica[] = {
    {-78,10},{-68,12},{-60,8},{-50,1},{-35,-6},{-38,-14},{-42,-23},{-52,-33},{-64,-40},
    {-68,-54},{-74,-53},{-75,-42},{-71,-20},{-81,-5},{-79,2}
};
constexpr LonLatPt kEurasia[] = {
    {-9,37},{-9,43},{-2,44},{-4,48},{4,52},{9,55},{12,56},{5,60},{14,68},{30,71},{48,68},
    {62,71},{82,73},{108,76},{132,72},{160,69},{178,66},{162,59},{156,51},{141,54},{135,43},
    {129,35},{121,39},{122,31},{119,24},{110,20},{109,11},{101,13},{103,2},{98,9},{96,17},
    {88,22},{80,14},{77,8},{72,21},{66,25},{56,26},{48,30},{50,24},{60,22},{44,13},{35,30},
    {36,36},{27,37},{25,40},{19,42},{14,45},{10,44},{5,43},{0,38},{-6,36}
};
constexpr LonLatPt kUK[] = {{-6,50},{2,51},{0,57},{-5,58},{-7,54}};
constexpr LonLatPt kJapan[] = {{130,31},{135,34},{141,36},{144,44},{140,42},{136,37},{131,34}};
constexpr LonLatPt kAfrica[] = {
    {-17,15},{-16,21},{-10,30},{-6,36},{3,37},{11,37},{15,32},{25,32},{33,31},{40,21},
    {43,12},{51,11},{44,2},{40,-6},{40,-15},{34,-26},{27,-33},{18,-35},{14,-23},{12,-11},
    {9,-1},{9,5},{-1,5},{-8,5},{-13,9}
};
constexpr LonLatPt kMadagascar[] = {{44,-25},{47,-25},{50,-13},{48,-12},{44,-19}};
constexpr LonLatPt kArabia[] = {{35,30},{43,13},{51,15},{59,22},{56,26},{48,30},{40,32}};
constexpr LonLatPt kIndia[] = {{67,25},{72,21},{77,8},{80,14},{88,22},{86,28},{75,34},{68,31}};
constexpr LonLatPt kAustralia[] = {
    {114,-22},{123,-17},{130,-12},{136,-12},{142,-11},{146,-18},{153,-26},{151,-34},
    {146,-39},{138,-35},{128,-32},{115,-34},{113,-26}
};
constexpr LonLatPt kIndonesia[] = {{95,5},{106,-6},{118,-8},{127,-7},{124,1},{115,3},{104,2}};
constexpr LonLatPt kNewGuinea[] = {{132,-2},{141,-3},{150,-10},{143,-9},{135,-5}};
constexpr LonLatPt kAntarctica[] = {
    {-180,-72},{-150,-75},{-110,-73},{-70,-66},{-56,-64},{-30,-72},{0,-70},{35,-68},
    {75,-67},{115,-66},{155,-69},{180,-72},{180,-90},{-180,-90}
};

// --- Pangaea (250 Ma) Unified Supercontinent Crescent ---
constexpr LonLatPt kPangaeaNorth[] = {
    {-85,62},{-60,68},{-25,70},{10,64},{38,58},{62,62},{82,56},{88,42},{65,28},
    {38,20},{18,22},{4,14},{-18,12},{-38,10},{-60,12},{-78,18},{-88,28},{-95,42}
};
constexpr LonLatPt kPangaeaSouth[] = {
    {-68,14},{-38,12},{-12,8},{12,6},{32,-6},{56,-14},{74,-28},{66,-44},{42,-58},
    {12,-66},{-24,-68},{-52,-56},{-66,-38},{-74,-18},{-76,0}
};
constexpr LonLatPt kPangaeaEastAsia[] = {
    {86,44},{112,48},{128,36},{124,20},{104,16},{90,26}
};

// --- Cretaceous (100 Ma) High-Sea-Level Greenhouse ---
constexpr LonLatPt kCretWestNA[] = {{-158,64},{-132,70},{-112,62},{-106,42},{-102,22},{-114,22},{-126,38},{-142,56}};
constexpr LonLatPt kCretEastNA[] = {{-90,64},{-62,62},{-56,46},{-68,32},{-84,30},{-92,44}};
constexpr LonLatPt kCretSA[] = {{-78,6},{-54,10},{-36,-4},{-42,-28},{-66,-52},{-74,-40},{-74,-16}};
constexpr LonLatPt kCretAfrica[] = {{-18,14},{-6,34},{18,32},{34,26},{42,6},{34,-26},{18,-36},{8,-10},{-8,4}};
constexpr LonLatPt kCretEurasia[] = {{-4,42},{14,56},{46,66},{94,72},{142,68},{150,52},{126,34},{102,22},{76,30},{44,36},{18,38}};
constexpr LonLatPt kCretIndia[] = {{62,-16},{72,-12},{76,-28},{66,-32}};
constexpr LonLatPt kCretAusAnt[] = {{-140,-66},{-50,-64},{20,-62},{95,-58},{142,-42},{154,-56},{130,-74},{-10,-78},{-110,-76}};

// --- Cryogenian (700 Ma) Rodinia Breakup ---
constexpr LonLatPt kRodiniaA[] = {{-65,24},{-30,36},{12,30},{28,8},{10,-16},{-28,-22},{-62,-8}};
constexpr LonLatPt kRodiniaB[] = {{52,18},{88,26},{116,8},{102,-20},{66,-28},{42,-8}};
constexpr LonLatPt kRodiniaC[] = {{-148,16},{-116,22},{-98,-4},{-114,-32},{-144,-24}};
constexpr LonLatPt kRodiniaSouth[] = {{-45,-48},{10,-46},{45,-56},{18,-72},{-38,-70}};

// --- Mountain Belts & Trenches for Modern / LGM ---
constexpr RidgeDef kModernRidges[] = {
    { 72, 34, 102, 28, 7.5f, 5.2f },   // Himalayas & Tibet
    { 78, 36,  98, 33, 9.0f, 3.8f },   // Tibetan Plateau
    {-70, 10, -73,-52, 4.2f, 4.3f },   // Andes
    {-128,60, -105,32, 6.2f, 3.3f },   // Rockies
    {-120,40, -116,35, 3.0f, 2.4f },   // Sierra Nevada
    {  6, 45,  16, 47, 3.5f, 2.9f },   // Alps
    { 40, 44,  49, 40, 3.2f, 2.8f },   // Caucasus
    { 45, 36,  57, 27, 4.0f, 2.4f },   // Zagros
    { 36, 12,  40,  4, 4.5f, 2.3f },   // Ethiopian Highlands
    { 32, -3,  35,-16, 3.5f, 1.8f },   // East African Rift shoulders
    {-82, 34, -68, 45, 3.2f, 1.3f },   // Appalachians
    { 59, 66,  59, 51, 3.0f, 1.4f },   // Urals
    { -6, 31,   7, 36, 3.0f, 2.0f },   // Atlas
    { 94, 44, 110, 49, 4.5f, 2.4f },   // Altai
};

constexpr TrenchDef kModernTrenches[] = {
    { 142, 11, 146, 20, 3.5f, 5.5f },  // Mariana
    { -79, -5, -73,-44, 3.2f, 3.8f },  // Peru-Chile
    { 141, 30, 148, 45, 3.2f, 4.2f },  // Japan / Kuril
    { 100, -4, 120,-10, 3.0f, 3.6f },  // Java
    {-175,-15,-178,-30, 3.0f, 4.5f },  // Tonga-Kermadec
    {-178, 52,-152, 56, 3.0f, 3.8f },  // Aleutian
};

constexpr RidgeDef kPangaeaRidges[] = {
    {-45, 16,  18, 22, 6.5f, 4.6f },   // Central Pangaean Mountains
    {-74, 10, -72,-54, 4.5f, 3.8f },   // Gondwanide cordillera
    { 56, 58,  66, 32, 4.5f, 3.1f },   // Uralian orogen
};

constexpr RidgeDef kCretRidges[] = {
    {-128,60,-108, 28, 5.5f, 3.5f },   // Cordilleran arc
    { -76,  4, -74,-46, 4.2f, 3.4f },  // Proto-Andes
    {  46, 40,  96, 32, 5.5f, 2.6f },  // Tethyan margin
};

constexpr PlateSeedDef kModernPlates[] = {
    {-100, 45,  0.025f,  0.005f, 1.0f, 0.25f, 0.52f, 0.44f}, // North America
    { -60,-18, -0.022f,  0.006f, 1.0f, 0.34f, 0.58f, 0.36f}, // South America
    {  50, 50,  0.018f, -0.005f, 1.0f, 0.48f, 0.44f, 0.62f}, // Eurasia
    {  20,  5,  0.016f,  0.014f, 1.0f, 0.68f, 0.48f, 0.26f}, // Africa
    {  78, 22,  0.015f, -0.036f, 1.0f, 0.72f, 0.32f, 0.34f}, // India (moving N)
    {  46, 23,  0.018f, -0.018f, 1.0f, 0.64f, 0.58f, 0.32f}, // Arabia
    { 135,-24,  0.012f, -0.028f, 1.0f, 0.74f, 0.40f, 0.28f}, // Australia
    {   0,-82,  0.002f,  0.000f, 1.0f, 0.72f, 0.80f, 0.88f}, // Antarctica
    {-145, 10, -0.042f, -0.012f, 0.0f, 0.14f, 0.34f, 0.58f}, // Pacific
    { -95,-12,  0.045f,  0.004f, 0.0f, 0.18f, 0.42f, 0.66f}, // Nazca
    { -32, 20,  0.015f,  0.004f, 0.0f, 0.16f, 0.30f, 0.52f}, // Atlantic W/E
    {  80,-35,  0.020f, -0.015f, 0.0f, 0.15f, 0.38f, 0.56f}, // Indian Ocean
};

void buildEraData(EarthEra era,
                  std::vector<uint8_t>& outDetailRgba,
                  WorldBlueprint& bp) {
    outDetailRgba.assign(size_t(kBlueprintW) * size_t(kBlueprintH) * 4u, 0u);
    bp.clear();
    bp.active = true;

    std::vector<PolyDef> polys;
    const RidgeDef* ridges = nullptr;
    int ridgeCount = 0;
    const TrenchDef* trenches = nullptr;
    int trenchCount = 0;
    uint32_t seed = 2026;
    float iceLatDeg = 67.0f;
    float seaBias = 0.0f;
    float moistBoost = 0.0f;

    switch (era) {
        case EarthEra::Cryogenian:
            polys = {
                {kRodiniaA, int(std::size(kRodiniaA)), 0.75f, 0},
                {kRodiniaB, int(std::size(kRodiniaB)), 0.65f, 1},
                {kRodiniaC, int(std::size(kRodiniaC)), 0.55f, 2},
                {kRodiniaSouth, int(std::size(kRodiniaSouth)), 0.85f, 3},
            };
            seed = 700;
            iceLatDeg = 8.0f; // Snowball Earth reaches tropics
            moistBoost = -0.15f;
            break;
        case EarthEra::Pangaea:
            polys = {
                {kPangaeaNorth, int(std::size(kPangaeaNorth)), 0.82f, 0},
                {kPangaeaSouth, int(std::size(kPangaeaSouth)), 0.90f, 1},
                {kPangaeaEastAsia, int(std::size(kPangaeaEastAsia)), 0.60f, 2},
            };
            ridges = kPangaeaRidges; ridgeCount = int(std::size(kPangaeaRidges));
            seed = 250;
            iceLatDeg = 76.0f;
            moistBoost = -0.12f;
            break;
        case EarthEra::Cretaceous:
            polys = {
                {kCretWestNA, int(std::size(kCretWestNA)), 0.65f, 0},
                {kCretEastNA, int(std::size(kCretEastNA)), 0.48f, 0},
                {kCretSA, int(std::size(kCretSA)), 0.62f, 1},
                {kCretAfrica, int(std::size(kCretAfrica)), 0.52f, 2},
                {kCretEurasia, int(std::size(kCretEurasia)), 0.55f, 3},
                {kCretIndia, int(std::size(kCretIndia)), 0.55f, 4},
                {kCretAusAnt, int(std::size(kCretAusAnt)), 0.58f, 5},
            };
            ridges = kCretRidges; ridgeCount = int(std::size(kCretRidges));
            seed = 100;
            iceLatDeg = 92.0f; // Ice-free polar greenhouse
            seaBias = -0.18f;
            moistBoost = 0.20f;
            break;
        case EarthEra::LastGlacialMax:
        case EarthEra::Modern:
            polys = {
                {kNorthAmerica, int(std::size(kNorthAmerica)), 0.66f, 0},
                {kGreenland, int(std::size(kGreenland)), 1.55f, 0},
                {kSouthAmerica, int(std::size(kSouthAmerica)), 0.60f, 1},
                {kEurasia, int(std::size(kEurasia)), 0.68f, 2},
                {kUK, int(std::size(kUK)), 0.35f, 2},
                {kJapan, int(std::size(kJapan)), 0.72f, 2},
                {kAfrica, int(std::size(kAfrica)), 0.68f, 3},
                {kMadagascar, int(std::size(kMadagascar)), 0.52f, 3},
                {kArabia, int(std::size(kArabia)), 0.66f, 5},
                {kIndia, int(std::size(kIndia)), 0.58f, 4},
                {kAustralia, int(std::size(kAustralia)), 0.44f, 6},
                {kIndonesia, int(std::size(kIndonesia)), 0.48f, 2},
                {kNewGuinea, int(std::size(kNewGuinea)), 0.75f, 6},
                {kAntarctica, int(std::size(kAntarctica)), 1.85f, 7},
            };
            ridges = kModernRidges; ridgeCount = int(std::size(kModernRidges));
            trenches = kModernTrenches; trenchCount = int(std::size(kModernTrenches));
            seed = (era == EarthEra::LastGlacialMax) ? 20000 : 2026;
            iceLatDeg = (era == EarthEra::LastGlacialMax) ? 46.0f : 68.0f;
            seaBias = (era == EarthEra::LastGlacialMax) ? 0.35f : 0.0f;
            moistBoost = (era == EarthEra::LastGlacialMax) ? -0.10f : 0.04f;
            break;
    }

    // Base plate tessellation first, then stamp era-specific drift vectors & hotspots
    bp.autoSeedRandom(seed, 12);
    bp.active = true;

    // Populate plate metadata (drift vectors)
    for (uint32_t i = 0; i < uint32_t(std::size(kModernPlates)); ++i) {
        const auto& ps = kModernPlates[i];
        float u = (ps.lon + 180.0f) / 360.0f;
        float v = (90.0f - ps.lat) / 180.0f;
        bp.setPlateDrift(u, v, ps.velU, ps.velV);
    }

    // Stamp realistic hotspots
    auto addHS = [&](float lon, float lat, float intensity, float rad) {
        bp.addOrRemoveHotspot((lon + 180.0f) / 360.0f, (90.0f - lat) / 180.0f, intensity, rad);
    };
    if (era == EarthEra::Modern || era == EarthEra::LastGlacialMax) {
        addHS(-155.5f, 19.5f, 0.95f, 0.036f); // Hawaii
        addHS( -19.0f, 64.9f, 0.88f, 0.038f); // Iceland
        addHS(-110.5f, 44.6f, 0.82f, 0.035f); // Yellowstone
        addHS( -90.5f, -0.5f, 0.80f, 0.030f); // Galapagos
        addHS(  55.5f,-21.1f, 0.82f, 0.032f); // Reunion
        addHS(  40.6f, 11.8f, 0.78f, 0.032f); // Afar
    } else if (era == EarthEra::Pangaea) {
        addHS( 104.0f, 28.0f, 0.92f, 0.055f); // Siberian / Emeishan plume
        addHS(  -8.0f, 20.0f, 0.85f, 0.048f); // CAMP rift plume
    } else if (era == EarthEra::Cretaceous) {
        addHS(  72.0f,-22.0f, 0.95f, 0.050f); // Deccan precursor
        addHS(-160.0f, 12.0f, 0.90f, 0.055f); // Ontong Java
    } else {
        addHS(   0.0f, 10.0f, 0.86f, 0.045f); // Rodinia rift plume
    }
    bp.bakeHotspotField();

    // Paint equirectangular detail grid (512x256)
    for (uint32_t y = 0; y < kBlueprintH; ++y) {
        float v = (float(y) + 0.5f) / float(kBlueprintH);
        float lat = 90.0f - v * 180.0f;
        float absLat = std::fabs(lat);
        for (uint32_t x = 0; x < kBlueprintW; ++x) {
            float u = (float(x) + 0.5f) / float(kBlueprintW);
            float lon = u * 360.0f - 180.0f;

            float bestSigned = -999.0f;
            float baseElev = -4.0f;
            for (const auto& poly : polys) {
                float sd = signedDistPoly(lon, lat, poly.pts, poly.count);
                if (sd > bestSigned) {
                    bestSigned = sd;
                    baseElev = poly.baseElev;
                }
            }

            float coastNoise = fbmSphere(lon, lat, seed, 4) * 2.8f;
            float sdN = bestSigned + coastNoise;
            float landMask = std::clamp((sdN + 1.8f) / 3.6f, 0.0f, 1.0f);
            float shelfMask = std::clamp((sdN + 7.5f) / 7.5f, 0.0f, 1.0f);

            float detail = fbmSphere(lon, lat, seed + 313u, 4);
            float elev = -4.2f + shelfMask * 3.7f + landMask * (0.5f + baseElev + detail * 0.45f) + seaBias;

            float ridgeVal = 0.0f;
            for (int i = 0; i < ridgeCount; ++i) {
                float d = distToSegmentDeg(lon, lat, ridges[i].lon0, ridges[i].lat0, ridges[i].lon1, ridges[i].lat1);
                float t = std::max(0.0f, 1.0f - d / ridges[i].widthDeg);
                float r = t * t * (0.65f + 0.35f * std::fabs(detail));
                elev += r * ridges[i].heightKm;
                ridgeVal = std::max(ridgeVal, std::clamp(r * 1.15f, 0.0f, 1.0f));
            }
            for (int i = 0; i < trenchCount; ++i) {
                float d = distToSegmentDeg(lon, lat, trenches[i].lon0, trenches[i].lat0, trenches[i].lon1, trenches[i].lat1);
                float t = std::max(0.0f, 1.0f - d / trenches[i].widthDeg);
                elev -= t * t * trenches[i].depthKm;
            }

            // Mid-ocean ridge hint in Atlantic & Pacific for Modern/LGM
            if (era == EarthEra::Modern || era == EarthEra::LastGlacialMax) {
                float dMAR = distToSegmentDeg(lon, lat, -28, 60, -14, -45);
                if (dMAR < 6.0f) elev += (1.0f - dMAR / 6.0f) * 1.3f;
                float dEPR = distToSegmentDeg(lon, lat, -104, 15, -112, -52);
                if (dEPR < 6.0f) elev += (1.0f - dEPR / 6.0f) * 1.0f;
            }

            // Ice sheet seed
            float ice = 0.0f;
            if (era == EarthEra::Cryogenian) {
                ice = std::clamp(0.76f + 0.22f * (absLat / 90.0f) + detail * 0.08f, 0.0f, 1.0f);
            } else if (absLat > iceLatDeg + detail * 6.0f) {
                ice = std::clamp((absLat - iceLatDeg) / 14.0f, 0.0f, 1.0f);
            } else if (era == EarthEra::LastGlacialMax && lat > 43.0f && lat < 72.0f &&
                       ((lon > -128.0f && lon < -60.0f) || (lon > 5.0f && lon < 62.0f))) {
                ice = std::clamp((lat - 43.0f) / 12.0f, 0.0f, 0.95f);
            }
            if (elev > 3.6f && era != EarthEra::Cretaceous) {
                ice = std::max(ice, std::clamp((elev - 3.5f) * 0.45f, 0.0f, 0.92f));
            }

            // Moisture seed (ITCZ rain belt + westerlies + subtropical deserts)
            float itcz = std::exp(-std::pow(absLat / 13.0f, 2.0f)) * 0.85f;
            float subTropDry = std::exp(-std::pow((absLat - 25.0f) / 9.5f, 2.0f)) * 0.58f;
            float midLatWet = std::exp(-std::pow((absLat - 50.0f) / 14.0f, 2.0f)) * 0.52f;
            float coastWet = std::clamp(1.0f - std::max(0.0f, sdN) / 18.0f, 0.0f, 1.0f) * 0.24f;
            float moist = std::clamp(0.28f + itcz + midLatWet + coastWet - subTropDry + moistBoost + detail * 0.14f, 0.04f, 0.99f);

            // Sahara/Arabia arid belt boost for Modern
            if ((era == EarthEra::Modern || era == EarthEra::LastGlacialMax) &&
                lat > 14.0f && lat < 33.0f && lon > -15.0f && lon < 60.0f) {
                moist = std::min(moist, 0.11f);
            }
            // Amazon/Congo/Indonesia rainforest boost
            if (era == EarthEra::Modern &&
                ((lat > -12.0f && lat < 6.0f && lon > -75.0f && lon < -48.0f) ||
                 (lat > -6.0f && lat < 6.0f && lon > 10.0f && lon < 32.0f) ||
                 (lat > -8.0f && lat < 8.0f && lon > 96.0f && lon < 146.0f))) {
                moist = std::max(moist, 0.94f);
            }

            elev = std::clamp(elev, -9.5f, 8.5f);
            uint8_t rByte = uint8_t(std::clamp(std::lround((elev + 9.5f) / 18.0f * 255.0f), 0L, 255L));
            uint8_t gByte = uint8_t(std::clamp(std::lround(ridgeVal * 255.0f), 0L, 255L));
            uint8_t bByte = uint8_t(std::clamp(std::lround(ice * 255.0f), 0L, 255L));
            uint8_t aByte = uint8_t(std::clamp(std::lround(moist * 254.0f) + 1L, 1L, 255L)); // >=1 signals valid era override

            size_t idx = (size_t(y) * kBlueprintW + x) * 4u;
            outDetailRgba[idx + 0] = rByte;
            outDetailRgba[idx + 1] = gByte;
            outDetailRgba[idx + 2] = bByte;
            outDetailRgba[idx + 3] = aByte;
        }
    }

    bp.setEraDetail(std::move(outDetailRgba));
}

} // namespace

EarthEraConfig getEarthEraConfig(EarthEra era) {
    EarthEraConfig cfg{};
    cfg.era = era;
    switch (era) {
        case EarthEra::Cryogenian:
            cfg.seed = 700;
            cfg.startTimeMa = 0.0f;
            cfg.climate.axialTiltDeg = 23.4f;
            cfg.climate.solarLuminosity = 0.94f;
            cfg.climate.greenhouseCO2 = 0.45f;
            cfg.climate.seaLevelOffset = -0.25f;
            cfg.climate.erosionRate = 0.55f;
            cfg.climate.tectonicScale = 1.0f;
            break;
        case EarthEra::Pangaea:
            cfg.seed = 250;
            cfg.startTimeMa = 0.0f;
            cfg.climate.axialTiltDeg = 23.5f;
            cfg.climate.solarLuminosity = 0.98f;
            cfg.climate.greenhouseCO2 = 1.85f;
            cfg.climate.seaLevelOffset = -0.15f;
            cfg.climate.erosionRate = 1.15f;
            cfg.climate.tectonicScale = 1.25f;
            break;
        case EarthEra::Cretaceous:
            cfg.seed = 100;
            cfg.startTimeMa = 0.0f;
            cfg.climate.axialTiltDeg = 23.5f;
            cfg.climate.solarLuminosity = 0.99f;
            cfg.climate.greenhouseCO2 = 2.40f;
            cfg.climate.seaLevelOffset = 0.35f;
            cfg.climate.erosionRate = 1.35f;
            cfg.climate.tectonicScale = 1.20f;
            break;
        case EarthEra::LastGlacialMax:
            cfg.seed = 20000;
            cfg.startTimeMa = 0.0f;
            cfg.climate.axialTiltDeg = 22.99f;
            cfg.climate.solarLuminosity = 1.00f;
            cfg.climate.greenhouseCO2 = 0.65f;
            cfg.climate.seaLevelOffset = -0.35f;
            cfg.climate.erosionRate = 0.95f;
            cfg.climate.tectonicScale = 0.85f;
            break;
        case EarthEra::Modern:
            cfg.seed = 2026;
            cfg.startTimeMa = 0.0f;
            cfg.climate.axialTiltDeg = 23.44f;
            cfg.climate.solarLuminosity = 1.00f;
            cfg.climate.greenhouseCO2 = 1.00f;
            cfg.climate.seaLevelOffset = 0.00f;
            cfg.climate.erosionRate = 1.00f;
            cfg.climate.tectonicScale = 1.00f;
            break;
    }
    cfg.climate.autoDisasters = true;
    return cfg;
}

void buildEarthEraBlueprint(EarthEra era, WorldBlueprint& outBlueprint, ClimateParams& outClimate, float& outTimeMa) {
    // Speed-over-memory cache: build each era once and clone instantaneously on repeat switches
    static std::array<bool, kEarthEraCount> sCached{};
    static std::array<WorldBlueprint, kEarthEraCount> sBlueprints{};

    uint32_t idx = uint32_t(era) % kEarthEraCount;
    if (!sCached[idx]) {
        std::vector<uint8_t> detailRgba;
        buildEraData(era, detailRgba, sBlueprints[idx]);
        sCached[idx] = true;
    }

    EarthEraConfig cfg = getEarthEraConfig(era);
    outBlueprint = sBlueprints[idx];
    outClimate = cfg.climate;
    outTimeMa = cfg.startTimeMa;
}

} // namespace lithos
