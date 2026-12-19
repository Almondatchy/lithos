#include "gpu/GlLoader.hpp"

#include <SDL3/SDL.h>
#include <cstdio>

namespace lithos::gl {

namespace {

template <typename FnPtr>
bool loadProc(FnPtr& out, const char* name, bool required = true) {
    SDL_FunctionPointer fp = SDL_GL_GetProcAddress(name);
    if (!fp) {
        if (required) {
            std::fprintf(stderr, "[Lithos][GL] Missing OpenGL symbol: %s\n", name);
        }
        out = nullptr;
        return false;
    }
    out = reinterpret_cast<FnPtr>(fp);
    return true;
}

} // namespace

bool Functions::loadViaSdl() {
    bool ok = true;

    ok &= loadProc(GetError,           "glGetError");
    ok &= loadProc(GetString,          "glGetString");
    ok &= loadProc(GetIntegerv,        "glGetIntegerv");
    ok &= loadProc(Viewport,           "glViewport");
    ok &= loadProc(ClearColor,         "glClearColor");
    ok &= loadProc(Clear,              "glClear");
    ok &= loadProc(Enable,             "glEnable");
    ok &= loadProc(Disable,            "glDisable");
    ok &= loadProc(BlendFuncSeparate,  "glBlendFuncSeparate");
    ok &= loadProc(PixelStorei,        "glPixelStorei");
    ok &= loadProc(Finish,             "glFinish");

    ok &= loadProc(CreateShader,       "glCreateShader");
    ok &= loadProc(ShaderSource,       "glShaderSource");
    ok &= loadProc(CompileShader,      "glCompileShader");
    ok &= loadProc(GetShaderiv,        "glGetShaderiv");
    ok &= loadProc(GetShaderInfoLog,   "glGetShaderInfoLog");
    ok &= loadProc(DeleteShader,       "glDeleteShader");

    ok &= loadProc(CreateProgram,      "glCreateProgram");
    ok &= loadProc(AttachShader,       "glAttachShader");
    ok &= loadProc(LinkProgram,        "glLinkProgram");
    ok &= loadProc(GetProgramiv,       "glGetProgramiv");
    ok &= loadProc(GetProgramInfoLog,  "glGetProgramInfoLog");
    ok &= loadProc(UseProgram,         "glUseProgram");
    ok &= loadProc(DeleteProgram,      "glDeleteProgram");
    ok &= loadProc(GetUniformLocation, "glGetUniformLocation");
    ok &= loadProc(Uniform1i,          "glUniform1i");

    ok &= loadProc(DispatchCompute,    "glDispatchCompute");
    ok &= loadProc(MemoryBarrier,      "glMemoryBarrier");

    ok &= loadProc(GenTextures,        "glGenTextures");
    ok &= loadProc(DeleteTextures,     "glDeleteTextures");
    ok &= loadProc(ActiveTexture,      "glActiveTexture");
    ok &= loadProc(BindTexture,        "glBindTexture");
    ok &= loadProc(TexStorage2D,       "glTexStorage2D");
    ok &= loadProc(TexSubImage2D,      "glTexSubImage2D");
    ok &= loadProc(GetTexImage,        "glGetTexImage");
    ok &= loadProc(TexParameteri,      "glTexParameteri");
    ok &= loadProc(BindImageTexture,   "glBindImageTexture");

    ok &= loadProc(GenBuffers,         "glGenBuffers");
    ok &= loadProc(DeleteBuffers,      "glDeleteBuffers");
    ok &= loadProc(BindBuffer,         "glBindBuffer");
    ok &= loadProc(BufferData,         "glBufferData");
    ok &= loadProc(BufferSubData,      "glBufferSubData");
    ok &= loadProc(GetBufferSubData,   "glGetBufferSubData");
    ok &= loadProc(BindBufferBase,     "glBindBufferBase");

    ok &= loadProc(GenVertexArrays,          "glGenVertexArrays");
    ok &= loadProc(DeleteVertexArrays,       "glDeleteVertexArrays");
    ok &= loadProc(BindVertexArray,          "glBindVertexArray");
    ok &= loadProc(EnableVertexAttribArray,  "glEnableVertexAttribArray");
    ok &= loadProc(VertexAttribPointer,      "glVertexAttribPointer");

    ok &= loadProc(DrawArrays,         "glDrawArrays");

    loadProc(FenceSync,                "glFenceSync", false);
    loadProc(ClientWaitSync,           "glClientWaitSync", false);
    loadProc(DeleteSync,               "glDeleteSync", false);

    return ok;
}

bool Functions::hasComputeSupport() const {
    if (!GetIntegerv || !DispatchCompute || !MemoryBarrier || !BindImageTexture || !TexStorage2D) {
        return false;
    }
    GLint maj = 0, min = 0;
    GetIntegerv(kMAJOR_VERSION, &maj);
    GetIntegerv(kMINOR_VERSION, &min);
    return (maj > 4) || (maj == 4 && min >= 3);
}

} // namespace lithos::gl
