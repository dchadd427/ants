#include "ants_server/sim_thread_pool.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>

namespace ants::server {

size_t SimThreadPool::resolve_threads(size_t requested, unsigned hw_concurrency) noexcept {
    if (requested > 0u) return std::min<size_t>(requested, kMaxThreads);
    const unsigned hw = hw_concurrency > 0u ? hw_concurrency : std::thread::hardware_concurrency();
    if (hw <= 1u) return 1u;
    return std::max<size_t>(1u, std::min<size_t>(kDefaultMaxAutoThreads, static_cast<size_t>(hw - 1u)));
}

bool parse_sim_threads(const char* text, size_t& out) noexcept {
    if (text == nullptr || *text == '\0') return false;
    if (*text == '+' || *text == '-' || *text == ' ' || *text == '\t') return false;
    errno = 0;
    char* end = nullptr;
    const unsigned long long v = std::strtoull(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0' || v > static_cast<unsigned long long>(SimThreadPool::kMaxThreads)) return false;
    out = static_cast<size_t>(v);
    return true;
}

SimThreadPool::SimThreadPool(size_t thread_count)
    : thread_count_(std::max<size_t>(1u, std::min<size_t>(thread_count, kMaxThreads))) {
    if (thread_count_ <= 1u) return;
    const size_t bg = thread_count_ - 1u;
    workers_.reserve(bg);
    try {
        for (size_t i = 0; i < bg; ++i) {
            workers_.emplace_back(&SimThreadPool::worker_loop, this);
        }
    } catch (...) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        work_cv_.notify_all();
        for (std::thread& t : workers_) {
            if (t.joinable()) t.join();
        }
        workers_.clear();
        thread_count_ = 1u;
        throw;
    }
}

SimThreadPool::~SimThreadPool() {
    if (workers_.empty()) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    work_cv_.notify_all();
    for (std::thread& t : workers_) {
        if (t.joinable()) t.join();
    }
}

void SimThreadPool::run(size_t count, const std::function<void(size_t)>& fn) {
    if (count == 0u || !fn) return;
    if (workers_.empty() || count == 1u) {
        for (size_t i = 0; i < count; ++i) fn(i);
        return;
    }

    next_index_.store(0u, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        active_fn_ = &fn;
        active_count_ = count;
        first_exception_ = nullptr;
        workers_remaining_ = workers_.size();
        ++generation_;
    }
    work_cv_.notify_all();

    // Main thread participates alongside the background workers to avoid oversubscription.
    for (;;) {
        const size_t idx = next_index_.fetch_add(1u, std::memory_order_relaxed);
        if (idx >= count) break;
        try {
            fn(idx);
        } catch (...) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!first_exception_) first_exception_ = std::current_exception();
        }
    }

    std::exception_ptr ex;
    {
        std::unique_lock<std::mutex> lock(mutex_);
        done_cv_.wait(lock, [this]() { return workers_remaining_ == 0u; });
        active_fn_ = nullptr;
        active_count_ = 0u;
        ex = first_exception_;
        first_exception_ = nullptr;
    }
    if (ex) std::rethrow_exception(ex);
}

void SimThreadPool::worker_loop() {
    uint64_t seen_generation = 0u;
    for (;;) {
        const std::function<void(size_t)>* fn = nullptr;
        size_t count = 0u;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            work_cv_.wait(lock, [this, seen_generation]() {
                return stopping_ || generation_ != seen_generation;
            });
            if (stopping_) return;
            seen_generation = generation_;
            fn = active_fn_;
            count = active_count_;
        }

        for (;;) {
            const size_t idx = next_index_.fetch_add(1u, std::memory_order_relaxed);
            if (idx >= count) break;
            try {
                (*fn)(idx);
            } catch (...) {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!first_exception_) first_exception_ = std::current_exception();
            }
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (--workers_remaining_ == 0u) {
                done_cv_.notify_one();
            }
        }
    }
}

}  // namespace ants::server
