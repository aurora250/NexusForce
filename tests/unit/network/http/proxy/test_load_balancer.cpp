#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/http/proxy/load_balancer.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

class LoadBalancerTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(LoadBalancerTest, SelectBackendRoundRobin) {
    load_balancer lb;
    lb.set_strategy(load_balancer::strategy::round_robin);
    lb.add_backend({"host1", ports(8080)});
    lb.add_backend({"host2", ports(8080)});

    auto b1 = lb.acquire_backend();
    auto b2 = lb.acquire_backend();
    auto b3 = lb.acquire_backend();

    EXPECT_NE(b1, nullptr);
    EXPECT_NE(b2, nullptr);
    EXPECT_NE(b3, nullptr);
    EXPECT_EQ(b1->host, "host1");
    EXPECT_EQ(b2->host, "host2");
    EXPECT_EQ(b3->host, "host1");

    lb.release_backend(b1);
    lb.release_backend(b2);
    lb.release_backend(b3);
}

TEST_F(LoadBalancerTest, SelectBackendLeastConnections) {
    load_balancer lb;
    lb.set_strategy(load_balancer::strategy::least_connections);
    lb.add_backend({"host1", ports(8080)});
    lb.add_backend({"host2", ports(8080)});
    lb.add_backend({"host3", ports(8080)});

    auto b1 = lb.acquire_backend();
    lb.release_backend(b1);

    auto b2 = lb.acquire_backend();
    EXPECT_NE(b2, nullptr);
    lb.release_backend(b2);
}

TEST_F(LoadBalancerTest, MarkFailureMarksUnhealthy) {
    load_balancer lb;
    lb.set_max_failures(2);
    lb.add_backend({"host1", ports(8080)});

    auto b = lb.acquire_backend();
    lb.mark_failure(b);
    EXPECT_TRUE(b->healthy);

    lb.mark_failure(b);
    EXPECT_FALSE(b->healthy);
}

TEST_F(LoadBalancerTest, UnhealthyBackendNotSelected) {
    load_balancer lb;
    lb.set_max_failures(1);
    lb.add_backend({"host1", ports(8080)});
    lb.add_backend({"host2", ports(8080)});

    auto b1 = lb.acquire_backend();
    lb.mark_failure(b1);
    lb.release_backend(b1);

    auto b2 = lb.acquire_backend();
    EXPECT_EQ(b2->host, "host2");
    lb.release_backend(b2);
}

TEST_F(LoadBalancerTest, HealthCheckReenablesBackend) {
    load_balancer lb;
    lb.set_max_failures(1);
    lb.add_backend({"host1", ports(8080)});

    auto b = lb.acquire_backend();
    lb.mark_failure(b);
    lb.release_backend(b);
    EXPECT_FALSE(b->healthy);

    lb.set_health_check([](const load_balancer::backend&) { return true; });
    lb.run_health_checks();
    EXPECT_TRUE(b->healthy);
}

TEST_F(LoadBalancerTest, HealthyCountReflectsState) {
    load_balancer lb;
    lb.set_max_failures(1);
    lb.add_backend({"h1", ports(8080)});
    lb.add_backend({"h2", ports(8080)});

    EXPECT_EQ(lb.healthy_count(), 2u);

    auto b = lb.acquire_backend();
    lb.mark_failure(b);
    lb.release_backend(b);
    EXPECT_EQ(lb.healthy_count(), 1u);
}

TEST_F(LoadBalancerTest, WeightedStrategySelectsByWeight) {
    load_balancer lb;
    lb.set_strategy(load_balancer::strategy::weighted);
    lb.add_backend({"low", ports(8080), "http", 1});
    lb.add_backend({"high", ports(8080), "http", 100});

    size_t high_count = 0;
    for (int i = 0; i < 50; i++) {
        auto b = lb.acquire_backend();
        if (b->host == "high") {
            high_count++;
        }
        lb.release_backend(b);
    }
    EXPECT_GT(high_count, 30u);
}

TEST_F(LoadBalancerTest, EmptyReturnsNull) {
    load_balancer lb;
    EXPECT_FALSE(lb.acquire_backend());
}

TEST_F(LoadBalancerTest, RemoveBackend) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    lb.add_backend({"h2", ports(8080)});
    EXPECT_EQ(lb.backend_count(), 2u);

    lb.remove_backend("h1", ports(8080));
    EXPECT_EQ(lb.backend_count(), 1u);
}

TEST_F(LoadBalancerTest, BackendHostsList) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    lb.add_backend({"h2", ports(9090)});
    auto hosts = lb.backend_hosts();
    ASSERT_EQ(hosts.size(), 2u);
    EXPECT_TRUE(hosts[0].contains("8080") || hosts[1].contains("8080"));
    EXPECT_TRUE(hosts[0].contains("9090") || hosts[1].contains("9090"));
}

TEST(LoadBalancerStandards, ReturnedPointerSurvivesRemoval) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    auto backend = lb.acquire_backend();
    ASSERT_NE(backend, nullptr);

    lb.remove_backend("h1", ports(8080));
    lb.mark_failure(backend);
    EXPECT_EQ(backend->consecutive_failures.load(), 1u);
    EXPECT_EQ(lb.backend_count(), 0u);
    lb.release_backend(backend);
}

TEST(LoadBalancerStandards, AcquireReturnsOwningPointer) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    auto backend = lb.acquire_backend();
    ASSERT_TRUE(static_cast<bool>(backend));
    lb.remove_backend("h1", ports(8080));
    EXPECT_TRUE(backend->healthy.load());
    EXPECT_EQ(lb.backend_count(), 0u);
    lb.release_backend(backend);
}

TEST(LoadBalancerStandards, ConcurrentMarkFailureIsAtomic) {
    load_balancer lb;
    lb.set_max_failures(1000000);
    lb.add_backend({"h1", ports(8080)});
    auto backend = lb.acquire_backend();
    ASSERT_TRUE(static_cast<bool>(backend));

    vector<thread> threads;
    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&lb, backend]() {
            for (int j = 0; j < 250; ++j) {
                lb.mark_failure(backend);
            }
        });
    }
    for (auto& thread: threads) {
        thread.join();
    }

    EXPECT_EQ(backend->consecutive_failures.load(), 1000u);
    lb.release_backend(backend);
}

TEST(LoadBalancerStandards, HealthChecksProbeAllBackends) {
    load_balancer lb;
    lb.set_max_failures(1);
    lb.add_backend({"h1", ports(8080)});
    lb.add_backend({"h2", ports(8080)});

    auto first = lb.acquire_backend();
    ASSERT_NE(first, nullptr);
    lb.mark_failure(first);
    lb.release_backend(first);
    auto second = lb.acquire_backend();
    ASSERT_NE(second, nullptr);
    lb.mark_failure(second);
    lb.release_backend(second);

    lb.set_health_check_interval(milliseconds{0});
    atomic<int> probes{0};
    lb.set_health_check([&probes](const load_balancer::backend& backend) {
        ++probes;
        return backend.host == "h2";
    });
    lb.run_health_checks();

    EXPECT_EQ(probes.load(), 2);
    EXPECT_EQ(lb.healthy_count(), 1u);
}

TEST(LoadBalancerStandards, HealthCheckTimeoutFailsProbe) {
    load_balancer lb;
    lb.set_max_failures(1);
    lb.add_backend({"slow", ports(8080)});
    auto backend = lb.acquire_backend();
    ASSERT_NE(backend, nullptr);
    lb.mark_failure(backend);
    lb.release_backend(backend);

    lb.set_health_check_interval(milliseconds{0});
    lb.set_health_check_timeout(milliseconds{10});
    lb.set_health_check([](const load_balancer::backend&) {
        this_thread::sleep_for(milliseconds(120));
        return true;
    });

    const auto start = steady_clock::now();
    lb.run_health_checks();
    const auto elapsed = steady_clock::now() - start;

    EXPECT_LT(elapsed, milliseconds(100));
    EXPECT_FALSE(backend->healthy.load());
    this_thread::sleep_for(milliseconds(150));
}

TEST(LoadBalancerStandards, FailoverRetriesIdempotentOnConnectionFailure) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    lb.add_backend({"h2", ports(8080)});

    int attempts = 0;
    const bool ok = lb.execute_with_failover(
            http_method::GET(), 2, [&attempts](const shared_ptr<load_balancer::backend>&, bool& connection_failed) {
                ++attempts;
                connection_failed = attempts == 1;
                return attempts > 1;
            });
    EXPECT_TRUE(ok);
    EXPECT_EQ(attempts, 2);
}

TEST(LoadBalancerStandards, FailoverDoesNotRetryNonIdempotent) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    lb.add_backend({"h2", ports(8080)});

    int attempts = 0;
    const bool ok = lb.execute_with_failover(
            http_method::POST(), 3, [&attempts](const shared_ptr<load_balancer::backend>&, bool& connection_failed) {
                ++attempts;
                connection_failed = true;
                return false;
            });
    EXPECT_FALSE(ok);
    EXPECT_EQ(attempts, 1);
}

TEST(LoadBalancerStandards, NullReleaseAndUnknownRemovalAreSafe) {
    load_balancer lb;
    lb.mark_failure(nullptr);
    lb.release_backend(nullptr);
    lb.add_backend({"h1", ports(8080)});
    lb.remove_backend("missing", ports(8080));
    lb.remove_backend("h1", ports(9090));
    EXPECT_EQ(lb.backend_count(), 1u);
    EXPECT_EQ(lb.lb_strategy(), load_balancer::strategy::round_robin);
    lb.set_strategy(load_balancer::strategy::random);
    EXPECT_EQ(lb.lb_strategy(), load_balancer::strategy::random);
}

TEST(LoadBalancerStandards, UnavailableBackendsReturnNullAcrossStrategies) {
    for (const auto strategy: {load_balancer::strategy::round_robin, load_balancer::strategy::least_connections,
                               load_balancer::strategy::weighted, load_balancer::strategy::random}) {
        load_balancer lb;
        lb.set_strategy(strategy);
        lb.set_max_failures(1);
        lb.add_backend({"h1", ports(8080), "http", 1});
        auto backend = lb.acquire_backend();
        ASSERT_NE(backend, nullptr);
        lb.mark_failure(backend);
        lb.release_backend(backend);
        EXPECT_FALSE(lb.acquire_backend()) << static_cast<int>(strategy);
    }

    load_balancer weighted;
    weighted.set_strategy(load_balancer::strategy::weighted);
    weighted.add_backend({"zero", ports(8080), "http", 0});
    EXPECT_FALSE(weighted.acquire_backend());
}

TEST(LoadBalancerStandards, RandomAndWeightedSelectHealthyBackends) {
    load_balancer random_lb;
    random_lb.set_strategy(load_balancer::strategy::random);
    random_lb.add_backend({"h1", ports(8080)});
    random_lb.add_backend({"h2", ports(8081)});
    auto selected = random_lb.acquire_backend();
    ASSERT_NE(selected, nullptr);
    EXPECT_TRUE(selected->host == "h1" || selected->host == "h2");
    EXPECT_EQ(selected->active_connections.load(), 1u);
    random_lb.release_backend(selected);
    EXPECT_EQ(selected->active_connections.load(), 0u);

    load_balancer weighted;
    weighted.set_strategy(load_balancer::strategy::weighted);
    weighted.add_backend({"only", ports(8080), "http", 5});
    auto picked = weighted.acquire_backend();
    ASSERT_NE(picked, nullptr);
    EXPECT_EQ(picked->host, "only");
    weighted.release_backend(picked);
}

TEST(LoadBalancerStandards, LeastConnectionsPrefersIdleBackend) {
    load_balancer lb;
    lb.set_strategy(load_balancer::strategy::least_connections);
    lb.add_backend({"busy", ports(8080)});
    lb.add_backend({"idle", ports(8080)});
    auto first = lb.acquire_backend();
    ASSERT_NE(first, nullptr);
    const string first_host = first->host;
    auto second = lb.acquire_backend();
    ASSERT_NE(second, nullptr);
    EXPECT_NE(second->host, first_host);
    lb.release_backend(first);
    lb.release_backend(second);
}

TEST(LoadBalancerStandards, HealthCheckRejectsThrowingProbe) {
    load_balancer lb;
    lb.set_max_failures(1);
    lb.add_backend({"h1", ports(8080)});
    auto backend = lb.acquire_backend();
    ASSERT_NE(backend, nullptr);
    lb.release_backend(backend);
    lb.set_health_check_interval(milliseconds{0});
    lb.set_health_check_timeout(milliseconds{0});
    lb.set_health_check([](const load_balancer::backend&) -> bool { throw exception("probe failed"); });
    lb.run_health_checks();
    EXPECT_FALSE(backend->healthy.load());
    EXPECT_EQ(backend->consecutive_failures.load(), 1u);

    lb.set_health_check_timeout(milliseconds{50});
    lb.set_health_check([](const load_balancer::backend&) -> bool { throw exception("probe failed"); });
    lb.run_health_checks();
    EXPECT_FALSE(backend->healthy.load());
    EXPECT_EQ(backend->consecutive_failures.load(), 2u);
}

TEST(LoadBalancerStandards, FailoverHandlesMissingHandlerAndExceptions) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    EXPECT_FALSE(lb.execute_with_failover(http_method::GET(), 2, load_balancer::failover_attempt_handler{}));

    shared_ptr<load_balancer::backend> seen;
    EXPECT_THROW(static_cast<void>(lb.execute_with_failover(
                         http_method::GET(), 1,
                         [&seen](const shared_ptr<load_balancer::backend>& backend, bool&) -> bool {
                             seen = backend;
                             throw exception("attempt failed");
                         })),
                 exception);
    ASSERT_NE(seen, nullptr);
    EXPECT_EQ(seen->active_connections.load(), 0u);

    int attempts = 0;
    EXPECT_FALSE(lb.execute_with_failover(
            http_method::GET(), 0, [&attempts](const shared_ptr<load_balancer::backend>&, bool& connection_failed) {
                ++attempts;
                connection_failed = true;
                return false;
            }));
    EXPECT_EQ(attempts, 1);

    attempts = 0;
    EXPECT_TRUE(lb.execute_with_failover(
            http_method::POST(), 2,
            [&attempts](const shared_ptr<load_balancer::backend>&, bool& connection_failed) {
                ++attempts;
                connection_failed = true;
                return attempts > 1;
            },
            true));
    EXPECT_EQ(attempts, 2);

    load_balancer empty;
    EXPECT_FALSE(empty.execute_with_failover(http_method::GET(), 2,
                                             [](const shared_ptr<load_balancer::backend>&, bool&) { return true; }));
}

TEST(LoadBalancerStandards, UnknownStrategyReturnsNoBackend) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    const auto unknown = static_cast<load_balancer::strategy>(99);
    lb.set_strategy(unknown);
    EXPECT_EQ(lb.lb_strategy(), unknown);
    EXPECT_FALSE(lb.acquire_backend());
    EXPECT_EQ(lb.healthy_count(), 1u);
}

TEST(LoadBalancerStandards, HealthCheckIntervalSkipsFreshBackend) {
    load_balancer lb;
    lb.set_max_failures(1);
    lb.add_backend({"h1", ports(8080)});
    auto backend = lb.acquire_backend();
    ASSERT_NE(backend, nullptr);
    lb.release_backend(backend);

    lb.set_health_check_interval(milliseconds(60000));
    lb.set_health_check_timeout(milliseconds(0));
    atomic<int> probes{0};
    lb.set_health_check([&probes](const load_balancer::backend&) {
        ++probes;
        return false;
    });
    lb.run_health_checks();
    EXPECT_EQ(probes.load(), 1);
    EXPECT_GT(backend->last_health_check.load().count(), 0u);
    EXPECT_FALSE(backend->healthy.load());
    EXPECT_EQ(backend->consecutive_failures.load(), 1u);

    lb.run_health_checks();
    EXPECT_EQ(probes.load(), 1);
    EXPECT_FALSE(backend->healthy.load());
}

TEST(LoadBalancerStandards, HealthChecksWithoutHandlerMarkBackendsHealthy) {
    load_balancer lb;
    lb.set_max_failures(1);
    lb.add_backend({"h1", ports(8080)});
    auto backend = lb.acquire_backend();
    ASSERT_NE(backend, nullptr);
    lb.mark_failure(backend);
    lb.release_backend(backend);
    EXPECT_FALSE(backend->healthy.load());

    lb.set_health_check_interval(milliseconds(0));
    lb.run_health_checks();
    EXPECT_TRUE(backend->healthy.load());
    EXPECT_EQ(backend->consecutive_failures.load(), 0u);
}

TEST(LoadBalancerStandards, HealthCheckFailureThresholdKeepsBackendUntilLimit) {
    load_balancer lb;
    lb.set_max_failures(2);
    lb.add_backend({"h1", ports(8080)});
    lb.set_health_check_interval(milliseconds(0));
    lb.set_health_check_timeout(milliseconds(0));
    atomic<bool> probe_result{false};
    lb.set_health_check([&probe_result](const load_balancer::backend&) { return probe_result.load(); });

    lb.run_health_checks();
    auto backend = lb.acquire_backend();
    ASSERT_NE(backend, nullptr);
    lb.release_backend(backend);
    EXPECT_TRUE(backend->healthy.load());
    EXPECT_EQ(backend->consecutive_failures.load(), 1u);

    lb.run_health_checks();
    EXPECT_FALSE(backend->healthy.load());
    EXPECT_EQ(backend->consecutive_failures.load(), 2u);
    EXPECT_FALSE(lb.acquire_backend());

    probe_result.store(true);
    lb.run_health_checks();
    EXPECT_TRUE(backend->healthy.load());
    EXPECT_EQ(backend->consecutive_failures.load(), 0u);
    auto recovered = lb.acquire_backend();
    ASSERT_NE(recovered, nullptr);
    lb.release_backend(recovered);
}

TEST(LoadBalancerStandards, FailoverRetriesEveryIdempotentMethod) {
    const http_method* methods[] = {&http_method::GET(),    &http_method::HEAD(),    &http_method::PUT(),
                                    &http_method::DELETE(), &http_method::OPTIONS(), &http_method::TRACE()};
    for (const auto* method: methods) {
        load_balancer lb;
        lb.add_backend({"h1", ports(8080)});
        lb.add_backend({"h2", ports(8080)});
        int attempts = 0;
        const bool ok = lb.execute_with_failover(
                *method, 2, [&attempts](const shared_ptr<load_balancer::backend>&, bool& connection_failed) {
                    ++attempts;
                    connection_failed = attempts == 1;
                    return attempts > 1;
                });
        EXPECT_TRUE(ok) << method->method().data();
        EXPECT_EQ(attempts, 2) << method->method().data();
        EXPECT_EQ(lb.healthy_count(), 2u);
    }
}

TEST(LoadBalancerStandards, FailoverSkipsRetryForPostPatchAndConnect) {
    const http_method* methods[] = {&http_method::POST(), &http_method::PATCH(), &http_method::CONNECT()};
    for (const auto* method: methods) {
        load_balancer lb;
        lb.add_backend({"h1", ports(8080)});
        int attempts = 0;
        const bool ok = lb.execute_with_failover(
                *method, 3, [&attempts](const shared_ptr<load_balancer::backend>&, bool& connection_failed) {
                    ++attempts;
                    connection_failed = true;
                    return false;
                });
        EXPECT_FALSE(ok) << method->method().data();
        EXPECT_EQ(attempts, 1) << method->method().data();
    }
}

TEST(LoadBalancerStandards, FailoverStopsOnNonTransportFailure) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    lb.add_backend({"h2", ports(8080)});
    int attempts = 0;
    const bool ok = lb.execute_with_failover(
            http_method::GET(), 3,
            [&attempts](const shared_ptr<load_balancer::backend>& backend, bool& connection_failed) {
                ++attempts;
                connection_failed = false;
                return backend->host == "never";
            });
    EXPECT_FALSE(ok);
    EXPECT_EQ(attempts, 1);
    EXPECT_EQ(lb.healthy_count(), 2u);
}

TEST(LoadBalancerStandards, FailoverMarksFailedBackendUnhealthy) {
    load_balancer lb;
    lb.set_max_failures(1);
    lb.add_backend({"h1", ports(8080)});
    lb.add_backend({"h2", ports(8080)});
    int attempts = 0;
    const bool ok = lb.execute_with_failover(
            http_method::GET(), 1, [&attempts](const shared_ptr<load_balancer::backend>&, bool& connection_failed) {
                ++attempts;
                connection_failed = true;
                return false;
            });
    EXPECT_FALSE(ok);
    EXPECT_EQ(attempts, 1);
    EXPECT_EQ(lb.healthy_count(), 1u);
}

TEST(LoadBalancerStandards, RemoveBackendRemovesFirstMatchOnly) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    lb.add_backend({"h1", ports(8080)});
    lb.add_backend({"h2", ports(8080)});
    EXPECT_EQ(lb.backend_hosts().size(), 3u);
    lb.remove_backend("h1", ports(8080));
    EXPECT_EQ(lb.backend_count(), 2u);
    lb.remove_backend("h1", ports(8080));
    EXPECT_EQ(lb.backend_count(), 1u);
    lb.remove_backend("h1", ports(8080));
    EXPECT_EQ(lb.backend_count(), 1u);
    const auto remaining = lb.backend_hosts();
    ASSERT_EQ(remaining.size(), 1u);
    EXPECT_EQ(remaining[0], "h2:8080");
}

TEST(LoadBalancerStandards, BackendHostsUseHostPortFormat) {
    load_balancer lb;
    lb.add_backend({"alpha", ports(8001)});
    lb.add_backend({"beta", ports(9002)});
    const auto hosts = lb.backend_hosts();
    ASSERT_EQ(hosts.size(), 2u);
    EXPECT_EQ(hosts[0], "alpha:8001");
    EXPECT_EQ(hosts[1], "beta:9002");
}
