#include "core/BackendFactory.hpp"
#include "cpu/CpuBackend.hpp"
#if !defined(LITHOS_ANDROID_LITE)
#include "gpu/GlBackend.hpp"
#endif
#if !defined(LITHOS_DISABLE_VULKAN)
#include "gpu/VulkanBackend.hpp"
#endif

#include <cstdio>
#include <string>
#include <vector>

namespace lithos {

std::unique_ptr<ISandboxBackend> createAndInitBackend(const char* title, const AppSettings& settings) {
    std::vector<BackendKind> order;
    switch (settings.backend) {
        case BackendPref::Auto:
#if !defined(LITHOS_DISABLE_VULKAN)
            order.push_back(BackendKind::Vulkan);
#endif
#if !defined(LITHOS_ANDROID_LITE)
            order.push_back(BackendKind::OpenGL);
#endif
            order.push_back(BackendKind::CPU);
            break;
        case BackendPref::Vulkan:
#if !defined(LITHOS_DISABLE_VULKAN)
            order.push_back(BackendKind::Vulkan);
#endif
#if !defined(LITHOS_ANDROID_LITE)
            order.push_back(BackendKind::OpenGL);
#endif
            order.push_back(BackendKind::CPU);
            break;
        case BackendPref::OpenGL:
#if !defined(LITHOS_ANDROID_LITE)
            order.push_back(BackendKind::OpenGL);
#endif
            order.push_back(BackendKind::CPU);
            break;
        case BackendPref::CPU:
            order.push_back(BackendKind::CPU);
            break;
    }

    std::string firstFailure;
    for (size_t i = 0; i < order.size(); ++i) {
        BackendKind kind = order[i];
        std::unique_ptr<ISandboxBackend> candidate;
        switch (kind) {
#if !defined(LITHOS_DISABLE_VULKAN)
            case BackendKind::Vulkan: candidate = std::make_unique<VulkanBackend>(); break;
#endif
#if !defined(LITHOS_ANDROID_LITE)
            case BackendKind::OpenGL: candidate = std::make_unique<GlBackend>(); break;
#endif
            case BackendKind::CPU:    candidate = std::make_unique<CpuBackend>(); break;
            default: continue;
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

    std::fprintf(stderr, "[Lithos] All enabled backends failed to initialize.\n");
    return nullptr;
}

} // namespace lithos
