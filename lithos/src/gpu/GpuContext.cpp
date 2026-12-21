#include "gpu/GpuContext.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace lithos {

GpuContext::~GpuContext() {
    shutdown();
}

bool GpuContext::init(const char* title, int width, int height, bool fullscreen, PresentModePref presentMode, bool enableValidation) {
    validationActive_ = enableValidation;

    auto tryInitWithBackend = [&](const char* forcedVideoDriver, bool allowHighDpi) -> bool {
        if (forcedVideoDriver) {
            SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, forcedVideoDriver, SDL_HINT_OVERRIDE);
        }

        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
            std::fprintf(stderr, "[Lithos] SDL_Init failed: %s\n", SDL_GetError());
            return false;
        }

        const char* activeVideo = SDL_GetCurrentVideoDriver();

        // Create window first and sync with compositor so Wayland/X11 surface is valid before Vulkan queries present modes.
        SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN;
        if (allowHighDpi) {
            flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
        }

        window_ = SDL_CreateWindow(title, width, height, flags);
        if (!window_) {
            std::fprintf(stderr, "[Lithos] SDL_CreateWindow failed (%s): %s\n",
                         activeVideo ? activeVideo : "unknown", SDL_GetError());
            SDL_Quit();
            return false;
        }
        SDL_SyncWindow(window_);

        device_ = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, enableValidation, "vulkan");
        if (!device_) {
            std::fprintf(stderr, "[Lithos] SDL_CreateGPUDevice(vulkan, SPIR-V) failed (%s): %s\n",
                         activeVideo ? activeVideo : "unknown", SDL_GetError());
            SDL_DestroyWindow(window_);
            window_ = nullptr;
            SDL_Quit();
            return false;
        }

        if (!SDL_ClaimWindowForGPUDevice(device_, window_)) {
            std::fprintf(stderr,
                "[Lithos] SDL_ClaimWindowForGPUDevice failed (video=%s, highDpi=%s): %s\n",
                activeVideo ? activeVideo : "unknown",
                allowHighDpi ? "on" : "off",
                SDL_GetError());
            SDL_DestroyGPUDevice(device_);
            device_ = nullptr;
            SDL_DestroyWindow(window_);
            window_ = nullptr;
            SDL_Quit();
            return false;
        }

        windowClaimed_ = true;
        return true;
    };

    // Attempt 1: default video driver (Wayland or X11) with High-DPI
    bool ok = tryInitWithBackend(nullptr, true);

    // Attempt 2: retry without High-DPI flag on same driver
    if (!ok) {
        std::fprintf(stderr, "[Lithos] Retrying window claim without High-DPI flag...\n");
        ok = tryInitWithBackend(nullptr, false);
    }

    // Attempt 3: automatic fallback to X11 (XWayland) when Wayland+NVIDIA surface queries fail
    if (!ok) {
        const char* envWayland = std::getenv("WAYLAND_DISPLAY");
        const char* envDisplay = std::getenv("DISPLAY");
        if (envWayland && envWayland[0] != '\0' && envDisplay && envDisplay[0] != '\0') {
            std::fprintf(stderr, "[Lithos] Retrying with SDL_VIDEO_DRIVER=x11 (XWayland fallback)...\n");
            ok = tryInitWithBackend("x11", false);
        }
    }

    if (!ok) {
        std::fprintf(stderr,
            "\n[Lithos] Could not initialize Vulkan presentation surface.\n"
            "  Linux/NVIDIA troubleshooting:\n"
            "    1. Try running under X11:        SDL_VIDEO_DRIVER=x11 ./build/release/lithos/lithos\n"
            "    2. Check NVIDIA DRM modeset:   cat /sys/module/nvidia_drm/parameters/modeset  (should be Y)\n"
            "    3. Verify Vulkan surface:      vulkaninfo --summary\n"
            "    4. If on a hybrid GPU laptop, force NVIDIA: __NV_PRIME_RENDER_OFFLOAD=1 __VK_LAYER_NV_optimus=NVIDIA_only\n");
        return false;
    }

    // Apply fullscreen only after swapchain is safely claimed
    if (fullscreen) {
        SDL_SetWindowFullscreen(window_, true);
    }
    setPresentMode(presentMode);

    const char* exeBase = SDL_GetBasePath();
    if (exeBase) {
        std::filesystem::path candidate = std::filesystem::path(exeBase) / LITHOS_SHADER_DIR;
        if (std::filesystem::exists(candidate)) {
            baseShaderDir_ = candidate.string();
        }
    }
    if (baseShaderDir_.empty()) {
        std::filesystem::path cwdCandidate = std::filesystem::current_path() / LITHOS_SHADER_DIR;
        if (std::filesystem::exists(cwdCandidate)) {
            baseShaderDir_ = cwdCandidate.string();
        } else {
            baseShaderDir_ = LITHOS_SHADER_DIR;
        }
    }

    const char* videoName = SDL_GetCurrentVideoDriver();
    std::printf("[Lithos] GPU Device initialized (gpu: %s, video: %s, validation: %s, shaders: %s)\n",
                driverName(),
                videoName ? videoName : "unknown",
                validationActive_ ? "ON" : "OFF",
                baseShaderDir_.c_str());
    return true;
}

bool GpuContext::setFullscreen(bool fullscreen) const {
    if (!window_) return false;
    return SDL_SetWindowFullscreen(window_, fullscreen);
}

PresentModePref GpuContext::setPresentMode(PresentModePref requested) const {
    if (!device_ || !window_) return PresentModePref::VSync;

    SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;
    PresentModePref actual = PresentModePref::VSync;
    if (requested == PresentModePref::Mailbox &&
        SDL_WindowSupportsGPUPresentMode(device_, window_, SDL_GPU_PRESENTMODE_MAILBOX)) {
        mode = SDL_GPU_PRESENTMODE_MAILBOX;
        actual = PresentModePref::Mailbox;
    } else if (requested == PresentModePref::Immediate &&
               SDL_WindowSupportsGPUPresentMode(device_, window_, SDL_GPU_PRESENTMODE_IMMEDIATE)) {
        mode = SDL_GPU_PRESENTMODE_IMMEDIATE;
        actual = PresentModePref::Immediate;
    }

    SDL_SetGPUSwapchainParameters(device_, window_, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode);
    return actual;
}

const char* GpuContext::driverName() const {
    if (!device_) return "unknown";
    const char* name = SDL_GetGPUDeviceDriver(device_);
    return name ? name : "unknown";
}

void GpuContext::shutdown() {
    if (device_ && window_ && windowClaimed_) {
        SDL_WaitForGPUIdle(device_);
        SDL_ReleaseWindowFromGPUDevice(device_, window_);
        windowClaimed_ = false;
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    if (device_) {
        SDL_DestroyGPUDevice(device_);
        device_ = nullptr;
    }
    SDL_Quit();
}

SDL_GPUTextureFormat GpuContext::swapchainFormat() const {
    return SDL_GetGPUSwapchainTextureFormat(device_, window_);
}

void GpuContext::drawableSize(int& outW, int& outH) const {
    SDL_GetWindowSizeInPixels(window_, &outW, &outH);
    if (outW < 1) outW = 1;
    if (outH < 1) outH = 1;
}

std::string GpuContext::resolveShaderPath(const char* filename) const {
    std::string spvName = std::string(filename) + ".spv";
    std::filesystem::path p = std::filesystem::path(baseShaderDir_) / spvName;
    return p.string();
}

std::vector<uint8_t> GpuContext::loadShaderSpirv(const char* filename) const {
    std::string path = resolveShaderPath(filename);
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        std::fprintf(stderr, "[Lithos] Failed to open SPIR-V shader: %s\n", path.c_str());
        return {};
    }
    std::streamsize size = file.tellg();
    if (size <= 0 || (size % 4) != 0) {
        std::fprintf(stderr, "[Lithos] Invalid SPIR-V shader size (%lld bytes): %s\n",
                     static_cast<long long>(size), path.c_str());
        return {};
    }
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!file.read(reinterpret_cast<char*>(bytes.data()), size)) {
        std::fprintf(stderr, "[Lithos] Failed reading SPIR-V shader: %s\n", path.c_str());
        return {};
    }
    return bytes;
}

SDL_GPUComputePipeline* GpuContext::createComputePipeline(const ComputePipelineSpec& spec) const {
    std::vector<uint8_t> code = loadShaderSpirv(spec.filename);
    if (code.empty()) return nullptr;

    SDL_GPUComputePipelineCreateInfo info{};
    info.code = code.data();
    info.code_size = code.size();
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.num_samplers = spec.numSamplers;
    info.num_readonly_storage_textures = spec.numReadonlyStorageTextures;
    info.num_readonly_storage_buffers = spec.numReadonlyStorageBuffers;
    info.num_readwrite_storage_textures = spec.numReadwriteStorageTextures;
    info.num_readwrite_storage_buffers = spec.numReadwriteStorageBuffers;
    info.num_uniform_buffers = spec.numUniformBuffers;
    info.threadcount_x = spec.threadCountX;
    info.threadcount_y = spec.threadCountY;
    info.threadcount_z = spec.threadCountZ;

    SDL_GPUComputePipeline* pipe = SDL_CreateGPUComputePipeline(device_, &info);
    if (!pipe) {
        std::fprintf(stderr, "[Lithos] SDL_CreateGPUComputePipeline(%s) failed: %s\n",
                     spec.filename, SDL_GetError());
    }
    return pipe;
}

SDL_GPUShader* GpuContext::createGraphicsShader(const GraphicsShaderSpec& spec) const {
    std::vector<uint8_t> code = loadShaderSpirv(spec.filename);
    if (code.empty()) return nullptr;

    SDL_GPUShaderCreateInfo info{};
    info.code = code.data();
    info.code_size = code.size();
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.stage = spec.stage;
    info.num_samplers = spec.numSamplers;
    info.num_storage_textures = spec.numStorageTextures;
    info.num_storage_buffers = spec.numStorageBuffers;
    info.num_uniform_buffers = spec.numUniformBuffers;

    SDL_GPUShader* shader = SDL_CreateGPUShader(device_, &info);
    if (!shader) {
        std::fprintf(stderr, "[Lithos] SDL_CreateGPUShader(%s) failed: %s\n",
                     spec.filename, SDL_GetError());
    }
    return shader;
}

SDL_GPUTexture* GpuContext::createTexture2D(uint32_t w, uint32_t h, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage) const {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = usage;
    info.width = w;
    info.height = h;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;

    SDL_GPUTexture* tex = SDL_CreateGPUTexture(device_, &info);
    if (!tex) {
        std::fprintf(stderr, "[Lithos] SDL_CreateGPUTexture(%ux%u) failed: %s\n", w, h, SDL_GetError());
    }
    return tex;
}

SDL_GPUBuffer* GpuContext::createBuffer(uint32_t size, SDL_GPUBufferUsageFlags usage) const {
    SDL_GPUBufferCreateInfo info{};
    info.usage = usage;
    info.size = size;
    SDL_GPUBuffer* buf = SDL_CreateGPUBuffer(device_, &info);
    if (!buf) {
        std::fprintf(stderr, "[Lithos] SDL_CreateGPUBuffer(%u) failed: %s\n", size, SDL_GetError());
    }
    return buf;
}

SDL_GPUTransferBuffer* GpuContext::createTransferBuffer(uint32_t size, SDL_GPUTransferBufferUsage usage) const {
    SDL_GPUTransferBufferCreateInfo info{};
    info.usage = usage;
    info.size = size;
    SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(device_, &info);
    if (!tb) {
        std::fprintf(stderr, "[Lithos] SDL_CreateGPUTransferBuffer(%u) failed: %s\n", size, SDL_GetError());
    }
    return tb;
}

SDL_GPUSampler* GpuContext::createNearestWrapSampler() const {
    SDL_GPUSamplerCreateInfo info{};
    info.min_filter = SDL_GPU_FILTER_NEAREST;
    info.mag_filter = SDL_GPU_FILTER_NEAREST;
    info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    return SDL_CreateGPUSampler(device_, &info);
}

SDL_GPUSampler* GpuContext::createLinearWrapSampler() const {
    SDL_GPUSamplerCreateInfo info{};
    info.min_filter = SDL_GPU_FILTER_LINEAR;
    info.mag_filter = SDL_GPU_FILTER_LINEAR;
    info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    return SDL_CreateGPUSampler(device_, &info);
}

SDL_GPUSampler* GpuContext::createNearestClampSampler() const {
    SDL_GPUSamplerCreateInfo info{};
    info.min_filter = SDL_GPU_FILTER_NEAREST;
    info.mag_filter = SDL_GPU_FILTER_NEAREST;
    info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    return SDL_CreateGPUSampler(device_, &info);
}

SDL_GPUSampler* GpuContext::createLinearClampSampler() const {
    SDL_GPUSamplerCreateInfo info{};
    info.min_filter = SDL_GPU_FILTER_LINEAR;
    info.mag_filter = SDL_GPU_FILTER_LINEAR;
    info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    return SDL_CreateGPUSampler(device_, &info);
}

bool GpuContext::uploadBuffer(SDL_GPUBuffer* dst, const void* data, uint32_t byteSize) const {
    SDL_GPUTransferBuffer* tb = createTransferBuffer(byteSize, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD);
    if (!tb) return false;

    void* mapped = SDL_MapGPUTransferBuffer(device_, tb, false);
    if (!mapped) {
        SDL_ReleaseGPUTransferBuffer(device_, tb);
        return false;
    }
    std::memcpy(mapped, data, byteSize);
    SDL_UnmapGPUTransferBuffer(device_, tb);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (!cmd) {
        std::fprintf(stderr, "[Lithos] SDL_AcquireGPUCommandBuffer failed (buffer upload %u B): %s\n",
                     byteSize, SDL_GetError());
        SDL_ReleaseGPUTransferBuffer(device_, tb);
        return false;
    }

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    if (!copy) {
        std::fprintf(stderr, "[Lithos] SDL_BeginGPUCopyPass failed (buffer upload %u B): %s\n",
                     byteSize, SDL_GetError());
        SDL_SubmitGPUCommandBuffer(cmd);
        SDL_ReleaseGPUTransferBuffer(device_, tb);
        return false;
    }

    SDL_GPUTransferBufferLocation src{};
    src.transfer_buffer = tb;
    src.offset = 0;

    SDL_GPUBufferRegion region{};
    region.buffer = dst;
    region.offset = 0;
    region.size = byteSize;

    SDL_UploadToGPUBuffer(copy, &src, &region, false);
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device_, tb);
    return true;
}

bool GpuContext::uploadTexture2D(SDL_GPUTexture* dst, uint32_t w, uint32_t h, uint32_t bytesPerPixel, const void* data) const {
    if (!dst || !data || w == 0 || h == 0 || bytesPerPixel == 0) return false;
    uint32_t byteSize = w * h * bytesPerPixel;
    SDL_GPUTransferBuffer* tb = createTransferBuffer(byteSize, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD);
    if (!tb) return false;

    void* mapped = SDL_MapGPUTransferBuffer(device_, tb, false);
    if (!mapped) {
        SDL_ReleaseGPUTransferBuffer(device_, tb);
        return false;
    }
    std::memcpy(mapped, data, byteSize);
    SDL_UnmapGPUTransferBuffer(device_, tb);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (!cmd) {
        std::fprintf(stderr, "[Lithos] SDL_AcquireGPUCommandBuffer failed (texture upload %ux%u): %s\n",
                     w, h, SDL_GetError());
        SDL_ReleaseGPUTransferBuffer(device_, tb);
        return false;
    }

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    if (!copy) {
        std::fprintf(stderr, "[Lithos] SDL_BeginGPUCopyPass failed (texture upload %ux%u): %s\n",
                     w, h, SDL_GetError());
        SDL_SubmitGPUCommandBuffer(cmd);
        SDL_ReleaseGPUTransferBuffer(device_, tb);
        return false;
    }

    SDL_GPUTextureTransferInfo src{};
    src.transfer_buffer = tb;
    src.offset = 0;
    src.pixels_per_row = w;
    src.rows_per_layer = h;

    SDL_GPUTextureRegion region{};
    region.texture = dst;
    region.mip_level = 0;
    region.layer = 0;
    region.x = 0;
    region.y = 0;
    region.z = 0;
    region.w = w;
    region.h = h;
    region.d = 1;

    SDL_UploadToGPUTexture(copy, &src, &region, false);
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device_, tb);
    return true;
}

} // namespace lithos
