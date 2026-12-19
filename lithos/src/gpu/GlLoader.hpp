#pragma once

#include <cstddef>
#include <cstdint>

namespace lithos::gl {

// Minimal self-contained OpenGL 4.3 Core typedefs (zero external deps)
using GLboolean  = uint8_t;
using GLbyte     = int8_t;
using GLubyte    = uint8_t;
using GLchar     = char;
using GLshort    = int16_t;
using GLushort   = uint16_t;
using GLint      = int32_t;
using GLuint     = uint32_t;
using GLsizei    = int32_t;
using GLenum     = uint32_t;
using GLbitfield = uint32_t;
using GLfloat    = float;
using GLintptr   = std::ptrdiff_t;
using GLsizeiptr = std::ptrdiff_t;
using GLuint64   = uint64_t;
using GLsync     = struct __GLsync*;

// Standard OpenGL 4.3 Core constants (matching Khronos glcorearb.h)
inline constexpr GLboolean  kFALSE                           = 0;
inline constexpr GLboolean  kTRUE                            = 1;

inline constexpr GLenum     kTRIANGLES                       = 0x0004;
inline constexpr GLenum     kONE                             = 1;
inline constexpr GLenum     kSRC_ALPHA                       = 0x0302;
inline constexpr GLenum     kONE_MINUS_SRC_ALPHA             = 0x0303;

inline constexpr GLenum     kCULL_FACE                       = 0x0B44;
inline constexpr GLenum     kDEPTH_TEST                      = 0x0B71;
inline constexpr GLenum     kBLEND                           = 0x0BE2;

inline constexpr GLenum     kUNPACK_ALIGNMENT                = 0x0CF5;
inline constexpr GLenum     kPACK_ALIGNMENT                  = 0x0D05;
inline constexpr GLenum     kTEXTURE_2D                      = 0x0DE1;

inline constexpr GLenum     kUNSIGNED_BYTE                   = 0x1401;
inline constexpr GLenum     kFLOAT                           = 0x1406;
inline constexpr GLenum     kHALF_FLOAT                      = 0x140B;

inline constexpr GLenum     kRGBA                            = 0x1908;
inline constexpr GLenum     kRG                              = 0x8227;

inline constexpr GLenum     kRGBA8                           = 0x8058;
inline constexpr GLenum     kRG16F                           = 0x822F;
inline constexpr GLenum     kRGBA16F                         = 0x881A;
inline constexpr GLenum     kRGBA32F                         = 0x8814;

inline constexpr GLenum     kTEXTURE_MAG_FILTER              = 0x2800;
inline constexpr GLenum     kTEXTURE_MIN_FILTER              = 0x2801;
inline constexpr GLenum     kTEXTURE_WRAP_S                  = 0x2802;
inline constexpr GLenum     kTEXTURE_WRAP_T                  = 0x2803;
inline constexpr GLint      kNEAREST                         = 0x2600;
inline constexpr GLint      kLINEAR                          = 0x2601;
inline constexpr GLint      kREPEAT                          = 0x2901;
inline constexpr GLint      kCLAMP_TO_EDGE                   = 0x812F;

inline constexpr GLbitfield kCOLOR_BUFFER_BIT                = 0x00004000;

inline constexpr GLenum     kVENDOR                          = 0x1F00;
inline constexpr GLenum     kRENDERER                        = 0x1F01;
inline constexpr GLenum     kVERSION                         = 0x1F02;
inline constexpr GLenum     kMAJOR_VERSION                   = 0x821B;
inline constexpr GLenum     kMINOR_VERSION                   = 0x821C;

inline constexpr GLenum     kTEXTURE0                        = 0x84C0;

inline constexpr GLenum     kARRAY_BUFFER                    = 0x8892;
inline constexpr GLenum     kUNIFORM_BUFFER                  = 0x8A11;
inline constexpr GLenum     kSHADER_STORAGE_BUFFER           = 0x90D2;

inline constexpr GLenum     kSTREAM_DRAW                     = 0x88E0;
inline constexpr GLenum     kSTATIC_DRAW                     = 0x88E4;
inline constexpr GLenum     kDYNAMIC_DRAW                    = 0x88E8;

inline constexpr GLenum     kREAD_ONLY                       = 0x88B8;
inline constexpr GLenum     kWRITE_ONLY                      = 0x88B9;
inline constexpr GLenum     kREAD_WRITE                      = 0x88BA;

inline constexpr GLenum     kFRAGMENT_SHADER                 = 0x8B30;
inline constexpr GLenum     kVERTEX_SHADER                   = 0x8B31;
inline constexpr GLenum     kCOMPUTE_SHADER                  = 0x91B9;

inline constexpr GLenum     kCOMPILE_STATUS                  = 0x8B81;
inline constexpr GLenum     kLINK_STATUS                     = 0x8B82;
inline constexpr GLenum     kINFO_LOG_LENGTH                 = 0x8B84;

inline constexpr GLbitfield kTEXTURE_FETCH_BARRIER_BIT       = 0x00000008;
inline constexpr GLbitfield kSHADER_IMAGE_ACCESS_BARRIER_BIT = 0x00000020;
inline constexpr GLbitfield kBUFFER_UPDATE_BARRIER_BIT       = 0x00000200;
inline constexpr GLbitfield kSHADER_STORAGE_BARRIER_BIT      = 0x00002000;

// GL 3.2+ Core fence sync constants (for stall-free async SSBO readback)
inline constexpr GLenum     kSYNC_GPU_COMMANDS_COMPLETE      = 0x9117;
inline constexpr GLenum     kALREADY_SIGNALED                = 0x911A;
inline constexpr GLenum     kTIMEOUT_EXPIRED                 = 0x911B;
inline constexpr GLenum     kCONDITION_SATISFIED             = 0x911C;
inline constexpr GLbitfield kSYNC_FLUSH_COMMANDS_BIT         = 0x00000001;

struct Functions {
    // State / info
    GLenum (*GetError)() = nullptr;
    const GLubyte* (*GetString)(GLenum name) = nullptr;
    void (*GetIntegerv)(GLenum pname, GLint* data) = nullptr;
    void (*Viewport)(GLint x, GLint y, GLsizei width, GLsizei height) = nullptr;
    void (*ClearColor)(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) = nullptr;
    void (*Clear)(GLbitfield mask) = nullptr;
    void (*Enable)(GLenum cap) = nullptr;
    void (*Disable)(GLenum cap) = nullptr;
    void (*BlendFuncSeparate)(GLenum sfactorRGB, GLenum dfactorRGB, GLenum sfactorAlpha, GLenum dfactorAlpha) = nullptr;
    void (*PixelStorei)(GLenum pname, GLint param) = nullptr;
    void (*Finish)() = nullptr;

    // Shaders & Programs
    GLuint (*CreateShader)(GLenum type) = nullptr;
    void (*ShaderSource)(GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length) = nullptr;
    void (*CompileShader)(GLuint shader) = nullptr;
    void (*GetShaderiv)(GLuint shader, GLenum pname, GLint* params) = nullptr;
    void (*GetShaderInfoLog)(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog) = nullptr;
    void (*DeleteShader)(GLuint shader) = nullptr;

    GLuint (*CreateProgram)() = nullptr;
    void (*AttachShader)(GLuint program, GLuint shader) = nullptr;
    void (*LinkProgram)(GLuint program) = nullptr;
    void (*GetProgramiv)(GLuint program, GLenum pname, GLint* params) = nullptr;
    void (*GetProgramInfoLog)(GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog) = nullptr;
    void (*UseProgram)(GLuint program) = nullptr;
    void (*DeleteProgram)(GLuint program) = nullptr;
    GLint (*GetUniformLocation)(GLuint program, const GLchar* name) = nullptr;
    void (*Uniform1i)(GLint location, GLint v0) = nullptr;

    // Compute & barriers
    void (*DispatchCompute)(GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z) = nullptr;
    void (*MemoryBarrier)(GLbitfield barriers) = nullptr;

    // Textures & image load/store
    void (*GenTextures)(GLsizei n, GLuint* textures) = nullptr;
    void (*DeleteTextures)(GLsizei n, const GLuint* textures) = nullptr;
    void (*ActiveTexture)(GLenum texture) = nullptr;
    void (*BindTexture)(GLenum target, GLuint texture) = nullptr;
    void (*TexStorage2D)(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height) = nullptr;
    void (*TexSubImage2D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height,
                          GLenum format, GLenum type, const void* pixels) = nullptr;
    void (*GetTexImage)(GLenum target, GLint level, GLenum format, GLenum type, void* pixels) = nullptr;
    void (*TexParameteri)(GLenum target, GLenum pname, GLint param) = nullptr;
    void (*BindImageTexture)(GLuint unit, GLuint texture, GLint level, GLboolean layered, GLint layer,
                             GLenum access, GLenum format) = nullptr;

    // Buffers & VAOs
    void (*GenBuffers)(GLsizei n, GLuint* buffers) = nullptr;
    void (*DeleteBuffers)(GLsizei n, const GLuint* buffers) = nullptr;
    void (*BindBuffer)(GLenum target, GLuint buffer) = nullptr;
    void (*BufferData)(GLenum target, GLsizeiptr size, const void* data, GLenum usage) = nullptr;
    void (*BufferSubData)(GLenum target, GLintptr offset, GLsizeiptr size, const void* data) = nullptr;
    void (*GetBufferSubData)(GLenum target, GLintptr offset, GLsizeiptr size, void* data) = nullptr;
    void (*BindBufferBase)(GLenum target, GLuint index, GLuint buffer) = nullptr;

    void (*GenVertexArrays)(GLsizei n, GLuint* arrays) = nullptr;
    void (*DeleteVertexArrays)(GLsizei n, const GLuint* arrays) = nullptr;
    void (*BindVertexArray)(GLuint array) = nullptr;
    void (*EnableVertexAttribArray)(GLuint index) = nullptr;
    void (*VertexAttribPointer)(GLuint index, GLint size, GLenum type, GLboolean normalized,
                                GLsizei stride, const void* pointer) = nullptr;

    // Draw
    void (*DrawArrays)(GLenum mode, GLint first, GLsizei count) = nullptr;

    // Optional fence sync (Core in GL 3.2 / 4.3; enables stall-free async telemetry)
    GLsync (*FenceSync)(GLenum condition, GLbitfield flags) = nullptr;
    GLenum (*ClientWaitSync)(GLsync sync, GLbitfield flags, GLuint64 timeout) = nullptr;
    void (*DeleteSync)(GLsync sync) = nullptr;

    bool loadViaSdl();
    bool hasComputeSupport() const;
};

} // namespace lithos::gl
