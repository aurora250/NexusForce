#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;

namespace {
    path make_hosts_file() {
        const path file_path = path::current_path() / "dns_feature_hosts.txt";
        static_cast<void>(filesystem::remove(file_path));
        file hosts;
        static_cast<void>(hosts.open(file_path, false, file_access::write, file_shared::share_read_write,
                                     file_creation::create_force));
        hosts.write("127.0.0.1 myhost.example\n::1 myhost.example\n192.0.2.10 myhost.example\n");
        hosts.close();
        return file_path;
    }
} // namespace


TEST(DnsResolverFeatures, AppliesSystemConfig) {
    dns_resolver resolver;
    dns_system_config system_config;
    system_config.nameservers = {"192.0.2.1", "198.51.100.1"};
    system_config.search_domains = {"example"};
    system_config.ndots = 3;
    system_config.timeout = milliseconds(1234);
    system_config.rotate = true;
    resolver.set_system_config(system_config);

    const auto health = resolver.server_health();
    ASSERT_EQ(health.size(), 2U);
    EXPECT_EQ(health[0].address, "192.0.2.1");
    EXPECT_EQ(health[1].address, "198.51.100.1");
    EXPECT_EQ(resolver.timeout().count(), 1234);
}

TEST(DnsResolverFeatures, CachePolicyAndStats) {
    dns_resolver resolver;
    resolver.set_cache_capacity(2_B);
    resolver.set_serve_stale(seconds(30));
    resolver.set_prefetch_threshold(seconds(10));
    EXPECT_EQ(resolver.cache_stats().inserts, 0U);
    EXPECT_TRUE(resolver.prefetch_keys().empty());
    resolver.clear_cache();
}

TEST(DnsResolverFeatures, PollAndPostDriveContext) {
    reactor ioc;
    dns_resolver resolver(dns_resolver::config{}, ioc);
    bool ran = false;
    resolver.post([&ran]() { ran = true; });
    resolver.poll(milliseconds(100));
    EXPECT_TRUE(ran);
}

TEST(DnsResolverFeatures, OrdersSrvByPriorityAndWeight) {
    vector<dns_srv_record> records;
    records.emplace_back(20, 0, 8443, "late.example");
    records.emplace_back(10, 0, 443, "first.example");
    records.emplace_back(10, 1, 444, "weighted.example");
    const auto ordered = dns_resolver::order_srv_records(records);
    ASSERT_EQ(ordered.size(), 3U);
    EXPECT_EQ(ordered[0].priority, 10);
    EXPECT_EQ(ordered[1].priority, 10);
    EXPECT_EQ(ordered[2].priority, 20);
    EXPECT_EQ(ordered[2].target, "late.example");
}

TEST(DnsResolverFeatures, ResolveLocalhostWithTrailingDot) {
    dns_resolver resolver;
    const auto addresses = resolver.resolve_host("foo.localhost.", ports(443), true);
    ASSERT_EQ(addresses.size(), 2U);
    EXPECT_TRUE(addresses[0].is_ipv6());
    EXPECT_TRUE(addresses[1].is_ipv4());
}

TEST(DnsResolverFeatures, ResolveEndpointsFromHosts) {
    const path hosts_path = make_hosts_file();
    dns_resolver::config cfg;
    cfg.server = "192.0.2.1";
    cfg.hosts_file = hosts_path;
    cfg.use_hosts = true;
    reactor ioc;
    dns_resolver resolver(cfg, ioc);

    vector<dns_endpoint> endpoints;
    try {
        endpoints = resolver.resolve_endpoints("myhost.example", "https", true);
    } catch (const exception& e) {
        FAIL() << e.what();
    }
    ASSERT_GE(endpoints.size(), 3U);
    EXPECT_EQ(endpoints[0].port.value(), 443);
    EXPECT_TRUE(endpoints[0].address.is_ipv6());
    EXPECT_EQ(endpoints[1].port.value(), 443);
    EXPECT_TRUE(endpoints[1].address.is_ipv4());

    const auto a_records = resolver.resolve_a("myhost.example");
    EXPECT_EQ(a_records.size(), 2U);

    const auto numeric = resolver.resolve_endpoints("myhost.example", "8443");
    ASSERT_FALSE(numeric.empty());
    EXPECT_EQ(numeric[0].port.value(), 8443);
    static_cast<void>(filesystem::remove(hosts_path));
}
