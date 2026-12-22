#include "covarray/task.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <stop_token>
#include <type_traits>
#include <utility>

namespace {

using covarray::Task;
using covarray::detail::UniqueTask;

// Both are move-only: copying a task that owns move-only state can't work.
static_assert(!std::is_copy_constructible_v<Task>);
static_assert(std::is_nothrow_move_constructible_v<Task>);
static_assert(!std::is_copy_constructible_v<UniqueTask>);
static_assert(std::is_nothrow_move_constructible_v<UniqueTask>);

#ifdef __cpp_lib_move_only_function
static_assert(std::is_same_v<Task, std::move_only_function<void(std::stop_token)>>);
#else
static_assert(std::is_same_v<Task, UniqueTask>);
#endif

// The same behavioral contract, checked against both `Task` (whichever
// type this toolchain picked) and the fallback directly, so the fallback is
// exercised even where `std::move_only_function` exists.
template <typename T> class TaskContract : public ::testing::Test {};
using TaskTypes = ::testing::Types<Task, UniqueTask>;
TYPED_TEST_SUITE(TaskContract, TaskTypes);

TYPED_TEST(TaskContract, DefaultConstructedIsEmpty) {
    const TypeParam task;
    EXPECT_FALSE(static_cast<bool>(task));
}

TYPED_TEST(TaskContract, InvokesTheStoredCallable) {
    int calls = 0;
    TypeParam task = [&calls](const std::stop_token& /*unused*/) -> void {
        ++calls;
    };
    ASSERT_TRUE(static_cast<bool>(task));
    task(std::stop_token{});
    task(std::stop_token{});
    EXPECT_EQ(calls, 2);
}

TYPED_TEST(TaskContract, AcceptsAMoveOnlyCallable) {
    auto owned = std::make_unique<int>(41);
    int seen = 0;
    TypeParam task = [p = std::move(owned), &seen](const std::stop_token& /*unused*/) -> void {
        seen = *p + 1;
    };
    task(std::stop_token{});
    EXPECT_EQ(seen, 42);
}

TYPED_TEST(TaskContract, NamedMoveOnlyCallableNeedsStdMove) {
    int seen = 0;
    auto fn = [p = std::make_unique<int>(7), &seen](const std::stop_token& /*unused*/) -> void {
        seen = *p;
    };
    TypeParam task = std::move(fn);
    task(std::stop_token{});
    EXPECT_EQ(seen, 7);
}

TYPED_TEST(TaskContract, AcceptsAFunctionPointer) {
    static int calls = 0;
    calls = 0;
    TypeParam task = +[](const std::stop_token& /*unused*/) -> void {
        ++calls;
    };
    task(std::stop_token{});
    EXPECT_EQ(calls, 1);
}

TYPED_TEST(TaskContract, PassesTheStopTokenThrough) {
    std::stop_source source;
    bool saw_stop = false;
    TypeParam task = [&saw_stop](const std::stop_token& token) -> void {
        saw_stop = token.stop_requested();
    };

    task(source.get_token());
    EXPECT_FALSE(saw_stop);

    source.request_stop();
    task(source.get_token());
    EXPECT_TRUE(saw_stop);
}

TYPED_TEST(TaskContract, MoveTransfersTheCallable) {
    int calls = 0;
    TypeParam source = [&calls](const std::stop_token& /*unused*/) -> void {
        ++calls;
    };
    TypeParam target = std::move(source);
    ASSERT_TRUE(static_cast<bool>(target));
    target(std::stop_token{});
    EXPECT_EQ(calls, 1);
}

TYPED_TEST(TaskContract, MoveAssignmentReplacesAndDestroysThePreviousCallable) {
    auto first_state = std::make_shared<int>(0);
    const std::weak_ptr<int> first_alive = first_state;
    TypeParam task = [s = std::move(first_state)](const std::stop_token& /*unused*/) -> void {
        ++*s;
    };

    int second_calls = 0;
    task = TypeParam([&second_calls](const std::stop_token& /*unused*/) -> void {
        ++second_calls;
    });

    EXPECT_TRUE(first_alive.expired());
    task(std::stop_token{});
    EXPECT_EQ(second_calls, 1);
}

TYPED_TEST(TaskContract, DestroysTheCallableWithTheTask) {
    auto state = std::make_shared<int>(0);
    const std::weak_ptr<int> alive = state;
    {
        const TypeParam task = [s = std::move(state)](const std::stop_token& /*unused*/) -> void {
            ++*s;
        };
        EXPECT_FALSE(alive.expired());
    }
    EXPECT_TRUE(alive.expired());
}

TYPED_TEST(TaskContract, RejectsCallablesWithTheWrongSignature) {
    static_assert(!std::is_constructible_v<TypeParam, void (*)(int)>);
    static_assert(!std::is_constructible_v<TypeParam, void (*)()>);
    static_assert(!std::is_constructible_v<TypeParam, int>);
}

// Fallback-only: the standard leaves a moved-from `std::move_only_function`
// unspecified, but `UniqueTask` guarantees it's empty. This also proves the
// converting constructor doesn't hijack moves: had it wrapped `source`
// inside `target` instead of the move constructor running, `source` would
// still be non-empty.
TEST(UniqueTask, MoveLeavesTheSourceEmpty) {
    int calls = 0;
    UniqueTask source = [&calls](const std::stop_token& /*unused*/) -> void {
        ++calls;
    };
    UniqueTask target = std::move(source);
    // NOLINTNEXTLINE(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
    EXPECT_FALSE(static_cast<bool>(source));
    target(std::stop_token{});
    EXPECT_EQ(calls, 1);
}

// Fallback-only: passing a named move-only callable without `std::move`
// would need a copy that doesn't exist. `UniqueTask` takes its callable by
// value, so this shows up as "not constructible"; libstdc++'s
// `std::move_only_function` instead accepts the overload and fails with a
// hard error inside its constructor, so the trait can't check it there.
TEST(UniqueTask, IsNotConstructibleFromANamedMoveOnlyCallable) {
    auto fn = [p = std::make_unique<int>(0)](const std::stop_token& /*unused*/) -> void {};
    static_assert(!std::is_constructible_v<UniqueTask, decltype(fn)&>);
    static_assert(std::is_constructible_v<UniqueTask, decltype(fn)&&>);
}

} // namespace
