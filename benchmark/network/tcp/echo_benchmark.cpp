// TCP echo server throughput and round-trip latency benchmark.
//
// The server is the same single-reactor echo service as the lecture example.
// Each client connection sends one message at a time and waits for its echo,
// so every sample is a complete request/response round trip. Connection setup
// and warmup happen before the measured window; disconnects happen after it.
#include <NeForce/core/algorithm/algorithm.hpp>
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/async/coroutine/async_scope.hpp>
#include <NeForce/core/async/coroutine/task.hpp>
#include <NeForce/core/async/execution/any_executor.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/async/io/stream.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/sync/barrier.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_client.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include <benchmark/benchmark.h>
using namespace neforce;

namespace {
    constexpr int64_t echo_batch = 500;
    constexpr int64_t echo_warmup = 50;

    task<void> echo_connection(tcp_socket peer) {
        char buffer[64 * 1024];
        for (;;) {
            const auto received = co_await peer.async_read_some(buffer);
            if (!received || *received == 0) {
                co_return;
            }
            const auto written = co_await async_write(peer, memory_view<const char>(buffer, *received));
            if (!written) {
                co_return;
            }
        }
    }

    task<void> echo_serve(reactor& ctx, tcp_acceptor& acceptor, shared_ptr<async_scope> scope) {
        for (;;) {
            auto peer = co_await acceptor.async_accept();
            if (!peer) {
                co_return;
            }
            peer->set_tcp_nodelay(true);
            scope->spawn(echo_connection(move(*peer)));
        }
    }

    class echo_server {
    public:
        bool start() {
            try {
                acceptor_.open(ip_address::loopback(ports(0)));
                const auto local = acceptor_.local_endpoint();
                if (!local) {
                    return false;
                }
                port_ = local->port();
                scope_ = make_shared<async_scope>(any_executor(ctx_.get_executor()));
                scope_->spawn(echo_serve(ctx_, acceptor_, scope_));
                worker_.start([this] { ctx_.run(); });
                return true;
            } catch (...) {
                return false;
            }
        }

        void stop() {
            if (!scope_) {
                return;
            }
            ctx_.post([scope = scope_] { scope->cancel(); });
            try {
                static_cast<void>(sync_wait(scope_->join()));
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception&) {
            }
            ctx_.stop();
            if (worker_.joinable()) {
                worker_.join();
            }
            scope_.reset();
        }

        ~echo_server() { stop(); }

        NEFORCE_NODISCARD ports port() const noexcept { return port_; }

    private:
        reactor ctx_;
        tcp_acceptor acceptor_;
        shared_ptr<async_scope> scope_;
        thread worker_;
        ports port_{};
    };

    struct worker_result {
        vector<uint32_t> latency_us;
        int64_t failures{0};
    };

    NEFORCE_NODISCARD uint32_t elapsed_us(const steady_clock::time_point& begin, const steady_clock::time_point& end) {
        return static_cast<uint32_t>(duration<double, micro>(end - begin).count());
    }

    NEFORCE_NODISCARD bool echo_round_trip(tcp_client& client, const string& message, vector<char>& received) {
        if (!client.send_all(message.data(), message.size())) {
            return false;
        }
        if (!client.receive_exact(memory_view<char>(received.data(), received.size()))) {
            return false;
        }
        for (size_t i = 0; i < received.size(); ++i) {
            if (received[i] != message[i]) {
                return false;
            }
        }
        return true;
    }

    void run_client(ports port, size_t payload_size, int64_t warmup, barrier<>& start, barrier<>& done,
                    worker_result& result) {
        bool started = false;
        bool finished = false;
        try {
            reactor ctx;
            tcp_client client(ctx);
            client.set_exception_handler([](const exception&) {});
            client.set_connect_timeout(milliseconds(10000));
            client.set_send_timeout(milliseconds(10000));
            client.set_recv_timeout(milliseconds(10000));

            const string message(payload_size, 'x');
            vector<char> received(payload_size);
            bool connected = false;
            try {
                connected = client.connect("127.0.0.1", port);
                if (connected) {
                    client.socket().set_tcp_nodelay(true);
                    for (int64_t i = 0; i < warmup; ++i) {
                        if (!echo_round_trip(client, message, received)) {
                            connected = false;
                            break;
                        }
                    }
                }
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                connected = false;
            }
            if (!connected) {
                result.failures = echo_batch;
            }
            start.arrive_and_wait();
            started = true;
            if (connected) {
                result.latency_us.reserve(static_cast<size_t>(echo_batch));
                for (int64_t i = 0; i < echo_batch; ++i) {
                    const auto begin = steady_clock::now();
                    if (!echo_round_trip(client, message, received)) {
                        ++result.failures;
                        break;
                    }
                    const auto end = steady_clock::now();
                    result.latency_us.push_back(elapsed_us(begin, end));
                }
            }
            done.arrive_and_wait();
            finished = true;
            client.disconnect();
        } catch (...) {
            result.failures = max<int64_t>(0, echo_batch - static_cast<int64_t>(result.latency_us.size()));
        }
        if (!started) {
            start.arrive_and_wait();
        }
        if (!finished) {
            done.arrive_and_wait();
        }
    }

    void publish_latency(benchmark::State& state, const vector<uint32_t>& samples) {
        if (samples.empty()) {
            return;
        }
        double sum = 0.0;
        for (const auto sample: samples) {
            sum += static_cast<double>(sample);
        }
        const auto percentile = [&samples](const double p) {
            size_t index = static_cast<size_t>(p * static_cast<double>(samples.size()));
            if (index >= samples.size()) {
                index = samples.size() - 1;
            }
            return samples[index];
        };
        state.counters["mean_us"] = benchmark::Counter(sum / static_cast<double>(samples.size()));
        state.counters["p50_us"] = benchmark::Counter(static_cast<double>(percentile(0.50)));
        state.counters["p90_us"] = benchmark::Counter(static_cast<double>(percentile(0.90)));
        state.counters["p99_us"] = benchmark::Counter(static_cast<double>(percentile(0.99)));
        state.counters["p999_us"] = benchmark::Counter(static_cast<double>(percentile(0.999)));
        state.counters["max_us"] = benchmark::Counter(static_cast<double>(samples.back()));
    }

    void run_echo_benchmark(benchmark::State& state, const int64_t client_count, const int64_t payload) {
        const auto clients = static_cast<size_t>(max<int64_t>(1, client_count));
        const auto payload_size = static_cast<size_t>(max<int64_t>(1, payload));

        echo_server server;
        if (!server.start()) {
            state.SkipWithError("tcp echo server failed to bind loopback port");
            return;
        }

        barrier<> start(static_cast<ptrdiff_t>(clients) + 1);
        barrier<> done(static_cast<ptrdiff_t>(clients) + 1);
        vector<worker_result> results(clients);

        int64_t total_messages = 0;
        int64_t total_failures = 0;
        double total_elapsed = 0.0;
        vector<uint32_t> all_latencies;

        for (auto _: state) {
            for (auto& result: results) {
                result.latency_us.clear();
                result.failures = 0;
            }

            vector<thread> threads;
            threads.reserve(clients);
            for (size_t i = 0; i < clients; ++i) {
                threads.emplace_back(
                        [&, i] { run_client(server.port(), payload_size, echo_warmup, start, done, results[i]); });
            }

            start.arrive_and_wait();
            const auto begin = steady_clock::now();
            done.arrive_and_wait();
            const auto end = steady_clock::now();
            const double elapsed = duration<double>(end - begin).count();
            total_elapsed += elapsed;
            state.SetIterationTime(elapsed);

            for (auto& worker: threads) {
                worker.join();
            }
            for (const auto& result: results) {
                total_messages += static_cast<int64_t>(result.latency_us.size());
                total_failures += result.failures;
                all_latencies.insert(all_latencies.end(), result.latency_us.begin(), result.latency_us.end());
            }
        }

        server.stop();

        sort(all_latencies.begin(), all_latencies.end());
        publish_latency(state, all_latencies);

        if (total_elapsed > 0.0) {
            state.counters["msgs_s"] = benchmark::Counter(static_cast<double>(total_messages) / total_elapsed);
        }
        state.counters["failures"] = benchmark::Counter(static_cast<double>(total_failures));
        state.counters["clients"] = benchmark::Counter(static_cast<double>(clients));
        state.counters["payload_bytes"] = benchmark::Counter(static_cast<double>(payload_size));
        state.counters["server_threads"] = benchmark::Counter(1.0);
        state.SetItemsProcessed(total_messages);
        state.SetBytesProcessed(total_messages * static_cast<int64_t>(payload_size));
        state.SetLabel("clients=" + std::to_string(clients) + " payload=" + std::to_string(payload_size) +
                       "B server_threads=1");
    }
} // namespace

static void BM_TcpEcho(benchmark::State& state) { run_echo_benchmark(state, state.range(0), state.range(1)); }

BENCHMARK(BM_TcpEcho)
        // Client (connection) scaling.
        ->Args({1, 64})
        ->Args({2, 64})
        ->Args({4, 64})
        ->Args({8, 64})
        ->Args({16, 64})
        ->Args({32, 64})
        // Echo payload size.
        ->Args({4, 1024})
        ->Args({4, 4096})
        ->Args({4, 16384})
        ->UseManualTime()
        ->MinTime(0.7)
        ->Unit(benchmark::kSecond);

BENCHMARK_MAIN();
