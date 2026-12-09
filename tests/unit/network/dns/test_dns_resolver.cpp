#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <gtest/gtest.h>
#include "../../../helper/async.hpp"
using namespace neforce;
using namespace neforce::dns;

namespace {
    byte_vector make_header(const uint16_t id, const uint16_t flags, const uint16_t qdcount = 0,
                            const uint16_t ancount = 0, const uint16_t nscount = 0, const uint16_t arcount = 0) {
        byte_vector h(12);
        auto write_u16 = [&](const size_t offset, const uint16_t val) {
            const uint16_t nv = endian::host_to_network(val);
            memory_copy(h.data() + offset, &nv, 2);
        };
        write_u16(0, id);
        write_u16(2, flags);
        write_u16(4, qdcount);
        write_u16(6, ancount);
        write_u16(8, nscount);
        write_u16(10, arcount);
        return h;
    }

    byte_vector encode_name(const string& domain) {
        byte_vector e;
        size_t start = 0;
        while (start < domain.size()) {
            auto pos = domain.find('.', start);
            if (pos == string::npos) {
                pos = domain.size();
            }
            auto len = pos - start;
            e.push_back(static_cast<byte_t>(len));
            e.insert(e.end(), domain.begin() + start, domain.begin() + pos);
            start = pos + 1;
        }
        e.push_back(0x00);
        return e;
    }

    void append_question(byte_vector& v, const string& name, const uint16_t qtype, const uint16_t qclass = 1) {
        auto enc = encode_name(name);
        v.insert(v.end(), enc.begin(), enc.end());
        const uint16_t ntype = endian::host_to_network(qtype);
        const uint16_t nclass = endian::host_to_network(qclass);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
    }

    void append_a_record(byte_vector& v, const string& name, const uint32_t ttl, const string& ip) {
        auto enc = encode_name(name);
        v.insert(v.end(), enc.begin(), enc.end());
        const uint16_t ntype = endian::host_to_network<uint16_t>(1);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
        const uint16_t nclass = endian::host_to_network<uint16_t>(1);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
        const uint32_t nttl = endian::host_to_network(ttl);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
        const uint16_t nrdlen = endian::host_to_network<uint16_t>(4);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
        const auto parsed = ip_address::parse(ip);
        const auto* address_bytes = reinterpret_cast<const byte_t*>(&parsed->address().get<::sockaddr_in>().sin_addr);
        v.insert(v.end(), address_bytes, address_bytes + 4);
    }

    dns_query_result make_ttl_result(const vector<uint32_t>& ttls, const bool success = true) {
        dns_query_result result;
        result.response_code = success ? dns_response::non_error : dns_response::name_error;
        for (const uint32_t ttl: ttls) {
            result.answers.push_back(dns_record("www.example.com", dns_record::A, dns_class::internet, ttl, "1.2.3.4"));
        }
        return result;
    }


    void put_u16(byte_vector& out, const uint16_t value) {
        const uint16_t encoded = endian::host_to_network(value);
        out.insert(out.end(), reinterpret_cast<const byte_t*>(&encoded), reinterpret_cast<const byte_t*>(&encoded) + 2);
    }

    void put_u32(byte_vector& out, const uint32_t value) {
        const uint32_t encoded = endian::host_to_network(value);
        out.insert(out.end(), reinterpret_cast<const byte_t*>(&encoded), reinterpret_cast<const byte_t*>(&encoded) + 4);
    }

    uint16_t read_u16(const byte_vector& data, const size_t offset) {
        return static_cast<uint16_t>((static_cast<uint16_t>(data[offset]) << 8) | data[offset + 1]);
    }

    byte_vector encode_name_2(const string_view name) {
        byte_vector encoded;
        string value(name);
        while (!value.empty() && value.back() == '.') {
            value.pop_back();
        }
        if (value.empty()) {
            encoded.push_back(0);
            return encoded;
        }
        size_t start = 0;
        while (start < value.size()) {
            const size_t dot = value.find('.', start);
            const size_t end = dot == string::npos ? value.size() : dot;
            encoded.push_back(static_cast<byte_t>(end - start));
            encoded.insert(encoded.end(), value.begin() + static_cast<ptrdiff_t>(start),
                           value.begin() + static_cast<ptrdiff_t>(end));
            if (dot == string::npos) {
                break;
            }
            start = dot + 1;
        }
        encoded.push_back(0);
        return encoded;
    }

    size_t question_end(const byte_vector& query) {
        size_t offset = 12;
        while (offset < query.size() && query[offset] != 0) {
            offset += static_cast<size_t>(query[offset]) + 1;
        }
        return offset + 1 + 4;
    }

    string question_name(const byte_vector& query) {
        string name;
        size_t offset = 12;
        while (offset < query.size() && query[offset] != 0) {
            const size_t length = query[offset];
            if (!name.empty()) {
                name += '.';
            }
            name.append(reinterpret_cast<const char*>(&query[offset + 1]), length);
            offset += length + 1;
        }
        for (char& c: name) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
        return name;
    }

    uint16_t question_type(const byte_vector& query) { return read_u16(query, question_end(query) - 4); }

    void add_record(byte_vector& message, const string_view owner, const uint16_t type, const uint32_t ttl,
                    const byte_vector& rdata) {
        const auto encoded = encode_name_2(owner);
        message.insert(message.end(), encoded.begin(), encoded.end());
        put_u16(message, type);
        put_u16(message, 1);
        put_u32(message, ttl);
        put_u16(message, static_cast<uint16_t>(rdata.size()));
        message.insert(message.end(), rdata.begin(), rdata.end());
    }

    byte_vector make_header_2(const byte_vector& query, const uint16_t flags, const uint16_t ancount,
                              const uint16_t nscount, const uint16_t arcount) {
        byte_vector message;
        put_u16(message, read_u16(query, 0));
        put_u16(message, static_cast<uint16_t>(flags | (read_u16(query, 2) & 0x0100)));
        put_u16(message, 1);
        put_u16(message, ancount);
        put_u16(message, nscount);
        put_u16(message, arcount);
        const size_t end = question_end(query);
        message.insert(message.end(), query.begin() + 12, query.begin() + static_cast<ptrdiff_t>(end));
        return message;
    }

    byte_vector ipv4_rdata(const string_view address) {
        const auto parsed = ip_address::parse(string(address));
        const auto* bytes = reinterpret_cast<const byte_t*>(&parsed->address().get<::sockaddr_in>().sin_addr);
        return byte_vector(bytes, bytes + 4);
    }

    byte_vector make_referral(const byte_vector& query, const string_view zone, const string_view ns,
                              const string_view glue) {
        const bool with_glue = !glue.empty();
        auto message = make_header_2(query, 0x8000, 0, 1, with_glue ? 1 : 0);
        add_record(message, zone, 2, 60, encode_name_2(ns));
        if (with_glue) {
            add_record(message, ns, 1, 60, ipv4_rdata(glue));
        }
        return message;
    }

    byte_vector make_answer(const byte_vector& query, const string_view owner, const string_view address) {
        auto message = make_header_2(query, 0x8400, 1, 0, 0);
        add_record(message, owner, 1, 60, ipv4_rdata(address));
        return message;
    }

    byte_vector make_cname(const byte_vector& query, const string_view owner, const string_view target) {
        auto message = make_header_2(query, 0x8400, 1, 0, 0);
        add_record(message, owner, 5, 60, encode_name_2(target));
        return message;
    }

    byte_vector make_nxdomain(const byte_vector& query) { return make_header_2(query, 0x8003, 0, 0, 0); }

    byte_vector make_servfail(const byte_vector& query) { return make_header_2(query, 0x8002, 0, 0, 0); }

    uint16_t pick_port() {
        static atomic<uint16_t> next_port{55200};
        for (int attempt = 0; attempt < 80; ++attempt) {
            const uint16_t port = next_port.fetch_add(1);
            try {
                udp_socket socket;
                socket.open();
                socket.bind(*ip_address::parse("127.0.0.1", ports{port}));
                socket.close();
                return port;
            } catch (...) {
                // NOLINTNEXTLINE(bugprone-empty-catch)
            }
        }
        return 0;
    }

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


TEST(DomainNameCompression, SimplePointer) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 2, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());

    append_question(resp, "example.com", 1);
    append_a_record(resp, "example.com", 300, "93.184.216.34");

    resp.push_back(0xC0);
    resp.push_back(12);
    const uint16_t ntype = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t nclass = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
    const uint32_t nttl = endian::host_to_network<uint32_t>(300);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    const uint16_t nrdlen = endian::host_to_network<uint16_t>(4);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    const auto parsed = ip_address::parse("1.2.3.4");
    const auto* address_bytes = reinterpret_cast<const byte_t*>(&parsed->address().get<::sockaddr_in>().sin_addr);
    resp.insert(resp.end(), address_bytes, address_bytes + 4);

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 2);
    EXPECT_EQ(result.answers[0].name, "example.com");
    EXPECT_EQ(result.answers[1].name, "example.com");
}

TEST(DnsResolverConfig, DefaultConfiguration) {
    dns_resolver::config cfg;
    EXPECT_EQ(cfg.server, "8.8.8.8");
    EXPECT_EQ(cfg.port, ports::dns);
    EXPECT_EQ(cfg.timeout, milliseconds(5000));
}

TEST(DnsResolver, ConstructWithValidConfig) {
    reactor ctx;
    dns_resolver::config cfg;
    cfg.server = "1.1.1.1";
    cfg.timeout = milliseconds(3000);
    EXPECT_NO_THROW({ dns_resolver client(cfg, ctx); });
}

TEST(DnsResolver, ConstructWithEmptyServerThrows) {
    reactor ctx;
    dns_resolver::config cfg;
    cfg.server = "";
    EXPECT_THROW({ dns_resolver client(cfg, ctx); }, dns_exception);
}

TEST(DnsResolver, ConstructWithZeroTimeoutThrows) {
    reactor ctx;
    dns_resolver::config cfg;
    cfg.timeout = milliseconds(0);
    EXPECT_THROW({ dns_resolver client(cfg, ctx); }, dns_exception);
}

TEST(DnsResolver, ConstructWithNegativeTimeoutThrows) {
    reactor ctx;
    dns_resolver::config cfg;
    cfg.timeout = milliseconds(-1);
    EXPECT_THROW({ dns_resolver client(cfg, ctx); }, dns_exception);
}

TEST(DnsResolver, DefaultConstructorDoesNotThrow) {
    EXPECT_NO_THROW({ dns_resolver client; });
}

TEST(DnsResolver, ConstructWithTCPFlag) {
    reactor ctx;
    dns_resolver::config cfg;
    EXPECT_NO_THROW({ dns_resolver client(cfg, ctx, true); });
    EXPECT_NO_THROW({ dns_resolver client(cfg, ctx, false); });
}

TEST(DnsResolver, SetConfig) {
    dns_resolver client;
    dns_resolver::config cfg;
    cfg.server = "9.9.9.9";
    cfg.timeout = milliseconds(2000);
    EXPECT_NO_THROW({ client.set_config(cfg); });
}

TEST(DnsResolver, SetTimeout) {
    dns_resolver client;
    EXPECT_NO_THROW({ client.set_timeout(milliseconds(1000)); });
    EXPECT_NO_THROW({ client.set_timeout(milliseconds(10000)); });
}

TEST(DnsResolver, SetUseTCP) {
    dns_resolver client;
    client.set_use_tcp(true);
    client.set_use_tcp(false);
}

TEST(DnsResolver, SetCacheTTL) {
    dns_resolver client;
    client.set_cache_ttl(seconds(60));
    client.set_cache_ttl(seconds(600));
    client.set_cache_ttl(seconds(0));
}

TEST(DnsResolver, SetRecursionDesired) {
    dns_resolver client;
    client.set_recursion_desired(true);
    client.set_recursion_desired(false);
}

TEST(DnsResolver, SetEDNSUDPPayload) {
    dns_resolver client;
    client.set_edns_udp_payload(512);
    client.set_edns_udp_payload(1232);
    client.set_edns_udp_payload(4096);
}

TEST(DnsResolver, SetDNSsecOK) {
    dns_resolver client;
    client.set_dnssec_ok(true);
    client.set_dnssec_ok(false);
}

TEST(DnsResolver, ClearCache) {
    dns_resolver client;
    EXPECT_NO_THROW({ client.clear_cache(); });
}


TEST(ParseEdgeCases, InvalidARecordLength) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    auto enc = encode_name("example.com");
    resp.insert(resp.end(), enc.begin(), enc.end());
    const uint16_t ntype = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t nclass = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
    const uint32_t nttl = endian::host_to_network<uint32_t>(300);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    const uint16_t nrdlen = endian::host_to_network<uint16_t>(3);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    resp.push_back(0x01);
    resp.push_back(0x02);
    resp.push_back(0x03);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, InvalidAAAARecordLength) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 28);

    auto enc = encode_name("example.com");
    resp.insert(resp.end(), enc.begin(), enc.end());
    const uint16_t ntype = endian::host_to_network<uint16_t>(28);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t nclass = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
    const uint32_t nttl = endian::host_to_network<uint32_t>(300);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    const uint16_t nrdlen = endian::host_to_network<uint16_t>(4);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    resp.push_back(0x01);
    resp.push_back(0x02);
    resp.push_back(0x03);
    resp.push_back(0x04);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, InvalidMXRecordLength) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 15);

    auto enc = encode_name("example.com");
    resp.insert(resp.end(), enc.begin(), enc.end());
    const uint16_t ntype = endian::host_to_network<uint16_t>(15);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t nclass = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
    const uint32_t nttl = endian::host_to_network<uint32_t>(300);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    const uint16_t nrdlen = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    resp.push_back(0x00);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, InvalidSRVRecordLength) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "_sip._tcp.example.com", 33);

    auto enc = encode_name("_sip._tcp.example.com");
    resp.insert(resp.end(), enc.begin(), enc.end());
    const uint16_t ntype = endian::host_to_network<uint16_t>(33);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t nclass = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
    const uint32_t nttl = endian::host_to_network<uint32_t>(300);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    const uint16_t nrdlen = endian::host_to_network<uint16_t>(5);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    for (int i = 0; i < 5; ++i) {
        resp.push_back(0x00);
    }

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, InvalidSOARecordLength) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 6);

    auto enc = encode_name("example.com");
    resp.insert(resp.end(), enc.begin(), enc.end());
    const uint16_t ntype = endian::host_to_network<uint16_t>(6);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t nclass = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
    const uint32_t nttl = endian::host_to_network<uint32_t>(300);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    const uint16_t nrdlen = endian::host_to_network<uint16_t>(5);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    for (int i = 0; i < 5; ++i) {
        resp.push_back(0x00);
    }

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, InvalidTXTRecordLength) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 16);

    auto enc = encode_name("example.com");
    resp.insert(resp.end(), enc.begin(), enc.end());
    const uint16_t ntype = endian::host_to_network<uint16_t>(16);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t nclass = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
    const uint32_t nttl = endian::host_to_network<uint32_t>(300);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    const uint16_t nrdlen = endian::host_to_network<uint16_t>(5);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    resp.push_back(10);
    resp.push_back('A');
    resp.push_back('B');
    resp.push_back('C');
    resp.push_back('D');

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, RDATAExceedsBuffer) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    auto enc = encode_name("example.com");
    resp.insert(resp.end(), enc.begin(), enc.end());
    const uint16_t ntype = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t nclass = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
    const uint32_t nttl = endian::host_to_network<uint32_t>(300);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    const uint16_t nrdlen = endian::host_to_network<uint16_t>(100);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    resp.push_back(0x00);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, DomainNamePointerExceedsBuffer) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 5);

    auto enc = encode_name("alias.example.com");
    resp.insert(resp.end(), enc.begin(), enc.end());
    const uint16_t ntype = endian::host_to_network<uint16_t>(5);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t nclass = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
    const uint32_t nttl = endian::host_to_network<uint32_t>(300);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    const uint16_t nrdlen = endian::host_to_network<uint16_t>(2);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    resp.push_back(0xFF);
    resp.push_back(0xFF);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, TooManyCompressionJumps) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    uint16_t ptr_offset = resp.size();
    resp.push_back(0xC0);
    resp.push_back(static_cast<byte_t>(ptr_offset & 0xFF));
    const uint16_t ntype = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t nclass = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
    const uint32_t nttl = endian::host_to_network<uint32_t>(300);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    const uint16_t nrdlen = endian::host_to_network<uint16_t>(4);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    uint32_t ip = 0x01020304;
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ip), reinterpret_cast<const byte_t*>(&ip) + 4);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, OPTRecordNonRootName) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    resp.push_back(0x03);
    resp.push_back('f');
    resp.push_back('o');
    resp.push_back('o');
    resp.push_back(0x00);
    const uint16_t ntype = endian::host_to_network<uint16_t>(41);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t npayload = endian::host_to_network<uint16_t>(1232);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&npayload), reinterpret_cast<const byte_t*>(&npayload) + 2);
    const uint32_t nttl = 0;
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    const uint16_t nrdlen = 0;
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, OPTRecordWrongType) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    resp.push_back(0x00);
    const uint16_t ntype = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t npayload = endian::host_to_network<uint16_t>(1232);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&npayload), reinterpret_cast<const byte_t*>(&npayload) + 2);
    const uint32_t nttl = 0;
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    const uint16_t nrdlen = 0;
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, IncompleteResourceRecord) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    auto enc = encode_name("example.com");
    resp.insert(resp.end(), enc.begin(), enc.end());
    const uint16_t ntype = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, IncompleteOPTRecord) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    resp.push_back(0x00);
    const uint16_t ntype = endian::host_to_network<uint16_t>(41);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(DnsResolverCache, EffectiveTTLUsesMinRecordTTL) {
    const auto result = make_ttl_result({60, 300, 900});
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(300)), seconds(60));
}

TEST(DnsResolverCache, EffectiveTTLCappedByConfiguredCap) {
    const auto result = make_ttl_result({86400});
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(300)), seconds(300));
}

TEST(DnsResolverCache, EffectiveTTLZeroTTLDisablesCaching) {
    const auto result = make_ttl_result({0});
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(300)), seconds(0));
}

TEST(DnsResolverCache, EffectiveTTLNegativeUsesNegativeCacheTTL) {
    const auto result = make_ttl_result({60}, false);
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(300)), edns::negative_cache_ttl);
}

TEST(DnsResolverCache, EffectiveTTLNoAnswersUsesCap) {
    const dns_query_result result;
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(300)), seconds(0));
}

TEST(DnsResolverCache, EffectiveTTLNodataUsesSoaMinimum) {
    dns_query_result result;
    result.response_code = dns_response::non_error;
    result.authorities.emplace_back("example.com", dns_record::SOA, dns_class::internet, 3600,
                                    "ns.example.com hostmaster.example.com 1 2 3 4 5");
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(300)), seconds(5));
}

TEST(DnsResolverCache, EffectiveTTLNxdomainWithoutSoaUsesNegativeDefault) {
    dns_query_result result;
    result.response_code = dns_response::name_error;
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(300)), seconds(30));
}

TEST(DnsResolverCache, EffectiveTTLServfailIsNotCached) {
    dns_query_result result;
    result.response_code = dns_response::server_failure;
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(300)), seconds(0));
}


TEST(DnsResolverCache, EffectiveTTLCapZeroDisablesCaching) {
    const auto result = make_ttl_result({60});
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(0)), seconds(0));
}

TEST(DnsResolver, SetMaxUDPRetries) {
    dns_resolver client;
    client.set_max_udp_retries(0);
    client.set_max_udp_retries(3);
}

TEST(DnsResolver, SetRandomizeCase) {
    dns_resolver client;
    client.set_randomize_case(false);
    client.set_randomize_case(true);
}

TEST(DnsResolverReverse, IPv4Name) {
    EXPECT_EQ(dns_resolver::reverse_name("192.0.2.33"), "33.2.0.192.in-addr.arpa");
    EXPECT_THROW(dns_resolver::reverse_name("192.0.2"), dns_exception);
    EXPECT_THROW(dns_resolver::reverse_name("not-an-ip"), dns_exception);
}

TEST(DnsResolverReverse, IPv6Name) {
    EXPECT_EQ(dns_resolver::reverse_name("2001:db8::1"),
              "1.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.8.b.d.0.1.0.0.2.ip6.arpa");
    EXPECT_THROW(dns_resolver::reverse_name("2001:db8::gg"), dns_exception);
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

TEST(DnsConfig, UsesStandardDotPortByDefault) {
    dns_resolver::config cfg;
    EXPECT_EQ(cfg.port.value(), 53);
    EXPECT_EQ(cfg.dot_port.value(), 853);
    EXPECT_EQ(static_cast<uint16_t>(ports::dot), 853);
}

class DnsRecursiveTest : public ::testing::Test {
protected:
    void SetUp() override {
        port_ = pick_port();
        ASSERT_NE(port_, 0);
        deadline_ = steady_clock::now() + seconds(15);
    }

    void TearDown() override {
        stop_.store(true);
        for (auto& worker: workers_) {
            if (worker.joinable()) {
                worker.join();
            }
        }
    }

    void serve(const string& ip, function<byte_vector(const byte_vector&)> handler) {
        udp_socket socket;
        socket.open();
        socket.bind(*ip_address::parse(ip, ports{port_}));
        socket.set_nonblocking(true);
        workers_.emplace_back([this, sock = neforce::move(socket), handler = neforce::move(handler)]() mutable {
            byte_vector buffer(65535);
            while (!stop_.load() && steady_clock::now() < deadline_) {
                try {
                    const auto received =
                            sock.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
                    if (received.first <= 0) {
                        this_thread::sleep_for(milliseconds(2));
                        continue;
                    }
                    byte_vector query(buffer.begin(), buffer.begin() + received.first);
                    auto response = handler(query);
                    if (!response.empty()) {
                        sock.send_to(memory_view<const char>(reinterpret_cast<const char*>(response.data()),
                                                             response.size()),
                                     received.second);
                    }
                } catch (...) {
                    this_thread::sleep_for(milliseconds(2));
                }
            }
            sock.close();
        });
    }

    dns_resolver::config config() const {
        dns_resolver::config cfg{};
        cfg.iterative = true;
        cfg.root_servers = {"127.0.0.1"};
        cfg.port = ports{port_};
        cfg.timeout = milliseconds(600);
        cfg.use_hosts = false;
        return cfg;
    }

    uint16_t port_{0};
    atomic<bool> stop_{false};
    steady_clock::time_point deadline_{};
    vector<thread> workers_;
};

TEST_F(DnsRecursiveTest, FollowsReferralsWithGlue) {
    serve("127.0.0.1", [](const byte_vector& query) {
        if ((read_u16(query, 2) & 0x0100) != 0) {
            return make_servfail(query);
        }
        return make_referral(query, "test", "ns.test", "127.0.0.2");
    });
    serve("127.0.0.2", [](const byte_vector& query) {
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [](const byte_vector& query) {
        if (question_name(query) == "www.example.test" && question_type(query) == 1) {
            return make_answer(query, "www.example.test", "10.1.2.3");
        }
        return make_nxdomain(query);
    });

    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);

    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_EQ(result.answers[0].data, "10.1.2.3");
}

TEST_F(DnsRecursiveTest, FollowsCnameAndKeepsChain) {
    atomic<int> root_queries{0};
    serve("127.0.0.1", [&root_queries](const byte_vector& query) {
        ++root_queries;
        return make_referral(query, "test", "ns.test", "127.0.0.2");
    });
    serve("127.0.0.2", [](const byte_vector& query) {
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [](const byte_vector& query) {
        if (question_name(query) == "alias.example.test") {
            return make_cname(query, "alias.example.test", "www.example.test");
        }
        if (question_name(query) == "www.example.test") {
            return make_answer(query, "www.example.test", "10.9.8.7");
        }
        return make_nxdomain(query);
    });

    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("alias.example.test", dns_record::A);

    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 2U);
    EXPECT_EQ(result.answers[0].type, dns_record::CNAME);
    EXPECT_EQ(result.answers[0].data, "www.example.test");
    EXPECT_EQ(result.answers[1].type, dns_record::A);
    EXPECT_EQ(result.answers[1].data, "10.9.8.7");
    EXPECT_GE(root_queries.load(), 2);
}

TEST_F(DnsRecursiveTest, ResolvesNameserverWithoutGlue) {
    serve("127.0.0.1", [](const byte_vector& query) { return make_referral(query, "test", "ns.test", "127.0.0.2"); });
    serve("127.0.0.2", [](const byte_vector& query) {
        const string name = question_name(query);
        if (name == "www.example.test") {
            return make_referral(query, "example.test", "ns.other.test", "");
        }
        if (name == "ns.other.test") {
            return make_referral(query, "other.test", "ns.other.test", "127.0.0.4");
        }
        return make_nxdomain(query);
    });
    serve("127.0.0.4", [](const byte_vector& query) {
        if (question_name(query) == "ns.other.test" && question_type(query) == 1) {
            return make_answer(query, "ns.other.test", "127.0.0.3");
        }
        return make_nxdomain(query);
    });
    serve("127.0.0.3", [](const byte_vector& query) {
        if (question_name(query) == "www.example.test") {
            return make_answer(query, "www.example.test", "10.4.5.6");
        }
        return make_nxdomain(query);
    });

    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);

    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_EQ(result.answers[0].data, "10.4.5.6");
}

TEST_F(DnsRecursiveTest, PropagatesNxdomain) {
    serve("127.0.0.1", [](const byte_vector& query) { return make_referral(query, "test", "ns.test", "127.0.0.2"); });
    serve("127.0.0.2", [](const byte_vector& query) {
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [](const byte_vector& query) { return make_nxdomain(query); });

    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("missing.example.test", dns_record::A);

    EXPECT_FALSE(result.is_success());
    EXPECT_EQ(result.response_code, dns_response::name_error);
}

TEST_F(DnsRecursiveTest, UsesConfiguredRootServerOnly) {
    serve("127.0.0.1", [](const byte_vector& query) { return make_referral(query, "test", "ns.test", "127.0.0.2"); });
    serve("127.0.0.2", [](const byte_vector& query) {
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [](const byte_vector& query) { return make_answer(query, "www.example.test", "10.7.7.7"); });

    reactor ioc;
    auto cfg = config();
    cfg.server = "192.0.2.1";
    cfg.servers = {"192.0.2.2"};
    dns_resolver resolver(cfg, ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);

    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_EQ(result.answers[0].data, "10.7.7.7");
}

TEST_F(DnsRecursiveTest, QnameMinimizationQueriesSuffixes) {
    atomic<bool> root_ok{false};
    atomic<bool> tld_ok{false};
    atomic<bool> auth_ok{false};

    serve("127.0.0.1", [&root_ok](const byte_vector& query) {
        root_ok = question_name(query) == "test" && question_type(query) == 2;
        return make_referral(query, "test", "ns.test", "127.0.0.2");
    });
    serve("127.0.0.2", [&tld_ok](const byte_vector& query) {
        tld_ok = question_name(query) == "example.test" && question_type(query) == 2;
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [&auth_ok](const byte_vector& query) {
        auth_ok = question_name(query) == "www.example.test" && question_type(query) == 1;
        return make_answer(query, "www.example.test", "10.2.3.4");
    });

    reactor ioc;
    auto cfg = config();
    cfg.qname_minimization = true;
    dns_resolver resolver(cfg, ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);

    ASSERT_TRUE(result.is_success());
    ASSERT_FALSE(result.answers.empty());
    EXPECT_EQ(result.answers[0].data, "10.2.3.4");
    EXPECT_TRUE(root_ok.load());
    EXPECT_TRUE(tld_ok.load());
    EXPECT_TRUE(auth_ok.load());
}

TEST_F(DnsRecursiveTest, AsyncIterativeResolution) {
    serve("127.0.0.1", [](const byte_vector& query) { return make_referral(query, "test", "ns.test", "127.0.0.2"); });
    serve("127.0.0.2", [](const byte_vector& query) {
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [](const byte_vector& query) { return make_answer(query, "async.example.test", "10.8.8.8"); });

    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto outcome =
            test::run(ioc, resolver.async_query("async.example.test", dns_record::A, dns_class::internet), seconds(5));
    ASSERT_TRUE(outcome);
    ASSERT_FALSE(outcome->answers.empty());
    EXPECT_EQ(outcome->answers[0].data, "10.8.8.8");
}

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
