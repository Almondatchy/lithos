#include "gpu/Simulation.hpp"
#include "core/WorldBlueprint.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

namespace lithos {

namespace {

// IEEE-754 half-precision (FP16) to FP32 decoder for RGBA16F/RG16F telemetry readback
float halfToFloat(uint16_t h) {
    uint32_t sign = (h & 0x8000u) << 16;
    uint32_t exp  = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    uint32_t bits = 0;

    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            exp = 1;
            while ((mant & 0x0400u) == 0) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            bits = sign | ((exp + 112u) << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 112u) << 23) | (mant << 13);
    }
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

void hsvToRgb(float h, float s, float v, float& r, float& g, float& b) {
    float c = v * s;
    float x = c * (1.0f - std::abs(std::fmod(h * 6.0f, 2.0f) - 1.0f));
    float m = v - c;
    int sector = int(std::floor(h * 6.0f)) % 6;
    switch (sector) {
        case 0: r = c; g = x; b = 0; break;
        case 1: r = x; g = c; b = 0; break;
        case 2: r = 0; g = c; b = x; break;
        case 3: r = 0; g = x; b = c; break;
        case 4: r = x; g = 0; b = c; break;
        default: r = c; g = 0; b = x; break;
    }
    r += m; g += m; b += m;
}

uint32_t divUp(uint32_t a, uint32_t b) {
    return (a + b - 1u) / b;
}

} // namespace

Simulation::~Simulation() {
    shutdown();
}

bool Simulation::init(const GpuContext& gpu, uint32_t gridW, uint32_t gridH, uint32_t seed) {
    gpu_ = &gpu;
    gridW_ = gridW;
    gridH_ = gridH;

    if (!createPipelines()) return false;
    if (!createResources()) return false;

    ClimateParams defaultClimate{};
    regenerate(seed, defaultClimate);
    return true;
}

bool Simulation::resize(uint32_t gridW, uint32_t gridH, uint32_t seed, const ClimateParams& climate) {
    if (!gpu_ || !gpu_->device()) return false;
    SDL_GPUDevice* dev = gpu_->device();
    SDL_WaitForGPUIdle(dev);

    if (cursorFence_) {
        SDL_ReleaseGPUFence(dev, cursorFence_);
        cursorFence_ = nullptr;
    }
    if (cursorTB_) {
        SDL_ReleaseGPUTransferBuffer(dev, cursorTB_);
        cursorTB_ = nullptr;
    }
    if (vitalsFence_) {
        SDL_ReleaseGPUFence(dev, vitalsFence_);
        vitalsFence_ = nullptr;
    }
    if (vitalsTB_) {
        SDL_ReleaseGPUTransferBuffer(dev, vitalsTB_);
        vitalsTB_ = nullptr;
    }
    telemetry_.valid = false;
    vitals_.valid = false;

    releaseResources();
    gridW_ = gridW;
    gridH_ = gridH;

    if (!createResources()) return false;
    regenerate(seed, climate);
    return true;
}

void Simulation::shutdown() {
    if (!gpu_ || !gpu_->device()) return;
    SDL_GPUDevice* dev = gpu_->device();
    SDL_WaitForGPUIdle(dev);

    if (cursorFence_) {
        SDL_ReleaseGPUFence(dev, cursorFence_);
        cursorFence_ = nullptr;
    }
    if (cursorTB_) {
        SDL_ReleaseGPUTransferBuffer(dev, cursorTB_);
        cursorTB_ = nullptr;
    }
    if (vitalsFence_) {
        SDL_ReleaseGPUFence(dev, vitalsFence_);
        vitalsFence_ = nullptr;
    }
    if (vitalsTB_) {
        SDL_ReleaseGPUTransferBuffer(dev, vitalsTB_);
        vitalsTB_ = nullptr;
    }

    releaseResources();

    auto relPipe = [dev](SDL_GPUComputePipeline*& p) {
        if (p) { SDL_ReleaseGPUComputePipeline(dev, p); p = nullptr; }
    };
    relPipe(pipeGenesis_);
    relPipe(pipeBrush_);
    relPipe(pipeTectonics_);
    relPipe(pipePlateHeal_);
    relPipe(pipeIsostasy_);
    relPipe(pipeProvinceRift_);
    relPipe(pipeWeather_);
    relPipe(pipeOcean_);
    relPipe(pipeErosion_);
    relPipe(pipeHydro_);
    relPipe(pipeBioHazard_);
    relPipe(pipeBiome_);
    relPipe(pipeVitals_);
    relPipe(pipeSlice_);

    gpu_ = nullptr;
}

bool Simulation::createPipelines() {
    pipeGenesis_ = gpu_->createComputePipeline({
        "genesis.comp", 1, 0, 1, 8, 0, 1, 16, 16, 1
    });
    pipeBrush_ = gpu_->createComputePipeline({
        "brush.comp", 0, 8, 0, 8, 0, 1, 16, 16, 1
    });
    pipeTectonics_ = gpu_->createComputePipeline({
        "tectonics.comp", 0, 3, 1, 3, 0, 1, 16, 16, 1
    });
    pipePlateHeal_ = gpu_->createComputePipeline({
        "plate_heal.comp", 0, 3, 0, 3, 0, 1, 16, 16, 1
    });
    pipeIsostasy_ = gpu_->createComputePipeline({
        "isostasy_volcanism.comp", 0, 3, 0, 2, 0, 1, 16, 16, 1
    });
    pipeProvinceRift_ = gpu_->createComputePipeline({
        "province_rift.comp", 1, 5, 0, 4, 0, 1, 16, 16, 1
    });
    pipeWeather_ = gpu_->createComputePipeline({
        "weather_climate.comp", 3, 7, 0, 3, 0, 1, 16, 16, 1
    });
    pipeOcean_ = gpu_->createComputePipeline({
        "ocean_currents.comp", 0, 4, 0, 1, 0, 1, 16, 16, 1
    });
    pipeErosion_ = gpu_->createComputePipeline({
        "erosion_hydro.comp", 0, 2, 0, 2, 0, 1, 16, 16, 1
    });
    pipeHydro_ = gpu_->createComputePipeline({
        "hydro_river.comp", 0, 6, 0, 1, 0, 1, 16, 16, 1
    });
    pipeBioHazard_ = gpu_->createComputePipeline({
        "bio_hazard.comp", 1, 6, 0, 2, 0, 1, 16, 16, 1
    });
    pipeBiome_ = gpu_->createComputePipeline({
        "biome_relief.comp", 0, 3, 0, 1, 0, 1, 16, 16, 1
    });
    pipeVitals_ = gpu_->createComputePipeline({
        "vitals_reduce.comp", 0, 6, 0, 0, 1, 1, 16, 16, 1
    });
    pipeSlice_ = gpu_->createComputePipeline({
        "slice_sample.comp", 0, 5, 0, 0, 1, 1, 64, 1, 1
    });

    return pipeGenesis_ && pipeBrush_ && pipeTectonics_ && pipePlateHeal_ && pipeIsostasy_ &&
           pipeProvinceRift_ && pipeWeather_ && pipeOcean_ && pipeErosion_ && pipeHydro_ &&
           pipeBioHazard_ && pipeBiome_ && pipeVitals_ && pipeSlice_;
}

bool Simulation::createResources() {
    SDL_GPUTextureUsageFlags ppUsage =
        SDL_GPU_TEXTUREUSAGE_SAMPLER |
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ |
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;

    auto mkPP = [&](PingPongTex& pp, SDL_GPUTextureFormat fmt) -> bool {
        pp.a = gpu_->createTexture2D(gridW_, gridH_, fmt, ppUsage);
        pp.b = gpu_->createTexture2D(gridW_, gridH_, fmt, ppUsage);
        pp.curIsA = true;
        return pp.a && pp.b;
    };

    if (!mkPP(crust_,    SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT)) return false;
    if (!mkPP(tectonic_, SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT)) return false;
    if (!mkPP(mantle_,   SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT)) return false;
    if (!mkPP(atmo_,     SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT)) return false;
    if (!mkPP(climate_,  SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT)) return false;
    if (!mkPP(cloud_,    SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT))       return false;
    if (!mkPP(flora_,    SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT)) return false;
    if (!mkPP(hazard_,   SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT)) return false;
    if (!mkPP(hydro_,    SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT)) return false;
    if (!mkPP(province_, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT)) return false;
    if (!mkPP(ocean_,    SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT)) return false;

    plateScratch_ = gpu_->createTexture2D(gridW_, gridH_, SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, ppUsage);
    normalBiome_ = gpu_->createTexture2D(gridW_, gridH_, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, ppUsage);
    if (!plateScratch_ || !normalBiome_) return false;

    plateBuffer_ = gpu_->createBuffer(
        kMaxPlates * sizeof(GpuPlate),
        SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ
    );
    sliceBuffer_ = gpu_->createBuffer(
        kSliceSamples * sizeof(GpuSliceColumn),
        SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ
    );
    vitalsBuffer_ = gpu_->createBuffer(
        48,
        SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE
    );
    cursorTB_ = gpu_->createTransferBuffer(352, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
    vitalsTB_ = gpu_->createTransferBuffer(48, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
    blueprintTex_ = gpu_->createTexture2D(
        kBlueprintW, kBlueprintH * 3,
        SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        SDL_GPU_TEXTUREUSAGE_SAMPLER
    );
    blueprintSampler_ = gpu_->createNearestWrapSampler();

    return plateBuffer_ && sliceBuffer_ && vitalsBuffer_ &&
           cursorTB_ && vitalsTB_ && blueprintTex_ && blueprintSampler_;
}

void Simulation::releaseResources() {
    SDL_GPUDevice* dev = gpu_->device();
    auto relTex = [dev](SDL_GPUTexture*& t) {
        if (t) { SDL_ReleaseGPUTexture(dev, t); t = nullptr; }
    };
    auto relPP = [&](PingPongTex& pp) {
        relTex(pp.a);
        relTex(pp.b);
    };

    relPP(crust_);
    relPP(tectonic_);
    relPP(mantle_);
    relPP(atmo_);
    relPP(climate_);
    relPP(cloud_);
    relPP(flora_);
    relPP(hazard_);
    relPP(hydro_);
    relPP(province_);
    relPP(ocean_);
    relTex(plateScratch_);
    relTex(normalBiome_);

    if (blueprintTex_)     { SDL_ReleaseGPUTexture(dev, blueprintTex_); blueprintTex_ = nullptr; }
    if (blueprintSampler_) { SDL_ReleaseGPUSampler(dev, blueprintSampler_); blueprintSampler_ = nullptr; }
    if (plateBuffer_)      { SDL_ReleaseGPUBuffer(dev, plateBuffer_); plateBuffer_ = nullptr; }
    if (sliceBuffer_)      { SDL_ReleaseGPUBuffer(dev, sliceBuffer_); sliceBuffer_ = nullptr; }
    if (vitalsBuffer_)     { SDL_ReleaseGPUBuffer(dev, vitalsBuffer_); vitalsBuffer_ = nullptr; }
}

void Simulation::generatePlatesCpu(uint32_t seed) {
    std::mt19937 rng(seed ^ 0xA5A53C3Cu);
    std::uniform_real_distribution<float> dist01(0.0f, 1.0f);
    std::uniform_int_distribution<uint32_t> distCount(12, 16);

    numPlates_ = distCount(rng);
    plates_.assign(kMaxPlates, GpuPlate{});

    // Stratified placement to avoid degenerate tiny plates
    for (uint32_t i = 0; i < numPlates_; ++i) {
        GpuPlate& p = plates_[i];
        float u = (float(i) + 0.15f + 0.7f * dist01(rng)) / float(numPlates_);
        u = std::fmod(u + 0.13f * dist01(rng), 1.0f);
        float v = 0.10f + 0.80f * dist01(rng);

        bool continental = (dist01(rng) < 0.44f);
        float ang = dist01(rng) * 6.2831853f;
        float spd = 0.010f + 0.018f * dist01(rng);
        p.seedU = u;
        p.seedV = v;
        p.velU = std::cos(ang) * spd;
        p.velV = std::sin(ang) * spd;
        p.density = continental ? (2.68f + 0.12f * dist01(rng)) : (3.12f + 0.18f * dist01(rng));
        p.continentalBias = continental ? (0.58f + 0.34f * dist01(rng)) : (0.12f + 0.25f * dist01(rng));
        p.mantleDrag = 0.85f + 0.30f * dist01(rng);
        p.avgStress = 0.0f;
        p.isContinental = continental ? 1.0f : 0.0f;

        float hue = std::fmod(float(i) * 0.6180339f + dist01(rng) * 0.06f, 1.0f);
        float sat = continental ? 0.46f : 0.52f;
        float val = continental ? 0.72f : 0.52f;
        hsvToRgb(hue, sat, val, p.colorR, p.colorG, p.colorB);
    }

    gpu_->uploadBuffer(plateBuffer_, plates_.data(), uint32_t(kMaxPlates * sizeof(GpuPlate)));
}

void Simulation::setWorldBlueprint(const WorldBlueprint* blueprint) {
    blueprint_ = blueprint;
}

void Simulation::seedProvinceAndOcean(const SimUniforms& uniforms, bool seedProvince, bool seedOcean) {
    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);

    if (seedProvince) {
        SimUniforms pu = uniforms;
        pu.dtGeo = -1.0f;
        pu.dtWeather = 0.0f;
        auto runProv = [&](bool srcIsA) {
            SDL_GPUStorageTextureReadWriteBinding rw[4]{};
            rw[0].texture = srcIsA ? crust_.b : crust_.a;
            rw[1].texture = srcIsA ? tectonic_.b : tectonic_.a;
            rw[2].texture = srcIsA ? mantle_.b : mantle_.a;
            rw[3].texture = srcIsA ? province_.b : province_.a;
            SDL_GPUTexture* ro[5]{
                srcIsA ? crust_.a : crust_.b,
                srcIsA ? tectonic_.a : tectonic_.b,
                srcIsA ? mantle_.a : mantle_.b,
                srcIsA ? climate_.a : climate_.b,
                srcIsA ? province_.a : province_.b
            };
            SDL_GPUTextureSamplerBinding bpBind{ blueprintTex_, blueprintSampler_ };
            SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 4, nullptr, 0);
            SDL_BindGPUComputePipeline(pass, pipeProvinceRift_);
            SDL_BindGPUComputeSamplers(pass, 0, &bpBind, 1);
            SDL_BindGPUComputeStorageTextures(pass, 0, ro, 5);
            SDL_PushGPUComputeUniformData(cmd, 0, &pu, sizeof(pu));
            SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
            SDL_EndGPUComputePass(pass);
        };
        runProv(true);
        runProv(false);
        province_.curIsA = true;
    }

    if (seedOcean) {
        SimUniforms ou = uniforms;
        ou.dtGeo = 0.0f;
        ou.dtWeather = 0.0f;
        auto runOcean = [&](bool writeToA) {
            SDL_GPUStorageTextureReadWriteBinding rw[1]{};
            rw[0].texture = writeToA ? ocean_.a : ocean_.b;
            SDL_GPUTexture* ro[4]{
                crust_.curr(), atmo_.curr(), normalBiome_,
                writeToA ? ocean_.b : ocean_.a
            };
            SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 1, nullptr, 0);
            SDL_BindGPUComputePipeline(pass, pipeOcean_);
            SDL_BindGPUComputeStorageTextures(pass, 0, ro, 4);
            SDL_PushGPUComputeUniformData(cmd, 0, &ou, sizeof(ou));
            SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
            SDL_EndGPUComputePass(pass);
        };
        runOcean(true);
        runOcean(false);
        ocean_.curIsA = true;
    }

    SDL_SubmitGPUCommandBuffer(cmd);
}

void Simulation::regenerate(uint32_t seed, const ClimateParams& climate) {
    worldSeed_ = seed;
    splitAccumMa_ = 0.0f;
    splitCount_ = 0;
    platePhase_.assign(kMaxPlates, 0.0f);
    lastSeaLevelOffset_ = climate.seaLevelOffset;
    bool useBp = (blueprint_ && blueprint_->active && blueprint_->numPlates() > 0);
    if (useBp) {
        numPlates_ = std::clamp(blueprint_->numPlates(), 1u, kMaxPlates);
        plates_.assign(kMaxPlates, GpuPlate{});
        const auto& srcPlates = blueprint_->plates();
        for (uint32_t i = 0; i < numPlates_; ++i) {
            plates_[i] = srcPlates[i];
        }
        gpu_->uploadBuffer(plateBuffer_, plates_.data(), uint32_t(kMaxPlates * sizeof(GpuPlate)));
        std::vector<uint8_t> rgba;
        blueprint_->packRgba8Stacked(rgba);
        gpu_->uploadTexture2D(blueprintTex_, kBlueprintW, kBlueprintH * 3, 4, rgba.data());
    } else {
        generatePlatesCpu(seed);
    }

    SimUniforms u{};
    u.gridW = gridW_;
    u.gridH = gridH_;
    u.numPlates = numPlates_;
    u.seed = seed;
    u.axialTiltRad = climate.axialTiltDeg * 3.14159265f / 180.0f;
    u.solarLuminosity = climate.solarLuminosity;
    u.greenhouseCO2 = climate.greenhouseCO2;
    u.seaLevelOffset = climate.seaLevelOffset;
    u.erosionRate = climate.erosionRate;
    u.tectonicScale = climate.tectonicScale;
    u.autoDisasters = useBp ? 1.0f : 0.0f;

    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);

    // Run genesis into both A and B slots so initial prev == curr (no fade-in artifacts)
    auto runGenesisInto = [&](bool writeToA) {
        SDL_GPUStorageTextureReadWriteBinding rw[8]{};
        rw[0].texture = writeToA ? crust_.a : crust_.b;
        rw[1].texture = writeToA ? tectonic_.a : tectonic_.b;
        rw[2].texture = writeToA ? mantle_.a : mantle_.b;
        rw[3].texture = writeToA ? atmo_.a : atmo_.b;
        rw[4].texture = writeToA ? climate_.a : climate_.b;
        rw[5].texture = writeToA ? cloud_.a : cloud_.b;
        rw[6].texture = writeToA ? flora_.a : flora_.b;
        rw[7].texture = writeToA ? hazard_.a : hazard_.b;

        SDL_GPUTextureSamplerBinding bpBind{ blueprintTex_, blueprintSampler_ };
        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 8, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipeGenesis_);
        SDL_BindGPUComputeSamplers(pass, 0, &bpBind, 1);
        SDL_BindGPUComputeStorageBuffers(pass, 0, &plateBuffer_, 1);
        SDL_PushGPUComputeUniformData(cmd, 0, &u, sizeof(u));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
    };

    runGenesisInto(true);
    runGenesisInto(false);

    SDL_SubmitGPUCommandBuffer(cmd);

    crust_.curIsA = tectonic_.curIsA = mantle_.curIsA = true;
    atmo_.curIsA = climate_.curIsA = cloud_.curIsA = true;
    flora_.curIsA = hazard_.curIsA = hydro_.curIsA = true;
    province_.curIsA = ocean_.curIsA = true;

    // Seed normalBiome cache & hydro / province / ocean cleanly
    refreshVisualCache(u);
    {
        SDL_GPUCommandBuffer* hydroCmd = SDL_AcquireGPUCommandBuffer(dev);
        auto runHydroSeed = [&](bool writeToA) {
            SimUniforms seedU = u;
            seedU.dtWeather = 0.0f;
            SDL_GPUStorageTextureReadWriteBinding rw[1]{};
            rw[0].texture = writeToA ? hydro_.a : hydro_.b;
            SDL_GPUTexture* ro[6]{
                writeToA ? crust_.a : crust_.b,
                writeToA ? atmo_.a : atmo_.b,
                writeToA ? climate_.a : climate_.b,
                writeToA ? hazard_.a : hazard_.b,
                writeToA ? hydro_.b : hydro_.a,
                normalBiome_
            };
            SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(hydroCmd, rw, 1, nullptr, 0);
            SDL_BindGPUComputePipeline(pass, pipeHydro_);
            SDL_BindGPUComputeStorageTextures(pass, 0, ro, 6);
            SDL_PushGPUComputeUniformData(hydroCmd, 0, &seedU, sizeof(seedU));
            SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
            SDL_EndGPUComputePass(pass);
        };
        runHydroSeed(true);
        runHydroSeed(false);
        SDL_SubmitGPUCommandBuffer(hydroCmd);
        hydro_.curIsA = true;
    }

    seedProvinceAndOcean(u, true, true);
    refreshVisualCache(u);
    updateSliceSample(u);
}

void Simulation::applyBrushPass(const SimUniforms& uniforms) {
    uint32_t tool = uniforms.brushTool & 0xFFu;
    if (!uniforms.brushActive || tool == 0u) return;

    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);

    if (tool >= 16u && tool <= 18u) {
        SimUniforms bu = uniforms;
        bu.dtGeo = 0.0f;
        SDL_GPUStorageTextureReadWriteBinding rw[4]{};
        rw[0].texture = crust_.prev();
        rw[1].texture = tectonic_.prev();
        rw[2].texture = mantle_.prev();
        rw[3].texture = province_.prev();
        SDL_GPUTexture* ro[5]{
            crust_.curr(), tectonic_.curr(), mantle_.curr(), climate_.curr(), province_.curr()
        };
        SDL_GPUTextureSamplerBinding bpBind{ blueprintTex_, blueprintSampler_ };
        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 4, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipeProvinceRift_);
        SDL_BindGPUComputeSamplers(pass, 0, &bpBind, 1);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 5);
        SDL_PushGPUComputeUniformData(cmd, 0, &bu, sizeof(bu));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        SDL_SubmitGPUCommandBuffer(cmd);

        crust_.swap();
        tectonic_.swap();
        mantle_.swap();
        province_.swap();
        return;
    }

    SDL_GPUStorageTextureReadWriteBinding rw[8]{};
    rw[0].texture = crust_.prev();
    rw[1].texture = tectonic_.prev();
    rw[2].texture = mantle_.prev();
    rw[3].texture = atmo_.prev();
    rw[4].texture = climate_.prev();
    rw[5].texture = cloud_.prev();
    rw[6].texture = flora_.prev();
    rw[7].texture = hazard_.prev();
    SDL_GPUTexture* ro[8]{
        crust_.curr(), tectonic_.curr(), mantle_.curr(), atmo_.curr(),
        climate_.curr(), cloud_.curr(), flora_.curr(), hazard_.curr()
    };

    SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 8, nullptr, 0);
    SDL_BindGPUComputePipeline(pass, pipeBrush_);
    SDL_BindGPUComputeStorageTextures(pass, 0, ro, 8);
    SDL_PushGPUComputeUniformData(cmd, 0, &uniforms, sizeof(uniforms));
    SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
    SDL_EndGPUComputePass(pass);

    SDL_SubmitGPUCommandBuffer(cmd);

    crust_.swap();
    tectonic_.swap();
    mantle_.swap();
    atmo_.swap();
    climate_.swap();
    cloud_.swap();
    flora_.swap();
    hazard_.swap();
}

void Simulation::stepGeoPass(const SimUniforms& uniforms) {
    SimUniforms stepU = uniforms;
    const float dtEff = uniforms.dtGeo * uniforms.tectonicScale;
    bool platesDirty = false;
    if (dtEff > 1e-6f && !plates_.empty()) {
        if (platePhase_.size() < kMaxPlates) platePhase_.assign(kMaxPlates, 0.0f);
        if (numPlates_ < kMaxPlates) {
            splitAccumMa_ += dtEff;
            if (splitAccumMa_ >= 36.0f) {
                splitAccumMa_ = 0.0f;
                uint32_t parentPid = numPlates_;
                for (uint32_t attempt = 0; attempt < numPlates_; ++attempt) {
                    uint32_t cand = (splitCount_ * 5u + attempt) % numPlates_;
                    if (plates_[cand].isContinental > 0.5f) {
                        parentPid = cand;
                        break;
                    }
                }
                if (parentPid < numPlates_) {
                    uint32_t childPid = numPlates_++;
                    uint32_t sh = worldSeed_ ^ ((splitCount_ + 1u) * 0x9E3779B9u) ^ (parentPid * 0x85EBCA6Bu);
                    float ang = float(sh & 0xFFFFu) / 65535.0f * 6.2831853f;
                    float nU = std::cos(ang);
                    float nV = std::sin(ang);
                    const GpuPlate par = plates_[parentPid];
                    GpuPlate& ch = plates_[childPid];
                    ch = par;
                    ch.seedU = std::fmod(par.seedU + nU * 0.065f + 1.0f, 1.0f);
                    ch.seedV = std::clamp(par.seedV + nV * 0.065f, 0.08f, 0.92f);
                    float divSpd = 0.014f;
                    ch.velU = par.velU + nU * divSpd * 0.5f;
                    ch.velV = par.velV + nV * divSpd * 0.5f;
                    plates_[parentPid].velU = par.velU - nU * divSpd * 0.5f;
                    plates_[parentPid].velV = par.velV - nV * divSpd * 0.5f;
                    platePhase_[childPid] = 0.0f;
                    float hue = std::fmod(float(childPid) * 0.6180339f + 0.11f, 1.0f);
                    hsvToRgb(hue, 0.50f, 0.74f, ch.colorR, ch.colorG, ch.colorB);

                    platesDirty = true;
                    stepU.numPlates = numPlates_;
                    stepU.brushU = par.seedU;
                    stepU.brushV = par.seedV;
                    stepU.brushRadius = nU;
                    stepU.brushStrength = nV;
                    stepU.brushTool = parentPid;
                    stepU.brushActive = 0xB17E0001u;
                    float childF = 0.0f;
                    std::memcpy(&childF, &childPid, sizeof(childF));
                    stepU.brushDeltaU = childF;
                    stepU.brushDeltaV = float(sh & 0x0FFFu);
                    ++splitCount_;
                }
            }
        }
        // Per-plate 3D Euler-pole angular drift pulse (packed into unused phys.w / avgStress)
        const float pxArcRad = 3.14159265f / float(std::max(64u, gridH_));
        for (uint32_t i = 0; i < numPlates_; ++i) {
            const GpuPlate& p = plates_[i];
            float lon = (p.seedU - 0.5f) * 6.2831853f;
            float lat = (0.5f - p.seedV) * 3.14159265f;
            float cl = std::cos(lat), sl = std::sin(lat), cn = std::cos(lon), sn = std::sin(lon);
            float psx = cl * sn, psy = sl, psz = cl * cn;
            float vx = cn * (p.velU * 2.0f * cl) + (-sl * sn) * (-p.velV);
            float vy = cl * (-p.velV);
            float vz = (-sn) * (p.velU * 2.0f * cl) + (-sl * cn) * (-p.velV);
            float ox = psy * vz - psz * vy;
            float oy = psz * vx - psx * vz;
            float oz = psx * vy - psy * vx;
            float omLen = std::sqrt(ox * ox + oy * oy + oz * oz);
            platePhase_[i] += (omLen * dtEff * 0.85f) / pxArcRad;
            float newPulse = 0.0f;
            if (platePhase_[i] >= 1.0f) {
                newPulse = 1.0f;
                platePhase_[i] = std::min(1.0f, platePhase_[i] - 1.0f);
            }
            if (plates_[i].avgStress != newPulse) {
                plates_[i].avgStress = newPulse;
                platesDirty = true;
            }
        }
        if (platesDirty) {
            gpu_->uploadBuffer(plateBuffer_, plates_.data(), uint32_t(kMaxPlates * sizeof(GpuPlate)));
        }
    }

    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);

    // Stage 1: Tectonics & Mantle advection -> candidate tectonic in plateScratch_
    {
        SDL_GPUStorageTextureReadWriteBinding rw[3]{};
        rw[0].texture = crust_.prev();
        rw[1].texture = plateScratch_;
        rw[2].texture = mantle_.prev();
        SDL_GPUTexture* ro[3]{ crust_.curr(), tectonic_.curr(), mantle_.curr() };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 3, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipeTectonics_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 3);
        SDL_BindGPUComputeStorageBuffers(pass, 0, &plateBuffer_, 1);
        SDL_PushGPUComputeUniformData(cmd, 0, &stepU, sizeof(stepU));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        crust_.swap();
        mantle_.swap();
    }

    // Stage 1B: 3x3 majority-vote plate-ID heal & young oceanic seam smoothing
    {
        SDL_GPUStorageTextureReadWriteBinding rw[3]{};
        rw[0].texture = tectonic_.prev();
        rw[1].texture = crust_.prev();
        rw[2].texture = mantle_.prev();
        SDL_GPUTexture* ro[3]{ plateScratch_, crust_.curr(), mantle_.curr() };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 3, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipePlateHeal_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 3);
        SDL_PushGPUComputeUniformData(cmd, 0, &stepU, sizeof(stepU));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        tectonic_.swap();
        crust_.swap();
        mantle_.swap();
    }

    // Stage 2: Isostasy & Volcanism (separate pass guarantees Vulkan barrier)
    {
        SDL_GPUStorageTextureReadWriteBinding rw[2]{};
        rw[0].texture = crust_.prev();
        rw[1].texture = tectonic_.prev();
        SDL_GPUTexture* ro[3]{ crust_.curr(), tectonic_.curr(), mantle_.curr() };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 2, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipeIsostasy_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 3);
        SDL_PushGPUComputeUniformData(cmd, 0, &uniforms, sizeof(uniforms));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        crust_.swap();
        tectonic_.swap();
    }

    // Stage 2B: Volcanic Arcs, Continental Rift Zones -> Proto-Ocean Birth, & LIP Traps
    {
        SDL_GPUStorageTextureReadWriteBinding rw[4]{};
        rw[0].texture = crust_.prev();
        rw[1].texture = tectonic_.prev();
        rw[2].texture = mantle_.prev();
        rw[3].texture = province_.prev();
        SDL_GPUTexture* ro[5]{
            crust_.curr(), tectonic_.curr(), mantle_.curr(), climate_.curr(), province_.curr()
        };
        SDL_GPUTextureSamplerBinding bpBind{ blueprintTex_, blueprintSampler_ };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 4, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipeProvinceRift_);
        SDL_BindGPUComputeSamplers(pass, 0, &bpBind, 1);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 5);
        SDL_PushGPUComputeUniformData(cmd, 0, &uniforms, sizeof(uniforms));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        crust_.swap();
        tectonic_.swap();
        mantle_.swap();
        province_.swap();
    }

    // Stage 3: Erosion & Glacial balance
    {
        SDL_GPUStorageTextureReadWriteBinding rw[2]{};
        rw[0].texture = crust_.prev();
        rw[1].texture = climate_.prev();
        SDL_GPUTexture* ro[2]{ crust_.curr(), climate_.curr() };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 2, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipeErosion_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 2);
        SDL_PushGPUComputeUniformData(cmd, 0, &uniforms, sizeof(uniforms));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        crust_.swap();
        climate_.swap();
    }

    SDL_SubmitGPUCommandBuffer(cmd);
}

void Simulation::stepWeatherPass(const SimUniforms& uniforms) {
    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);

    // Stage 1: Atmospheric circulation, pressure, moisture, rain, cloud deck
    {
        SDL_GPUStorageTextureReadWriteBinding rw[3]{};
        rw[0].texture = atmo_.prev();
        rw[1].texture = climate_.prev();
        rw[2].texture = cloud_.prev();
        SDL_GPUTextureSamplerBinding samp[3]{
            { normalBiome_,     blueprintSampler_ },
            { province_.curr(), blueprintSampler_ },
            { ocean_.curr(),    blueprintSampler_ }
        };
        SDL_GPUTexture* ro[7]{
            crust_.curr(), tectonic_.curr(), atmo_.curr(), climate_.curr(),
            cloud_.curr(), flora_.curr(), hazard_.curr()
        };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 3, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipeWeather_);
        SDL_BindGPUComputeSamplers(pass, 0, samp, 3);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 7);
        SDL_PushGPUComputeUniformData(cmd, 0, &uniforms, sizeof(uniforms));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        atmo_.swap();
        climate_.swap();
        cloud_.swap();
    }

    // Stage 2: Fast river & ice update
    {
        SimUniforms hydroU = uniforms;
        hydroU.dtGeo = 0.0f;
        SDL_GPUStorageTextureReadWriteBinding rw[2]{};
        rw[0].texture = crust_.prev();
        rw[1].texture = climate_.prev();
        SDL_GPUTexture* ro[2]{ crust_.curr(), climate_.curr() };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 2, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipeErosion_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 2);
        SDL_PushGPUComputeUniformData(cmd, 0, &hydroU, sizeof(hydroU));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        crust_.swap();
        climate_.swap();
    }

    // Stage 3: Dynamic greenery, ash fallout, burn scar & disaster propagation
    {
        SDL_GPUStorageTextureReadWriteBinding rw[2]{};
        rw[0].texture = flora_.prev();
        rw[1].texture = hazard_.prev();
        SDL_GPUTextureSamplerBinding provSamp{ province_.curr(), blueprintSampler_ };
        SDL_GPUTexture* ro[6]{
            crust_.curr(), tectonic_.curr(), atmo_.curr(), climate_.curr(),
            flora_.curr(), hazard_.curr()
        };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 2, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipeBioHazard_);
        SDL_BindGPUComputeSamplers(pass, 0, &provSamp, 1);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 6);
        SDL_PushGPUComputeUniformData(cmd, 0, &uniforms, sizeof(uniforms));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        flora_.swap();
        hazard_.swap();
    }

    // Stage 4: River accumulation, precipitation rate, soil wetness & snow phase
    {
        SDL_GPUStorageTextureReadWriteBinding rw[1]{};
        rw[0].texture = hydro_.prev();
        SDL_GPUTexture* ro[6]{
            crust_.curr(), atmo_.curr(), climate_.curr(), hazard_.curr(), hydro_.curr(), normalBiome_
        };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 1, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipeHydro_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 6);
        SDL_PushGPUComputeUniformData(cmd, 0, &uniforms, sizeof(uniforms));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        hydro_.swap();
    }

    // Stage 5: Ocean surface gyre currents, SST anomaly & coastal upwelling
    {
        SDL_GPUStorageTextureReadWriteBinding rw[1]{};
        rw[0].texture = ocean_.prev();
        SDL_GPUTexture* ro[4]{
            crust_.curr(), atmo_.curr(), normalBiome_, ocean_.curr()
        };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 1, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipeOcean_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 4);
        SDL_PushGPUComputeUniformData(cmd, 0, &uniforms, sizeof(uniforms));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        ocean_.swap();
    }

    SDL_SubmitGPUCommandBuffer(cmd);
}

void Simulation::refreshVisualCache(const SimUniforms& uniforms) {
    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);

    SDL_GPUStorageTextureReadWriteBinding rw[1]{};
    rw[0].texture = normalBiome_;
    SDL_GPUTexture* ro[3]{ crust_.curr(), climate_.curr(), hydro_.curr() };

    SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 1, nullptr, 0);
    SDL_BindGPUComputePipeline(pass, pipeBiome_);
    SDL_BindGPUComputeStorageTextures(pass, 0, ro, 3);
    SDL_PushGPUComputeUniformData(cmd, 0, &uniforms, sizeof(uniforms));
    SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
    SDL_EndGPUComputePass(pass);

    SDL_SubmitGPUCommandBuffer(cmd);
}

void Simulation::updateSliceSample(const SimUniforms& uniforms) {
    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);

    SDL_GPUStorageBufferReadWriteBinding rwBuf[1]{};
    rwBuf[0].buffer = sliceBuffer_;
    SDL_GPUTexture* ro[5]{
        crust_.curr(), tectonic_.curr(), mantle_.curr(), climate_.curr(), cloud_.curr()
    };

    SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, nullptr, 0, rwBuf, 1);
    SDL_BindGPUComputePipeline(pass, pipeSlice_);
    SDL_BindGPUComputeStorageTextures(pass, 0, ro, 5);
    SDL_PushGPUComputeUniformData(cmd, 0, &uniforms, sizeof(uniforms));
    SDL_DispatchGPUCompute(pass, divUp(kSliceSamples, 64), 1, 1);
    SDL_EndGPUComputePass(pass);

    SDL_SubmitGPUCommandBuffer(cmd);
}

void Simulation::requestCursorTelemetry(float u, float v, float seaLevelOffset) {
    lastSeaLevelOffset_ = seaLevelOffset;
    if (cursorFence_) return; // previous readback still in flight

    uint32_t px = std::min(gridW_ - 1u, uint32_t(std::clamp(u, 0.0f, 0.9999f) * float(gridW_)));
    uint32_t py = std::min(gridH_ - 1u, uint32_t(std::clamp(v, 0.0f, 0.9999f) * float(gridH_)));
    pendingU_ = u;
    pendingV_ = v;
    pendingSeaLevel_ = seaLevelOffset;

    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);

    auto dl1 = [&](SDL_GPUTexture* tex, uint32_t offset) {
        SDL_GPUTextureRegion src{};
        src.texture = tex;
        src.x = px; src.y = py; src.z = 0;
        src.w = 1;  src.h = 1;  src.d = 1;

        SDL_GPUTextureTransferInfo dst{};
        dst.transfer_buffer = cursorTB_;
        dst.offset = offset;
        dst.pixels_per_row = 1;
        dst.rows_per_layer = 1;

        SDL_DownloadFromGPUTexture(copy, &src, &dst);
    };

    // Pack 1x1 pixel readbacks cleanly on 32-byte aligned offsets
    dl1(crust_.curr(),    0);   // 16 bytes (RGBA32F)
    dl1(tectonic_.curr(), 32);  // 16 bytes (RGBA32F)
    dl1(atmo_.curr(),     64);  //  8 bytes (RGBA16F)
    dl1(climate_.curr(),  96);  //  8 bytes (RGBA16F)
    dl1(cloud_.curr(),    128); //  4 bytes (RG16F)
    dl1(normalBiome_,     160); //  8 bytes (RGBA16F)
    dl1(flora_.curr(),    192); //  8 bytes (RGBA16F)
    dl1(hazard_.curr(),   224); //  8 bytes (RGBA16F)
    dl1(hydro_.curr(),    256); //  8 bytes (RGBA16F)
    dl1(province_.curr(), 288); //  8 bytes (RGBA16F)
    dl1(ocean_.curr(),    320); //  8 bytes (RGBA16F)

    SDL_EndGPUCopyPass(copy);
    cursorFence_ = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
}

void Simulation::pollCursorTelemetry() {
    if (!cursorFence_) return;
    SDL_GPUDevice* dev = gpu_->device();
    if (!SDL_QueryGPUFence(dev, cursorFence_)) return;

    SDL_ReleaseGPUFence(dev, cursorFence_);
    cursorFence_ = nullptr;

    void* ptr = SDL_MapGPUTransferBuffer(dev, cursorTB_, false);
    if (!ptr) return;
    const uint8_t* bytes = static_cast<const uint8_t*>(ptr);

    float crust[4]{};
    float tect[4]{};
    std::memcpy(crust, bytes + 0,  16);
    std::memcpy(tect,  bytes + 32, 16);

    const uint16_t* atmoH  = reinterpret_cast<const uint16_t*>(bytes + 64);
    const uint16_t* climH  = reinterpret_cast<const uint16_t*>(bytes + 96);
    const uint16_t* cldH   = reinterpret_cast<const uint16_t*>(bytes + 128);
    const uint16_t* nbH    = reinterpret_cast<const uint16_t*>(bytes + 160);
    const uint16_t* floraH = reinterpret_cast<const uint16_t*>(bytes + 192);
    const uint16_t* hazH   = reinterpret_cast<const uint16_t*>(bytes + 224);
    const uint16_t* hydroH = reinterpret_cast<const uint16_t*>(bytes + 256);
    const uint16_t* provH  = reinterpret_cast<const uint16_t*>(bytes + 288);
    const uint16_t* ocH    = reinterpret_cast<const uint16_t*>(bytes + 320);

    telemetry_.valid = true;
    telemetry_.u = pendingU_;
    telemetry_.v = pendingV_;
    telemetry_.continentalKm = crust[0];
    telemetry_.oceanicKm = crust[1];
    telemetry_.sedimentKm = crust[2];
    telemetry_.elevationKm = crust[3] - pendingSeaLevel_;
    telemetry_.plateId = uint32_t(std::clamp(std::lround(tect[0]), 0l, long(numPlates_ - 1)));
    telemetry_.stress = tect[1];
    telemetry_.magmaFlux = tect[3];
    telemetry_.windSpeed = std::hypot(halfToFloat(atmoH[0]), halfToFloat(atmoH[1]));
    telemetry_.tempC = halfToFloat(climH[0]);
    telemetry_.precip = halfToFloat(climH[1]);
    telemetry_.iceThick = halfToFloat(climH[2]);
    telemetry_.cloud = std::clamp(halfToFloat(cldH[0]) * 0.75f + halfToFloat(cldH[1]) * 0.55f, 0.0f, 1.0f);
    telemetry_.biomeId = uint32_t(std::clamp(std::lround(halfToFloat(nbH[3])), 0l, long(kBiomeCount - 1)));
    telemetry_.flora = std::clamp(halfToFloat(floraH[0]), 0.0f, 1.0f);
    telemetry_.ash = std::clamp(halfToFloat(floraH[2]), 0.0f, 1.0f);
    telemetry_.seismic = std::max(0.0f, halfToFloat(hazH[0]));
    telemetry_.waveHeight = halfToFloat(hazH[1]);
    telemetry_.cyclone = std::max(0.0f, halfToFloat(hazH[2]));
    telemetry_.riverFlow = std::max(0.0f, halfToFloat(hydroH[0]));
    telemetry_.precipRate = std::clamp(halfToFloat(hydroH[1]), 0.0f, 1.0f);
    telemetry_.wetness = std::clamp(halfToFloat(hydroH[2]), 0.0f, 1.0f);
    telemetry_.snowPhase = std::clamp(halfToFloat(hydroH[3]), 0.0f, 1.0f);
    telemetry_.volcanicArc = std::clamp(halfToFloat(provH[0]), 0.0f, 1.0f);
    telemetry_.riftIntensity = std::clamp(halfToFloat(provH[1]), 0.0f, 1.0f);
    telemetry_.lipBasaltKm = std::max(0.0f, halfToFloat(provH[2]));
    telemetry_.oceanCurrSpeed = std::hypot(halfToFloat(ocH[0]), halfToFloat(ocH[1]));
    telemetry_.sstAnomaly = halfToFloat(ocH[2]);
    telemetry_.upwelling = std::clamp(halfToFloat(ocH[3]), 0.0f, 1.0f);

    SDL_UnmapGPUTransferBuffer(dev, cursorTB_);
}

void Simulation::requestPlanetVitals() {
    if (vitalsFence_) return;

    SimUniforms vu{};
    vu.gridW = gridW_;
    vu.gridH = gridH_;
    vu.seaLevelOffset = lastSeaLevelOffset_;

    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);

    SDL_GPUStorageBufferReadWriteBinding rwBuf[1]{};
    rwBuf[0].buffer = vitalsBuffer_;
    SDL_GPUTexture* ro[6]{
        crust_.curr(), tectonic_.curr(), climate_.curr(),
        cloud_.curr(), flora_.curr(), province_.curr()
    };

    SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, nullptr, 0, rwBuf, 1);
    SDL_BindGPUComputePipeline(pass, pipeVitals_);
    SDL_BindGPUComputeStorageTextures(pass, 0, ro, 6);
    SDL_PushGPUComputeUniformData(cmd, 0, &vu, sizeof(vu));
    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    SDL_EndGPUComputePass(pass);

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUBufferRegion src{ vitalsBuffer_, 0, 48 };
    SDL_GPUTransferBufferLocation dst{ vitalsTB_, 0 };
    SDL_DownloadFromGPUBuffer(copy, &src, &dst);
    SDL_EndGPUCopyPass(copy);

    vitalsFence_ = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
}

void Simulation::pollPlanetVitals() {
    if (!vitalsFence_) return;
    SDL_GPUDevice* dev = gpu_->device();
    if (!SDL_QueryGPUFence(dev, vitalsFence_)) return;

    SDL_ReleaseGPUFence(dev, vitalsFence_);
    vitalsFence_ = nullptr;

    void* ptr = SDL_MapGPUTransferBuffer(dev, vitalsTB_, false);
    if (!ptr) return;
    float d[3][4]{};
    std::memcpy(d, ptr, sizeof(d));
    SDL_UnmapGPUTransferBuffer(dev, vitalsTB_);

    if (d[2][2] > 0.5f) {
        vitals_.valid = true;
        vitals_.meanTempC = d[0][0];
        vitals_.globalAlbedo = d[0][1];
        vitals_.landFraction = d[0][2];
        vitals_.seaIceFraction = d[0][3];
        vitals_.landIceFraction = d[1][0];
        vitals_.floraFraction = d[1][1];
        vitals_.volcanicFlux = d[1][2];
        vitals_.lipBasaltFrac = d[1][3];
        vitals_.co2OutgasRate = d[2][0];
        vitals_.silicateWeathering = d[2][1];
    }
}

void Simulation::downloadTextureBytes(SDL_GPUTexture* tex, uint32_t bytesPerPx, std::vector<uint8_t>& outBytes) const {
    uint32_t total = gridW_ * gridH_ * bytesPerPx;
    outBytes.resize(total);
    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUTransferBuffer* tb = gpu_->createTransferBuffer(total, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
    if (!tb) return;

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);

    SDL_GPUTextureRegion src{};
    src.texture = tex;
    src.w = gridW_; src.h = gridH_; src.d = 1;
    SDL_GPUTextureTransferInfo dst{};
    dst.transfer_buffer = tb;
    dst.pixels_per_row = gridW_;
    dst.rows_per_layer = gridH_;

    SDL_DownloadFromGPUTexture(copy, &src, &dst);
    SDL_EndGPUCopyPass(copy);

    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    SDL_WaitForGPUFences(dev, true, &fence, 1);
    SDL_ReleaseGPUFence(dev, fence);

    void* ptr = SDL_MapGPUTransferBuffer(dev, tb, false);
    if (ptr) {
        std::memcpy(outBytes.data(), ptr, total);
        SDL_UnmapGPUTransferBuffer(dev, tb);
    }
    SDL_ReleaseGPUTransferBuffer(dev, tb);
}

void Simulation::uploadTextureBytes(SDL_GPUTexture* tex, uint32_t bytesPerPx, const std::vector<uint8_t>& bytes) const {
    if (bytes.size() != size_t(gridW_) * size_t(gridH_) * size_t(bytesPerPx)) return;
    gpu_->uploadTexture2D(tex, gridW_, gridH_, bytesPerPx, bytes.data());
}

bool Simulation::exportSnapshot(WorldSnapshot& outSnap, uint32_t seed, float timeMa, float seasonPhase,
                                const ClimateParams& climate, const SliceState& slice) const {
    SDL_WaitForGPUIdle(gpu_->device());
    outSnap.gridW = gridW_;
    outSnap.gridH = gridH_;
    outSnap.seed = seed;
    outSnap.numPlates = numPlates_;
    outSnap.timeMa = timeMa;
    outSnap.seasonPhase = seasonPhase;
    outSnap.climate = climate;
    outSnap.slice = slice;
    outSnap.plates = plates_;

    downloadTextureBytes(crust_.curr(),    16, outSnap.crustBytes);
    downloadTextureBytes(tectonic_.curr(), 16, outSnap.tectonicBytes);
    downloadTextureBytes(mantle_.curr(),   8,  outSnap.mantleBytes);
    downloadTextureBytes(atmo_.curr(),     8,  outSnap.atmoBytes);
    downloadTextureBytes(climate_.curr(),  8,  outSnap.climateBytes);
    downloadTextureBytes(cloud_.curr(),    4,  outSnap.cloudBytes);
    downloadTextureBytes(flora_.curr(),    8,  outSnap.floraBytes);
    downloadTextureBytes(hazard_.curr(),   8,  outSnap.hazardBytes);
    downloadTextureBytes(hydro_.curr(),    8,  outSnap.hydroBytes);
    downloadTextureBytes(province_.curr(), 8,  outSnap.provinceBytes);
    downloadTextureBytes(ocean_.curr(),    8,  outSnap.oceanBytes);
    return true;
}

bool Simulation::importSnapshot(const WorldSnapshot& snap, const ClimateParams& climate) {
    if (snap.gridW != gridW_ || snap.gridH != gridH_) {
        std::fprintf(stderr, "[Lithos] Snapshot grid (%ux%u) does not match current grid (%ux%u).\n",
                     snap.gridW, snap.gridH, gridW_, gridH_);
        return false;
    }

    lastSeaLevelOffset_ = climate.seaLevelOffset;
    SDL_WaitForGPUIdle(gpu_->device());
    numPlates_ = snap.numPlates;
    plates_ = snap.plates;
    gpu_->uploadBuffer(plateBuffer_, plates_.data(), uint32_t(kMaxPlates * sizeof(GpuPlate)));

    auto uploadBoth = [&](PingPongTex& pp, uint32_t bpp, const std::vector<uint8_t>& data) {
        uploadTextureBytes(pp.a, bpp, data);
        uploadTextureBytes(pp.b, bpp, data);
        pp.curIsA = true;
    };
    uploadBoth(crust_,    16, snap.crustBytes);
    uploadBoth(tectonic_, 16, snap.tectonicBytes);
    uploadBoth(mantle_,   8,  snap.mantleBytes);
    uploadBoth(atmo_,     8,  snap.atmoBytes);
    uploadBoth(climate_,  8,  snap.climateBytes);
    uploadBoth(cloud_,    4,  snap.cloudBytes);
    const size_t expectedFlora = size_t(gridW_) * size_t(gridH_) * 8u;
    std::vector<uint8_t> zeros;
    if (snap.floraBytes.size() == expectedFlora) {
        uploadBoth(flora_, 8, snap.floraBytes);
    } else {
        zeros.assign(expectedFlora, 0);
        uploadBoth(flora_, 8, zeros);
    }
    if (snap.hazardBytes.size() == expectedFlora) {
        uploadBoth(hazard_, 8, snap.hazardBytes);
    } else {
        if (zeros.size() != expectedFlora) zeros.assign(expectedFlora, 0);
        uploadBoth(hazard_, 8, zeros);
    }

    SimUniforms u{};
    u.gridW = gridW_;
    u.gridH = gridH_;
    u.numPlates = numPlates_;
    u.seed = snap.seed;
    u.seaLevelOffset = climate.seaLevelOffset;
    u.sliceStartU = snap.slice.startU;
    u.sliceStartV = snap.slice.startV;
    u.sliceEndU = snap.slice.endU;
    u.sliceEndV = snap.slice.endV;

    refreshVisualCache(u);

    if (snap.hydroBytes.size() == expectedFlora) {
        uploadBoth(hydro_, 8, snap.hydroBytes);
    } else {
        // Legacy v1/v2 snapshot: seed hydrology cleanly from climate & crust
        SDL_GPUDevice* dev = gpu_->device();
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
        auto runHydroSeed = [&](bool writeToA) {
            SimUniforms seedU = u;
            seedU.dtWeather = 0.0f;
            SDL_GPUStorageTextureReadWriteBinding rw[1]{};
            rw[0].texture = writeToA ? hydro_.a : hydro_.b;
            SDL_GPUTexture* ro[6]{
                crust_.curr(), atmo_.curr(), climate_.curr(), hazard_.curr(),
                writeToA ? hydro_.b : hydro_.a, normalBiome_
            };
            SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 1, nullptr, 0);
            SDL_BindGPUComputePipeline(pass, pipeHydro_);
            SDL_BindGPUComputeStorageTextures(pass, 0, ro, 6);
            SDL_PushGPUComputeUniformData(cmd, 0, &seedU, sizeof(seedU));
            SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
            SDL_EndGPUComputePass(pass);
        };
        runHydroSeed(true);
        runHydroSeed(false);
        SDL_SubmitGPUCommandBuffer(cmd);
        hydro_.curIsA = true;
    }

    const bool hasProv = (snap.provinceBytes.size() == expectedFlora);
    const bool hasOc   = (snap.oceanBytes.size() == expectedFlora);
    if (hasProv) uploadBoth(province_, 8, snap.provinceBytes);
    if (hasOc)   uploadBoth(ocean_, 8, snap.oceanBytes);
    if (!hasProv || !hasOc) {
        seedProvinceAndOcean(u, !hasProv, !hasOc);
    }

    refreshVisualCache(u);
    updateSliceSample(u);
    return true;
}

} // namespace lithos
