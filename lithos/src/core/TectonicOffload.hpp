#pragma once

#include "core/TectonicSolver.hpp"

#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

namespace lithos {

// Persistent background CPU worker that overlaps Forsyth & Uyeda (1975) plate
// dynamics, torque integration, and Wilson-cycle breakaway checks with GPU
// command execution and frame rendering (System RAM offload).
class AsyncTectonicWorker {
public:
    AsyncTectonicWorker() = default;
    ~AsyncTectonicWorker() { shutdown(); }

    AsyncTectonicWorker(const AsyncTectonicWorker&) = delete;
    AsyncTectonicWorker& operator=(const AsyncTectonicWorker&) = delete;

    void start() {
        std::lock_guard<std::mutex> lk(mu_);
        if (started_) return;
        stop_ = false;
        started_ = true;
        worker_ = std::thread([this]() { loop(); });
    }

    void shutdown() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (!started_) return;
            stop_ = true;
            hasJob_ = false;
        }
        cvJob_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
        std::lock_guard<std::mutex> lk(mu_);
        started_ = false;
        resultValid_ = false;
        jobBusy_ = false;
    }

    // Consume an already-finished background solve if parameters match, or synchronously solve.
    TectonicStepPlan acquirePlan(
        std::vector<GpuPlate>& plates,
        uint32_t& numPlates,
        uint32_t gridH,
        float dtGeo,
        float tectonicScale,
        float& splitAccumMa,
        uint32_t& splitCount,
        uint32_t worldSeed)
    {
        if (!started_) {
            start();
        }
        {
            std::unique_lock<std::mutex> lk(mu_);
            cvDone_.wait(lk, [&]() { return !hasJob_ && !jobBusy_; });
            if (resultValid_ &&
                resultInGridH_ == gridH &&
                resultInNumPlates_ == numPlates &&
                resultInSeed_ == worldSeed &&
                std::fabs(resultInDtGeo_ - dtGeo) <= 1e-6f &&
                std::fabs(resultInScale_ - tectonicScale) <= 1e-6f &&
                std::fabs(resultInSplitAcc_ - splitAccumMa) <= 1e-5f &&
                resultInSplitCnt_ == splitCount)
            {
                plates = resultPlates_;
                numPlates = resultNumPlates_;
                splitAccumMa = resultSplitAccumMa_;
                splitCount = resultSplitCount_;
                TectonicStepPlan out = resultPlan_;
                resultValid_ = false;
                return out;
            }
            resultValid_ = false;
        }
        return solvePlatesForsythUyeda(
            plates, numPlates, gridH, dtGeo, tectonicScale,
            splitAccumMa, splitCount, worldSeed);
    }

    // Kick off the next step's plate torque solve on CPU while GPU runs weather & rendering.
    void schedulePrefetch(
        const std::vector<GpuPlate>& plates,
        uint32_t numPlates,
        uint32_t gridH,
        float dtGeo,
        float tectonicScale,
        float splitAccumMa,
        uint32_t splitCount,
        uint32_t worldSeed)
    {
        if (!started_ || dtGeo * tectonicScale <= 1e-6f || plates.empty() || numPlates == 0u) {
            return;
        }
        std::lock_guard<std::mutex> lk(mu_);
        if (stop_ || hasJob_ || jobBusy_) return;

        jobPlates_ = plates;
        jobNumPlates_ = numPlates;
        jobGridH_ = gridH;
        jobDtGeo_ = dtGeo;
        jobScale_ = tectonicScale;
        jobSplitAccumMa_ = splitAccumMa;
        jobSplitCount_ = splitCount;
        jobSeed_ = worldSeed;
        hasJob_ = true;
        resultValid_ = false;
        cvJob_.notify_one();
    }

    void invalidate() {
        std::unique_lock<std::mutex> lk(mu_);
        cvDone_.wait(lk, [&]() { return !hasJob_ && !jobBusy_; });
        resultValid_ = false;
    }

private:
    void loop() {
        while (true) {
            std::vector<GpuPlate> localPlates;
            uint32_t localNumPlates = 0;
            uint32_t localGridH = 0;
            float localDtGeo = 0.0f;
            float localScale = 1.0f;
            float localSplitAcc = 0.0f;
            uint32_t localSplitCnt = 0;
            uint32_t localSeed = 0;

            {
                std::unique_lock<std::mutex> lk(mu_);
                cvJob_.wait(lk, [&]() { return stop_ || hasJob_; });
                if (stop_) return;
                hasJob_ = false;
                jobBusy_ = true;
                localPlates = jobPlates_;
                localNumPlates = jobNumPlates_;
                localGridH = jobGridH_;
                localDtGeo = jobDtGeo_;
                localScale = jobScale_;
                localSplitAcc = jobSplitAccumMa_;
                localSplitCnt = jobSplitCount_;
                localSeed = jobSeed_;
            }

            float inSplitAcc = localSplitAcc;
            uint32_t inSplitCnt = localSplitCnt;
            uint32_t inNumPlates = localNumPlates;
            TectonicStepPlan plan = solvePlatesForsythUyeda(
                localPlates, localNumPlates, localGridH, localDtGeo, localScale,
                localSplitAcc, localSplitCnt, localSeed);

            {
                std::lock_guard<std::mutex> lk(mu_);
                resultInGridH_ = localGridH;
                resultInNumPlates_ = inNumPlates;
                resultInSeed_ = localSeed;
                resultInDtGeo_ = localDtGeo;
                resultInScale_ = localScale;
                resultInSplitAcc_ = inSplitAcc;
                resultInSplitCnt_ = inSplitCnt;

                resultPlates_ = std::move(localPlates);
                resultNumPlates_ = localNumPlates;
                resultSplitAccumMa_ = localSplitAcc;
                resultSplitCount_ = localSplitCnt;
                resultPlan_ = plan;
                resultValid_ = true;
                jobBusy_ = false;
            }
            cvDone_.notify_all();
        }
    }

    std::mutex mu_;
    std::condition_variable cvJob_;
    std::condition_variable cvDone_;
    std::thread worker_;
    bool started_ = false;
    bool stop_ = false;
    bool hasJob_ = false;
    bool jobBusy_ = false;

    std::vector<GpuPlate> jobPlates_;
    uint32_t jobNumPlates_ = 0;
    uint32_t jobGridH_ = 0;
    float jobDtGeo_ = 0.0f;
    float jobScale_ = 1.0f;
    float jobSplitAccumMa_ = 0.0f;
    uint32_t jobSplitCount_ = 0;
    uint32_t jobSeed_ = 0;

    bool resultValid_ = false;
    uint32_t resultInGridH_ = 0;
    uint32_t resultInNumPlates_ = 0;
    uint32_t resultInSeed_ = 0;
    float resultInDtGeo_ = 0.0f;
    float resultInScale_ = 1.0f;
    float resultInSplitAcc_ = 0.0f;
    uint32_t resultInSplitCnt_ = 0;
    std::vector<GpuPlate> resultPlates_;
    uint32_t resultNumPlates_ = 0;
    float resultSplitAccumMa_ = 0.0f;
    uint32_t resultSplitCount_ = 0;
    TectonicStepPlan resultPlan_{};
};

} // namespace lithos
