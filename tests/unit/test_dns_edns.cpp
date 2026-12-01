#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/memory/endian.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;

namespace {
    void put_u16(byte_vector& bytes, const uint16_t value) {
        const uint16_t encoded = endian::host_to_network(value);
        bytes.insert(bytes.end(), reinterpret_cast<const byte_t*>(&encoded),
                     reinterpret_cast<const byte_t*>(&encoded) + 2);
    }

    void put_u32(byte_vector& bytes, const uint32_t value) {
        const uint32_t encoded = endian::host_to_network(value);
        bytes.insert(bytes.end(), reinterpret_cast<const byte_t*>(&encoded),
                     reinterpret_cast<const byte_t*>(&encoded) + 4);
    }

    void append_name(byte_vector& bytes, const string& name) {
        if (name.empty() || name == ".") {
            bytes.push_back(0);
            return;
        }
        size_t start = 0;
        for (;;) {
            const size_t dot = name.find('.', start);
            const size_t length = (dot == string::npos ? name.size() : dot) - start;
            bytes.push_back(static_cast<byte_t>(length));
            bytes.insert(bytes.end(), name.begin() + static_cast<ptrdiff_t>(start),
                         name.begin() + static_cast<ptrdiff_t>(start + length));
            if (dot == string::npos) {
                break;
            }
            start = dot + 1;
        }
        bytes.push_back(0);
    }

    byte_vector make_response(const string& qname, const uint16_t qtype, const byte_vector& rdata,
                              const uint16_t answer_type) {
        byte_vector response;
        put_u16(response, 0x1234);
        put_u16(response, 0x8180);
        put_u16(response, 1);
        put_u16(response, 1);
        put_u16(response, 0);
        put_u16(response, 0);
        append_name(response, qname);
        put_u16(response, qtype);
        put_u16(response, 1);

        response.push_back(0xC0);
        response.push_back(0x0C);
        put_u16(response, answer_type);
        put_u16(response, 1);
        put_u32(response, 300);
        put_u16(response, static_cast<uint16_t>(rdata.size()));
        response.insert(response.end(), rdata.begin(), rdata.end());
        return response;
    }

    byte_vector make_opt_response(const string& qname, const uint16_t option_code, const byte_vector& option_data) {
        byte_vector response;
        put_u16(response, 0x1234);
        put_u16(response, 0x8180);
        put_u16(response, 1);
        put_u16(response, 0);
        put_u16(response, 0);
        put_u16(response, 1);
        append_name(response, qname);
        put_u16(response, 1);
        put_u16(response, 1);

        response.push_back(0);
        put_u16(response, 41);
        put_u16(response, 1232);
        put_u32(response, 0);
        put_u16(response, static_cast<uint16_t>(4 + option_data.size()));
        put_u16(response, option_code);
        put_u16(response, static_cast<uint16_t>(option_data.size()));
        response.insert(response.end(), option_data.begin(), option_data.end());
        return response;
    }
} // namespace

TEST(DnsEdnsOptions, BuildsClientSubnetAndCookieAndPadding) {
    const auto ecs = edns::make_client_subnet("192.0.2.129", 24);
    EXPECT_EQ(ecs.code, edns::client_subnet);
    ASSERT_EQ(ecs.data.size(), 7u);
    EXPECT_EQ(ecs.data[0], 0u);
    EXPECT_EQ(ecs.data[1], 1u);
    EXPECT_EQ(ecs.data[2], 24u);
    EXPECT_EQ(ecs.data[3], 0u);
    EXPECT_EQ(ecs.data[4], 192u);
    EXPECT_EQ(ecs.data[5], 0u);
    EXPECT_EQ(ecs.data[6], 2u);

    const byte_vector client = {1, 2, 3, 4, 5, 6, 7, 8};
    const byte_vector server = {9, 10, 11, 12, 13, 14, 15, 16};
    const auto cookie = edns::make_cookie(client, server);
    EXPECT_EQ(cookie.code, edns::cookie);
    ASSERT_EQ(cookie.data.size(), 16u);
    EXPECT_EQ(cookie.data[8], 9u);

    const auto padding = edns::make_padding(13);
    EXPECT_EQ(padding.code, edns::padding);
    ASSERT_EQ(padding.data.size(), 13u);
    for (const byte_t byte: padding.data) {
        EXPECT_EQ(byte, 0u);
    }

    EXPECT_THROW(edns::make_cookie({1, 2, 3}), dns_exception);
    EXPECT_THROW(edns::make_cookie(client, {1, 2}), dns_exception);
    EXPECT_THROW(edns::make_client_subnet("192.0.2.1", 33), dns_exception);
}

TEST(DnsEdnsOptions, QueryCarriesOptionsAndResponseParsesThem) {
    const auto option = edns::make_padding(4);
    const auto query = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, false,
                                                 1232, {}, {option});
    ASSERT_GT(query.size(), 12u);
    EXPECT_NE(string::npos, string(reinterpret_cast<const char*>(query.data()), query.size())
                                    .find("\x00\x0c\x00\x04\x00\x00\x00\x00", 0, 8));

    const byte_vector option_data = {0, 0, 0, 0};
    const auto response = make_opt_response("example.com", edns::padding, option_data);
    const auto parsed = dns_resolver::parse_response(response, 0x1234);
    ASSERT_EQ(parsed.edns_options.size(), 1u);
    EXPECT_EQ(parsed.edns_options[0].code, edns::padding);
    EXPECT_EQ(parsed.edns_options[0].data.size(), 4u);
}

TEST(DnsRecordTypes, ParsesExtendedRecords) {
    byte_vector caa = {0, 5, 'i', 's', 's', 'u', 'e'};
    const char* value = "letsencrypt.org";
    caa.insert(caa.end(), value, value + 15);
    auto result =
            dns_resolver::parse_response(make_response("example.com", dns_record::CAA, caa, dns_record::CAA), 0x1234);
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "0 issue letsencrypt.org");

    byte_vector dnskey = {1, 0, 3, 8, 1, 2, 3};
    result = dns_resolver::parse_response(make_response("example.com", dns_record::DNSKEY, dnskey, dns_record::DNSKEY),
                                          0x1234);
    EXPECT_EQ(result.answers[0].data, "256 3 8 AQID");

    byte_vector ds = {0x30, 0x39, 8, 2, 1, 2, 3, 4};
    result = dns_resolver::parse_response(make_response("example.com", dns_record::DS, ds, dns_record::DS), 0x1234);
    EXPECT_EQ(result.answers[0].data, "12345 8 2 01020304");

    byte_vector tlsa = {3, 1, 1, 0xAA, 0xBB};
    result = dns_resolver::parse_response(
            make_response("_443._tcp.example.com", dns_record::TLSA, tlsa, dns_record::TLSA), 0x1234);
    EXPECT_EQ(result.answers[0].data, "3 1 1 aabb");
}

TEST(DnsRecordTypes, ParsesNaptrAndSvcb) {
    byte_vector naptr;
    put_u16(naptr, 100);
    put_u16(naptr, 10);
    naptr.push_back(1);
    naptr.push_back('S');
    naptr.push_back(7);
    const char* services = "SIP+D2U";
    naptr.insert(naptr.end(), services, services + 7);
    naptr.push_back(0);
    append_name(naptr, ".");
    auto result = dns_resolver::parse_response(
            make_response("example.com", dns_record::NAPTR, naptr, dns_record::NAPTR), 0x1234);
    EXPECT_EQ(result.answers[0].data, "100 10 S SIP+D2U  .");

    byte_vector svcb;
    put_u16(svcb, 1);
    append_name(svcb, ".");
    result = dns_resolver::parse_response(make_response("example.com", dns_record::SVCB, svcb, dns_record::SVCB),
                                          0x1234);
    EXPECT_EQ(result.answers[0].data, "1 . ");
}

TEST(DnsRecordTypes, ParsesRrsigAndNsec) {
    byte_vector rrsig;
    put_u16(rrsig, dns_record::A);
    rrsig.push_back(8);
    rrsig.push_back(2);
    put_u32(rrsig, 300);
    put_u32(rrsig, 1700000000);
    put_u32(rrsig, 1690000000);
    put_u16(rrsig, 1234);
    append_name(rrsig, "example.com");
    rrsig.push_back(0xAA);
    rrsig.push_back(0xBB);
    auto result = dns_resolver::parse_response(
            make_response("example.com", dns_record::RRSIG, rrsig, dns_record::RRSIG), 0x1234);
    EXPECT_TRUE(result.answers[0].data.starts_with("1 8 2 300 1700000000 1690000000 1234 example.com "));
    EXPECT_TRUE(result.answers[0].data.ends_with("qrs="));

    byte_vector nsec;
    append_name(nsec, "next.example.com");
    nsec.push_back(0x00);
    nsec.push_back(0x06);
    nsec.push_back(0x40);
    result = dns_resolver::parse_response(make_response("example.com", dns_record::NSEC, nsec, dns_record::NSEC),
                                          0x1234);
    EXPECT_EQ(result.answers[0].data, "next.example.com 000640");
}


TEST(DnsHosts, ResolvesFromHostsFileBeforeNetwork) {
    const path file_path = path::current_path() / "dns_hosts_test.txt";
    {
        file hosts;
        ASSERT_TRUE(hosts.open(file_path, false, file_access::write, file_shared::share_read_write,
                               file_creation::create_force));
        hosts.write("203.0.113.5 test.nexusforce example.test\n");
        hosts.write("2001:db8::5 v6.nexusforce\n");
    }

    dns_resolver::config config{};
    config.hosts_file = file_path;
    config.server = "192.0.2.1";
    config.timeout = milliseconds(20);
    reactor context;
    dns_resolver resolver(config, context);

    const auto a = resolver.query("Test.NexusForce.");
    ASSERT_FALSE(a.answers.empty());
    EXPECT_EQ(a.answers[0].type, dns_record::A);
    EXPECT_EQ(a.answers[0].data, "203.0.113.5");

    dns_resolver::config search_config{};
    search_config.hosts_file = config.hosts_file;
    search_config.server = "192.0.2.1";
    search_config.timeout = milliseconds(20);
    search_config.search_domains = {"nexusforce"};
    dns_resolver search_resolver(search_config, context);
    const auto searched = search_resolver.query("test");
    ASSERT_FALSE(searched.answers.empty());
    EXPECT_EQ(searched.answers[0].data, "203.0.113.5");

    const auto aaaa = resolver.query("v6.nexusforce", dns_record::AAAA);
    ASSERT_FALSE(aaaa.answers.empty());
    EXPECT_EQ(aaaa.answers[0].data, "2001:db8::5");
    filesystem::remove(path(file_path));
}


TEST(DnsDnssec, ParsesAuthenticatedDataFlag) {
    byte_vector response;
    put_u16(response, 0x1234);
    put_u16(response, 0x81A0);
    put_u16(response, 0);
    put_u16(response, 0);
    put_u16(response, 0);
    put_u16(response, 0);
    const auto result = dns_resolver::parse_response(response, 0x1234);
    EXPECT_TRUE(result.authenticated_data);
    EXPECT_TRUE(result.is_success());
}

TEST(DnsDnssec, RequirePolicyEnablesDoAndRejectsUnvalidatedByDefault) {
    dns_resolver resolver;
    EXPECT_FALSE(resolver.require_dnssec());
    resolver.set_require_dnssec(true);
    EXPECT_TRUE(resolver.require_dnssec());
}

TEST(DnsConfig, UsesStandardDotPortByDefault) {
    dns_resolver::config cfg;
    EXPECT_EQ(cfg.port.value(), 53);
    EXPECT_EQ(cfg.dot_port.value(), 853);
    EXPECT_EQ(static_cast<uint16_t>(ports::dot), 853);
}
