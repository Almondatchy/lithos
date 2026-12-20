#pragma once

#include "core/Config.hpp"
#include <SDL3/SDL.h>
#include <cstdint>
#include <string>
#include <vector>

namespace lithos {

struct ComputePipelineSpec {
    const char* filename;
    uint32_t numSamplers = 0;
    uint32_t numReadonlyStorageTextures = 0;
    uint32_t numReadonlyStorageBuffers = 0;
    uint32_t numReadwriteStorageTextures = 0;
    uint32_t numReadwriteStorageBuffers = 0;
    uint32_t numUniformBuffers = 1;
    uint32_t threadCountX = 16;
    uint32_t threadCountY = 16;
    uint32_t threadCountZ = 1;
};

struct GraphicsShaderSpec {
    const char* filename;
    SDL_GPUShaderStage stage;
    uint32_t numSamplers = 0;
    uint32_t numStorageTextures = 0;
    uint32_t numStorageBuffers = 0;
    uint32_t numUniformBuffers = 0;
};

class GpuContext {
public:
    GpuContext() = default;
    ~GpuContext();

    GpuContext(const GpuContext&) = delete;
    GpuContext& operator=(const GpuContext&) = delete;

    bool init(const char* title, int width, int height, bool fullscreen, PresentModePref presentMode, bool enableValidation);
    void shutdown();

    bool setFullscreen(bool fullscreen) const;
    PresentModePref setPresentMode(PresentModePref requested) const;
    bool validationActive() const { return validationActive_; }
    const char* driverName() const;

    SDL_Window* window() const { return window_; }
    SDL_GPUDevice* device() const { return device_; }
    SDL_GPUTextureFormat swapchainFormat() const;
    void drawableSize(int& outW, int& outH) const;

    std::vector<uint8_t> loadShaderSpirv(const char* filename) const;
    SDL_GPUComputePipeline* createComputePipeline(const ComputePipelineSpec& spec) const;
    SDL_GPUShader* createGraphicsShader(const GraphicsShaderSpec& spec) const;

    SDL_GPUTexture* createTexture2D(uint32_t w, uint32_t h, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage) const;
    SDL_GPUBuffer* createBuffer(uint32_t size, SDL_GPUBufferUsageFlags usage) const;
    SDL_GPUTransferBuffer* createTransferBuffer(uint32_t size, SDL_GPUTransferBufferUsage usage) const;
    SDL_GPUSampler* createNearestWrapSampler() const;
    SDL_GPUSampler* createLinearWrapSampler() const;
    SDL_GPUSampler* createNearestClampSampler() const;
    SDL_GPUSampler* createLinearClampSampler() const;

    bool uploadBuffer(SDL_GPUBuffer* dst, const void* data, uint32_t byteSize) const;
    bool uploadTexture2D(SDL_GPUTexture* dst, uint32_t w, uint32_t h, uint32_t bytesPerPixel, const void* data) const;

private:
    std::string resolveShaderPath(const char* filename) const;

    SDL_Window* window_ = nullptr;
    SDL_GPUDevice* device_ = nullptr;
    bool windowClaimed_ = false;
    bool validationActive_ = false;
    std::string baseShaderDir_;
};

} // namespace lithos
