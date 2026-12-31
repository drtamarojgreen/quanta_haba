// ThreadPool.h - process-wide worker pool with a cooperative parallelFor.
//
// Several threads may call parallelFor concurrently (e.g. the UI thread drawing
// the viewport while a worker thread ray traces a cloned document). Each call is
// a "job"; pool workers take one chunk at a time from whichever active job has
// the fewest workers, so a long render cannot starve interactive work.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <vector>

namespace hg {

class ThreadPool {
public:
    // Global pool; created lazily with hardware_concurrency (or HABAGFX_THREADS) threads.
    static ThreadPool& instance();

    explicit ThreadPool(unsigned threads);
    ~ThreadPool();
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    // Total concurrency including the calling thread.
    unsigned concurrency() const { return workerCount_.load() + 1; }

    // Resize the pool; waits for running jobs to finish first.
    void resize(unsigned threads);

    // Runs fn(lo, hi) over [begin, end) split in chunks of ~grain items.
    // The caller participates; returns when all chunks completed.
    // Safe to call recursively (inner calls run inline) and from many threads.
    void parallelFor(size_t begin, size_t end, size_t grain,
                     const std::function<void(size_t, size_t)>& fn);

private:
    struct Job {
        const std::function<void(size_t, size_t)>* fn = nullptr;
        size_t end = 0, grain = 1;
        std::atomic<size_t> next{0};
        std::atomic<size_t> remaining{0};
        unsigned active = 0;  // pool workers currently running a chunk (guarded by mutex_)
        std::exception_ptr error;     // first exception thrown by a chunk (guarded by errorMutex)
        std::mutex errorMutex;
    };

    void start(unsigned threads);
    void stop();
    void workerLoop();
    Job* pickJob();                    // requires mutex_
    static bool runOneChunk(Job& job);  // false when no chunk was left

    std::vector<std::thread> workers_;
    std::atomic<unsigned> workerCount_{0};
    std::mutex mutex_;
    std::condition_variable cv_;      // work available / stopping
    std::condition_variable doneCv_;  // a chunk finished
    std::vector<Job*> jobs_;          // active jobs (guarded by mutex_)
    bool stopping_ = false;
    std::shared_mutex resizeMutex_;   // shared: parallelFor, exclusive: resize
};

// Convenience wrapper on the global pool.
inline void parallelFor(size_t begin, size_t end, size_t grain,
                        const std::function<void(size_t, size_t)>& fn) {
    ThreadPool::instance().parallelFor(begin, end, grain, fn);
}

} // namespace hg
