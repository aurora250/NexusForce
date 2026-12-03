#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/dns/dns_server_pool.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;

namespace {
    vector<string> addresses_of(const vector<dns_server>& servers) {
        vector<string> addresses;
        addresses.reserve(servers.size());
        for (const auto& server: servers) {
            addresses.push_back(server.address);
        }
        return addresses;
    }

    bool has_address(const vector<dns_server>& servers, const string& address) {
        for (const auto& server: servers) {
            if (server.address == address) {
                return true;
            }
        }
        return false;
    }
} // namespace


TEST(DNSServerPool, AddSetAndSnapshot) {
    dns_server_pool pool;
    EXPECT_TRUE(pool.empty());
    EXPECT_EQ(pool.size(), 0u);

    pool.add_server("8.8.8.8");
    pool.add_server("1.1.1.1", ports{ports::dot});
    ASSERT_EQ(pool.size(), 2u);

    auto servers = pool.snapshot();
    ASSERT_EQ(servers.size(), 2u);
    EXPECT_EQ(servers[0].address, "8.8.8.8");
    EXPECT_EQ(servers[0].port.value(), ports{ports::dns}.value());
    EXPECT_EQ(servers[1].address, "1.1.1.1");
    EXPECT_EQ(servers[1].port.value(), ports{ports::dot}.value());

    pool.add_server("8.8.8.8", ports{5353});
    ASSERT_EQ(pool.size(), 2u);
    EXPECT_EQ(pool.snapshot()[0].port.value(), 5353);

    EXPECT_THROW(pool.add_server(""), value_exception);

    pool.set_servers(vector<string>{"a", "a", "b"});
    ASSERT_EQ(pool.size(), 2u);
    servers = pool.snapshot();
    EXPECT_EQ(servers[0].address, "a");
    EXPECT_EQ(servers[1].address, "b");
    EXPECT_EQ(servers[0].port.value(), ports{ports::dns}.value());

    EXPECT_THROW(pool.set_servers(vector<string>{"ok", ""}), value_exception);
    EXPECT_EQ(pool.size(), 2u);
    EXPECT_EQ(pool.snapshot()[0].address, "a");
}

TEST(DNSServerPool, EmptyPool) {
    dns_server_pool pool;
    EXPECT_TRUE(pool.candidates().empty());
    EXPECT_EQ(pool.timeout_for("8.8.8.8").count(), 2000);
    EXPECT_EQ(pool.size(), 0u);
    EXPECT_TRUE(pool.empty());
}

TEST(DNSServerPool, CandidatesPreferHealthyServers) {
    dns_server_pool::config config;
    config.max_failures = 3;
    dns_server_pool pool(config);
    pool.add_server("a", ports{ports::dns});
    pool.add_server("b", ports{ports::dns});
    pool.add_server("c", ports{ports::dns});

    pool.record_success("b", milliseconds{10});
    pool.record_failure("a");

    const auto candidates = pool.candidates();
    const auto order = addresses_of(candidates);
    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], "b");
    EXPECT_EQ(order[1], "c");
    EXPECT_EQ(order[2], "a");
}

TEST(DNSServerPool, IsolationAndRecovery) {
    dns_server_pool::config config;
    config.max_failures = 2;
    config.isolation_time = milliseconds{60};
    config.probe_probability = 0.0;
    dns_server_pool pool(config);
    pool.add_server("a");
    pool.add_server("b");

    pool.record_failure("a");
    EXPECT_TRUE(has_address(pool.candidates(), "a"));

    pool.record_failure("a");
    auto servers = pool.snapshot();
    ASSERT_EQ(servers.size(), 2u);
    EXPECT_EQ(servers[0].consecutive_failures, 2u);
    EXPECT_GT(servers[0].isolation_until, steady_clock::now());

    auto candidates = pool.candidates();
    ASSERT_EQ(candidates.size(), 1u);
    EXPECT_EQ(candidates[0].address, "b");

    this_thread::sleep_for(milliseconds{80});
    candidates = pool.candidates();
    ASSERT_EQ(candidates.size(), 2u);
    EXPECT_TRUE(has_address(candidates, "a"));

    pool.record_success("a", milliseconds{20});
    servers = pool.snapshot();
    EXPECT_EQ(servers[0].consecutive_failures, 0u);
    EXPECT_EQ(servers[0].successes, 1u);
    EXPECT_EQ(pool.timeout_for("a").count(), 250);
}

TEST(DNSServerPool, ProbeProbabilityIsDeterministic) {
    dns_server_pool::config never;
    never.max_failures = 1;
    never.isolation_time = milliseconds{5000};
    never.probe_probability = 0.0;
    dns_server_pool never_pool(never);
    never_pool.add_server("a");
    never_pool.record_failure("a");
    for (int i = 0; i < 50; ++i) {
        EXPECT_TRUE(never_pool.candidates().empty());
    }

    dns_server_pool::config always;
    always.max_failures = 1;
    always.isolation_time = milliseconds{5000};
    always.probe_probability = 1.0;
    dns_server_pool always_pool(always);
    always_pool.add_server("a");
    always_pool.record_failure("a");
    for (int i = 0; i < 50; ++i) {
        const auto candidates = always_pool.candidates();
        ASSERT_EQ(candidates.size(), 1u);
        EXPECT_EQ(candidates[0].address, "a");
    }

    dns_server_pool::config half;
    half.max_failures = 1;
    half.isolation_time = milliseconds{5000};
    half.probe_probability = 0.5;
    half.probe_seed = 12345;
    dns_server_pool first_pool(half);
    dns_server_pool second_pool(half);
    first_pool.add_server("a");
    second_pool.add_server("a");
    first_pool.record_failure("a");
    second_pool.record_failure("a");

    size_t probed = 0;
    for (int i = 0; i < 100; ++i) {
        const auto first = first_pool.candidates();
        const auto second = second_pool.candidates();
        ASSERT_EQ(first.size(), second.size());
        probed += first.size();
    }
    EXPECT_GT(probed, 0u);
    EXPECT_LT(probed, 100u);
}

TEST(DNSServerPool, DynamicTimeout) {
    dns_server_pool::config config;
    config.max_failures = 10;
    dns_server_pool pool(config);
    pool.add_server("a");
    pool.add_server("b");

    EXPECT_EQ(pool.timeout_for("unknown").count(), 2000);
    EXPECT_EQ(pool.timeout_for("a").count(), 2000);

    pool.record_success("a", milliseconds{100});
    EXPECT_EQ(pool.timeout_for("a").count(), 500);

    pool.record_failure("a");
    EXPECT_EQ(pool.timeout_for("a").count(), 1000);

    pool.record_failure("a");
    EXPECT_EQ(pool.timeout_for("a").count(), 2000);

    pool.record_failure("a");
    EXPECT_EQ(pool.timeout_for("a").count(), 4000);

    pool.record_failure("a");
    EXPECT_EQ(pool.timeout_for("a").count(), 5000);

    pool.record_success("a", milliseconds{100});
    EXPECT_EQ(pool.timeout_for("a").count(), 500);

    pool.record_success("b", milliseconds{1});
    EXPECT_EQ(pool.timeout_for("b").count(), 250);
}

TEST(DNSServerPool, RotateChangesOrderNotMembership) {
    dns_server_pool::config fixed;
    fixed.rotate = false;
    dns_server_pool fixed_pool(fixed);
    fixed_pool.add_server("a");
    fixed_pool.add_server("b");
    fixed_pool.add_server("c");

    EXPECT_EQ(addresses_of(fixed_pool.candidates()), (vector<string>{"a", "b", "c"}));
    EXPECT_EQ(addresses_of(fixed_pool.candidates()), (vector<string>{"a", "b", "c"}));

    dns_server_pool::config rotating;
    rotating.rotate = true;
    dns_server_pool rotating_pool(rotating);
    rotating_pool.add_server("a");
    rotating_pool.add_server("b");
    rotating_pool.add_server("c");

    EXPECT_EQ(addresses_of(rotating_pool.candidates()), (vector<string>{"a", "b", "c"}));
    EXPECT_EQ(addresses_of(rotating_pool.candidates()), (vector<string>{"b", "c", "a"}));
    EXPECT_EQ(addresses_of(rotating_pool.candidates()), (vector<string>{"c", "a", "b"}));
    EXPECT_EQ(rotating_pool.snapshot().size(), 3u);

    rotating_pool.record_failure("b");
    rotating_pool.record_failure("b");
    const auto candidates = rotating_pool.candidates();
    EXPECT_EQ(candidates.size(), 3u);
    EXPECT_TRUE(has_address(candidates, "a"));
    EXPECT_TRUE(has_address(candidates, "b"));
    EXPECT_TRUE(has_address(candidates, "c"));
}

TEST(DNSServerPool, ResetClearsHealthState) {
    dns_server_pool::config config;
    config.max_failures = 1;
    config.isolation_time = milliseconds{5000};
    config.probe_probability = 0.0;
    dns_server_pool pool(config);
    pool.add_server("a");

    pool.record_success("a", milliseconds{100});
    pool.record_failure("a");

    auto servers = pool.snapshot();
    ASSERT_EQ(servers.size(), 1u);
    EXPECT_EQ(servers[0].consecutive_failures, 1u);
    EXPECT_EQ(servers[0].successes, 1u);
    EXPECT_GT(servers[0].isolation_until, steady_clock::now());

    pool.reset();
    servers = pool.snapshot();
    ASSERT_EQ(servers.size(), 1u);
    EXPECT_EQ(servers[0].consecutive_failures, 0u);
    EXPECT_EQ(servers[0].successes, 0u);
    EXPECT_EQ(servers[0].rtt_ema.count(), 0);
    EXPECT_LE(servers[0].isolation_until, steady_clock::now());
    EXPECT_EQ(pool.timeout_for("a").count(), 2000);
    ASSERT_EQ(pool.candidates().size(), 1u);
}

TEST(DNSServerPool, ConcurrentHealthUpdates) {
    dns_server_pool::config config;
    config.max_failures = 5;
    config.isolation_time = milliseconds{20};
    config.probe_probability = 1.0;
    dns_server_pool pool(config);
    pool.add_server("a");
    pool.add_server("b");
    pool.add_server("c");
    pool.add_server("d");

    constexpr int thread_count = 4;
    constexpr int iterations = 200;
    atomic<int> failures{0};
    vector<thread> workers;
    workers.reserve(thread_count);
    for (int t = 0; t < thread_count; ++t) {
        workers.emplace_back([&pool, &failures, t, iterations]() {
            const string address = t % 2 == 0 ? "a" : "b";
            for (int i = 0; i < iterations; ++i) {
                if (i % 3 == 0) {
                    pool.record_failure(address);
                } else {
                    pool.record_success(address, milliseconds{10 + (i % 50)});
                }
                static_cast<void>(pool.candidates());
                if (pool.timeout_for(address).count() <= 0) {
                    failures.store(failures.load() + 1);
                }
            }
        });
    }
    for (auto& worker: workers) {
        worker.join();
    }

    EXPECT_EQ(failures.load(), 0);
    EXPECT_EQ(pool.snapshot().size(), 4u);
}
