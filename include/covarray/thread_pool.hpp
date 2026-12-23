#pragma once

#include "covarray/task.hpp"

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <stop_token>
#include <thread>
#include <vector>

namespace covarray {

/// A fixed-size pool of worker threads running `Task`s from one shared FIFO
/// queue.
///
/// Lifetime and cancellation:
///
/// - Destroying the pool drains it: every task already submitted runs to
///   completion, then the workers are joined. A task may itself call
///   `submit()` while the pool drains; that task runs too.
/// - `request_stop()` cancels instead: queued tasks that haven't started
///   are dropped (destroyed without running), and each running task's stop
///   token reports `stop_requested()`, so a long task can return early. It
///   doesn't interrupt anything by force; tasks that ignore the token run
///   to completion. After it, `submit()` refuses new tasks.
///
/// Each task receives the stop token of the worker running it; every worker's
/// token fires together on `request_stop()`, so to a task it acts as "the
/// pool's" token.
///
/// An exception escaping a task terminates the program (`std::jthread`'s
/// behavior), deliberately not caught: the library reports errors as values
/// (ADR-003), so tasks aren't expected to throw.
///
/// Thread safety: `submit()`, `request_stop()` and `size()` may be called
/// concurrently from any thread, including from inside a task.
class ThreadPool {
  public:
    /// `threads == 0` uses `std::thread::hardware_concurrency()`, or 1 if
    /// that can't be determined (it may return 0).
    explicit ThreadPool(unsigned threads = 0);

    ThreadPool(const ThreadPool&) = delete;
    auto operator=(const ThreadPool&) -> ThreadPool& = delete;
    ThreadPool(ThreadPool&&) = delete;
    auto operator=(ThreadPool&&) -> ThreadPool& = delete;

    /// Drains the queue, then joins every worker (see above).
    ~ThreadPool();

    /// Queues `task` to run on some worker. Returns `false`, without queuing
    /// it, if `request_stop()` has already been called. Precondition
    /// (asserted): `task` is non-empty.
    [[nodiscard]] auto submit(Task task) -> bool;

    /// Drops queued tasks and signals running ones to stop (see above).
    /// Idempotent; returns without waiting for running tasks to finish.
    auto request_stop() -> void;

    /// Number of worker threads, fixed at construction.
    [[nodiscard]] auto size() const noexcept -> std::size_t {
        return workers_.size();
    }

  private:
    auto worker_loop(const std::stop_token& token) -> void;

    std::mutex mutex_;
    /// `_any` because only it has the `wait` overload that also wakes on a
    /// `std::stop_token`, which is how workers notice `request_stop()`.
    std::condition_variable_any cv_;
    std::deque<Task> queue_; // guarded by mutex_
    bool closing_ = false;   // guarded by mutex_; set by the destructor
    bool stopping_ = false;  // guarded by mutex_; set by request_stop()

    /// Declared last so it's destroyed first: if the constructor throws
    /// partway through starting workers, the already-started ones are
    /// stopped and joined (by `std::jthread`'s destructor) while the mutex,
    /// condition variable and queue they use still exist.
    std::vector<std::jthread> workers_;
};

} // namespace covarray
