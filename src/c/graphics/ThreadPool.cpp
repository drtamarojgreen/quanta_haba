#include "ThreadPool.h"
#include <algorithm>
#include <cstdlib>

namespace hg {

namespace {
thread_local bool t_insideParallel = false;

// Sets t_insideParallel for a scope and restores it even if an exception escapes.
struct InsideParallel {
    bool previous;
    InsideParallel() : previous(t_insideParallel) { t_insideParallel = true; }
    ~InsideParallel() { t_insideParallel = previous; }
};
}

ThreadPool& ThreadPool::instance() {
    static ThreadPool pool([] {
        unsigned n = std::thread::hardware_concurrency();
        if (const char* env = std::getenv("HABAGFX_THREADS")) {
            int v = std::atoi(env);
            if (v > 0) n = static_cast<unsigned>(v);
        }
        if (n == 0) n = 4;
        return n > 1 ? n - 1 : 0u;  // caller thread participates
    }());
    return pool;
}

ThreadPool::ThreadPool(unsigned threads) { start(threads); }
ThreadPool::~ThreadPool() { stop(); }

void ThreadPool::start(unsigned threads) {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        stopping_ = false;
    }
    for (unsigned i = 0; i < threads; ++i) workers_.emplace_back([this] { workerLoop(); });
    workerCount_.store(threads);
}

void ThreadPool::stop() {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        stopping_ = true;
    }
    cv_.notify_all();
    for (auto& t : workers_) t.join();
    workers_.clear();
    workerCount_.store(0);
}

void ThreadPool::resize(unsigned threads) {
    std::unique_lock<std::shared_mutex> exclusive(resizeMutex_);  // no jobs in flight
    stop();
    start(threads);
}

bool ThreadPool::runOneChunk(Job& job) {
    size_t lo = job.next.fetch_add(job.grain);
    if (lo >= job.end) return false;
    size_t hi = lo + job.grain < job.end ? lo + job.grain : job.end;
    try {
        (*job.fn)(lo, hi);
    } catch (...) {
        // Record the first failure and stop handing out further chunks; the
        // submitter rethrows after every worker has let go of the job.
        std::lock_guard<std::mutex> lk(job.errorMutex);
        if (!job.error) job.error = std::current_exception();
        size_t next = job.next.exchange(job.end);
        if (next < job.end) job.remaining.fetch_sub(job.end - next);
    }
    job.remaining.fetch_sub(hi - lo);
    return true;
}

ThreadPool::Job* ThreadPool::pickJob() {
    Job* best = nullptr;
    for (Job* j : jobs_) {
        if (j->next.load() >= j->end) continue;  // fully claimed
        if (!best || j->active < best->active) best = j;
    }
    return best;
}

void ThreadPool::workerLoop() {
    t_insideParallel = true;  // nested parallelFor inside a chunk runs inline
    std::unique_lock<std::mutex> lk(mutex_);
    for (;;) {
        Job* job = nullptr;
        cv_.wait(lk, [&] { return stopping_ || (job = pickJob()) != nullptr; });
        if (stopping_) return;
        ++job->active;
        lk.unlock();
        runOneChunk(*job);
        lk.lock();
        // The job lives on its submitter's stack: the submitter only returns once
        // `active` is back to zero, so `job` stays valid until this decrement.
        --job->active;
        doneCv_.notify_all();
    }
}

void ThreadPool::parallelFor(size_t begin, size_t end, size_t grain,
                             const std::function<void(size_t, size_t)>& fn) {
    if (end <= begin) return;
    if (grain == 0) grain = 1;
    const size_t count = end - begin;
    // Nested calls and tiny workloads run inline.
    if (count <= grain || t_insideParallel) {
        for (size_t lo = begin; lo < end; lo += grain) fn(lo, lo + grain < end ? lo + grain : end);
        return;
    }
    // Held for the whole job: resize() cannot change workers_ underneath us.
    std::shared_lock<std::shared_mutex> shared(resizeMutex_);
    if (workers_.empty()) {
        for (size_t lo = begin; lo < end; lo += grain) fn(lo, lo + grain < end ? lo + grain : end);
        return;
    }
    Job job;
    job.fn = &fn;
    job.end = end;
    job.grain = grain;
    job.next.store(begin);
    job.remaining.store(count);
    {
        std::lock_guard<std::mutex> lk(mutex_);
        jobs_.push_back(&job);
    }
    cv_.notify_all();
    {
        InsideParallel inside;
        while (runOneChunk(job)) {
        }
    }
    {
        std::unique_lock<std::mutex> lk(mutex_);
        doneCv_.wait(lk, [&] { return job.remaining.load() == 0 && job.active == 0; });
        jobs_.erase(std::find(jobs_.begin(), jobs_.end(), &job));
    }
    if (job.error) std::rethrow_exception(job.error);
}

} // namespace hg
