#include "gpu/Renderer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace lithos {

Renderer::~Renderer() {
    shutdown();
}

bool Renderer::init(const GpuContext& gpu) {
    gpu_ = &gpu;

    samplerWrap_ = gpu_->createNearestWrapSampler();
    samplerLinearWrap_ = gpu_->createLinearWrapSampler();
    samplerClamp_ = gpu_->createNearestClampSampler();
    samplerLinearClamp_ = gpu_->createLinearClampSampler();
    if (!samplerWrap_ || !samplerLinearWrap_ || !samplerClamp_ || !samplerLinearClamp_) return false;

    // Upload procedural bitmap font atlas (includes solid white texel for UI quads)
    fontAtlas_ = FontAtlasData::build();
    fontTex_ = gpu_->createTexture2D(
        FontAtlasData::kAtlasW,
        FontAtlasData::kTexH,
        SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        SDL_GPU_TEXTUREUSAGE_SAMPLER
    );
    if (!fontTex_) return false;
    if (!gpu_->uploadTexture2D(fontTex_, FontAtlasData::kAtlasW, FontAtlasData::kTexH, 4, fontAtlas_.pixels.data())) {
        return false;
    }

    hudVbo_ = gpu_->createBuffer(kMaxHudVerts * sizeof(HudVertex), SDL_GPU_BUFFERUSAGE_VERTEX);
    hudTB_ = gpu_->createTransferBuffer(kMaxHudVerts * sizeof(HudVertex), SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD);
    if (!hudVbo_ || !hudTB_) return false;

    if (!createWorldPipeline()) return false;
    if (!createSlicePipeline()) return false;
    if (!createHudPipeline()) return false;

    hudVerts_.reserve(8192);
    return true;
}

void Renderer::shutdown() {
    if (!gpu_ || !gpu_->device()) return;
    SDL_GPUDevice* dev = gpu_->device();
    SDL_WaitForGPUIdle(dev);

    auto relPipe = [dev](SDL_GPUGraphicsPipeline*& p) {
        if (p) { SDL_ReleaseGPUGraphicsPipeline(dev, p); p = nullptr; }
    };
    relPipe(pipeWorld_);
    relPipe(pipeSlice_);
    relPipe(pipeHud_);

    if (hudTB_)       { SDL_ReleaseGPUTransferBuffer(dev, hudTB_); hudTB_ = nullptr; }
    if (hudVbo_)      { SDL_ReleaseGPUBuffer(dev, hudVbo_); hudVbo_ = nullptr; }
    if (fontTex_)     { SDL_ReleaseGPUTexture(dev, fontTex_); fontTex_ = nullptr; }
    if (samplerWrap_)        { SDL_ReleaseGPUSampler(dev, samplerWrap_); samplerWrap_ = nullptr; }
    if (samplerLinearWrap_)  { SDL_ReleaseGPUSampler(dev, samplerLinearWrap_); samplerLinearWrap_ = nullptr; }
    if (samplerClamp_)       { SDL_ReleaseGPUSampler(dev, samplerClamp_); samplerClamp_ = nullptr; }
    if (samplerLinearClamp_) { SDL_ReleaseGPUSampler(dev, samplerLinearClamp_); samplerLinearClamp_ = nullptr; }

    gpu_ = nullptr;
}

bool Renderer::createWorldPipeline() {
    SDL_GPUShader* vs = gpu_->createGraphicsShader({
        "world.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0, 0
    });
    SDL_GPUShader* fs = gpu_->createGraphicsShader({
        "world.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 15, 0, 1, 1
    });
    if (!vs || !fs) return false;

    SDL_GPUColorTargetDescription targetDesc{};
    targetDesc.format = gpu_->swapchainFormat();
    targetDesc.blend_state.enable_blend = false;

    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vs;
    info.fragment_shader = fs;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.target_info.color_target_descriptions = &targetDesc;
    info.target_info.num_color_targets = 1;
    info.target_info.has_depth_stencil_target = false;

    pipeWorld_ = SDL_CreateGPUGraphicsPipeline(gpu_->device(), &info);
    SDL_ReleaseGPUShader(gpu_->device(), vs);
    SDL_ReleaseGPUShader(gpu_->device(), fs);

    if (!pipeWorld_) {
        std::fprintf(stderr, "[Lithos] World graphics pipeline failed: %s\n", SDL_GetError());
        return false;
    }
    return true;
}

bool Renderer::createSlicePipeline() {
    SDL_GPUShader* vs = gpu_->createGraphicsShader({
        "slice.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0, 1
    });
    SDL_GPUShader* fs = gpu_->createGraphicsShader({
        "slice.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0, 1, 1
    });
    if (!vs || !fs) return false;

    SDL_GPUColorTargetDescription targetDesc{};
    targetDesc.format = gpu_->swapchainFormat();
    targetDesc.blend_state.enable_blend = true;
    targetDesc.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    targetDesc.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    targetDesc.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    targetDesc.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    targetDesc.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    targetDesc.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;

    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vs;
    info.fragment_shader = fs;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.target_info.color_target_descriptions = &targetDesc;
    info.target_info.num_color_targets = 1;
    info.target_info.has_depth_stencil_target = false;

    pipeSlice_ = SDL_CreateGPUGraphicsPipeline(gpu_->device(), &info);
    SDL_ReleaseGPUShader(gpu_->device(), vs);
    SDL_ReleaseGPUShader(gpu_->device(), fs);

    if (!pipeSlice_) {
        std::fprintf(stderr, "[Lithos] Slice graphics pipeline failed: %s\n", SDL_GetError());
        return false;
    }
    return true;
}

bool Renderer::createHudPipeline() {
    SDL_GPUShader* vs = gpu_->createGraphicsShader({
        "hud.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0, 1
    });
    SDL_GPUShader* fs = gpu_->createGraphicsShader({
        "hud.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 0, 0
    });
    if (!vs || !fs) return false;

    SDL_GPUVertexBufferDescription vbDesc{};
    vbDesc.slot = 0;
    vbDesc.pitch = sizeof(HudVertex);
    vbDesc.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    vbDesc.instance_step_rate = 0;

    SDL_GPUVertexAttribute attrs[3]{};
    attrs[0] = { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(HudVertex, x) };
    attrs[1] = { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(HudVertex, u) };
    attrs[2] = { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(HudVertex, r) };

    SDL_GPUColorTargetDescription targetDesc{};
    targetDesc.format = gpu_->swapchainFormat();
    targetDesc.blend_state.enable_blend = true;
    targetDesc.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    targetDesc.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    targetDesc.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    targetDesc.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    targetDesc.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    targetDesc.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;

    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vs;
    info.fragment_shader = fs;
    info.vertex_input_state.vertex_buffer_descriptions = &vbDesc;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attrs;
    info.vertex_input_state.num_vertex_attributes = 3;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.target_info.color_target_descriptions = &targetDesc;
    info.target_info.num_color_targets = 1;
    info.target_info.has_depth_stencil_target = false;

    pipeHud_ = SDL_CreateGPUGraphicsPipeline(gpu_->device(), &info);
    SDL_ReleaseGPUShader(gpu_->device(), vs);
    SDL_ReleaseGPUShader(gpu_->device(), fs);

    if (!pipeHud_) {
        std::fprintf(stderr, "[Lithos] HUD graphics pipeline failed: %s\n", SDL_GetError());
        return false;
    }
    return true;
}

void Renderer::beginHudFrame() {
    hudVerts_.clear();
}

void Renderer::pushRect(float x, float y, float w, float h, HudColor col) {
    if (hudVerts_.size() + 6 > kMaxHudVerts) return;
    float u = fontAtlas_.whiteU;
    float v = fontAtlas_.whiteV;
    HudVertex v0{ x,     y,     u, v, col.r, col.g, col.b, col.a };
    HudVertex v1{ x + w, y,     u, v, col.r, col.g, col.b, col.a };
    HudVertex v2{ x + w, y + h, u, v, col.r, col.g, col.b, col.a };
    HudVertex v3{ x,     y + h, u, v, col.r, col.g, col.b, col.a };
    hudVerts_.push_back(v0); hudVerts_.push_back(v1); hudVerts_.push_back(v2);
    hudVerts_.push_back(v0); hudVerts_.push_back(v2); hudVerts_.push_back(v3);
}

void Renderer::pushRectOutline(float x, float y, float w, float h, float t, HudColor col) {
    pushRect(x, y, w, t, col);
    pushRect(x, y + h - t, w, t, col);
    pushRect(x, y + t, t, std::max(0.0f, h - 2.0f * t), col);
    pushRect(x + w - t, y + t, t, std::max(0.0f, h - 2.0f * t), col);
}

void Renderer::pushText(float x, float y, float scale, HudColor col, std::string_view text) {
    float cx = x;
    float gw = float(FontAtlasData::kGlyphW) * scale;
    float gh = float(FontAtlasData::kGlyphH) * scale;

    for (char ch : text) {
        if (ch == '\n') {
            cx = x;
            y += gh + 2.0f * scale;
            continue;
        }
        if (hudVerts_.size() + 6 > kMaxHudVerts) break;
        if (ch != ' ') {
            float u0, v0, u1, v1;
            fontAtlas_.glyphUV(ch, u0, v0, u1, v1);
            HudVertex a{ cx,      y,      u0, v0, col.r, col.g, col.b, col.a };
            HudVertex b{ cx + gw, y,      u1, v0, col.r, col.g, col.b, col.a };
            HudVertex c{ cx + gw, y + gh, u1, v1, col.r, col.g, col.b, col.a };
            HudVertex d{ cx,      y + gh, u0, v1, col.r, col.g, col.b, col.a };
            hudVerts_.push_back(a); hudVerts_.push_back(b); hudVerts_.push_back(c);
            hudVerts_.push_back(a); hudVerts_.push_back(c); hudVerts_.push_back(d);
        }
        cx += gw;
    }
}

float Renderer::measureText(float scale, std::string_view text) const {
    return float(text.size()) * float(FontAtlasData::kGlyphW) * scale;
}

void Renderer::uploadHudVertices(SDL_GPUCommandBuffer* cmd) {
    if (hudVerts_.empty()) return;
    SDL_GPUDevice* dev = gpu_->device();
    uint32_t byteSize = uint32_t(hudVerts_.size() * sizeof(HudVertex));

    void* ptr = SDL_MapGPUTransferBuffer(dev, hudTB_, true);
    if (!ptr) return;
    std::memcpy(ptr, hudVerts_.data(), byteSize);
    SDL_UnmapGPUTransferBuffer(dev, hudTB_);

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    if (!copy) { SDL_SubmitGPUCommandBuffer(cmd); return; }
    SDL_GPUTransferBufferLocation src{ hudTB_, 0 };
    SDL_GPUBufferRegion dst{ hudVbo_, 0, byteSize };
    SDL_UploadToGPUBuffer(copy, &src, &dst, true);
    SDL_EndGPUCopyPass(copy);
}

void Renderer::renderFrame(
    const Simulation& sim,
    const WorldRenderUniforms& worldU,
    bool drawSlice,
    const SliceDrawerRect& sliceRect,
    const SliceRenderUniforms& sliceU
) {
    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
    if (!cmd) return;

    SDL_GPUTexture* swapTex = nullptr;
    uint32_t swapW = 0, swapH = 0;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, gpu_->window(), &swapTex, &swapW, &swapH) || !swapTex) {
        SDL_SubmitGPUCommandBuffer(cmd);
        return;
    }

    // Upload dynamic HUD vertex batch before starting render pass
    uploadHudVertices(cmd);

    SDL_GPUColorTargetInfo colorTarget{};
    colorTarget.texture = swapTex;
    colorTarget.clear_color = { 0.02f, 0.04f, 0.07f, 1.0f };
    colorTarget.load_op = SDL_GPU_LOADOP_CLEAR;
    colorTarget.store_op = SDL_GPU_STOREOP_STORE;

    SDL_GPURenderPass* rpass = SDL_BeginGPURenderPass(cmd, &colorTarget, 1, nullptr);
    if (!rpass) { SDL_SubmitGPUCommandBuffer(cmd); return; }

    // ------------------------------------------------------------------
    // Layer A & B: Fullscreen wraparound world map + relief + clouds + decals
    // ------------------------------------------------------------------
    SDL_BindGPUGraphicsPipeline(rpass, pipeWorld_);
    SDL_GPUTextureSamplerBinding worldBindings[15]{
        { sim.crust(),       samplerLinearWrap_ },
        { sim.crust(),       samplerLinearWrap_ },
        { sim.province(),    samplerLinearWrap_ },
        { sim.tectonic(),    samplerWrap_ },
        { sim.mantle(),      samplerLinearWrap_ },
        { sim.atmo(),        samplerLinearWrap_ },
        { sim.atmo(),        samplerLinearWrap_ },
        { sim.climate(),     samplerLinearWrap_ },
        { sim.climate(),     samplerLinearWrap_ },
        { sim.ocean(),       samplerLinearWrap_ },
        { sim.cloud(),       samplerLinearWrap_ },
        { sim.normalBiome(), samplerLinearWrap_ },
        { sim.flora(),       samplerLinearWrap_ },
        { sim.hazard(),      samplerLinearWrap_ },
        { sim.hydro(),       samplerLinearWrap_ }
    };
    WorldRenderUniforms wu = worldU;
    wu.interpGeoAlpha = 1.0f;
    wu.interpWeatherAlpha = 1.0f;
    wu.globeFwd[3] = sim.fullWeatherEnabled() ? 1.0f : 0.0f;
    SDL_GPUBuffer* plateBuf = sim.plateBuffer();
    SDL_BindGPUFragmentSamplers(rpass, 0, worldBindings, 15);
    SDL_BindGPUFragmentStorageBuffers(rpass, 0, &plateBuf, 1);
    SDL_PushGPUFragmentUniformData(cmd, 0, &wu, sizeof(wu));
    SDL_DrawGPUPrimitives(rpass, 3, 1, 0, 0);

    // ------------------------------------------------------------------
    // Layer C: Live Crust Cross-Section Slice Drawer
    // ------------------------------------------------------------------
    if (drawSlice && sliceRect.w > 10.0f && sliceRect.h > 10.0f) {
        struct {
            float x, y, w, h;
            float vw, vh, p0, p1;
        } sliceVertU{ sliceRect.x, sliceRect.y, sliceRect.w, sliceRect.h, float(swapW), float(swapH), 0.0f, 0.0f };

        SDL_BindGPUGraphicsPipeline(rpass, pipeSlice_);
        SDL_GPUBuffer* sBuf = sim.sliceBuffer();
        SDL_BindGPUFragmentStorageBuffers(rpass, 0, &sBuf, 1);
        SDL_PushGPUVertexUniformData(cmd, 0, &sliceVertU, sizeof(sliceVertU));
        SDL_PushGPUFragmentUniformData(cmd, 0, &sliceU, sizeof(sliceU));
        SDL_DrawGPUPrimitives(rpass, 6, 1, 0, 0);
    }

    // ------------------------------------------------------------------
    // Layer D: Custom GPU HUD Pass (vector quads + embedded SDF/bitmap text)
    // ------------------------------------------------------------------
    if (!hudVerts_.empty()) {
        HudUniforms hudU{ float(swapW), float(swapH), 0.0f, 0.0f };
        SDL_GPUBufferBinding vboBind{ hudVbo_, 0 };
        SDL_GPUTextureSamplerBinding fontBind{ fontTex_, samplerLinearClamp_ };

        SDL_BindGPUGraphicsPipeline(rpass, pipeHud_);
        SDL_BindGPUVertexBuffers(rpass, 0, &vboBind, 1);
        SDL_BindGPUFragmentSamplers(rpass, 0, &fontBind, 1);
        SDL_PushGPUVertexUniformData(cmd, 0, &hudU, sizeof(hudU));
        SDL_DrawGPUPrimitives(rpass, uint32_t(hudVerts_.size()), 1, 0, 0);
    }

    SDL_EndGPURenderPass(rpass);
    SDL_SubmitGPUCommandBuffer(cmd);
}

void Renderer::renderHudOnly() {
    SDL_GPUDevice* dev = gpu_->device();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
    if (!cmd) return;

    SDL_GPUTexture* swapTex = nullptr;
    uint32_t swapW = 0, swapH = 0;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, gpu_->window(), &swapTex, &swapW, &swapH) || !swapTex) {
        SDL_SubmitGPUCommandBuffer(cmd);
        return;
    }

    uploadHudVertices(cmd);

    SDL_GPUColorTargetInfo colorTarget{};
    colorTarget.texture = swapTex;
    colorTarget.clear_color = { 0.024f, 0.043f, 0.067f, 1.0f };
    colorTarget.load_op = SDL_GPU_LOADOP_CLEAR;
    colorTarget.store_op = SDL_GPU_STOREOP_STORE;

    SDL_GPURenderPass* rpass = SDL_BeginGPURenderPass(cmd, &colorTarget, 1, nullptr);
    if (!rpass) { SDL_SubmitGPUCommandBuffer(cmd); return; }

    if (!hudVerts_.empty()) {
        HudUniforms hudU{ float(swapW), float(swapH), 0.0f, 0.0f };
        SDL_GPUBufferBinding vboBind{ hudVbo_, 0 };
        SDL_GPUTextureSamplerBinding fontBind{ fontTex_, samplerLinearClamp_ };

        SDL_BindGPUGraphicsPipeline(rpass, pipeHud_);
        SDL_BindGPUVertexBuffers(rpass, 0, &vboBind, 1);
        SDL_BindGPUFragmentSamplers(rpass, 0, &fontBind, 1);
        SDL_PushGPUVertexUniformData(cmd, 0, &hudU, sizeof(hudU));
        SDL_DrawGPUPrimitives(rpass, uint32_t(hudVerts_.size()), 1, 0, 0);
    }

    SDL_EndGPURenderPass(rpass);
    SDL_SubmitGPUCommandBuffer(cmd);
}

} // namespace lithos
