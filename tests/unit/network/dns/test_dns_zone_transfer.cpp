#include <NeForce/core/hash/hmac.hpp>
#include <NeForce/network/dns/dns_zone_transfer.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_server.hpp>
#include <helper/network_helpers.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;
using neforce::test::encode_name;

namespace {
    struct mock_query {
        byte_vector raw;
        uint16_t id{0};
        byte_vector question;
    };

    using zone_responder = function<vector<byte_vector>(const mock_query&)>;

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
        byte_writer writer(rdata);
        writer.write_bytes(encoded_rname)
                .write_be32(serial)
                .write_be32(3600)
                .write_be32(600)
                .write_be32(86400)
                .write_be32(300);
        return rdata;
    }

    byte_vector make_rr(const string& name, const uint16_t type, const byte_vector& rdata, const uint32_t ttl = 3600) {
        byte_vector rr = encode_name(name);
        byte_writer writer(rr);
        writer.write_be16(type)
                .write_be16(static_cast<uint16_t>(dns_class::internet))
                .write_be32(ttl)
                .write_be16(static_cast<uint16_t>(rdata.size()))
                .write_bytes(rdata);
        return rr;
    }

    byte_vector make_question(const string& name, const uint16_t type) {
        byte_vector question = encode_name(name);
        byte_writer writer(question);
        writer.write_be16(type).write_be16(static_cast<uint16_t>(dns_class::internet));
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
        byte_writer writer(message);
        writer.write_be16(id)
                .write_be16(flags)
                .write_be16(question.empty() ? 0 : 1)
                .write_be16(static_cast<uint16_t>(answers.size()))
                .write_be16(0)
                .write_be16(0)
                .write_bytes(question);
        for (const auto& answer: answers) {
            writer.write_bytes(answer);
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

    hmac_algorithm test_hmac_algorithm_for(const string& algorithm) {
        string value(algorithm);
        while (!value.empty() && value.back() == '.') {
            value.pop_back();
        }
        if (value == "hmac-md5" || value == "hmac-md5.sig-alg.reg.int") {
            return hmac_algorithm::md5;
        }
        if (value == "hmac-sha1") {
            return hmac_algorithm::sha1;
        }
        if (value == "hmac-sha512") {
            return hmac_algorithm::sha512;
        }
        return hmac_algorithm::sha256;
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

    string test_normalize_name(const string& name) {
        string value(name);
        while (!value.empty() && value.back() == '.') {
            value.pop_back();
        }
        for (char& chr: value) {
            if (chr >= 'A' && chr <= 'Z') {
                chr = static_cast<char>(chr - 'A' + 'a');
            }
        }
        return value;
    }

    void test_append_u48(byte_vector& data, const uint64_t value) {
        byte_writer writer(data);
        writer.write_be16(static_cast<uint16_t>((value >> 32) & 0xFFFFU))
                .write_be32(static_cast<uint32_t>(value & 0xFFFFFFFFU));
    }

    byte_vector test_tsig_variables(const test_tsig_key& key, const uint64_t time_signed, const uint16_t fudge,
                                    const uint16_t error, const byte_vector& other, const string& algorithm_name = {}) {
        byte_vector data = test_canonical_name(key.key_name);
        byte_writer writer(data);
        writer.write_be16(255).write_be32(0);
        writer.write_bytes(test_canonical_name(algorithm_name.empty() ? key.algorithm : algorithm_name));
        test_append_u48(data, time_signed);
        writer.write_be16(fudge).write_be16(error).write_be16(static_cast<uint16_t>(other.size())).write_bytes(other);
        return data;
    }

    byte_vector test_append_tsig(const byte_vector& message, const test_tsig_key& key, const byte_vector& mac,
                                 const uint64_t time_signed, const uint16_t error = 0, const byte_vector& other = {}) {
        const uint16_t original_id = endian::read_be16(message.data());
        byte_vector result = message;
        byte_writer writer(result);
        writer.write_bytes(encode_name(key.key_name));
        writer.write_be16(250).write_be16(255).write_be32(0);
        const size_t rdlength_offset = result.size();
        writer.write_be16(0);
        const size_t rdata_begin = result.size();
        writer.write_bytes(encode_name(key.algorithm));
        test_append_u48(result, time_signed);
        writer.write_be16(key.fudge).write_be16(static_cast<uint16_t>(mac.size())).write_bytes(mac);
        writer.write_be16(original_id)
                .write_be16(error)
                .write_be16(static_cast<uint16_t>(other.size()))
                .write_bytes(other);
        writer.patch_be16(rdlength_offset, static_cast<uint16_t>(result.size() - rdata_begin));
        writer.patch_be16(10, static_cast<uint16_t>(endian::read_be16(result.data() + 10) + 1));
        return result;
    }

    // Signs one response message.
    // `prior_mac` is the request MAC for the first message and the previous message MAC for the following ones.
    byte_vector test_sign_message(const byte_vector& message, const test_tsig_key& key, const byte_vector& prior_mac,
                                  const bool first, const uint64_t time_signed, byte_vector& mac_out,
                                  const byte_vector& pending = {}, const uint16_t error = 0,
                                  const byte_vector& other = {}, const size_t mac_length = 0,
                                  const bool tamper = false) {
        byte_vector data;
        byte_writer writer(data);
        writer.write_be16(static_cast<uint16_t>(prior_mac.size()));
        writer.write_bytes(prior_mac).write_bytes(pending).write_bytes(message);
        if (first) {
            writer.write_bytes(test_tsig_variables(key, time_signed, key.fudge, error, other));
        } else {
            test_append_u48(data, time_signed);
            writer.write_be16(key.fudge);
        }
        mac_out = HMAC::hash(test_hmac_algorithm_for(key.algorithm),
                             const_byte_view(key.secret.data(), key.secret.size()), data.view());
        if (mac_length != 0 && mac_length < mac_out.size()) {
            mac_out.resize(mac_length);
        }
        if (tamper && !mac_out.empty()) {
            mac_out[0] = static_cast<byte_t>(mac_out[0] ^ 0xFF);
        }
        return test_append_tsig(message, key, mac_out, time_signed, error, other);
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

    byte_vector test_request_mac(const byte_vector& request) { return test_parse_trailing_tsig(request).mac; }

    bool test_verify_request_tsig(const byte_vector& request, const test_tsig_key& key, byte_vector& request_mac) {
        if (request.size() < sizeof(dns_header)) {
            return false;
        }
        const auto view = test_parse_trailing_tsig(request);
        if (view.key_name != test_normalize_name(key.key_name)) {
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
        return HMAC::hash(test_hmac_algorithm_for(key.algorithm), const_byte_view(key.secret.data(), key.secret.size()),
                          data.view()) == view.mac;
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
                byte_writer writer(framed);
                writer.write_be16(static_cast<uint16_t>(message.size())).write_bytes(message);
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

    bool read_zone_query(tcp_socket& client, mock_query& query) {
        client.set_receive_timeout(milliseconds(5000));
        client.set_send_timeout(milliseconds(5000));
        const auto prefix = client.receive_all(2);
        if (prefix.size() != 2) {
            return false;
        }
        const size_t length =
                (static_cast<size_t>(static_cast<byte_t>(prefix[0])) << 8) | static_cast<byte_t>(prefix[1]);
        if (length < sizeof(dns_header)) {
            return false;
        }
        const auto raw = client.receive_all(length);
        if (raw.size() != length) {
            return false;
        }
        query.raw.assign(raw.begin(), raw.end());
        query.id = endian::read_be16(query.raw.data());
        query.question = extract_question(query.raw);
        return true;
    }

    using raw_zone_handler = function<void(tcp_socket&, const mock_query&)>;

    class raw_zone_server {
    public:
        explicit raw_zone_server(raw_zone_handler handler) :
        handler_(move(handler)) {}

        ~raw_zone_server() { stop(); }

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

        ports port() const { return port_; }

    private:
        void run() {
            while (running_) {
                auto accepted = acceptor_.accept_nonblock();
                if (!accepted) {
                    this_thread::sleep_for(milliseconds(2));
                    continue;
                }
                accepted->set_nonblocking(false);
                try {
                    mock_query query;
                    if (!read_zone_query(*accepted, query)) {
                        accepted->close();
                        continue;
                    }
                    handler_(*accepted, query);
                    accepted->close();
                } catch (...) {
                    try {
                        accepted->close();
                    } catch (...) {
                    }
                }
            }
        }

        raw_zone_handler handler_;
        tcp_acceptor acceptor_;
        ports port_{};
        thread worker_;
        atomic<bool> running_{false};
    };

    class mock_zone_server {
    public:
        explicit mock_zone_server(zone_responder responder, string address = "127.0.0.1") :
        responder_(move(responder)),
        address_(move(address)) {}

        ~mock_zone_server() { stop(); }

        bool start() {
            const auto endpoint = ip_address::parse(address_, ports(0u));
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
        string address_;
        tcp_acceptor acceptor_;
        ports port_{};
        milliseconds hold_{0};
        thread worker_;
        atomic<bool> running_{false};
        mutable mutex query_mutex_;
        mock_query last_query_;
    };

    vector<byte_vector> make_axfr_messages(const mock_query& query, const string& zone, const uint32_t serial,
                                           const byte_vector& question) {
        vector<byte_vector> first;
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        first.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.2")));
        vector<byte_vector> messages;
        messages.push_back(make_message(query.id, 0x8400, question, first));
        vector<byte_vector> second;
        second.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        messages.push_back(make_message(query.id, 0x8400, {}, second));
        return messages;
    }

    zone_responder make_signed_axfr_responder(const string& zone, const uint32_t serial, const test_tsig_key& key) {
        return [zone, serial, key](const mock_query& query) {
            const auto request_mac = test_request_mac(query.raw);
            const uint64_t now = test_now_seconds();
            vector<byte_vector> first;
            first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
            first.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.50")));
            byte_vector first_mac;
            vector<byte_vector> messages;
            messages.push_back(test_sign_message(make_message(query.id, 0x8400, query.question, first), key,
                                                 request_mac, true, now, first_mac));
            vector<byte_vector> second;
            second.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
            byte_vector second_mac;
            messages.push_back(test_sign_message(make_message(query.id, 0x8400, {}, second), key, first_mac, false, now,
                                                 second_mac));
            return messages;
        };
    }

    string run_tsig_axfr_error(const test_tsig_key& key, const function<byte_vector(const mock_query&)>& builder) {
        mock_zone_server server([&builder](const mock_query& query) { return vector<byte_vector>{builder(query)}; });
        if (!server.start()) {
            return "server start failed";
        }
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        cfg.tsig_key_name = key.key_name;
        cfg.tsig_algorithm = "hmac-sha256";
        cfg.tsig_secret = key.secret;
        dns_zone_transfer client(cfg);
        string error;
        try {
            static_cast<void>(client.axfr("tsig.example"));
        } catch (const dns_exception& e) {
            error = e.what();
        } catch (const exception& e) {
            error = string("unexpected: ") + e.what();
        }
        server.stop();
        return error;
    }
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

TEST(DnsZoneTransfer, ValidatesTimeoutAndTsigConfiguration) {
    dns_zone_transfer::config negative_total;
    negative_total.total_timeout = milliseconds(-1);
    EXPECT_THROW(dns_zone_transfer client(negative_total), dns_exception);
    dns_zone_transfer::config name_only;
    name_only.tsig_key_name = "key.example";
    EXPECT_THROW(dns_zone_transfer client(name_only), dns_exception);
    dns_zone_transfer::config secret_only;
    secret_only.tsig_secret = byte_vector(16, 0x11);
    EXPECT_THROW(dns_zone_transfer client(secret_only), dns_exception);
    dns_zone_transfer::config negative_fudge;
    negative_fudge.tsig_key_name = "key.example";
    negative_fudge.tsig_secret = byte_vector(16, 0x11);
    negative_fudge.tsig_fudge = seconds(-1);
    EXPECT_THROW(dns_zone_transfer client(negative_fudge), dns_exception);
    dns_zone_transfer::config huge_fudge;
    huge_fudge.tsig_key_name = "key.example";
    huge_fudge.tsig_secret = byte_vector(16, 0x11);
    huge_fudge.tsig_fudge = seconds(70000);
    EXPECT_THROW(dns_zone_transfer client(huge_fudge), dns_exception);
    dns_zone_transfer::config bad_algorithm;
    bad_algorithm.tsig_key_name = "key.example";
    bad_algorithm.tsig_secret = byte_vector(16, 0x11);
    bad_algorithm.tsig_algorithm = "hmac-md4";
    EXPECT_THROW(dns_zone_transfer client(bad_algorithm), dns_exception);
    dns_zone_transfer::config default_algorithm;
    default_algorithm.tsig_key_name = "key.example";
    default_algorithm.tsig_secret = byte_vector(16, 0x11);
    default_algorithm.tsig_algorithm = "";
    EXPECT_NO_THROW(dns_zone_transfer client(default_algorithm));

    dns_zone_transfer::config invalid_server;
    invalid_server.server = "not-an-ip";
    invalid_server.port = ports{1};
    invalid_server.timeout = milliseconds(200);
    dns_zone_transfer client(invalid_server);
    EXPECT_THROW({ static_cast<void>(client.axfr("example.com")); }, dns_exception);
}

TEST(DnsZoneTransfer, RejectsMalformedResponsesAndQuestionLayouts) {
    const string zone = "example.com";
    {
        mock_zone_server server([](const mock_query& /* query */) { return vector<byte_vector>{byte_vector(5, 0)}; });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        dns_zone_transfer client{cfg};
        EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
        server.stop();
    }
    {
        mock_zone_server server([&zone](const mock_query& query) {
            vector<byte_vector> answers;
            answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 42)));
            return vector<byte_vector>{make_message(query.id, 0x8600, query.question, answers)};
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        dns_zone_transfer client{cfg};
        EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
        server.stop();
    }
    {
        mock_zone_server server([&zone](const mock_query& query) {
            return vector<byte_vector>{make_message(query.id, 0x8400, query.question, {})};
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        dns_zone_transfer client{cfg};
        EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
        server.stop();
    }
    {
        mock_zone_server server([&zone](const mock_query& query) {
            vector<byte_vector> answers;
            answers.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.1")));
            return vector<byte_vector>{make_message(query.id, 0x8400, query.question, answers)};
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        dns_zone_transfer client{cfg};
        EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
        server.stop();
    }
    {
        mock_zone_server server([](const mock_query& query) {
            return vector<byte_vector>{neforce::test::make_header(query.id, 0x8400, 0)};
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        dns_zone_transfer client{cfg};
        EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
        server.stop();
    }
    {
        mock_zone_server server([](const mock_query& query) {
            byte_vector body = neforce::test::make_header(query.id, 0x8400, 1);
            return vector<byte_vector>{body};
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        dns_zone_transfer client{cfg};
        EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
        server.stop();
    }
}

TEST(DnsZoneTransfer, RejectsBrokenIxfrDeltaSequences) {
    const string zone = "example.com";
    struct delta_case {
        vector<uint32_t> serials;
        int layout;
    };
    const vector<delta_case> cases = {
            {{102, 100, 102}, 0}, {{102, 100, 100, 102}, 1}, {{102, 100, 101, 102}, 2}, {{102, 100, 100, 102}, 3}};
    for (const auto& item: cases) {
        SCOPED_TRACE(item.layout);
        mock_zone_server server([&zone, &item](const mock_query& query) {
            vector<byte_vector> answers;
            answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, item.serials[0])));
            if (item.layout == 0) {
                answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 100)));
                answers.push_back(make_rr("host." + zone, 1, make_a_rdata("192.0.2.9")));
                answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 102)));
            } else if (item.layout == 1) {
                answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 100)));
                answers.push_back(make_rr("host." + zone, 1, make_a_rdata("192.0.2.9")));
                answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 100)));
                answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 102)));
            } else if (item.layout == 2) {
                answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 100)));
                answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 101)));
                answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 102)));
            } else {
                answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 100)));
                answers.push_back(make_rr("host." + zone, 1, make_a_rdata("192.0.2.9")));
                answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 100)));
                answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 102)));
            }
            return vector<byte_vector>{make_message(query.id, 0x8400, query.question, answers)};
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        cfg.ixfr_fallback_to_axfr = false;
        dns_zone_transfer client{cfg};
        EXPECT_THROW({ static_cast<void>(client.ixfr(zone.view(), 100)); }, dns_exception);
        server.stop();
    }
}

TEST(DnsZoneTransfer, TsigRejectsMismatchedKeyAlgorithmIdAndMacLengths) {
    const string zone = "tsig.example";
    const test_tsig_key key;
    const auto run_case = [&](const uint16_t error_code) {
        mock_zone_server server([&zone, &key, error_code](const mock_query& query) {
            byte_vector message = make_message(query.id, 0x8400, query.question, {});
            return vector<byte_vector>{test_append_tsig(message, key, byte_vector(), test_now_seconds(), error_code)};
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        cfg.tsig_key_name = key.key_name;
        cfg.tsig_algorithm = "hmac-sha256";
        cfg.tsig_secret = key.secret;
        dns_zone_transfer client{cfg};
        EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
        server.stop();
    };
    for (const uint16_t error_code: {uint16_t(16), uint16_t(17), uint16_t(18), uint16_t(22), uint16_t(99)}) {
        SCOPED_TRACE(error_code);
        run_case(error_code);
    }

    {
        mock_zone_server server([&zone, &key](const mock_query& query) {
            byte_vector request_mac;
            static_cast<void>(test_verify_request_tsig(query.raw, key, request_mac));
            test_tsig_key wrong_name = key;
            wrong_name.key_name = "other-key.example.";
            vector<byte_vector> answers;
            answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 7)));
            answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 7)));
            byte_vector mac;
            return vector<byte_vector>{test_sign_message(make_message(query.id, 0x8400, query.question, answers),
                                                         wrong_name, request_mac, true, test_now_seconds(), mac)};
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        cfg.tsig_key_name = key.key_name;
        cfg.tsig_algorithm = "hmac-sha256";
        cfg.tsig_secret = key.secret;
        dns_zone_transfer client{cfg};
        EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
        server.stop();
    }
    {
        mock_zone_server server([&zone, &key](const mock_query& query) {
            byte_vector request_mac;
            static_cast<void>(test_verify_request_tsig(query.raw, key, request_mac));
            test_tsig_key wrong_algorithm = key;
            wrong_algorithm.algorithm = "hmac-sha1.";
            vector<byte_vector> answers;
            answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 7)));
            answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 7)));
            byte_vector mac;
            return vector<byte_vector>{test_sign_message(make_message(query.id, 0x8400, query.question, answers),
                                                         wrong_algorithm, request_mac, true, test_now_seconds(), mac)};
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        cfg.tsig_key_name = key.key_name;
        cfg.tsig_algorithm = "hmac-sha256";
        cfg.tsig_secret = key.secret;
        dns_zone_transfer client{cfg};
        EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
        server.stop();
    }
    {
        mock_zone_server server([&zone, &key](const mock_query& query) {
            byte_vector request_mac;
            static_cast<void>(test_verify_request_tsig(query.raw, key, request_mac));
            vector<byte_vector> answers;
            answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 7)));
            answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 7)));
            byte_vector mac;
            return vector<byte_vector>{test_sign_message(
                    make_message(static_cast<uint16_t>(query.id + 1u), 0x8400, query.question, answers), key,
                    request_mac, true, test_now_seconds(), mac)};
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        cfg.tsig_key_name = key.key_name;
        cfg.tsig_algorithm = "hmac-sha256";
        cfg.tsig_secret = key.secret;
        dns_zone_transfer client{cfg};
        EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
        server.stop();
    }
    {
        mock_zone_server server([&zone, &key](const mock_query& query) {
            byte_vector message = make_message(query.id, 0x8400, query.question, {});
            return vector<byte_vector>{test_append_tsig(message, key, byte_vector(33, 0x11), test_now_seconds(), 0)};
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        cfg.tsig_key_name = key.key_name;
        cfg.tsig_algorithm = "hmac-sha256";
        cfg.tsig_secret = key.secret;
        dns_zone_transfer client{cfg};
        EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
        server.stop();
    }
    {
        mock_zone_server server([&zone, &key](const mock_query& query) {
            byte_vector message = make_message(query.id, 0x8400, query.question, {});
            return vector<byte_vector>{test_append_tsig(message, key, byte_vector(5, 0x11), test_now_seconds(), 0)};
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(1000);
        cfg.tsig_key_name = key.key_name;
        cfg.tsig_algorithm = "hmac-sha256";
        cfg.tsig_secret = key.secret;
        dns_zone_transfer client{cfg};
        EXPECT_THROW({ static_cast<void>(client.axfr(zone.view())); }, dns_exception);
        server.stop();
    }
}

TEST(DnsZoneTransfer, TsigRejectsMalformedRecordStructures) {
    const test_tsig_key key;
    struct malformed_case {
        string expected;
        function<byte_vector(const mock_query&)> build;
    };
    const vector<malformed_case> cases = {
            {"Question section exceeds the buffer",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 1);
                 message.push_back(0);
                 return message;
             }},
            {"Resource record exceeds the buffer",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 1);
                 message.push_back(0);
                 return message;
             }},
            {"Resource record data exceeds the buffer",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 1);
                 byte_writer writer(message);
                 writer.write_u8(0).write_be16(1).write_be16(1).write_be32(0).write_be16(100);
                 return message;
             }},
            {"Additional record exceeds the buffer",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 0, 0, 1);
                 byte_writer writer(message);
                 writer.write_u8(0).write_bytes(byte_vector(4, 0));
                 return message;
             }},
            {"Additional record data exceeds the buffer",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 0, 0, 1);
                 byte_writer writer(message);
                 writer.write_u8(0).write_be16(1).write_be16(1).write_be32(0).write_be16(50);
                 return message;
             }},
            {"TSIG class must be ANY",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 0, 0, 1);
                 byte_writer writer(message);
                 writer.write_u8(0).write_be16(250).write_be16(1).write_be32(0).write_be16(0);
                 return message;
             }},
            {"TSIG must be the last additional record",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 0, 0, 2);
                 byte_writer writer(message);
                 writer.write_u8(0).write_be16(250).write_be16(255).write_be32(0).write_be16(0);
                 writer.write_u8(0).write_be16(1).write_be16(1).write_be32(0).write_be16(0);
                 return message;
             }},
            {"TSIG RDATA is truncated",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 0, 0, 1);
                 byte_writer writer(message);
                 writer.write_u8(0).write_be16(250).write_be16(255).write_be32(0).write_be16(1).write_u8(0);
                 return message;
             }},
            {"TSIG MAC exceeds the RDATA",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 0, 0, 1);
                 byte_writer writer(message);
                 writer.write_u8(0).write_be16(250).write_be16(255).write_be32(0).write_be16(11);
                 writer.write_u8(0);
                 for (int index = 0; index < 6; ++index) {
                     writer.write_u8(0);
                 }
                 writer.write_be16(300).write_be16(100);
                 return message;
             }},
            {"TSIG other data length mismatch",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 0, 0, 1);
                 byte_writer writer(message);
                 writer.write_u8(0).write_be16(250).write_be16(255).write_be32(0).write_be16(17);
                 writer.write_u8(0);
                 for (int index = 0; index < 6; ++index) {
                     writer.write_u8(0);
                 }
                 writer.write_be16(300).write_be16(0).write_be16(0).write_be16(0).write_be16(5);
                 return message;
             }},
            {"TSIG is required but the response is unsigned",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 0, 0, 1);
                 byte_writer writer(message);
                 writer.write_bytes(make_rr("other.example", 1, byte_vector(4, 0)));
                 return message;
             }},
            {"TSIG is required but the response is unsigned",
             [](const mock_query& query) { return neforce::test::make_header(query.id, 0x8400, 0, 0, 0, 0); }},
            {"TSIG response is unsigned",
             [&key](const mock_query& query) {
                 const byte_vector message = make_message(query.id, 0x8400, query.question, {});
                 return test_append_tsig(message, key, byte_vector(), test_now_seconds(), 0);
             }},
            {"TSIG BADSIG",
             [&key](const mock_query& query) {
                 const auto request_mac = test_request_mac(query.raw);
                 byte_vector mac;
                 const byte_vector message = make_message(query.id, 0x8400, query.question, {});
                 return test_sign_message(message, key, request_mac, true, test_now_seconds(), mac, {}, 16);
             }},
            {"TSIG MAC verification failed",
             [&key](const mock_query& query) {
                 const byte_vector message = make_message(query.id, 0x8400, query.question, {});
                 return test_append_tsig(message, key, byte_vector(16, 0x11), test_now_seconds(), 0);
             }},
            {"question count must be one", [&key](const mock_query& query) {
                 const auto request_mac = test_request_mac(query.raw);
                 byte_vector mac;
                 const byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 0, 0, 0);
                 return test_sign_message(message, key, request_mac, true, test_now_seconds(), mac);
             }}};
    for (const auto& item: cases) {
        SCOPED_TRACE(item.expected.data());
        const auto error = run_tsig_axfr_error(key, item.build);
        EXPECT_NE(error.find(item.expected), string::npos) << error.data();
    }
}

TEST(DnsZoneTransfer, TsigRejectsMalformedNamesAndCompressionPointers) {
    const test_tsig_key key;
    struct malformed_case {
        string expected;
        function<byte_vector(const mock_query&)> build;
    };
    const vector<malformed_case> cases = {
            {"Truncated compression pointer",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 1);
                 message.push_back(0xC0);
                 return message;
             }},
            {"Compression pointer must point backwards",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 1);
                 message.push_back(0xC0);
                 message.push_back(0x0C);
                 return message;
             }},
            {"Reserved label type",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 1);
                 message.push_back(0x40);
                 return message;
             }},
            {"Domain name exceeds the buffer",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 1);
                 message.push_back(5);
                 message.push_back('a');
                 message.push_back('b');
                 return message;
             }},
            {"Domain name is too long",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 1);
                 for (int label = 0; label < 4; ++label) {
                     message.push_back(63);
                     for (int index = 0; index < 63; ++index) {
                         message.push_back('a');
                     }
                 }
                 return message;
             }},
            {"Domain name is not terminated",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 1);
                 message.push_back(1);
                 message.push_back('a');
                 return message;
             }},
            {"Compressed name in TSIG RDATA",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 0, 0, 1);
                 byte_writer writer(message);
                 writer.write_u8(0).write_be16(250).write_be16(255).write_be32(0).write_be16(2).write_u8(0xC0).write_u8(
                         0);
                 return message;
             }},
            {"TSIG name exceeds the RDATA",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 0, 0, 1);
                 byte_writer writer(message);
                 writer.write_u8(0).write_be16(250).write_be16(255).write_be32(0).write_be16(2).write_u8(5).write_u8(
                         'a');
                 return message;
             }},
            {"TSIG name is not terminated",
             [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 0, 0, 0, 1);
                 byte_writer writer(message);
                 writer.write_u8(0).write_be16(250).write_be16(255).write_be32(0).write_be16(2).write_u8(1).write_u8(
                         'a');
                 return message;
             }},
            {"TSIG is required but the response is unsigned", [](const mock_query& query) {
                 byte_vector message = neforce::test::make_header(query.id, 0x8400, 1, 0, 0, 2);
                 byte_writer writer(message);
                 writer.write_bytes(encode_name("example.com")).write_be16(252).write_be16(1);
                 writer.write_u8(0).write_be16(1).write_be16(1).write_be32(0).write_be16(2).write_u8(0xC0).write_u8(
                         0x0C);
                 writer.write_u8(0xC0).write_u8(0x28).write_be16(1).write_be16(1).write_be32(0).write_be16(0);
                 return message;
             }}};
    for (const auto& item: cases) {
        SCOPED_TRACE(item.expected.data());
        const auto error = run_tsig_axfr_error(key, item.build);
        EXPECT_NE(error.find(item.expected), string::npos) << error.data();
    }
}

TEST(DnsZoneTransfer, TsigAllowsNinetyNineUnsignedResponseMessages) {
    const string zone = "tsig.example";
    const uint32_t serial = 61;
    const test_tsig_key key;

    mock_zone_server server([&zone, serial, &key](const mock_query& query) {
        const auto request_mac = test_request_mac(query.raw);
        const uint64_t now = test_now_seconds();
        vector<byte_vector> messages;
        vector<byte_vector> first;
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        first.push_back(make_rr("first." + zone, 1, make_a_rdata("192.0.2.61")));
        byte_vector first_mac;
        messages.push_back(test_sign_message(make_message(query.id, 0x8400, query.question, first), key, request_mac,
                                             true, now, first_mac));
        byte_vector pending;
        for (int index = 0; index < 99; ++index) {
            vector<byte_vector> middle;
            middle.push_back(make_rr("extra." + zone, 1, make_a_rdata("192.0.2.62")));
            const byte_vector message = make_message(query.id, 0x8400, {}, middle);
            pending.insert(pending.end(), message.begin(), message.end());
            messages.push_back(message);
        }
        vector<byte_vector> last;
        last.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        byte_vector last_mac;
        messages.push_back(test_sign_message(make_message(query.id, 0x8400, {}, last), key, first_mac, false, now,
                                             last_mac, pending));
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
    dns_zone_transfer client(cfg);

    const auto result = client.axfr(zone.view());
    server.stop();
    ASSERT_EQ(result.records.size(), 101u);
    EXPECT_EQ(result.records.front().type, dns_record::SOA);
    EXPECT_EQ(result.records[1].data, "192.0.2.61");
    EXPECT_EQ(result.records[2].data, "192.0.2.62");
    EXPECT_EQ(result.records.back().data, "192.0.2.62");
    EXPECT_EQ(result.current_serial, serial);
}

TEST(DnsZoneTransfer, TsigRejectsTooManyUnsignedResponseMessages) {
    const string zone = "tsig.example";
    const uint32_t serial = 62;
    const test_tsig_key key;

    mock_zone_server server([&zone, serial, &key](const mock_query& query) {
        const auto request_mac = test_request_mac(query.raw);
        const uint64_t now = test_now_seconds();
        vector<byte_vector> messages;
        vector<byte_vector> first;
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        byte_vector first_mac;
        messages.push_back(test_sign_message(make_message(query.id, 0x8400, query.question, first), key, request_mac,
                                             true, now, first_mac));
        for (int index = 0; index < 100; ++index) {
            vector<byte_vector> middle;
            middle.push_back(make_rr("extra." + zone, 1, make_a_rdata("192.0.2.63")));
            messages.push_back(make_message(query.id, 0x8400, {}, middle));
        }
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
    dns_zone_transfer client(cfg);

    string error;
    try {
        static_cast<void>(client.axfr(zone.view()));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    server.stop();
    EXPECT_NE(error.find("Too many consecutive response messages without a TSIG"), string::npos) << error.data();
}

TEST(DnsZoneTransfer, TsigRequiresSignatureOnFinalMessage) {
    const string zone = "tsig.example";
    const uint32_t serial = 63;
    const test_tsig_key key;

    mock_zone_server server([&zone, serial, &key](const mock_query& query) {
        const auto request_mac = test_request_mac(query.raw);
        const uint64_t now = test_now_seconds();
        vector<byte_vector> first;
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        first.push_back(make_rr("first." + zone, 1, make_a_rdata("192.0.2.64")));
        byte_vector first_mac;
        vector<byte_vector> messages;
        messages.push_back(test_sign_message(make_message(query.id, 0x8400, query.question, first), key, request_mac,
                                             true, now, first_mac));
        vector<byte_vector> last;
        last.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        messages.push_back(make_message(query.id, 0x8400, {}, last));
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
    dns_zone_transfer client(cfg);

    string error;
    try {
        static_cast<void>(client.axfr(zone.view()));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    server.stop();
    EXPECT_NE(error.find("TSIG is missing on the final zone transfer message"), string::npos) << error.data();
}

TEST(DnsZoneTransfer, TsigKeyNamesRespectEncodingBoundaries) {
    const string zone = "example.com";
    const uint32_t serial = 77;
    const string label63a(63, 'a');
    const string label63b(63, 'b');
    const string label63c(63, 'c');
    const string label61d(61, 'd');
    const vector<string> names = {".", "xfer-key.example..", label63a + ".example", "example." + label63b,
                                  label63a + "." + label63b + "." + label63c + "." + label61d};
    for (const auto& name: names) {
        SCOPED_TRACE(name.data());
        test_tsig_key key;
        key.key_name = name;
        mock_zone_server server(make_signed_axfr_responder(zone, serial, key));
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(3000);
        cfg.tsig_key_name = key.key_name;
        cfg.tsig_algorithm = "hmac-sha256";
        cfg.tsig_secret = key.secret;
        dns_zone_transfer client(cfg);
        const auto result = client.axfr(zone.view());
        server.stop();
        ASSERT_EQ(result.records.size(), 2u);
        EXPECT_EQ(result.current_serial, serial);
    }
}

TEST(DnsZoneTransfer, TsigSupportsRootKeyName) {
    const string zone = "tsig.example";
    const uint32_t serial = 79;
    test_tsig_key key;
    key.key_name = ".";
    atomic<bool> request_verified{false};

    mock_zone_server server([&zone, serial, &key, &request_verified](const mock_query& query) {
        byte_vector request_mac;
        request_verified = test_verify_request_tsig(query.raw, key, request_mac);
        const uint64_t now = test_now_seconds();
        vector<byte_vector> first;
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        first.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.79")));
        byte_vector first_mac;
        vector<byte_vector> messages;
        messages.push_back(test_sign_message(make_message(query.id, 0x8400, query.question, first), key, request_mac,
                                             true, now, first_mac));
        vector<byte_vector> second;
        second.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        byte_vector second_mac;
        messages.push_back(
                test_sign_message(make_message(query.id, 0x8400, {}, second), key, first_mac, false, now, second_mac));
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
    dns_zone_transfer client(cfg);
    const auto result = client.axfr(zone.view());
    server.stop();
    EXPECT_TRUE(request_verified.load());
    ASSERT_EQ(result.records.size(), 2u);
    EXPECT_EQ(result.records[1].data, "192.0.2.79");
    EXPECT_EQ(result.current_serial, serial);
}

TEST(DnsZoneTransfer, TsigAcceptsTruncatedResponseMacs) {
    const string zone = "tsig.example";
    const uint32_t serial = 80;
    struct algorithm_case {
        string name;
        string key_algorithm;
        size_t mac_length;
    };
    const vector<algorithm_case> cases = {{"hmac-sha256", "hmac-sha256.", 16}, {"hmac-sha512", "hmac-sha512.", 32}};
    for (const auto& item: cases) {
        SCOPED_TRACE(item.name.data());
        test_tsig_key key;
        key.algorithm = item.key_algorithm;
        mock_zone_server server([&zone, serial, &key, item](const mock_query& query) {
            const auto request_mac = test_request_mac(query.raw);
            const uint64_t now = test_now_seconds();
            vector<byte_vector> first;
            first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
            first.push_back(make_rr("www." + zone, 1, make_a_rdata("192.0.2.80")));
            byte_vector first_mac;
            vector<byte_vector> messages;
            messages.push_back(test_sign_message(make_message(query.id, 0x8400, query.question, first), key,
                                                 request_mac, true, now, first_mac, {}, 0, {}, item.mac_length));
            vector<byte_vector> second;
            second.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
            byte_vector second_mac;
            messages.push_back(test_sign_message(make_message(query.id, 0x8400, {}, second), key, first_mac, false, now,
                                                 second_mac, {}, 0, {}, item.mac_length));
            return messages;
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(3000);
        cfg.tsig_key_name = key.key_name;
        cfg.tsig_algorithm = item.name;
        cfg.tsig_secret = key.secret;
        dns_zone_transfer client(cfg);
        const auto result = client.axfr(zone.view());
        server.stop();
        ASSERT_EQ(result.records.size(), 2u);
        EXPECT_EQ(result.records[1].data, "192.0.2.80");
        EXPECT_EQ(result.current_serial, serial);
    }
}

TEST(DnsZoneTransfer, TsigRejectsShortTruncatedResponseMac) {
    const test_tsig_key key;
    const auto error = run_tsig_axfr_error(key, [&key](const mock_query& query) {
        const auto request_mac = test_request_mac(query.raw);
        byte_vector mac;
        const byte_vector message = make_message(query.id, 0x8400, query.question, {});
        return test_sign_message(message, key, request_mac, true, test_now_seconds(), mac, {}, 0, {}, 15);
    });
    EXPECT_NE(error.find("TSIG MAC is truncated below the RFC 8945 minimum"), string::npos) << error.data();
}

TEST(DnsZoneTransfer, TsigRejectsTamperedTruncatedResponseMac) {
    const test_tsig_key key;
    const auto error = run_tsig_axfr_error(key, [&key](const mock_query& query) {
        const auto request_mac = test_request_mac(query.raw);
        byte_vector mac;
        const byte_vector message = make_message(query.id, 0x8400, query.question, {});
        return test_sign_message(message, key, request_mac, true, test_now_seconds(), mac, {}, 0, {}, 16, true);
    });
    EXPECT_NE(error.find("TSIG MAC verification failed"), string::npos) << error.data();
}

TEST(DnsZoneTransfer, TsigRejectsInvalidKeyNameLayouts) {
    struct invalid_case {
        string name;
        string expected;
    };
    const vector<invalid_case> cases = {
            {string(64, 'a') + ".example", "Invalid label length in zone name"},
            {"example." + string(64, 'b'), "Invalid label length in zone name"},
            {"a..b", "Invalid label length in zone name"},
            {"..", "Invalid zone name length"},
            {string(63, 'a') + "." + string(63, 'b') + "." + string(63, 'c') + "." + string(62, 'd'),
             "Invalid zone name length"}};
    for (const auto& item: cases) {
        SCOPED_TRACE(item.name.data());
        test_tsig_key key;
        key.key_name = item.name;
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = ports{1};
        cfg.timeout = milliseconds(100);
        cfg.tsig_key_name = key.key_name;
        cfg.tsig_algorithm = "hmac-sha256";
        cfg.tsig_secret = key.secret;
        dns_zone_transfer client(cfg);
        string error;
        try {
            static_cast<void>(client.axfr("example.com"));
        } catch (const dns_exception& e) {
            error = e.what();
        }
        EXPECT_NE(error.find(item.expected), string::npos) << error.data();
    }
}

TEST(DnsZoneTransfer, TsigNormalizesAlgorithmNamesAndFudgeBoundaries) {
    const string zone = "tsig.example";
    const uint32_t serial = 78;
    const test_tsig_key key;
    mock_zone_server server(make_signed_axfr_responder(zone, serial, key));
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    cfg.tsig_key_name = key.key_name;
    cfg.tsig_algorithm = "HMAC-SHA256..";
    cfg.tsig_secret = key.secret;
    cfg.tsig_fudge = seconds(65535);
    dns_zone_transfer client(cfg);
    const auto result = client.axfr(zone.view());
    server.stop();
    ASSERT_EQ(result.records.size(), 2u);
    EXPECT_EQ(result.current_serial, serial);

    dns_zone_transfer::config zero_fudge;
    zero_fudge.tsig_key_name = key.key_name;
    zero_fudge.tsig_secret = key.secret;
    zero_fudge.tsig_fudge = seconds(0);
    EXPECT_NO_THROW(dns_zone_transfer valid(zero_fudge));

    dns_zone_transfer::config huge_fudge;
    huge_fudge.tsig_key_name = key.key_name;
    huge_fudge.tsig_secret = key.secret;
    huge_fudge.tsig_fudge = seconds(65536);
    EXPECT_THROW(dns_zone_transfer invalid(huge_fudge), dns_exception);

    dns_zone_transfer::config root_algorithm;
    root_algorithm.tsig_key_name = key.key_name;
    root_algorithm.tsig_secret = key.secret;
    root_algorithm.tsig_algorithm = ".";
    EXPECT_THROW(dns_zone_transfer invalid(root_algorithm), dns_exception);
}

TEST(DnsZoneTransfer, QuestionNameMatchingAcceptsTrailingDotsAndCaseDifferences) {
    const uint32_t serial = 42;
    struct name_case {
        string zone;
        function<byte_vector(const mock_query&)> question;
    };
    const vector<name_case> cases = {
            {"example.com.", [](const mock_query& query) { return query.question; }},
            {"example.com", [](const mock_query& /* query */) { return make_question("EXAMPLE.COM", 252); }},
            {"example.com", [](const mock_query& /* query */) {
                 byte_vector question;
                 byte_writer writer(question);
                 writer.write_u8(12).write_string("example.com.").write_u8(0).write_be16(252).write_be16(1);
                 return question;
             }}};
    for (const auto& item: cases) {
        SCOPED_TRACE(item.zone.data());
        mock_zone_server server([&item, serial](const mock_query& query) {
            return make_axfr_messages(query, item.zone, serial, item.question(query));
        });
        ASSERT_TRUE(server.start());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = server.port();
        cfg.timeout = milliseconds(3000);
        dns_zone_transfer client(cfg);
        const auto result = client.axfr(item.zone.view());
        server.stop();
        ASSERT_EQ(result.records.size(), 2u);
        EXPECT_EQ(result.current_serial, serial);
    }
}

TEST(DnsZoneTransfer, RejectsQuestionNameThatDiffersAtCharacterLevel) {
    const string zone = "example.com";
    mock_zone_server server([&zone](const mock_query& query) {
        return make_axfr_messages(query, zone, 42, make_question("example.con", 252));
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client(cfg);
    string error;
    try {
        static_cast<void>(client.axfr(zone.view()));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    server.stop();
    EXPECT_NE(error.find("QNAME does not match"), string::npos) << error.data();
}

TEST(DnsZoneTransfer, RejectsQuestionWithoutTypeAndClass) {
    const string zone = "example.com";
    mock_zone_server server([&zone](const mock_query& query) {
        byte_vector body = neforce::test::make_header(query.id, 0x8400, 1);
        byte_writer writer(body);
        writer.write_bytes(encode_name(zone));
        return vector<byte_vector>{body};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client(cfg);
    string error;
    try {
        static_cast<void>(client.axfr(zone.view()));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    server.stop();
    EXPECT_NE(error.find("Zone transfer question exceeds the buffer"), string::npos) << error.data();
}

TEST(DnsZoneTransfer, IxfrClassifiesRepeatedCurrentSerialAsFullTransfer) {
    const string zone = "example.com";
    const uint32_t current_serial = 102;
    mock_zone_server server([&zone, current_serial](const mock_query& query) {
        vector<byte_vector> answers;
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        answers.push_back(make_rr("host." + zone, 1, make_a_rdata("192.0.2.9")));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        return vector<byte_vector>{make_message(query.id, 0x8400, query.question, answers)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client(cfg);
    const auto result = client.ixfr(zone.view(), 100);
    server.stop();
    EXPECT_FALSE(result.incremental);
    EXPECT_EQ(result.current_serial, current_serial);
    ASSERT_EQ(result.records.size(), 3u);
    EXPECT_EQ(result.records[0].type, dns_record::SOA);
    EXPECT_EQ(result.records[1].type, dns_record::SOA);
    EXPECT_EQ(result.records[2].data, "192.0.2.9");
    EXPECT_TRUE(result.deleted.empty());
    EXPECT_TRUE(result.added.empty());
}

TEST(DnsZoneTransfer, IxfrAcceptsRootZoneName) {
    const string zone = ".";
    const uint32_t serial = 5;
    mock_zone_server server([&zone, serial](const mock_query& query) {
        byte_vector question;
        byte_writer writer(question);
        writer.write_u8(1).write_u8('.').write_u8(0).write_be16(251).write_be16(1);
        vector<byte_vector> answers;
        answers.push_back(make_rr(zone, 6, make_soa_rdata(".", ".", serial)));
        return vector<byte_vector>{make_message(query.id, 0x8400, question, answers)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client(cfg);
    const auto result = client.ixfr(zone.view(), serial);
    server.stop();
    EXPECT_TRUE(result.incremental);
    EXPECT_EQ(result.current_serial, serial);
    EXPECT_EQ(result.previous_serial, serial);
    EXPECT_TRUE(result.records.empty());
}

TEST(DnsZoneTransfer, IxfrRejectsSerialDifferenceAtHalfRange) {
    const string zone = "example.com";
    const uint32_t old_serial = 100;
    const uint32_t new_serial = 0x80000064U;
    const uint32_t current_serial = 102;
    mock_zone_server server([&zone, old_serial, new_serial, current_serial](const mock_query& query) {
        vector<byte_vector> answers;
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, old_serial)));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, new_serial)));
        answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
        return vector<byte_vector>{make_message(query.id, 0x8400, query.question, answers)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    cfg.ixfr_fallback_to_axfr = false;
    dns_zone_transfer client(cfg);
    string error;
    try {
        static_cast<void>(client.ixfr(zone.view(), old_serial));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    server.stop();
    EXPECT_NE(error.find("does not advance (RFC 1982)"), string::npos) << error.data();
}

TEST(DnsZoneTransfer, IxfrFallsBackToAxfrOnMalformedDelta) {
    const string zone = "example.com";
    const uint32_t current_serial = 104;
    atomic<int> ixfr_count{0};
    atomic<int> axfr_count{0};
    mock_zone_server server([&](const mock_query& query) {
        if (test_query_type(query.raw) == 251) {
            ixfr_count.store(ixfr_count.load() + 1);
            vector<byte_vector> answers;
            answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
            answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 103)));
            answers.push_back(make_rr("host." + zone, 1, make_a_rdata("192.0.2.10")));
            answers.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, current_serial)));
            return vector<byte_vector>{make_message(query.id, 0x8400, query.question, answers)};
        }
        axfr_count.store(axfr_count.load() + 1);
        return make_axfr_messages(query, zone, current_serial, query.question);
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client(cfg);
    const auto result = client.ixfr(zone.view(), 103);
    server.stop();
    EXPECT_EQ(ixfr_count.load(), 1);
    EXPECT_EQ(axfr_count.load(), 1);
    EXPECT_FALSE(result.incremental);
    EXPECT_EQ(result.current_serial, current_serial);
    ASSERT_EQ(result.records.size(), 2u);
}

TEST(DnsZoneTransfer, IxfrDoesNotFallBackOnConnectionClose) {
    const string zone = "example.com";
    mock_zone_server server([](const mock_query& /* query */) { return vector<byte_vector>{}; });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client(cfg);
    string error;
    try {
        static_cast<void>(client.ixfr(zone.view(), 100));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    server.stop();
    EXPECT_NE(error.find("closed before any response"), string::npos) << error.data();
    EXPECT_EQ(test_query_type(server.last_query().raw), 251);
}

TEST(DnsZoneTransfer, IxfrDoesNotFallBackOnTsigError) {
    const string zone = "tsig.example";
    const test_tsig_key key;
    mock_zone_server server([&key](const mock_query& query) {
        const byte_vector message = make_message(query.id, 0x8400, query.question, {});
        test_tsig_key wrong = key;
        wrong.key_name = "other-key.example.";
        return vector<byte_vector>{test_append_tsig(message, wrong, byte_vector(), test_now_seconds(), 0)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    cfg.tsig_key_name = key.key_name;
    cfg.tsig_algorithm = "hmac-sha256";
    cfg.tsig_secret = key.secret;
    dns_zone_transfer client(cfg);
    string error;
    try {
        static_cast<void>(client.ixfr(zone.view(), 100));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    server.stop();
    EXPECT_NE(error.find("TSIG key name does not match the configured key"), string::npos) << error.data();
    EXPECT_EQ(test_query_type(server.last_query().raw), 251);
}

TEST(DnsZoneTransfer, ZeroTotalTimeoutDisablesDeadline) {
    const string zone = "example.com";
    mock_zone_server server(
            [&zone](const mock_query& query) { return make_axfr_messages(query, zone, 42, query.question); });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    cfg.total_timeout = milliseconds(0);
    dns_zone_transfer client(cfg);
    const auto result = client.axfr(zone.view());
    server.stop();
    ASSERT_EQ(result.records.size(), 2u);
    EXPECT_EQ(result.current_serial, 42);
}

TEST(DnsZoneTransfer, DeadlineStopsSlowRecordConsumer) {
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
    cfg.timeout = milliseconds(5000);
    cfg.total_timeout = milliseconds(500);
    dns_zone_transfer client(cfg);
    string error;
    try {
        static_cast<void>(client.axfr(
                zone.view(), [](const dns_record& /* record */) { this_thread::sleep_for(milliseconds(800)); }));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    server.stop();
    EXPECT_NE(error.find("DNS query timeout"), string::npos) << error.data();
}

TEST(DnsZoneTransfer, DeadlineBudgetRoundsSubMillisecondRemainder) {
    const string zone = "example.com";
    const milliseconds total_timeout = milliseconds(500);
    const auto started = steady_clock::now();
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
    cfg.timeout = milliseconds(5000);
    cfg.total_timeout = total_timeout;
    dns_zone_transfer client(cfg);
    bool callback_ran = false;
    string error;
    try {
        static_cast<void>(client.axfr(zone.view(), [&](const dns_record& /* record */) {
            if (callback_ran) {
                return;
            }
            callback_ran = true;
            const auto target = started + total_timeout - microseconds(900);
            while (steady_clock::now() < target) {
            }
        }));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    server.stop();
    EXPECT_TRUE(callback_ran);
    const bool ended = error.find("ended before the closing SOA") != string::npos;
    const bool timed_out = error.find("DNS query timeout") != string::npos;
    EXPECT_TRUE(ended || timed_out) << error.data();
}

TEST(DnsZoneTransfer, ConnectionRefusedChecksDeadline) {
    tcp_acceptor probe;
    const auto bind = ip_address::parse("127.0.0.1", ports(0u));
    ASSERT_TRUE(bind);
    ASSERT_NO_THROW(probe.open(*bind, 1));
    const auto local = probe.local_endpoint();
    ASSERT_TRUE(local);
    const auto closed_port = local->port();
    probe.close();

    const milliseconds totals[] = {milliseconds(0), milliseconds(120000)};
    for (const auto total: totals) {
        SCOPED_TRACE(total.count());
        dns_zone_transfer::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = closed_port;
        cfg.timeout = milliseconds(300);
        cfg.total_timeout = total;
        dns_zone_transfer client(cfg);
        string error;
        try {
            static_cast<void>(client.axfr("example.com"));
        } catch (const dns_exception& e) {
            error = e.what();
        }
        EXPECT_NE(error.find("Network error"), string::npos) << error.data();
    }
}

TEST(DnsZoneTransfer, AxfrTransfersOverIpv6) {
    const string zone = "example.com";
    mock_zone_server server(
            [&zone](const mock_query& query) { return make_axfr_messages(query, zone, 43, query.question); }, "::1");
    if (!server.start()) {
        GTEST_SKIP() << "IPv6 loopback is not available";
    }

    dns_zone_transfer::config cfg;
    cfg.server = "::1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client(cfg);
    const auto result = client.axfr(zone.view());
    server.stop();
    ASSERT_EQ(result.records.size(), 2u);
    EXPECT_EQ(result.current_serial, 43);
}

TEST(DnsZoneTransfer, DotUsesServerNameFallbackWhenNoNameConfigured) {
    const string zone = "secure.example";
    const uint32_t serial = 88;
    reactor server_context;
    ssl_server server(ports(0), server_context, 1);
    if (!server.load_certificate(server_cert, server_key)) {
        GTEST_SKIP() << "TLS test certificate is not available";
    }
    server.set_client_handler([zone, serial](unique_ptr<tcp_socket> client) {
        const zone_responder responder = [zone, serial](const mock_query& query) {
            return make_axfr_messages(query, zone, serial, query.question);
        };
        serve_zone_transfer(*client, responder);
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.dot_port = server.port();
    cfg.timeout = milliseconds(5000);
    cfg.use_tls = true;
    cfg.tls_server_name = "";
    cfg.verify_tls = false;
    dns_zone_transfer client(cfg);
    const auto result = client.axfr(zone.view());
    server.stop();
    ASSERT_EQ(result.records.size(), 2u);
    EXPECT_EQ(result.current_serial, serial);
}

TEST(DnsZoneTransfer, DotRejectsUntrustedServerCertificate) {
    const string zone = "secure.example";
    reactor server_context;
    ssl_server server(ports(0), server_context, 1);
    if (!server.load_certificate(server_cert, server_key)) {
        GTEST_SKIP() << "TLS test certificate is not available";
    }
    server.set_client_handler([zone](unique_ptr<tcp_socket> client) {
        const zone_responder responder = [zone](const mock_query& query) {
            return make_axfr_messages(query, zone, 89, query.question);
        };
        serve_zone_transfer(*client, responder);
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.dot_port = server.port();
    cfg.timeout = milliseconds(5000);
    cfg.use_tls = true;
    cfg.tls_server_name = "invalid.invalid";
    cfg.verify_tls = true;
    dns_zone_transfer client(cfg);
    string error;
    try {
        static_cast<void>(client.axfr(zone.view()));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    server.stop();
    EXPECT_NE(error.find("Network error"), string::npos) << error.data();
}

TEST(DnsZoneTransfer, RejectsTruncatedConnectionFraming) {
    const string zone = "example.com";
    raw_zone_server prefix_server([](tcp_socket& client, const mock_query& /* query */) {
        const byte_t data[] = {0};
        client.send_all(memory_view<const char>(reinterpret_cast<const char*>(data), sizeof(data)));
    });
    ASSERT_TRUE(prefix_server.start());
    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = prefix_server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client(cfg);
    string error;
    try {
        static_cast<void>(client.axfr(zone.view()));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    prefix_server.stop();
    EXPECT_NE(error.find("closed inside a length prefix"), string::npos) << error.data();

    raw_zone_server body_server([](tcp_socket& client, const mock_query& /* query */) {
        const byte_t data[] = {0x00, 0x14, 0x01, 0x02, 0x03, 0x04};
        client.send_all(memory_view<const char>(reinterpret_cast<const char*>(data), sizeof(data)));
    });
    ASSERT_TRUE(body_server.start());
    cfg.port = body_server.port();
    dns_zone_transfer second(cfg);
    error.clear();
    try {
        static_cast<void>(second.axfr(zone.view()));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    body_server.stop();
    EXPECT_NE(error.find("closed inside a DNS message"), string::npos) << error.data();
}

TEST(DnsZoneTransfer, RejectsTransferExceedingMaximumMessageCount) {
    const string zone = "example.com";
    mock_zone_server server([&zone](const mock_query& query) {
        const uint32_t serial = 42;
        vector<byte_vector> messages;
        messages.reserve(65537);
        vector<byte_vector> first;
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        messages.push_back(make_message(query.id, 0x8400, query.question, first));
        for (int index = 0; index < 65535; ++index) {
            messages.push_back(make_message(query.id, 0x8400, {}, {}));
        }
        vector<byte_vector> last;
        last.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, serial)));
        messages.push_back(make_message(query.id, 0x8400, {}, last));
        return messages;
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(5000);
    dns_zone_transfer client(cfg);
    string error;
    try {
        static_cast<void>(client.axfr(zone.view()));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    server.stop();
    EXPECT_NE(error.find("Zone transfer exceeds the maximum message count"), string::npos) << error.data();
}

TEST(DnsZoneTransfer, ClosingSoaMustMatchFirstSoaSerial) {
    const string zone = "example.com";
    mock_zone_server server([&zone](const mock_query& query) {
        vector<byte_vector> first;
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 10)));
        first.push_back(make_rr("host." + zone, 1, make_a_rdata("192.0.2.1")));
        first.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 11)));
        vector<byte_vector> second;
        second.push_back(make_rr(zone, 6, make_soa_rdata("ns1." + zone, "admin." + zone, 10)));
        return vector<byte_vector>{make_message(query.id, 0x8400, query.question, first),
                                   make_message(query.id, 0x8400, {}, second)};
    });
    ASSERT_TRUE(server.start());

    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = server.port();
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client(cfg);
    const auto result = client.axfr(zone.view());
    server.stop();
    EXPECT_EQ(result.current_serial, 10);
    ASSERT_EQ(result.records.size(), 3u);
    EXPECT_EQ(result.records[2].type, dns_record::SOA);
}
