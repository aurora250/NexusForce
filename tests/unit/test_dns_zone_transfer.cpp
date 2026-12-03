#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/dns/dns_zone_transfer.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_server.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include "../helper/utils.hpp"
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;

namespace {
    struct mock_query {
        byte_vector raw;
        uint16_t id{0};
        byte_vector question;
    };

    using zone_responder = function<vector<byte_vector>(const mock_query&)>;

    void put_u16_be(byte_vector& data, const uint16_t value) {
        const size_t offset = data.size();
        data.resize(offset + 2);
        endian::write_be16(data.data() + offset, value);
    }

    void put_u32_be(byte_vector& data, const uint32_t value) {
        const size_t offset = data.size();
        data.resize(offset + 4);
        endian::write_be32(data.data() + offset, value);
    }

    byte_vector encode_name(const string& name) {
        byte_vector encoded;
        size_t start = 0;
        while (start < name.size()) {
            auto position = name.find('.', start);
            if (position == string::npos) {
                position = name.size();
            }
            encoded.push_back(static_cast<byte_t>(position - start));
            encoded.insert(encoded.end(), name.begin() + start, name.begin() + position);
            start = position + 1;
        }
        encoded.push_back(0);
        return encoded;
    }

    string decode_name(const byte_vector& data, size_t& offset) {
        string name;
        while (offset < data.size()) {
            const size_t length = data[offset++];
            if (length == 0) {
                break;
            }
            if (!name.empty()) {
                name += '.';
            }
            name.append(reinterpret_cast<const char*>(&data[offset]), length);
            offset += length;
        }
        return name;
    }

    byte_vector make_a_rdata(const string& address) {
        byte_vector rdata;
        uint32_t octet = 0;
        for (const char chr: address) {
            if (chr == '.') {
                rdata.push_back(static_cast<byte_t>(octet));
                octet = 0;
                continue;
            }
            octet = octet * 10 + static_cast<uint32_t>(chr - '0');
        }
        rdata.push_back(static_cast<byte_t>(octet));
        return rdata;
    }

    byte_vector make_soa_rdata(const string& mname, const string& rname, const uint32_t serial) {
        byte_vector rdata = encode_name(mname);
        const auto encoded_rname = encode_name(rname);
        rdata.insert(rdata.end(), encoded_rname.begin(), encoded_rname.end());
        put_u32_be(rdata, serial);
        put_u32_be(rdata, 3600);
        put_u32_be(rdata, 600);
        put_u32_be(rdata, 86400);
        put_u32_be(rdata, 300);
        return rdata;
    }

    byte_vector make_rr(const string& name, const uint16_t type, const byte_vector& rdata, const uint32_t ttl = 3600) {
        byte_vector rr = encode_name(name);
        put_u16_be(rr, type);
        put_u16_be(rr, static_cast<uint16_t>(dns_class::internet));
        put_u32_be(rr, ttl);
        put_u16_be(rr, static_cast<uint16_t>(rdata.size()));
        rr.insert(rr.end(), rdata.begin(), rdata.end());
        return rr;
    }

    byte_vector make_question(const string& name, const uint16_t type) {
        byte_vector question = encode_name(name);
        put_u16_be(question, type);
        put_u16_be(question, static_cast<uint16_t>(dns_class::internet));
        return question;
    }

    byte_vector extract_question(const byte_vector& query) {
        if (query.size() < sizeof(dns_header)) {
            return {};
        }
        size_t offset = sizeof(dns_header);
        while (offset < query.size()) {
            const size_t length = query[offset];
            if (length == 0) {
                ++offset;
                break;
            }
            offset += length + 1;
        }
        if (offset + 4 > query.size()) {
            return {};
        }
        return byte_vector(query.begin() + sizeof(dns_header), query.begin() + offset + 4);
    }

    byte_vector make_message(const uint16_t id, const uint16_t flags, const byte_vector& question,
                             const vector<byte_vector>& answers) {
        byte_vector message;
        put_u16_be(message, id);
        put_u16_be(message, flags);
        put_u16_be(message, question.empty() ? 0 : 1);
        put_u16_be(message, static_cast<uint16_t>(answers.size()));
        put_u16_be(message, 0);
        put_u16_be(message, 0);
        message.insert(message.end(), question.begin(), question.end());
        for (const auto& answer: answers) {
            message.insert(message.end(), answer.begin(), answer.end());
        }
        return message;
    }

    size_t test_skip_name(const byte_vector& data, size_t offset) {
        while (offset < data.size()) {
            const size_t length = data[offset++];
            if (length == 0) {
                return offset;
            }
            offset += length;
        }
        return offset;
    }

    uint16_t test_query_type(const byte_vector& query) {
        if (query.size() < sizeof(dns_header)) {
            return 0;
        }
        const size_t offset = test_skip_name(query, sizeof(dns_header));
        if (offset + 2 > query.size()) {
            return 0;
        }
        return endian::read_be16(query.data() + offset);
    }

    struct test_tsig_key {
        string key_name{"xfer-key.example."};
        string algorithm{"hmac-sha256."};
        byte_vector secret{0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
                           0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE};
        uint16_t fudge{300};
    };

    uint64_t test_now_seconds() { return static_cast<uint64_t>(system_clock::to_seconds(system_clock::now()).count()); }

    const EVP_MD* test_digest_for(const string& algorithm) {
        string value(algorithm);
        while (!value.empty() && value.back() == '.') {
            value.pop_back();
        }
        if (value == "hmac-md5" || value == "hmac-md5.sig-alg.reg.int") {
            return EVP_md5();
        }
        if (value == "hmac-sha1") {
            return EVP_sha1();
        }
        if (value == "hmac-sha256") {
            return EVP_sha256();
        }
        if (value == "hmac-sha512") {
            return EVP_sha512();
        }
        return nullptr;
    }

    byte_vector test_hmac(const test_tsig_key& key, const byte_vector& data) {
        byte_vector output(EVP_MAX_MD_SIZE);
        unsigned int length = 0;
        const byte_t empty = 0;
        ::HMAC(test_digest_for(key.algorithm), key.secret.data(), static_cast<int>(key.secret.size()),
               data.empty() ? &empty : data.data(), data.size(), output.data(), &length);
        output.resize(length);
        return output;
    }

    byte_vector test_canonical_name(const string& name) {
        string value(name);
        while (!value.empty() && value.back() == '.') {
            value.pop_back();
        }
        for (char& chr: value) {
            if (chr >= 'A' && chr <= 'Z') {
                chr = static_cast<char>(chr - 'A' + 'a');
            }
        }
        return encode_name(value);
    }

    void test_append_u48(byte_vector& data, const uint64_t value) {
        put_u16_be(data, static_cast<uint16_t>((value >> 32) & 0xFFFFU));
        put_u32_be(data, static_cast<uint32_t>(value & 0xFFFFFFFFU));
    }

    byte_vector test_tsig_variables(const test_tsig_key& key, const uint64_t time_signed, const uint16_t fudge,
                                    const uint16_t error, const byte_vector& other, const string& algorithm_name = {}) {
        byte_vector data = test_canonical_name(key.key_name);
        put_u16_be(data, 255);
        put_u32_be(data, 0);
        const auto algorithm = test_canonical_name(algorithm_name.empty() ? key.algorithm : algorithm_name);
        data.insert(data.end(), algorithm.begin(), algorithm.end());
        test_append_u48(data, time_signed);
        put_u16_be(data, fudge);
        put_u16_be(data, error);
        put_u16_be(data, static_cast<uint16_t>(other.size()));
        data.insert(data.end(), other.begin(), other.end());
        return data;
    }

    byte_vector test_append_tsig(const byte_vector& message, const test_tsig_key& key, const byte_vector& mac,
                                 const uint64_t time_signed, const uint16_t error = 0) {
        const uint16_t original_id = endian::read_be16(message.data());
        byte_vector result = message;
        const auto owner = encode_name(key.key_name);
        result.insert(result.end(), owner.begin(), owner.end());
        put_u16_be(result, 250);
        put_u16_be(result, 255);
        put_u32_be(result, 0);
        const size_t rdlength_offset = result.size();
        put_u16_be(result, 0);
        const size_t rdata_begin = result.size();
        const auto algorithm = encode_name(key.algorithm);
        result.insert(result.end(), algorithm.begin(), algorithm.end());
        test_append_u48(result, time_signed);
        put_u16_be(result, key.fudge);
        put_u16_be(result, static_cast<uint16_t>(mac.size()));
        result.insert(result.end(), mac.begin(), mac.end());
        put_u16_be(result, original_id);
        put_u16_be(result, error);
        put_u16_be(result, 0);
        endian::write_be16(result.data() + rdlength_offset, static_cast<uint16_t>(result.size() - rdata_begin));
        const uint16_t arcount = endian::read_be16(result.data() + 10);
        endian::write_be16(result.data() + 10, static_cast<uint16_t>(arcount + 1));
        return result;
    }

    // Signs one response message. `prior_mac` is the request MAC for the first message and the
    // previous message MAC for the following ones.
    byte_vector test_sign_message(const byte_vector& message, const test_tsig_key& key, const byte_vector& prior_mac,
                                  const bool first, const uint64_t time_signed, byte_vector& mac_out,
                                  const byte_vector& pending = {}) {
        byte_vector data;
        put_u16_be(data, static_cast<uint16_t>(prior_mac.size()));
        data.insert(data.end(), prior_mac.begin(), prior_mac.end());
        data.insert(data.end(), pending.begin(), pending.end());
        data.insert(data.end(), message.begin(), message.end());
        if (first) {
            const auto variables = test_tsig_variables(key, time_signed, key.fudge, 0, {});
            data.insert(data.end(), variables.begin(), variables.end());
        } else {
            test_append_u48(data, time_signed);
            put_u16_be(data, key.fudge);
        }
        mac_out = test_hmac(key, data);
        return test_append_tsig(message, key, mac_out, time_signed);
    }

    struct test_tsig_view {
        size_t offset{0};
        string key_name;
        string algorithm;
        uint64_t time_signed{0};
        uint16_t fudge{0};
        uint16_t original_id{0};
        uint16_t error{0};
        byte_vector mac;
        byte_vector other;
    };

    test_tsig_view test_parse_trailing_tsig(const byte_vector& message) {
        test_tsig_view view;
        const uint16_t qdcount = endian::read_be16(message.data() + 4);
        const uint16_t ancount = endian::read_be16(message.data() + 6);
        const uint16_t nscount = endian::read_be16(message.data() + 8);
        const uint16_t arcount = endian::read_be16(message.data() + 10);
        size_t offset = sizeof(dns_header);
        for (uint16_t index = 0; index < qdcount; ++index) {
            offset = test_skip_name(message, offset) + 4;
        }
        const auto skip_record = [&message](size_t& cursor) {
            cursor = test_skip_name(message, cursor);
            cursor += 10 + endian::read_be16(message.data() + cursor + 8);
        };
        for (uint16_t index = 0; index < ancount + nscount; ++index) {
            skip_record(offset);
        }
        size_t last = offset;
        for (uint16_t index = 0; index < arcount; ++index) {
            last = offset;
            skip_record(offset);
        }

        view.offset = last;
        size_t cursor = last;
        view.key_name = decode_name(message, cursor);
        cursor += 8;
        const uint16_t rdlength = endian::read_be16(message.data() + cursor);
        cursor += 2;
        const size_t rdata_end = cursor + rdlength;
        view.algorithm = decode_name(message, cursor);
        const uint16_t time_high = endian::read_be16(message.data() + cursor);
        const uint32_t time_low = endian::read_be32(message.data() + cursor + 2);
        view.time_signed = (static_cast<uint64_t>(time_high) << 32) | time_low;
        view.fudge = endian::read_be16(message.data() + cursor + 6);
        const uint16_t mac_size = endian::read_be16(message.data() + cursor + 8);
        cursor += 10;
        view.mac.assign(message.begin() + cursor, message.begin() + cursor + mac_size);
        cursor += mac_size;
        view.original_id = endian::read_be16(message.data() + cursor);
        view.error = endian::read_be16(message.data() + cursor + 2);
        const uint16_t other_length = endian::read_be16(message.data() + cursor + 4);
        cursor += 6;
        view.other.assign(message.begin() + cursor, message.begin() + cursor + other_length);
        static_cast<void>(rdata_end);
        return view;
    }

    bool test_verify_request_tsig(const byte_vector& request, const test_tsig_key& key, byte_vector& request_mac) {
        if (request.size() < sizeof(dns_header)) {
            return false;
        }
        const auto view = test_parse_trailing_tsig(request);
        if (view.key_name != "xfer-key.example" && view.key_name != "xfer-key.example.") {
            return false;
        }
        request_mac = view.mac;
        byte_vector payload(request.begin(), request.begin() + view.offset);
        endian::write_be16(payload.data() + 10, static_cast<uint16_t>(endian::read_be16(request.data() + 10) - 1));
        endian::write_be16(payload.data(), view.original_id);
        byte_vector data = payload;
        const auto variables =
                test_tsig_variables(key, view.time_signed, view.fudge, view.error, view.other, view.algorithm);
        data.insert(data.end(), variables.begin(), variables.end());
        return test_hmac(key, data) == view.mac;
    }

    void test_wait_for_peer_close(tcp_socket& client, const milliseconds limit) {
        const auto deadline = steady_clock::now() + limit;
        while (steady_clock::now() < deadline) {
            try {
                char byte = 0;
                const auto received = client.receive(memory_view<char>(&byte, 1));
                if (received <= 0) {
                    return;
                }
            } catch (...) {
                this_thread::sleep_for(milliseconds(20));
            }
        }
    }

    void serve_zone_transfer(tcp_socket& client, const zone_responder& responder,
                             const milliseconds hold = milliseconds(0)) {
        try {
            client.set_receive_timeout(milliseconds(5000));
            client.set_send_timeout(milliseconds(5000));

            const auto prefix = client.receive_all(2);
            if (prefix.size() != 2) {
                client.close();
                return;
            }
            const size_t length =
                    (static_cast<size_t>(static_cast<byte_t>(prefix[0])) << 8) | static_cast<byte_t>(prefix[1]);
            if (length < sizeof(dns_header)) {
                client.close();
                return;
            }
            const auto raw = client.receive_all(length);
            if (raw.size() != length) {
                client.close();
                return;
            }

            mock_query query;
            query.raw.assign(raw.begin(), raw.end());
            query.id = endian::read_be16(query.raw.data());
            query.question = extract_question(query.raw);
            for (const auto& message: responder(query)) {
                byte_vector framed;
                put_u16_be(framed, static_cast<uint16_t>(message.size()));
                framed.insert(framed.end(), message.begin(), message.end());
                client.send_all(memory_view<const char>(reinterpret_cast<const char*>(framed.data()), framed.size()));
            }
            if (hold > milliseconds(0)) {
                test_wait_for_peer_close(client, hold);
            }
            client.close();
        } catch (...) {
            // The tests assert on the client side; a broken mock connection is not itself a failure.
        }
    }

    class mock_zone_server {
    public:
        explicit mock_zone_server(zone_responder responder) :
        responder_(move(responder)) {}

        ~mock_zone_server() { stop(); }

        bool start() {
            const auto endpoint = ip_address::parse("127.0.0.1", ports(0u));
            if (!endpoint) {
                return false;
            }
            try {
                acceptor_.open(*endpoint, 4);
            } catch (...) {
                return false;
            }
            acceptor_.set_nonblocking(true);
            const auto local = acceptor_.local_endpoint();
            if (!local) {
                return false;
            }
            port_ = local->port();
            running_ = true;
            worker_ = thread([this] { run(); });
            return true;
        }

        void stop() {
            running_ = false;
            if (worker_.joinable()) {
                worker_.join();
            }
            acceptor_.close();
        }

        void set_hold(const milliseconds value) noexcept { hold_ = value; }

        ports port() const { return port_; }

        mock_query last_query() const {
            lock<mutex> guard(query_mutex_);
            return last_query_;
        }

    private:
        void save_query(const mock_query& query) {
            lock<mutex> guard(query_mutex_);
            last_query_ = query;
        }

        void run() {
            while (running_) {
                auto accepted = acceptor_.accept_nonblock();
                if (!accepted) {
                    this_thread::sleep_for(milliseconds(2));
                    continue;
                }
                accepted->set_nonblocking(false);
                const zone_responder recording = [this](const mock_query& query) {
                    save_query(query);
                    return responder_(query);
                };
                serve_zone_transfer(*accepted, recording, hold_);
            }
        }

        zone_responder responder_;
        tcp_acceptor acceptor_;
        ports port_{};
        milliseconds hold_{0};
        thread worker_;
        atomic<bool> running_{false};
        mutable mutex query_mutex_;
        mock_query last_query_;
    };
} // namespace

TEST(DnsZoneTransfer, AxfrTransfersZoneAcrossMessages) {
    const string zone = "example.com";
    const uint32_t serial = 2024010101u;

    mock_zone_server server([&zone, serial](const mock_query& query) {
        vector<byte_vector> messages;
        vector<byte_vector> first;
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        first.push_back(make_rr(zone, 2, encode_name("ns1." + zone)));
        first.push_back(make_rr("ns1." + zone, 1, make_a_rdata("192.0.2.1")));
        messages.push_back(make_message(query.id, 0x8400, query.question, first));

        vector<byte_vector> second;
        second.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.2")));
        second.push_back(make_rr("mail." + zone, 1, make_a_rdata("192.0.2.3")));
        second.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        messages.push_back(make_message(query.id, 0x8400, {}, second));
        return messages;
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client{cfg};

    const auto result = client.axfr(zone.view());
    EXPECT_FALSE(result.incremental);
    EXPECT_EQ(result.current_serial, serial);
    ASSERT_EQ(result.records.size(), 5u);
    EXPECT_EQ(result.records[0].type, dns_record::SOA);
    EXPECT_EQ(result.records[0].name, zone);
    EXPECT_EQ(result.records[1].type, dns_record::NS);
    EXPECT_EQ(result.records[1].data, "ns1." + zone);
    EXPECT_EQ(result.records[2].type, dns_record::A);
    EXPECT_EQ(result.records[2].name, "ns1." + zone);
    EXPECT_EQ(result.records[2].data, "192.0.2.1");
    EXPECT_EQ(result.records[3].data, "192.0.2.2");
    EXPECT_EQ(result.records[4].data, "192.0.2.3");
    EXPECT_EQ(result.records.back().type, dns_record::A);
    EXPECT_TRUE(result.deleted.empty());
    EXPECT_TRUE(result.added.empty());

    const mock_query query = server.last_query();
    ASSERT_GE(query.raw.size(), sizeof(dns_header) + 5u);
    EXPECT_EQ(endian::read_be16(query.raw.data() + 2) & 0x0100, 0);
    EXPECT_EQ(endian::read_be16(query.raw.data() + 4), 1);
    EXPECT_EQ(endian::read_be16(query.raw.data() + 6), 0);
    EXPECT_EQ(endian::read_be16(query.raw.data() + 8), 0);
    EXPECT_EQ(endian::read_be16(query.raw.data() + 10), 0);
    size_t offset = sizeof(dns_header);
    EXPECT_EQ(decode_name(query.raw, offset), zone);
    EXPECT_EQ(endian::read_be16(query.raw.data() + offset), 252);
    EXPECT_EQ(endian::read_be16(query.raw.data() + offset + 2), 1);
    EXPECT_EQ(query.raw.size(), offset + 4);
    server.stop();
}

TEST(DnsZoneTransfer, IxfrParsesDeltaChain) {
    const string zone = "example.com";
    const uint32_t client_serial = 100;
    const uint32_t current_serial = 102;

    mock_zone_server server([&zone, client_serial, current_serial](const mock_query& query) {
        vector<byte_vector> messages;
        vector<byte_vector> first;
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, client_serial)));
        first.push_back(make_rr("host1." + zone, 1, make_a_rdata("192.0.2.10")));
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 101)));
        first.push_back(make_rr("host2." + zone, 1, make_a_rdata("192.0.2.20")));
        messages.push_back(make_message(query.id, 0x8400, query.question, first));

        vector<byte_vector> second;
        second.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 101)));
        second.push_back(make_rr("host2." + zone, 1, make_a_rdata("192.0.2.20")));
        second.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        second.push_back(make_rr("host3." + zone, 1, make_a_rdata("192.0.2.30")));
        second.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        messages.push_back(make_message(query.id, 0x8400, {}, second));
        return messages;
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client{cfg};

    vector<string> streamed;
    const auto result = client.ixfr(zone.view(), client_serial,
                                    [&streamed](const dns_record& record) { streamed.push_back(record.data); });
    EXPECT_TRUE(result.incremental);
    EXPECT_EQ(result.previous_serial, client_serial);
    EXPECT_EQ(result.current_serial, current_serial);
    EXPECT_TRUE(result.records.empty());
    ASSERT_EQ(result.deleted.size(), 2u);
    EXPECT_EQ(result.deleted[0].name, "host1." + zone);
    EXPECT_EQ(result.deleted[0].data, "192.0.2.10");
    EXPECT_EQ(result.deleted[1].data, "192.0.2.20");
    ASSERT_EQ(result.added.size(), 2u);
    EXPECT_EQ(result.added[0].data, "192.0.2.20");
    EXPECT_EQ(result.added[1].data, "192.0.2.30");

    ASSERT_EQ(streamed.size(), 10u);
    EXPECT_EQ(streamed.front(), "ns1.example.com admin.example.com 102 3600 600 86400 300");
    EXPECT_EQ(streamed[2], "192.0.2.10");
    EXPECT_EQ(streamed[4], "192.0.2.20");
    EXPECT_EQ(streamed.back(), "ns1.example.com admin.example.com 102 3600 600 86400 300");

    const mock_query query = server.last_query();
    ASSERT_GE(query.raw.size(), sizeof(dns_header) + 5u);
    EXPECT_EQ(endian::read_be16(query.raw.data() + 4), 1);
    EXPECT_EQ(endian::read_be16(query.raw.data() + 8), 1);
    size_t offset = sizeof(dns_header);
    EXPECT_EQ(decode_name(query.raw, offset), zone);
    EXPECT_EQ(endian::read_be16(query.raw.data() + offset), 251);
    EXPECT_EQ(endian::read_be16(query.raw.data() + offset + 2), 1);
    offset += 4;
    EXPECT_EQ(decode_name(query.raw, offset), zone);
    EXPECT_EQ(endian::read_be16(query.raw.data() + offset), 6);
    EXPECT_EQ(endian::read_be16(query.raw.data() + offset + 2), 1);
    offset += 8;
    offset += 2;
    EXPECT_EQ(decode_name(query.raw, offset), zone);
    EXPECT_EQ(decode_name(query.raw, offset), zone);
    EXPECT_EQ(endian::read_be32(query.raw.data() + offset), client_serial);
    server.stop();
}

TEST(DnsZoneTransfer, IxfrFallsBackToFullZone) {
    const string zone = "example.com";
    const uint32_t current_serial = 102;

    mock_zone_server server([&zone, current_serial](const mock_query& query) {
        vector<byte_vector> messages;
        vector<byte_vector> first;
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        first.push_back(make_rr(zone, 2, encode_name("ns1." + zone)));
        first.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.2")));
        messages.push_back(make_message(query.id, 0x8400, query.question, first));

        vector<byte_vector> second;
        second.push_back(make_rr("mail." + zone, 1, make_a_rdata("192.0.2.3")));
        second.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        messages.push_back(make_message(query.id, 0x8400, {}, second));
        return messages;
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client{cfg};

    const auto result = client.ixfr(zone.view(), 100);
    EXPECT_FALSE(result.incremental);
    EXPECT_EQ(result.current_serial, current_serial);
    ASSERT_EQ(result.records.size(), 4u);
    EXPECT_EQ(result.records[0].type, dns_record::SOA);
    EXPECT_EQ(result.records[1].type, dns_record::NS);
    EXPECT_EQ(result.records[2].data, "192.0.2.2");
    EXPECT_EQ(result.records[3].data, "192.0.2.3");
    EXPECT_EQ(result.records.back().type, dns_record::A);
    EXPECT_TRUE(result.deleted.empty());
    EXPECT_TRUE(result.added.empty());
    server.stop();
}

TEST(DnsZoneTransfer, IxfrUpToDateReturnsEmptyDelta) {
    const string zone = "example.com";
    const uint32_t serial = 100;

    mock_zone_server server([&zone, serial](const mock_query& query) {
        vector<byte_vector> answers;
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        return vector<byte_vector>{make_message(query.id, 0x8400, query.question, answers)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client{cfg};

    const auto result = client.ixfr(zone.view(), serial);
    EXPECT_TRUE(result.incremental);
    EXPECT_EQ(result.current_serial, serial);
    EXPECT_EQ(result.previous_serial, serial);
    EXPECT_TRUE(result.records.empty());
    EXPECT_TRUE(result.deleted.empty());
    EXPECT_TRUE(result.added.empty());
    server.stop();
}

TEST(DnsZoneTransfer, IxfrRejectsBrokenDeltaChain) {
    const string zone = "example.com";

    mock_zone_server server([&zone](const mock_query& query) {
        vector<byte_vector> answers;
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 102)));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 99)));
        answers.push_back(make_rr("host1." + zone, 1, make_a_rdata("192.0.2.10")));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 102)));
        answers.push_back(make_rr("host2." + zone, 1, make_a_rdata("192.0.2.20")));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 102)));
        return vector<byte_vector>{make_message(query.id, 0x8400, query.question, answers)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    cfg.ixfr_fallback_to_axfr = false;
    dns_zone_transfer client{cfg};

    EXPECT_THROW({ static_cast<void>(client.ixfr(zone.view(), 100)); }, dns_exception);
    server.stop();
}

TEST(DnsZoneTransfer, StreamsRecordsInOrder) {
    const string zone = "example.com";
    const uint32_t serial = 2024010101u;

    mock_zone_server server([&zone, serial](const mock_query& query) {
        vector<byte_vector> messages;
        vector<byte_vector> first;
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        first.push_back(make_rr(zone, 2, encode_name("ns1." + zone)));
        first.push_back(make_rr("ns1." + zone, 1, make_a_rdata("192.0.2.1")));
        messages.push_back(make_message(query.id, 0x8400, query.question, first));

        vector<byte_vector> second;
        second.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.2")));
        second.push_back(make_rr("mail." + zone, 1, make_a_rdata("192.0.2.3")));
        second.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        messages.push_back(make_message(query.id, 0x8400, {}, second));
        return messages;
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client{cfg};

    vector<string> streamed;
    const auto result = client.axfr(zone.view(), [&streamed](const dns_record& record) {
        streamed.push_back(record.name + " " + record.data);
    });
    server.stop();

    ASSERT_EQ(streamed.size(), 6u);
    EXPECT_EQ(streamed[0], "example.com ns1.example.com admin.example.com 2024010101 3600 600 86400 300");
    EXPECT_EQ(streamed[1], "example.com ns1.example.com");
    EXPECT_EQ(streamed[2], "ns1.example.com 192.0.2.1");
    EXPECT_EQ(streamed[3], "www.example.com 192.0.2.2");
    EXPECT_EQ(streamed[4], "mail.example.com 192.0.2.3");
    EXPECT_EQ(streamed[5], streamed[0]);
    ASSERT_EQ(result.records.size(), 5u);
    EXPECT_EQ(result.records.back().data, "192.0.2.3");
}

TEST(DnsZoneTransfer, TsigSignsRequestAndVerifiesResponse) {
    const string zone = "tsig.example";
    const uint32_t serial = 55;
    const test_tsig_key key;
    atomic<bool> request_verified{false};

    mock_zone_server server([&zone, serial, &key, &request_verified](const mock_query& query) {
        byte_vector request_mac;
        request_verified = test_verify_request_tsig(query.raw, key, request_mac);
        const uint64_t now = test_now_seconds();

        vector<byte_vector> first_answers;
        first_answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        first_answers.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.50")));
        byte_vector first_mac;
        vector<byte_vector> messages;
        messages.push_back(test_sign_message(make_message(query.id, 0x8400, query.question, first_answers), key,
                                             request_mac, true, now, first_mac));

        vector<byte_vector> second_answers;
        second_answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        byte_vector second_mac;
        messages.push_back(test_sign_message(make_message(query.id, 0x8400, {}, second_answers), key, first_mac, false,
                                             now, second_mac));
        return messages;
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    cfg.tsig_key_name = key.key_name;
    cfg.tsig_algorithm = "hmac-sha256";
    cfg.tsig_secret = key.secret;
    cfg.tsig_fudge = seconds(300);
    dns_zone_transfer client{cfg};

    const auto result = client.axfr(zone.view());
    server.stop();
    EXPECT_TRUE(request_verified.load());
    ASSERT_EQ(result.records.size(), 2u);
    EXPECT_EQ(result.records[0].type, dns_record::SOA);
    EXPECT_EQ(result.records[1].name, "www." + zone);
    EXPECT_EQ(result.records[1].data, "192.0.2.50");
    EXPECT_EQ(result.current_serial, serial);
}

TEST(DnsZoneTransfer, TsigRejectsTamperedResponseMac) {
    const string zone = "tsig.example";
    const test_tsig_key key;

    mock_zone_server server([&zone, &key](const mock_query& query) {
        byte_vector request_mac;
        static_cast<void>(test_verify_request_tsig(query.raw, key, request_mac));
        test_tsig_key tampered = key;
        tampered.secret[0] = static_cast<byte_t>(tampered.secret[0] ^ 0xFF);
        vector<byte_vector> answers;
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 7)));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 7)));
        byte_vector mac;
        return vector<byte_vector>{test_sign_message(make_message(query.id, 0x8400, query.question, answers), tampered,
                                                     request_mac, true, test_now_seconds(), mac)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    cfg.tsig_key_name = key.key_name;
    cfg.tsig_algorithm = "hmac-sha256";
    cfg.tsig_secret = key.secret;
    dns_zone_transfer client{cfg};

    EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
    server.stop();
}

TEST(DnsZoneTransfer, TsigRejectsTimestampOutsideWindow) {
    const string zone = "tsig.example";
    const test_tsig_key key;

    mock_zone_server server([&zone, &key](const mock_query& query) {
        byte_vector request_mac;
        static_cast<void>(test_verify_request_tsig(query.raw, key, request_mac));
        vector<byte_vector> answers;
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 7)));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 7)));
        byte_vector mac;
        const uint64_t stale = test_now_seconds() - 10000;
        return vector<byte_vector>{test_sign_message(make_message(query.id, 0x8400, query.question, answers), key,
                                                     request_mac, true, stale, mac)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    cfg.tsig_key_name = key.key_name;
    cfg.tsig_algorithm = "hmac-sha256";
    cfg.tsig_secret = key.secret;
    cfg.tsig_fudge = seconds(300);
    dns_zone_transfer client{cfg};

    EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
    server.stop();
}

TEST(DnsZoneTransfer, TsigRequiresSignedResponse) {
    const string zone = "tsig.example";
    const test_tsig_key key;

    mock_zone_server server([&zone](const mock_query& query) {
        vector<byte_vector> answers;
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 7)));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 7)));
        return vector<byte_vector>{make_message(query.id, 0x8400, query.question, answers)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    cfg.tsig_key_name = key.key_name;
    cfg.tsig_algorithm = "hmac-sha256";
    cfg.tsig_secret = key.secret;
    dns_zone_transfer client{cfg};

    EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
    server.stop();
}

TEST(DnsZoneTransfer, IxfrFallsBackToAxfrOnRefused) {
    const string zone = "example.com";
    const uint32_t current_serial = 102;

    mock_zone_server server([&zone, current_serial](const mock_query& query) {
        if (test_query_type(query.raw) == 251) {
            return vector<byte_vector>{make_message(query.id, 0x8185, query.question, {})};
        }
        vector<byte_vector> answers;
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        answers.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.7")));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        return vector<byte_vector>{make_message(query.id, 0x8400, query.question, answers)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client{cfg};

    const auto result = client.ixfr(zone.view(), 100);
    server.stop();
    EXPECT_FALSE(result.incremental);
    EXPECT_EQ(result.current_serial, current_serial);
    ASSERT_EQ(result.records.size(), 2u);
    EXPECT_EQ(result.records[0].type, dns_record::SOA);
    EXPECT_EQ(result.records[1].data, "192.0.2.7");
    EXPECT_EQ(test_query_type(server.last_query().raw), 252);
}

TEST(DnsZoneTransfer, IxfrRefusedWithoutFallbackThrows) {
    const string zone = "example.com";

    mock_zone_server server([&zone](const mock_query& query) {
        return vector<byte_vector>{make_message(query.id, 0x8185, query.question, {})};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    cfg.ixfr_fallback_to_axfr = false;
    dns_zone_transfer client{cfg};

    EXPECT_THROW({ static_cast<void>(client.ixfr(zone.view(), 100)); }, dns_exception);
    server.stop();
}

TEST(DnsZoneTransfer, TotalTimeoutAbortsTransfer) {
    const string zone = "example.com";

    mock_zone_server server([&zone](const mock_query& query) {
        vector<byte_vector> answers;
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 42)));
        answers.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.2")));
        return vector<byte_vector>{make_message(query.id, 0x8400, query.question, answers)};
    });
    server.set_hold(milliseconds(3000));
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(5000);
    cfg.total_timeout = milliseconds(300);
    dns_zone_transfer client{cfg};

    const auto started_at = steady_clock::now();
    EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - started_at);
    server.stop();
    EXPECT_LT(elapsed.count(), 2000);
}

TEST(DnsZoneTransfer, ThrowsOnErrorRcode) {
    const string zone = "example.com";

    mock_zone_server server([&zone](const mock_query& query) {
        return vector<byte_vector>{make_message(query.id, 0x8183, query.question, {})};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client{cfg};

    EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
    server.stop();
}

TEST(DnsZoneTransfer, ThrowsWhenClosingSoaMissing) {
    const string zone = "example.com";

    mock_zone_server server([&zone](const mock_query& query) {
        vector<byte_vector> answers;
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 42)));
        answers.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.2")));
        return vector<byte_vector>{make_message(query.id, 0x8400, query.question, answers)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client{cfg};

    EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
    server.stop();
}

TEST(DnsZoneTransfer, ThrowsOnEmptyResponse) {
    const string zone = "example.com";

    mock_zone_server server([](const mock_query& /* query */) { return vector<byte_vector>{byte_vector{}}; });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client{cfg};

    EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
    server.stop();
}

TEST(DnsZoneTransfer, ThrowsWhenConnectionClosedBeforeResponse) {
    const string zone = "example.com";

    mock_zone_server server([](const mock_query& /* query */) { return vector<byte_vector>{}; });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client{cfg};

    EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
    server.stop();
}

TEST(DnsZoneTransfer, ThrowsOnResponseIdMismatch) {
    const string zone = "example.com";

    mock_zone_server server([&zone](const mock_query& query) {
        vector<byte_vector> answers;
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 42)));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 42)));
        return vector<byte_vector>{make_message(static_cast<uint16_t>(query.id + 1u), 0x8400, query.question, answers)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client{cfg};

    EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
    server.stop();
}

TEST(DnsZoneTransfer, ThrowsOnQuestionNameMismatch) {
    const string zone = "example.com";

    mock_zone_server server([&zone](const mock_query& query) {
        vector<byte_vector> answers;
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 42)));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 42)));
        return vector<byte_vector>{make_message(query.id, 0x8400, make_question("other.example", 252), answers)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client{cfg};

    EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
    server.stop();
}

TEST(DnsZoneTransfer, DotAxfrTransfersZone) {
    const string zone = "secure.example";
    const uint32_t serial = 77;

    reactor server_context;
    ssl_server server(ports(0), server_context, 1);
    if (!server.load_certificate(server_cert, server_key)) {
        GTEST_SKIP() << "TLS test certificate is not available";
    }
    server.set_client_handler([zone, serial](unique_ptr<tcp_socket> client) {
        const zone_responder responder = [zone, serial](const mock_query& query) {
            vector<byte_vector> messages;
            vector<byte_vector> first;
            first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
            first.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.9")));
            messages.push_back(make_message(query.id, 0x8400, query.question, first));
            vector<byte_vector> second;
            second.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
            messages.push_back(make_message(query.id, 0x8400, {}, second));
            return messages;
        };
        serve_zone_transfer(*client, responder);
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.dot_port = server.port();
    cfg.timeout = milliseconds(5000);
    cfg.use_tls = true;
    cfg.tls_server_name = "localhost";
    cfg.verify_tls = false;
    dns_zone_transfer client{cfg};

    dns_zone_transfer::result result;
    try {
        result = client.axfr(zone.view());
    } catch (const exception& e) {
        server.stop();
        FAIL() << "DoT zone transfer failed: " << e.what();
    }
    server.stop();
    ASSERT_EQ(result.records.size(), 2u);
    EXPECT_EQ(result.records[0].type, dns_record::SOA);
    EXPECT_EQ(result.records[1].data, "192.0.2.9");
    EXPECT_EQ(result.current_serial, serial);
}

TEST(DnsZoneTransfer, RejectsInvalidConfiguration) {
    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = ports(0);
    cfg.timeout = milliseconds(100);
    dns_zone_transfer client{cfg};
    EXPECT_THROW({ static_cast<void>(client.axfr("")); }, dns_exception);
    EXPECT_THROW({ static_cast<void>(client.ixfr("", 1)); }, dns_exception);

    dns_zone_transfer::config empty_server;
    empty_server.server = "";
    EXPECT_THROW({ dns_zone_transfer invalid{empty_server}; }, dns_exception);

    dns_zone_transfer::config zero_timeout;
    zero_timeout.timeout = milliseconds(0);
    EXPECT_THROW({ dns_zone_transfer invalid{zero_timeout}; }, dns_exception);
}


TEST(DnsZoneTransfer, TsigSupportsAllAlgorithms) {
    const string zone = "tsig.example";
    const vector<string> algorithms{"hmac-md5", "hmac-sha1", "hmac-sha256", "hmac-sha512"};
    for (const auto& algorithm: algorithms) {
        SCOPED_TRACE(algorithm.data());
        test_tsig_key key;
        key.algorithm = algorithm == "hmac-md5" ? string("hmac-md5.sig-alg.reg.int.") : algorithm + ".";
        mock_zone_server server([&zone, &key](const mock_query& query) {
            byte_vector request_mac;
            static_cast<void>(test_verify_request_tsig(query.raw, key, request_mac));
            const uint64_t now = test_now_seconds();
            vector<byte_vector> first_answers;
            first_answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 9)));
            first_answers.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.99")));
            byte_vector first_mac;
            vector<byte_vector> messages;
            messages.push_back(test_sign_message(make_message(query.id, 0x8400, query.question, first_answers), key,
                                                 request_mac, true, now, first_mac));
            vector<byte_vector> second_answers;
            second_answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 9)));
            byte_vector second_mac;
            messages.push_back(test_sign_message(make_message(query.id, 0x8400, {}, second_answers), key, first_mac,
                                                 false, now, second_mac));
            return messages;
        });
        ASSERT_TRUE(server.start());

        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(3000);
        cfg.tsig_key_name = key.key_name;
        cfg.tsig_algorithm = algorithm;
        cfg.tsig_secret = key.secret;
        dns_zone_transfer client{cfg};

        const auto result = client.axfr(zone.view());
        server.stop();
        ASSERT_EQ(result.records.size(), 2u);
        EXPECT_EQ(result.records[1].data, "192.0.2.99");
    }
}
TEST(DnsZoneTransfer, TsigAcceptsUnsignedIntermediateMessage) {
    const string zone = "tsig.example";
    const uint32_t serial = 61;
    const test_tsig_key key;
    atomic<bool> request_verified{false};

    mock_zone_server server([&zone, serial, &key, &request_verified](const mock_query& query) {
        byte_vector request_mac;
        request_verified = test_verify_request_tsig(query.raw, key, request_mac);
        const uint64_t now = test_now_seconds();

        vector<byte_vector> first_answers;
        first_answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        first_answers.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.61")));
        byte_vector first_mac;
        vector<byte_vector> messages;
        messages.push_back(test_sign_message(make_message(query.id, 0x8400, query.question, first_answers), key,
                                             request_mac, true, now, first_mac));

        vector<byte_vector> middle_answers;
        middle_answers.push_back(make_rr("mail." + zone, 1, make_a_rdata("192.0.2.62")));
        const byte_vector middle = make_message(query.id, 0x8400, {}, middle_answers);
        messages.push_back(middle);

        vector<byte_vector> last_answers;
        last_answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        byte_vector last_mac;
        messages.push_back(test_sign_message(make_message(query.id, 0x8400, {}, last_answers), key, first_mac, false,
                                             now, last_mac, middle));
        return messages;
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    cfg.tsig_key_name = key.key_name;
    cfg.tsig_algorithm = "hmac-sha256";
    cfg.tsig_secret = key.secret;
    dns_zone_transfer client{cfg};

    const auto result = client.axfr(zone.view());
    server.stop();
    EXPECT_TRUE(request_verified.load());
    ASSERT_EQ(result.records.size(), 3u);
    EXPECT_EQ(result.records[1].data, "192.0.2.61");
    EXPECT_EQ(result.records[2].data, "192.0.2.62");
    EXPECT_EQ(result.current_serial, serial);
}

TEST(DnsZoneTransfer, TsigSignsIxfrRequest) {
    const string zone = "tsig.example";
    const uint32_t client_serial = 100;
    const uint32_t current_serial = 102;
    const test_tsig_key key;
    atomic<bool> request_verified{false};
    atomic<int> request_type{0};

    mock_zone_server server([&zone, &key, &request_verified, &request_type, client_serial,
                             current_serial](const mock_query& query) {
        byte_vector request_mac;
        request_verified = test_verify_request_tsig(query.raw, key, request_mac);
        request_type = test_query_type(query.raw);
        const uint64_t now = test_now_seconds();

        vector<byte_vector> first_answers;
        first_answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        first_answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, client_serial)));
        first_answers.push_back(make_rr("host1." + zone, 1, make_a_rdata("192.0.2.10")));
        first_answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 101)));
        first_answers.push_back(make_rr("host2." + zone, 1, make_a_rdata("192.0.2.20")));
        byte_vector first_mac;
        vector<byte_vector> messages;
        messages.push_back(test_sign_message(make_message(query.id, 0x8400, query.question, first_answers), key,
                                             request_mac, true, now, first_mac));

        vector<byte_vector> second_answers;
        second_answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 101)));
        second_answers.push_back(make_rr("host2." + zone, 1, make_a_rdata("192.0.2.20")));
        second_answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        second_answers.push_back(make_rr("host3." + zone, 1, make_a_rdata("192.0.2.30")));
        second_answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        byte_vector second_mac;
        messages.push_back(test_sign_message(make_message(query.id, 0x8400, {}, second_answers), key, first_mac, false,
                                             now, second_mac));
        return messages;
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    cfg.tsig_key_name = key.key_name;
    cfg.tsig_algorithm = "hmac-sha256";
    cfg.tsig_secret = key.secret;
    dns_zone_transfer client{cfg};

    const auto result = client.ixfr(zone.view(), client_serial);
    server.stop();
    EXPECT_TRUE(request_verified.load());
    EXPECT_EQ(request_type.load(), 251);
    EXPECT_TRUE(result.incremental);
    EXPECT_EQ(result.previous_serial, client_serial);
    EXPECT_EQ(result.current_serial, current_serial);
    ASSERT_EQ(result.deleted.size(), 2u);
    ASSERT_EQ(result.added.size(), 2u);
    EXPECT_EQ(result.deleted[0].data, "192.0.2.10");
    EXPECT_EQ(result.added[1].data, "192.0.2.30");
}
