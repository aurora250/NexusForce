#include <NeForce/network/dns/dns_resolver.hpp>
#include <helper/network_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;
using neforce::test::append_a_record;
using neforce::test::append_question;
using neforce::test::encode_name;
using neforce::test::make_header;

namespace {
    void append_aaaa_record(byte_vector& v, const string& name, const uint32_t ttl, const string& ip) {
        const auto parsed = ip_address::parse(ip);
        const auto* address_bytes = reinterpret_cast<const byte_t*>(&parsed->address().get<::sockaddr_in6>().sin6_addr);
        byte_writer writer(v);
        writer.write_bytes(encode_name(name))
                .write_be16(28)
                .write_be16(1)
                .write_be32(ttl)
                .write_be16(16)
                .write_bytes(address_bytes, 16);
    }

    void append_domain_name_record(byte_vector& v, const string& name, const uint16_t rtype, const uint32_t ttl,
                                   const string& target) {
        const auto encoded_target = encode_name(target);
        byte_writer writer(v);
        writer.write_bytes(encode_name(name))
                .write_be16(rtype)
                .write_be16(1)
                .write_be32(ttl)
                .write_be16(static_cast<uint16_t>(encoded_target.size()))
                .write_bytes(encoded_target);
    }

    void append_cname_record(byte_vector& v, const string& name, const uint32_t ttl, const string& cname) {
        append_domain_name_record(v, name, 5, ttl, cname);
    }

    void append_mx_record(byte_vector& v, const string& name, const uint32_t ttl, const uint16_t pref,
                          const string& exchange) {
        const auto encoded_exchange = encode_name(exchange);
        byte_writer writer(v);
        writer.write_bytes(encode_name(name))
                .write_be16(15)
                .write_be16(1)
                .write_be32(ttl)
                .write_be16(static_cast<uint16_t>(2 + encoded_exchange.size()))
                .write_be16(pref)
                .write_bytes(encoded_exchange);
    }

    void append_txt_record(byte_vector& v, const string& name, const uint32_t ttl, const string& txt) {
        byte_writer writer(v);
        writer.write_bytes(encode_name(name))
                .write_be16(16)
                .write_be16(1)
                .write_be32(ttl)
                .write_be16(static_cast<uint16_t>(1 + txt.size()))
                .write_u8(static_cast<uint8_t>(txt.size()))
                .write_string(txt.view());
    }

    void append_srv_record(byte_vector& v, const string& name, const uint32_t ttl, const uint16_t priority,
                           const uint16_t weight, const uint16_t port, const string& target) {
        const auto encoded_target = encode_name(target);
        byte_writer writer(v);
        writer.write_bytes(encode_name(name))
                .write_be16(33)
                .write_be16(1)
                .write_be32(ttl)
                .write_be16(static_cast<uint16_t>(6 + encoded_target.size()))
                .write_be16(priority)
                .write_be16(weight)
                .write_be16(port)
                .write_bytes(encoded_target);
    }

    void append_soa_record(byte_vector& v, const string& name, const uint32_t ttl, const string& mname,
                           const string& rname, const uint32_t serial, const uint32_t refresh, const uint32_t retry,
                           const uint32_t expire, const uint32_t minimum) {
        const auto encoded_mname = encode_name(mname);
        const auto encoded_rname = encode_name(rname);
        byte_writer writer(v);
        writer.write_bytes(encode_name(name))
                .write_be16(6)
                .write_be16(1)
                .write_be32(ttl)
                .write_be16(static_cast<uint16_t>(encoded_mname.size() + encoded_rname.size() + 20))
                .write_bytes(encoded_mname)
                .write_bytes(encoded_rname)
                .write_be32(serial)
                .write_be32(refresh)
                .write_be32(retry)
                .write_be32(expire)
                .write_be32(minimum);
    }

    void append_opt_record(byte_vector& v, const uint16_t udp_payload, const uint8_t ext_rcode, const uint8_t edns_ver,
                           const bool dnssec_ok) {
        const uint32_t ttl = (static_cast<uint32_t>(ext_rcode) << 24) | (static_cast<uint32_t>(edns_ver) << 16) |
                             (dnssec_ok ? 0x8000 : 0);
        byte_writer writer(v);
        writer.write_u8(0).write_be16(41).write_be16(udp_payload).write_be32(ttl).write_be16(0);
    }

    void append_name(byte_vector& bytes, const string& name) {
        const auto encoded = encode_name(name);
        bytes.insert(bytes.end(), encoded.begin(), encoded.end());
    }

    byte_vector make_response(const string& qname, const uint16_t qtype, const byte_vector& rdata,
                              const uint16_t answer_type) {
        byte_vector response;
        byte_writer writer(response);
        writer.write_be16(0x1234).write_be16(0x8180).write_be16(1).write_be16(1).write_be16(0).write_be16(0);
        append_name(response, qname);
        writer.write_be16(qtype).write_be16(1);
        writer.write_u8(0xC0).write_u8(0x0C);
        writer.write_be16(answer_type).write_be16(1).write_be32(300).write_be16(static_cast<uint16_t>(rdata.size()));
        writer.write_bytes(rdata);
        return response;
    }

    byte_vector make_opt_response(const string& qname, const uint16_t option_code, const byte_vector& option_data) {
        byte_vector response;
        byte_writer writer(response);
        writer.write_be16(0x1234).write_be16(0x8180).write_be16(1).write_be16(0).write_be16(0).write_be16(1);
        append_name(response, qname);
        writer.write_be16(1).write_be16(1);
        writer.write_u8(0)
                .write_be16(41)
                .write_be16(1232)
                .write_be32(0)
                .write_be16(static_cast<uint16_t>(4 + option_data.size()))
                .write_be16(option_code)
                .write_be16(static_cast<uint16_t>(option_data.size()))
                .write_bytes(option_data);
        return response;
    }

    void append_record(byte_vector& out, const string& name, const uint16_t type, const uint32_t ttl,
                       const byte_vector& rdata, const uint16_t qclass = 1) {
        byte_writer writer(out);
        writer.write_bytes(encode_name(name))
                .write_be16(type)
                .write_be16(qclass)
                .write_be32(ttl)
                .write_be16(static_cast<uint16_t>(rdata.size()))
                .write_bytes(rdata);
    }

    void append_char_string(byte_vector& out, const string& text) {
        out.push_back(static_cast<byte_t>(text.size()));
        out.insert(out.end(), text.begin(), text.end());
    }

    void append_raw(byte_vector& out, const string& text) { out.insert(out.end(), text.begin(), text.end()); }

    byte_vector message_with_record(const string& owner, const uint16_t type, const uint32_t ttl,
                                    const byte_vector& rdata) {
        byte_vector wire = make_header(0x4242, 0x8180, 0, 1);
        append_record(wire, owner, type, ttl, rdata);
        return wire;
    }

    byte_vector make_sig_rdata(const byte_vector& signer_name, const byte_vector& signature) {
        byte_vector rdata;
        byte_writer writer(rdata);
        writer.write_be16(dns_record::A);
        rdata.push_back(8);
        rdata.push_back(2);
        writer.write_be32(300).write_be32(1700000000).write_be32(1690000000).write_be16(1234);
        rdata.insert(rdata.end(), signer_name.begin(), signer_name.end());
        rdata.insert(rdata.end(), signature.begin(), signature.end());
        return rdata;
    }

    dns_record make_record_with_rdata(const dns_record::raw type, const byte_vector& rdata) {
        dns_record record;
        record.name = "example.com";
        record.type = type;
        record.class_type = dns_class::internet;
        record.ttl = seconds{60};
        record.rdata = rdata;
        return record;
    }

    dns_message parse_record_message(const dns_record& record, const uint16_t id) {
        byte_vector wire = make_header(id, 0x8180, 0, 1);
        const byte_vector serialized = dns_record::serialize_record(record);
        wire.insert(wire.end(), serialized.begin(), serialized.end());
        return dns_message::parse(wire);
    }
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

    byte_writer writer(resp);
    writer.write_bytes(encode_name("example.com")).write_be16(100).write_be16(1).write_be32(300).write_be16(4);
    writer.write_u8(0x01).write_u8(0x02).write_u8(0x03).write_u8(0x04);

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

    byte_writer writer(resp);
    writer.write_bytes(encode_name("example.com")).write_be16(16).write_be16(1).write_be32(300).write_be16(8);
    writer.write_u8(3).write_u8('a').write_u8('=').write_u8('b');
    writer.write_u8(3).write_u8('c').write_u8('=').write_u8('d');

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

    byte_writer writer(resp);
    writer.write_u8(0xC0).write_u8(12);
    const auto ns_enc = encode_name("ns1.example.com");
    writer.write_be16(2)
            .write_be16(1)
            .write_be32(86400)
            .write_be16(static_cast<uint16_t>(ns_enc.size()))
            .write_bytes(ns_enc);

    auto result = dns_resolver::parse_response(resp, 1234);
    ASSERT_EQ(result.authorities.size(), 1);
    EXPECT_EQ(result.authorities[0].name, "example.com");
}

TEST(AdvancedParsing, OPTWithRDATA) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    byte_writer writer(resp);
    writer.write_u8(0).write_be16(41).write_be16(1232).write_be32(0x8000).write_be16(4);
    writer.write_u8(0).write_u8(0x0C).write_u8(0).write_u8(0);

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
    byte_writer writer(resp);
    writer.write_bytes(encode_name("example.com")).write_be16(41).write_be16(1).write_be32(0).write_be16(0);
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
    byte_writer writer(resp);
    writer.write_bytes(encode_name("example.com")).write_be16(257).write_be16(1).write_be32(60).write_be16(3);
    writer.write_u8(0).write_u8(1).write_u8('-');
    EXPECT_THROW(static_cast<void>(dns_resolver::parse_response(resp, 1234)), dns_exception);
}

TEST(DnsResponseParsing, RejectsForwardCompressionPointer) {
    byte_vector response;
    auto header = make_header(1234, 0x8180, 1, 0, 0, 0);
    response.insert(response.end(), header.begin(), header.end());
    byte_writer writer(response);
    writer.write_u8(0xC0).write_u8(0x0C).write_be16(1).write_be16(1);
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
    byte_writer writer(response);
    writer.write_u8(0xC0).write_u8(0x0C).write_be16(5).write_be16(1).write_be32(300).write_be16(3);
    writer.write_u8(3).write_u8('a').write_u8('b');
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
    byte_writer naptr_writer(naptr);
    naptr_writer.write_be16(100).write_be16(10);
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
    byte_writer svcb_writer(svcb);
    svcb_writer.write_be16(1);
    append_name(svcb, ".");
    result = dns_resolver::parse_response(make_response("example.com", dns_record::SVCB, svcb, dns_record::SVCB),
                                          0x1234);
    EXPECT_EQ(result.answers[0].data, "1 . ");
}

TEST(DnsRecordTypes, ParsesRrsigAndNsec) {
    byte_vector rrsig;
    byte_writer rrsig_writer(rrsig);
    rrsig_writer.write_be16(dns_record::A);
    rrsig.push_back(8);
    rrsig.push_back(2);
    rrsig_writer.write_be32(300).write_be32(1700000000).write_be32(1690000000).write_be16(1234);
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
                                                  encode_name("ns1.example.com"));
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
    byte_vector wire = make_header(0x2001, 0x8180, 1, 1);
    append_question(wire, "www.example.com", dns_record::A);
    byte_writer wire_writer(wire);
    wire_writer.write_u8(0xC0).write_u8(0x0C);
    wire_writer.write_be16(dns_record::A).write_be16(1).write_be32(120).write_be16(4);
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
    byte_vector wire = make_header(0x2002, 0x8180, 1, 1);
    append_question(wire, "example.com", dns_record::MX);
    byte_writer wire_writer(wire);
    wire_writer.write_u8(0xC0).write_u8(0x0C);
    wire_writer.write_be16(dns_record::MX).write_be16(1).write_be32(60).write_be16(4).write_be16(10);
    wire_writer.write_u8(0xC0).write_u8(0x0C);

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
    byte_vector wire = make_header(0x3002, 0x8180, 1, 0, 0, 1);
    append_question(wire, "example.com", dns_record::A);
    byte_writer wire_writer(wire);
    wire_writer.write_u8(0)
            .write_be16(edns::opt_type)
            .write_be16(4096)
            .write_be32(static_cast<uint32_t>(1) << 24 | static_cast<uint32_t>(2) << 16 | edns::do_bit)
            .write_be16(0);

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
    byte_writer rdata_writer(rdata);
    rdata_writer.write_be16(10).write_be16(20);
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
    byte_writer rdata_writer(rdata);
    rdata_writer.write_u8(1).write_u8(1).write_be16(10);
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
    byte_writer rdata_writer(rdata);
    rdata_writer.write_be16(dns_record::A);
    rdata.push_back(8);
    rdata.push_back(2);
    rdata_writer.write_be32(3600).write_be32(0x60000000).write_be32(0x50000000).write_be16(12345);
    const auto signer = encode_name("example.com");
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
        byte_vector wire = make_header(1, 0x8000, 1);
        wire.push_back(0xC0);
        wire.push_back(0x20);
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
    {
        byte_vector wire = make_header(1, 0x8000, 1);
        wire.push_back(0xC0);
        wire.push_back(0x0C);
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
    {
        byte_vector wire = make_header(1, 0x8000, 1);
        wire.push_back(0xC0);
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
    {
        byte_vector wire = make_header(1, 0x8000, 1);
        wire.push_back(0x40);
        wire.push_back(0);
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
}

TEST(DnsMessageWire, RejectTruncatedMessage) {
    EXPECT_THROW(dns_message::parse(byte_vector{0, 0, 0, 0, 0}), dns_exception);
    EXPECT_THROW(dns_message::parse(byte_vector{}), dns_exception);

    const byte_vector header_only = make_header(1, 0x8000, 1);
    EXPECT_THROW(dns_message::parse(header_only), dns_exception);

    byte_vector bad_rdata = make_header(1, 0x8000, 0, 1);
    append_name(bad_rdata, "example.com");
    byte_writer bad_rdata_writer(bad_rdata);
    bad_rdata_writer.write_be16(dns_record::A).write_be16(1).write_be32(60).write_be16(4);
    EXPECT_THROW(dns_message::parse(bad_rdata), dns_exception);
}

TEST(DnsMessageWire, RejectWrongQuestionCount) {
    byte_vector wire = make_header(1, 0x8000, 2);
    append_question(wire, "example.com", dns_record::A);
    EXPECT_THROW(dns_message::parse(wire), dns_exception);

    dns_parse_options options;
    options.expected_question = string("example.com");
    byte_vector two_questions = make_header(1, 0x8000, 2);
    append_question(two_questions, "example.com", dns_record::A);
    append_question(two_questions, "example.com", dns_record::AAAA);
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
        byte_vector wire = make_header(1, 0x8000, 0, 0, 0, 1);
        append_name(wire, "notroot.example");
        byte_writer wire_writer(wire);
        wire_writer.write_be16(edns::opt_type).write_be16(1232).write_be32(0).write_be16(0);
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
    {
        byte_vector wire = make_header(1, 0x8000, 0, 0, 0, 2);
        byte_writer wire_writer(wire);
        for (int i = 0; i < 2; ++i) {
            wire_writer.write_u8(0).write_be16(edns::opt_type).write_be16(1232).write_be32(0).write_be16(0);
        }
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
    {
        byte_vector wire = make_header(1, 0x8000, 0, 0, 0, 1);
        byte_writer wire_writer(wire);
        wire_writer.write_u8(0)
                .write_be16(edns::opt_type)
                .write_be16(1232)
                .write_be32(0)
                .write_be16(4)
                .write_be16(edns::padding);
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

    byte_vector full = make_header(9, 0x8180, 0, 1);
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
    auto wire = make_header(0x1111, 0x8180, 0, 1);
    append_record(wire, ".", 41, 0, {});
    EXPECT_THROW(static_cast<void>(dns_message::parse(wire)), dns_exception);
}

TEST(DnsMessageWire, RejectsMultipleOptRecords) {
    auto wire = make_header(0x1112, 0x8180, 0, 0, 0, 2);
    append_record(wire, ".", 41, 0, {});
    append_record(wire, ".", 41, 0, {});
    EXPECT_THROW(static_cast<void>(dns_message::parse(wire)), dns_exception);
}

TEST(DnsMessageWire, ClampsHighBitTtlToZero) {
    auto wire = make_header(0x2222, 0x8180, 0, 1);
    append_record(wire, "example.com", 1, 0x80000000U, byte_vector{192, 0, 2, 1});
    const dns_message parsed = dns_message::parse(wire);
    ASSERT_EQ(parsed.answers.size(), 1U);
    EXPECT_EQ(parsed.answers[0].ttl, seconds{0});
}

TEST(DnsMessageWire, RejectsInvalidCaaTagAndAcceptsEmptyValue) {
    auto invalid = make_header(0x3333, 0x8180, 0, 1);
    append_record(invalid, "example.com", 257, 60, byte_vector{0, 1, static_cast<byte_t>('-')});
    EXPECT_THROW(static_cast<void>(dns_message::parse(invalid)), dns_exception);

    auto empty_value = make_header(0x4444, 0x8180, 0, 1);
    append_record(empty_value, "example.com", 257, 60,
                  byte_vector{0, 5, static_cast<byte_t>('i'), static_cast<byte_t>('s'), static_cast<byte_t>('s'),
                              static_cast<byte_t>('u'), static_cast<byte_t>('e')});
    const dns_message parsed = dns_message::parse(empty_value);
    ASSERT_EQ(parsed.answers.size(), 1U);
    EXPECT_EQ(parsed.answers[0].data, "0 issue ");
}

TEST(DnsMessageWire, RejectsUnsortedSvcbParameters) {
    byte_vector rdata;
    byte_writer rdata_writer(rdata);
    rdata_writer.write_be16(1);
    append_name(rdata, ".");
    rdata_writer.write_be16(3).write_be16(2).write_be16(443).write_be16(1).write_be16(1);
    append_raw(rdata, "h");
    auto wire = make_header(0x5555, 0x8180, 0, 1);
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

TEST(DnsMessageFuzz, TruncationAndByteMutationNeverCrash) {
    dns_message seed_message;
    seed_message.id = 0x5A5A;
    seed_message.add_question("fuzz.example", dns_record::A);
    seed_message.add_record(dns_section::answer,
                            dns_record("fuzz.example", dns_record::CNAME, dns_class::internet, 60, "target.example"));
    seed_message.add_record(dns_section::additional,
                            dns_record("target.example", dns_record::A, dns_class::internet, 60, "192.0.2.10"));
    seed_message.set_edns(1232, 0, true, {edns::make_padding(8)});
    const byte_vector seed = seed_message.serialize();

    for (size_t cut = 0; cut <= seed.size(); ++cut) {
        try {
            const auto parsed = dns_message::parse(string_view(reinterpret_cast<const char*>(seed.data()), cut));
            const auto wire = parsed.serialize();
            static_cast<void>(dns_message::parse(wire));
        } catch (...) {
        }
    }

    for (size_t index = 0; index < seed.size(); ++index) {
        for (const byte_t mask: {static_cast<byte_t>(0x01), static_cast<byte_t>(0x80), static_cast<byte_t>(0xFF)}) {
            byte_vector mutated = seed;
            mutated[index] ^= mask;
            try {
                const auto parsed =
                        dns_message::parse(string_view(reinterpret_cast<const char*>(mutated.data()), mutated.size()));
                const auto wire = parsed.serialize();
                static_cast<void>(dns_message::parse(wire));
            } catch (...) {
            }
        }
    }
}

TEST(DnsMessageFuzz, DeterministicRandomWireNeverCrashes) {
    uint32_t state = 0xC0A5E5u;
    const auto next = [&state]() {
        state = state * 1664525u + 1013904223u;
        return state;
    };
    for (size_t iteration = 0; iteration < 3000; ++iteration) {
        const size_t size = static_cast<size_t>(next() % 768u);
        byte_vector wire(size);
        for (auto& byte: wire) {
            byte = static_cast<byte_t>(next() >> 24);
        }
        try {
            const auto parsed =
                    dns_message::parse(string_view(reinterpret_cast<const char*>(wire.data()), wire.size()));
            const auto serialized = parsed.serialize();
            static_cast<void>(dns_message::parse(serialized));
        } catch (...) {
        }
    }
}

TEST(DnsMessageWire, SerializeRecordFromTextCoversAllTypedRecords) {
    struct case_info {
        dns_record::raw type;
        const char* text;
        const char* expected;
    };
    const string long_txt(300, 'x');
    const case_info cases[] = {
            {dns_record::AAAA, "2001:db8::1", "2001:db8::1"},
            {dns_record::NS, "ns.example", "ns.example"},
            {dns_record::CNAME, "target.example", "target.example"},
            {dns_record::PTR, "ptr.example", "ptr.example"},
            {dns_record::HINFO, "x86_64 linux", "x86_64 linux"},
            {dns_record::MX, "10 mail.example", "10 mail.example"},
            {dns_record::TXT, "hello world", "hello world"},
            {dns_record::SOA, "ns.example hostmaster.example 1 2 3 4 5", "ns.example hostmaster.example 1 2 3 4 5"},
            {dns_record::DNSKEY, "257 3 8 AQID", "257 3 8 AQID"},
            {dns_record::DS, "12345 8 2 deadbeef", "12345 8 2 deadbeef"},
            {dns_record::SIG, "1 8 2 300 200 100 1234 signer.example AQID",
             "1 8 2 300 200 100 1234 signer.example AQID"},
            {dns_record::RRSIG, "1 8 2 300 200 100 1234 signer.example AQID",
             "1 8 2 300 200 100 1234 signer.example AQID"},
            {dns_record::NSEC, "next.example 0001", "next.example 0001"},
            {dns_record::CAA, "0 issue ca.example", "0 issue ca.example"},
            {dns_record::NAPTR, "10 20 s SIP+D2U !regex! replacement.example",
             "10 20 s SIP+D2U !regex! replacement.example"},
            {dns_record::TLSA, "3 1 1 deadbeef", "3 1 1 deadbeef"},
            {dns_record::SVCB, "1 svc.example 0003000201bb", "1 svc.example 0003000201bb"},
            {dns_record::HTTPS, "1 svc.example -", "1 svc.example "},
            {dns_record::SSHFP, "1 2 deadbeef", "1 2 deadbeef"},
            {dns_record::URI, "10 20 https://example", "10 20 https://example"},
            {dns_record::NSEC3, "1 0 2 aabb ccdd 4001", "1 0 2 aabb ccdd 4001"},
            {dns_record::NSEC3PARAM, "1 0 2 aabb", "1 0 2 aabb"},
            {dns_record::TXT, long_txt.data(), long_txt.data()}};
    for (const auto& entry: cases) {
        SCOPED_TRACE(static_cast<int>(entry.type));
        dns_record record("example.com", entry.type, dns_class::internet, 60, entry.text);
        const byte_vector wire = dns_record::serialize_record(record);
        byte_vector full = make_header(0x5151, 0x8180, 0, 1);
        full.insert(full.end(), wire.begin(), wire.end());
        const dns_message parsed = dns_message::parse(full);
        ASSERT_EQ(parsed.answers.size(), 1u);
        EXPECT_EQ(parsed.answers[0].data, entry.expected);
        EXPECT_EQ(parsed.answers[0].effective_type(), static_cast<uint16_t>(entry.type));
    }
    dns_record empty_txt("example.com", dns_record::TXT, dns_class::internet, 60, "");
    const byte_vector empty_wire = dns_record::serialize_record(empty_txt);
    byte_vector empty_full = make_header(0x5152, 0x8180, 0, 1);
    empty_full.insert(empty_full.end(), empty_wire.begin(), empty_wire.end());
    const dns_message parsed_empty = dns_message::parse(empty_full);
    ASSERT_EQ(parsed_empty.answers.size(), 1u);
    EXPECT_EQ(parsed_empty.answers[0].data, "");
}

TEST(DnsMessageWire, SerializeRecordRejectsMalformedText) {
    struct bad_case {
        dns_record::raw type;
        string text;
    };
    const string too_long_tag(256, 'a');
    const string too_long_string(256, 'b');
    const string big_hex(512, 'a');
    vector<bad_case> cases;
    cases.push_back({dns_record::A, "not-an-ip"});
    cases.push_back({dns_record::A, "1.2.3.4 5.6.7.8"});
    cases.push_back({dns_record::AAAA, "not-v6"});
    cases.push_back({dns_record::AAAA, "2001:db8::1 extra"});
    cases.push_back({dns_record::NS, "a b"});
    cases.push_back({dns_record::HINFO, "only-cpu"});
    cases.push_back({dns_record::HINFO, too_long_string + " os"});
    cases.push_back({dns_record::MX, "10"});
    cases.push_back({dns_record::MX, "70000 mail.example"});
    cases.push_back({dns_record::SRV, "1 2 3"});
    cases.push_back({dns_record::SRV, "1 2 70000 target.example"});
    cases.push_back({dns_record::SOA, "m r 1 2 3 4"});
    cases.push_back({dns_record::SOA, "m r 1 2 3 4 x"});
    cases.push_back({dns_record::DNSKEY, "257 3 8"});
    cases.push_back({dns_record::DNSKEY, "257 3 8 !!!notbase64!!!"});
    cases.push_back({dns_record::DS, "1 2 3"});
    cases.push_back({dns_record::DS, "1 2 3 zzzz"});
    cases.push_back({dns_record::SIG, "1 2 3 4 5 6 7 8"});
    cases.push_back({dns_record::SIG, "1 2 3 4 5 6 7 signer.example !!!"});
    cases.push_back({dns_record::NSEC, "next.example"});
    cases.push_back({dns_record::NSEC, "next.example zzzz"});
    cases.push_back({dns_record::CAA, "0 issue"});
    cases.push_back({dns_record::CAA, "0 " + too_long_tag + " value"});
    cases.push_back({dns_record::CAA, "0 is-sue value"});
    cases.push_back({dns_record::NAPTR, "1 2 a b c"});
    cases.push_back({dns_record::NAPTR, "1 2 " + too_long_string + " b c target.example"});
    cases.push_back({dns_record::TLSA, "3 1 1"});
    cases.push_back({dns_record::TLSA, "3 1 1 zz"});
    cases.push_back({dns_record::SVCB, "1 target.example"});
    cases.push_back({dns_record::SVCB, "1 target.example zz"});
    cases.push_back({dns_record::SSHFP, "1 2"});
    cases.push_back({dns_record::SSHFP, "1 2 zz"});
    cases.push_back({dns_record::URI, "1 2"});
    cases.push_back({dns_record::NSEC3, "1 0 2 - -"});
    cases.push_back({dns_record::NSEC3, "1 0 2 " + big_hex + " - -"});
    cases.push_back({dns_record::NSEC3, "1 0 2 - " + big_hex + " -"});
    cases.push_back({dns_record::NSEC3PARAM, "1 0 2"});
    cases.push_back({dns_record::NSEC3PARAM, "1 0 2 " + big_hex});
    for (const auto& entry: cases) {
        SCOPED_TRACE(static_cast<int>(entry.type));
        dns_record record("example.com", entry.type, dns_class::internet, 60, entry.text);
        EXPECT_THROW(static_cast<void>(dns_record::serialize_record(record)), dns_exception) << entry.text.data();
    }
}

TEST(DnsMessageWire, SerializeRecordRejectsInvalidNamesTtlAndLength) {
    dns_record record("a..b", dns_record::A, dns_class::internet, 60, "192.0.2.1");
    EXPECT_THROW(static_cast<void>(dns_record::serialize_record(record)), dns_exception);
    record.name = string(64, 'a') + ".example";
    EXPECT_THROW(static_cast<void>(dns_record::serialize_record(record)), dns_exception);
    record.name = "example.com";
    record.ttl = seconds{-1};
    EXPECT_THROW(static_cast<void>(dns_record::serialize_record(record)), dns_exception);
    record.ttl = seconds{static_cast<int64_t>(0x100000000LL)};
    EXPECT_THROW(static_cast<void>(dns_record::serialize_record(record)), dns_exception);
    record.ttl = seconds{60};
    record.rdata = byte_vector(65536, 0x00);
    EXPECT_THROW(static_cast<void>(dns_record::serialize_record(record)), dns_exception);
    record.rdata.clear();
    string too_long_name;
    for (int label = 0; label < 4; ++label) {
        if (!too_long_name.empty()) {
            too_long_name.push_back('.');
        }
        too_long_name += string(63, 'a');
    }
    record.name = too_long_name;
    EXPECT_THROW(static_cast<void>(dns_record::serialize_record(record)), dns_exception);
}

TEST(DnsMessageWire, ParseRejectsMalformedTypedRecords) {
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 28, 60, byte_vector(4, 0)))),
                 dns_exception);
    byte_vector trailing_domain = encode_name("target.example");
    trailing_domain.push_back(0);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 5, 60, trailing_domain))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 15, 60, byte_vector{0}))),
                 dns_exception);
    byte_vector trailing_mx;
    byte_writer mx_writer(trailing_mx);
    mx_writer.write_be16(10);
    const byte_vector mail = encode_name("mail.example");
    mx_writer.write_bytes(mail).write_u8(0);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 15, 60, trailing_mx))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 33, 60, byte_vector(6, 0)))),
                 dns_exception);
    byte_vector trailing_srv(6, 0);
    const byte_vector srv_name = encode_name("target.example");
    trailing_srv.insert(trailing_srv.end(), srv_name.begin(), srv_name.end());
    trailing_srv.push_back(0);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 33, 60, trailing_srv))),
                 dns_exception);
    byte_vector short_soa{0, 0};
    short_soa.resize(21, 0);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 6, 60, short_soa))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 48, 60, byte_vector(3, 0)))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 43, 60, byte_vector(3, 0)))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 46, 60, byte_vector(17, 0)))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 24, 60, byte_vector(17, 0)))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 257, 60, byte_vector{0}))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 257, 60, byte_vector{0, 0}))),
                 dns_exception);
    EXPECT_THROW(
            static_cast<void>(dns_message::parse(message_with_record("example.com", 257, 60, byte_vector{0, 5, 'a'}))),
            dns_exception);
    byte_vector bad_caa_tag{0, 1, '-'};
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 257, 60, bad_caa_tag))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 35, 60, byte_vector(3, 0)))),
                 dns_exception);
    byte_vector bad_naptr;
    byte_writer naptr_writer(bad_naptr);
    naptr_writer.write_be16(1).write_be16(2).write_u8(5).write_u8('a');
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 35, 60, bad_naptr))),
                 dns_exception);
    byte_vector trailing_naptr;
    byte_writer trailing_naptr_writer(trailing_naptr);
    trailing_naptr_writer.write_be16(1).write_be16(2).write_u8(0).write_u8(0).write_u8(0).write_u8(0).write_u8(0);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 35, 60, trailing_naptr))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 52, 60, byte_vector(2, 0)))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 64, 60, byte_vector{0, 1}))),
                 dns_exception);
    byte_vector params;
    byte_writer param_writer(params);
    param_writer.write_be16(3).write_be16(2).write_be16(443);
    param_writer.write_be16(1).write_be16(1).write_u8('h');
    byte_vector bad_svcb;
    byte_writer svcb_writer(bad_svcb);
    svcb_writer.write_be16(1).write_u8(0);
    svcb_writer.write_bytes(params);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 64, 60, bad_svcb))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 13, 60, byte_vector{5, 'a'}))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 44, 60, byte_vector{1}))),
                 dns_exception);
    EXPECT_THROW(
            static_cast<void>(dns_message::parse(message_with_record("example.com", 256, 60, byte_vector{0, 1, 0}))),
            dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 50, 60, byte_vector(4, 0)))),
                 dns_exception);
    byte_vector nsec3_bad_salt{1, 0, 0, 2, 5, 0};
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 50, 60, nsec3_bad_salt))),
                 dns_exception);
    byte_vector nsec3_missing_next{1, 0, 0, 2, 0};
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 50, 60, nsec3_missing_next))),
                 dns_exception);
    byte_vector nsec3_bad_next{1, 0, 0, 2, 0, 5, 0};
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 50, 60, nsec3_bad_next))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(message_with_record("example.com", 51, 60, byte_vector(4, 0)))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(
                         dns_message::parse(message_with_record("example.com", 51, 60, byte_vector{1, 0, 0, 2, 5, 0}))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(
                         message_with_record("example.com", 51, 60, byte_vector{1, 0, 0, 2, 1, 0, 0}))),
                 dns_exception);
}

TEST(DnsMessageWire, ParseOptionsAndSerializeValidation) {
    dns_message message;
    message.id = 5;
    message.add_question("example.com", dns_record::A);
    dns_parse_options options;
    options.check_id = 6;
    EXPECT_THROW(static_cast<void>(dns_message::parse(message.serialize(), options)), dns_exception);
    options.check_id = 5;
    options.expected_question = "other.example";
    EXPECT_THROW(static_cast<void>(dns_message::parse(message.serialize(), options)), dns_exception);
    options.expected_question = "example.com.";
    EXPECT_NO_THROW(dns_message::parse(message.serialize(), options));
    dns_message no_question;
    dns_parse_options expected_only;
    expected_only.expected_question = "example.com";
    EXPECT_THROW(static_cast<void>(dns_message::parse(no_question.serialize(), expected_only)), dns_exception);

    dns_message bad_rcode;
    bad_rcode.rcode = static_cast<dns_response>(0x20);
    EXPECT_THROW(static_cast<void>(bad_rcode.serialize()), dns_exception);
    dns_message bad_opcode;
    bad_opcode.opcode = static_cast<dns_opcode>(0x20);
    EXPECT_THROW(static_cast<void>(bad_opcode.serialize()), dns_exception);

    dns_message edns;
    edns.set_edns(100, 0, false, {});
    const dns_message clamped_low = dns_message::parse(edns.serialize());
    EXPECT_TRUE(clamped_low.edns_present);
    EXPECT_EQ(clamped_low.edns_udp_payload, 512u);
    edns.set_edns(9999, 0, true, {edns::make_padding(4)});
    const dns_message clamped_high = dns_message::parse(edns.serialize());
    EXPECT_EQ(clamped_high.edns_udp_payload, 4096u);
    EXPECT_TRUE(clamped_high.edns_do);
    ASSERT_EQ(clamped_high.edns_options.size(), 1u);
    EXPECT_FALSE(edns.find_opt().has_value() == false);
    const optional<dns_record> opt = edns.find_opt();
    ASSERT_TRUE(opt.has_value());
    EXPECT_EQ(opt->effective_type(), edns::opt_type);
    dns_message no_edns;
    EXPECT_FALSE(no_edns.find_opt().has_value());
    dns_message default_payload;
    default_payload.set_edns(0, 0, false, {});
    const optional<dns_record> default_opt = default_payload.find_opt();
    ASSERT_TRUE(default_opt.has_value());
    EXPECT_EQ(static_cast<uint16_t>(default_opt->class_type), edns::default_udp_payload);

    dns_record opt_record;
    opt_record.name = "";
    opt_record.type = dns_record::RAW_RR;
    opt_record.wire_type = edns::opt_type;
    opt_record.class_type = static_cast<dns_class>(1232);
    opt_record.ttl = seconds{0};
    edns.add_record(dns_section::additional, opt_record);
    const byte_vector edns_wire = edns.serialize();
    const dns_message parsed_edns = dns_message::parse(edns_wire);
    EXPECT_TRUE(parsed_edns.additionals.empty());
    EXPECT_TRUE(parsed_edns.edns_present);

    dns_message huge_options;
    dns_edns_option huge;
    huge.code = edns::padding;
    huge.data.assign(65532, 0);
    huge_options.set_edns(1232, 0, false, vector<dns_edns_option>{huge});
    EXPECT_THROW(static_cast<void>(huge_options.serialize()), dns_exception);

    dns_message bad_section;
    EXPECT_THROW(bad_section.add_record(static_cast<dns_section>(99), dns_record()), dns_exception);

    dns_message parse_errors;
    byte_vector answer_opt = make_header(1, 0x8180, 0, 1);
    append_opt_record(answer_opt, 1232, 0, 0, false);
    EXPECT_THROW(static_cast<void>(dns_message::parse(answer_opt)), dns_exception);
    byte_vector opt_non_root = make_header(1, 0x8180, 0, 0, 0, 1);
    append_name(opt_non_root, "example.com");
    byte_writer non_root_writer(opt_non_root);
    non_root_writer.write_be16(41).write_be16(1232).write_be32(0).write_be16(0);
    EXPECT_THROW(static_cast<void>(dns_message::parse(opt_non_root)), dns_exception);
    byte_vector opt_bad_type = make_header(1, 0x8180, 0, 0, 0, 1);
    opt_bad_type.push_back(0);
    byte_writer bad_type_writer(opt_bad_type);
    bad_type_writer.write_be16(1).write_be16(1232).write_be32(0).write_be16(0);
    EXPECT_THROW(static_cast<void>(dns_message::parse(opt_bad_type)), dns_exception);
    byte_vector opt_truncated_option = make_header(1, 0x8180, 0, 0, 0, 1);
    opt_truncated_option.push_back(0);
    byte_writer truncated_option_writer(opt_truncated_option);
    truncated_option_writer.write_be16(41).write_be16(1232).write_be32(0).write_be16(2).write_bytes(byte_vector{0, 12});
    EXPECT_THROW(static_cast<void>(dns_message::parse(opt_truncated_option)), dns_exception);
    byte_vector opt_option_overrun = make_header(1, 0x8180, 0, 0, 0, 1);
    opt_option_overrun.push_back(0);
    byte_writer overrun_writer(opt_option_overrun);
    overrun_writer.write_be16(41).write_be16(1232).write_be32(0).write_be16(5);
    overrun_writer.write_be16(12).write_be16(9).write_u8(0);
    EXPECT_THROW(static_cast<void>(dns_message::parse(opt_option_overrun)), dns_exception);
    byte_vector opt_rdata_overrun = make_header(1, 0x8180, 0, 0, 0, 1);
    opt_rdata_overrun.push_back(0);
    byte_writer rdata_overrun_writer(opt_rdata_overrun);
    rdata_overrun_writer.write_be16(41).write_be16(1232).write_be32(0).write_be16(100);
    EXPECT_THROW(static_cast<void>(dns_message::parse(opt_rdata_overrun)), dns_exception);
    byte_vector additional_truncated = make_header(1, 0x8180, 0, 0, 0, 1);
    additional_truncated.push_back(0);
    EXPECT_THROW(static_cast<void>(dns_message::parse(additional_truncated)), dns_exception);
}

TEST(DnsEdnsOptions, ConstructsIpv6SubnetAndValidatesCookieAndPadding) {
    const dns_edns_option v6 = edns::make_client_subnet("2001:db8::1", 64);
    EXPECT_EQ(v6.code, edns::client_subnet);
    ASSERT_EQ(v6.data.size(), 12u);
    EXPECT_EQ(v6.data[0], 0);
    EXPECT_EQ(v6.data[1], 2);
    EXPECT_EQ(v6.data[2], 64);
    EXPECT_EQ(v6.data[3], 0);
    const dns_edns_option v6_masked = edns::make_client_subnet("2001:db8:0:ff::", 63);
    EXPECT_EQ(v6_masked.data.size(), 12u);
    EXPECT_EQ(v6_masked.data[11], 0xFE);
    EXPECT_THROW(static_cast<void>(edns::make_client_subnet("2001:db8::1", 129)), dns_exception);
    EXPECT_THROW(static_cast<void>(edns::make_client_subnet("2001:db8::zz", 64)), dns_exception);
    EXPECT_THROW(static_cast<void>(edns::make_client_subnet("192.0.2.1", 33)), dns_exception);
    EXPECT_THROW(static_cast<void>(edns::make_client_subnet("not-an-ip", 24)), dns_exception);
    const dns_edns_option v4_zero = edns::make_client_subnet("192.0.2.1", 0);
    EXPECT_EQ(v4_zero.data.size(), 4u);
    const dns_edns_option v4_partial = edns::make_client_subnet("192.0.255.1", 21);
    EXPECT_EQ(v4_partial.data.size(), 7u);
    EXPECT_EQ(v4_partial.data.back(), 0xF8);

    const byte_vector client_cookie{1, 2, 3, 4, 5, 6, 7, 8};
    const dns_edns_option cookie = edns::make_cookie(client_cookie);
    EXPECT_EQ(cookie.code, edns::cookie);
    EXPECT_EQ(cookie.data.size(), 8u);
    EXPECT_THROW(static_cast<void>(edns::make_cookie(byte_vector(7, 0))), dns_exception);
    EXPECT_THROW(static_cast<void>(edns::make_cookie(client_cookie, byte_vector(7, 0))), dns_exception);
    EXPECT_THROW(static_cast<void>(edns::make_cookie(client_cookie, byte_vector(33, 0))), dns_exception);
    const dns_edns_option padding = edns::make_padding(12);
    EXPECT_EQ(padding.code, edns::padding);
    EXPECT_EQ(padding.data.size(), 12u);
}

TEST(DnsTypedRecords, RejectsMalformedRdataAndRawRecordFallback) {
    EXPECT_THROW(
            static_cast<void>(records::parse_hinfo(make_record_with_rdata(dns_record::HINFO, byte_vector{1, 'a'}))),
            dns_exception);
    EXPECT_THROW(
            static_cast<void>(records::parse_hinfo(make_record_with_rdata(dns_record::HINFO, byte_vector{5, 'a'}))),
            dns_exception);
    byte_vector trailing_hinfo{1, 'a', 1, 'b', 'x'};
    EXPECT_THROW(static_cast<void>(records::parse_hinfo(make_record_with_rdata(dns_record::HINFO, trailing_hinfo))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(records::parse_sshfp(make_record_with_rdata(dns_record::SSHFP, byte_vector{1}))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(records::parse_uri(make_record_with_rdata(dns_record::URI, byte_vector{1, 2, 3}))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(records::parse_nsec3(make_record_with_rdata(dns_record::NSEC3, byte_vector(4, 0)))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(records::parse_nsec3(
                         make_record_with_rdata(dns_record::NSEC3, byte_vector{1, 0, 0, 2, 5, 0}))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(
                         records::parse_nsec3(make_record_with_rdata(dns_record::NSEC3, byte_vector{1, 0, 0, 2, 0}))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(records::parse_nsec3(
                         make_record_with_rdata(dns_record::NSEC3, byte_vector{1, 0, 0, 2, 0, 5, 0}))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(
                         records::parse_nsec3param(make_record_with_rdata(dns_record::NSEC3PARAM, byte_vector(4, 0)))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(records::parse_nsec3param(
                         make_record_with_rdata(dns_record::NSEC3PARAM, byte_vector{1, 0, 0, 2, 5, 0}))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(records::parse_nsec3param(
                         make_record_with_rdata(dns_record::NSEC3PARAM, byte_vector{1, 0, 0, 2, 1, 0, 0}))),
                 dns_exception);
    EXPECT_THROW(static_cast<void>(records::parse_sig(make_record_with_rdata(dns_record::SIG, byte_vector(17, 0)))),
                 dns_exception);

    const dns_record raw =
            dns_record::raw_record("host.example", 1, dns_class::internet, seconds{60}, byte_vector{192, 0, 2, 9});
    EXPECT_EQ(raw.data, "192.0.2.9");
    EXPECT_EQ(raw.effective_type(), 1u);
    const dns_record empty = dns_record::raw_record("host.example", 1, dns_class::internet, seconds{60}, byte_vector());
    EXPECT_TRUE(empty.data.empty());
    const dns_record fallback =
            dns_record::raw_record("host.example", 1, dns_class::internet, seconds{60}, byte_vector{1, 2});
    EXPECT_EQ(fallback.data, "0102");
    const dns_record unknown =
            dns_record::raw_record("host.example", 9999, dns_class::internet, seconds{60}, byte_vector{0xAA, 0xBB});
    EXPECT_EQ(unknown.data, "aabb");
}

TEST(DnsMessageWire, CanonicalizesRdataNamesToLowercase) {
    const byte_vector wire = message_with_record("alias.example", static_cast<uint16_t>(dns_record::CNAME), 60,
                                                 encode_name("AZ.example"));
    const dns_message parsed = dns_message::parse(wire);
    ASSERT_EQ(parsed.answers.size(), 1u);
    EXPECT_EQ(parsed.answers[0].data, "AZ.example");
    EXPECT_EQ(parsed.answers[0].rdata, encode_name("az.example"));
}

TEST(DnsMessageWire, SerializeTextIgnoresTrailingWhitespace) {
    const dns_record record("example.com", dns_record::A, dns_class::internet, 60, "192.0.2.1 ");
    const dns_message parsed = parse_record_message(record, 0x6001);
    ASSERT_EQ(parsed.answers.size(), 1u);
    EXPECT_EQ(parsed.answers[0].data, "192.0.2.1");
}

TEST(DnsMessageWire, SerializeTextAcceptsDigitNineAndMaximumPreference) {
    const dns_record lowest("example.com", dns_record::MX, dns_class::internet, 60, "9 mail.example");
    const dns_message parsed_lowest = parse_record_message(lowest, 0x6002);
    ASSERT_EQ(parsed_lowest.answers.size(), 1u);
    EXPECT_EQ(parsed_lowest.answers[0].data, "9 mail.example");

    const dns_record highest("example.com", dns_record::MX, dns_class::internet, 60, "65535 mail.example");
    const dns_message parsed_highest = parse_record_message(highest, 0x6003);
    ASSERT_EQ(parsed_highest.answers.size(), 1u);
    EXPECT_EQ(parsed_highest.answers[0].data, "65535 mail.example");
}

TEST(DnsMessageWire, SerializeTextAcceptsMaximumCharStringLength) {
    const string cpu(255, 'a');
    const dns_record record("host.example", dns_record::HINFO, dns_class::internet, 60, cpu + " linux");
    const dns_message parsed = parse_record_message(record, 0x6004);
    ASSERT_EQ(parsed.answers.size(), 1u);
    EXPECT_EQ(parsed.answers[0].data, cpu + " linux");
}

TEST(DnsMessageWire, RejectsDuplicateSvcbParameterKeys) {
    byte_vector params;
    byte_writer params_writer(params);
    params_writer.write_be16(3).write_be16(2).write_be16(443);
    params_writer.write_be16(3).write_be16(2).write_be16(443);

    byte_vector rdata;
    byte_writer rdata_writer(rdata);
    rdata_writer.write_be16(1).write_u8(0).write_bytes(params);
    const byte_vector wire = message_with_record("example.com", static_cast<uint16_t>(dns_record::SVCB), 60, rdata);
    EXPECT_THROW(static_cast<void>(dns_message::parse(wire)), dns_exception);
}

TEST(DnsMessageWire, AcceptsValidSvcbMandatoryParameters) {
    byte_vector params;
    byte_writer params_writer(params);
    params_writer.write_be16(0).write_be16(2).write_be16(3);
    params_writer.write_be16(1).write_be16(1).write_u8('h');

    byte_vector rdata;
    byte_writer rdata_writer(rdata);
    rdata_writer.write_be16(1).write_u8(0).write_bytes(params);
    const dns_message parsed =
            dns_message::parse(message_with_record("example.com", static_cast<uint16_t>(dns_record::SVCB), 60, rdata));
    ASSERT_EQ(parsed.answers.size(), 1u);
    EXPECT_EQ(parsed.answers[0].data, "1 . 0000000200030001000168");
}

TEST(DnsMessageWire, ParsesMinimalLengthRecords) {
    {
        const dns_message parsed = dns_message::parse(
                message_with_record("example.com", static_cast<uint16_t>(dns_record::MX), 60, byte_vector{0, 10, 0}));
        ASSERT_EQ(parsed.answers.size(), 1u);
        EXPECT_EQ(parsed.answers[0].data, "10 .");
    }
    {
        const dns_message parsed = dns_message::parse(message_with_record(
                "example.com", static_cast<uint16_t>(dns_record::SRV), 60, byte_vector{0, 1, 0, 2, 0, 3, 0}));
        ASSERT_EQ(parsed.answers.size(), 1u);
        EXPECT_EQ(parsed.answers[0].data, "1 2 3 .");
    }
    {
        const dns_message parsed = dns_message::parse(message_with_record(
                "example.com", static_cast<uint16_t>(dns_record::DNSKEY), 60, byte_vector{1, 0, 3, 8}));
        ASSERT_EQ(parsed.answers.size(), 1u);
        EXPECT_EQ(parsed.answers[0].data, "256 3 8 ");
    }
    {
        const dns_message parsed = dns_message::parse(
                message_with_record("example.com", static_cast<uint16_t>(dns_record::DS), 60, byte_vector{0, 1, 8, 2}));
        ASSERT_EQ(parsed.answers.size(), 1u);
        EXPECT_EQ(parsed.answers[0].data, "1 8 2 ");
    }
    {
        const dns_message parsed = dns_message::parse(
                message_with_record("example.com", static_cast<uint16_t>(dns_record::NSEC), 60, byte_vector{0}));
        ASSERT_EQ(parsed.answers.size(), 1u);
        EXPECT_EQ(parsed.answers[0].data, ". ");
    }
    {
        const dns_message parsed = dns_message::parse(
                message_with_record("example.com", static_cast<uint16_t>(dns_record::TLSA), 60, byte_vector{3, 1, 1}));
        ASSERT_EQ(parsed.answers.size(), 1u);
        EXPECT_EQ(parsed.answers[0].data, "3 1 1 ");
    }
    {
        const dns_message parsed = dns_message::parse(
                message_with_record("example.com", static_cast<uint16_t>(dns_record::SVCB), 60, byte_vector{0, 1, 0}));
        ASSERT_EQ(parsed.answers.size(), 1u);
        EXPECT_EQ(parsed.answers[0].data, "1 . ");
    }
}

TEST(DnsMessageWire, AcceptsMaximumPositiveTtl) {
    byte_vector wire = make_header(0x7001, 0x8180, 0, 1);
    append_record(wire, "example.com", static_cast<uint16_t>(dns_record::A), 0x7FFFFFFFU, byte_vector{192, 0, 2, 1});
    const dns_message parsed = dns_message::parse(wire);
    ASSERT_EQ(parsed.answers.size(), 1u);
    EXPECT_EQ(parsed.answers[0].ttl, seconds{0x7FFFFFFF});
}

TEST(DnsMessageWire, AcceptsZeroLengthEdnsOption) {
    byte_vector wire = make_header(0x7002, 0x8180, 0, 0, 0, 1);
    byte_writer writer(wire);
    writer.write_u8(0)
            .write_be16(edns::opt_type)
            .write_be16(1232)
            .write_be32(0)
            .write_be16(4)
            .write_be16(edns::padding)
            .write_be16(0);
    const dns_message parsed = dns_message::parse(wire);
    EXPECT_TRUE(parsed.edns_present);
    ASSERT_EQ(parsed.edns_options.size(), 1u);
    EXPECT_EQ(parsed.edns_options[0].code, edns::padding);
    EXPECT_TRUE(parsed.edns_options[0].data.empty());
}

TEST(DnsMessageWire, SerializeTextAcceptsMaximumFieldLengths) {
    const string tag(255, 'a');
    const dns_record caa("example.com", dns_record::CAA, dns_class::internet, 60, "0 " + tag + " value");
    const dns_message parsed_caa = parse_record_message(caa, 0x7101);
    ASSERT_EQ(parsed_caa.answers.size(), 1u);
    EXPECT_EQ(parsed_caa.answers[0].data, "0 " + tag + " value");

    const string digest_hex(510, 'a');
    const dns_record nsec3_salt("example.com", dns_record::NSEC3, dns_class::internet, 60,
                                "1 0 2 " + digest_hex + " - -");
    const dns_message parsed_salt = parse_record_message(nsec3_salt, 0x7102);
    ASSERT_EQ(parsed_salt.answers.size(), 1u);
    EXPECT_EQ(parsed_salt.answers[0].data, "1 0 2 " + digest_hex + "  -");

    const dns_record nsec3_next("example.com", dns_record::NSEC3, dns_class::internet, 60,
                                "1 0 2 - " + digest_hex + " -");
    const dns_message parsed_next = parse_record_message(nsec3_next, 0x7103);
    ASSERT_EQ(parsed_next.answers.size(), 1u);
    EXPECT_EQ(parsed_next.answers[0].data, "1 0 2 - " + digest_hex + " -");

    const dns_record nsec3param("example.com", dns_record::NSEC3PARAM, dns_class::internet, 60, "1 0 2 " + digest_hex);
    const dns_message parsed_param = parse_record_message(nsec3param, 0x7104);
    ASSERT_EQ(parsed_param.answers.size(), 1u);
    EXPECT_EQ(parsed_param.answers[0].data, "1 0 2 " + digest_hex);
}

TEST(DnsMessageWire, ParsesMinimalTypedRawRecords) {
    const dns_record sshfp = dns_record::raw_record("host.example", dns_record::SSHFP, dns_class::internet, seconds{60},
                                                    byte_vector{1, 2});
    EXPECT_EQ(sshfp.data, "1 2 ");
    const records::sshfp sshfp_value = records::parse_sshfp(sshfp);
    EXPECT_EQ(sshfp_value.algorithm, 1);
    EXPECT_EQ(sshfp_value.fingerprint_type, 2);
    EXPECT_TRUE(sshfp_value.fingerprint.empty());

    const dns_record uri = dns_record::raw_record("host.example", dns_record::URI, dns_class::internet, seconds{60},
                                                  byte_vector{0, 10, 0, 20});
    EXPECT_EQ(uri.data, "10 20 ");
    const records::uri uri_value = records::parse_uri(uri);
    EXPECT_EQ(uri_value.priority, 10);
    EXPECT_EQ(uri_value.weight, 20);
    EXPECT_TRUE(uri_value.target.empty());

    const dns_record nsec3param = dns_record::raw_record("example.com", dns_record::NSEC3PARAM, dns_class::internet,
                                                         seconds{60}, byte_vector{1, 0, 0, 5, 0});
    EXPECT_EQ(nsec3param.data, "1 0 5 -");
    const records::nsec3param param_value = records::parse_nsec3param(nsec3param);
    EXPECT_EQ(param_value.hash_algorithm, 1);
    EXPECT_EQ(param_value.iterations, 5);
    EXPECT_TRUE(param_value.salt.empty());
}

TEST(DnsMessageWire, SerializeRecordAcceptsMaximumRdataAndTtl) {
    dns_record record("example.com", dns_record::A, dns_class::internet, 60, "192.0.2.1");
    record.rdata.assign(65535, 0xAB);
    const size_t name_size = encode_name("example.com").size();
    const byte_vector wire = dns_record::serialize_record(record);
    EXPECT_EQ(wire.size(), name_size + 10 + 65535);
    EXPECT_EQ(wire.back(), 0xAB);
    EXPECT_EQ(endian::read_be16(&wire[name_size + 8]), 65535u);

    record.rdata.assign(4, 0);
    record.ttl = seconds{static_cast<int64_t>(0xFFFFFFFFLL)};
    const byte_vector ttl_wire = dns_record::serialize_record(record);
    EXPECT_EQ(endian::read_be32(&ttl_wire[name_size + 4]), 0xFFFFFFFFu);
}

TEST(DnsMessageWire, ParsesHeaderOnlyMessage) {
    const byte_vector wire = make_header(0x7201, 0x8180);
    const dns_message parsed = dns_message::parse(wire);
    EXPECT_EQ(parsed.id, 0x7201);
    EXPECT_TRUE(parsed.qr);
    EXPECT_TRUE(parsed.rd);
    EXPECT_TRUE(parsed.ra);
    EXPECT_TRUE(parsed.questions.empty());
    EXPECT_TRUE(parsed.answers.empty());
}

TEST(DnsMessageWire, SerializesMaximumRcodeAndOpcode) {
    dns_message rcode_message;
    rcode_message.id = 0x7301;
    rcode_message.rcode = static_cast<dns_response>(0x0F);
    const dns_message parsed_rcode = dns_message::parse(rcode_message.serialize());
    EXPECT_EQ(static_cast<uint8_t>(parsed_rcode.rcode), 0x0F);

    dns_message opcode_message;
    opcode_message.id = 0x7302;
    opcode_message.opcode = static_cast<dns_opcode>(0x0F);
    const dns_message parsed_opcode = dns_message::parse(opcode_message.serialize());
    EXPECT_EQ(static_cast<uint8_t>(parsed_opcode.opcode), 0x0F);
}

TEST(DnsEdnsOptions, AcceptsMaximumPrefixAndServerCookieLengths) {
    const dns_edns_option v6 = edns::make_client_subnet("2001:db8::1", 128);
    ASSERT_EQ(v6.data.size(), 20u);
    EXPECT_EQ(v6.data[2], 128u);
    EXPECT_EQ(v6.data[19], 1u);

    const dns_edns_option v4 = edns::make_client_subnet("192.0.2.1", 32);
    ASSERT_EQ(v4.data.size(), 8u);
    EXPECT_EQ(v4.data[7], 1u);

    const byte_vector client{1, 2, 3, 4, 5, 6, 7, 8};
    const dns_edns_option cookie = edns::make_cookie(client, byte_vector(32, 0));
    EXPECT_EQ(cookie.code, edns::cookie);
    EXPECT_EQ(cookie.data.size(), 40u);
}

TEST(DnsMessageWire, RejectsUnterminatedNamesAtRdataBoundary) {
    const byte_vector svcb_rdata{0x00, 0x01, 0x01, 'a'};
    {
        byte_vector wire = message_with_record("example.com", static_cast<uint16_t>(dns_record::SVCB), 60, svcb_rdata);
        wire.push_back(0x00);
        EXPECT_THROW(static_cast<void>(dns_message::parse(wire)), dns_exception);
    }
    {
        byte_vector wire = message_with_record("example.com", static_cast<uint16_t>(dns_record::HTTPS), 60, svcb_rdata);
        wire.push_back(0x00);
        EXPECT_THROW(static_cast<void>(dns_message::parse(wire)), dns_exception);
    }
    const byte_vector sig_rdata = make_sig_rdata(byte_vector{}, byte_vector{});
    {
        byte_vector wire = message_with_record("example.com", static_cast<uint16_t>(dns_record::SIG), 60, sig_rdata);
        wire.push_back(0x00);
        EXPECT_THROW(static_cast<void>(dns_message::parse(wire)), dns_exception);
    }
    {
        byte_vector wire = message_with_record("example.com", static_cast<uint16_t>(dns_record::RRSIG), 60, sig_rdata);
        wire.push_back(0x00);
        EXPECT_THROW(static_cast<void>(dns_message::parse(wire)), dns_exception);
    }
}

TEST(DnsMessageWire, AcceptsNamesEndingAtRdataBoundary) {
    {
        const dns_message parsed = dns_message::parse(message_with_record(
                "example.com", static_cast<uint16_t>(dns_record::SVCB), 60, byte_vector{0x00, 0x01, 0x00}));
        ASSERT_EQ(parsed.answers.size(), 1u);
        EXPECT_EQ(parsed.answers[0].data, "1 . ");
    }
    {
        const dns_message parsed = dns_message::parse(message_with_record(
                "example.com", static_cast<uint16_t>(dns_record::HTTPS), 60, byte_vector{0x00, 0x01, 0x00}));
        ASSERT_EQ(parsed.answers.size(), 1u);
        EXPECT_EQ(parsed.answers[0].data, "1 . ");
    }
    {
        const byte_vector signer = encode_name("signer.example");
        const byte_vector rdata = make_sig_rdata(signer, byte_vector{});
        const dns_message parsed = dns_message::parse(
                message_with_record("example.com", static_cast<uint16_t>(dns_record::RRSIG), 60, rdata));
        ASSERT_EQ(parsed.answers.size(), 1u);
        EXPECT_EQ(parsed.answers[0].data, "1 8 2 300 1700000000 1690000000 1234 signer.example ");
        EXPECT_EQ(parsed.answers[0].rdata, rdata);
    }
    {
        byte_vector wire = make_header(0x6005, 0x8180, 1, 1);
        append_question(wire, "svc.example.com", static_cast<uint16_t>(dns_record::SVCB));
        byte_writer writer(wire);
        writer.write_u8(0xC0)
                .write_u8(0x0C)
                .write_be16(static_cast<uint16_t>(dns_record::SVCB))
                .write_be16(1)
                .write_be32(60)
                .write_be16(4);
        writer.write_be16(1).write_u8(0xC0).write_u8(0x0C);
        const dns_message parsed = dns_message::parse(wire);
        ASSERT_EQ(parsed.answers.size(), 1u);
        EXPECT_EQ(parsed.answers[0].data, "1 svc.example.com ");
    }
}
