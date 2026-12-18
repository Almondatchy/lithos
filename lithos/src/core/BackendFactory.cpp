#include "core/BackendFactory.hpp"
#include "cpu/CpuBackend.hpp"
#include "gpu/GlBackend.hpp"
#include "gpu/VulkanBackend.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace lithos {

std::unique_ptr<ISandboxBackend> createAndInitBackend(const char* title, const AppSettings& settings) {
    std::vector<BackendKind> order;
    switch (settings.backend) {
        case BackendPref::Auto:
            order = { BackendKind::Vulkan, BackendKind::OpenGL, BackendKind::CPU };
            break;
        case BackendPref::Vulkan:
            order = { BackendKind::Vulkan, BackendKind::OpenGL, BackendKind::CPU };
            break;
        case BackendPref::OpenGL:
            order = { BackendKind::OpenGL, BackendKind::CPU };
            break;
        case BackendPref::CPU:
            order = { BackendKind::CPU };
            break;
    }

    std::string firstFailure;
    for (size_t i = 0; i < order.size(); ++i) {
        BackendKind kind = order[i];
        std::unique_ptr<ISandboxBackend> candidate;
        switch (kind) {
            case BackendKind::Vulkan: candidate = std::make_unique<VulkanBackend>(); break;
            case BackendKind::OpenGL: candidate = std::make_unique<GlBackend>(); break;
            case BackendKind::CPU:    candidate = std::make_unique<CpuBackend>(); break;
        }

        std::printf("[Lithos] Trying backend: %s\n", backendKindShortName(kind).data());
        if (candidate->initDevice(title,
                                  settings.windowWidth,
                                  settings.windowHeight,
                                  settings.fullscreen,
                                  settings.presentMode,
                                  settings.enableValidation)) {
            if (i > 0) {
                std::string msg = firstFailure + " unavailable — running on " +
                                  std::string(backendKindShortName(kind));
                candidate->setFallbackInfo(true, msg);
                std::fprintf(stderr, "[Lithos] Fallback active: %s\n", msg.c_str());
            }
            return candidate;
        }

        if (firstFailure.empty()) {
            firstFailure = std::string(backendKindShortName(kind));
        }
        candidate->shutdown();
    }

    std::fprintf(stderr, "[Lithos] All backends (Vulkan, OpenGL 4.3, CPU) failed to initialize.\n");
    return nullptr;
}

} // namespace lithos
