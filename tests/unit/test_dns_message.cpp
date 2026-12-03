#include <NeForce/core/memory/endian.hpp>
#include <NeForce/network/dns/dns_message.hpp>
#include <gtest/gtest.h>

using namespace neforce;
using namespace neforce::dns;

namespace {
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

    byte_vector make_header(const uint16_t id, const uint16_t flags, const uint16_t qdcount = 0,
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

    byte_vector encode_name(const string& name) {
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

    void append_name(byte_vector& out, const string& name) {
        const auto encoded = encode_name(name);
        out.insert(out.end(), encoded.begin(), encoded.end());
    }

    void append_question(byte_vector& out, const string& name, const uint16_t type, const uint16_t qclass = 1) {
        append_name(out, name);
        write_u16(out, type);
        write_u16(out, qclass);
    }

    void append_record(byte_vector& out, const string& name, const uint16_t type, const uint32_t ttl,
                       const byte_vector& rdata, const uint16_t qclass = 1) {
        append_name(out, name);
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
    byte_vector wire = make_header(0x2002, 0x8180, 1, 1);
    append_question(wire, "example.com", dns_record::MX);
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
    byte_vector wire = make_header(0x3002, 0x8180, 1, 0, 0, 1);
    append_question(wire, "example.com", dns_record::A);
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
    write_u16(bad_rdata, dns_record::A);
    write_u16(bad_rdata, 1);
    write_u32(bad_rdata, 60);
    write_u16(bad_rdata, 4);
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
        write_u16(wire, edns::opt_type);
        write_u16(wire, 1232);
        write_u32(wire, 0);
        write_u16(wire, 0);
        EXPECT_THROW(dns_message::parse(wire), dns_exception);
    }
    {
        byte_vector wire = make_header(1, 0x8000, 0, 0, 0, 2);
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
        byte_vector wire = make_header(1, 0x8000, 0, 0, 0, 1);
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
    write_u16(rdata, 1);
    append_name(rdata, ".");
    write_u16(rdata, 3);
    write_u16(rdata, 2);
    write_u16(rdata, 443);
    write_u16(rdata, 1);
    write_u16(rdata, 1);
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
