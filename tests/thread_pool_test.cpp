#include "covarray/thread_pool.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <latch>
#include <memory>
#include <numeric>
#include <random>
#include <stop_token>
#include <thread>
#include <vector>

namespace {

using covarray::ThreadPool;

// Every test declares the state its tasks touch *before* the pool, so the
// pool (destroyed first) has joined every worker before that state goes
// away, and reads that state only after the pool's scope ends, where the
// join also makes the workers' writes visible.

// --- Construction ---

TEST(ThreadPool, UsesTheRequestedNumberOfThreads) {
    const ThreadPool pool(3);
    EXPECT_EQ(pool.size(), 3U);
}

TEST(ThreadPool, ZeroThreadsMeansAtLeastOne) {
    const ThreadPool pool(0);
    EXPECT_GE(pool.size(), 1U);
    EXPECT_EQ(ThreadPool{}.size(), pool.size());
}

TEST(ThreadPool, DestroyingAnIdlePoolReturns) {
    const ThreadPool pool(4); // no tasks: the destructor must still wake and join every worker
}

// --- Running tasks ---

TEST(ThreadPool, RunsEveryTaskExactlyOnce) {
    constexpr std::size_t task_count = 1000;
    std::vector<std::atomic<int>> runs(task_count);
    {
        ThreadPool pool(4);
        for (std::size_t i = 0; i < task_count; ++i) {
            ASSERT_TRUE(pool.submit([&runs, i](const std::stop_token& /*unused*/) -> void {
                runs.at(i).fetch_add(1, std::memory_order_relaxed);
            }));
        }
    }
    for (std::size_t i = 0; i < task_count; ++i) {
        EXPECT_EQ(runs.at(i).load(), 1) << "task " << i;
    }
}

TEST(ThreadPool, AcceptsTasksWithMoveOnlyCaptures) {
    std::atomic<int> sum{0};
    {
        ThreadPool pool(2);
        for (int i = 1; i <= 10; ++i) {
            ASSERT_TRUE(pool.submit(
                [&sum,
                 value = std::make_unique<int>(i)](const std::stop_token& /*unused*/) -> void {
                    sum += *value;
                }
            ));
        }
    }
    EXPECT_EQ(sum.load(), 55);
}

TEST(ThreadPool, SingleWorkerRunsTasksInSubmissionOrder) {
    constexpr int task_count = 100;
    std::vector<int> order; // only ever touched by the one worker
    {
        ThreadPool pool(1);
        for (int i = 0; i < task_count; ++i) {
            ASSERT_TRUE(pool.submit([&order, i](const std::stop_token& /*unused*/) -> void {
                order.push_back(i);
            }));
        }
    }
    std::vector<int> expected(task_count);
    std::ranges::iota(expected, 0);
    EXPECT_EQ(order, expected);
}

TEST(ThreadPool, RunsTasksOnWorkerThreadsNotTheCaller) {
    std::atomic<bool> ran_on_caller{false};
    const auto caller = std::this_thread::get_id();
    {
        ThreadPool pool(2);
        for (int i = 0; i < 20; ++i) {
            ASSERT_TRUE(pool.submit([&](const std::stop_token& /*unused*/) -> void {
                if (std::this_thread::get_id() == caller) {
                    ran_on_caller = true;
                }
            }));
        }
    }
    EXPECT_FALSE(ran_on_caller.load());
}

TEST(ThreadPool, UsesMoreThanOneWorkerWhenTasksOverlap) {
    // Each task blocks until both have started, so this only completes if
    // two workers run them at the same time.
    std::latch both_started{2};
    {
        ThreadPool pool(2);
        for (int i = 0; i < 2; ++i) {
            ASSERT_TRUE(pool.submit([&both_started](const std::stop_token& /*unused*/) -> void {
                both_started.arrive_and_wait();
            }));
        }
    }
    SUCCEED();
}

TEST(ThreadPool, TaskTokenIsNotStoppedDuringNormalOperation) {
    std::atomic<bool> stop_possible{false};
    std::atomic<bool> stop_requested{true};
    {
        ThreadPool pool(1);
        ASSERT_TRUE(pool.submit([&](const std::stop_token& token) -> void {
            stop_possible = token.stop_possible();
            stop_requested = token.stop_requested();
        }));
    }
    EXPECT_TRUE(stop_possible.load());
    EXPECT_FALSE(stop_requested.load());
}

TEST(ThreadPool, ATaskCanSubmitAnotherTask) {
    std::atomic<int> runs{0};
    std::latch child_ran{1};
    {
        ThreadPool pool(2);
        ASSERT_TRUE(pool.submit([&](const std::stop_token& /*unused*/) -> void {
            ++runs;
            const bool accepted = pool.submit([&](const std::stop_token& /*unused*/) -> void {
                ++runs;
                child_ran.count_down();
            });
            EXPECT_TRUE(accepted);
        }));
        child_ran.wait(); // the child runs while the pool is live, not only during drain
    }
    EXPECT_EQ(runs.load(), 2);
}

// --- Destruction drains ---

TEST(ThreadPool, DestructorRunsEveryQueuedTask) {
    // One worker held busy, so the rest of the tasks are still queued
    // (not yet started) when the destructor begins.
    std::atomic<int> runs{0};
    std::latch release{1};
    {
        ThreadPool pool(1);
        ASSERT_TRUE(pool.submit([&release](const std::stop_token& /*unused*/) -> void {
            release.wait();
        }));
        for (int i = 0; i < 50; ++i) {
            ASSERT_TRUE(pool.submit([&runs](const std::stop_token& /*unused*/) -> void {
                ++runs;
            }));
        }
        release.count_down();
    }
    EXPECT_EQ(runs.load(), 50);
}

TEST(ThreadPool, TasksSubmittedDuringDrainAlsoRun) {
    // Each task resubmits a shorter chain while the destructor is draining.
    std::atomic<int> runs{0};
    {
        ThreadPool pool(2);
        struct Chain {
            ThreadPool* pool;
            std::atomic<int>* runs;
            int remaining;
            auto operator()(const std::stop_token& /*unused*/) const -> void {
                ++*runs;
                if (remaining > 0) {
                    EXPECT_TRUE(pool->submit(Chain{pool, runs, remaining - 1}));
                }
            }
        };
        ASSERT_TRUE(pool.submit(Chain{&pool, &runs, 9}));
    }
    EXPECT_EQ(runs.load(), 10);
}

// --- request_stop cancels ---

TEST(ThreadPool, RequestStopSignalsTheRunningTask) {
    std::latch started{1};
    std::atomic<bool> saw_stop{false};
    {
        ThreadPool pool(1);
        ASSERT_TRUE(pool.submit([&](const std::stop_token& token) -> void {
            started.count_down();
            while (!token.stop_requested()) {
                std::this_thread::yield();
            }
            saw_stop = true;
        }));
        started.wait();
        pool.request_stop();
    }
    EXPECT_TRUE(saw_stop.load());
}

TEST(ThreadPool, RequestStopDropsQueuedTasksWithoutRunningThem) {
    std::latch started{1};
    std::atomic<int> queued_runs{0};
    auto state = std::make_shared<int>(0);
    const std::weak_ptr<int> state_alive = state;
    {
        ThreadPool pool(1);
        ASSERT_TRUE(pool.submit([&](const std::stop_token& token) -> void {
            started.count_down();
            while (!token.stop_requested()) {
                std::this_thread::yield();
            }
        }));
        started.wait(); // the one worker is busy, so everything below stays queued
        for (int i = 0; i < 10; ++i) {
            ASSERT_TRUE(
                pool.submit([&queued_runs, s = state](const std::stop_token& /*unused*/) -> void {
                    ++queued_runs;
                })
            );
        }
        state.reset();
        pool.request_stop();
        // Dropped means destroyed, not just skipped: their captures are gone
        // as soon as request_stop() returns.
        EXPECT_TRUE(state_alive.expired());
    }
    EXPECT_EQ(queued_runs.load(), 0);
}

TEST(ThreadPool, SubmitIsRefusedAfterRequestStop) {
    std::atomic<bool> ran{false};
    {
        ThreadPool pool(2);
        pool.request_stop();
        EXPECT_FALSE(pool.submit([&ran](const std::stop_token& /*unused*/) -> void {
            ran = true;
        }));
    }
    EXPECT_FALSE(ran.load());
}

TEST(ThreadPool, RequestStopIsIdempotent) {
    ThreadPool pool(2);
    pool.request_stop();
    pool.request_stop();
    EXPECT_FALSE(pool.submit([](const std::stop_token& /*unused*/) -> void {}));
}

TEST(ThreadPool, RequestStopDoesNotWaitForRunningTasks) {
    // The running task ignores its token and only finishes once
    // request_stop() has returned; if request_stop() waited for it, this
    // would deadlock (and the test would time out).
    std::latch started{1};
    std::latch request_stop_returned{1};
    {
        ThreadPool pool(1);
        ASSERT_TRUE(pool.submit([&](const std::stop_token& /*unused*/) -> void {
            started.count_down();
            request_stop_returned.wait();
        }));
        started.wait();
        pool.request_stop();
        request_stop_returned.count_down();
    }
    SUCCEED();
}

TEST(ThreadPool, RequestStopFromInsideATask) {
    std::atomic<bool> saw_stop{false};
    {
        ThreadPool pool(1);
        ASSERT_TRUE(pool.submit([&](const std::stop_token& token) -> void {
            pool.request_stop();
            saw_stop = token.stop_requested();
        }));
    }
    EXPECT_TRUE(saw_stop.load());
}

// --- Stress (seeded, so a failure reproduces) ---

[[nodiscard]] auto max_stress_threads() -> unsigned {
    return std::max(2U, 2 * std::thread::hardware_concurrency());
}

TEST(ThreadPoolStress, ManyTinyTasksFromConcurrentSubmitters) {
    constexpr int submitters = 4;
    constexpr int tasks_per_submitter = 25'000;
    // Fixed seed on purpose: a failing round must reproduce.
    // NOLINTNEXTLINE(bugprone-random-generator-seed,cert-msc32-c,cert-msc51-cpp)
    std::mt19937 rng(20261126);
    std::uniform_int_distribution<unsigned> thread_count(1, max_stress_threads());

    for (int round = 0; round < 3; ++round) {
        const unsigned threads = thread_count(rng);
        SCOPED_TRACE(::testing::Message() << "round " << round << ", threads " << threads);

        std::atomic<int> runs{0};
        std::atomic<int> refused{0};
        {
            ThreadPool pool(threads);
            std::vector<std::jthread> submitting;
            submitting.reserve(submitters);
            for (int s = 0; s < submitters; ++s) {
                submitting.emplace_back([&pool, &runs, &refused] -> void {
                    for (int i = 0; i < tasks_per_submitter; ++i) {
                        if (!pool.submit([&runs](const std::stop_token& /*unused*/) -> void {
                                runs.fetch_add(1, std::memory_order_relaxed);
                            })) {
                            ++refused;
                        }
                    }
                });
            }
        } // submitters joined first (declared later), then the pool drains
        EXPECT_EQ(refused.load(), 0);
        EXPECT_EQ(runs.load(), submitters * tasks_per_submitter);
    }
}

TEST(ThreadPoolStress, RepeatedConstructAndDestroy) {
    // Fixed seed on purpose: a failing round must reproduce.
    // NOLINTNEXTLINE(bugprone-random-generator-seed,cert-msc32-c,cert-msc51-cpp)
    std::mt19937 rng(11262026);
    std::uniform_int_distribution<unsigned> thread_count(1, max_stress_threads());
    std::uniform_int_distribution<int> task_count(0, 50);

    for (int cycle = 0; cycle < 100; ++cycle) {
        const unsigned threads = thread_count(rng);
        const int tasks = task_count(rng);
        SCOPED_TRACE(
            ::testing::Message() << "cycle " << cycle << ", threads " << threads << ", tasks "
                                 << tasks
        );

        std::atomic<int> runs{0};
        {
            ThreadPool pool(threads);
            for (int i = 0; i < tasks; ++i) {
                ASSERT_TRUE(pool.submit([&runs](const std::stop_token& /*unused*/) -> void {
                    ++runs;
                }));
            }
        }
        ASSERT_EQ(runs.load(), tasks);
    }
}

struct RaceCounters {
    std::atomic<int> accepted{0};
    std::atomic<int> runs{0};
    std::atomic<int> accepted_after_refusal{0};
};

// Submits `count` counting tasks, tallying how many the pool accepted, and
// how many it accepted after having already refused one from this thread.
auto submit_and_tally(ThreadPool& pool, RaceCounters& counters, int count) -> void {
    bool refused_once = false;
    for (int i = 0; i < count; ++i) {
        const bool accepted = pool.submit([&counters](const std::stop_token& /*unused*/) -> void {
            ++counters.runs;
        });
        if (!accepted) {
            refused_once = true;
            continue;
        }
        ++counters.accepted;
        if (refused_once) {
            ++counters.accepted_after_refusal;
        }
    }
}

TEST(ThreadPoolStress, RequestStopRacingConcurrentSubmitters) {
    // Submitters keep going while another thread calls request_stop(); no
    // task may run that wasn't accepted, and once a thread has seen a
    // refusal, nothing more of its is accepted.
    constexpr int submitters = 3;
    // Fixed seed on purpose: a failing round must reproduce.
    // NOLINTNEXTLINE(bugprone-random-generator-seed,cert-msc32-c,cert-msc51-cpp)
    std::mt19937 rng(26112026);
    std::uniform_int_distribution<unsigned> thread_count(1, max_stress_threads());

    for (int round = 0; round < 20; ++round) {
        const unsigned threads = thread_count(rng);
        SCOPED_TRACE(::testing::Message() << "round " << round << ", threads " << threads);

        RaceCounters counters;
        {
            ThreadPool pool(threads);
            std::vector<std::jthread> racing;
            racing.reserve(submitters + 1);
            for (int s = 0; s < submitters; ++s) {
                racing.emplace_back([&pool, &counters] -> void {
                    submit_and_tally(pool, counters, 2'000);
                });
            }
            racing.emplace_back([&pool] -> void {
                pool.request_stop();
            });
        } // racing threads joined first (declared later), then the pool
        EXPECT_LE(counters.runs.load(), counters.accepted.load());
        EXPECT_EQ(counters.accepted_after_refusal.load(), 0);
    }
}

} // namespace
