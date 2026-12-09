#include <NeForce/network/dns/dns_resolver.hpp>
#include <gtest/gtest.h>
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

    void append_aaaa_record(byte_vector& v, const string& name, const uint32_t ttl, const string& ip) {
        auto enc = encode_name(name);
        v.insert(v.end(), enc.begin(), enc.end());
        const uint16_t ntype = endian::host_to_network<uint16_t>(28);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
        const uint16_t nclass = endian::host_to_network<uint16_t>(1);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
        const uint32_t nttl = endian::host_to_network(ttl);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
        const uint16_t nrdlen = endian::host_to_network<uint16_t>(16);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
        const auto parsed = ip_address::parse(ip);
        const auto* address_bytes = reinterpret_cast<const byte_t*>(&parsed->address().get<::sockaddr_in6>().sin6_addr);
        v.insert(v.end(), address_bytes, address_bytes + 16);
    }

    void append_domain_name_record(byte_vector& v, const string& name, const uint16_t rtype, const uint32_t ttl,
                                   const string& target) {
        auto enc = encode_name(name);
        v.insert(v.end(), enc.begin(), enc.end());
        const uint16_t ntype = endian::host_to_network(rtype);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
        const uint16_t nclass = endian::host_to_network<uint16_t>(1);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
        const uint32_t nttl = endian::host_to_network(ttl);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
        auto tenc = encode_name(target);
        const uint16_t nrdlen = endian::host_to_network<uint16_t>(tenc.size());
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
        v.insert(v.end(), tenc.begin(), tenc.end());
    }

    void append_cname_record(byte_vector& v, const string& name, const uint32_t ttl, const string& cname) {
        append_domain_name_record(v, name, 5, ttl, cname);
    }

    void append_mx_record(byte_vector& v, const string& name, const uint32_t ttl, const uint16_t pref,
                          const string& exchange) {
        auto enc = encode_name(name);
        v.insert(v.end(), enc.begin(), enc.end());
        const uint16_t ntype = endian::host_to_network<uint16_t>(15);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
        const uint16_t nclass = endian::host_to_network<uint16_t>(1);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
        const uint32_t nttl = endian::host_to_network(ttl);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
        auto eenc = encode_name(exchange);
        const uint16_t nrdlen = endian::host_to_network<uint16_t>(2 + eenc.size());
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
        const uint16_t npref = endian::host_to_network(pref);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&npref), reinterpret_cast<const byte_t*>(&npref) + 2);
        v.insert(v.end(), eenc.begin(), eenc.end());
    }

    void append_txt_record(byte_vector& v, const string& name, const uint32_t ttl, const string& txt) {
        auto enc = encode_name(name);
        v.insert(v.end(), enc.begin(), enc.end());
        const uint16_t ntype = endian::host_to_network<uint16_t>(16);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
        const uint16_t nclass = endian::host_to_network<uint16_t>(1);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
        const uint32_t nttl = endian::host_to_network(ttl);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
        const uint16_t nrdlen = endian::host_to_network<uint16_t>(1 + txt.size());
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
        v.push_back(static_cast<byte_t>(txt.size()));
        v.insert(v.end(), txt.begin(), txt.end());
    }

    void append_srv_record(byte_vector& v, const string& name, const uint32_t ttl, const uint16_t priority,
                           const uint16_t weight, const uint16_t port, const string& target) {
        auto enc = encode_name(name);
        v.insert(v.end(), enc.begin(), enc.end());
        const uint16_t ntype = endian::host_to_network<uint16_t>(33);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
        const uint16_t nclass = endian::host_to_network<uint16_t>(1);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
        const uint32_t nttl = endian::host_to_network(ttl);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
        auto tenc = encode_name(target);
        const uint16_t nrdlen = endian::host_to_network<uint16_t>(6 + tenc.size());
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
        const uint16_t nprio = endian::host_to_network(priority);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nprio), reinterpret_cast<const byte_t*>(&nprio) + 2);
        const uint16_t nweight = endian::host_to_network(weight);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nweight), reinterpret_cast<const byte_t*>(&nweight) + 2);
        const uint16_t nport = endian::host_to_network(port);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nport), reinterpret_cast<const byte_t*>(&nport) + 2);
        v.insert(v.end(), tenc.begin(), tenc.end());
    }

    void append_soa_record(byte_vector& v, const string& name, const uint32_t ttl, const string& mname,
                           const string& rname, const uint32_t serial, const uint32_t refresh, const uint32_t retry,
                           const uint32_t expire, const uint32_t minimum) {
        auto enc = encode_name(name);
        v.insert(v.end(), enc.begin(), enc.end());
        const uint16_t ntype = endian::host_to_network<uint16_t>(6);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
        const uint16_t nclass = endian::host_to_network<uint16_t>(1);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
        const uint32_t nttl = endian::host_to_network(ttl);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
        auto menc = encode_name(mname);
        auto renc = encode_name(rname);
        const uint16_t nrdlen = endian::host_to_network<uint16_t>(menc.size() + renc.size() + 20);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
        v.insert(v.end(), menc.begin(), menc.end());
        v.insert(v.end(), renc.begin(), renc.end());
        for (const auto val: {serial, refresh, retry, expire, minimum}) {
            const uint32_t nv = endian::host_to_network(val);
            v.insert(v.end(), reinterpret_cast<const byte_t*>(&nv), reinterpret_cast<const byte_t*>(&nv) + 4);
        }
    }

    void append_opt_record(byte_vector& v, const uint16_t udp_payload, const uint8_t ext_rcode, const uint8_t edns_ver,
                           const bool dnssec_ok) {
        v.push_back(0x00);
        const uint16_t ntype = endian::host_to_network<uint16_t>(41);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
        const uint16_t npayload = endian::host_to_network(udp_payload);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&npayload), reinterpret_cast<const byte_t*>(&npayload) + 2);
        uint32_t ttl = (static_cast<uint32_t>(ext_rcode) << 24) | (static_cast<uint32_t>(edns_ver) << 16) |
                       (dnssec_ok ? 0x8000 : 0);
        ttl = endian::host_to_network(ttl);
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&ttl), reinterpret_cast<const byte_t*>(&ttl) + 4);
        const uint16_t nrdlen = 0;
        v.insert(v.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    }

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

    void write_u16(byte_vector& out, const uint16_t value) {
        byte_t buffer[2];
        endian::write_be16(buffer, value);
        out.push_back(buffer[0]);
        out.push_back(buffer[1]);
    }

    void write_u32(byte_vector& out, const uint32_t value) {
        byte_t buffer[4];
        endian::write_be32(buffer, value);
        out.push_back(buffer[0]);
        out.push_back(buffer[1]);
        out.push_back(buffer[2]);
        out.push_back(buffer[3]);
    }

    byte_vector make_header_2(const uint16_t id, const uint16_t flags, const uint16_t qdcount = 0,
                              const uint16_t ancount = 0, const uint16_t nscount = 0, const uint16_t arcount = 0) {
        byte_vector header;
        write_u16(header, id);
        write_u16(header, flags);
        write_u16(header, qdcount);
        write_u16(header, ancount);
        write_u16(header, nscount);
        write_u16(header, arcount);
        return header;
    }

    byte_vector encode_name_2(const string& name) {
        byte_vector out;
        if (name.empty() || name == ".") {
            out.push_back(0);
            return out;
        }
        size_t start = 0;
        while (start < name.size()) {
            const size_t dot = name.find('.', start);
            const size_t end = dot == string::npos ? name.size() : dot;
            out.push_back(static_cast<byte_t>(end - start));
            out.insert(out.end(), name.begin() + static_cast<ptrdiff_t>(start),
                       name.begin() + static_cast<ptrdiff_t>(end));
            if (dot == string::npos) {
                break;
            }
            start = dot + 1;
        }
        out.push_back(0);
        return out;
    }

    void append_name_2(byte_vector& out, const string& name) {
        const auto encoded = encode_name_2(name);
        out.insert(out.end(), encoded.begin(), encoded.end());
    }

    void append_question_2(byte_vector& out, const string& name, const uint16_t type, const uint16_t qclass = 1) {
        append_name_2(out, name);
        write_u16(out, type);
        write_u16(out, qclass);
    }

    void append_record(byte_vector& out, const string& name, const uint16_t type, const uint32_t ttl,
                       const byte_vector& rdata, const uint16_t qclass = 1) {
        append_name_2(out, name);
        write_u16(out, type);
        write_u16(out, qclass);
        write_u32(out, ttl);
        write_u16(out, static_cast<uint16_t>(rdata.size()));
        out.insert(out.end(), rdata.begin(), rdata.end());
    }

    void append_char_string(byte_vector& out, const string& text) {
        out.push_back(static_cast<byte_t>(text.size()));
        out.insert(out.end(), text.begin(), text.end());
    }

    void append_raw(byte_vector& out, const string& text) { out.insert(out.end(), text.begin(), text.end()); }
} // namespace


TEST(DnsMessageBuilding, QueryHeaderFormat) {
    auto q = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, false);

    ASSERT_GE(q.size(), sizeof(dns_header) + 13 + 4);

    const uint16_t id = endian::read_be16(q.data());
    EXPECT_GE(id, 1);
    EXPECT_LE(id, 65535);

    const uint16_t flags = endian::read_be16(q.data() + 2);
    EXPECT_EQ(flags & 0x8000, 0);
    EXPECT_NE(flags & 0x0100, 0);

    const uint16_t qdcount = endian::read_be16(q.data() + 4);
    EXPECT_EQ(qdcount, 1);

    const uint16_t ancount = endian::read_be16(q.data() + 6);
    const uint16_t nscount = endian::read_be16(q.data() + 8);
    EXPECT_EQ(ancount, 0);
    EXPECT_EQ(nscount, 0);
}

TEST(DnsMessageBuilding, DomainNameEncoding) {
    auto q = dns_resolver::build_query("www.example.com", dns_record::A, dns_class::internet, true, false);

    size_t offset = sizeof(dns_header);
    EXPECT_EQ(q[offset], 3);
    EXPECT_EQ(string(reinterpret_cast<const char*>(&q[offset + 1]), 3), "www");
    offset += 4;
    EXPECT_EQ(q[offset], 7);
    EXPECT_EQ(string(reinterpret_cast<const char*>(&q[offset + 1]), 7), "example");
    offset += 8;
    EXPECT_EQ(q[offset], 3);
    EXPECT_EQ(string(reinterpret_cast<const char*>(&q[offset + 1]), 3), "com");
    offset += 4;
    EXPECT_EQ(q[offset], 0x00);
}

TEST(DnsMessageBuilding, TrailingDotIsStripped) {
    auto q1 = dns_resolver::build_query("example.com.", dns_record::A, dns_class::internet, true, false);
    auto q2 = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, false);
    EXPECT_EQ(q1.size(), q2.size());
    EXPECT_TRUE(equal(q1.begin() + 2, q1.end(), q2.begin() + 2));
}

TEST(DnsMessageBuilding, QueryWithEDNS0) {
    auto q = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, false, 1232);

    const uint16_t arcount = endian::read_be16(q.data() + 10);
    EXPECT_EQ(arcount, 1);

    bool found_opt = false;
    for (size_t i = q.size() - 11; i < q.size() - 1; ++i) {
        const uint16_t val = endian::read_be16(&q[i]);
        if (val == 41) {
            found_opt = true;
            break;
        }
    }
    EXPECT_TRUE(found_opt);
}

TEST(DnsMessageBuilding, QueryWithoutRD) {
    auto q = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, false, false);
    const uint16_t flags = endian::read_be16(q.data() + 2);
    EXPECT_EQ(flags & 0x0100, 0);
    EXPECT_EQ(flags & 0x8000, 0);
}

TEST(DnsMessageBuilding, QueryWithDNSsecOK) {
    auto q = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, true, 1232);

    const uint16_t arcount = endian::read_be16(q.data() + 10);
    ASSERT_EQ(arcount, 1);

    const size_t ttl_offset = q.size() - 6;
    const uint32_t opt_ttl = endian::read_be32(&q[ttl_offset]);
    EXPECT_NE(opt_ttl & 0x8000, 0);
}

TEST(DnsMessageBuilding, DifferentRecordTypes) {
    auto q_a = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, false, false);
    auto q_aaaa = dns_resolver::build_query("example.com", dns_record::AAAA, dns_class::internet, false, false);
    auto q_mx = dns_resolver::build_query("example.com", dns_record::MX, dns_class::internet, false, false);
    auto q_srv = dns_resolver::build_query("example.com", dns_record::SRV, dns_class::internet, false, false);
    auto q_soa = dns_resolver::build_query("example.com", dns_record::SOA, dns_class::internet, false, false);
    auto q_txt = dns_resolver::build_query("example.com", dns_record::TXT, dns_class::internet, false, false);

    EXPECT_NE(q_a, q_aaaa);
    EXPECT_NE(q_a, q_mx);
    EXPECT_NE(q_a, q_srv);
    EXPECT_NE(q_a, q_soa);
    EXPECT_NE(q_a, q_txt);
}

TEST(DnsMessageBuilding, DifferentClasses) {
    auto q_in = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, false, false);
    auto q_ch = dns_resolver::build_query("example.com", dns_record::A, dns_class::chaos, false, false);
    auto q_hs = dns_resolver::build_query("example.com", dns_record::A, dns_class::hesiod, false, false);
    auto q_any = dns_resolver::build_query("example.com", dns_record::A, dns_class::any, false, false);

    EXPECT_NE(q_in, q_ch);
    EXPECT_NE(q_in, q_hs);
    EXPECT_NE(q_in, q_any);
}

TEST(DnsResponseParsing, BasicAResponse) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_a_record(resp, "example.com", 300, "93.184.216.34");

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_TRUE(result.is_success());
    EXPECT_EQ(result.response_code, dns_response::non_error);
    EXPECT_TRUE(result.recursive_available);
    ASSERT_EQ(result.answers.size(), 1);
    EXPECT_EQ(result.answers[0].type, dns_record::A);
    EXPECT_EQ(result.answers[0].name, "example.com");
    EXPECT_EQ(result.answers[0].data, "93.184.216.34");
    EXPECT_EQ(result.answers[0].ttl, seconds{300});
}

TEST(DnsResponseParsing, AAAAAResponse) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "ipv6.example.com", 28);
    append_aaaa_record(resp, "ipv6.example.com", 600, "2001:db8::1");

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1);
    EXPECT_EQ(result.answers[0].type, dns_record::AAAA);
    EXPECT_EQ(result.answers[0].name, "ipv6.example.com");
    EXPECT_EQ(result.answers[0].data, "2001:db8::1");
    EXPECT_EQ(result.answers[0].ttl, seconds{600});
}

TEST(DnsResponseParsing, CNAMEResponse) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "alias.example.com", 5);
    append_cname_record(resp, "alias.example.com", 300, "target.example.com");

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1);
    EXPECT_EQ(result.answers[0].type, dns_record::CNAME);
    EXPECT_EQ(result.answers[0].data, "target.example.com");
}

TEST(DnsResponseParsing, MXResponse) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 2, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 15);
    append_mx_record(resp, "example.com", 300, 10, "mail.example.com");
    append_mx_record(resp, "example.com", 300, 20, "mail2.example.com");

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 2);
    EXPECT_EQ(result.answers[0].type, dns_record::MX);
    EXPECT_EQ(result.answers[0].data, "10 mail.example.com");
    EXPECT_EQ(result.answers[1].data, "20 mail2.example.com");
}

TEST(DnsResponseParsing, TXTResponse) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 16);
    append_txt_record(resp, "example.com", 300, "v=spf1 -all");

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1);
    EXPECT_EQ(result.answers[0].type, dns_record::TXT);
    EXPECT_EQ(result.answers[0].data, "v=spf1 -all");
}

TEST(DnsResponseParsing, SRVResponse) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 2, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "_sip._tcp.example.com", 33);
    append_srv_record(resp, "_sip._tcp.example.com", 300, 10, 60, 5060, "sip1.example.com");
    append_srv_record(resp, "_sip._tcp.example.com", 300, 20, 40, 5060, "sip2.example.com");

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 2);
    EXPECT_EQ(result.answers[0].type, dns_record::SRV);
    EXPECT_EQ(result.answers[0].data, "10 60 5060 sip1.example.com");
    EXPECT_EQ(result.answers[1].data, "20 40 5060 sip2.example.com");
}

TEST(DnsResponseParsing, SOAResponse) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 6);
    append_soa_record(resp, "example.com", 3600, "ns1.example.com", "admin.example.com", 2024010101, 7200, 3600,
                      1209600, 86400);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1);
    EXPECT_EQ(result.answers[0].type, dns_record::SOA);
    EXPECT_TRUE(result.answers[0].data.starts_with("ns1.example.com"));
}

TEST(DnsResponseParsing, PTRResponse) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "1.0.0.127.in-addr.arpa", 12);
    append_cname_record(resp, "1.0.0.127.in-addr.arpa", 300, "localhost");

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 1);
    EXPECT_EQ(result.answers[0].type, dns_record::CNAME);
}

TEST(DnsResponseParsing, NSResponse) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 2);
    append_cname_record(resp, "example.com", 86400, "ns1.example.com");

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 1);
}

TEST(DnsHeaderFlags, QRBitMustBeSet) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x0100, 1, 0, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(DnsHeaderFlags, ResponseIDValidation) {
    byte_vector resp;
    auto hdr = make_header(9999, 0x8180, 1, 0, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(DnsHeaderFlags, ResponseIDZeroSkipsValidation) {
    byte_vector resp;
    auto hdr = make_header(5678, 0x8180, 1, 0, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    EXPECT_NO_THROW({ dns_resolver::parse_response(resp, 0); });
}

TEST(DnsHeaderFlags, AABitExtraction) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8580, 1, 0, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_TRUE(result.authoritative);
}

TEST(DnsHeaderFlags, TCBitDetection) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8380, 1, 0, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_TRUE(result.truncated);
}

TEST(DnsHeaderFlags, RABitExtraction) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8100, 1, 0, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_FALSE(result.recursive_available);
}

TEST(DnsHeaderFlags, RCODENoError) {
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 0);
    byte_vector resp(hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.response_code, dns_response::non_error);
    EXPECT_TRUE(result.is_success());
}

TEST(DnsHeaderFlags, RCODEFormatError) {
    auto hdr = make_header(1234, 0x8181, 1, 0, 0, 0);
    byte_vector resp(hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.response_code, dns_response::format_error);
    EXPECT_FALSE(result.is_success());
}

TEST(DnsHeaderFlags, RCODEServerFailure) {
    auto hdr = make_header(1234, 0x8182, 1, 0, 0, 0);
    byte_vector resp(hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.response_code, dns_response::server_failure);
}

TEST(DnsHeaderFlags, RCODENXDomain) {
    auto hdr = make_header(1234, 0x8183, 1, 0, 0, 0);
    byte_vector resp(hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.response_code, dns_response::name_error);
}

TEST(DnsHeaderFlags, RCODENotImplemented) {
    auto hdr = make_header(1234, 0x8184, 1, 0, 0, 0);
    byte_vector resp(hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.response_code, dns_response::not_implemented);
}

TEST(DnsHeaderFlags, RCODERefused) {
    auto hdr = make_header(1234, 0x8185, 1, 0, 0, 0);
    byte_vector resp(hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.response_code, dns_response::refused);
}

TEST(Edns0, OPTRecordParsing) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_opt_record(resp, 1232, 0, 0, false);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.udp_payload_size, 1232);
    EXPECT_EQ(result.extended_rcode, 0);
    EXPECT_EQ(result.edns_version, 0);
    EXPECT_FALSE(result.dnssec_ok);
}

TEST(Edns0, ExtendedRCODE) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8181, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_opt_record(resp, 1232, 1, 0, false);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.response_code, dns_response::format_error);
    EXPECT_EQ(result.extended_rcode, 1);
    EXPECT_EQ(result.full_rcode(), 17);
}

TEST(Edns0, UDPPayloadSize) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_opt_record(resp, 4096, 0, 0, false);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.udp_payload_size, 4096);
}

TEST(Edns0, EDNSVersion) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_opt_record(resp, 512, 0, 1, false);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.edns_version, 1);
}

TEST(Edns0, DNSsecOK) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_opt_record(resp, 1232, 0, 0, true);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_TRUE(result.dnssec_ok);
}

TEST(Edns0, NoOPTRecordDefault) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.udp_payload_size, 512);
    EXPECT_EQ(result.extended_rcode, 0);
    EXPECT_EQ(result.edns_version, 0);
    EXPECT_FALSE(result.dnssec_ok);
}

TEST(Edns0, MultipleAdditionalWithOPT) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 2);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_a_record(resp, "example.com", 300, "1.2.3.4");
    append_a_record(resp, "extra.example.com", 300, "5.6.7.8");
    append_opt_record(resp, 4096, 0, 0, false);

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 1);
    EXPECT_EQ(result.answers[0].data, "1.2.3.4");
    EXPECT_EQ(result.additional.size(), 1);
    EXPECT_EQ(result.additional[0].data, "5.6.7.8");
    EXPECT_EQ(result.udp_payload_size, 4096);
}


TEST(ErrorHandling, ResponseTooShort) {
    byte_vector resp(5, 0);
    EXPECT_THROW({ dns_resolver::parse_response(resp, 0); }, dns_exception);
}

TEST(ErrorHandling, IncompleteHeader) {
    byte_vector resp(11, 0);
    EXPECT_THROW({ dns_resolver::parse_response(resp, 0); }, dns_exception);
}

TEST(ErrorHandling, QuestionSectionExceedsBuffer) {
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 0);
    byte_vector resp(hdr.begin(), hdr.end());
    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ErrorHandling, UnknownRecordType) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    auto enc = encode_name("example.com");
    resp.insert(resp.end(), enc.begin(), enc.end());
    const uint16_t ntype = endian::host_to_network<uint16_t>(100);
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

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 1);
    EXPECT_FALSE(result.answers[0].data.empty());
}

TEST(SectionParsing, AuthoritySection) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 1, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_a_record(resp, "example.com", 300, "93.184.216.34");
    append_cname_record(resp, "example.com", 86400, "ns1.example.com");

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.answers.size(), 1);
    EXPECT_EQ(result.authorities.size(), 1);
}

TEST(SectionParsing, MultipleAnswers) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 3, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_a_record(resp, "example.com", 300, "1.1.1.1");
    append_a_record(resp, "example.com", 300, "2.2.2.2");
    append_a_record(resp, "example.com", 300, "3.3.3.3");

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 3);
    EXPECT_EQ(result.answers[0].data, "1.1.1.1");
    EXPECT_EQ(result.answers[1].data, "2.2.2.2");
    EXPECT_EQ(result.answers[2].data, "3.3.3.3");
}

TEST(SectionParsing, EmptyResponseNoError) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8183, 1, 0, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "nonexistent.example.com", 1);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.response_code, dns_response::name_error);
    EXPECT_TRUE(result.answers.empty());
    EXPECT_FALSE(result.is_success());
}

TEST(FullRcode, BaseRcodeOnly) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8183, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_opt_record(resp, 1232, 0, 0, false);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.full_rcode(), 3);
}

TEST(FullRcode, ExtendedRcodeBADVERS) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_opt_record(resp, 1232, 1, 0, false);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.full_rcode(), 16);
}

TEST(ClassField, InternetClass) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1, 1);
    append_a_record(resp, "example.com", 300, "1.2.3.4");

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 1);
    EXPECT_EQ(static_cast<uint16_t>(result.answers[0].class_type), 1);
}

TEST(ClassField, ANYClass) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1, 255);
    append_a_record(resp, "example.com", 300, "1.2.3.4");

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 1);
    EXPECT_EQ(static_cast<uint16_t>(result.answers[0].class_type), 1);
}

TEST(DnsQueryResult, DefaultConstruction) {
    dns_query_result r;
    EXPECT_EQ(r.response_code, dns_response::non_error);
    EXPECT_TRUE(r.is_success());
    EXPECT_FALSE(r.authoritative);
    EXPECT_FALSE(r.truncated);
    EXPECT_FALSE(r.recursive_available);
    EXPECT_TRUE(r.answers.empty());
    EXPECT_TRUE(r.authorities.empty());
    EXPECT_TRUE(r.additional.empty());
}

TEST(DnsQueryResult, NonSuccessCheck) {
    dns_query_result r;
    r.response_code = dns_response::server_failure;
    EXPECT_FALSE(r.is_success());
}

TEST(DnsRecord, DefaultConstruction) {
    dns_record r;
    EXPECT_EQ(r.type, dns_record::A);
    EXPECT_TRUE(r.name.empty());
    EXPECT_TRUE(r.data.empty());
}

TEST(DnsRecord, ValueConstruction) {
    dns_record r("example.com", dns_record::AAAA, dns_class::internet, 600, "2001:db8::1");
    EXPECT_EQ(r.name, "example.com");
    EXPECT_EQ(r.type, dns_record::AAAA);
    EXPECT_EQ(r.class_type, dns_class::internet);
    EXPECT_EQ(r.ttl, seconds{600});
    EXPECT_EQ(r.data, "2001:db8::1");
}

TEST(EnumValues, DnsRecordTypes) {
    EXPECT_EQ(static_cast<uint16_t>(dns_record::A), 1);
    EXPECT_EQ(static_cast<uint16_t>(dns_record::NS), 2);
    EXPECT_EQ(static_cast<uint16_t>(dns_record::CNAME), 5);
    EXPECT_EQ(static_cast<uint16_t>(dns_record::SOA), 6);
    EXPECT_EQ(static_cast<uint16_t>(dns_record::PTR), 12);
    EXPECT_EQ(static_cast<uint16_t>(dns_record::MX), 15);
    EXPECT_EQ(static_cast<uint16_t>(dns_record::TXT), 16);
    EXPECT_EQ(static_cast<uint16_t>(dns_record::AAAA), 28);
    EXPECT_EQ(static_cast<uint16_t>(dns_record::SRV), 33);
}

TEST(EnumValues, DnsClass) {
    EXPECT_EQ(static_cast<uint16_t>(dns_class::internet), 1);
    EXPECT_EQ(static_cast<uint16_t>(dns_class::chaos), 3);
    EXPECT_EQ(static_cast<uint16_t>(dns_class::hesiod), 4);
    EXPECT_EQ(static_cast<uint16_t>(dns_class::any), 255);
}

TEST(EnumValues, DnsResponseCodes) {
    EXPECT_EQ(static_cast<uint8_t>(dns_response::non_error), 0);
    EXPECT_EQ(static_cast<uint8_t>(dns_response::format_error), 1);
    EXPECT_EQ(static_cast<uint8_t>(dns_response::server_failure), 2);
    EXPECT_EQ(static_cast<uint8_t>(dns_response::name_error), 3);
    EXPECT_EQ(static_cast<uint8_t>(dns_response::not_implemented), 4);
    EXPECT_EQ(static_cast<uint8_t>(dns_response::refused), 5);
}

TEST(EnumValues, DnsOpcode) {
    EXPECT_EQ(static_cast<uint8_t>(dns_opcode::query), 0);
    EXPECT_EQ(static_cast<uint8_t>(dns_opcode::iquery), 1);
    EXPECT_EQ(static_cast<uint8_t>(dns_opcode::status), 2);
    EXPECT_EQ(static_cast<uint8_t>(dns_opcode::notify), 4);
    EXPECT_EQ(static_cast<uint8_t>(dns_opcode::update), 5);
}

TEST(DnsSrvRecord, DefaultConstruction) {
    dns_srv_record srv;
    EXPECT_EQ(srv.priority, 0);
    EXPECT_EQ(srv.weight, 0);
    EXPECT_EQ(srv.port, 0);
    EXPECT_TRUE(srv.target.empty());
}

TEST(DnsSrvRecord, ValueConstruction) {
    dns_srv_record srv(10, 60, 5060, "sip.example.com");
    EXPECT_EQ(srv.priority, 10);
    EXPECT_EQ(srv.weight, 60);
    EXPECT_EQ(srv.port, 5060);
    EXPECT_EQ(srv.target, "sip.example.com");
}

TEST(DnsSoaRecord, DefaultConstruction) {
    dns_soa_record soa;
    EXPECT_EQ(soa.serial, 0);
    EXPECT_EQ(soa.refresh, seconds{0});
    EXPECT_EQ(soa.retry, seconds{0});
    EXPECT_EQ(soa.expire, seconds{0});
    EXPECT_EQ(soa.minimum, seconds{0});
    EXPECT_TRUE(soa.mname.empty());
    EXPECT_TRUE(soa.rname.empty());
}

TEST(EdnsConstants, StandardValues) {
    EXPECT_EQ(edns::opt_type, 41);
    EXPECT_EQ(edns::default_udp_payload, 1232);
    EXPECT_EQ(edns::max_udp_payload, 4096);
    EXPECT_EQ(edns::version, 0);
    EXPECT_EQ(edns::do_bit, 0x8000);
    EXPECT_EQ(edns::negative_cache_ttl, seconds(30));
    EXPECT_EQ(edns::max_udp_retries, 2);
}

TEST(DnsException, TimeoutCreation) {
    auto e = dns_exception::timeout();
    EXPECT_NE(string(e.what()).find("timeout"), string::npos);
}

TEST(DnsException, NetworkErrorCreation) {
    auto e = dns_exception::network_error("connection refused");
    EXPECT_NE(string(e.what()).find("Network error"), string::npos);
    EXPECT_NE(string(e.what()).find("connection refused"), string::npos);
}

TEST(DnsException, ParseErrorCreation) {
    auto e = dns_exception::parse_error("invalid format");
    EXPECT_NE(string(e.what()).find("Parse error"), string::npos);
    EXPECT_NE(string(e.what()).find("invalid format"), string::npos);
}


TEST(DnsMessageBuilding, CustomEDNSPayloadSize) {
    auto q512 = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, false, 512);
    auto q1232 = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, false, 1232);
    auto q4096 = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, false, 4096);

    for (const auto& q: {q512, q1232, q4096}) {
        const uint16_t arcount = endian::read_be16(q.data() + 10);
        EXPECT_EQ(arcount, 1);
    }

    EXPECT_NE(q512, q1232);
    EXPECT_NE(q1232, q4096);
}

TEST(DnsMessageBuilding, DNSSECFlagInQuery) {
    auto q_with = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, true, 1232);
    auto q_without =
            dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, false, 1232);
    EXPECT_NE(q_with, q_without);
}

TEST(DnsMessageBuilding, EDNSDisabledARCountZero) {
    auto q = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, false);
    const uint16_t arcount = endian::read_be16(q.data() + 10);
    EXPECT_EQ(arcount, 0);
}

TEST(DnsMessageBuilding, QueryForAllRecordTypes) {
    const vector<pair<dns_record::raw, string>> types = {
            {dns_record::A, "A"},     {dns_record::NS, "NS"},     {dns_record::CNAME, "CNAME"},
            {dns_record::SOA, "SOA"}, {dns_record::PTR, "PTR"},   {dns_record::MX, "MX"},
            {dns_record::TXT, "TXT"}, {dns_record::AAAA, "AAAA"}, {dns_record::SRV, "SRV"},
    };

    for (const auto& [type, name]: types) {
        auto q = dns_resolver::build_query("test.example.com", type, dns_class::internet, true, false);
        ASSERT_GE(q.size(), sizeof(dns_header) + 18 + 4) << "Failed for type: " << name.data();
    }
}

TEST(DnsMessageBuilding, QueryIDIsRandom) {
    auto q1 = dns_resolver::build_query("example.com");
    auto q2 = dns_resolver::build_query("example.com");
    auto q3 = dns_resolver::build_query("example.com");
    const uint16_t id1 = endian::read_be16(q1.data());
    const uint16_t id2 = endian::read_be16(q2.data());
    const uint16_t id3 = endian::read_be16(q3.data());
    EXPECT_TRUE(id1 != id2 || id2 != id3 || id1 != id3);
}


TEST(AdvancedParsing, MixedAAndCNAMEResponse) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 2, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "www.example.com", 1);
    append_cname_record(resp, "www.example.com", 300, "server.example.com");
    append_a_record(resp, "server.example.com", 300, "1.2.3.4");

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 2);
    EXPECT_EQ(result.answers[0].type, dns_record::CNAME);
    EXPECT_EQ(result.answers[0].data, "server.example.com");
    EXPECT_EQ(result.answers[1].type, dns_record::A);
    EXPECT_EQ(result.answers[1].data, "1.2.3.4");
}

TEST(AdvancedParsing, MultiLabelDomain) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "deep.sub.domain.example.com", 1);
    append_a_record(resp, "deep.sub.domain.example.com", 300, "10.0.0.1");

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 1);
    EXPECT_EQ(result.answers[0].name, "deep.sub.domain.example.com");
    EXPECT_EQ(result.answers[0].data, "10.0.0.1");
}

TEST(AdvancedParsing, MXWithHighestPreference) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 2, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 15);
    append_mx_record(resp, "example.com", 300, 65535, "backup.example.com");
    append_mx_record(resp, "example.com", 300, 0, "primary.example.com");

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 2);
    EXPECT_EQ(result.answers[0].data, "65535 backup.example.com");
    EXPECT_EQ(result.answers[1].data, "0 primary.example.com");
}

TEST(AdvancedParsing, TXTMultiString) {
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
    const uint16_t nrdlen = endian::host_to_network<uint16_t>(8);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    resp.push_back(3);
    resp.push_back('a');
    resp.push_back('=');
    resp.push_back('b');
    resp.push_back(3);
    resp.push_back('c');
    resp.push_back('=');
    resp.push_back('d');

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 1);
    EXPECT_EQ(result.answers[0].type, dns_record::TXT);
    EXPECT_EQ(result.answers[0].data, "a=bc=d");
}

TEST(AdvancedParsing, ResponseWithAllSections) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 1, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_a_record(resp, "example.com", 300, "93.184.216.34");
    append_cname_record(resp, "example.com", 86400, "ns1.iana-servers.net");
    append_a_record(resp, "ns1.iana-servers.net", 86400, "192.0.2.1");

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.answers.size(), 1);
    EXPECT_EQ(result.authorities.size(), 1);
    EXPECT_EQ(result.additional.size(), 1);
    EXPECT_EQ(result.answers[0].data, "93.184.216.34");
}

TEST(AdvancedParsing, ResponseWithCompressedAuthorities) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 1, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_a_record(resp, "example.com", 300, "1.2.3.4");

    resp.push_back(0xC0);
    resp.push_back(12);
    const uint16_t ntype = endian::host_to_network<uint16_t>(2);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t nclass = endian::host_to_network<uint16_t>(1);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nclass), reinterpret_cast<const byte_t*>(&nclass) + 2);
    const uint32_t nttl = endian::host_to_network<uint32_t>(86400);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    auto ns_enc = encode_name("ns1.example.com");
    const uint16_t nrdlen = endian::host_to_network<uint16_t>(ns_enc.size());
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    resp.insert(resp.end(), ns_enc.begin(), ns_enc.end());

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.authorities.size(), 1);
    EXPECT_EQ(result.authorities[0].name, "example.com");
}

TEST(AdvancedParsing, OPTWithRDATA) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    resp.push_back(0x00);
    const uint16_t ntype = endian::host_to_network<uint16_t>(41);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ntype), reinterpret_cast<const byte_t*>(&ntype) + 2);
    const uint16_t npayload = endian::host_to_network<uint16_t>(1232);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&npayload), reinterpret_cast<const byte_t*>(&npayload) + 2);
    const uint32_t nttl = endian::host_to_network<uint32_t>(0x8000);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nttl), reinterpret_cast<const byte_t*>(&nttl) + 4);
    const uint16_t nrdlen = endian::host_to_network<uint16_t>(4);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&nrdlen), reinterpret_cast<const byte_t*>(&nrdlen) + 2);
    resp.push_back(0x00);
    resp.push_back(0x0C);
    resp.push_back(0x00);
    resp.push_back(0x00);

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_EQ(result.udp_payload_size, 1232);
    EXPECT_TRUE(result.dnssec_ok);
}

TEST(DnsQueryResult, DefaultUDPPayloadSize) {
    dns_query_result r;
    EXPECT_EQ(r.udp_payload_size, 512);
}

TEST(DnsQueryResult, FullRcodeWithOnlyBaseRcode) {
    dns_query_result r;
    r.response_code = dns_response::refused;
    r.extended_rcode = 0;
    EXPECT_EQ(r.full_rcode(), 5);
}

TEST(DnsQueryResult, FullRcodeWithExtendedBits) {
    dns_query_result r;
    r.response_code = dns_response::non_error;
    r.extended_rcode = 0x0F;
    EXPECT_EQ(r.full_rcode(), 0xF0);
}

TEST(DnsQueryResult, QueryTimeDefault) {
    dns_query_result r;
    EXPECT_EQ(r.query_time, milliseconds(0));
}

TEST(DnsMessageBuilding, CasePatternApplied) {
    auto q = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, false, false,
                                       edns::default_udp_payload, "ExAmPlE.CoM");

    size_t offset = sizeof(dns_header);
    EXPECT_EQ(q[offset], 7);
    EXPECT_EQ(string(reinterpret_cast<const char*>(&q[offset + 1]), 7), "ExAmPlE");
    offset += 8;
    EXPECT_EQ(q[offset], 3);
    EXPECT_EQ(string(reinterpret_cast<const char*>(&q[offset + 1]), 3), "CoM");
    EXPECT_EQ(q[offset + 4], 0x00);
}

TEST(DnsMessageBuilding, CasePatternDoesNotChangeQuerySize) {
    auto q1 = dns_resolver::build_query("www.example.com", dns_record::A, dns_class::internet, true, false);
    auto q2 = dns_resolver::build_query("www.example.com", dns_record::A, dns_class::internet, true, false, false,
                                        edns::default_udp_payload, "WwW.ExAmPlE.CoM");
    EXPECT_EQ(q1.size(), q2.size());
}

TEST(DnsResponseParsing, ZeroX20ValidationPasses) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "WwW.ExAmPlE.CoM", 1);
    append_a_record(resp, "WwW.ExAmPlE.CoM", 60, "1.2.3.4");

    auto result = dns_resolver::parse_response(resp, 1234, "WwW.ExAmPlE.CoM");
    EXPECT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1);
    EXPECT_EQ(result.answers[0].data, "1.2.3.4");
}

TEST(DnsResponseParsing, ZeroX20ValidationRejectsCaseMismatch) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "www.example.com", 1);
    append_a_record(resp, "www.example.com", 60, "1.2.3.4");

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234, "WwW.ExAmPlE.CoM"); }, dns_exception);
}

TEST(DnsResponseParsing, ZeroX20ValidationIsSkippedWhenEmpty) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "www.example.com", 1);
    append_a_record(resp, "www.example.com", 60, "1.2.3.4");

    auto result = dns_resolver::parse_response(resp, 1234);
    EXPECT_TRUE(result.is_success());
}


TEST(DnsResponseParsing, AcceptsEmptyTxtRecord) {
    byte_vector resp;
    const auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "txt.example.com", 16);
    append_txt_record(resp, "txt.example.com", 60, "");
    const auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_TRUE(result.answers[0].data.empty());
}

TEST(DnsResponseParsing, RejectsOptOutsideAdditionalSection) {
    byte_vector resp;
    const auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    const auto name = encode_name("example.com");
    resp.insert(resp.end(), name.begin(), name.end());
    const uint16_t type = endian::host_to_network<uint16_t>(41);
    const uint16_t qclass = endian::host_to_network<uint16_t>(1);
    const uint32_t ttl = endian::host_to_network<uint32_t>(0);
    const uint16_t rdlength = 0;
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&type), reinterpret_cast<const byte_t*>(&type) + 2);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&qclass), reinterpret_cast<const byte_t*>(&qclass) + 2);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ttl), reinterpret_cast<const byte_t*>(&ttl) + 4);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&rdlength), reinterpret_cast<const byte_t*>(&rdlength) + 2);
    EXPECT_THROW(static_cast<void>(dns_resolver::parse_response(resp, 1234)), dns_exception);
}

TEST(DnsResponseParsing, ClampsHighBitTtlToZero) {
    byte_vector resp;
    const auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);
    append_a_record(resp, "example.com", 0x80000000U, "192.0.2.1");
    const auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_EQ(result.answers[0].ttl, seconds{0});
}

TEST(DnsResponseParsing, RejectsInvalidCaaTag) {
    byte_vector resp;
    const auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 257);
    const auto name = encode_name("example.com");
    resp.insert(resp.end(), name.begin(), name.end());
    const uint16_t type = endian::host_to_network<uint16_t>(257);
    const uint16_t qclass = endian::host_to_network<uint16_t>(1);
    const uint32_t ttl = endian::host_to_network<uint32_t>(60);
    const uint16_t rdlength = endian::host_to_network<uint16_t>(3);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&type), reinterpret_cast<const byte_t*>(&type) + 2);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&qclass), reinterpret_cast<const byte_t*>(&qclass) + 2);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&ttl), reinterpret_cast<const byte_t*>(&ttl) + 4);
    resp.insert(resp.end(), reinterpret_cast<const byte_t*>(&rdlength), reinterpret_cast<const byte_t*>(&rdlength) + 2);
    resp.push_back(0);
    resp.push_back(1);
    resp.push_back(static_cast<byte_t>('-'));
    EXPECT_THROW(static_cast<void>(dns_resolver::parse_response(resp, 1234)), dns_exception);
}

TEST(DnsResponseParsing, RejectsForwardCompressionPointer) {
    byte_vector response;
    auto header = make_header(1234, 0x8180, 1, 0, 0, 0);
    response.insert(response.end(), header.begin(), header.end());
    response.push_back(0xC0);
    response.push_back(0x0C);
    const uint16_t qtype = endian::host_to_network<uint16_t>(1);
    response.insert(response.end(), reinterpret_cast<const byte_t*>(&qtype),
                    reinterpret_cast<const byte_t*>(&qtype) + 2);
    const uint16_t qclass = endian::host_to_network<uint16_t>(1);
    response.insert(response.end(), reinterpret_cast<const byte_t*>(&qclass),
                    reinterpret_cast<const byte_t*>(&qclass) + 2);
    EXPECT_THROW(dns_resolver::parse_response(response, 1234), dns_exception);
}

TEST(DnsResponseParsing, RejectsReservedLabelType) {
    byte_vector response;
    auto header = make_header(1234, 0x8180, 1, 0, 0, 0);
    response.insert(response.end(), header.begin(), header.end());
    response.push_back(0x40);
    response.push_back(0x00);
    EXPECT_THROW(dns_resolver::parse_response(response, 1234), dns_exception);
}

TEST(DnsResponseParsing, RejectsNonZeroOpcode) {
    byte_vector response;
    auto header = make_header(1234, 0x8980, 0, 0, 0, 0);
    response.insert(response.end(), header.begin(), header.end());
    EXPECT_THROW(dns_resolver::parse_response(response, 1234), dns_exception);
}

TEST(DnsResponseParsing, RejectsReservedZBit) {
    byte_vector response;
    auto header = make_header(1234, 0x81C0, 0, 0, 0, 0);
    response.insert(response.end(), header.begin(), header.end());
    EXPECT_THROW(dns_resolver::parse_response(response, 1234), dns_exception);
}

TEST(DnsResponseParsing, RejectsRdataNameOverrun) {
    byte_vector response;
    auto header = make_header(1234, 0x8180, 1, 1, 0, 0);
    response.insert(response.end(), header.begin(), header.end());
    append_question(response, "alias.example.com", 5);
    response.push_back(0xC0);
    response.push_back(0x0C);
    const uint16_t type = endian::host_to_network<uint16_t>(5);
    response.insert(response.end(), reinterpret_cast<const byte_t*>(&type), reinterpret_cast<const byte_t*>(&type) + 2);
    const uint16_t qclass = endian::host_to_network<uint16_t>(1);
    response.insert(response.end(), reinterpret_cast<const byte_t*>(&qclass),
                    reinterpret_cast<const byte_t*>(&qclass) + 2);
    const uint32_t ttl = endian::host_to_network<uint32_t>(300);
    response.insert(response.end(), reinterpret_cast<const byte_t*>(&ttl), reinterpret_cast<const byte_t*>(&ttl) + 4);
    const uint16_t rdlength = endian::host_to_network<uint16_t>(3);
    response.insert(response.end(), reinterpret_cast<const byte_t*>(&rdlength),
                    reinterpret_cast<const byte_t*>(&rdlength) + 2);
    response.push_back(0x03);
    response.push_back('a');
    response.push_back('b');
    EXPECT_THROW(dns_resolver::parse_response(response, 1234), dns_exception);
}

TEST(Edns0, BadVersionReportsBadversAndIsNotSuccess) {
    byte_vector response;
    auto header = make_header(1234, 0x8180, 1, 0, 0, 1);
    response.insert(response.end(), header.begin(), header.end());
    append_question(response, "example.com", 1);
    append_opt_record(response, 1232, 0, 1, false);

    const auto result = dns_resolver::parse_response(response, 1234);
    EXPECT_EQ(result.full_rcode(), 16u);
    EXPECT_FALSE(result.is_success());
}

TEST(DnsMessageBuilding, ClampsEdnsPayloadToProtocolRange) {
    auto query = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, false, 100);
    size_t offset = 12;
    while (offset < query.size() && query[offset] != 0) {
        offset += static_cast<size_t>(query[offset]) + 1;
    }
    offset += 1 + 4; // root + QTYPE + QCLASS
    ASSERT_LT(offset + 4, query.size());
    EXPECT_EQ(query[offset], 0u);
    const uint16_t type = endian::read_be16(&query[offset + 1]);
    EXPECT_EQ(type, edns::opt_type);
    EXPECT_EQ(endian::read_be16(&query[offset + 3]), 512u);

    query = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, false, 9999);
    offset = 12;
    while (offset < query.size() && query[offset] != 0) {
        offset += static_cast<size_t>(query[offset]) + 1;
    }
    offset += 1 + 4;
    ASSERT_LT(offset + 3, query.size());
    EXPECT_EQ(endian::read_be16(&query[offset + 3]), edns::max_udp_payload);
}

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

TEST(DnsMessageWire, SectionsRoundTrip) {
    dns_message message;
    message.id = 0x1234;
    message.qr = true;
    message.aa = true;
    message.rd = true;
    message.ra = true;
    message.add_question("example.com", dns_record::A);

    dns_record answer = dns_record::raw_record("example.com", dns_record::A, dns_class::internet, seconds{300},
                                               byte_vector{192, 0, 2, 1});
    message.add_record(dns_section::answer, answer);

    dns_record authority = dns_record::raw_record("example.com", dns_record::NS, dns_class::internet, seconds{600},
                                                  encode_name_2("ns1.example.com"));
    message.add_record(dns_section::authority, authority);

    dns_record additional = dns_record::raw_record("ns1.example.com", dns_record::A, dns_class::internet, seconds{600},
                                                   byte_vector{192, 0, 2, 53});
    message.add_record(dns_section::additional, additional);

    const byte_vector wire = message.serialize();
    const dns_message parsed = dns_message::parse(wire);

    EXPECT_EQ(parsed.id, 0x1234);
    EXPECT_TRUE(parsed.qr);
    EXPECT_TRUE(parsed.aa);
    EXPECT_TRUE(parsed.rd);
    EXPECT_TRUE(parsed.ra);
    EXPECT_FALSE(parsed.tc);
    ASSERT_EQ(parsed.questions.size(), 1);
    EXPECT_EQ(parsed.questions[0].name, "example.com");
    EXPECT_EQ(parsed.questions[0].type, dns_record::A);
    EXPECT_EQ(parsed.questions[0].qclass, dns_class::internet);
    ASSERT_EQ(parsed.answers.size(), 1);
    EXPECT_EQ(parsed.answers[0].effective_type(), 1);
    EXPECT_EQ(parsed.answers[0].data, "192.0.2.1");
    ASSERT_EQ(parsed.answers[0].rdata.size(), 4);
    EXPECT_EQ(parsed.answers[0].rdata[0], 192);
    ASSERT_EQ(parsed.authorities.size(), 1);
    EXPECT_EQ(parsed.authorities[0].effective_type(), 2);
    EXPECT_EQ(parsed.authorities[0].data, "ns1.example.com");
    ASSERT_EQ(parsed.additionals.size(), 1);
    EXPECT_EQ(parsed.additionals[0].name, "ns1.example.com");
    EXPECT_EQ(parsed.additionals[0].data, "192.0.2.53");
}

TEST(DnsMessageWire, CompressedAnswerName) {
    byte_vector wire = make_header_2(0x2001, 0x8180, 1, 1);
    append_question_2(wire, "www.example.com", dns_record::A);
    wire.push_back(0xC0);
    wire.push_back(0x0C);
    write_u16(wire, dns_record::A);
    write_u16(wire, 1);
    write_u32(wire, 120);
    write_u16(wire, 4);
    wire.push_back(203);
    wire.push_back(0);
    wire.push_back(113);
    wire.push_back(9);

    const dns_message parsed = dns_message::parse(wire);
    ASSERT_EQ(parsed.answers.size(), 1);
    EXPECT_EQ(parsed.answers[0].name, "www.example.com");
    EXPECT_EQ(parsed.answers[0].data, "203.0.113.9");

    const dns_message reparsed = dns_message::parse(parsed.serialize());
    ASSERT_EQ(reparsed.answers.size(), 1);
    EXPECT_EQ(reparsed.answers[0].name, "www.example.com");
    EXPECT_EQ(reparsed.answers[0].data, "203.0.113.9");
}

TEST(DnsMessageWire, CompressedMxAndNestedRdataName) {
    byte_vector wire = make_header_2(0x2002, 0x8180, 1, 1);
    append_question_2(wire, "example.com", dns_record::MX);
    wire.push_back(0xC0);
    wire.push_back(0x0C);
    write_u16(wire, dns_record::MX);
    write_u16(wire, 1);
    write_u32(wire, 60);
    write_u16(wire, 4);
    write_u16(wire, 10);
    wire.push_back(0xC0);
    wire.push_back(0x0C);

    const dns_message parsed = dns_message::parse(wire);
    ASSERT_EQ(parsed.answers.size(), 1);
    EXPECT_EQ(parsed.answers[0].name, "example.com");
    EXPECT_EQ(parsed.answers[0].data, "10 example.com");
    ASSERT_EQ(parsed.answers[0].rdata.size(), 15);
    EXPECT_EQ(parsed.answers[0].rdata[0], 0);
    EXPECT_EQ(parsed.answers[0].rdata[1], 10);
    EXPECT_EQ(parsed.answers[0].rdata[2], 7);

    const dns_message reparsed = dns_message::parse(parsed.serialize());
    EXPECT_EQ(reparsed.answers[0].data, "10 example.com");
}

TEST(DnsMessageWire, EdnsRoundTrip) {
    dns_message message;
    message.id = 0x3001;
    message.qr = true;
    message.rd = true;
    message.rcode = dns_response::refused;
    message.extended_rcode = 1;
    message.add_question("example.com", dns_record::AAAA);
    message.set_edns(1232, 0, true, vector<dns_edns_option>{edns::make_padding(4)});

    const byte_vector wire = message.serialize();
    const dns_message parsed = dns_message::parse(wire);

    EXPECT_TRUE(parsed.edns_present);
    EXPECT_EQ(parsed.edns_udp_payload, 1232);
    EXPECT_EQ(parsed.edns_version, 0);
    EXPECT_TRUE(parsed.edns_do);
    EXPECT_EQ(parsed.extended_rcode, 1);
    EXPECT_EQ(parsed.full_rcode(), 21);
    EXPECT_EQ(static_cast<uint8_t>(parsed.rcode), 5);
    ASSERT_EQ(parsed.edns_options.size(), 1);
    EXPECT_EQ(parsed.edns_options[0].code, edns::padding);
    EXPECT_EQ(parsed.edns_options[0].data.size(), 4);
    EXPECT_TRUE(parsed.additionals.empty());

    const auto opt = parsed.find_opt();
    ASSERT_TRUE(opt.has_value());
    EXPECT_EQ(opt->effective_type(), edns::opt_type);
    EXPECT_EQ(static_cast<uint16_t>(opt->class_type), 1232);
    EXPECT_NE(opt->ttl.count() & edns::do_bit, 0);
}

TEST(DnsMessageWire, EdnsExtendedRcodeFromWire) {
    byte_vector wire = make_header_2(0x3002, 0x8180, 1, 0, 0, 1);
    append_question_2(wire, "example.com", dns_record::A);
    wire.push_back(0);
    write_u16(wire, edns::opt_type);
    write_u16(wire, 4096);
    write_u32(wire, static_cast<uint32_t>(1) << 24 | static_cast<uint32_t>(2) << 16 | edns::do_bit);
    write_u16(wire, 0);

    const dns_message parsed = dns_message::parse(wire);
    EXPECT_TRUE(parsed.edns_present);
    EXPECT_EQ(parsed.edns_udp_payload, 4096);
    EXPECT_EQ(parsed.edns_version, 2);
    EXPECT_TRUE(parsed.edns_do);
    EXPECT_EQ(parsed.extended_rcode, 1);
    EXPECT_EQ(parsed.full_rcode(), 16);
    EXPECT_TRUE(parsed.edns_options.empty());
}

TEST(DnsMessageWire, UnknownRecordRoundTrip) {
    const byte_vector raw{0xDE, 0xAD, 0xBE, 0xEF};
    dns_record record = dns_record::raw_record("weird.example", 999, dns_class::internet, seconds{60}, raw);
    EXPECT_EQ(record.effective_type(), 999);
    EXPECT_EQ(record.data, "deadbeef");

    dns_message message;
    message.id = 0x4001;
    message.qr = true;
    message.add_question("weird.example", dns_record::ANY);
    message.add_record(dns_section::answer, record);

    const dns_message parsed = dns_message::parse(message.serialize());
    ASSERT_EQ(parsed.answers.size(), 1);
    EXPECT_EQ(static_cast<uint16_t>(parsed.answers[0].type), 999);
    EXPECT_EQ(parsed.answers[0].effective_type(), 999);
    EXPECT_EQ(parsed.answers[0].data, "deadbeef");
    ASSERT_EQ(parsed.answers[0].rdata.size(), 4);
    EXPECT_EQ(parsed.answers[0].rdata[0], 0xDE);
    EXPECT_EQ(parsed.answers[0].rdata[3], 0xEF);

    const dns_message reparsed = dns_message::parse(parsed.serialize());
    ASSERT_EQ(reparsed.answers.size(), 1);
    ASSERT_EQ(reparsed.answers[0].rdata.size(), 4);
    EXPECT_EQ(reparsed.answers[0].rdata[1], 0xAD);
}

TEST(DnsMessageWire, RawRrPlaceholderKeepsWireType) {
    dns_record record;
    record.name = "raw.example";
    record.type = dns_record::RAW_RR;
    record.wire_type = 4711;
    record.class_type = dns_class::internet;
    record.ttl = seconds{15};
    record.rdata = byte_vector{1, 2, 3};

    dns_message message;
    message.qr = true;
    message.add_question("raw.example", dns_record::ANY);
    message.add_record(dns_section::answer, record);

    const dns_message parsed = dns_message::parse(message.serialize());
    ASSERT_EQ(parsed.answers.size(), 1);
    EXPECT_EQ(parsed.answers[0].effective_type(), 4711);
    ASSERT_EQ(parsed.answers[0].rdata.size(), 3);
    EXPECT_EQ(parsed.answers[0].rdata[2], 3);
}

TEST(DnsTypedRecords, Hinfo) {
    byte_vector rdata;
    append_char_string(rdata, "x86");
    append_char_string(rdata, "Linux");
    const dns_record record =
            dns_record::raw_record("host.example", dns_record::HINFO, dns_class::internet, seconds{30}, rdata);
    const records::hinfo value = records::parse_hinfo(record);
    EXPECT_EQ(value.cpu, "x86");
    EXPECT_EQ(value.os, "Linux");
    EXPECT_EQ(record.data, "x86 Linux");

    byte_vector bad;
    append_char_string(bad, "x86");
    const dns_record truncated =
            dns_record::raw_record("host.example", dns_record::HINFO, dns_class::internet, seconds{30}, bad);
    EXPECT_THROW(records::parse_hinfo(truncated), dns_exception);
}

TEST(DnsTypedRecords, Sshfp) {
    const byte_vector rdata{1, 2, 0xAA, 0xBB, 0xCC};
    const dns_record record =
            dns_record::raw_record("host.example", dns_record::SSHFP, dns_class::internet, seconds{30}, rdata);
    const records::sshfp value = records::parse_sshfp(record);
    EXPECT_EQ(value.algorithm, 1);
    EXPECT_EQ(value.fingerprint_type, 2);
    EXPECT_EQ(value.fingerprint, "aabbcc");
    EXPECT_EQ(record.data, "1 2 aabbcc");

    const dns_record too_short =
            dns_record::raw_record("host.example", dns_record::SSHFP, dns_class::internet, seconds{30}, byte_vector{1});
    EXPECT_THROW(records::parse_sshfp(too_short), dns_exception);
}

TEST(DnsTypedRecords, Uri) {
    byte_vector rdata;
    write_u16(rdata, 10);
    write_u16(rdata, 20);
    append_raw(rdata, "https://example.com/");
    const dns_record record =
            dns_record::raw_record("_http.example", dns_record::URI, dns_class::internet, seconds{30}, rdata);
    const records::uri value = records::parse_uri(record);
    EXPECT_EQ(value.priority, 10);
    EXPECT_EQ(value.weight, 20);
    EXPECT_EQ(value.target, "https://example.com/");
    EXPECT_EQ(record.data, "10 20 https://example.com/");

    EXPECT_THROW(records::parse_uri(dns_record::raw_record("_http.example", dns_record::URI, dns_class::internet,
                                                           seconds{30}, byte_vector{0, 1})),
                 dns_exception);
}

TEST(DnsTypedRecords, Nsec3) {
    byte_vector rdata;
    rdata.push_back(1);
    rdata.push_back(1);
    write_u16(rdata, 10);
    rdata.push_back(2);
    rdata.push_back(0xAA);
    rdata.push_back(0xBB);
    rdata.push_back(3);
    rdata.push_back(0x01);
    rdata.push_back(0x02);
    rdata.push_back(0x03);
    rdata.push_back(0x00);
    rdata.push_back(0x01);
    rdata.push_back(0x40);

    const dns_record record =
            dns_record::raw_record("hash.example", dns_record::NSEC3, dns_class::internet, seconds{30}, rdata);
    const records::nsec3 value = records::parse_nsec3(record);
    EXPECT_EQ(value.hash_algorithm, 1);
    EXPECT_EQ(value.flags, 1);
    EXPECT_EQ(value.iterations, 10);
    EXPECT_EQ(value.salt, "aabb");
    EXPECT_EQ(value.next, "010203");
    ASSERT_EQ(value.bitmap.size(), 3);
    EXPECT_EQ(value.bitmap[2], 0x40);
    EXPECT_EQ(record.data, "1 1 10 aabb 010203 000140");

    const dns_record truncated = dns_record::raw_record("hash.example", dns_record::NSEC3, dns_class::internet,
                                                        seconds{30}, byte_vector{1, 0, 0, 0, 5, 0xAA});
    EXPECT_THROW(records::parse_nsec3(truncated), dns_exception);
}

TEST(DnsTypedRecords, Nsec3Param) {
    const byte_vector rdata{1, 0, 0, 5, 1, 0x7F};
    const dns_record record =
            dns_record::raw_record("example.com", dns_record::NSEC3PARAM, dns_class::internet, seconds{30}, rdata);
    const records::nsec3param value = records::parse_nsec3param(record);
    EXPECT_EQ(value.hash_algorithm, 1);
    EXPECT_EQ(value.flags, 0);
    EXPECT_EQ(value.iterations, 5);
    EXPECT_EQ(value.salt, "7f");
    EXPECT_EQ(record.data, "1 0 5 7f");

    EXPECT_THROW(
            records::parse_nsec3param(dns_record::raw_record("example.com", dns_record::NSEC3PARAM, dns_class::internet,
                                                             seconds{30}, byte_vector{1, 0, 0, 5, 0, 0xFF})),
            dns_exception);
}

TEST(DnsTypedRecords, Sig) {
    byte_vector rdata;
    write_u16(rdata, dns_record::A);
    rdata.push_back(8);
    rdata.push_back(2);
    write_u32(rdata, 3600);
    write_u32(rdata, 0x60000000);
    write_u32(rdata, 0x50000000);
    write_u16(rdata, 12345);
    const auto signer = encode_name_2("example.com");
    rdata.insert(rdata.end(), signer.begin(), signer.end());
    rdata.push_back(1);
    rdata.push_back(2);
    rdata.push_back(3);
    rdata.push_back(4);

    const dns_record record =
            dns_record::raw_record("example.com", dns_record::RRSIG, dns_class::internet, seconds{30}, rdata);
    const records::sig value = records::parse_sig(record);
    EXPECT_EQ(value.type_covered, dns_record::A);
    EXPECT_EQ(value.algorithm, 8);
    EXPECT_EQ(value.labels, 2);
    EXPECT_EQ(value.original_ttl, 3600);
    EXPECT_EQ(value.expiration, 0x60000000);
    EXPECT_EQ(value.inception, 0x50000000);
    EXPECT_EQ(value.key_tag, 12345);
    EXPECT_EQ(value.signer, "example.com");
    ASSERT_EQ(value.signature.size(), 4);
    EXPECT_EQ(value.signature[3], 4);

    const dns_record legacy =
            dns_record::raw_record("example.com", dns_record::SIG, dns_class::internet, seconds{30}, rdata);
    EXPECT_EQ(records::parse_sig(legacy).signer, "example.com");
}

TEST(DnsMessageWire, TypedRecordsThroughMessage) {
    byte_vector hinfo_rdata;
    append_char_string(hinfo_rdata, "x86");
    append_char_string(hinfo_rdata, "Linux");

    dns_message message;
    message.qr = true;
    message.add_question("host.example", dns_record::HINFO);
    message.add_record(dns_section::answer, dns_record::raw_record("host.example", dns_record::HINFO,
                                                                   dns_class::internet, seconds{30}, hinfo_rdata));

    const dns_message parsed = dns_message::parse(message.serialize());
    ASSERT_EQ(parsed.answers.size(), 1);
    EXPECT_EQ(parsed.answers[0].effective_type(), dns_record::HINFO);
    EXPECT_EQ(parsed.answers[0].data, "x86 Linux");
    EXPECT_EQ(records::parse_hinfo(parsed.answers[0]).os, "Linux");
}

TEST(DnsMessageWire, RejectInvalidCompression) {
    {
        byte_vector wire = make_header_2(1, 0x8000, 1);
        wire.push_back(0xC0);
        wire.push_back(0x20);
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
    {
        byte_vector wire = make_header_2(1, 0x8000, 1);
        wire.push_back(0xC0);
        wire.push_back(0x0C);
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
    {
        byte_vector wire = make_header_2(1, 0x8000, 1);
        wire.push_back(0xC0);
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
    {
        byte_vector wire = make_header_2(1, 0x8000, 1);
        wire.push_back(0x40);
        wire.push_back(0);
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
}

TEST(DnsMessageWire, RejectTruncatedMessage) {
    EXPECT_THROW(dns_message::parse(byte_vector{0, 0, 0, 0, 0}), dns_exception);
    EXPECT_THROW(dns_message::parse(byte_vector{}), dns_exception);

    const byte_vector header_only = make_header_2(1, 0x8000, 1);
    EXPECT_THROW(dns_message::parse(header_only), dns_exception);

    byte_vector bad_rdata = make_header_2(1, 0x8000, 0, 1);
    append_name_2(bad_rdata, "example.com");
    write_u16(bad_rdata, dns_record::A);
    write_u16(bad_rdata, 1);
    write_u32(bad_rdata, 60);
    write_u16(bad_rdata, 4);
    EXPECT_THROW(dns_message::parse(bad_rdata), dns_exception);
}

TEST(DnsMessageWire, RejectWrongQuestionCount) {
    byte_vector wire = make_header_2(1, 0x8000, 2);
    append_question_2(wire, "example.com", dns_record::A);
    EXPECT_THROW(dns_message::parse(wire), dns_exception);

    dns_parse_options options;
    options.expected_question = string("example.com");
    byte_vector two_questions = make_header_2(1, 0x8000, 2);
    append_question_2(two_questions, "example.com", dns_record::A);
    append_question_2(two_questions, "example.com", dns_record::AAAA);
    EXPECT_THROW(dns_message::parse(two_questions, options), dns_exception);
}

TEST(DnsMessageWire, ParseOptions) {
    dns_message message;
    message.id = 0x4242;
    message.add_question("example.com", dns_record::A);
    const byte_vector wire = message.serialize();

    dns_parse_options options;
    options.check_id = uint16_t(0x4242);
    EXPECT_NO_THROW({
        const dns_message checked = dns_message::parse(wire, options);
        EXPECT_EQ(checked.id, 0x4242);
    });

    options.check_id = uint16_t(0x4243);
    EXPECT_THROW(dns_message::parse(wire, options), dns_exception);

    dns_parse_options question_options;
    question_options.expected_question = string("example.com");
    EXPECT_NO_THROW({
        const dns_message checked = dns_message::parse(wire, question_options);
        EXPECT_EQ(checked.questions[0].name, "example.com");
    });

    question_options.expected_question = string("example.com.");
    EXPECT_NO_THROW({
        const dns_message checked = dns_message::parse(wire, question_options);
        EXPECT_EQ(checked.questions[0].name, "example.com");
    });

    question_options.expected_question = string("other.com");
    EXPECT_THROW(dns_message::parse(wire, question_options), dns_exception);
}

TEST(DnsMessageWire, NotifyAndUpdateOpcodes) {
    const dns_opcode opcodes[] = {dns_opcode::notify, dns_opcode::update};
    for (const auto opcode: opcodes) {
        dns_message message;
        message.id = 0x5100;
        message.opcode = opcode;
        message.add_question("zone.example", dns_record::SOA);
        message.add_record(dns_section::answer,
                           dns_record::raw_record("zone.example", dns_record::A, dns_class::internet, seconds{0},
                                                  byte_vector{192, 0, 2, 1}));
        message.add_record(dns_section::authority,
                           dns_record::raw_record("host.zone.example", dns_record::A, dns_class::internet, seconds{60},
                                                  byte_vector{192, 0, 2, 10}));

        const byte_vector wire = message.serialize();
        EXPECT_EQ((wire[2] >> 3) & 0x0F, static_cast<uint8_t>(opcode));

        const dns_message parsed = dns_message::parse(wire);
        EXPECT_EQ(parsed.opcode, opcode);
        ASSERT_EQ(parsed.questions.size(), 1);
        EXPECT_EQ(parsed.questions[0].name, "zone.example");
        ASSERT_EQ(parsed.answers.size(), 1);
        ASSERT_EQ(parsed.authorities.size(), 1);
        EXPECT_EQ(parsed.authorities[0].name, "host.zone.example");
        EXPECT_EQ(parsed.authorities[0].data, "192.0.2.10");
    }
}

TEST(DnsMessageWire, UpdateSectionRecordsPreserved) {
    dns_message message;
    message.opcode = dns_opcode::update;
    message.add_question("zone.example", dns_record::SOA);
    message.add_record(dns_section::answer,
                       dns_record::raw_record("old.zone.example", dns_record::A, dns_class::internet, seconds{0},
                                              byte_vector{192, 0, 2, 1}));
    message.add_record(dns_section::additional,
                       dns_record::raw_record("extra.zone.example", dns_record::TXT, dns_class::internet, seconds{45},
                                              byte_vector{3, 'a', 'b', 'c'}));

    const dns_message parsed = dns_message::parse(message.serialize());
    ASSERT_EQ(parsed.answers.size(), 1);
    EXPECT_EQ(parsed.answers[0].data, "192.0.2.1");
    ASSERT_EQ(parsed.additionals.size(), 1);
    EXPECT_EQ(parsed.additionals[0].data, "abc");
}

TEST(DnsMessageWire, RejectMalformedOpt) {
    {
        byte_vector wire = make_header_2(1, 0x8000, 0, 0, 0, 1);
        append_name_2(wire, "notroot.example");
        write_u16(wire, edns::opt_type);
        write_u16(wire, 1232);
        write_u32(wire, 0);
        write_u16(wire, 0);
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
    {
        byte_vector wire = make_header_2(1, 0x8000, 0, 0, 0, 2);
        for (int i = 0; i < 2; ++i) {
            wire.push_back(0);
            write_u16(wire, edns::opt_type);
            write_u16(wire, 1232);
            write_u32(wire, 0);
            write_u16(wire, 0);
        }
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
    {
        byte_vector wire = make_header_2(1, 0x8000, 0, 0, 0, 1);
        wire.push_back(0);
        write_u16(wire, edns::opt_type);
        write_u16(wire, 1232);
        write_u32(wire, 0);
        write_u16(wire, 4);
        write_u16(wire, edns::padding);
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
}

TEST(DnsMessageWire, RootQuestionAndTrailingDot) {
    dns_message message;
    message.id = 7;
    message.add_question(".", dns_record::NS);
    const dns_message parsed = dns_message::parse(message.serialize());
    ASSERT_EQ(parsed.questions.size(), 1);
    EXPECT_TRUE(parsed.questions[0].name.empty());
    EXPECT_EQ(parsed.questions[0].type, dns_record::NS);

    dns_message dotted;
    dotted.add_question("example.com.", dns_record::A);
    const dns_message dotted_parsed = dns_message::parse(dotted.serialize());
    EXPECT_EQ(dotted_parsed.questions[0].name, "example.com");
}

TEST(DnsMessageWire, SerializeRecordFromText) {
    dns_record record("host.example", dns_record::A, dns_class::internet, 60, "203.0.113.7");
    const byte_vector wire = dns_record::serialize_record(record);
    ASSERT_GE(wire.size(), 14);
    EXPECT_EQ(wire[wire.size() - 4], 203);
    EXPECT_EQ(wire[wire.size() - 3], 0);
    EXPECT_EQ(wire[wire.size() - 2], 113);
    EXPECT_EQ(wire[wire.size() - 1], 7);

    byte_vector full = make_header_2(9, 0x8180, 0, 1);
    full.insert(full.end(), wire.begin(), wire.end());
    const dns_message message = dns_message::parse(full);
    ASSERT_EQ(message.answers.size(), 1);
    EXPECT_EQ(message.answers[0].data, "203.0.113.7");
}

TEST(DnsMessageWire, AddQuestionAndAddRecordToQuestionSection) {
    dns_message message;
    message.add_question(dns_question{string("example.com"), dns_record::MX, dns_class::internet});

    dns_record question_record;
    question_record.name = "other.example";
    question_record.type = dns_record::TXT;
    question_record.class_type = dns_class::internet;
    question_record.ttl = seconds{1};
    message.add_record(dns_section::question, question_record);

    ASSERT_EQ(message.questions.size(), 2);
    EXPECT_EQ(message.questions[0].name, "example.com");
    EXPECT_EQ(message.questions[0].type, dns_record::MX);
    EXPECT_EQ(message.questions[1].name, "other.example");
    EXPECT_EQ(message.questions[1].type, dns_record::TXT);
}

TEST(DnsMessageWire, ExtendedRcodeWithoutEdnsRejected) {
    dns_message message;
    message.extended_rcode = 1;
    EXPECT_THROW(
            {
                const byte_vector wire = message.serialize();
                static_cast<void>(wire);
            },
            dns_exception);
}

TEST(DnsMessageWire, RejectsOptOutsideAdditionalSection) {
    auto wire = make_header_2(0x1111, 0x8180, 0, 1);
    append_record(wire, ".", 41, 0, {});
    EXPECT_THROW(static_cast<void>(dns_message::parse(wire)), dns_exception);
}

TEST(DnsMessageWire, RejectsMultipleOptRecords) {
    auto wire = make_header_2(0x1112, 0x8180, 0, 0, 0, 2);
    append_record(wire, ".", 41, 0, {});
    append_record(wire, ".", 41, 0, {});
    EXPECT_THROW(static_cast<void>(dns_message::parse(wire)), dns_exception);
}

TEST(DnsMessageWire, ClampsHighBitTtlToZero) {
    auto wire = make_header_2(0x2222, 0x8180, 0, 1);
    append_record(wire, "example.com", 1, 0x80000000U, byte_vector{192, 0, 2, 1});
    const dns_message parsed = dns_message::parse(wire);
    ASSERT_EQ(parsed.answers.size(), 1U);
    EXPECT_EQ(parsed.answers[0].ttl, seconds{0});
}

TEST(DnsMessageWire, RejectsInvalidCaaTagAndAcceptsEmptyValue) {
    auto invalid = make_header_2(0x3333, 0x8180, 0, 1);
    append_record(invalid, "example.com", 257, 60, byte_vector{0, 1, static_cast<byte_t>('-')});
    EXPECT_THROW(static_cast<void>(dns_message::parse(invalid)), dns_exception);

    auto empty_value = make_header_2(0x4444, 0x8180, 0, 1);
    append_record(empty_value, "example.com", 257, 60,
                  byte_vector{0, 5, static_cast<byte_t>('i'), static_cast<byte_t>('s'), static_cast<byte_t>('s'),
                              static_cast<byte_t>('u'), static_cast<byte_t>('e')});
    const dns_message parsed = dns_message::parse(empty_value);
    ASSERT_EQ(parsed.answers.size(), 1U);
    EXPECT_EQ(parsed.answers[0].data, "0 issue ");
}

TEST(DnsMessageWire, RejectsUnsortedSvcbParameters) {
    byte_vector rdata;
    write_u16(rdata, 1);
    append_name_2(rdata, ".");
    write_u16(rdata, 3);
    write_u16(rdata, 2);
    write_u16(rdata, 443);
    write_u16(rdata, 1);
    write_u16(rdata, 1);
    append_raw(rdata, "h");
    auto wire = make_header_2(0x5555, 0x8180, 0, 1);
    append_record(wire, "example.com", 64, 60, rdata);
    EXPECT_THROW(static_cast<void>(dns_message::parse(wire)), dns_exception);
}

TEST(DnsMessageWire, MaxLengthNameRoundTripsWithoutTruncation) {
    string name;
    for (const size_t length: {63U, 63U, 63U, 61U}) {
        if (!name.empty()) {
            name.push_back('.');
        }
        name.append(length, 'a');
    }
    dns_message message;
    message.add_question(name, dns_record::A);
    const dns_message parsed = dns_message::parse(message.serialize());
    ASSERT_EQ(parsed.questions.size(), 1U);
    EXPECT_EQ(parsed.questions[0].name, name);
}
