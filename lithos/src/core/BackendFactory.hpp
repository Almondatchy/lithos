#pragma once

#include "core/Config.hpp"
#include "core/ISandboxBackend.hpp"

#include <memory>

namespace lithos {

// Creates and initializes the best available backend according to settings.backend:
//   Auto:   Vulkan (SDL3 GPU) -> OpenGL 4.3 Compute -> Multithreaded CPU
//   Vulkan: Vulkan -> OpenGL 4.3 Compute -> CPU
//   OpenGL: OpenGL 4.3 Compute -> CPU
//   CPU:    CPU only
std::unique_ptr<ISandboxBackend> createAndInitBackend(const char* title, const AppSettings& settings);

} // namespace lithos
