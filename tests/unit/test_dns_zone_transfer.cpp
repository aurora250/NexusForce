#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/dns/dns_zone_transfer.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_server.hpp>
#include <NeForce/network/util/ip_address.hpp>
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

    void serve_zone_transfer(tcp_socket& client, const zone_responder& responder) {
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
            const auto deadline = steady_clock::now() + seconds(5);
            optional<tcp_socket> accepted;
            while (running_ && steady_clock::now() < deadline) {
                accepted = acceptor_.accept_nonblock();
                if (accepted) {
                    break;
                }
                this_thread::sleep_for(milliseconds(2));
            }
            if (!accepted) {
                return;
            }
            accepted->set_nonblocking(false);
            const zone_responder recording = [this](const mock_query& query) {
                save_query(query);
                return responder_(query);
            };
            serve_zone_transfer(*accepted, recording);
        }

        zone_responder responder_;
        tcp_acceptor acceptor_;
        ports port_{};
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

    const auto result = client.ixfr(zone.view(), client_serial);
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
    dns_zone_transfer client{cfg};

    EXPECT_THROW({ static_cast<void>(client.ixfr(zone.view(), 100)); }, dns_exception);
    server.stop();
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
        return vector<byte_vector>{
                make_message(static_cast<uint16_t>(query.id + 1u), 0x8400, query.question, answers)};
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
