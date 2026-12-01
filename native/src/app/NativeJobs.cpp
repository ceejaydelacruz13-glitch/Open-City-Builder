#include "app/NativeJobs.h"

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

// The ParallelFor runner over the pool: the chunks are claimed one by one by as many workers as there are chunks to
// share (at most the pool's size) and by the calling thread; the call returns when the last chunk is done.
namespace {
struct ParallelCall {
    void (*run)(void*, std::size_t);
    void* context;
    std::size_t chunks;
    std::atomic<std::size_t> next{0};
    std::atomic<std::size_t> done{0};
    std::mutex mutex;
    std::condition_variable finished;
    void Work() {
        const bool before = jobs::InParallelChunk();
        jobs::InParallelChunk() = true;
        for (;;) {
            const std::size_t chunk = next.fetch_add(1, std::memory_order_relaxed);
            if (chunk >= chunks) break;
            run(context, chunk);
            if (done.fetch_add(1, std::memory_order_acq_rel) + 1 == chunks) {
                std::lock_guard<std::mutex> lock(mutex);
                finished.notify_all();
            }
        }
        jobs::InParallelChunk() = before;
    }
};

void RunParallel(std::size_t chunks, void (*run)(void*, std::size_t), void* context) {
    jobs::JobSystem& pool = Jobs();
    auto call = std::make_shared<ParallelCall>();   // shared: a worker may reach its job after the caller has returned
    call->run = run;
    call->context = context;
    call->chunks = chunks;
    const std::size_t helpers = std::min(pool.ThreadCount(), chunks - 1);
    for (std::size_t i = 0; i < helpers; ++i) pool.PushJob([call] { call->Work(); });
    call->Work();
    std::unique_lock<std::mutex> lock(call->mutex);
    call->finished.wait(lock, [&] { return call->done.load(std::memory_order_acquire) == chunks; });
}
}  // namespace

void StartParallelPasses() {
    if (ThreadSetting() == 0) { jobs::SetParallelRunner(nullptr); return; }
    Jobs();
    jobs::SetParallelRunner(&RunParallel);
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
    jobs::SetParallelRunner(nullptr);
    if (g_jobs) g_jobs->WaitIdle();
    g_jobs.reset();
}

}  // namespace native
