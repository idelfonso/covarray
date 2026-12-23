#pragma once

#include <cassert>
#include <concepts>
#include <functional>
#include <memory>
#include <stop_token>
#include <utility>
#include <version>

namespace covarray {

namespace detail {

/// Fallback for `Task` on standard libraries without C++23's
/// `std::move_only_function` (libc++ as of LLVM 23.1, AppleClang).
///
/// Holds any callable that can be called as `fn(std::stop_token)` --
/// including move-only ones, such as a lambda capturing a
/// `std::unique_ptr`, which `std::function` can't hold. The callable lives
/// on the heap behind a `unique_ptr` to an abstract `Base`; that
/// `unique_ptr` is also what makes `UniqueTask` itself move-only.
///
/// Only covers what `ThreadPool` needs: one fixed signature, no
/// small-buffer optimization (each non-empty task allocates once). Always
/// compiled, not only where it's the fallback, so it's tested on every
/// toolchain.
class UniqueTask {
  public:
    UniqueTask() = default;

    /// Implicit, like `std::move_only_function`'s, so a lambda converts
    /// straight to a task (`pool.submit([](std::stop_token) {...})`).
    /// Takes the callable by value: the compiler deduces the type to store,
    /// and a named move-only lambda must be passed with `std::move`. The
    /// `same_as` check keeps a `UniqueTask` from being wrapped inside
    /// another one instead of being moved.
    template <typename F>
        requires(!std::same_as<F, UniqueTask>) && std::invocable<F&, std::stop_token>
    UniqueTask(F fn) // NOLINT(cppcoreguidelines-explicit-constructor)
        : impl_(std::make_unique<Model<F>>(std::move(fn))) {}

    [[nodiscard]] explicit operator bool() const noexcept {
        return impl_ != nullptr;
    }

    /// Precondition (asserted): non-empty, same as `std::move_only_function`.
    auto operator()(std::stop_token token) -> void {
        assert(impl_ != nullptr);
        impl_->call(std::move(token));
    }

  private:
    struct Base {
        Base() = default;
        Base(const Base&) = delete;
        auto operator=(const Base&) -> Base& = delete;
        Base(Base&&) = delete;
        auto operator=(Base&&) -> Base& = delete;
        virtual ~Base() = default;

        virtual auto call(std::stop_token token) -> void = 0;
    };

    template <typename F> struct Model final : Base {
        explicit Model(F fn) : fn_(std::move(fn)) {}

        auto call(std::stop_token token) -> void override {
            fn_(std::move(token));
        }

        F fn_;
    };

    std::unique_ptr<Base> impl_;
};

} // namespace detail

// A unit of work for `ThreadPool`. It receives the pool's stop token so a
// long-running task can notice cancellation and return early. Uses
// `std::move_only_function` where the standard library provides it
// (libstdc++), otherwise `detail::UniqueTask`; both are move-only and
// accept move-only callables, so callers can't tell the difference.
#ifdef __cpp_lib_move_only_function
using Task = std::move_only_function<void(std::stop_token)>;
#else
using Task = detail::UniqueTask;
#endif

} // namespace covarray
