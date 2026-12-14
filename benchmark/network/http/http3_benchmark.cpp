// HTTP/3 over QUIC benchmark: handshake cost, request throughput and p99,
// plus connection migration on a loopback QUIC connection.
//
// The benchmark starts one quic_udp_server + http3_server pair on an ephemeral
// loopback UDP port, then drives http3_client requests over the established
// connection. Latency samples are kept locally so p50/p99 can be reported as
// benchmark counters.
//
// Run: NexusForceHttp3Benchmark --benchmark_min_time=1s
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/http/http3/http3_client.hpp>
#include <NeForce/network/http/http3/http3_server.hpp>
#include <NeForce/network/http/http3/quic_udp_transport.hpp>
#include <NeForce/network/http/http_router.hpp>
#include <NeForce/network/http/http_server_message.hpp>
#include <benchmark/benchmark.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    struct h3_fixture {
        quic_udp_server server;
        http_router router;
        shared_ptr<quic_udp_transport> server_transport;
        shared_ptr<quic_udp_transport> client_transport;
        unique_ptr<http3_client> client;
        thread server_thread;
        atomic<bool> stopping{false};

        h3_fixture(const path& cert, const path& key) :
        server(ports{}, file(cert).read(), file(key).read()) {
            router.get("/bench", [](http_request&, http_response& response) {
                response.status = http_status::ok;
                response.set_content_type("text/plain");
                response.body = "h3-bench";
            });
            server_thread = thread([this] {
                server_transport = server.accept(milliseconds(5000));
                if (server_transport == nullptr) {
                    return;
                }
                http3_server h3(*server_transport, router);
                h3.start();
                while (!stopping.load() && server_transport->connected()) {
                    this_thread::sleep_for_ms(10);
                }
            });
        }

        ~h3_fixture() {
            stopping = true;
            if (server_thread.joinable()) {
                server_thread.join();
            }
        }

        bool connect() {
            this_thread::sleep_for_ms(50);
            client_transport = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
            if (client_transport == nullptr) {
                return false;
            }
            client = make_unique<http3_client>(*client_transport);
            client->start();
            return true;
        }

        http_client_request request() const {
            http_client_request req;
            req.method = http_method::GET();
            req.scheme = "https";
            req.host = "127.0.0.1";
            req.path = "/bench";
            return req;
        }
    };

    NEFORCE_NODISCARD path resource_path(const char* name) {
        path base = path::current_path();
        for (int depth = 0; depth < 5; ++depth) {
            const path candidate = base / "tests/resource" / name;
            if (candidate.exists()) {
                return candidate;
            }
            base = base.parent_path();
        }
        return {};
    }

    NEFORCE_NODISCARD double percentile(vector<double> samples, const double quantile) {
        if (samples.empty()) {
            return 0.0;
        }
        const size_t index = static_cast<size_t>(quantile * static_cast<double>(samples.size() - 1));
        return samples[index];
    }

    void run_h3_requests(benchmark::State& state) {
        const path cert = resource_path("test-server.crt");
        const path key = resource_path("test-server.key");
        if (cert.empty() || key.empty()) {
            state.SkipWithError("tests/resource/test-server.crt|key not found");
            return;
        }

        h3_fixture fixture(cert, key);
        if (!fixture.connect()) {
            state.SkipWithError("HTTP/3 handshake failed");
            return;
        }

        const auto request = fixture.request();
        const auto migrate_started = steady_clock::now();
        const bool migrated = fixture.client_transport->migrate(ports{});
        state.counters["migrate_ms"] =
                static_cast<double>(time_cast<microseconds>(steady_clock::now() - migrate_started).count()) / 1000.0;
        state.counters["migrated"] = migrated ? 1 : 0;
        if (!migrated) {
            state.SkipWithError("QUIC connection migration failed");
            return;
        }

        vector<double> latency_us;
        for (auto _: state) {
            const auto started = steady_clock::now();
            const auto response = fixture.client->request(request, milliseconds(5000));
            const auto elapsed = time_cast<microseconds>(steady_clock::now() - started);
            latency_us.push_back(static_cast<double>(elapsed.count()));
            if (response.status != 200) {
                state.SkipWithError("HTTP/3 request failed");
                break;
            }
        }
        if (latency_us.empty()) {
            return;
        }
        sort(latency_us.begin(), latency_us.end());
        state.counters["p50_us"] = percentile(latency_us, 0.50);
        state.counters["p99_us"] = percentile(latency_us, 0.99);
        state.counters["rtt_ms"] = static_cast<double>(fixture.client_transport->smoothed_rtt().count());
        state.counters["cwnd"] = static_cast<double>(fixture.client_transport->cwnd());
    }
} // namespace

static void BM_Http3_Request(benchmark::State& state) { run_h3_requests(state); }
BENCHMARK(BM_Http3_Request)->Iterations(2000)->Unit(benchmark::kSecond);


static void BM_Http3_Handshake(benchmark::State& state) {
    const path cert = resource_path("test-server.crt");
    const path key = resource_path("test-server.key");
    if (cert.empty() || key.empty()) {
        state.SkipWithError("tests/resource/test-server.crt|key not found");
        return;
    }
    for (auto _: state) {
        quic_udp_server server(ports{}, file(cert).read(), file(key).read());
        shared_ptr<quic_udp_transport> server_transport;
        thread server_thread([&] { server_transport = server.accept(milliseconds(5000)); });
        this_thread::sleep_for_ms(20);
        const auto started = steady_clock::now();
        const auto client = quic_udp_client::connect("127.0.0.1", server.port(), false, milliseconds(5000));
        const auto elapsed = time_cast<microseconds>(steady_clock::now() - started);
        server_thread.join();
        benchmark::DoNotOptimize(client);
        state.SetIterationTime(static_cast<double>(elapsed.count()) / 1000000.0);
    }
}

BENCHMARK(BM_Http3_Handshake)->UseManualTime()->MinTime(0.7)->Unit(benchmark::kSecond);

BENCHMARK_MAIN();
