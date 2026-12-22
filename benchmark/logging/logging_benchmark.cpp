#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/logging/file_sink.hpp>
#include <NeForce/logging/log_formatter.hpp>
#include <NeForce/logging/logger.hpp>
#include <benchmark/benchmark.h>
using namespace neforce;

namespace {
    class counting_sink final : public log_sink {
    public:
        atomic<uint64_t> count{0};

        void log(const log_event&) override { count.fetch_add(1, memory_order_relaxed); }

        void flush() override {}

        NEFORCE_NODISCARD bool is_thread_safe() const noexcept override { return true; }

        NEFORCE_NODISCARD bool is_fork_safe() const noexcept override { return true; }
    };

    class slow_sink final : public log_sink {
    public:
        void log(const log_event&) override {
            uint64_t value = 0x9e3779b97f4a7c15ULL;
            for (uint64_t i = 0; i < 512; ++i) {
                value ^= value << 13;
                value ^= value >> 7;
                value ^= value << 17;
            }
            benchmark::DoNotOptimize(value);
        }

        void flush() override {}

        NEFORCE_NODISCARD bool is_thread_safe() const noexcept override { return true; }

        NEFORCE_NODISCARD bool is_fork_safe() const noexcept override { return true; }
    };

    shared_ptr<log_sink> make_counting_sink() { return make_shared<counting_sink>(); }

    shared_ptr<logger> make_sync_logger(const char* name, shared_ptr<log_sink> sink) {
        auto log = make_shared<logger>(name);
        log->set_level(log_level::TRACE);
        log->add_sink(move(sink));
        return log;
    }

    struct async_fixture {
        shared_ptr<thread_pool> pool;
        shared_ptr<logger> log;

        async_fixture() {
            pool = make_shared<thread_pool>();
            pool->start(1);
            log = make_shared<logger>("bench.async");
            log->set_level(log_level::TRACE);
            log->add_sink(make_counting_sink());
            log->enable_async(pool, 8192, overflow_policy::block);
        }

        ~async_fixture() {
            log->disable_async();
            pool->stop();
        }
    };

    async_fixture& shared_async() {
        static async_fixture fixture;
        return fixture;
    }

    struct overflow_fixture {
        shared_ptr<thread_pool> pool;
        shared_ptr<logger> log;

        explicit overflow_fixture(overflow_policy policy) {
            pool = make_shared<thread_pool>();
            pool->start(1);
            log = make_shared<logger>("bench.async.overflow");
            log->set_level(log_level::TRACE);
            log->add_sink(make_shared<slow_sink>());
            log->enable_async(pool, 1, policy);
        }

        ~overflow_fixture() {
            log->disable_async();
            pool->stop();
        }
    };

    overflow_fixture& shared_discard() {
        static overflow_fixture fixture(overflow_policy::discard);
        return fixture;
    }

    overflow_fixture& shared_overrun() {
        static overflow_fixture fixture(overflow_policy::overrun_oldest);
        return fixture;
    }

    path benchmark_dir() {
        const path dir(".tmp/logging-benchmark");
        filesystem::create_directories(dir);
        return dir;
    }

    path benchmark_file(const string& name) {
        return benchmark_dir() / path(name + "_" + to_string(steady_clock::now().since_epoch().count()) + ".log");
    }

    string make_message(const size_t size) {
        string message;
        for (size_t i = 0; i < size; ++i) {
            message.push_back('x');
        }
        return message;
    }

    void run_async_loop(benchmark::State& state, const source_location& loc, const bool formatted) {
        auto& fixture = shared_async();
        for (auto _: state) {
            if (formatted) {
                fixture.log->log(log_level::INFO, log_format_args("user={} value={} ratio={:.2f}", 12345, 42, 0.74),
                                 loc);
            } else {
                fixture.log->log(log_level::INFO, "msg", loc);
            }
        }
        fixture.log->flush();
        state.SetItemsProcessed(state.iterations());
    }

    void run_overflow_loop(benchmark::State& state, overflow_fixture& fixture, const source_location& loc) {
        for (auto _: state) {
            fixture.log->log(log_level::INFO, "msg", loc);
        }
        fixture.log->flush();
        state.SetItemsProcessed(state.iterations());
    }
} // namespace

void BM_LogSync(benchmark::State& state) {
    auto log = make_sync_logger("bench.sync", make_counting_sink());
    const source_location loc{"logging_benchmark.cpp", "BM_LogSync", 1};
    for (auto _: state) {
        log->log(log_level::INFO, "msg", loc);
    }
    state.SetItemsProcessed(state.iterations());
}

void BM_LogSyncFormatted(benchmark::State& state) {
    auto log = make_sync_logger("bench.sync.formatted", make_counting_sink());
    const source_location loc{"logging_benchmark.cpp", "BM_LogSyncFormatted", 1};
    for (auto _: state) {
        log->log_formatted(log_level::INFO, "user={} value={} ratio={:.2f}", loc, 12345, 42, 0.74);
    }
    state.SetItemsProcessed(state.iterations());
}

void BM_LogSyncFormattedShort(benchmark::State& state) {
    auto log = make_sync_logger("bench.sync.formatted.short", make_counting_sink());
    const source_location loc{"logging_benchmark.cpp", "BM_LogSyncFormattedShort", 1};
    for (auto _: state) {
        log->log_formatted(log_level::INFO, "{}", loc, 12345);
    }
    state.SetItemsProcessed(state.iterations());
}

void BM_LogSyncMessage(benchmark::State& state) {
    auto log = make_sync_logger("bench.sync.message", make_counting_sink());
    const source_location loc{"logging_benchmark.cpp", "BM_LogSyncMessage", 1};
    const string message = make_message(static_cast<size_t>(state.range(0)));
    const string_view view = message.view();
    for (auto _: state) {
        log->log_formatted(log_level::INFO, "{}", loc, view);
    }
    state.SetItemsProcessed(state.iterations());
}

void BM_LogSyncFile(benchmark::State& state) {
    const path file_path = benchmark_file("sync");
    auto sink = make_shared<file_sink>(file_path, 1_GB, false, 0, false);
    sink->set_formatter(make_unique<log_formatter>("{message}"));
    auto log = make_sync_logger("bench.sync.file", sink);
    const source_location loc{"logging_benchmark.cpp", "BM_LogSyncFile", 1};
    for (auto _: state) {
        log->log(log_level::INFO, "msg", loc);
    }
    log->flush();
    state.SetItemsProcessed(state.iterations());
    log->clear_sinks();
    sink.reset();
    filesystem::remove(file_path);
}

void BM_LogSyncFileChecked(benchmark::State& state) {
    const path file_path = benchmark_file("sync_checked");
    auto sink = make_shared<file_sink>(file_path, 1_GB, false, 0, true);
    sink->set_formatter(make_unique<log_formatter>("{message}"));
    auto log = make_sync_logger("bench.sync.file.checked", sink);
    const source_location loc{"logging_benchmark.cpp", "BM_LogSyncFileChecked", 1};
    for (auto _: state) {
        log->log(log_level::INFO, "msg", loc);
    }
    log->flush();
    state.SetItemsProcessed(state.iterations());
    log->clear_sinks();
    sink.reset();
    filesystem::remove(file_path);
}

void BM_LogAsync(benchmark::State& state) {
    const source_location loc{"logging_benchmark.cpp", "BM_LogAsync", 1};
    run_async_loop(state, loc, false);
}

void BM_LogAsyncFormatted(benchmark::State& state) {
    const source_location loc{"logging_benchmark.cpp", "BM_LogAsyncFormatted", 1};
    run_async_loop(state, loc, true);
}

void BM_LogAsyncFile(benchmark::State& state) {
    const path file_path = benchmark_file("async");
    auto sink = make_shared<file_sink>(file_path, 1_GB, false, 0, false);
    sink->set_formatter(make_unique<log_formatter>("{message}"));
    auto log = make_shared<logger>("bench.async.file");
    log->set_level(log_level::TRACE);
    log->add_sink(sink);
    auto pool = make_shared<thread_pool>();
    pool->start(1);
    log->enable_async(pool, 8192, overflow_policy::block);
    const source_location loc{"logging_benchmark.cpp", "BM_LogAsyncFile", 1};
    for (auto _: state) {
        log->log(log_level::INFO, "msg", loc);
    }
    log->flush();
    state.SetItemsProcessed(state.iterations());
    log->disable_async();
    pool->stop();
    log->clear_sinks();
    sink.reset();
    filesystem::remove(file_path);
}

void BM_LogAsyncDiscardQueueFull(benchmark::State& state) {
    const source_location loc{"logging_benchmark.cpp", "BM_LogAsyncDiscardQueueFull", 1};
    run_overflow_loop(state, shared_discard(), loc);
}

void BM_LogAsyncOverrunQueueFull(benchmark::State& state) {
    const source_location loc{"logging_benchmark.cpp", "BM_LogAsyncOverrunQueueFull", 1};
    run_overflow_loop(state, shared_overrun(), loc);
}

void BM_LogSyncDisabled(benchmark::State& state) {
    auto log = make_sync_logger("bench.sync.disabled", make_counting_sink());
    log->set_level(log_level::WARN);
    const source_location loc{"logging_benchmark.cpp", "BM_LogSyncDisabled", 1};
    for (auto _: state) {
        log->log(log_level::DEBUG, "msg", loc);
    }
    state.SetItemsProcessed(state.iterations());
}

void BM_LogFormatter(benchmark::State& state) {
    log_formatter formatter("[{time}] [{level}] {name} {message}");
    log_event event;
    event.dt = datetime::now();
    event.level = log_level::INFO;
    event.message = "msg";
    event.logger_name = "bench.formatter";
    event.loc = source_location{"logging_benchmark.cpp", "BM_LogFormatter", 1};
    event.context = make_shared<flat_unordered_map<string, string>>();
    for (auto _: state) {
        const string line = formatter.format(event);
        benchmark::DoNotOptimize(line.size());
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_LogSync)->ThreadRange(1, 4)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_LogSyncFormatted)->ThreadRange(1, 4)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_LogSyncFormattedShort)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_LogSyncMessage)->Arg(16)->Arg(64)->Arg(256)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_LogSyncFile)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_LogSyncFileChecked)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_LogAsync)->ThreadRange(1, 4)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_LogAsyncFormatted)->ThreadRange(1, 4)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_LogAsyncFile)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_LogAsyncDiscardQueueFull)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_LogAsyncOverrunQueueFull)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_LogSyncDisabled)->Unit(benchmark::kNanosecond);

void BM_LogFormatterReuse(benchmark::State& state) {
    log_formatter formatter("[{time}] [{level}] {name} {message}");
    log_event event;
    event.dt = datetime::now();
    event.level = log_level::INFO;
    event.message = "msg";
    event.logger_name = "bench.formatter";
    event.loc = source_location{"logging_benchmark.cpp", "BM_LogFormatterReuse", 1};
    event.context = make_shared<flat_unordered_map<string, string>>();
    string buffer;
    for (auto _: state) {
        formatter.format_to(event, buffer);
        benchmark::DoNotOptimize(buffer.size());
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_LogFormatter)->Unit(benchmark::kNanosecond);
BENCHMARK(BM_LogFormatterReuse)->Unit(benchmark::kNanosecond);

BENCHMARK_MAIN();
