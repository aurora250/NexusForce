#ifndef NEFORCE_TESTS_ASYNC_TEST_HELPER_HPP__
#define NEFORCE_TESTS_ASYNC_TEST_HELPER_HPP__
#include <NeForce/core/async/coroutine/task.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/utility/optional.hpp>
namespace test {
#ifdef NEFORCE_STANDARD_20
    using namespace neforce;

    template <typename T>
    struct coroutine_state {
        optional<result<T>> outcome;
        bool done{false};
    };

    template <typename T>
    task<void> coroutine_body(task<result<T>> body, shared_ptr<coroutine_state<T>> state) {
        try {
            state->outcome = co_await _NEFORCE move(body);
        } catch (const system_exception& e) {
            state->outcome = neforce::unexpected(e.code());
        } catch (...) {
            state->outcome = neforce::unexpected(make_error_code(errc::io_error));
        }
        state->done = true;
        co_return;
    }

    template <typename T>
    result<T> run(reactor& ctx, task<result<T>> body, milliseconds timeout = milliseconds(5000)) {
        auto state = make_shared<coroutine_state<T>>();
        detach(spawn(any_executor(ctx.get_executor()), coroutine_body<T>(_NEFORCE move(body), state)));

        const auto deadline = steady_clock::now() + timeout;
        while (!state->done && steady_clock::now() < deadline) {
            ctx.run_one(50);
        }
        if (!state->done) {
            return neforce::unexpected(make_error_code(errc::timed_out));
        }
        return _NEFORCE move(*state->outcome);
    }
#endif
} // namespace test
#endif // NEFORCE_TESTS_ASYNC_TEST_HELPER_HPP__
