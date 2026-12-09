#ifndef NEFORCE_TESTS_FIBER_HELPER_HPP__
#define NEFORCE_TESTS_FIBER_HELPER_HPP__
#include <NeForce/core/async/coroutine/fiber/fiber_frame.hpp>
namespace test {
    using namespace neforce;

    struct deferred_awaiter {
        fiber::handle parent{};

        bool await_ready() const noexcept { return false; }

        bool await_suspend(fiber::handle waiter) {
            parent = waiter;
            return true;
        }

        int await_resume() const noexcept { return 21; }
    };
} // namespace test
#endif // NEFORCE_TESTS_FIBER_HELPER_HPP__
