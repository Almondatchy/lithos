#pragma once

#include "core/FontAtlas.hpp"
#include "core/ISandboxBackend.hpp"
#include "core/Types.hpp"
#include "gpu/GpuContext.hpp"
#include "gpu/Simulation.hpp"

#include <SDL3/SDL.h>
#include <cstdint>
#include <string_view>
#include <vector>

namespace lithos {

class Renderer : public IHudCanvas {
public:
    Renderer() = default;
    ~Renderer() override;

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    bool init(const GpuContext& gpu);
    void shutdown();

    // Custom immediate-mode GPU HUD batching (IHudCanvas)
    void beginHudFrame() override;
    void pushRect(float x, float y, float w, float h, HudColor col) override;
    void pushRectOutline(float x, float y, float w, float h, float thick, HudColor col) override;
    void pushText(float x, float y, float scale, HudColor col, std::string_view text) override;
    float measureText(float scale, std::string_view text) const override;

    void renderFrame(
        const Simulation& sim,
        const WorldRenderUniforms& worldU,
        bool drawSlice,
        const SliceDrawerRect& sliceRect,
        const SliceRenderUniforms& sliceU
    );

    void renderHudOnly();

private:
    bool createWorldPipeline();
    bool createSlicePipeline();
    bool createHudPipeline();
    void uploadHudVertices(SDL_GPUCommandBuffer* cmd);

    const GpuContext* gpu_ = nullptr;

    SDL_GPUGraphicsPipeline* pipeWorld_ = nullptr;
    SDL_GPUGraphicsPipeline* pipeSlice_ = nullptr;
    SDL_GPUGraphicsPipeline* pipeHud_ = nullptr;

    SDL_GPUSampler* samplerWrap_ = nullptr;
    SDL_GPUSampler* samplerLinearWrap_ = nullptr;
    SDL_GPUSampler* samplerClamp_ = nullptr;
    SDL_GPUSampler* samplerLinearClamp_ = nullptr;

    FontAtlasData fontAtlas_{};
    SDL_GPUTexture* fontTex_ = nullptr;

    static constexpr uint32_t kMaxHudVerts = 65536;
    SDL_GPUBuffer* hudVbo_ = nullptr;
    SDL_GPUTransferBuffer* hudTB_ = nullptr;
    std::vector<HudVertex> hudVerts_;
};

} // namespace lithos
