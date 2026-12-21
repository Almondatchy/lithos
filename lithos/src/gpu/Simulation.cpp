#include "gpu/Simulation.hpp"
#include "core/TectonicSolver.hpp"
#include "core/WorldBlueprint.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

namespace lithos {

namespace {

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

SimUniforms stampFullWeather(SimUniforms u, bool fullWeather) {
    float base = (std::fmod(std::max(0.0f, u.isGlobe), 2.0f) >= 0.5f) ? 1.0f : 0.0f;
    u.isGlobe = base + (fullWeather ? 2.0f : 0.0f);
    return u;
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

    tectonicWorker_.start();

    ClimateParams defaultClimate{};
    regenerate(seed, defaultClimate);
    return true;
}

void Simulation::setFullWeatherEnabled(bool enabled) {
    if (fullWeatherEnabled_ == enabled) return;
    fullWeatherEnabled_ = enabled;
    ensureCloudResources();
}

void Simulation::ensureCloudResources() {
    if (!gpu_ || !gpu_->device() || !tex_.crust) return;
    if (tex_.cloudAllocatedFull == fullWeatherEnabled_) return;

    SDL_GPUDevice* dev = gpu_->device();
    SDL_WaitForGPUIdle(dev);

    const uint32_t cw = fullWeatherEnabled_ ? gridW_ : 1u;
    const uint32_t ch = fullWeatherEnabled_ ? gridH_ : 1u;
    SDL_GPUTextureUsageFlags ppUsage =
        SDL_GPU_TEXTUREUSAGE_SAMPLER |
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ |
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;

    SDL_GPUTexture* newCloud = gpu_->createTexture2D(cw, ch, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, ppUsage);
    SDL_GPUTexture* newScratch8 = gpu_->createTexture2D(cw, ch, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, ppUsage);
    if (!newCloud || !newScratch8) {
        if (newCloud) SDL_ReleaseGPUTexture(dev, newCloud);
        if (newScratch8) SDL_ReleaseGPUTexture(dev, newScratch8);
        return;
    }

    if (tex_.cloud) SDL_ReleaseGPUTexture(dev, tex_.cloud);
    if (tex_.scratch8) SDL_ReleaseGPUTexture(dev, tex_.scratch8);
    tex_.cloud = newCloud;
    tex_.scratch8 = newScratch8;
    tex_.cloudAllocatedFull = fullWeatherEnabled_;

    static const uint8_t kZero4[4]{ 0, 0, 0, 0 };
    if (!fullWeatherEnabled_) {
        gpu_->uploadTexture2D(tex_.cloud, 1, 1, 4, kZero4);
    }
}

bool Simulation::resize(uint32_t gridW, uint32_t gridH, uint32_t seed, const ClimateParams& climate) {
    if (!gpu_ || !gpu_->device()) return false;
    SDL_GPUDevice* dev = gpu_->device();
    SDL_WaitForGPUIdle(dev);
    tectonicWorker_.invalidate();

    if (cursorFence_) {
        SDL_ReleaseGPUFence(dev, cursorFence_);
        cursorFence_ = nullptr;
    }
    if (vitalsFence_) {
        SDL_ReleaseGPUFence(dev, vitalsFence_);
        vitalsFence_ = nullptr;
    }
    telemetry_.valid = false;
    vitals_.valid = false;

    const uint32_t prevW = gridW_;
    const uint32_t prevH = gridH_;
    const uint64_t prevPx = uint64_t(prevW) * uint64_t(prevH);

    // Safe OOM rollback:
    // - At <= 2K, pre-allocate the new pool BEFORE freeing the old pool so allocation failure leaves live data intact.
    // - Above 2K (e.g. 4K -> 8K), release the old pool first to stay inside VRAM budget, then restore prevW x prevH on OOM.
    if (prevPx <= 2048ull * 1024ull && tex_.crust != nullptr) {
        SimTexPool nextPool{};
        if (!createTexPool(gridW, gridH, fullWeatherEnabled_, nextPool)) {
            releaseTexPool(nextPool);
            std::fprintf(stderr, "[Lithos] GPU resize to %ux%u failed (keeping %ux%u).\n",
                         gridW, gridH, prevW, prevH);
            return false;
        }
        releaseTexPool(tex_);
        tex_ = nextPool;
        gridW_ = gridW;
        gridH_ = gridH;
        regenerate(seed, climate);
        return true;
    }

    releaseTexPool(tex_);
    if (!createTexPool(gridW, gridH, fullWeatherEnabled_, tex_)) {
        releaseTexPool(tex_);
        std::fprintf(stderr, "[Lithos] GPU resize to %ux%u failed; restoring %ux%u.\n",
                     gridW, gridH, prevW, prevH);
        if (createTexPool(prevW, prevH, fullWeatherEnabled_, tex_)) {
            gridW_ = prevW;
            gridH_ = prevH;
            regenerate(seed, climate);
        }
        return false;
    }

    gridW_ = gridW;
    gridH_ = gridH;
    regenerate(seed, climate);
    return true;
}

void Simulation::shutdown() {
    tectonicWorker_.shutdown();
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
        "brush.comp", 0, 0, 0, 8, 0, 1, 16, 16, 1
    });
    pipeTectonics_ = gpu_->createComputePipeline({
        "tectonics.comp", 0, 3, 1, 3, 0, 1, 16, 16, 1
    });
    pipePlateHeal_ = gpu_->createComputePipeline({
        "plate_heal.comp", 0, 3, 0, 3, 0, 1, 16, 16, 1
    });
    pipeIsostasy_ = gpu_->createComputePipeline({
        "isostasy_volcanism.comp", 0, 2, 0, 2, 0, 1, 16, 16, 1
    });
    pipeProvinceRift_ = gpu_->createComputePipeline({
        "province_rift.comp", 1, 1, 0, 4, 0, 1, 16, 16, 1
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

bool Simulation::createTexPool(uint32_t w, uint32_t h, bool fullWeather, SimTexPool& p) const {
    SDL_GPUTextureUsageFlags ppUsage =
        SDL_GPU_TEXTUREUSAGE_SAMPLER |
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ |
        SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;

    auto mkTex = [&](uint32_t tw, uint32_t th, SDL_GPUTextureFormat fmt) -> SDL_GPUTexture* {
        return gpu_->createTexture2D(tw, th, fmt, ppUsage);
    };

    const uint32_t cw = fullWeather ? w : 1u;
    const uint32_t ch = fullWeather ? h : 1u;

    p.crust       = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT);
    p.tectonic    = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    p.mantle      = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    p.atmo        = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    p.climate     = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    p.cloud       = mkTex(cw, ch, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    p.flora       = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    p.hazard      = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    p.hydro       = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    p.province    = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    p.ocean       = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    p.normalBiome = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);

    p.scratch32   = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT);
    p.scratch16A  = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    p.scratch16B  = mkTex(w,  h,  SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    p.scratch8    = mkTex(cw, ch, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    p.cloudAllocatedFull = fullWeather;

    bool ok = p.crust && p.tectonic && p.mantle && p.atmo && p.climate && p.cloud &&
              p.flora && p.hazard && p.hydro && p.province && p.ocean && p.normalBiome &&
              p.scratch32 && p.scratch16A && p.scratch16B && p.scratch8;
    if (ok && !fullWeather) {
        static const uint8_t kZero4[4]{ 0, 0, 0, 0 };
        gpu_->uploadTexture2D(p.cloud, 1, 1, 4, kZero4);
    }
    return ok;
}

void Simulation::releaseTexPool(SimTexPool& p) const {
    if (!gpu_ || !gpu_->device()) return;
    SDL_GPUDevice* dev = gpu_->device();
    auto rel = [dev](SDL_GPUTexture*& t) {
        if (t) { SDL_ReleaseGPUTexture(dev, t); t = nullptr; }
    };
    rel(p.crust);
    rel(p.tectonic);
    rel(p.mantle);
    rel(p.atmo);
    rel(p.climate);
    rel(p.cloud);
    rel(p.flora);
    rel(p.hazard);
    rel(p.hydro);
    rel(p.province);
    rel(p.ocean);
    rel(p.normalBiome);
    rel(p.scratch32);
    rel(p.scratch16A);
    rel(p.scratch16B);
    rel(p.scratch8);
    p.cloudAllocatedFull = false;
}

bool Simulation::createResources() {
    if (!createTexPool(gridW_, gridH_, fullWeatherEnabled_, tex_)) return false;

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
    releaseTexPool(tex_);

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
    if (!cmd) return;

    if (seedProvince) {
        SimUniforms pu = stampFullWeather(uniforms, fullWeatherEnabled_);
        pu.dtGeo = -1.0f;
        pu.dtWeather = 0.0f;
        pu.autoDisasters = (blueprint_ && blueprint_->active && blueprint_->hasProvinceDetail()) ? 1.0f : 0.0f;
        SDL_GPUStorageTextureReadWriteBinding rw[4]{};
        rw[0].texture = tex_.crust;
        rw[1].texture = tex_.tectonic;
        rw[2].texture = tex_.mantle;
        rw[3].texture = tex_.province;
        SDL_GPUTexture* ro[1]{ tex_.climate };
        SDL_GPUTextureSamplerBinding bpBind{ blueprintTex_, blueprintSampler_ };
        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 4, nullptr, 0);
        if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
        SDL_BindGPUComputePipeline(pass, pipeProvinceRift_);
        SDL_BindGPUComputeSamplers(pass, 0, &bpBind, 1);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 1);
        SDL_PushGPUComputeUniformData(cmd, 0, &pu, sizeof(pu));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
    }

    if (seedOcean) {
        SimUniforms ou = stampFullWeather(uniforms, fullWeatherEnabled_);
        ou.dtGeo = 0.0f;
        ou.dtWeather = 0.0f;
        SDL_GPUStorageTextureReadWriteBinding rw[1]{};
        rw[0].texture = tex_.scratch16A;
        SDL_GPUTexture* ro[4]{ tex_.crust, tex_.atmo, tex_.normalBiome, tex_.ocean };
        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 1, nullptr, 0);
        if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
        SDL_BindGPUComputePipeline(pass, pipeOcean_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 4);
        SDL_PushGPUComputeUniformData(cmd, 0, &ou, sizeof(ou));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        std::swap(tex_.ocean, tex_.scratch16A);
    }

    SDL_SubmitGPUCommandBuffer(cmd);
}

void Simulation::regenerate(uint32_t seed, const ClimateParams& climate) {
    tectonicWorker_.invalidate();
    ensureCloudResources();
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
    u.isGlobe = fullWeatherEnabled_ ? 2.0f : 0.0f;

    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
    if (!cmd) return;

    SDL_GPUStorageTextureReadWriteBinding rw[8]{};
    rw[0].texture = tex_.crust;
    rw[1].texture = tex_.tectonic;
    rw[2].texture = tex_.mantle;
    rw[3].texture = tex_.atmo;
    rw[4].texture = tex_.climate;
    rw[5].texture = tex_.cloud;
    rw[6].texture = tex_.flora;
    rw[7].texture = tex_.hazard;

    SDL_GPUTextureSamplerBinding bpBind{ blueprintTex_, blueprintSampler_ };
    SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 8, nullptr, 0);
    if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
    SDL_BindGPUComputePipeline(pass, pipeGenesis_);
    SDL_BindGPUComputeSamplers(pass, 0, &bpBind, 1);
    SDL_BindGPUComputeStorageBuffers(pass, 0, &plateBuffer_, 1);
    SDL_PushGPUComputeUniformData(cmd, 0, &u, sizeof(u));
    SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
    SDL_EndGPUComputePass(pass);

    SDL_SubmitGPUCommandBuffer(cmd);

    refreshVisualCache(u);
    {
        SDL_GPUCommandBuffer* hydroCmd = SDL_AcquireGPUCommandBuffer(dev);
        if (!hydroCmd) return;
        SimUniforms seedU = u;
        seedU.dtWeather = 0.0f;
        SDL_GPUStorageTextureReadWriteBinding hrw[1]{};
        hrw[0].texture = tex_.scratch16A;
        SDL_GPUTexture* hro[6]{
            tex_.crust, tex_.atmo, tex_.climate, tex_.hazard, tex_.hydro, tex_.normalBiome
        };
        SDL_GPUComputePass* hpass = SDL_BeginGPUComputePass(hydroCmd, hrw, 1, nullptr, 0);
        if (!hpass) { SDL_SubmitGPUCommandBuffer(hydroCmd); return; }
        SDL_BindGPUComputePipeline(hpass, pipeHydro_);
        SDL_BindGPUComputeStorageTextures(hpass, 0, hro, 6);
        SDL_PushGPUComputeUniformData(hydroCmd, 0, &seedU, sizeof(seedU));
        SDL_DispatchGPUCompute(hpass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(hpass);
        SDL_SubmitGPUCommandBuffer(hydroCmd);
        std::swap(tex_.hydro, tex_.scratch16A);
    }

    seedProvinceAndOcean(u, true, true);
    refreshVisualCache(u);
    updateSliceSample(u);
}

void Simulation::applyBrushPass(const SimUniforms& uniforms) {
    uint32_t tool = uniforms.brushTool & 0xFFu;
    if (!uniforms.brushActive || tool == 0u) return;

    SimUniforms bu = stampFullWeather(uniforms, fullWeatherEnabled_);
    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
    if (!cmd) return;

    if (tool >= 16u && tool <= 18u) {
        bu.dtGeo = 0.0f;
        SDL_GPUStorageTextureReadWriteBinding rw[4]{};
        rw[0].texture = tex_.crust;
        rw[1].texture = tex_.tectonic;
        rw[2].texture = tex_.mantle;
        rw[3].texture = tex_.province;
        SDL_GPUTexture* ro[1]{ tex_.climate };
        SDL_GPUTextureSamplerBinding bpBind{ blueprintTex_, blueprintSampler_ };
        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 4, nullptr, 0);
        if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
        SDL_BindGPUComputePipeline(pass, pipeProvinceRift_);
        SDL_BindGPUComputeSamplers(pass, 0, &bpBind, 1);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 1);
        SDL_PushGPUComputeUniformData(cmd, 0, &bu, sizeof(bu));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        SDL_SubmitGPUCommandBuffer(cmd);
        return;
    }

    SDL_GPUStorageTextureReadWriteBinding rw[8]{};
    rw[0].texture = tex_.crust;
    rw[1].texture = tex_.tectonic;
    rw[2].texture = tex_.mantle;
    rw[3].texture = tex_.atmo;
    rw[4].texture = tex_.climate;
    rw[5].texture = tex_.cloud;
    rw[6].texture = tex_.flora;
    rw[7].texture = tex_.hazard;

    SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 8, nullptr, 0);
    if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
    SDL_BindGPUComputePipeline(pass, pipeBrush_);
    SDL_PushGPUComputeUniformData(cmd, 0, &bu, sizeof(bu));
    SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
    SDL_EndGPUComputePass(pass);

    SDL_SubmitGPUCommandBuffer(cmd);
}

void Simulation::stepGeoPass(const SimUniforms& uniforms) {
    SimUniforms gu = stampFullWeather(uniforms, fullWeatherEnabled_);
    TectonicStepPlan plan = tectonicWorker_.acquirePlan(
        plates_, numPlates_, gridH_, gu.dtGeo, gu.tectonicScale,
        splitAccumMa_, splitCount_, worldSeed_);
    if (plan.platesDirty && !plates_.empty()) {
        gpu_->uploadBuffer(plateBuffer_, plates_.data(), uint32_t(kMaxPlates * sizeof(GpuPlate)));
    }

    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
    if (!cmd) return;

    // Stage 1 + 1B: CFL-substepped continuous RK2 Tectonics + 3x3 Plate-ID Heal
    for (uint32_t sub = 0; sub < plan.substeps; ++sub) {
        SimUniforms stepU = gu;
        stepU.numPlates = numPlates_;
        if (gu.dtGeo > 1e-6f && plan.substeps > 1u) {
            stepU.dtGeo = plan.subDtGeo;
        }
        if (sub == 0u && plan.split.active) {
            applyTectonicSplitUniforms(stepU, plan.split, numPlates_);
        }

        // Stage 1: Tectonics & Mantle advection into shared scratch32/16A/16B
        {
            SDL_GPUStorageTextureReadWriteBinding rw[3]{};
            rw[0].texture = tex_.scratch32;
            rw[1].texture = tex_.scratch16A;
            rw[2].texture = tex_.scratch16B;
            SDL_GPUTexture* ro[3]{ tex_.crust, tex_.tectonic, tex_.mantle };

            SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 3, nullptr, 0);
            if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
            SDL_BindGPUComputePipeline(pass, pipeTectonics_);
            SDL_BindGPUComputeStorageTextures(pass, 0, ro, 3);
            SDL_BindGPUComputeStorageBuffers(pass, 0, &plateBuffer_, 1);
            SDL_PushGPUComputeUniformData(cmd, 0, &stepU, sizeof(stepU));
            SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
            SDL_EndGPUComputePass(pass);
        }

        // Stage 1B: 3x3 majority-vote plate-ID heal writing back directly to live tectonic/crust/mantle
        {
            SDL_GPUStorageTextureReadWriteBinding rw[3]{};
            rw[0].texture = tex_.tectonic;
            rw[1].texture = tex_.crust;
            rw[2].texture = tex_.mantle;
            SDL_GPUTexture* ro[3]{ tex_.scratch16A, tex_.scratch32, tex_.scratch16B };

            SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 3, nullptr, 0);
            if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
            SDL_BindGPUComputePipeline(pass, pipePlateHeal_);
            SDL_BindGPUComputeStorageTextures(pass, 0, ro, 3);
            SDL_PushGPUComputeUniformData(cmd, 0, &stepU, sizeof(stepU));
            SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
            SDL_EndGPUComputePass(pass);
        }
    }

    // Stage 2: Isostasy & Volcanism (outCrust=scratch32, ioTectonic in-place)
    {
        SDL_GPUStorageTextureReadWriteBinding rw[2]{};
        rw[0].texture = tex_.scratch32;
        rw[1].texture = tex_.tectonic;
        SDL_GPUTexture* ro[2]{ tex_.crust, tex_.mantle };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 2, nullptr, 0);
        if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
        SDL_BindGPUComputePipeline(pass, pipeIsostasy_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 2);
        SDL_PushGPUComputeUniformData(cmd, 0, &gu, sizeof(gu));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        std::swap(tex_.crust, tex_.scratch32);
    }

    // Stage 2B: Volcanic Arcs, Continental Rift Zones -> Proto-Ocean Birth, & LIP Traps (in-place read-write)
    {
        SDL_GPUStorageTextureReadWriteBinding rw[4]{};
        rw[0].texture = tex_.crust;
        rw[1].texture = tex_.tectonic;
        rw[2].texture = tex_.mantle;
        rw[3].texture = tex_.province;
        SDL_GPUTexture* ro[1]{ tex_.climate };
        SDL_GPUTextureSamplerBinding bpBind{ blueprintTex_, blueprintSampler_ };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 4, nullptr, 0);
        if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
        SDL_BindGPUComputePipeline(pass, pipeProvinceRift_);
        SDL_BindGPUComputeSamplers(pass, 0, &bpBind, 1);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 1);
        SDL_PushGPUComputeUniformData(cmd, 0, &gu, sizeof(gu));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
    }

    // Stage 3: Erosion & Glacial balance (outCrust=scratch32, outClimate=scratch16A)
    {
        SDL_GPUStorageTextureReadWriteBinding rw[2]{};
        rw[0].texture = tex_.scratch32;
        rw[1].texture = tex_.scratch16A;
        SDL_GPUTexture* ro[2]{ tex_.crust, tex_.climate };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 2, nullptr, 0);
        if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
        SDL_BindGPUComputePipeline(pass, pipeErosion_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 2);
        SDL_PushGPUComputeUniformData(cmd, 0, &gu, sizeof(gu));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        std::swap(tex_.crust, tex_.scratch32);
        std::swap(tex_.climate, tex_.scratch16A);
    }

    SDL_SubmitGPUCommandBuffer(cmd);

    // Precompute next step's Forsyth & Uyeda plate solver on background CPU thread while GPU renders & steps weather
    tectonicWorker_.schedulePrefetch(
        plates_, numPlates_, gridH_, gu.dtGeo, gu.tectonicScale,
        splitAccumMa_, splitCount_, worldSeed_);
}

void Simulation::stepWeatherPass(const SimUniforms& uniforms) {
    SimUniforms wu = stampFullWeather(uniforms, fullWeatherEnabled_);
    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
    if (!cmd) return;

    // Stage 1: Atmospheric circulation, pressure, moisture, rain, 3-layer cloud deck
    {
        SDL_GPUStorageTextureReadWriteBinding rw[3]{};
        rw[0].texture = tex_.scratch16A;
        rw[1].texture = tex_.scratch16B;
        rw[2].texture = tex_.scratch8;
        SDL_GPUTextureSamplerBinding samp[3]{
            { tex_.normalBiome, blueprintSampler_ },
            { tex_.province,    blueprintSampler_ },
            { tex_.ocean,       blueprintSampler_ }
        };
        SDL_GPUTexture* ro[7]{
            tex_.crust, tex_.tectonic, tex_.atmo, tex_.climate,
            tex_.cloud, tex_.flora, tex_.hazard
        };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 3, nullptr, 0);
        if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
        SDL_BindGPUComputePipeline(pass, pipeWeather_);
        SDL_BindGPUComputeSamplers(pass, 0, samp, 3);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 7);
        SDL_PushGPUComputeUniformData(cmd, 0, &wu, sizeof(wu));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        std::swap(tex_.atmo, tex_.scratch16A);
        std::swap(tex_.climate, tex_.scratch16B);
        if (fullWeatherEnabled_) {
            std::swap(tex_.cloud, tex_.scratch8);
        }
    }

    // Stage 2: Fast river & ice update
    {
        SimUniforms hydroU = wu;
        hydroU.dtGeo = 0.0f;
        SDL_GPUStorageTextureReadWriteBinding rw[2]{};
        rw[0].texture = tex_.scratch32;
        rw[1].texture = tex_.scratch16A;
        SDL_GPUTexture* ro[2]{ tex_.crust, tex_.climate };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 2, nullptr, 0);
        if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
        SDL_BindGPUComputePipeline(pass, pipeErosion_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 2);
        SDL_PushGPUComputeUniformData(cmd, 0, &hydroU, sizeof(hydroU));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        std::swap(tex_.crust, tex_.scratch32);
        std::swap(tex_.climate, tex_.scratch16A);
    }

    // Stage 3: Dynamic greenery, ash fallout, burn scar & disaster propagation
    {
        SDL_GPUStorageTextureReadWriteBinding rw[2]{};
        rw[0].texture = tex_.scratch16A;
        rw[1].texture = tex_.scratch16B;
        SDL_GPUTextureSamplerBinding provSamp{ tex_.province, blueprintSampler_ };
        SDL_GPUTexture* ro[6]{
            tex_.crust, tex_.tectonic, tex_.atmo, tex_.climate,
            tex_.flora, tex_.hazard
        };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 2, nullptr, 0);
        if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
        SDL_BindGPUComputePipeline(pass, pipeBioHazard_);
        SDL_BindGPUComputeSamplers(pass, 0, &provSamp, 1);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 6);
        SDL_PushGPUComputeUniformData(cmd, 0, &wu, sizeof(wu));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        std::swap(tex_.flora, tex_.scratch16A);
        std::swap(tex_.hazard, tex_.scratch16B);
    }

    // Stage 4: River accumulation, precipitation rate, soil wetness & lake depth
    {
        SDL_GPUStorageTextureReadWriteBinding rw[1]{};
        rw[0].texture = tex_.scratch16A;
        SDL_GPUTexture* ro[6]{
            tex_.crust, tex_.atmo, tex_.climate, tex_.hazard, tex_.hydro, tex_.normalBiome
        };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 1, nullptr, 0);
        if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
        SDL_BindGPUComputePipeline(pass, pipeHydro_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 6);
        SDL_PushGPUComputeUniformData(cmd, 0, &wu, sizeof(wu));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        std::swap(tex_.hydro, tex_.scratch16A);
    }

    // Stage 5: Ocean surface gyre currents, SST anomaly & coastal upwelling
    {
        SDL_GPUStorageTextureReadWriteBinding rw[1]{};
        rw[0].texture = tex_.scratch16A;
        SDL_GPUTexture* ro[4]{
            tex_.crust, tex_.atmo, tex_.normalBiome, tex_.ocean
        };

        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 1, nullptr, 0);
        if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
        SDL_BindGPUComputePipeline(pass, pipeOcean_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 4);
        SDL_PushGPUComputeUniformData(cmd, 0, &wu, sizeof(wu));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        std::swap(tex_.ocean, tex_.scratch16A);
    }

    SDL_SubmitGPUCommandBuffer(cmd);
}

void Simulation::refreshVisualCache(const SimUniforms& uniforms) {
    SimUniforms vu = stampFullWeather(uniforms, fullWeatherEnabled_);
    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
    if (!cmd) return;

    SDL_GPUStorageTextureReadWriteBinding rw[1]{};
    rw[0].texture = tex_.normalBiome;
    SDL_GPUTexture* ro[3]{ tex_.crust, tex_.climate, tex_.hydro };

    SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 1, nullptr, 0);
    if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
    SDL_BindGPUComputePipeline(pass, pipeBiome_);
    SDL_BindGPUComputeStorageTextures(pass, 0, ro, 3);
    SDL_PushGPUComputeUniformData(cmd, 0, &vu, sizeof(vu));
    SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
    SDL_EndGPUComputePass(pass);

    SDL_SubmitGPUCommandBuffer(cmd);
}

void Simulation::updateSliceSample(const SimUniforms& uniforms) {
    SimUniforms su = stampFullWeather(uniforms, fullWeatherEnabled_);
    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
    if (!cmd) return;

    SDL_GPUStorageBufferReadWriteBinding rwBuf[1]{};
    rwBuf[0].buffer = sliceBuffer_;
    SDL_GPUTexture* ro[5]{
        tex_.crust, tex_.tectonic, tex_.mantle, tex_.climate, tex_.cloud
    };

    SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, nullptr, 0, rwBuf, 1);
    if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
    SDL_BindGPUComputePipeline(pass, pipeSlice_);
    SDL_BindGPUComputeStorageTextures(pass, 0, ro, 5);
    SDL_PushGPUComputeUniformData(cmd, 0, &su, sizeof(su));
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
    if (!cmd) return;
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    if (!copy) { SDL_SubmitGPUCommandBuffer(cmd); return; }

    auto dl1 = [&](SDL_GPUTexture* tex, uint32_t offset, uint32_t rx, uint32_t ry) {
        SDL_GPUTextureRegion src{};
        src.texture = tex;
        src.x = rx; src.y = ry; src.z = 0;
        src.w = 1;  src.h = 1;  src.d = 1;

        SDL_GPUTextureTransferInfo dst{};
        dst.transfer_buffer = cursorTB_;
        dst.offset = offset;
        dst.pixels_per_row = 1;
        dst.rows_per_layer = 1;

        SDL_DownloadFromGPUTexture(copy, &src, &dst);
    };

    // Pack 1x1 pixel readbacks cleanly on 32-byte aligned offsets
    dl1(tex_.crust,       0,   px, py); // 16 bytes (RGBA32F)
    dl1(tex_.tectonic,    32,  px, py); //  8 bytes (RGBA16F)
    dl1(tex_.atmo,        64,  px, py); //  8 bytes (RGBA16F)
    dl1(tex_.climate,     96,  px, py); //  8 bytes (RGBA16F)
    dl1(tex_.cloud,       128, fullWeatherEnabled_ ? px : 0u, fullWeatherEnabled_ ? py : 0u); // 4 bytes (RGBA8)
    dl1(tex_.normalBiome, 160, px, py); //  4 bytes (RGBA8)
    dl1(tex_.flora,       192, px, py); //  8 bytes (RGBA16F)
    dl1(tex_.hazard,      224, px, py); //  8 bytes (RGBA16F)
    dl1(tex_.hydro,       256, px, py); //  8 bytes (RGBA16F)
    dl1(tex_.province,    288, px, py); //  8 bytes (RGBA16F)
    dl1(tex_.ocean,       320, px, py); //  8 bytes (RGBA16F)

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
    std::memcpy(crust, bytes + 0, 16);

    const uint16_t* tectH  = reinterpret_cast<const uint16_t*>(bytes + 32);
    const uint16_t* atmoH  = reinterpret_cast<const uint16_t*>(bytes + 64);
    const uint16_t* climH  = reinterpret_cast<const uint16_t*>(bytes + 96);
    const uint8_t*  cldU8  = bytes + 128;
    const uint8_t*  nbU8   = bytes + 160;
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
    telemetry_.plateId = uint32_t(std::clamp(std::lround(halfBitsToFloat(tectH[0])), 0l, long(numPlates_ - 1)));
    telemetry_.stress = halfBitsToFloat(tectH[1]);
    telemetry_.magmaFlux = halfBitsToFloat(tectH[3]);
    telemetry_.windSpeed = std::hypot(halfBitsToFloat(atmoH[0]), halfBitsToFloat(atmoH[1]));
    telemetry_.tempC = halfBitsToFloat(climH[0]);
    telemetry_.precip = halfBitsToFloat(climH[1]);
    telemetry_.iceThick = halfBitsToFloat(climH[2]);
    if (fullWeatherEnabled_) {
        float cr = float(cldU8[0]) / 255.0f;
        float cg = float(cldU8[1]) / 255.0f;
        float cb = float(cldU8[2]) / 255.0f;
        float ca = float(cldU8[3]) / 255.0f;
        telemetry_.cloud = std::clamp(std::max(ca, std::max(cg, cr * 0.75f + cb * 0.48f)), 0.0f, 1.0f);
    } else {
        telemetry_.cloud = 0.0f;
    }
    telemetry_.biomeId = uint32_t(std::clamp(int(nbU8[3]), 0, int(kBiomeCount - 1)));
    telemetry_.flora = std::clamp(halfBitsToFloat(floraH[0]), 0.0f, 1.0f);
    telemetry_.ash = std::clamp(halfBitsToFloat(floraH[2]), 0.0f, 1.0f);
    telemetry_.seismic = std::max(0.0f, halfBitsToFloat(hazH[0]));
    telemetry_.waveHeight = halfBitsToFloat(hazH[1]);
    telemetry_.cyclone = std::max(0.0f, halfBitsToFloat(hazH[2]));
    telemetry_.riverFlow = std::max(0.0f, halfBitsToFloat(hydroH[0]));
    telemetry_.precipRate = std::clamp(halfBitsToFloat(hydroH[1]), 0.0f, 1.0f);
    telemetry_.wetness = std::clamp(halfBitsToFloat(hydroH[2]), 0.0f, 1.0f);
    telemetry_.snowPhase = std::clamp(halfBitsToFloat(hydroH[3]), 0.0f, 1.0f);
    telemetry_.volcanicArc = std::clamp(halfBitsToFloat(provH[0]), 0.0f, 1.0f);
    telemetry_.riftIntensity = std::clamp(halfBitsToFloat(provH[1]), 0.0f, 1.0f);
    telemetry_.lipBasaltKm = std::max(0.0f, halfBitsToFloat(provH[2]));
    telemetry_.oceanCurrSpeed = std::hypot(halfBitsToFloat(ocH[0]), halfBitsToFloat(ocH[1]));
    telemetry_.sstAnomaly = halfBitsToFloat(ocH[2]);
    telemetry_.upwelling = std::clamp(halfBitsToFloat(ocH[3]), 0.0f, 1.0f);

    SDL_UnmapGPUTransferBuffer(dev, cursorTB_);
}

void Simulation::requestPlanetVitals() {
    if (vitalsFence_) return;

    SimUniforms vu{};
    vu.gridW = gridW_;
    vu.gridH = gridH_;
    vu.seaLevelOffset = lastSeaLevelOffset_;
    vu.isGlobe = fullWeatherEnabled_ ? 2.0f : 0.0f;

    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
    if (!cmd) return;

    SDL_GPUStorageBufferReadWriteBinding rwBuf[1]{};
    rwBuf[0].buffer = vitalsBuffer_;
    SDL_GPUTexture* ro[6]{
        tex_.crust, tex_.tectonic, tex_.climate,
        tex_.cloud, tex_.flora, tex_.province
    };

    SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, nullptr, 0, rwBuf, 1);
    if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return; }
    SDL_BindGPUComputePipeline(pass, pipeVitals_);
    SDL_BindGPUComputeStorageTextures(pass, 0, ro, 6);
    SDL_PushGPUComputeUniformData(cmd, 0, &vu, sizeof(vu));
    SDL_DispatchGPUCompute(pass, 1, 1, 1);
    SDL_EndGPUComputePass(pass);

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    if (!copy) { SDL_SubmitGPUCommandBuffer(cmd); return; }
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
    if (!cmd) return;
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    if (!copy) { SDL_SubmitGPUCommandBuffer(cmd); return; }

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
    if (!fence) {
        SDL_ReleaseGPUTransferBuffer(dev, tb);
        return;
    }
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

    downloadTextureBytes(tex_.crust, 16, outSnap.crustBytes);
    std::vector<uint8_t> tect16;
    downloadTextureBytes(tex_.tectonic, 8, tect16);
    rgba16fToRgba32f(tect16, outSnap.tectonicBytes);
    downloadTextureBytes(tex_.mantle,   8, outSnap.mantleBytes);
    downloadTextureBytes(tex_.atmo,     8, outSnap.atmoBytes);
    downloadTextureBytes(tex_.climate,  8, outSnap.climateBytes);
    if (fullWeatherEnabled_) {
        downloadTextureBytes(tex_.cloud, 4, outSnap.cloudBytes);
    } else {
        outSnap.cloudBytes.clear();
    }
    downloadTextureBytes(tex_.flora,    8, outSnap.floraBytes);
    downloadTextureBytes(tex_.hazard,   8, outSnap.hazardBytes);
    downloadTextureBytes(tex_.hydro,    8, outSnap.hydroBytes);
    downloadTextureBytes(tex_.province, 8, outSnap.provinceBytes);
    downloadTextureBytes(tex_.ocean,    8, outSnap.oceanBytes);
    return true;
}

bool Simulation::importSnapshot(const WorldSnapshot& snap, const ClimateParams& climate) {
    if (snap.gridW != gridW_ || snap.gridH != gridH_) {
        std::fprintf(stderr, "[Lithos] Snapshot grid (%ux%u) does not match current grid (%ux%u).\n",
                     snap.gridW, snap.gridH, gridW_, gridH_);
        return false;
    }

    tectonicWorker_.invalidate();
    ensureCloudResources();
    lastSeaLevelOffset_ = climate.seaLevelOffset;
    SDL_WaitForGPUIdle(gpu_->device());
    worldSeed_ = snap.seed;
    splitAccumMa_ = 0.0f;
    splitCount_ = 0;
    numPlates_ = snap.numPlates;
    plates_ = snap.plates;
    gpu_->uploadBuffer(plateBuffer_, plates_.data(), uint32_t(kMaxPlates * sizeof(GpuPlate)));

    uploadTextureBytes(tex_.crust, 16, snap.crustBytes);
    {
        std::vector<uint8_t> tect16;
        rgba32fToRgba16f(snap.tectonicBytes, tect16);
        uploadTextureBytes(tex_.tectonic, 8, tect16);
    }
    uploadTextureBytes(tex_.mantle,  8, snap.mantleBytes);
    uploadTextureBytes(tex_.atmo,    8, snap.atmoBytes);
    uploadTextureBytes(tex_.climate, 8, snap.climateBytes);
    if (fullWeatherEnabled_) {
        const size_t expectedCloud = size_t(gridW_) * size_t(gridH_) * 4u;
        if (snap.cloudBytes.size() == expectedCloud) {
            uploadTextureBytes(tex_.cloud, 4, snap.cloudBytes);
        } else {
            std::vector<uint8_t> emptyCloud(expectedCloud, 0);
            uploadTextureBytes(tex_.cloud, 4, emptyCloud);
        }
    }
    const size_t expectedFlora = size_t(gridW_) * size_t(gridH_) * 8u;
    std::vector<uint8_t> zeros;
    if (snap.floraBytes.size() == expectedFlora) {
        uploadTextureBytes(tex_.flora, 8, snap.floraBytes);
    } else {
        zeros.assign(expectedFlora, 0);
        uploadTextureBytes(tex_.flora, 8, zeros);
    }
    if (snap.hazardBytes.size() == expectedFlora) {
        uploadTextureBytes(tex_.hazard, 8, snap.hazardBytes);
    } else {
        if (zeros.size() != expectedFlora) zeros.assign(expectedFlora, 0);
        uploadTextureBytes(tex_.hazard, 8, zeros);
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
    u.isGlobe = fullWeatherEnabled_ ? 2.0f : 0.0f;

    refreshVisualCache(u);

    if (snap.hydroBytes.size() == expectedFlora) {
        uploadTextureBytes(tex_.hydro, 8, snap.hydroBytes);
    } else {
        SDL_GPUDevice* dev = gpu_->device();
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
        if (!cmd) return false;
        SimUniforms seedU = u;
        seedU.dtWeather = 0.0f;
        SDL_GPUStorageTextureReadWriteBinding rw[1]{};
        rw[0].texture = tex_.scratch16A;
        SDL_GPUTexture* ro[6]{
            tex_.crust, tex_.atmo, tex_.climate, tex_.hazard, tex_.hydro, tex_.normalBiome
        };
        SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cmd, rw, 1, nullptr, 0);
        if (!pass) { SDL_SubmitGPUCommandBuffer(cmd); return false; }
        SDL_BindGPUComputePipeline(pass, pipeHydro_);
        SDL_BindGPUComputeStorageTextures(pass, 0, ro, 6);
        SDL_PushGPUComputeUniformData(cmd, 0, &seedU, sizeof(seedU));
        SDL_DispatchGPUCompute(pass, divUp(gridW_, 16), divUp(gridH_, 16), 1);
        SDL_EndGPUComputePass(pass);
        SDL_SubmitGPUCommandBuffer(cmd);
        std::swap(tex_.hydro, tex_.scratch16A);
    }

    const bool hasProv = (snap.provinceBytes.size() == expectedFlora);
    const bool hasOc   = (snap.oceanBytes.size() == expectedFlora);
    if (hasProv) uploadTextureBytes(tex_.province, 8, snap.provinceBytes);
    if (hasOc)   uploadTextureBytes(tex_.ocean,    8, snap.oceanBytes);
    if (!hasProv || !hasOc) {
        seedProvinceAndOcean(u, !hasProv, !hasOc);
    }

    refreshVisualCache(u);
    updateSliceSample(u);
    return true;
}

} // namespace lithos
