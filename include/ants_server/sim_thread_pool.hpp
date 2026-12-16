#pragma once

// In-process worker thread pool for stepping independent active room simulations in parallel (--sim-threads).
//
// Only the pure CPU simulation/AI phase of running rooms (Room::update_simulate) runs on worker threads:
// all socket/WebSocket I/O, RoomManager map mutations, SQLite/history/replay/restart disk I/O, and LiveBoard
// publishing remain strictly on the main event-loop thread.
//
// With thread_count == 1 (e.g., --sim-threads 1), zero background std::thread workers are spawned and run()
// executes directly inline on the calling thread with zero synchronization overhead.
// With thread_count == N > 1, N - 1 background workers are spawned and the calling thread participates as the
// Nth worker, draining items dynamically via an atomic counter so heavy rooms balance cleanly across cores.

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace ants::server {

class SimThreadPool {
public:
    static constexpr size_t kDefaultMaxAutoThreads = 8;
    static constexpr size_t kMaxThreads = 64;

    /// Resolves a requested --sim-threads value:
    ///   - 0 (auto): 1 when hardware concurrency <= 1, else clamp(hw - 1, 1, kDefaultMaxAutoThreads)
    ///   - N > 0:    clamp(N, 1, kMaxThreads)
    /// Optional `hw_concurrency` overrides std::thread::hardware_concurrency() for deterministic unit tests (0 = query OS).
    static size_t resolve_threads(size_t requested, unsigned hw_concurrency = 0) noexcept;

    explicit SimThreadPool(size_t thread_count);
    ~SimThreadPool();

    SimThreadPool(const SimThreadPool&) = delete;
    SimThreadPool& operator=(const SimThreadPool&) = delete;
    SimThreadPool(SimThreadPool&&) = delete;
    SimThreadPool& operator=(SimThreadPool&&) = delete;

    /// Total threads participating in run() (1 = main thread only, no background workers; N > 1 = main thread + N-1 workers).
    size_t thread_count() const noexcept { return thread_count_; }

    /// Number of spawned background worker threads (thread_count() - 1).
    size_t background_workers() const noexcept { return workers_.size(); }

    /// Runs fn(0), fn(1), ..., fn(count - 1) across the pool and blocks until every item finishes.
    /// Must be called from one owner thread at a time (not concurrently re-entrant).
    /// If any item throws an exception, the first exception is rethrown on the calling thread after all items finish.
    void run(size_t count, const std::function<void(size_t)>& fn);

private:
    void worker_loop();

    size_t thread_count_{1};
    std::vector<std::thread> workers_;

    std::mutex mutex_;
    std::condition_variable work_cv_;
    std::condition_variable done_cv_;

    const std::function<void(size_t)>* active_fn_{nullptr};
    size_t active_count_{0};
    uint64_t generation_{0};
    size_t workers_remaining_{0};
    bool stopping_{false};
    std::exception_ptr first_exception_;

    std::atomic<size_t> next_index_{0};
};

/// Parses a --sim-threads CLI argument: accepts whole numbers 0 .. SimThreadPool::kMaxThreads (0 = auto, 1 = single-threaded).
bool parse_sim_threads(const char* text, size_t& out) noexcept;

}  // namespace ants::server
