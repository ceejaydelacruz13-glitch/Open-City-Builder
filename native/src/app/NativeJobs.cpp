#include "app/NativeJobs.h"

#include "jobs/ParallelRunner.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace native {
namespace {
std::unique_ptr<jobs::JobSystem> g_jobs;
std::once_flag g_once;
std::mutex g_swapMutex;
std::map<int, std::function<void()>> g_swaps;
int g_nextHandle = 1;
}  // namespace

// SC4_THREADS=N: the number of worker threads (default: the machine's cores less two, for the main thread and the
// driver's). SC4_THREADS=0: no parallel passes at all (every ParallelFor runs in order on its caller); the pool keeps
// one worker for the jobs that are queued (the region screen's).
int ThreadSetting() {
    static const int setting = [] {
        const char* text = std::getenv("SC4_THREADS");
        return text && *text ? std::atoi(text) : -1;
    }();
    return setting;
}

jobs::JobSystem& Jobs() {
    std::call_once(g_once, [] {
        const unsigned cores = std::thread::hardware_concurrency();
        unsigned workers = cores > 2 ? cores - 2 : 1;
        if (ThreadSetting() >= 0) workers = ThreadSetting() > 0 ? unsigned(ThreadSetting()) : 1;
        g_jobs.reset(new jobs::JobSystem(workers));
    });
    return *g_jobs;
}

void StartParallelPasses() {
    jobs::SetParallelPool(ThreadSetting() == 0 ? nullptr : &Jobs());
}

jobs::PathResultQueue& PathResults() {
    static jobs::PathResultQueue queue;
    return queue;
}

int RegisterFrameSwap(std::function<void()> swap) {
    std::lock_guard<std::mutex> lock(g_swapMutex);
    const int handle = g_nextHandle++;
    g_swaps[handle] = std::move(swap);
    return handle;
}

void UnregisterFrameSwap(int handle) {
    std::lock_guard<std::mutex> lock(g_swapMutex);
    g_swaps.erase(handle);
}

void EndFrameJobs() {
    PathResults().Drain();
    std::vector<std::function<void()>> swaps;
    {
        std::lock_guard<std::mutex> lock(g_swapMutex);
        for (auto& entry : g_swaps) swaps.push_back(entry.second);
    }
    for (auto& swap : swaps) swap();
}

void ShutdownJobs() {
    jobs::SetParallelPool(nullptr);
    if (g_jobs) g_jobs->WaitIdle();
    g_jobs.reset();
}

}  // namespace native
