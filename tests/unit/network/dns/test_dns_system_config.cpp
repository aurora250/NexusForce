#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/network/dns/dns_system_config.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;

namespace {
    ip_address make_ip(const char* text) {
        const optional<ip_address> parsed = ip_address::parse(text);
        EXPECT_TRUE(parsed.has_value());
        return parsed.has_value() ? *parsed : ip_address{};
    }
} // namespace


class DNSSystemConfigTest : public testing::Test {
protected:
    void SetUp() override {
        file_path_ = path::current_path() / path("test_dns_system_config_resolv_" +
                                                 to_string(static_cast<int64_t>(process::current_id())) + ".conf");
        filesystem::remove(file_path_);
    }

    void TearDown() override { filesystem::remove(file_path_); }

    bool write_config(const string& content) const {
        filesystem::remove(file_path_);
        return filesystem::create_and_write(file_path_, content);
    }

    path file_path_;
};

TEST_F(DNSSystemConfigTest, ParsesResolvConfDirectives) {
    ASSERT_TRUE(write_config("# leading comment\n"
                             "; semicolon comment\n"
                             "nameserver 192.168.1.1 # trailing comment\n"
                             "nameserver 2001:db8::53\n"
                             "nameserver 192.168.1.1\n"
                             "nameserver not-an-address\n"
                             "search example.com corp.example.com\n"
                             "options ndots:3 timeout:7 attempts:4 rotate\n"
                             "sortlist 10.0.0.0/8 192.168.1.0 2001:db8::/32\n"));

    const optional<dns_system_config> cfg = dns_system_config::from_resolv_conf(file_path_);
    ASSERT_TRUE(cfg.has_value());

    ASSERT_EQ(cfg->nameservers.size(), 2u);
    EXPECT_STREQ(cfg->nameservers[0].data(), "192.168.1.1");
    EXPECT_STREQ(cfg->nameservers[1].data(), "2001:db8::53");

    ASSERT_EQ(cfg->search_domains.size(), 2u);
    EXPECT_STREQ(cfg->search_domains[0].data(), "example.com");
    EXPECT_STREQ(cfg->search_domains[1].data(), "corp.example.com");

    EXPECT_EQ(cfg->ndots, 3);
    EXPECT_EQ(cfg->timeout.count(), 7000LL);
    EXPECT_EQ(cfg->attempts, 4);
    EXPECT_TRUE(cfg->rotate);
    EXPECT_FALSE(cfg->single_request);
    EXPECT_FALSE(cfg->trust_ad);

    ASSERT_EQ(cfg->sortlist.size(), 3u);
    EXPECT_TRUE(cfg->sortlist[0].first == make_ip("10.0.0.0"));
    EXPECT_TRUE(cfg->sortlist[0].second == make_ip("255.0.0.0"));
    EXPECT_TRUE(cfg->sortlist[1].first == make_ip("192.168.1.0"));
    EXPECT_TRUE(cfg->sortlist[1].second == make_ip("255.255.255.255"));
    EXPECT_TRUE(cfg->sortlist[2].first == make_ip("2001:db8::"));
    EXPECT_TRUE(cfg->sortlist[2].second == make_ip("ffff:ffff:0:0:0:0:0:0"));

    EXPECT_TRUE(cfg->source_path == file_path_);
}

TEST_F(DNSSystemConfigTest, AppliesDomainAndClampsOptions) {
    ASSERT_TRUE(write_config("domain example.org\n"
                             "options single-request trust-ad ndots:99 timeout:0 attempts:0\n"));

    const optional<dns_system_config> cfg = dns_system_config::from_resolv_conf(file_path_);
    ASSERT_TRUE(cfg.has_value());

    ASSERT_EQ(cfg->search_domains.size(), 1u);
    EXPECT_STREQ(cfg->search_domains[0].data(), "example.org");
    EXPECT_EQ(cfg->ndots, 15);
    EXPECT_EQ(cfg->timeout.count(), 1000LL);
    EXPECT_EQ(cfg->attempts, 1);
    EXPECT_FALSE(cfg->rotate);
    EXPECT_TRUE(cfg->single_request);
    EXPECT_TRUE(cfg->trust_ad);
}

TEST_F(DNSSystemConfigTest, IgnoresInvalidEntries) {
    ASSERT_TRUE(write_config("nameserver 300.300.300.300\n"
                             "nameserver not-an-ip\n"
                             "search\n"
                             "options ndots:abc timeout:xyz attempts:-1 unknown-option\n"
                             "sortlist bad/8 10.0.0.0/33 2001:db8::/129 1.2.3.4/-1 5.6.7.8/garbage 10.0.0.0/24\n"));

    const optional<dns_system_config> cfg = dns_system_config::from_resolv_conf(file_path_);
    ASSERT_TRUE(cfg.has_value());

    EXPECT_TRUE(cfg->nameservers.empty());
    EXPECT_TRUE(cfg->search_domains.empty());
    EXPECT_EQ(cfg->ndots, 1);
    EXPECT_EQ(cfg->timeout.count(), 5000LL);
    EXPECT_EQ(cfg->attempts, 2);
    EXPECT_FALSE(cfg->rotate);
    EXPECT_FALSE(cfg->single_request);
    EXPECT_FALSE(cfg->trust_ad);

    ASSERT_EQ(cfg->sortlist.size(), 1u);
    EXPECT_TRUE(cfg->sortlist[0].first == make_ip("10.0.0.0"));
    EXPECT_TRUE(cfg->sortlist[0].second == make_ip("255.255.255.0"));
}

TEST_F(DNSSystemConfigTest, AcceptsIpv6Forms) {
    ASSERT_TRUE(write_config("nameserver [2001:db8::1]\n"
                             "nameserver fe80::1%eth0\n"));

    const optional<dns_system_config> cfg = dns_system_config::from_resolv_conf(file_path_);
    ASSERT_TRUE(cfg.has_value());

    ASSERT_EQ(cfg->nameservers.size(), 2u);
    EXPECT_STREQ(cfg->nameservers[0].data(), "2001:db8::1");
    EXPECT_STREQ(cfg->nameservers[1].data(), "fe80::1");
}

TEST_F(DNSSystemConfigTest, ReturnsNoneForMissingFile) {
    const optional<dns_system_config> cfg =
            dns_system_config::from_resolv_conf(path::current_path() / path("test_dns_system_config_missing.conf"));
    EXPECT_FALSE(cfg.has_value());
}

TEST_F(DNSSystemConfigTest, ParsesSortlistText) {
    const vector<pair<ip_address, ip_address>> entries =
            dns_system_config::parse_sortlist("192.168.1.0/24 fe80::/10 10.1.2.3 2001:db8::1 bad 1.2.3.4/255.255.0.0");

    ASSERT_EQ(entries.size(), 5u);
    EXPECT_TRUE(entries[0].first == make_ip("192.168.1.0"));
    EXPECT_TRUE(entries[0].second == make_ip("255.255.255.0"));
    EXPECT_TRUE(entries[1].first == make_ip("fe80::"));
    EXPECT_TRUE(entries[1].second == make_ip("ffc0:0:0:0:0:0:0:0"));
    EXPECT_TRUE(entries[2].first == make_ip("10.1.2.3"));
    EXPECT_TRUE(entries[2].second == make_ip("255.255.255.255"));
    EXPECT_TRUE(entries[3].first == make_ip("2001:db8::1"));
    EXPECT_TRUE(entries[3].second == make_ip("ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff"));
    EXPECT_TRUE(entries[4].first == make_ip("1.2.3.4"));
    EXPECT_TRUE(entries[4].second == make_ip("255.255.0.0"));

    EXPECT_TRUE(dns_system_config::parse_sortlist("").empty());
    EXPECT_TRUE(dns_system_config::parse_sortlist("   ").empty());
    EXPECT_TRUE(dns_system_config::parse_sortlist("bad 1.2.3.4/33 2001:db8::/200").empty());
}

TEST_F(DNSSystemConfigTest, ReloadsWhenContentChanges) {
    ASSERT_TRUE(write_config("nameserver 1.1.1.1\noptions ndots:2\n"));
    optional<dns_system_config> cfg = dns_system_config::from_resolv_conf(file_path_);
    ASSERT_TRUE(cfg.has_value());
    EXPECT_FALSE(cfg->reload_if_changed());

    ASSERT_TRUE(write_config("nameserver 9.9.9.9\noptions ndots:4 timeout:3\n"));
    EXPECT_TRUE(cfg->reload_if_changed());
    ASSERT_EQ(cfg->nameservers.size(), 1u);
    EXPECT_STREQ(cfg->nameservers[0].data(), "9.9.9.9");
    EXPECT_EQ(cfg->ndots, 4);
    EXPECT_EQ(cfg->timeout.count(), 3000LL);
    EXPECT_FALSE(cfg->reload_if_changed());

    EXPECT_TRUE(filesystem::remove(file_path_));
    EXPECT_FALSE(cfg->reload_if_changed());
}

TEST(DnsSystemConfigPlatformTest, LoadsPlatformConfigurationOrSkips) {
    const optional<dns_system_config> cfg = dns_system_config::load_platform();
    if (!cfg.has_value()) {
        GTEST_SKIP() << "platform DNS configuration is not available";
    }

    EXPECT_FALSE(cfg->source_path.empty());
    EXPECT_FALSE(cfg->nameservers.empty());
    for (const auto& nameserver: cfg->nameservers) {
        EXPECT_TRUE(ip_address::parse(nameserver).has_value()) << nameserver.data();
    }
}

TEST_F(DNSSystemConfigTest, HandlesEdgeOptionsAndLargeNumbers) {
    ASSERT_TRUE(write_config("options : ndots:5000000000 ndots:99999999999999999999999999999999 "
                             "timeout:0 attempts:0 rotate: single-request-reopen: trust-ad: unknown:1\n"
                             "domain\nsearch\nsortlist\n"));
    const optional<dns_system_config> cfg = dns_system_config::from_resolv_conf(file_path_);
    ASSERT_TRUE(cfg.has_value());
    EXPECT_EQ(cfg->ndots, 1);
    EXPECT_EQ(cfg->timeout.count(), 1000);
    EXPECT_EQ(cfg->attempts, 1);
    EXPECT_FALSE(cfg->rotate);
    EXPECT_FALSE(cfg->single_request);
    EXPECT_FALSE(cfg->trust_ad);
}

TEST_F(DNSSystemConfigTest, ReloadRejectsMissingSourceAndMissingFile) {
    dns_system_config standalone;
    EXPECT_FALSE(standalone.reload_if_changed());
    ASSERT_TRUE(write_config("nameserver 1.1.1.1\n"));
    optional<dns_system_config> cfg = dns_system_config::from_resolv_conf(file_path_);
    ASSERT_TRUE(cfg.has_value());
    filesystem::remove(file_path_);
    EXPECT_FALSE(cfg->reload_if_changed());
}
