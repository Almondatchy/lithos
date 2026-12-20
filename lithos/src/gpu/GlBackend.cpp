#include "gpu/GlBackend.hpp"
#include "core/Snapshot.hpp"
#include "core/TectonicSolver.hpp"
#include "core/WorldBlueprint.hpp"
#include "gpu/GlShaders.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <random>

namespace lithos {

namespace {

// Pure OpenGL 4.3 Core 1-invocation cursor sampler (avoids GL 4.5 glGetTexSubImage)
constexpr const char* kCursorSampleComp = R"GLSL(#version 430 core
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;

layout(binding = 0) uniform sampler2D texHydro;
layout(binding = 1) uniform sampler2D texProvince;
layout(binding = 2) uniform sampler2D texOcean;

layout(binding = 0, rgba32f) uniform readonly image2D inCrust;
layout(binding = 1, rgba16f) uniform readonly image2D inTectonic;
layout(binding = 2, rgba16f) uniform readonly image2D inAtmo;
layout(binding = 3, rgba16f) uniform readonly image2D inClimate;
layout(binding = 4, rgba8)   uniform readonly image2D inCloud;
layout(binding = 5, rgba8)   uniform readonly image2D inNormalBiome;
layout(binding = 6, rgba16f) uniform readonly image2D inFlora;
layout(binding = 7, rgba16f) uniform readonly image2D inHazard;

layout(std430, binding = 2) writeonly buffer CursorOut {
    vec4 vals[11];
} outBuf;

layout(std140, binding = 0) uniform CursorCoord {
    ivec4 coord; // x, y, fullWeatherEnabled
} c;

void main() {
    ivec2 p = c.coord.xy;
    outBuf.vals[0]  = imageLoad(inCrust, p);
    outBuf.vals[1]  = imageLoad(inTectonic, p);
    outBuf.vals[2]  = imageLoad(inAtmo, p);
    outBuf.vals[3]  = imageLoad(inClimate, p);
    outBuf.vals[4]  = (c.coord.z > 0) ? imageLoad(inCloud, p) : vec4(0.0);
    vec4 nb = imageLoad(inNormalBiome, p);
    outBuf.vals[5]  = vec4(nb.x * 2.0 - 1.0, nb.y * 2.0 - 1.0, nb.z, round(nb.w * 255.0));
    outBuf.vals[6]  = imageLoad(inFlora, p);
    outBuf.vals[7]  = imageLoad(inHazard, p);
    outBuf.vals[8]  = texelFetch(texHydro, p, 0);
    outBuf.vals[9]  = texelFetch(texProvince, p, 0);
    outBuf.vals[10] = texelFetch(texOcean, p, 0);
}
)GLSL";

void hsvToRgbGl(float h, float s, float v, float& r, float& g, float& b) {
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

uint32_t divUpGl(uint32_t a, uint32_t b) {
    return (a + b - 1u) / b;
}

SimUniforms stampFullWeatherGl(SimUniforms u, bool fullWeather) {
    float base = (std::fmod(std::max(0.0f, u.isGlobe), 2.0f) >= 0.5f) ? 1.0f : 0.0f;
    u.isGlobe = base + (fullWeather ? 2.0f : 0.0f);
    return u;
}

float smoothstepGl(float e0, float e1, float x) {
    float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

GlBackend::~GlBackend() {
    shutdown();
}

bool GlBackend::tryCreateContext(const char* title, int width, int height, const char* videoDriverHint) {
    if (videoDriverHint) {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, videoDriverHint);
    } else {
        SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    }

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "[Lithos][GL] SDL_Init(VIDEO) failed (driver=%s): %s\n",
                     videoDriverHint ? videoDriverHint : "default", SDL_GetError());
        return false;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);

    SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE;
    window_ = SDL_CreateWindow(title, width, height, flags);
    if (!window_) {
        std::fprintf(stderr, "[Lithos][GL] SDL_CreateWindow failed (video=%s): %s\n",
                     SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "unknown", SDL_GetError());
        SDL_Quit();
        return false;
    }

    SDL_SyncWindow(window_);
    glCtx_ = SDL_GL_CreateContext(window_);
    if (!glCtx_) {
        std::fprintf(stderr, "[Lithos][GL] SDL_GL_CreateContext(4.3 Core) failed (video=%s): %s\n",
                     SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "unknown", SDL_GetError());
        SDL_DestroyWindow(window_);
        window_ = nullptr;
        SDL_Quit();
        return false;
    }

    SDL_GL_MakeCurrent(window_, glCtx_);
    if (!gl_.loadViaSdl()) {
        std::fprintf(stderr, "[Lithos][GL] Failed to load required OpenGL 4.3 functions.\n");
        SDL_GL_DestroyContext(glCtx_);
        glCtx_ = nullptr;
        SDL_DestroyWindow(window_);
        window_ = nullptr;
        SDL_Quit();
        return false;
    }

    if (!gl_.hasComputeSupport()) {
        const char* ver = reinterpret_cast<const char*>(gl_.GetString(gl::kVERSION));
        std::fprintf(stderr, "[Lithos][GL] Driver lacks OpenGL 4.3 Compute support (got: %s).\n",
                     ver ? ver : "unknown");
        SDL_GL_DestroyContext(glCtx_);
        glCtx_ = nullptr;
        SDL_DestroyWindow(window_);
        window_ = nullptr;
        SDL_Quit();
        return false;
    }

    return true;
}

bool GlBackend::initDevice(const char* title, int width, int height, bool fullscreen,
                           PresentModePref presentMode, bool /*enableValidation*/) {
    if (!tryCreateContext(title, width, height, nullptr)) {
        const char* curEnv = SDL_getenv("SDL_VIDEO_DRIVER");
        if (!curEnv || std::strcmp(curEnv, "x11") != 0) {
            std::fprintf(stderr, "[Lithos][GL] Retrying OpenGL 4.3 with SDL_VIDEO_DRIVER=x11...\n");
            if (!tryCreateContext(title, width, height, "x11")) {
                return false;
            }
        } else {
            return false;
        }
    }

    const char* rendererStr = reinterpret_cast<const char*>(gl_.GetString(gl::kRENDERER));
    const char* versionStr  = reinterpret_cast<const char*>(gl_.GetString(gl::kVERSION));
    driverName_ = std::string("GL 4.3 (") + (rendererStr ? rendererStr : "OpenGL") + ")";
    std::printf("[Lithos][GL] Initialized %s | %s | video=%s\n",
                rendererStr ? rendererStr : "OpenGL",
                versionStr ? versionStr : "4.3",
                SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "unknown");

    gl_.PixelStorei(gl::kPACK_ALIGNMENT, 1);
    gl_.PixelStorei(gl::kUNPACK_ALIGNMENT, 1);
    gl_.Disable(gl::kDEPTH_TEST);
    gl_.Disable(gl::kCULL_FACE);

    if (!compileAllPrograms()) {
        shutdown();
        return false;
    }

    // Shared VAOs and UBOs
    gl_.GenVertexArrays(1, &emptyVao_);
    gl_.GenVertexArrays(1, &hudVao_);
    gl_.GenBuffers(1, &hudVbo_);
    gl_.BindVertexArray(hudVao_);
    gl_.BindBuffer(gl::kARRAY_BUFFER, hudVbo_);
    gl_.BufferData(gl::kARRAY_BUFFER, gl::GLsizeiptr(kMaxHudVerts * sizeof(HudVertex)), nullptr, gl::kSTREAM_DRAW);
    gl_.EnableVertexAttribArray(0);
    gl_.VertexAttribPointer(0, 2, gl::kFLOAT, gl::kFALSE, sizeof(HudVertex), reinterpret_cast<const void*>(offsetof(HudVertex, x)));
    gl_.EnableVertexAttribArray(1);
    gl_.VertexAttribPointer(1, 2, gl::kFLOAT, gl::kFALSE, sizeof(HudVertex), reinterpret_cast<const void*>(offsetof(HudVertex, u)));
    gl_.EnableVertexAttribArray(2);
    gl_.VertexAttribPointer(2, 4, gl::kFLOAT, gl::kFALSE, sizeof(HudVertex), reinterpret_cast<const void*>(offsetof(HudVertex, r)));
    gl_.BindVertexArray(0);

    auto mkUbo = [&](gl::GLuint& buf, gl::GLsizeiptr sz) {
        gl_.GenBuffers(1, &buf);
        gl_.BindBuffer(gl::kUNIFORM_BUFFER, buf);
        gl_.BufferData(gl::kUNIFORM_BUFFER, sz, nullptr, gl::kDYNAMIC_DRAW);
    };
    mkUbo(simUbo_,       sizeof(SimUniforms));
    mkUbo(worldUbo_,     sizeof(WorldRenderUniforms));
    mkUbo(sliceVertUbo_, 32);
    mkUbo(sliceFragUbo_, sizeof(SliceRenderUniforms));
    mkUbo(hudUbo_,       sizeof(HudUniforms));
    mkUbo(cursorUbo_,    16);

    // Upload embedded font atlas
    fontAtlas_ = FontAtlasData::build();
    gl_.GenTextures(1, &fontTex_);
    gl_.BindTexture(gl::kTEXTURE_2D, fontTex_);
    gl_.TexStorage2D(gl::kTEXTURE_2D, 1, gl::kRGBA8, FontAtlasData::kAtlasW, FontAtlasData::kTexH);
    gl_.TexSubImage2D(gl::kTEXTURE_2D, 0, 0, 0, FontAtlasData::kAtlasW, FontAtlasData::kTexH,
                      gl::kRGBA, gl::kUNSIGNED_BYTE, fontAtlas_.pixels.data());
    gl_.TexParameteri(gl::kTEXTURE_2D, gl::kTEXTURE_MIN_FILTER, gl::kLINEAR);
    gl_.TexParameteri(gl::kTEXTURE_2D, gl::kTEXTURE_MAG_FILTER, gl::kLINEAR);
    gl_.TexParameteri(gl::kTEXTURE_2D, gl::kTEXTURE_WRAP_S, gl::kCLAMP_TO_EDGE);
    gl_.TexParameteri(gl::kTEXTURE_2D, gl::kTEXTURE_WRAP_T, gl::kCLAMP_TO_EDGE);

    setPresentMode(presentMode);
    if (fullscreen) {
        setFullscreen(true);
    }

    hudVerts_.reserve(8192);
    return true;
}

void GlBackend::shutdown() {
    tectonicWorker_.shutdown();
    if (glCtx_) {
        if (window_) SDL_GL_MakeCurrent(window_, glCtx_);
        if (gl_.Finish) gl_.Finish();

        releaseSimResources();

        auto delProg = [&](gl::GLuint& p) { if (p) { gl_.DeleteProgram(p); p = 0; } };
        delProg(progGenesis_);
        delProg(progBrush_);
        delProg(progTectonics_);
        delProg(progPlateHeal_);
        delProg(progIsostasy_);
        delProg(progProvinceRift_);
        delProg(progWeather_);
        delProg(progErosion_);
        delProg(progBioHazard_);
        delProg(progHydro_);
        delProg(progOcean_);
        delProg(progVitalsReduce_);
        delProg(progBiome_);
        delProg(progSliceSample_);
        delProg(progCursorSample_);
        delProg(progWorld_);
        delProg(progSlice_);
        delProg(progHud_);

        auto delBuf = [&](gl::GLuint& b) { if (b) { gl_.DeleteBuffers(1, &b); b = 0; } };
        delBuf(hudVbo_);
        delBuf(simUbo_);
        delBuf(worldUbo_);
        delBuf(sliceVertUbo_);
        delBuf(sliceFragUbo_);
        delBuf(hudUbo_);
        delBuf(cursorUbo_);

        if (fontTex_) { gl_.DeleteTextures(1, &fontTex_); fontTex_ = 0; }
        if (emptyVao_) { gl_.DeleteVertexArrays(1, &emptyVao_); emptyVao_ = 0; }
        if (hudVao_) { gl_.DeleteVertexArrays(1, &hudVao_); hudVao_ = 0; }

        SDL_GL_DestroyContext(glCtx_);
        glCtx_ = nullptr;
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
        SDL_Quit();
    }
    simInitialized_ = false;
}

void GlBackend::drawableSize(int& outW, int& outH) const {
    if (!window_) { outW = outH = 1; return; }
    SDL_GetWindowSizeInPixels(window_, &outW, &outH);
    outW = std::max(1, outW);
    outH = std::max(1, outH);
}

bool GlBackend::setFullscreen(bool fullscreen) {
    if (!window_) return false;
    return SDL_SetWindowFullscreen(window_, fullscreen);
}

PresentModePref GlBackend::setPresentMode(PresentModePref requested) {
    if (!glCtx_) return PresentModePref::VSync;
    int interval = 1;
    if (requested == PresentModePref::Immediate) interval = 0;
    else if (requested == PresentModePref::Mailbox) interval = -1;

    if (SDL_GL_SetSwapInterval(interval)) {
        presentMode_ = requested;
        return requested;
    }
    // Prefer VSync over uncapped Immediate when adaptive Mailbox (-1) is unsupported
    // to avoid flooding Wayland/NVIDIA flip queues or spiking GPU power.
    SDL_GL_SetSwapInterval(1);
    presentMode_ = PresentModePref::VSync;
    return PresentModePref::VSync;
}

gl::GLuint GlBackend::compileStage(gl::GLenum type, const char* src, const char* label) {
    gl::GLuint sh = gl_.CreateShader(type);
    gl_.ShaderSource(sh, 1, &src, nullptr);
    gl_.CompileShader(sh);
    gl::GLint ok = 0;
    gl_.GetShaderiv(sh, gl::kCOMPILE_STATUS, &ok);
    if (!ok) {
        gl::GLint len = 0;
        gl_.GetShaderiv(sh, gl::kINFO_LOG_LENGTH, &len);
        std::string log(size_t(std::max(1, len)), '\0');
        gl_.GetShaderInfoLog(sh, len, nullptr, log.data());
        std::fprintf(stderr, "[Lithos][GL] Shader compile failed (%s):\n%s\n", label, log.c_str());
        gl_.DeleteShader(sh);
        return 0;
    }
    return sh;
}

gl::GLuint GlBackend::linkCompute(const char* src, const char* label) {
    gl::GLuint cs = compileStage(gl::kCOMPUTE_SHADER, src, label);
    if (!cs) return 0;
    gl::GLuint prog = gl_.CreateProgram();
    gl_.AttachShader(prog, cs);
    gl_.LinkProgram(prog);
    gl_.DeleteShader(cs);
    gl::GLint ok = 0;
    gl_.GetProgramiv(prog, gl::kLINK_STATUS, &ok);
    if (!ok) {
        gl::GLint len = 0;
        gl_.GetProgramiv(prog, gl::kINFO_LOG_LENGTH, &len);
        std::string log(size_t(std::max(1, len)), '\0');
        gl_.GetProgramInfoLog(prog, len, nullptr, log.data());
        std::fprintf(stderr, "[Lithos][GL] Compute link failed (%s):\n%s\n", label, log.c_str());
        gl_.DeleteProgram(prog);
        return 0;
    }
    return prog;
}

gl::GLuint GlBackend::linkGraphics(const char* vsSrc, const char* fsSrc, const char* label) {
    gl::GLuint vs = compileStage(gl::kVERTEX_SHADER, vsSrc, label);
    gl::GLuint fs = compileStage(gl::kFRAGMENT_SHADER, fsSrc, label);
    if (!vs || !fs) {
        if (vs) gl_.DeleteShader(vs);
        if (fs) gl_.DeleteShader(fs);
        return 0;
    }
    gl::GLuint prog = gl_.CreateProgram();
    gl_.AttachShader(prog, vs);
    gl_.AttachShader(prog, fs);
    gl_.LinkProgram(prog);
    gl_.DeleteShader(vs);
    gl_.DeleteShader(fs);
    gl::GLint ok = 0;
    gl_.GetProgramiv(prog, gl::kLINK_STATUS, &ok);
    if (!ok) {
        gl::GLint len = 0;
        gl_.GetProgramiv(prog, gl::kINFO_LOG_LENGTH, &len);
        std::string log(size_t(std::max(1, len)), '\0');
        gl_.GetProgramInfoLog(prog, len, nullptr, log.data());
        std::fprintf(stderr, "[Lithos][GL] Graphics link failed (%s):\n%s\n", label, log.c_str());
        gl_.DeleteProgram(prog);
        return 0;
    }
    return prog;
}

bool GlBackend::compileAllPrograms() {
    using namespace gl::shaders;
    progGenesis_      = linkCompute(kGenesisComp, "genesis.comp");
    progBrush_        = linkCompute(kBrushComp, "brush.comp");
    progTectonics_    = linkCompute(kTectonicsComp, "tectonics.comp");
    progPlateHeal_    = linkCompute(kPlateHealComp, "plate_heal.comp");
    progIsostasy_     = linkCompute(kIsostasyComp, "isostasy_volcanism.comp");
    progProvinceRift_ = linkCompute(kProvinceRiftComp, "province_rift.comp");
    progWeather_      = linkCompute(kWeatherComp, "weather_climate.comp");
    progErosion_      = linkCompute(kErosionComp, "erosion_hydro.comp");
    progBioHazard_    = linkCompute(kBioHazardComp, "bio_hazard.comp");
    progHydro_        = linkCompute(kHydroComp, "hydro_river.comp");
    progOcean_        = linkCompute(kOceanComp, "ocean_currents.comp");
    progVitalsReduce_ = linkCompute(kVitalsReduceComp, "vitals_reduce.comp");
    progBiome_        = linkCompute(kBiomeComp, "biome_relief.comp");
    progSliceSample_  = linkCompute(kSliceSampleComp, "slice_sample.comp");
    progCursorSample_ = linkCompute(kCursorSampleComp, "cursor_sample.comp");
    progWorld_        = linkGraphics(kWorldVert, kWorldFrag, "world");
    progSlice_        = linkGraphics(kSliceVert, kSliceFrag, "slice");
    progHud_          = linkGraphics(kHudVert, kHudFrag, "hud");

    return progGenesis_ && progBrush_ && progTectonics_ && progPlateHeal_ && progIsostasy_ &&
           progProvinceRift_ && progWeather_ && progErosion_ && progBioHazard_ && progHydro_ &&
           progOcean_ && progVitalsReduce_ && progBiome_ && progSliceSample_ &&
           progCursorSample_ && progWorld_ && progSlice_ && progHud_;
}

gl::GLuint GlBackend::createTex2D(uint32_t w, uint32_t h, gl::GLenum internalFmt, bool wrapRepeat, bool linearFilter) const {
    gl::GLuint tex = 0;
    gl_.GenTextures(1, &tex);
    gl_.BindTexture(gl::kTEXTURE_2D, tex);
    gl_.TexStorage2D(gl::kTEXTURE_2D, 1, internalFmt, gl::GLsizei(w), gl::GLsizei(h));
    gl::GLint filter = linearFilter ? gl::kLINEAR : gl::kNEAREST;
    gl_.TexParameteri(gl::kTEXTURE_2D, gl::kTEXTURE_MIN_FILTER, filter);
    gl_.TexParameteri(gl::kTEXTURE_2D, gl::kTEXTURE_MAG_FILTER, filter);
    gl_.TexParameteri(gl::kTEXTURE_2D, gl::kTEXTURE_WRAP_S, wrapRepeat ? gl::kREPEAT : gl::kCLAMP_TO_EDGE);
    gl_.TexParameteri(gl::kTEXTURE_2D, gl::kTEXTURE_WRAP_T, gl::kCLAMP_TO_EDGE);
    return tex;
}

void GlBackend::setWorldBlueprint(const WorldBlueprint* blueprint) {
    blueprint_ = blueprint;
}

void GlBackend::uploadBlueprintTexture() {
    if (!blueprintTex_) {
        blueprintTex_ = createTex2D(kBlueprintW, kBlueprintH * 3u, gl::kRGBA8, true, false);
    }
    if (!blueprint_ || !blueprint_->active) return;
    if (uploadedBpVersion_ == blueprint_->version) return;
    std::vector<uint8_t> rgba;
    blueprint_->packRgba8Stacked(rgba);
    gl_.BindTexture(gl::kTEXTURE_2D, blueprintTex_);
    gl_.TexSubImage2D(gl::kTEXTURE_2D, 0, 0, 0, gl::GLsizei(kBlueprintW), gl::GLsizei(kBlueprintH * 3u),
                      gl::kRGBA, gl::kUNSIGNED_BYTE, rgba.data());
    uploadedBpVersion_ = blueprint_->version;
}

void GlBackend::setFullWeatherEnabled(bool enabled) {
    if (fullWeatherEnabled_ == enabled) return;
    fullWeatherEnabled_ = enabled;
    ensureCloudResources();
}

void GlBackend::ensureCloudResources() {
    if (!glCtx_ || !tex_.crust) return;
    if (tex_.cloudAllocatedFull == fullWeatherEnabled_) return;
    if (gl_.Finish) gl_.Finish();

    while (gl_.GetError() != 0) {}
    const uint32_t cw = fullWeatherEnabled_ ? gridW_ : 1u;
    const uint32_t ch = fullWeatherEnabled_ ? gridH_ : 1u;
    gl::GLuint newCloud = createTex2D(cw, ch, gl::kRGBA8, true, true);
    gl::GLuint newScratch8 = createTex2D(cw, ch, gl::kRGBA8, true, true);
    if (gl_.GetError() != 0 || !newCloud || !newScratch8) {
        if (newCloud) gl_.DeleteTextures(1, &newCloud);
        if (newScratch8) gl_.DeleteTextures(1, &newScratch8);
        return;
    }

    if (tex_.cloud) gl_.DeleteTextures(1, &tex_.cloud);
    if (tex_.scratch8) gl_.DeleteTextures(1, &tex_.scratch8);
    tex_.cloud = newCloud;
    tex_.scratch8 = newScratch8;
    tex_.cloudAllocatedFull = fullWeatherEnabled_;

    if (!fullWeatherEnabled_) {
        static const uint8_t kZero4[4]{ 0, 0, 0, 0 };
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.cloud);
        gl_.TexSubImage2D(gl::kTEXTURE_2D, 0, 0, 0, 1, 1, gl::kRGBA, gl::kUNSIGNED_BYTE, kZero4);
    }
}

bool GlBackend::createTexPool(uint32_t w, uint32_t h, bool fullWeather, GlTexPool& p) const {
    while (gl_.GetError() != 0) {}
    const uint32_t cw = fullWeather ? w : 1u;
    const uint32_t ch = fullWeather ? h : 1u;

    // Hardware linear filtering on continuous fields; keep tectonic NEAREST so discrete plate IDs never bleed.
    p.crust       = createTex2D(w,  h,  gl::kRGBA32F, true, true);
    p.tectonic    = createTex2D(w,  h,  gl::kRGBA16F, true, false);
    p.mantle      = createTex2D(w,  h,  gl::kRGBA16F, true, true);
    p.atmo        = createTex2D(w,  h,  gl::kRGBA16F, true, true);
    p.climate     = createTex2D(w,  h,  gl::kRGBA16F, true, true);
    p.cloud       = createTex2D(cw, ch, gl::kRGBA8,   true, true);
    p.flora       = createTex2D(w,  h,  gl::kRGBA16F, true, true);
    p.hazard      = createTex2D(w,  h,  gl::kRGBA16F, true, true);
    p.hydro       = createTex2D(w,  h,  gl::kRGBA16F, true, true);
    p.province    = createTex2D(w,  h,  gl::kRGBA16F, true, true);
    p.ocean       = createTex2D(w,  h,  gl::kRGBA16F, true, true);
    p.normalBiome = createTex2D(w,  h,  gl::kRGBA8,   true, true);

    p.scratch32   = createTex2D(w,  h,  gl::kRGBA32F, true, true);
    p.scratch16A  = createTex2D(w,  h,  gl::kRGBA16F, true, true);
    p.scratch16B  = createTex2D(w,  h,  gl::kRGBA16F, true, true);
    p.scratch8    = createTex2D(cw, ch, gl::kRGBA8,   true, true);
    p.cloudAllocatedFull = fullWeather;

    const bool ok = (gl_.GetError() == 0) &&
                    p.crust && p.tectonic && p.mantle && p.atmo && p.climate && p.cloud &&
                    p.flora && p.hazard && p.hydro && p.province && p.ocean && p.normalBiome &&
                    p.scratch32 && p.scratch16A && p.scratch16B && p.scratch8;
    if (ok && !fullWeather) {
        static const uint8_t kZero4[4]{ 0, 0, 0, 0 };
        gl_.BindTexture(gl::kTEXTURE_2D, p.cloud);
        gl_.TexSubImage2D(gl::kTEXTURE_2D, 0, 0, 0, 1, 1, gl::kRGBA, gl::kUNSIGNED_BYTE, kZero4);
    }
    return ok;
}

void GlBackend::releaseTexPool(GlTexPool& p) const {
    auto delTex = [&](gl::GLuint& t) { if (t) { gl_.DeleteTextures(1, &t); t = 0; } };
    delTex(p.crust);
    delTex(p.tectonic);
    delTex(p.mantle);
    delTex(p.atmo);
    delTex(p.climate);
    delTex(p.cloud);
    delTex(p.flora);
    delTex(p.hazard);
    delTex(p.hydro);
    delTex(p.province);
    delTex(p.ocean);
    delTex(p.normalBiome);
    delTex(p.scratch32);
    delTex(p.scratch16A);
    delTex(p.scratch16B);
    delTex(p.scratch8);
    p.cloudAllocatedFull = false;
}

bool GlBackend::createSharedBuffers() {
    blueprintTex_ = createTex2D(kBlueprintW, kBlueprintH * 3u, gl::kRGBA8, true, false);
    uploadedBpVersion_ = 0;

    gl_.GenBuffers(1, &plateSsbo_);
    gl_.BindBuffer(gl::kSHADER_STORAGE_BUFFER, plateSsbo_);
    gl_.BufferData(gl::kSHADER_STORAGE_BUFFER, gl::GLsizeiptr(kMaxPlates * sizeof(GpuPlate)), nullptr, gl::kDYNAMIC_DRAW);

    gl_.GenBuffers(1, &sliceSsbo_);
    gl_.BindBuffer(gl::kSHADER_STORAGE_BUFFER, sliceSsbo_);
    gl_.BufferData(gl::kSHADER_STORAGE_BUFFER, gl::GLsizeiptr(kSliceSamples * sizeof(GpuSliceColumn)), nullptr, gl::kDYNAMIC_DRAW);

    for (int i = 0; i < 2; ++i) {
        gl_.GenBuffers(1, &cursorSsbo_[i]);
        gl_.BindBuffer(gl::kSHADER_STORAGE_BUFFER, cursorSsbo_[i]);
        gl_.BufferData(gl::kSHADER_STORAGE_BUFFER, gl::GLsizeiptr(11 * 16), nullptr, gl::kDYNAMIC_DRAW);
        cursorFence_[i] = nullptr;
        cursorPending_[i] = false;

        gl_.GenBuffers(1, &vitalsSsbo_[i]);
        gl_.BindBuffer(gl::kSHADER_STORAGE_BUFFER, vitalsSsbo_[i]);
        gl_.BufferData(gl::kSHADER_STORAGE_BUFFER, gl::GLsizeiptr(3 * 16), nullptr, gl::kDYNAMIC_DRAW);
        vitalsFence_[i] = nullptr;
        vitalsPending_[i] = false;
    }
    cursorSlot_ = 0;
    vitalsSlot_ = 0;
    vitals_ = PlanetVitals{};

    return blueprintTex_ && plateSsbo_ && sliceSsbo_ &&
           cursorSsbo_[0] && cursorSsbo_[1] && vitalsSsbo_[0] && vitalsSsbo_[1];
}

void GlBackend::releaseSharedBuffers() {
    if (blueprintTex_) { gl_.DeleteTextures(1, &blueprintTex_); blueprintTex_ = 0; }
    uploadedBpVersion_ = 0;

    auto delBuf = [&](gl::GLuint& b) { if (b) { gl_.DeleteBuffers(1, &b); b = 0; } };
    delBuf(plateSsbo_);
    delBuf(sliceSsbo_);
    for (int i = 0; i < 2; ++i) {
        if (cursorFence_[i] && gl_.DeleteSync) gl_.DeleteSync(cursorFence_[i]);
        cursorFence_[i] = nullptr;
        cursorPending_[i] = false;
        delBuf(cursorSsbo_[i]);

        if (vitalsFence_[i] && gl_.DeleteSync) gl_.DeleteSync(vitalsFence_[i]);
        vitalsFence_[i] = nullptr;
        vitalsPending_[i] = false;
        delBuf(vitalsSsbo_[i]);
    }
}

bool GlBackend::createSimResources() {
    if (!createTexPool(gridW_, gridH_, fullWeatherEnabled_, tex_)) {
        releaseTexPool(tex_);
        return false;
    }
    if (!createSharedBuffers()) {
        releaseSharedBuffers();
        releaseTexPool(tex_);
        return false;
    }
    return true;
}

void GlBackend::releaseSimResources() {
    releaseTexPool(tex_);
    releaseSharedBuffers();
}

void GlBackend::computeBarrier(gl::GLbitfield bits) const {
    gl_.MemoryBarrier(bits);
}

void GlBackend::uploadSimUniforms(const SimUniforms& u) const {
    gl_.BindBuffer(gl::kUNIFORM_BUFFER, simUbo_);
    gl_.BufferSubData(gl::kUNIFORM_BUFFER, 0, sizeof(SimUniforms), &u);
    gl_.BindBufferBase(gl::kUNIFORM_BUFFER, 0, simUbo_);
}

void GlBackend::generatePlatesCpu(uint32_t seed) {
    std::mt19937 rng(seed ^ 0xA5A53C3Cu);
    std::uniform_real_distribution<float> dist01(0.0f, 1.0f);
    std::uniform_int_distribution<uint32_t> distCount(12, 16);

    numPlates_ = distCount(rng);
    plates_.assign(kMaxPlates, GpuPlate{});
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
        hsvToRgbGl(hue, continental ? 0.46f : 0.52f, continental ? 0.72f : 0.52f, p.colorR, p.colorG, p.colorB);
    }

    gl_.BindBuffer(gl::kSHADER_STORAGE_BUFFER, plateSsbo_);
    gl_.BufferSubData(gl::kSHADER_STORAGE_BUFFER, 0, gl::GLsizeiptr(kMaxPlates * sizeof(GpuPlate)), plates_.data());
}

bool GlBackend::initSim(uint32_t gridW, uint32_t gridH, uint32_t seed) {
    gridW_ = gridW;
    gridH_ = gridH;
    if (!createSimResources()) return false;
    tectonicWorker_.start();
    ClimateParams defaultClimate{};
    regenerate(seed, defaultClimate);
    simInitialized_ = true;
    return true;
}

bool GlBackend::resize(uint32_t gridW, uint32_t gridH, uint32_t seed, const ClimateParams& climate) {
    if (!glCtx_) return false;
    if (gl_.Finish) gl_.Finish();
    tectonicWorker_.invalidate();

    for (int i = 0; i < 2; ++i) {
        if (cursorFence_[i] && gl_.DeleteSync) gl_.DeleteSync(cursorFence_[i]);
        cursorFence_[i] = nullptr;
        cursorPending_[i] = false;
        if (vitalsFence_[i] && gl_.DeleteSync) gl_.DeleteSync(vitalsFence_[i]);
        vitalsFence_[i] = nullptr;
        vitalsPending_[i] = false;
    }
    telemetry_.valid = false;
    vitals_.valid = false;

    const uint32_t prevW = gridW_;
    const uint32_t prevH = gridH_;
    const uint64_t prevPx = uint64_t(prevW) * uint64_t(prevH);

    // Safe OOM rollback:
    // - At <= 2K, pre-allocate nextPool before releasing live pool so OOM keeps the current world intact.
    // - Above 2K (e.g. 4K -> 8K), release first to stay inside VRAM budget, and restore prevW x prevH on OOM.
    if (prevPx <= 2048ull * 1024ull && tex_.crust != 0) {
        GlTexPool nextPool{};
        if (!createTexPool(gridW, gridH, fullWeatherEnabled_, nextPool)) {
            releaseTexPool(nextPool);
            std::fprintf(stderr, "[Lithos][GL] Resize to %ux%u failed (keeping %ux%u).\n",
                         gridW, gridH, prevW, prevH);
            return false;
        }
        releaseTexPool(tex_);
        tex_ = nextPool;
        gridW_ = gridW;
        gridH_ = gridH;
        regenerate(seed, climate);
        simInitialized_ = true;
        return true;
    }

    releaseTexPool(tex_);
    if (!createTexPool(gridW, gridH, fullWeatherEnabled_, tex_)) {
        releaseTexPool(tex_);
        std::fprintf(stderr, "[Lithos][GL] Resize to %ux%u failed; restoring %ux%u.\n",
                     gridW, gridH, prevW, prevH);
        if (createTexPool(prevW, prevH, fullWeatherEnabled_, tex_)) {
            gridW_ = prevW;
            gridH_ = prevH;
            regenerate(seed, climate);
        } else {
            simInitialized_ = false;
        }
        return false;
    }

    gridW_ = gridW;
    gridH_ = gridH;
    regenerate(seed, climate);
    simInitialized_ = true;
    return true;
}

void GlBackend::regenerate(uint32_t seed, const ClimateParams& climate) {
    tectonicWorker_.invalidate();
    ensureCloudResources();
    worldSeed_ = seed;
    splitAccumMa_ = 0.0f;
    splitCount_ = 0;
    platePhase_.assign(kMaxPlates, 0.0f);
    const bool useBp = (blueprint_ != nullptr && blueprint_->active && blueprint_->numPlates() > 0);
    if (useBp) {
        numPlates_ = std::min(blueprint_->numPlates(), kMaxPlates);
        plates_.assign(kMaxPlates, GpuPlate{});
        for (uint32_t i = 0; i < numPlates_; ++i) {
            plates_[i] = blueprint_->plates()[i];
        }
        gl_.BindBuffer(gl::kSHADER_STORAGE_BUFFER, plateSsbo_);
        gl_.BufferSubData(gl::kSHADER_STORAGE_BUFFER, 0, gl::GLsizeiptr(kMaxPlates * sizeof(GpuPlate)), plates_.data());
        uploadBlueprintTexture();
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
    u.autoDisasters = useBp ? 1.0f : 0.0f; // extra.y => useBlueprint in genesis.comp
    u.isGlobe = fullWeatherEnabled_ ? 2.0f : 0.0f;

    uploadSimUniforms(u);
    gl_.UseProgram(progGenesis_);
    gl_.ActiveTexture(gl::kTEXTURE0);
    gl_.BindTexture(gl::kTEXTURE_2D, blueprintTex_);
    gl_.BindBufferBase(gl::kSHADER_STORAGE_BUFFER, 0, plateSsbo_);

    gl_.BindImageTexture(0, tex_.crust,    0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA32F);
    gl_.BindImageTexture(1, tex_.tectonic, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(2, tex_.mantle,   0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(3, tex_.atmo,     0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(4, tex_.climate,  0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(5, tex_.cloud,    0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA8);
    gl_.BindImageTexture(6, tex_.flora,    0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(7, tex_.hazard,   0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
    computeBarrier();

    lastSeaLevelOffset_ = climate.seaLevelOffset;
    refreshVisualCache(u);

    // Seed hydro from initial climate/crust (dtWeather == 0 => seed mode)
    {
        SimUniforms seedHydroU = stampFullWeatherGl(u, fullWeatherEnabled_);
        seedHydroU.dtWeather = 0.0f;
        uploadSimUniforms(seedHydroU);
        gl_.UseProgram(progHydro_);
        gl_.ActiveTexture(gl::kTEXTURE0);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.crust);
        gl_.ActiveTexture(gl::kTEXTURE0 + 1);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.atmo);
        gl_.ActiveTexture(gl::kTEXTURE0 + 2);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.climate);
        gl_.ActiveTexture(gl::kTEXTURE0 + 3);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.hazard);
        gl_.ActiveTexture(gl::kTEXTURE0 + 4);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.normalBiome);
        gl_.BindImageTexture(0, tex_.hydro,      0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
        gl_.BindImageTexture(1, tex_.scratch16A, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
        gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
        computeBarrier();
        std::swap(tex_.hydro, tex_.scratch16A);
    }

    seedProvinceAndOcean(u, true, true);
    refreshVisualCache(u);
    updateSliceSample(u);
    requestPlanetVitals();
}

void GlBackend::seedProvinceAndOcean(const SimUniforms& u, bool seedProvince, bool seedOcean) {
    if (seedProvince) {
        SimUniforms spU = stampFullWeatherGl(u, fullWeatherEnabled_);
        spU.dtGeo = -1.0f;
        spU.dtWeather = 0.0f;
        spU.autoDisasters = (blueprint_ != nullptr && blueprint_->active && blueprint_->hasProvinceDetail()) ? 1.0f : 0.0f;
        uploadSimUniforms(spU);
        gl_.UseProgram(progProvinceRift_);
        gl_.ActiveTexture(gl::kTEXTURE0);
        gl_.BindTexture(gl::kTEXTURE_2D, blueprintTex_);
        gl_.ActiveTexture(gl::kTEXTURE0 + 1);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.climate);

        gl_.BindImageTexture(0, tex_.crust,    0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA32F);
        gl_.BindImageTexture(1, tex_.tectonic, 0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
        gl_.BindImageTexture(2, tex_.mantle,   0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
        gl_.BindImageTexture(3, tex_.province, 0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
        gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
        computeBarrier();
    }

    if (seedOcean) {
        SimUniforms soU = stampFullWeatherGl(u, fullWeatherEnabled_);
        soU.dtGeo = 0.0f;
        soU.dtWeather = 0.0f;
        uploadSimUniforms(soU);
        gl_.UseProgram(progOcean_);
        gl_.ActiveTexture(gl::kTEXTURE0);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.crust);
        gl_.ActiveTexture(gl::kTEXTURE0 + 1);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.atmo);
        gl_.ActiveTexture(gl::kTEXTURE0 + 2);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.normalBiome);
        gl_.BindImageTexture(0, tex_.ocean,      0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
        gl_.BindImageTexture(1, tex_.scratch16A, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
        gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
        computeBarrier();
        std::swap(tex_.ocean, tex_.scratch16A);
    }
}

void GlBackend::applyBrushPass(const SimUniforms& uniforms) {
    uint32_t tool = uint32_t(unpackBrushTool(uniforms.brushTool));
    if (!uniforms.brushActive || tool == 0u) return;

    SimUniforms bu = stampFullWeatherGl(uniforms, fullWeatherEnabled_);
    if (tool >= 16u && tool <= 18u) {
        bu.dtGeo = 0.0f;
        uploadSimUniforms(bu);
        gl_.UseProgram(progProvinceRift_);
        gl_.ActiveTexture(gl::kTEXTURE0);
        gl_.BindTexture(gl::kTEXTURE_2D, blueprintTex_);
        gl_.ActiveTexture(gl::kTEXTURE0 + 1);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.climate);
        gl_.BindImageTexture(0, tex_.crust,    0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA32F);
        gl_.BindImageTexture(1, tex_.tectonic, 0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
        gl_.BindImageTexture(2, tex_.mantle,   0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
        gl_.BindImageTexture(3, tex_.province, 0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
        gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
        computeBarrier();
        return;
    }

    uploadSimUniforms(bu);
    gl_.UseProgram(progBrush_);
    gl_.BindImageTexture(0, tex_.crust,    0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA32F);
    gl_.BindImageTexture(1, tex_.tectonic, 0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
    gl_.BindImageTexture(2, tex_.mantle,   0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
    gl_.BindImageTexture(3, tex_.atmo,     0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
    gl_.BindImageTexture(4, tex_.climate,  0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
    gl_.BindImageTexture(5, tex_.cloud,    0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA8);
    gl_.BindImageTexture(6, tex_.flora,    0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
    gl_.BindImageTexture(7, tex_.hazard,   0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
    gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
    computeBarrier();
}

void GlBackend::stepGeoPass(const SimUniforms& uniforms) {
    SimUniforms gu = stampFullWeatherGl(uniforms, fullWeatherEnabled_);
    TectonicStepPlan plan = tectonicWorker_.acquirePlan(
        plates_, numPlates_, gridH_, gu.dtGeo, gu.tectonicScale,
        splitAccumMa_, splitCount_, worldSeed_);
    if (plan.platesDirty && !plates_.empty()) {
        gl_.BindBuffer(gl::kSHADER_STORAGE_BUFFER, plateSsbo_);
        gl_.BufferSubData(gl::kSHADER_STORAGE_BUFFER, 0, gl::GLsizeiptr(kMaxPlates * sizeof(GpuPlate)), plates_.data());
    }

    for (uint32_t sub = 0; sub < plan.substeps; ++sub) {
        SimUniforms stepU = gu;
        stepU.numPlates = numPlates_;
        if (gu.dtGeo > 1e-6f && plan.substeps > 1u) {
            stepU.dtGeo = plan.subDtGeo;
        }
        if (sub == 0u && plan.split.active) {
            applyTectonicSplitUniforms(stepU, plan.split, numPlates_);
        }
        uploadSimUniforms(stepU);

        // Stage 1: Spherical tectonics advection -> writes into shared scratches
        gl_.UseProgram(progTectonics_);
        gl_.BindBufferBase(gl::kSHADER_STORAGE_BUFFER, 0, plateSsbo_);
        gl_.BindImageTexture(0, tex_.crust,      0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA32F);
        gl_.BindImageTexture(1, tex_.tectonic,   0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
        gl_.BindImageTexture(2, tex_.mantle,     0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
        gl_.BindImageTexture(3, tex_.scratch32,  0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA32F);
        gl_.BindImageTexture(4, tex_.scratch16A, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
        gl_.BindImageTexture(5, tex_.scratch16B, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
        gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
        computeBarrier();

        // Stage 1B: 3x3 majority-vote plate-ID heal writing directly back to live tectonic/crust/mantle
        gl_.UseProgram(progPlateHeal_);
        gl_.BindImageTexture(0, tex_.scratch16A, 0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
        gl_.BindImageTexture(1, tex_.scratch32,  0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA32F);
        gl_.BindImageTexture(2, tex_.scratch16B, 0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
        gl_.BindImageTexture(3, tex_.tectonic,   0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
        gl_.BindImageTexture(4, tex_.crust,      0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA32F);
        gl_.BindImageTexture(5, tex_.mantle,     0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
        gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
        computeBarrier();
    }

    uploadSimUniforms(gu);

    // Stage 2: Isostasy & Volcanism (outCrust = scratch32, ioTectonic in-place READ_WRITE)
    gl_.UseProgram(progIsostasy_);
    gl_.BindImageTexture(0, tex_.crust,     0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA32F);
    gl_.BindImageTexture(1, tex_.mantle,    0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
    gl_.BindImageTexture(2, tex_.scratch32, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA32F);
    gl_.BindImageTexture(3, tex_.tectonic,  0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
    gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
    computeBarrier();
    std::swap(tex_.crust, tex_.scratch32);

    // Stage 2B: Volcanic Arcs, Continental Rifting -> Proto-Ocean Birth, & LIP Weathering (in-place)
    if (gu.dtGeo * gu.tectonicScale > 1e-6f) {
        gl_.UseProgram(progProvinceRift_);
        gl_.ActiveTexture(gl::kTEXTURE0);
        gl_.BindTexture(gl::kTEXTURE_2D, blueprintTex_);
        gl_.ActiveTexture(gl::kTEXTURE0 + 1);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.climate);
        gl_.BindImageTexture(0, tex_.crust,    0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA32F);
        gl_.BindImageTexture(1, tex_.tectonic, 0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
        gl_.BindImageTexture(2, tex_.mantle,   0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
        gl_.BindImageTexture(3, tex_.province, 0, gl::kFALSE, 0, gl::kREAD_WRITE, gl::kRGBA16F);
        gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
        computeBarrier();
    }

    // Stage 3: Erosion & Glacial balance (outCrust = scratch32, outClimate = scratch16A)
    gl_.UseProgram(progErosion_);
    gl_.BindImageTexture(0, tex_.crust,      0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA32F);
    gl_.BindImageTexture(1, tex_.climate,    0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
    gl_.BindImageTexture(2, tex_.scratch32,  0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA32F);
    gl_.BindImageTexture(3, tex_.scratch16A, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
    computeBarrier();
    std::swap(tex_.crust, tex_.scratch32);
    std::swap(tex_.climate, tex_.scratch16A);

    tectonicWorker_.schedulePrefetch(
        plates_, numPlates_, gridH_, gu.dtGeo, gu.tectonicScale,
        splitAccumMa_, splitCount_, worldSeed_);
}

void GlBackend::stepWeatherPass(const SimUniforms& uniforms) {
    SimUniforms wu = stampFullWeatherGl(uniforms, fullWeatherEnabled_);
    lastSeaLevelOffset_ = wu.seaLevelOffset;
    uploadSimUniforms(wu);

    // Stage 1: Atmospheric circulation & 3-layer cloud deck
    gl_.UseProgram(progWeather_);
    gl_.ActiveTexture(gl::kTEXTURE0);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.flora);
    gl_.ActiveTexture(gl::kTEXTURE0 + 1);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.hazard);
    gl_.ActiveTexture(gl::kTEXTURE0 + 2);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.normalBiome);
    gl_.ActiveTexture(gl::kTEXTURE0 + 3);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.province);
    gl_.ActiveTexture(gl::kTEXTURE0 + 4);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.ocean);
    gl_.BindImageTexture(0, tex_.crust,      0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA32F);
    gl_.BindImageTexture(1, tex_.tectonic,   0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
    gl_.BindImageTexture(2, tex_.atmo,       0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
    gl_.BindImageTexture(3, tex_.climate,    0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
    gl_.BindImageTexture(4, tex_.cloud,      0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA8);
    gl_.BindImageTexture(5, tex_.scratch16A, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(6, tex_.scratch16B, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(7, tex_.scratch8,   0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA8);
    gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
    computeBarrier();
    std::swap(tex_.atmo, tex_.scratch16A);
    std::swap(tex_.climate, tex_.scratch16B);
    if (fullWeatherEnabled_) {
        std::swap(tex_.cloud, tex_.scratch8);
    }

    // Stage 2: Fast river & ice update
    SimUniforms hydroU = wu;
    hydroU.dtGeo = 0.0f;
    uploadSimUniforms(hydroU);
    gl_.UseProgram(progErosion_);
    gl_.BindImageTexture(0, tex_.crust,      0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA32F);
    gl_.BindImageTexture(1, tex_.climate,    0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
    gl_.BindImageTexture(2, tex_.scratch32,  0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA32F);
    gl_.BindImageTexture(3, tex_.scratch16A, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
    computeBarrier();
    std::swap(tex_.crust, tex_.scratch32);
    std::swap(tex_.climate, tex_.scratch16A);

    // Stage 3: Dynamic greenery, ash plumes, scars & disasters
    uploadSimUniforms(wu);
    gl_.UseProgram(progBioHazard_);
    gl_.ActiveTexture(gl::kTEXTURE0);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.crust);
    gl_.ActiveTexture(gl::kTEXTURE0 + 1);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.tectonic);
    gl_.ActiveTexture(gl::kTEXTURE0 + 2);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.atmo);
    gl_.ActiveTexture(gl::kTEXTURE0 + 3);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.climate);
    gl_.ActiveTexture(gl::kTEXTURE0 + 4);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.province);
    gl_.BindImageTexture(0, tex_.flora,      0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
    gl_.BindImageTexture(1, tex_.hazard,     0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
    gl_.BindImageTexture(2, tex_.scratch16A, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(3, tex_.scratch16B, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
    computeBarrier();
    std::swap(tex_.flora, tex_.scratch16A);
    std::swap(tex_.hazard, tex_.scratch16B);

    // Stage 4: River accumulation, precipitation rate, soil wetness & lake depth
    gl_.UseProgram(progHydro_);
    gl_.ActiveTexture(gl::kTEXTURE0);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.crust);
    gl_.ActiveTexture(gl::kTEXTURE0 + 1);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.atmo);
    gl_.ActiveTexture(gl::kTEXTURE0 + 2);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.climate);
    gl_.ActiveTexture(gl::kTEXTURE0 + 3);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.hazard);
    gl_.ActiveTexture(gl::kTEXTURE0 + 4);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.normalBiome);
    gl_.BindImageTexture(0, tex_.hydro,      0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
    gl_.BindImageTexture(1, tex_.scratch16A, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
    computeBarrier();
    std::swap(tex_.hydro, tex_.scratch16A);

    // Stage 5: Surface ocean gyre currents, SST anomaly & coastal upwelling
    gl_.UseProgram(progOcean_);
    gl_.ActiveTexture(gl::kTEXTURE0);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.crust);
    gl_.ActiveTexture(gl::kTEXTURE0 + 1);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.atmo);
    gl_.ActiveTexture(gl::kTEXTURE0 + 2);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.normalBiome);
    gl_.BindImageTexture(0, tex_.ocean,      0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
    gl_.BindImageTexture(1, tex_.scratch16A, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
    gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
    computeBarrier();
    std::swap(tex_.ocean, tex_.scratch16A);
}

void GlBackend::refreshVisualCache(const SimUniforms& uniforms) {
    SimUniforms vu = stampFullWeatherGl(uniforms, fullWeatherEnabled_);
    uploadSimUniforms(vu);
    gl_.UseProgram(progBiome_);
    gl_.ActiveTexture(gl::kTEXTURE0);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.hydro);
    gl_.BindImageTexture(0, tex_.crust,       0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA32F);
    gl_.BindImageTexture(1, tex_.climate,     0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
    gl_.BindImageTexture(2, tex_.normalBiome, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA8);
    gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
    computeBarrier();
}

void GlBackend::updateSliceSample(const SimUniforms& uniforms) {
    SimUniforms su = stampFullWeatherGl(uniforms, fullWeatherEnabled_);
    uploadSimUniforms(su);
    gl_.UseProgram(progSliceSample_);
    gl_.BindImageTexture(0, tex_.crust,    0, gl::kFALSE, 0, gl::kREAD_ONLY, gl::kRGBA32F);
    gl_.BindImageTexture(1, tex_.tectonic, 0, gl::kFALSE, 0, gl::kREAD_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(2, tex_.mantle,   0, gl::kFALSE, 0, gl::kREAD_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(3, tex_.climate,  0, gl::kFALSE, 0, gl::kREAD_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(4, tex_.cloud,    0, gl::kFALSE, 0, gl::kREAD_ONLY, gl::kRGBA8);
    gl_.BindBufferBase(gl::kSHADER_STORAGE_BUFFER, 1, sliceSsbo_);
    gl_.DispatchCompute(divUpGl(kSliceSamples, 64), 1, 1);
    computeBarrier(gl::kSHADER_STORAGE_BARRIER_BIT);
}

void GlBackend::requestCursorTelemetry(float u, float v, float seaLevelOffset) {
    if (!simInitialized_) return;
    lastSeaLevelOffset_ = seaLevelOffset;
    uint32_t s = cursorSlot_;
    if (cursorPending_[s] && cursorFence_[s] && gl_.ClientWaitSync) {
        gl::GLenum st = gl_.ClientWaitSync(cursorFence_[s], 0, 0);
        if (st == gl::kTIMEOUT_EXPIRED) return;
        gl_.DeleteSync(cursorFence_[s]);
        cursorFence_[s] = nullptr;
    }

    int px = int(std::min(gridW_ - 1u, uint32_t(std::clamp(u, 0.0f, 0.9999f) * float(gridW_))));
    int py = int(std::min(gridH_ - 1u, uint32_t(std::clamp(v, 0.0f, 0.9999f) * float(gridH_))));
    int32_t coord[4] = { px, py, fullWeatherEnabled_ ? 1 : 0, 0 };

    gl_.UseProgram(progCursorSample_);
    gl_.ActiveTexture(gl::kTEXTURE0);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.hydro);
    gl_.ActiveTexture(gl::kTEXTURE0 + 1);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.province);
    gl_.ActiveTexture(gl::kTEXTURE0 + 2);
    gl_.BindTexture(gl::kTEXTURE_2D, tex_.ocean);
    gl_.BindBuffer(gl::kUNIFORM_BUFFER, cursorUbo_);
    gl_.BufferSubData(gl::kUNIFORM_BUFFER, 0, 16, coord);
    gl_.BindBufferBase(gl::kUNIFORM_BUFFER, 0, cursorUbo_);
    gl_.BindImageTexture(0, tex_.crust,       0, gl::kFALSE, 0, gl::kREAD_ONLY, gl::kRGBA32F);
    gl_.BindImageTexture(1, tex_.tectonic,    0, gl::kFALSE, 0, gl::kREAD_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(2, tex_.atmo,        0, gl::kFALSE, 0, gl::kREAD_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(3, tex_.climate,     0, gl::kFALSE, 0, gl::kREAD_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(4, tex_.cloud,       0, gl::kFALSE, 0, gl::kREAD_ONLY, gl::kRGBA8);
    gl_.BindImageTexture(5, tex_.normalBiome, 0, gl::kFALSE, 0, gl::kREAD_ONLY, gl::kRGBA8);
    gl_.BindImageTexture(6, tex_.flora,       0, gl::kFALSE, 0, gl::kREAD_ONLY, gl::kRGBA16F);
    gl_.BindImageTexture(7, tex_.hazard,      0, gl::kFALSE, 0, gl::kREAD_ONLY, gl::kRGBA16F);
    gl_.BindBufferBase(gl::kSHADER_STORAGE_BUFFER, 2, cursorSsbo_[s]);
    gl_.DispatchCompute(1, 1, 1);
    gl_.MemoryBarrier(gl::kSHADER_STORAGE_BARRIER_BIT | gl::kBUFFER_UPDATE_BARRIER_BIT);

    if (gl_.FenceSync) {
        if (cursorFence_[s] && gl_.DeleteSync) gl_.DeleteSync(cursorFence_[s]);
        cursorFence_[s] = gl_.FenceSync(gl::kSYNC_GPU_COMMANDS_COMPLETE, 0);
    }

    pendingU_[s] = u;
    pendingV_[s] = v;
    pendingSeaLevel_[s] = seaLevelOffset;
    cursorPending_[s] = true;
    cursorSlot_ = (s + 1u) & 1u;
}

void GlBackend::pollCursorTelemetry() {
    for (uint32_t offset = 0; offset < 2u; ++offset) {
        uint32_t s = (cursorSlot_ + offset) & 1u;
        if (!cursorPending_[s]) continue;

        if (cursorFence_[s] && gl_.ClientWaitSync) {
            gl::GLenum st = gl_.ClientWaitSync(cursorFence_[s], gl::kSYNC_FLUSH_COMMANDS_BIT, 0);
            if (st != gl::kALREADY_SIGNALED && st != gl::kCONDITION_SATISFIED) {
                continue;
            }
            gl_.DeleteSync(cursorFence_[s]);
            cursorFence_[s] = nullptr;
        }

        cursorPending_[s] = false;
        float vals[11][4]{};
        gl_.BindBuffer(gl::kSHADER_STORAGE_BUFFER, cursorSsbo_[s]);
        gl_.GetBufferSubData(gl::kSHADER_STORAGE_BUFFER, 0, sizeof(vals), vals);

        telemetry_.valid = true;
        telemetry_.u = pendingU_[s];
        telemetry_.v = pendingV_[s];
        telemetry_.continentalKm = vals[0][0];
        telemetry_.oceanicKm = vals[0][1];
        telemetry_.sedimentKm = vals[0][2];
        telemetry_.elevationKm = vals[0][3] - pendingSeaLevel_[s];
        telemetry_.plateId = uint32_t(std::clamp(std::lround(vals[1][0]), 0l, long(numPlates_ - 1)));
        telemetry_.stress = vals[1][1];
        telemetry_.magmaFlux = vals[1][3];
        telemetry_.windSpeed = std::hypot(vals[2][0], vals[2][1]);
        telemetry_.tempC = vals[3][0];
        telemetry_.precip = vals[3][1];
        telemetry_.iceThick = vals[3][2];
        telemetry_.cloud = fullWeatherEnabled_
            ? std::clamp(std::max(vals[4][3], std::max(vals[4][1], vals[4][0] * 0.75f + vals[4][2] * 0.48f)), 0.0f, 1.0f)
            : 0.0f;
        telemetry_.biomeId = uint32_t(std::clamp(std::lround(vals[5][3]), 0l, long(kBiomeCount - 1u)));
        telemetry_.flora = vals[6][0];
        telemetry_.ash = vals[6][2];
        telemetry_.seismic = vals[7][0];
        telemetry_.waveHeight = vals[7][1];
        telemetry_.cyclone = vals[7][2];
        telemetry_.riverFlow = vals[8][0];
        telemetry_.precipRate = vals[8][1];
        telemetry_.wetness = vals[8][2];
        telemetry_.lakeDepthKm = vals[8][3];
        telemetry_.snowPhase = smoothstepGl(2.5f, -2.5f, telemetry_.tempC);
        telemetry_.volcanicArc = vals[9][0];
        telemetry_.riftIntensity = vals[9][1];
        telemetry_.lipBasaltKm = vals[9][2];
        telemetry_.oceanCurrSpeed = std::hypot(vals[10][0], vals[10][1]);
        telemetry_.sstAnomaly = vals[10][2];
        telemetry_.upwelling = vals[10][3];
    }
}

void GlBackend::requestPlanetVitals() {
    if (!simInitialized_) return;
    uint32_t s = vitalsSlot_;
    if (vitalsPending_[s] && vitalsFence_[s] && gl_.ClientWaitSync) {
        gl::GLenum st = gl_.ClientWaitSync(vitalsFence_[s], 0, 0);
        if (st == gl::kTIMEOUT_EXPIRED) return;
        gl_.DeleteSync(vitalsFence_[s]);
        vitalsFence_[s] = nullptr;
    }

    SimUniforms vu{};
    vu.gridW = gridW_;
    vu.gridH = gridH_;
    vu.seaLevelOffset = lastSeaLevelOffset_;
    vu.isGlobe = fullWeatherEnabled_ ? 2.0f : 0.0f;
    uploadSimUniforms(vu);

    gl_.UseProgram(progVitalsReduce_);
    gl::GLuint texes[6]{
        tex_.crust, tex_.tectonic, tex_.climate,
        tex_.cloud, tex_.flora, tex_.province
    };
    for (uint32_t i = 0; i < 6; ++i) {
        gl_.ActiveTexture(gl::kTEXTURE0 + i);
        gl_.BindTexture(gl::kTEXTURE_2D, texes[i]);
    }
    gl_.BindBufferBase(gl::kSHADER_STORAGE_BUFFER, 2, vitalsSsbo_[s]);
    gl_.DispatchCompute(1, 1, 1);
    gl_.MemoryBarrier(gl::kSHADER_STORAGE_BARRIER_BIT | gl::kBUFFER_UPDATE_BARRIER_BIT);

    if (gl_.FenceSync) {
        if (vitalsFence_[s] && gl_.DeleteSync) gl_.DeleteSync(vitalsFence_[s]);
        vitalsFence_[s] = gl_.FenceSync(gl::kSYNC_GPU_COMMANDS_COMPLETE, 0);
    }
    vitalsPending_[s] = true;
    vitalsSlot_ = (s + 1u) & 1u;
}

void GlBackend::pollPlanetVitals() {
    for (uint32_t offset = 0; offset < 2u; ++offset) {
        uint32_t s = (vitalsSlot_ + offset) & 1u;
        if (!vitalsPending_[s]) continue;

        if (vitalsFence_[s] && gl_.ClientWaitSync) {
            gl::GLenum st = gl_.ClientWaitSync(vitalsFence_[s], gl::kSYNC_FLUSH_COMMANDS_BIT, 0);
            if (st != gl::kALREADY_SIGNALED && st != gl::kCONDITION_SATISFIED) {
                continue;
            }
            gl_.DeleteSync(vitalsFence_[s]);
            vitalsFence_[s] = nullptr;
        }

        vitalsPending_[s] = false;
        float d[3][4]{};
        gl_.BindBuffer(gl::kSHADER_STORAGE_BUFFER, vitalsSsbo_[s]);
        gl_.GetBufferSubData(gl::kSHADER_STORAGE_BUFFER, 0, sizeof(d), d);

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
}

void GlBackend::downloadTexBytes(gl::GLuint tex, gl::GLenum format, gl::GLenum type, uint32_t bpp,
                                 std::vector<uint8_t>& outBytes) const {
    outBytes.resize(size_t(gridW_) * size_t(gridH_) * size_t(bpp));
    gl_.BindTexture(gl::kTEXTURE_2D, tex);
    gl_.GetTexImage(gl::kTEXTURE_2D, 0, format, type, outBytes.data());
}

void GlBackend::uploadTexBytes(gl::GLuint tex, gl::GLenum format, gl::GLenum type, uint32_t bpp,
                               const std::vector<uint8_t>& bytes) const {
    if (bytes.size() != size_t(gridW_) * size_t(gridH_) * size_t(bpp)) return;
    gl_.BindTexture(gl::kTEXTURE_2D, tex);
    gl_.TexSubImage2D(gl::kTEXTURE_2D, 0, 0, 0, gl::GLsizei(gridW_), gl::GLsizei(gridH_), format, type, bytes.data());
}

bool GlBackend::exportSnapshot(WorldSnapshot& outSnap, uint32_t seed, float timeMa, float seasonPhase,
                               const ClimateParams& climate, const SliceState& slice) const {
    if (!simInitialized_) return false;
    gl_.Finish();
    outSnap.gridW = gridW_;
    outSnap.gridH = gridH_;
    outSnap.seed = seed;
    outSnap.numPlates = numPlates_;
    outSnap.timeMa = timeMa;
    outSnap.seasonPhase = seasonPhase;
    outSnap.climate = climate;
    outSnap.slice = slice;
    outSnap.plates = plates_;

    downloadTexBytes(tex_.crust, gl::kRGBA, gl::kFLOAT, 16, outSnap.crustBytes);
    std::vector<uint8_t> tect16;
    downloadTexBytes(tex_.tectonic, gl::kRGBA, gl::kHALF_FLOAT, 8, tect16);
    rgba16fToRgba32f(tect16, outSnap.tectonicBytes);
    downloadTexBytes(tex_.mantle,   gl::kRGBA, gl::kHALF_FLOAT, 8, outSnap.mantleBytes);
    downloadTexBytes(tex_.atmo,     gl::kRGBA, gl::kHALF_FLOAT, 8, outSnap.atmoBytes);
    downloadTexBytes(tex_.climate,  gl::kRGBA, gl::kHALF_FLOAT, 8, outSnap.climateBytes);
    if (fullWeatherEnabled_) {
        downloadTexBytes(tex_.cloud, gl::kRGBA, gl::kUNSIGNED_BYTE, 4, outSnap.cloudBytes);
    } else {
        outSnap.cloudBytes.clear();
    }
    downloadTexBytes(tex_.flora,    gl::kRGBA, gl::kHALF_FLOAT, 8, outSnap.floraBytes);
    downloadTexBytes(tex_.hazard,   gl::kRGBA, gl::kHALF_FLOAT, 8, outSnap.hazardBytes);
    downloadTexBytes(tex_.hydro,    gl::kRGBA, gl::kHALF_FLOAT, 8, outSnap.hydroBytes);
    downloadTexBytes(tex_.province, gl::kRGBA, gl::kHALF_FLOAT, 8, outSnap.provinceBytes);
    downloadTexBytes(tex_.ocean,    gl::kRGBA, gl::kHALF_FLOAT, 8, outSnap.oceanBytes);
    return true;
}

bool GlBackend::importSnapshot(const WorldSnapshot& snap, const ClimateParams& climate) {
    if (!simInitialized_ || snap.gridW != gridW_ || snap.gridH != gridH_) return false;
    tectonicWorker_.invalidate();
    ensureCloudResources();
    gl_.Finish();
    worldSeed_ = snap.seed;
    splitAccumMa_ = 0.0f;
    splitCount_ = 0;
    numPlates_ = snap.numPlates;
    plates_ = snap.plates;
    gl_.BindBuffer(gl::kSHADER_STORAGE_BUFFER, plateSsbo_);
    gl_.BufferSubData(gl::kSHADER_STORAGE_BUFFER, 0, gl::GLsizeiptr(kMaxPlates * sizeof(GpuPlate)), plates_.data());

    uploadTexBytes(tex_.crust, gl::kRGBA, gl::kFLOAT, 16, snap.crustBytes);
    {
        std::vector<uint8_t> tect16;
        rgba32fToRgba16f(snap.tectonicBytes, tect16);
        uploadTexBytes(tex_.tectonic, gl::kRGBA, gl::kHALF_FLOAT, 8, tect16);
    }
    uploadTexBytes(tex_.mantle,  gl::kRGBA, gl::kHALF_FLOAT, 8, snap.mantleBytes);
    uploadTexBytes(tex_.atmo,    gl::kRGBA, gl::kHALF_FLOAT, 8, snap.atmoBytes);
    uploadTexBytes(tex_.climate, gl::kRGBA, gl::kHALF_FLOAT, 8, snap.climateBytes);

    if (fullWeatherEnabled_) {
        const size_t expectedCloud = size_t(gridW_) * size_t(gridH_) * 4u;
        if (snap.cloudBytes.size() == expectedCloud) {
            uploadTexBytes(tex_.cloud, gl::kRGBA, gl::kUNSIGNED_BYTE, 4, snap.cloudBytes);
        } else {
            std::vector<uint8_t> emptyCloud(expectedCloud, 0);
            uploadTexBytes(tex_.cloud, gl::kRGBA, gl::kUNSIGNED_BYTE, 4, emptyCloud);
        }
    }

    const size_t expectedHalf = size_t(gridW_) * size_t(gridH_) * 8u;
    std::vector<uint8_t> zeros;
    if (snap.floraBytes.size() == expectedHalf) {
        uploadTexBytes(tex_.flora, gl::kRGBA, gl::kHALF_FLOAT, 8, snap.floraBytes);
    } else {
        zeros.assign(expectedHalf, 0);
        uploadTexBytes(tex_.flora, gl::kRGBA, gl::kHALF_FLOAT, 8, zeros);
    }
    if (snap.hazardBytes.size() == expectedHalf) {
        uploadTexBytes(tex_.hazard, gl::kRGBA, gl::kHALF_FLOAT, 8, snap.hazardBytes);
    } else {
        if (zeros.size() != expectedHalf) zeros.assign(expectedHalf, 0);
        uploadTexBytes(tex_.hazard, gl::kRGBA, gl::kHALF_FLOAT, 8, zeros);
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
    lastSeaLevelOffset_ = climate.seaLevelOffset;

    if (snap.hydroBytes.size() == expectedHalf) {
        uploadTexBytes(tex_.hydro, gl::kRGBA, gl::kHALF_FLOAT, 8, snap.hydroBytes);
    } else {
        SimUniforms seedHydroU = u;
        seedHydroU.dtWeather = 0.0f;
        uploadSimUniforms(seedHydroU);
        gl_.UseProgram(progHydro_);
        gl_.ActiveTexture(gl::kTEXTURE0);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.crust);
        gl_.ActiveTexture(gl::kTEXTURE0 + 1);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.atmo);
        gl_.ActiveTexture(gl::kTEXTURE0 + 2);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.climate);
        gl_.ActiveTexture(gl::kTEXTURE0 + 3);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.hazard);
        gl_.ActiveTexture(gl::kTEXTURE0 + 4);
        gl_.BindTexture(gl::kTEXTURE_2D, tex_.normalBiome);
        gl_.BindImageTexture(0, tex_.hydro,      0, gl::kFALSE, 0, gl::kREAD_ONLY,  gl::kRGBA16F);
        gl_.BindImageTexture(1, tex_.scratch16A, 0, gl::kFALSE, 0, gl::kWRITE_ONLY, gl::kRGBA16F);
        gl_.DispatchCompute(divUpGl(gridW_, 16), divUpGl(gridH_, 16), 1);
        computeBarrier();
        std::swap(tex_.hydro, tex_.scratch16A);
    }

    refreshVisualCache(u);

    const bool hasProv = (snap.provinceBytes.size() == expectedHalf);
    const bool hasOc   = (snap.oceanBytes.size() == expectedHalf);
    if (hasProv) uploadTexBytes(tex_.province, gl::kRGBA, gl::kHALF_FLOAT, 8, snap.provinceBytes);
    if (hasOc)   uploadTexBytes(tex_.ocean,    gl::kRGBA, gl::kHALF_FLOAT, 8, snap.oceanBytes);
    if (!hasProv || !hasOc) {
        seedProvinceAndOcean(u, !hasProv, !hasOc);
    }

    refreshVisualCache(u);
    updateSliceSample(u);
    requestPlanetVitals();
    return true;
}

// ------------------------------------------------------------------------------
// IHudCanvas implementation
// ------------------------------------------------------------------------------
void GlBackend::beginHudFrame() { hudVerts_.clear(); }

void GlBackend::pushRect(float x, float y, float w, float h, HudColor col) {
    if (hudVerts_.size() + 6 > kMaxHudVerts) return;
    float u = fontAtlas_.whiteU, v = fontAtlas_.whiteV;
    HudVertex v0{ x, y, u, v, col.r, col.g, col.b, col.a };
    HudVertex v1{ x + w, y, u, v, col.r, col.g, col.b, col.a };
    HudVertex v2{ x + w, y + h, u, v, col.r, col.g, col.b, col.a };
    HudVertex v3{ x, y + h, u, v, col.r, col.g, col.b, col.a };
    hudVerts_.push_back(v0); hudVerts_.push_back(v1); hudVerts_.push_back(v2);
    hudVerts_.push_back(v0); hudVerts_.push_back(v2); hudVerts_.push_back(v3);
}

void GlBackend::pushRectOutline(float x, float y, float w, float h, float t, HudColor col) {
    pushRect(x, y, w, t, col);
    pushRect(x, y + h - t, w, t, col);
    pushRect(x, y + t, t, std::max(0.0f, h - 2.0f * t), col);
    pushRect(x + w - t, y + t, t, std::max(0.0f, h - 2.0f * t), col);
}

void GlBackend::pushText(float x, float y, float scale, HudColor col, std::string_view text) {
    float cx = x;
    float gw = float(FontAtlasData::kGlyphW) * scale;
    float gh = float(FontAtlasData::kGlyphH) * scale;
    for (char ch : text) {
        if (ch == '\n') { cx = x; y += gh + 2.0f * scale; continue; }
        if (hudVerts_.size() + 6 > kMaxHudVerts) break;
        if (ch != ' ') {
            float u0, v0, u1, v1;
            fontAtlas_.glyphUV(ch, u0, v0, u1, v1);
            HudVertex a{ cx, y, u0, v0, col.r, col.g, col.b, col.a };
            HudVertex b{ cx + gw, y, u1, v0, col.r, col.g, col.b, col.a };
            HudVertex c{ cx + gw, y + gh, u1, v1, col.r, col.g, col.b, col.a };
            HudVertex d{ cx, y + gh, u0, v1, col.r, col.g, col.b, col.a };
            hudVerts_.push_back(a); hudVerts_.push_back(b); hudVerts_.push_back(c);
            hudVerts_.push_back(a); hudVerts_.push_back(c); hudVerts_.push_back(d);
        }
        cx += gw;
    }
}

float GlBackend::measureText(float scale, std::string_view text) const {
    return float(text.size()) * float(FontAtlasData::kGlyphW) * scale;
}

void GlBackend::drawHudPass(int viewW, int viewH) {
    if (hudVerts_.empty()) return;
    gl_.Enable(gl::kBLEND);
    gl_.BlendFuncSeparate(gl::kSRC_ALPHA, gl::kONE_MINUS_SRC_ALPHA, gl::kONE, gl::kONE_MINUS_SRC_ALPHA);

    gl_.UseProgram(progHud_);
    HudUniforms hudU{ float(viewW), float(viewH), 0.0f, 0.0f };
    gl_.BindBuffer(gl::kUNIFORM_BUFFER, hudUbo_);
    gl_.BufferSubData(gl::kUNIFORM_BUFFER, 0, sizeof(hudU), &hudU);
    gl_.BindBufferBase(gl::kUNIFORM_BUFFER, 0, hudUbo_);

    gl_.ActiveTexture(gl::kTEXTURE0);
    gl_.BindTexture(gl::kTEXTURE_2D, fontTex_);

    gl_.BindBuffer(gl::kARRAY_BUFFER, hudVbo_);
    gl_.BufferSubData(gl::kARRAY_BUFFER, 0, gl::GLsizeiptr(hudVerts_.size() * sizeof(HudVertex)), hudVerts_.data());
    gl_.BindVertexArray(hudVao_);
    gl_.DrawArrays(gl::kTRIANGLES, 0, gl::GLsizei(hudVerts_.size()));
    gl_.BindVertexArray(0);
    gl_.Disable(gl::kBLEND);
}

void GlBackend::renderFrame(const WorldRenderUniforms& worldU,
                            bool drawSlice,
                            const SliceDrawerRect& sliceRect,
                            const SliceRenderUniforms& sliceU) {
    int vw = 1, vh = 1;
    drawableSize(vw, vh);
    if (vw < 16 || vh < 16) return;
    if (vw != lastVw_ || vh != lastVh_) {
        if (lastVw_ != 0 && gl_.Finish) gl_.Finish();
        lastVw_ = vw;
        lastVh_ = vh;
    }
    gl_.Viewport(0, 0, vw, vh);
    gl_.ClearColor(0.02f, 0.04f, 0.07f, 1.0f);
    gl_.Clear(gl::kCOLOR_BUFFER_BIT);

    // Layer A & B: Fullscreen world map (single-live pool: Prev/Curr bind same live texture)
    gl_.Disable(gl::kBLEND);
    gl_.UseProgram(progWorld_);
    gl::GLuint texes[15]{
        tex_.crust, tex_.crust, tex_.province, tex_.tectonic,
        tex_.mantle, tex_.atmo, tex_.atmo, tex_.climate,
        tex_.climate, tex_.ocean, tex_.cloud, tex_.normalBiome,
        tex_.flora, tex_.hazard, tex_.hydro
    };
    for (uint32_t i = 0; i < 15; ++i) {
        gl_.ActiveTexture(gl::kTEXTURE0 + i);
        gl_.BindTexture(gl::kTEXTURE_2D, texes[i]);
    }
    WorldRenderUniforms wu = worldU;
    wu.interpGeoAlpha = 1.0f;
    wu.interpWeatherAlpha = 1.0f;
    wu.globeFwd[3] = fullWeatherEnabled_ ? 1.0f : 0.0f;
    gl_.BindBufferBase(gl::kSHADER_STORAGE_BUFFER, 0, plateSsbo_);
    gl_.BindBuffer(gl::kUNIFORM_BUFFER, worldUbo_);
    gl_.BufferSubData(gl::kUNIFORM_BUFFER, 0, sizeof(wu), &wu);
    gl_.BindBufferBase(gl::kUNIFORM_BUFFER, 0, worldUbo_);
    gl_.BindVertexArray(emptyVao_);
    gl_.DrawArrays(gl::kTRIANGLES, 0, 3);

    // Layer C: Cross-section slice drawer
    if (drawSlice && sliceRect.w > 10.0f && sliceRect.h > 10.0f) {
        gl_.Enable(gl::kBLEND);
        gl_.BlendFuncSeparate(gl::kSRC_ALPHA, gl::kONE_MINUS_SRC_ALPHA, gl::kONE, gl::kONE_MINUS_SRC_ALPHA);
        gl_.UseProgram(progSlice_);
        float sv[8]{ sliceRect.x, sliceRect.y, sliceRect.w, sliceRect.h, float(vw), float(vh), 0.0f, 0.0f };
        gl_.BindBuffer(gl::kUNIFORM_BUFFER, sliceVertUbo_);
        gl_.BufferSubData(gl::kUNIFORM_BUFFER, 0, sizeof(sv), sv);
        gl_.BindBufferBase(gl::kUNIFORM_BUFFER, 1, sliceVertUbo_);
        gl_.BindBuffer(gl::kUNIFORM_BUFFER, sliceFragUbo_);
        gl_.BufferSubData(gl::kUNIFORM_BUFFER, 0, sizeof(sliceU), &sliceU);
        gl_.BindBufferBase(gl::kUNIFORM_BUFFER, 0, sliceFragUbo_);
        gl_.BindBufferBase(gl::kSHADER_STORAGE_BUFFER, 1, sliceSsbo_);
        gl_.DrawArrays(gl::kTRIANGLES, 0, 6);
        gl_.Disable(gl::kBLEND);
    }

    // Layer D: Custom HUD
    drawHudPass(vw, vh);
    SDL_GL_SwapWindow(window_);
}

void GlBackend::renderHudOnly() {
    int vw = 1, vh = 1;
    drawableSize(vw, vh);
    if (vw < 16 || vh < 16) return;
    if (vw != lastVw_ || vh != lastVh_) {
        if (lastVw_ != 0 && gl_.Finish) gl_.Finish();
        lastVw_ = vw;
        lastVh_ = vh;
    }
    gl_.Viewport(0, 0, vw, vh);
    gl_.ClearColor(0.024f, 0.043f, 0.067f, 1.0f);
    gl_.Clear(gl::kCOLOR_BUFFER_BIT);
    drawHudPass(vw, vh);
    SDL_GL_SwapWindow(window_);
}

} // namespace lithos
