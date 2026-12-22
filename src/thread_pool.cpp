#include "covarray/thread_pool.hpp"

#include <algorithm>
#include <cassert>
#include <utility>

namespace covarray {

namespace {

[[nodiscard]] auto resolve_thread_count(unsigned threads) noexcept -> unsigned {
    if (threads != 0) {
        return threads;
    }
    return std::max(1U, std::thread::hardware_concurrency());
}

} // namespace

ThreadPool::ThreadPool(unsigned threads) {
    const auto count = resolve_thread_count(threads);
    workers_.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        // `std::jthread` passes the callable its own stop token as the
        // first argument when the callable accepts one.
        workers_.emplace_back([this](const std::stop_token& token) -> void {
            worker_loop(token);
        });
    }
}

ThreadPool::~ThreadPool() {
    {
        const std::scoped_lock lock(mutex_);
        closing_ = true;
    }
    cv_.notify_all();
    // Join explicitly rather than leaving it to `std::jthread`'s destructor:
    // that destructor requests stop first, which would make workers abandon
    // the queue instead of draining it.
    for (auto& worker : workers_) {
        worker.join();
    }
}

auto ThreadPool::submit(Task task) -> bool {
    assert(task);
    {
        const std::scoped_lock lock(mutex_);
        if (stopping_) {
            return false;
        }
        queue_.push_back(std::move(task));
    }
    cv_.notify_one();
    return true;
}

auto ThreadPool::request_stop() -> void {
    std::deque<Task> dropped;
    {
        const std::scoped_lock lock(mutex_);
        stopping_ = true;
        dropped.swap(queue_);
    }
    // Wakes every worker blocked in `cv_.wait`, through the stop-token
    // overload; running tasks see it through the token they were given.
    for (auto& worker : workers_) {
        worker.request_stop();
    }
    // `dropped` is destroyed here, outside the lock: destroying a task
    // destroys whatever it captured, which mustn't run while holding the
    // pool's mutex (it could, say, call back into `submit()`).
}

auto ThreadPool::worker_loop(const std::stop_token& token) -> void {
    const auto has_work = [this] -> bool {
        return closing_ || !queue_.empty();
    };
    while (true) {
        Task task;
        {
            std::unique_lock lock(mutex_);
            // Returns `has_work()`'s value: `false` only when it woke
            // because stop was requested and there's nothing to do.
            if (!cv_.wait(lock, token, has_work)) {
                return;
            }
            if (queue_.empty()) {
                return; // closing, and nothing left to drain
            }
            task = std::move(queue_.front());
            queue_.pop_front();
        }
        task(token);
    }
}

} // namespace covarray
