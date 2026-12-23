#include <NeForce/network/http/http_client_pool.hpp>
#include <NeForce/network/http/http_constants.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/core/sync/condition_variable.hpp>
#include <NeForce/core/sync/mutex.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    ports reserve_port() {
        tcp_acceptor probe;
        probe.open(ip_address::loopback());
        const auto endpoint = probe.local_endpoint();
        const ports port = endpoint.has_value() ? endpoint->port() : ports(0u);
        probe.close();
        return port;
    }

    http_client_request make_pool_request(const ports port, string path = "/") {
        http_client_request request;
        request.method = http_method::GET();
        request.scheme = "http";
        request.host = "127.0.0.1";
        request.port = port;
        request.path = move(path);
        return request;
    }
} // namespace


TEST(HttpCircuitBreakerTest, OpensAfterThresholdAndHalfOpens) {
    http_circuit_breaker breaker(2, milliseconds(10));
    EXPECT_EQ(breaker.state(), http_circuit_state::closed);
    EXPECT_TRUE(breaker.allow());
    breaker.on_failure();
    EXPECT_TRUE(breaker.allow());
    breaker.on_failure();
    EXPECT_EQ(breaker.state(), http_circuit_state::open);
    EXPECT_FALSE(breaker.allow());
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    EXPECT_TRUE(breaker.allow());
    EXPECT_EQ(breaker.state(), http_circuit_state::half_open);
    breaker.on_success();
    EXPECT_EQ(breaker.state(), http_circuit_state::closed);
}

TEST(HttpCircuitBreakerTest, HalfOpenFailureReopens) {
    http_circuit_breaker breaker(1, milliseconds(1));
    breaker.on_failure();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    EXPECT_TRUE(breaker.allow());
    breaker.on_failure();
    EXPECT_EQ(breaker.state(), http_circuit_state::open);
}

TEST(HttpCircuitBreakerTest, HalfOpenLimitsConcurrentProbes) {
    http_circuit_breaker breaker(1, milliseconds(1), 1);
    breaker.on_failure();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    EXPECT_TRUE(breaker.allow());
    EXPECT_FALSE(breaker.allow());
    breaker.on_success();
    EXPECT_TRUE(breaker.allow());
    breaker.on_success();
}

TEST(HttpClientPoolTest, ReusesIdleConnectionsAndEvictsExpired) {
    const ports port = reserve_port();
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/pool", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "pool";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    {
        http_client_pool_config config;
        config.max_connections_per_host = 2;
        config.max_idle_connections_per_host = 1;
        config.idle_timeout = milliseconds{20};
        http_client_pool pool(ioc, config);
        const auto request = make_pool_request(port, "/pool");

        EXPECT_EQ(static_cast<uint16_t>(pool.request(request).status), 200U);
        EXPECT_EQ(static_cast<uint16_t>(pool.request(request).status), 200U);
        auto stats = pool.stats();
        EXPECT_EQ(stats.requests, 2U);
        EXPECT_GE(stats.reuses, 1U);
        EXPECT_EQ(stats.idle_connections, 1U);

        this_thread::sleep_for_ms(40);
        pool.prune();
        stats = pool.stats();
        EXPECT_GE(stats.evicted_idle, 1U);
        EXPECT_EQ(stats.idle_connections, 0U);
        EXPECT_EQ(stats.total_connections, 0U);
    }
    server.stop();
}

TEST(HttpClientPoolTest, RejectsWhenCircuitOpens) {
    reactor ioc;
    http_client_pool_config config;
    config.failure_threshold = 1;
    config.max_connections_per_host = 1;
    http_client::config client_config;
    client_config.connect_timeout = milliseconds{200};
    client_config.receive_timeout = milliseconds{200};
    http_client_pool pool(ioc, config, client_config);

    const auto request = make_pool_request(ports(1u), "/");
    EXPECT_EQ(static_cast<uint16_t>(pool.request(request).status), 500U);
    EXPECT_EQ(pool.state("127.0.0.1"), http_circuit_state::open);
    const auto rejected = pool.request(request);
    EXPECT_EQ(static_cast<uint16_t>(rejected.status), 503U);
    EXPECT_EQ(rejected.body, "circuit open");
    EXPECT_GE(pool.stats().rejected_circuit, 1U);
}

TEST(HttpCircuitBreakerTest, ZeroConfigClampsAndTransitionsThroughHalfOpen) {
    http_circuit_breaker breaker(0, milliseconds(0), 0);
    EXPECT_EQ(breaker.state(), http_circuit_state::closed);
    EXPECT_EQ(breaker.failures(), 0U);
    EXPECT_TRUE(breaker.allow());
    breaker.on_failure();
    EXPECT_EQ(breaker.state(), http_circuit_state::open);
    EXPECT_EQ(breaker.failures(), 1U);
    EXPECT_TRUE(breaker.allow());
    EXPECT_EQ(breaker.state(), http_circuit_state::half_open);
    EXPECT_FALSE(breaker.allow());
    breaker.on_failure();
    EXPECT_EQ(breaker.state(), http_circuit_state::open);
    EXPECT_TRUE(breaker.allow());
    EXPECT_EQ(breaker.state(), http_circuit_state::half_open);
    breaker.on_success();
    EXPECT_EQ(breaker.state(), http_circuit_state::closed);
    EXPECT_EQ(breaker.failures(), 0U);
    EXPECT_TRUE(breaker.allow());
}

TEST(HttpCircuitBreakerTest, OpenRejectsUntilDurationAndSuccessResets) {
    http_circuit_breaker breaker(2, milliseconds(60000));
    EXPECT_TRUE(breaker.allow());
    breaker.on_failure();
    EXPECT_EQ(breaker.failures(), 1U);
    EXPECT_EQ(breaker.state(), http_circuit_state::closed);
    EXPECT_TRUE(breaker.allow());
    breaker.on_failure();
    EXPECT_EQ(breaker.state(), http_circuit_state::open);
    EXPECT_FALSE(breaker.allow());
    breaker.on_failure();
    EXPECT_EQ(breaker.state(), http_circuit_state::open);
    breaker.on_success();
    EXPECT_EQ(breaker.state(), http_circuit_state::closed);
    EXPECT_EQ(breaker.failures(), 0U);
    EXPECT_TRUE(breaker.allow());
}

TEST(HttpClientPoolTest, EmptyPoolStatsPruneAndStateQueries) {
    reactor ioc;
    http_client_pool pool(ioc, 0);
    EXPECT_EQ(pool.state("127.0.0.1"), http_circuit_state::closed);
    pool.prune();
    auto stats = pool.stats();
    EXPECT_EQ(stats.requests, 0U);
    EXPECT_EQ(stats.reuses, 0U);
    EXPECT_EQ(stats.created, 0U);
    EXPECT_EQ(stats.evicted_idle, 0U);
    EXPECT_EQ(stats.rejected_pool, 0U);
    EXPECT_EQ(stats.rejected_circuit, 0U);
    EXPECT_EQ(stats.hosts, 0U);
    EXPECT_EQ(stats.idle_connections, 0U);
    EXPECT_EQ(stats.total_connections, 0U);

    http_client_pool_config config;
    config.max_connections_per_host = 0;
    http_client_pool configured(ioc, config);
    EXPECT_EQ(configured.state("example.com"), http_circuit_state::closed);
    configured.prune();
    EXPECT_EQ(configured.stats().total_connections, 0U);
}

TEST(HttpCircuitBreakerTest, HalfOpenAllowsConfiguredConcurrentProbes) {
    http_circuit_breaker breaker(1, milliseconds(0), 2);
    breaker.on_failure();
    EXPECT_EQ(breaker.state(), http_circuit_state::open);
    EXPECT_TRUE(breaker.allow());
    EXPECT_EQ(breaker.state(), http_circuit_state::half_open);
    EXPECT_TRUE(breaker.allow());
    EXPECT_FALSE(breaker.allow());
    breaker.on_success();
    EXPECT_EQ(breaker.state(), http_circuit_state::closed);
    EXPECT_EQ(breaker.failures(), 0U);
}

TEST(HttpClientPoolTest, SizeConstructorClampsZeroAndStartsEmpty) {
    reactor ioc;
    http_client_pool pool(ioc, 2);
    EXPECT_EQ(pool.state("host.example"), http_circuit_state::closed);
    pool.prune();
    const auto stats = pool.stats();
    EXPECT_EQ(stats.requests, 0U);
    EXPECT_EQ(stats.created, 0U);
    EXPECT_EQ(stats.hosts, 0U);
    EXPECT_EQ(stats.total_connections, 0U);
}

TEST(HttpClientPoolTest, SuccessfulResponseDropsConnectionWhenIdleLimitIsZero) {
    const ports port = reserve_port();
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/zero-idle", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    {
        http_client_pool_config config;
        config.max_connections_per_host = 1;
        config.max_idle_connections_per_host = 0;
        http_client_pool pool(ioc, config);
        const auto request = make_pool_request(port, "/zero-idle");

        const auto first = pool.request(request);
        EXPECT_EQ(static_cast<uint16_t>(first.status), 200U);
        EXPECT_EQ(first.body, "ok");
        auto stats = pool.stats();
        EXPECT_EQ(stats.requests, 1U);
        EXPECT_EQ(stats.created, 1U);
        EXPECT_EQ(stats.reuses, 0U);
        EXPECT_EQ(stats.evicted_idle, 0U);
        EXPECT_EQ(stats.idle_connections, 0U);
        EXPECT_EQ(stats.total_connections, 0U);

        const auto second = pool.request(request);
        EXPECT_EQ(static_cast<uint16_t>(second.status), 200U);
        stats = pool.stats();
        EXPECT_EQ(stats.requests, 2U);
        EXPECT_EQ(stats.created, 2U);
        EXPECT_EQ(stats.idle_connections, 0U);
        EXPECT_EQ(stats.total_connections, 0U);
    }
    server.stop();
}

TEST(HttpClientPoolTest, TransportExceptionRecordsFailureAndReleasesConnection) {
    const ports port = reserve_port();
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/ok", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    {
        http_client_pool_config config;
        config.max_connections_per_host = 1;
        config.max_idle_connections_per_host = 1;
        config.failure_threshold = 2;
        http_client_pool pool(ioc, config);
        auto request = make_pool_request(port, "/ok");
        request.set_header("X-Bad", "bad\r\nvalue");
        EXPECT_THROW(ignore = pool.request(request), http_exception);

        auto stats = pool.stats();
        EXPECT_EQ(stats.requests, 1U);
        EXPECT_EQ(stats.created, 1U);
        EXPECT_EQ(stats.evicted_idle, 1U);
        EXPECT_EQ(stats.total_connections, 0U);
        EXPECT_EQ(stats.idle_connections, 0U);
        EXPECT_EQ(stats.hosts, 0U);
        EXPECT_EQ(pool.state("127.0.0.1"), http_circuit_state::closed);

        request.set_header("X-Bad", "valid");
        const auto response = pool.request(request);
        EXPECT_EQ(static_cast<uint16_t>(response.status), 200U);
        EXPECT_EQ(pool.state("127.0.0.1"), http_circuit_state::closed);
    }
    server.stop();
}

TEST(HttpClientPoolTest, PoolExhaustedReturnsServiceUnavailable) {
    const ports port = reserve_port();
    reactor ioc;
    mutex gate_mutex;
    condition_variable gate_cv;
    bool handler_entered = false;
    bool handler_release = false;
    http_server server(port, ioc, 2);
    server.router().get("/slow", [&](http_request&, http_response& response) {
        {
            unique_lock<mutex> lk(gate_mutex);
            handler_entered = true;
        }
        gate_cv.notify_all();
        {
            unique_lock<mutex> lk(gate_mutex);
            gate_cv.wait(lk, [&handler_release] { return handler_release; });
        }
        response.status = http_status::ok;
        response.body = "slow";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    {
        http_client_pool_config config;
        config.max_connections_per_host = 1;
        config.max_idle_connections_per_host = 1;
        http_client_pool pool(ioc, config);
        const auto request = make_pool_request(port, "/slow");
        http_client_response first;
        thread worker([&pool, &request, &first] { first = pool.request(request); });
        bool entered = false;
        {
            unique_lock<mutex> lk(gate_mutex);
            entered = gate_cv.wait_for(lk, milliseconds(5000), [&handler_entered] { return handler_entered; });
        }
        if (!entered) {
            {
                unique_lock<mutex> lk(gate_mutex);
                handler_release = true;
            }
            gate_cv.notify_all();
            worker.join();
            FAIL() << "server handler did not start";
        }

        const auto rejected = pool.request(request);
        EXPECT_EQ(static_cast<uint16_t>(rejected.status), 503U);
        EXPECT_EQ(rejected.body, "connection pool exhausted");
        EXPECT_EQ(pool.stats().rejected_pool, 1U);

        {
            unique_lock<mutex> lk(gate_mutex);
            handler_release = true;
        }
        gate_cv.notify_all();
        worker.join();

        EXPECT_EQ(static_cast<uint16_t>(first.status), 200U);
        EXPECT_EQ(first.body, "slow");
        const auto stats = pool.stats();
        EXPECT_EQ(stats.requests, 1U);
        EXPECT_EQ(stats.created, 1U);
        EXPECT_EQ(stats.rejected_pool, 1U);
        EXPECT_EQ(stats.idle_connections, 1U);
        EXPECT_EQ(stats.total_connections, 1U);
    }
    server.stop();
}

TEST(HttpCircuitBreakerTest, ReleasePermitReturnsTheHalfOpenSlot) {
    http_circuit_breaker breaker(1, milliseconds(0), 1);
    breaker.on_failure();
    EXPECT_EQ(breaker.state(), http_circuit_state::open);
    EXPECT_TRUE(breaker.allow());
    EXPECT_EQ(breaker.state(), http_circuit_state::half_open);
    EXPECT_FALSE(breaker.allow());
    breaker.release_permit();
    EXPECT_TRUE(breaker.allow());
    breaker.release_permit();
    breaker.on_success();
    EXPECT_EQ(breaker.state(), http_circuit_state::closed);
}

TEST(HttpClientPoolTest, PruneRemovesEmptyHostEntries) {
    const ports port = reserve_port();
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/pool", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "pool";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    {
        http_client_pool_config config;
        config.max_connections_per_host = 1;
        config.max_idle_connections_per_host = 1;
        config.idle_timeout = milliseconds{20};
        http_client_pool pool(ioc, config);
        const auto request = make_pool_request(port, "/pool");
        EXPECT_EQ(static_cast<uint16_t>(pool.request(request).status), 200U);
        EXPECT_EQ(pool.stats().hosts, 1U);
        this_thread::sleep_for_ms(40);
        pool.prune();
        const auto stats = pool.stats();
        EXPECT_EQ(stats.hosts, 0U);
        EXPECT_EQ(stats.idle_connections, 0U);
        EXPECT_EQ(stats.total_connections, 0U);
    }
    server.stop();
}
