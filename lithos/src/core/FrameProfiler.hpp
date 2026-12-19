#pragma once

#include <chrono>
#include <cstdint>
#include <cstdio>

namespace lithos {

// Lightweight internal frame-stage profiler for debugging/optimization.
// Silent by default in release builds; define LITHOS_ENABLE_PROFILER_LOG=1
// to print rolling averages to stdout every 120 frames. No on-screen HUD.
class FrameProfiler {
public:
    enum Stage : uint32_t {
        Telemetry = 0,
        SimGeo = 1,
        SimWeather = 2,
        VisualCache = 3,
        SliceSample = 4,
        Render = 5,
        FrameTotal = 6,
        Count = 7
    };

    class ScopedStage {
    public:
        ScopedStage(FrameProfiler& profiler, Stage stage)
            : profiler_(profiler), stage_(stage),
              start_(std::chrono::steady_clock::now()) {}
        ~ScopedStage() {
            auto end = std::chrono::steady_clock::now();
            double ms = std::chrono::duration<double, std::milli>(end - start_).count();
            profiler_.addSample(stage_, ms);
        }
        ScopedStage(const ScopedStage&) = delete;
        ScopedStage& operator=(const ScopedStage&) = delete;
    private:
        FrameProfiler& profiler_;
        Stage stage_;
        std::chrono::steady_clock::time_point start_;
    };

    void addSample(Stage s, double ms) {
        if (s >= Count) return;
        accumMs_[s] += ms;
    }

    double averageMs(Stage s) const {
        return (s < Count) ? avgMs_[s] : 0.0;
    }

    void endFrame(const char* backendTag = "") {
        ++frames_;
        if (frames_ < 120) return;

        for (uint32_t i = 0; i < Count; ++i) {
            avgMs_[i] = accumMs_[i] / double(frames_);
            accumMs_[i] = 0.0;
        }
#if defined(LITHOS_ENABLE_PROFILER_LOG) && LITHOS_ENABLE_PROFILER_LOG
        std::printf("[Lithos][Prof:%s] total=%.2fms | geo=%.2f wth=%.2f cache=%.2f slice=%.2f tel=%.2f render=%.2f\n",
                    backendTag ? backendTag : "?",
                    avgMs_[FrameTotal], avgMs_[SimGeo], avgMs_[SimWeather],
                    avgMs_[VisualCache], avgMs_[SliceSample], avgMs_[Telemetry], avgMs_[Render]);
#else
        (void)backendTag;
#endif
        frames_ = 0;
    }

private:
    double accumMs_[Count]{};
    double avgMs_[Count]{};
    uint32_t frames_ = 0;
};

} // namespace lithos
