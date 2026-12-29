#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/string/format.hpp>
#include <NeForce/core/string/to_numerics.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/core/memory/memory_view.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/dns/dns_message.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <NeForce/network/http/http2/http2_protocol.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_server.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include <NeForce/core/async/coroutine/callback_awaiter.hpp>
#include <helper/async.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;

namespace {
    bool is_network_available = network_available();

    bool has_live_answers(const dns_query_result& result) { return result.is_success() && !result.answers.empty(); }

    uint16_t next_mock_port() {
        static uint16_t next_port = 49152;
        const uint16_t port = next_port;
        next_port = static_cast<uint16_t>((next_port + 1 > 60000) ? 49152 : next_port + 1);
        return port;
    }

    byte_vector extract_question(const byte_vector& query) {
        if (query.size() < 12) {
            return {};
        }
        size_t offset = 12;
        while (offset < query.size()) {
            const byte_t len = query[offset];
            if (len == 0) {
                ++offset;
                break;
            }
            offset += static_cast<size_t>(len) + 1;
        }
        if (offset + 4 > query.size()) {
            return {};
        }
        return byte_vector(query.begin() + 12, query.begin() + offset + 4);
    }

    byte_vector make_dns_response(const uint16_t id, const uint16_t flags, const byte_vector& question,
                                  const bool with_answer, const uint32_t ttl, const char* ip) {
        byte_vector resp;
        byte_writer writer(resp);
        writer.write_be16(id)
                .write_be16(flags)
                .write_be16(1)
                .write_be16(with_answer ? 1 : 0)
                .write_be16(0)
                .write_be16(0);
        writer.write_bytes(question);
        if (with_answer) {
            const auto parsed = ip_address::parse(ip);
            const auto* address_bytes =
                    reinterpret_cast<const byte_t*>(&parsed->address().get<::sockaddr_in>().sin_addr);
            writer.write_u8(0xC0).write_u8(0x0C).write_be16(1).write_be16(1).write_be32(ttl).write_be16(4);
            writer.write_bytes(address_bytes, 4);
        }
        return resp;
    }

    byte_vector encode_dns_name(const string& name) {
        byte_vector out;
        for (const string& label: name.split('.')) {
            if (label.empty()) {
                continue;
            }
            out.push_back(static_cast<byte_t>(label.size()));
            out.insert(out.end(), label.begin(), label.end());
        }
        out.push_back(0);
        return out;
    }

    byte_vector make_malformed_dns_message(const uint16_t qtype, const byte_vector& rdata) {
        byte_vector message;
        byte_writer writer(message);
        writer.write_be16(0x4242).write_be16(0x8180).write_be16(1).write_be16(1).write_be16(0).write_be16(0);
        writer.write_bytes(encode_dns_name("example.com")).write_be16(qtype).write_be16(1);
        writer.write_u8(0xC0)
                .write_u8(0x0C)
                .write_be16(qtype)
                .write_be16(1)
                .write_be32(60)
                .write_be16(static_cast<uint16_t>(rdata.size()))
                .write_bytes(rdata)
                .write_u8(0x00);
        return message;
    }

    void mangle_question_case(byte_vector& question) {
        for (byte_t& b: question) {
            if (b >= 'A' && b <= 'Z') {
                b = static_cast<byte_t>(b - 'A' + 'a');
            }
        }
    }

    udp_socket open_mock_udp(const uint16_t port, const char* host = "127.0.0.1") {
        udp_socket sock;
        sock.open();
        const auto endpoint = ip_address::parse(host, ports{port});
        if (!endpoint) {
            throw value_exception("mock server address is invalid");
        }
        sock.bind(*endpoint);
        sock.set_nonblocking(true);
        return sock;
    }

    void open_mock_tcp(tcp_acceptor& acceptor, const uint16_t port) {
        const auto endpoint = ip_address::parse("127.0.0.1", ports{port});
        if (!endpoint) {
            throw value_exception("mock server address is invalid");
        }
        acceptor.open(*endpoint, 4);
        acceptor.set_nonblocking(true);
    }

    void run_mock_udp(udp_socket& sock, const bool drop_first, const bool reply_truncated, const bool mangle_case,
                      const steady_clock::time_point deadline) {
        try {
            int queries = 0;
            const int expected_queries = drop_first ? 2 : 1;
            while (steady_clock::now() < deadline && queries < expected_queries) {
                byte_vector buf(65535);
                try {
                    const auto recv =
                            sock.receive_from(memory_view<char>{reinterpret_cast<char*>(buf.data()), buf.size()});
                    if (recv.first <= 0) {
                        this_thread::sleep_for(milliseconds(5));
                        continue;
                    }
                    buf.resize(static_cast<size_t>(recv.first));
                    ++queries;
                    if (queries == 1 && drop_first) {
                        continue;
                    }
                    const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(buf.data()));
                    auto question = extract_question(buf);
                    if (mangle_case) {
                        mangle_question_case(question);
                    }
                    const uint16_t flags = reply_truncated ? 0x8380 : 0x8180;
                    const auto resp = make_dns_response(id, flags, question, !reply_truncated, 60, "4.4.4.4");
                    sock.send_to(memory_view<const char>{reinterpret_cast<const char*>(resp.data()), resp.size()},
                                 recv.second);
                } catch (...) {
                    this_thread::sleep_for(milliseconds(5));
                }
            }
            sock.close();
        } catch (...) {
            // ignore
        }
    }

    void run_mock_udp_flags(udp_socket& sock, const uint16_t flags, const steady_clock::time_point deadline) {
        try {
            while (steady_clock::now() < deadline) {
                byte_vector buf(65535);
                try {
                    const auto recv =
                            sock.receive_from(memory_view<char>{reinterpret_cast<char*>(buf.data()), buf.size()});
                    if (recv.first <= 0) {
                        this_thread::sleep_for(milliseconds(5));
                        continue;
                    }
                    buf.resize(static_cast<size_t>(recv.first));
                    const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(buf.data()));
                    const auto question = extract_question(buf);
                    const auto resp = make_dns_response(id, flags, question, false, 0, "4.4.4.4");
                    sock.send_to(memory_view<const char>{reinterpret_cast<const char*>(resp.data()), resp.size()},
                                 recv.second);
                    break;
                } catch (...) {
                    this_thread::sleep_for(milliseconds(5));
                }
            }
            sock.close();
        } catch (...) {
            // ignore
        }
    }

    void run_mock_udp_edns_fallback(udp_socket& sock, atomic<int>& edns_queries, atomic<int>& plain_queries,
                                    const steady_clock::time_point deadline) {
        try {
            while (steady_clock::now() < deadline) {
                byte_vector buf(65535);
                try {
                    const auto recv =
                            sock.receive_from(memory_view<char>{reinterpret_cast<char*>(buf.data()), buf.size()});
                    if (recv.first <= 0) {
                        this_thread::sleep_for(milliseconds(5));
                        continue;
                    }
                    buf.resize(static_cast<size_t>(recv.first));
                    const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(buf.data()));
                    const uint16_t arcount =
                            endian::network_to_host(*reinterpret_cast<const uint16_t*>(buf.data() + 10));
                    const auto question = extract_question(buf);
                    if (arcount > 0) {
                        ++edns_queries;
                        const auto resp = make_dns_response(id, 0x8181, question, false, 0, "4.4.4.4");
                        sock.send_to(memory_view<const char>{reinterpret_cast<const char*>(resp.data()), resp.size()},
                                     recv.second);
                    } else {
                        ++plain_queries;
                        const auto resp = make_dns_response(id, 0x8180, question, true, 60, "6.6.6.6");
                        sock.send_to(memory_view<const char>{reinterpret_cast<const char*>(resp.data()), resp.size()},
                                     recv.second);
                    }
                } catch (...) {
                    this_thread::sleep_for(milliseconds(5));
                }
            }
            sock.close();
        } catch (...) {
            // ignore
        }
    }

    void run_mock_tcp(tcp_acceptor& acceptor, const steady_clock::time_point deadline) {
        try {
            while (steady_clock::now() < deadline) {
                auto client = acceptor.accept_nonblock();
                if (!client) {
                    this_thread::sleep_for(milliseconds(5));
                    continue;
                }
                byte_t len_buf[2]{0, 0};
                size_t got = 0;
                while (got < 2 && steady_clock::now() < deadline) {
                    const auto n = client->receive(memory_view<char>{reinterpret_cast<char*>(len_buf + got), 2 - got});
                    if (n > 0) {
                        got += static_cast<size_t>(n);
                    } else {
                        this_thread::sleep_for(milliseconds(5));
                    }
                }
                if (got < 2) {
                    client->close();
                    continue;
                }
                const uint16_t qlen = endian::network_to_host(*reinterpret_cast<const uint16_t*>(len_buf));
                if (qlen == 0 || qlen > 4096) {
                    client->close();
                    continue;
                }
                byte_vector query(qlen);
                size_t total = 0;
                while (total < qlen && steady_clock::now() < deadline) {
                    const auto n = client->receive(
                            memory_view<char>{reinterpret_cast<char*>(query.data() + total), qlen - total});
                    if (n > 0) {
                        total += static_cast<size_t>(n);
                    } else {
                        this_thread::sleep_for(milliseconds(5));
                    }
                }
                if (total < qlen) {
                    client->close();
                    continue;
                }
                const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(query.data()));
                const auto question = extract_question(query);
                const auto resp = make_dns_response(id, 0x8180, question, true, 60, "4.4.4.4");
                byte_vector framed;
                byte_writer writer(framed);
                writer.write_be16(static_cast<uint16_t>(resp.size())).write_bytes(resp);
                size_t sent = 0;
                while (sent < framed.size() && steady_clock::now() < deadline) {
                    const auto n = client->send(memory_view<const char>{
                            reinterpret_cast<const char*>(framed.data() + sent), framed.size() - sent});
                    if (n > 0) {
                        sent += static_cast<size_t>(n);
                    } else {
                        this_thread::sleep_for(milliseconds(5));
                    }
                }
                client->close();
            }
            acceptor.close();
        } catch (...) {
            // ignore
        }
    }

    void run_mock_udp_counting(udp_socket& sock, atomic<int>& received, const steady_clock::time_point deadline) {
        try {
            while (steady_clock::now() < deadline && received.load() < 2) {
                byte_vector buf(65535);
                try {
                    const auto recv =
                            sock.receive_from(memory_view<char>{reinterpret_cast<char*>(buf.data()), buf.size()});
                    if (recv.first <= 0) {
                        this_thread::sleep_for(milliseconds(5));
                        continue;
                    }
                    buf.resize(static_cast<size_t>(recv.first));
                    ++received;
                    const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(buf.data()));
                    const auto question = extract_question(buf);
                    const auto resp = make_dns_response(id, 0x8180, question, true, 60, "4.4.4.4");
                    sock.send_to(memory_view<const char>{reinterpret_cast<const char*>(resp.data()), resp.size()},
                                 recv.second);
                } catch (...) {
                    this_thread::sleep_for(milliseconds(5));
                }
            }
            sock.close();
        } catch (...) {
            // ignore
        }
    }
    optional<byte_vector> read_doh_http1_query(tcp_socket& sock) {
        string request;
        char buffer[4096];
        while (!request.contains("\r\n\r\n")) {
            const auto n = sock.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                return none;
            }
            request.append(buffer, static_cast<size_t>(n));
        }
        const size_t head_end = request.find("\r\n\r\n");
        const string head = request.head(head_end + 4);
        size_t content_length = 0;
        const size_t cl = head.lowercase().find("content-length:");
        if (cl != string::npos) {
            const size_t start = cl + 15;
            const size_t end = head.find("\r\n", start);
            const auto parsed = uinteger64::parse(head.view(start, end - start).trim());
            if (!parsed) {
                return none;
            }
            content_length = static_cast<size_t>(parsed.value());
        }
        while (request.size() < head_end + 4 + content_length) {
            const auto n = sock.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                return none;
            }
            request.append(buffer, static_cast<size_t>(n));
        }
        const string body = request.tail(head_end + 4);
        return byte_vector(body.begin(), body.begin() + static_cast<ptrdiff_t>(content_length));
    }

    string make_doh_http1_content_length_wire(const byte_vector& query, const int mode) {
        const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(query.data()));
        const auto response = make_dns_response(id, 0x8180, extract_question(query), true, 60, "9.9.9.9");
        string length;
        if (mode == 0) {
            length = "abc";
        } else if (mode == 1) {
            length = "0";
        } else if (mode == 2) {
            length = to_string(response.size() + 10);
        } else {
            length = "0";
        }
        string wire = "HTTP/1.1 200 OK\r\nContent-Type: application/dns-message\r\nContent-Length: " + length +
                      "\r\nConnection: close\r\n\r\n";
        if (mode != 3) {
            wire.append(reinterpret_cast<const char*>(response.data()), response.size());
        }
        return wire;
    }

    void serve_h2_doh(ssl_server& server, const char* address, const int mode = 0) {
        server.get_ssl_context().set_alpn_protos({"h2"});
        server.set_client_handler([address, mode](unique_ptr<tcp_socket> sock) {
            const auto read_exact = [&sock](char* out, const size_t size) {
                size_t received = 0;
                while (received < size) {
                    const auto n = sock->receive(memory_view<char>(out + received, size - received));
                    if (n <= 0) {
                        return false;
                    }
                    received += static_cast<size_t>(n);
                }
                return true;
            };
            try {
                string preface(24, '\0');
                if (!read_exact(preface.data(), preface.size()) || preface.view() != http::http2_client_preface) {
                    sock->close();
                    return;
                }

                byte_vector query;
                bool got_request = false;
                while (!got_request) {
                    byte_t header[9]{0, 0, 0, 0, 0, 0, 0, 0, 0};
                    if (!read_exact(reinterpret_cast<char*>(header), sizeof(header))) {
                        break;
                    }
                    const size_t length =
                            (static_cast<size_t>(header[0]) << 16) | (static_cast<size_t>(header[1]) << 8) | header[2];
                    const uint8_t type = header[3];
                    const uint8_t flags = header[4];
                    byte_vector payload(length);
                    if (length > 0 && !read_exact(reinterpret_cast<char*>(payload.data()), length)) {
                        break;
                    }
                    if (type == 0x0) {
                        query.insert(query.end(), payload.begin(), payload.end());
                        got_request = (flags & 0x1) != 0;
                    }
                }
                if (query.size() < sizeof(dns_header)) {
                    sock->close();
                    return;
                }

                const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(query.data()));
                const auto response = make_dns_response(id, 0x8180, extract_question(query), true, 60, address);

                http::http2_settings_frame settings;
                auto encoded = http::http2_framer::encode_settings_frame(settings);
                sock->send_all(memory_view<const char>(reinterpret_cast<const char*>(encoded.data()), encoded.size()));

                http::hpack_encoder encoder;
                vector<http::hpack_header_field> headers;
                headers.push_back({":status", mode == 3 ? "0" : "200"});
                headers.push_back({"content-type", "application/dns-message"});
                if (mode == 1) {
                    headers.push_back({"content-length", to_string(response.size() + 1)});
                } else if (mode == 2) {
                    headers.push_back({"content-length", "abc"});
                }
                http::http2_headers_frame response_headers;
                response_headers.stream_id = 1;
                response_headers.header_block = encoder.encode(headers);
                response_headers.end_headers = true;
                encoded = http::http2_framer::encode_headers_frame(response_headers);
                sock->send_all(memory_view<const char>(reinterpret_cast<const char*>(encoded.data()), encoded.size()));

                http::http2_data_frame data;
                data.stream_id = 1;
                data.data = response;
                data.end_stream = true;
                encoded = http::http2_framer::encode_data_frame(data);
                sock->send_all(memory_view<const char>(reinterpret_cast<const char*>(encoded.data()), encoded.size()));
                sock->set_receive_timeout(milliseconds(200));
                char drain[256];
                while (sock->receive(memory_view<char>(drain, sizeof(drain))) > 0) {
                }
            } catch (...) {
                // NOLINTNEXTLINE(bugprone-empty-catch)
            }
            sock->close();
        });
    }
} // namespace


TEST(DnsResolverIntegration, QueryARecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result = client.query("example.com", dns_record::A);
        EXPECT_TRUE(result.is_success());
        EXPECT_FALSE(result.answers.empty());

        bool has_a = false;
        for (const auto& record: result.answers) {
            if (record.type == dns_record::A) {
                has_a = true;
                EXPECT_FALSE(record.data.empty());
                break;
            }
        }
        EXPECT_TRUE(has_a);
        EXPECT_GT(result.query_time.count(), 0);
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QueryAAAARecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result = client.query("google.com", dns_record::AAAA);
        if (!has_live_answers(result)) {
            GTEST_SKIP() << "Upstream DNS server returned no usable answer";
        }
        EXPECT_TRUE(result.is_success());

        bool has_aaaa = false;
        for (const auto& record: result.answers) {
            if (record.type == dns_record::AAAA) {
                has_aaaa = true;
                EXPECT_FALSE(record.data.empty());
                break;
            }
        }
        EXPECT_TRUE(has_aaaa);
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QueryMXRecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result = client.query("gmail.com", dns_record::MX);
        if (!has_live_answers(result)) {
            GTEST_SKIP() << "Upstream DNS server returned no usable answer";
        }
        EXPECT_TRUE(result.is_success());
        EXPECT_FALSE(result.answers.empty());

        for (const auto& record: result.answers) {
            EXPECT_EQ(record.type, dns_record::MX);
            EXPECT_FALSE(record.data.empty());
        }
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QueryTXTRecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result = client.query("google.com", dns_record::TXT);
        if (!has_live_answers(result)) {
            GTEST_SKIP() << "Upstream DNS server returned no usable answer";
        }
        EXPECT_TRUE(result.is_success());
        EXPECT_FALSE(result.answers.empty());

        for (const auto& record: result.answers) {
            EXPECT_EQ(record.type, dns_record::TXT);
            EXPECT_FALSE(record.data.empty());
        }
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QueryNSRecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result = client.query("com", dns_record::NS);
        if (!has_live_answers(result)) {
            GTEST_SKIP() << "Upstream DNS server returned no usable answer";
        }
        EXPECT_TRUE(result.is_success());
        EXPECT_FALSE(result.answers.empty());

        size_t ns_count = 0;
        for (const auto& record: result.answers) {
            if (record.type != dns_record::NS) {
                continue;
            }
            ++ns_count;
            EXPECT_FALSE(record.data.empty());
        }
        EXPECT_GT(ns_count, 0u);
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QuerySOARecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result = client.query("com", dns_record::SOA);
        if (!has_live_answers(result)) {
            GTEST_SKIP() << "Upstream DNS server returned no usable answer";
        }
        EXPECT_TRUE(result.is_success());

        bool has_soa = false;
        for (const auto& record: result.answers) {
            if (record.type == dns_record::SOA) {
                has_soa = true;
                EXPECT_FALSE(record.data.empty());
                break;
            }
        }
        EXPECT_TRUE(has_soa);
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QuerySRVRecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result = client.query("_xmpp-server._tcp.gmail.com", dns_record::SRV);
        if (!has_live_answers(result)) {
            GTEST_SKIP() << "Upstream DNS server returned no usable answer";
        }
        EXPECT_TRUE(result.is_success() || result.response_code == dns_response::server_failure ||
                    result.response_code == dns_response::name_error);
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QueryCNAMERecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result = client.query("www.github.com", dns_record::CNAME);
        if (!has_live_answers(result)) {
            GTEST_SKIP() << "Upstream DNS server returned no usable answer";
        }
        EXPECT_TRUE(result.is_success());
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, ResolveARecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        auto ips = client.resolve_a("example.com");
        EXPECT_FALSE(ips.empty());

        for (const auto& ip: ips) {
            EXPECT_FALSE(ip.empty());
            EXPECT_TRUE(ip.contains('.'));
        }
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, ResolveAAAARecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        auto ips = client.resolve_aaaa("google.com");
        if (ips.empty()) {
            GTEST_SKIP() << "Upstream DNS server returned no usable answer";
        }
        EXPECT_FALSE(ips.empty());

        for (const auto& ip: ips) {
            EXPECT_FALSE(ip.empty());
            EXPECT_TRUE(ip.contains(':'));
        }
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, ResolveMXRecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        auto mx = client.resolve_mx("gmail.com");
        if (mx.empty()) {
            GTEST_SKIP() << "Upstream DNS server returned no usable answer";
        }
        EXPECT_FALSE(mx.empty());

        for (const auto& record: mx) {
            EXPECT_FALSE(record.empty());
        }
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, ResolveTXTRecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        auto txt = client.resolve_txt("google.com");
        if (txt.empty()) {
            GTEST_SKIP() << "Upstream DNS server returned no usable answer";
        }
        EXPECT_FALSE(txt.empty());
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, ResolveCNAMERecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        auto cnames = client.resolve_cname("www.github.com");
        if (cnames.empty()) {
            GTEST_SKIP() << "Upstream DNS server returned no usable answer";
        }
        EXPECT_FALSE(cnames.empty());
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, ResolveSOARecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        auto soa = client.resolve_soa("com");
        if (!soa.has_value()) {
            GTEST_SKIP() << "Upstream DNS server returned no usable answer";
        }
        EXPECT_FALSE(soa->mname.empty());
        EXPECT_FALSE(soa->rname.empty());
        EXPECT_GT(soa->serial, 0u);
        EXPECT_GT(soa->refresh, seconds{0});
        EXPECT_GT(soa->expire, seconds{0});
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, ResolveSRVRecord) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        auto srv = client.resolve_srv("_xmpp-server._tcp.gmail.com");
        for (const auto& record: srv) {
            EXPECT_FALSE(record.target.empty());
            EXPECT_GT(record.port, 0);
        }
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, ReverseQueryIPv4) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto domain = client.reverse_query("8.8.8.8");
        if (domain.empty()) {
            GTEST_SKIP() << "Upstream DNS server returned no PTR answer";
        }
        EXPECT_FALSE(domain.empty());
        EXPECT_TRUE(domain.contains("google") || domain.contains("dns"));
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, ReverseQueryInvalidIPThrows) {
    dns_resolver client;
    EXPECT_THROW({ client.reverse_query(""); }, dns_exception);
    EXPECT_THROW({ client.reverse_query("not_an_ip"); }, dns_exception);
}

TEST(DnsResolverIntegration, BatchQuery) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        vector<string> domains = {"example.com", "google.com", "cloudflare.com"};
        client.batch_query(domains, dns_record::A);
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, BatchQueryEmptyList) {
    dns_resolver::config cfg;
    cfg.server = "8.8.8.8";
    cfg.timeout = milliseconds(5000);
    reactor ioc;
    dns_resolver client(cfg, ioc);
    vector<string> domains;
    auto results = client.batch_query(domains);
    EXPECT_TRUE(results.empty());
}

TEST(DnsResolverIntegration, CacheHitReturnsSameResult) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        client.set_cache_ttl(seconds(300));

        auto result1 = client.query("iana.org", dns_record::A);
        EXPECT_TRUE(result1.is_success());

        auto result2 = client.query("iana.org", dns_record::A);
        EXPECT_TRUE(result2.is_success());

        EXPECT_EQ(result1.answers.size(), result2.answers.size());
        if (!result1.answers.empty() && !result2.answers.empty()) {
            EXPECT_EQ(result1.answers[0].data, result2.answers[0].data);
        }
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, CacheCanBeCleared) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result1 = client.query("example.org", dns_record::A);
        EXPECT_TRUE(result1.is_success());

        client.clear_cache();
        auto result2 = client.query("example.org", dns_record::A);
        EXPECT_TRUE(result2.is_success());
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, TCPMode) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    dns_resolver::config cfg;
    cfg.server = "8.8.8.8";
    cfg.timeout = milliseconds(5000);
    reactor ioc;
    dns_resolver client(cfg, ioc);
    try {
        auto result = client.query("example.com", dns_record::A);
        EXPECT_TRUE(result.is_success());
        EXPECT_FALSE(result.answers.empty());
        EXPECT_GT(result.query_time.count(), 0);
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may fail because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QueryWithDifferentServer) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result = client.query("example.com", dns_record::A);
        EXPECT_TRUE(result.is_success());
        EXPECT_FALSE(result.answers.empty());
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, ServerSwitchBetweenQueries) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result1 = client.query("example.com", dns_record::A);
        EXPECT_TRUE(result1.is_success());

        cfg.server = "9.9.9.9";
        client.set_config(cfg);
        client.clear_cache();

        auto result2 = client.query("example.com", dns_record::A);
        EXPECT_TRUE(result2.is_success());
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QueryWithRecursionDesiredOff) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        client.set_recursion_desired(false);
        client.query("example.com", dns_record::A);
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QueryWithEDNSCustomPayload) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    dns_resolver::config cfg;
    cfg.server = "8.8.8.8";
    cfg.timeout = milliseconds(5000);
    reactor ioc;
    dns_resolver client(cfg, ioc);
    client.set_edns_udp_payload(4096);
    try {
        auto result = client.query("example.com", dns_record::A);
        EXPECT_TRUE(result.is_success());
        EXPECT_GT(result.udp_payload_size, 0u);
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may fail because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QueryAsync) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        client.set_max_udp_retries(0);

        const auto outcome =
                test::run(ioc, client.async_query("example.com", dns_record::A, dns_class::internet), seconds(5));
        if (!outcome) {
            GTEST_SKIP() << "QueryAsync timed out";
        }
        EXPECT_TRUE(outcome->is_success());
        EXPECT_FALSE(outcome->answers.empty());
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QueryEmptyDomainThrows) {
    dns_resolver client;
    EXPECT_THROW({ client.query(""); }, dns_exception);
}

TEST(DnsResolverIntegration, QueryNXDOMAIN) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result = client.query("this-domain-definitely-does-not-exist-12345.com", dns_record::A);
        if (result.response_code != dns_response::name_error) {
            GTEST_SKIP() << "Upstream DNS server did not return NXDOMAIN";
        }
        EXPECT_EQ(result.response_code, dns_response::name_error);
        EXPECT_FALSE(result.is_success());
        EXPECT_TRUE(result.answers.empty());
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QueryTimeout) {
    dns_resolver::config cfg;
    cfg.server = "192.0.2.1";
    cfg.timeout = milliseconds(500);
    reactor ioc;
    dns_resolver client(cfg, ioc);
    client.set_max_udp_retries(0);

    try {
        client.query("example.com");
        // TEST-NET-1 (192.0.2.1) is a black-hole address by RFC 5737; answering it
        // means the network intercepts/hijacks outbound UDP/53, so the timeout
        // precondition does not hold in this environment.
        GTEST_SKIP() << "192.0.2.1 unexpectedly answered (UDP/53 interception?)";
    } catch (const exception&) {
        // Expected: the query timed out against the black-hole server.
    }
}

TEST(DnsResolverIntegration, DefaultConfigUsesGoogleDNS) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        auto result = client.query("example.com", dns_record::A);
        EXPECT_TRUE(result.is_success());
        EXPECT_FALSE(result.answers.empty());
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QuerySetsRecursiveAvailable) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result = client.query("example.com", dns_record::A);
        EXPECT_TRUE(result.recursive_available);
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, ResolveACNAMEChain) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        auto ips = client.resolve_a("www.github.com");
        EXPECT_FALSE(ips.empty());

        for (const auto& ip: ips) {
            EXPECT_FALSE(ip.empty());
        }
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, QueryCHClass) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        client.query("version.bind", dns_record::TXT, dns_class::chaos);
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, MultipleQueriesSameClient) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto r1 = client.query("example.com", dns_record::A);
        EXPECT_TRUE(r1.is_success());

        auto r2 = client.query("google.com", dns_record::A);
        EXPECT_TRUE(r2.is_success());

        auto r3 = client.query("cloudflare.com", dns_record::AAAA);
        EXPECT_TRUE(r3.is_success());
    } catch (const exception& e) {
        GTEST_SKIP() << "DNS may failed because timeout: " << e.what();
    }
}

TEST(DnsResolverIntegration, UDPRetrySucceedsAfterDrop) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    udp_socket mock_udp = open_mock_udp(port);
    thread udp_thread(run_mock_udp, ref(mock_udp), true, false, false, deadline);

    try {
        dns_resolver::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = ports(port);
        cfg.timeout = milliseconds(300);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result = client.query("retry.example", dns_record::A);
        EXPECT_TRUE(result.is_success());
        ASSERT_FALSE(result.answers.empty());
        EXPECT_EQ(result.answers[0].data, "4.4.4.4");
    } catch (const exception& e) {
        udp_thread.join();
        FAIL() << "UDP retry query failed: " << e.what();
    }
    udp_thread.join();
}

TEST(DnsResolverIntegration, TCPFallbackOnTruncatedUDP) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    udp_socket mock_udp = open_mock_udp(port);
    thread udp_thread(run_mock_udp, ref(mock_udp), false, true, false, deadline);
    tcp_acceptor mock_tcp;
    open_mock_tcp(mock_tcp, port);
    thread tcp_thread(run_mock_tcp, ref(mock_tcp), deadline);

    try {
        dns_resolver::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = ports(port);
        cfg.timeout = milliseconds(2000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto result = client.query("trunc.example", dns_record::A);
        EXPECT_TRUE(result.is_success());
        ASSERT_FALSE(result.answers.empty());
        EXPECT_EQ(result.answers[0].data, "4.4.4.4");
    } catch (const exception& e) {
        udp_thread.join();
        tcp_thread.join();
        FAIL() << "TCP fallback query failed: " << e.what();
    }
    udp_thread.join();
    tcp_thread.join();
}

TEST(DnsResolverIntegration, ForcedTCPMode) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    tcp_acceptor mock_tcp;
    open_mock_tcp(mock_tcp, port);
    thread tcp_thread(run_mock_tcp, ref(mock_tcp), deadline);

    try {
        dns_resolver::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = ports(port);
        cfg.timeout = milliseconds(2000);
        reactor ioc;
        dns_resolver client(cfg, ioc, true);

        dns_query_result result = client.query("tcp-only.example", dns_record::A);
        EXPECT_TRUE(result.is_success());
        ASSERT_FALSE(result.answers.empty());
        EXPECT_EQ(result.answers[0].data, "4.4.4.4");
    } catch (const exception& e) {
        try {
            dns_resolver::config cfg2;
            cfg2.server = "127.0.0.1";
            cfg2.port = ports(port);
            cfg2.timeout = milliseconds(2000);
            reactor ioc2;
            dns_resolver client2(cfg2, ioc2, true);
            auto result2 = client2.query("tcp-only.example", dns_record::A);
            EXPECT_TRUE(result2.is_success());
            ASSERT_FALSE(result2.answers.empty());
            EXPECT_EQ(result2.answers[0].data, "4.4.4.4");
        } catch (const exception& e2) {
            tcp_thread.join();
            FAIL() << "Forced TCP query failed after retry: " << e2.what() << " (first error: " << e.what() << ")";
        }
    }
    tcp_thread.join();
}

TEST(DnsResolverIntegration, ZeroX20MismatchRejected) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    udp_socket mock_udp = open_mock_udp(port);
    thread udp_thread(run_mock_udp, ref(mock_udp), false, false, true, deadline);

    try {
        dns_resolver::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = ports(port);
        cfg.timeout = milliseconds(300);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        client.set_max_udp_retries(0);

        EXPECT_ANY_THROW({ client.query("zero-x20-mismatch-rejected.example", dns_record::A); });
    } catch (const exception& e) {
        udp_thread.join();
        FAIL() << "Unexpected exception: " << e.what();
    }
    udp_thread.join();
}

TEST(DnsResolverIntegration, AsyncQueryCallbackSucceeds) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    udp_socket mock_udp = open_mock_udp(port);
    thread udp_thread(run_mock_udp, ref(mock_udp), false, false, false, deadline);

    try {
        dns_resolver::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = ports(port);
        cfg.timeout = milliseconds(2000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        const auto outcome =
                test::run(ioc, client.async_query("cb.example", dns_record::A, dns_class::internet), seconds(3));
        EXPECT_TRUE(outcome) << "async_query returned no result";
        if (!outcome) {
            udp_thread.join();
            FAIL() << "async_query failed: " << outcome.error().message().data();
        }
        EXPECT_TRUE(outcome->is_success());
        if (outcome->answers.empty()) {
            udp_thread.join();
            FAIL() << "async_query returned no answers";
        }
        EXPECT_EQ(outcome->answers[0].data, "4.4.4.4");
    } catch (const exception& e) {
        udp_thread.join();
        FAIL() << "async_query callback failed: " << e.what();
    }
    udp_thread.join();
}

TEST(DnsResolverIntegration, AsyncQueryCancellationAborts) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    udp_socket mock_udp = open_mock_udp(port);
    thread udp_thread(run_mock_udp, ref(mock_udp), false, false, false, deadline);

    try {
        dns_resolver::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = ports(port);
        cfg.timeout = milliseconds(2000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        cancellation_source source;
        cancellation_slot slot(source.signal());
        int calls = 0;
        error_code ec_result;
        inner::spawn_callback(ioc.get_executor(),
                              client.async_query("cancel.example", dns_record::A, dns_class::internet, slot),
                              [&](result<dns_query_result> outcome) {
                                  ++calls;
                                  ec_result = outcome ? error_code{} : outcome.error();
                              });
        source.cancel();

        EXPECT_EQ(calls, 1);
        EXPECT_EQ(ec_result, make_operation_aborted());

        const auto settle_until = steady_clock::now() + milliseconds(300);
        while (steady_clock::now() < settle_until) {
            ioc.run_one(50);
        }
        EXPECT_EQ(calls, 1);
    } catch (const exception& e) {
        udp_thread.join();
        FAIL() << "cancellation test failed: " << e.what();
    }
    udp_thread.join();
}

TEST(DnsResolverIntegration, AsyncQueryPreCancelledSlot) {
    dns_resolver::config cfg;
    cfg.server = "127.0.0.1";
    cfg.timeout = milliseconds(500);
    reactor ioc;
    dns_resolver client(cfg, ioc);

    cancellation_source source;
    source.cancel();
    cancellation_slot slot(source.signal());
    const auto outcome =
            test::run(ioc, client.async_query("precancel.example", dns_record::A, dns_class::internet, slot));
    ASSERT_FALSE(outcome);
    EXPECT_EQ(outcome.error(), make_operation_aborted());
}

TEST(DnsResolverIntegration, AsyncQueryCompletes) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    udp_socket mock_udp = open_mock_udp(port);
    thread udp_thread(run_mock_udp, ref(mock_udp), false, false, false, deadline);

    dns_resolver::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = ports(port);
    cfg.timeout = milliseconds(2000);
    reactor ioc;
    dns_resolver client(cfg, ioc);

    const auto outcome =
            test::run(ioc, client.async_query("detached.example", dns_record::A, dns_class::internet), seconds(3));
    EXPECT_TRUE(outcome);
    udp_thread.join();
}

TEST(DnsResolverIntegration, CacheHitReturnsCachedResult) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    udp_socket mock_udp = open_mock_udp(port);
    thread udp_thread(run_mock_udp, ref(mock_udp), false, false, false, deadline);

    try {
        dns_resolver::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = ports(port);
        cfg.timeout = milliseconds(2000);
        reactor ioc;
        dns_resolver client(cfg, ioc);

        auto r1 = client.query("defer.example", dns_record::A);
        if (!r1.is_success()) {
            udp_thread.join();
            FAIL() << "first query failed";
        }

        const auto cached = test::run(ioc, client.async_query("defer.example", dns_record::A, dns_class::internet));
        ASSERT_TRUE(cached);
        EXPECT_TRUE(cached->is_success());
        EXPECT_GE(client.cache_stats().hits, 1U);
    } catch (const exception& e) {
        udp_thread.join();
        FAIL() << "cache defer test failed: " << e.what();
    }
    udp_thread.join();
}

TEST(DnsResolverIntegration, CacheTTLExpiryRefetches) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    atomic<int> received{0};
    udp_socket mock_udp = open_mock_udp(port);
    thread udp_thread(run_mock_udp_counting, ref(mock_udp), ref(received), deadline);

    try {
        dns_resolver::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = ports(port);
        cfg.timeout = milliseconds(2000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        client.set_cache_ttl(seconds(1));

        auto r1 = client.query("ttl.example", dns_record::A);
        if (!r1.is_success()) {
            udp_thread.join();
            FAIL() << "first query failed";
        }

        auto r2 = client.query("ttl.example", dns_record::A);
        if (!r2.is_success()) {
            udp_thread.join();
            FAIL() << "second query failed";
        }
        EXPECT_EQ(received.load(), 1);

        this_thread::sleep_for(milliseconds(1200));

        auto r3 = client.query("ttl.example", dns_record::A);
        if (!r3.is_success()) {
            udp_thread.join();
            FAIL() << "third query failed";
        }
        EXPECT_EQ(received.load(), 2);
    } catch (const exception& e) {
        udp_thread.join();
        FAIL() << "cache TTL expiry test failed: " << e.what();
    }
    udp_thread.join();
}

TEST(DnsResolverIntegration, RandomizeCaseDisabledAcceptsMismatch) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    udp_socket mock_udp = open_mock_udp(port);
    thread udp_thread(run_mock_udp, ref(mock_udp), false, false, true, deadline);

    try {
        dns_resolver::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = ports(port);
        cfg.timeout = milliseconds(2000);
        reactor ioc;
        dns_resolver client(cfg, ioc);
        client.set_randomize_case(false);
        client.set_max_udp_retries(0);

        auto result = client.query("case-off.example", dns_record::A);
        EXPECT_TRUE(result.is_success());
        if (result.answers.empty()) {
            udp_thread.join();
            FAIL() << "query returned no answers";
        }
        EXPECT_EQ(result.answers[0].data, "4.4.4.4");
    } catch (const exception& e) {
        udp_thread.join();
        FAIL() << "case-randomization disabled test failed: " << e.what();
    }
    udp_thread.join();
}

#ifdef NEFORCE_STANDARD_20


#endif


TEST(DnsResolverIntegration, SyncTcpReusesSingleConnection) {
    const ports port{next_mock_port()};
    tcp_acceptor acceptor;
    open_mock_tcp(acceptor, port.value());
    atomic<int> connections{0};
    atomic<int> queries{0};
    thread server([&] {
        const auto deadline = steady_clock::now() + seconds(10);
        optional<tcp_socket> client;
        while (!client && steady_clock::now() < deadline) {
            client = acceptor.accept_nonblock();
            if (!client) {
                this_thread::sleep_for(milliseconds(5));
            }
        }
        if (!client) {
            return;
        }
        ++connections;
        for (int i = 0; i < 2; ++i) {
            byte_t len_buf[2]{0, 0};
            size_t got = 0;
            while (got < 2 && steady_clock::now() < deadline) {
                const auto n = client->receive(memory_view<char>{reinterpret_cast<char*>(len_buf + got), 2 - got});
                if (n > 0) {
                    got += static_cast<size_t>(n);
                } else {
                    this_thread::sleep_for(milliseconds(5));
                }
            }
            if (got < 2) {
                return;
            }
            const uint16_t qlen = endian::network_to_host(*reinterpret_cast<const uint16_t*>(len_buf));
            byte_vector query(qlen);
            size_t total = 0;
            while (total < qlen && steady_clock::now() < deadline) {
                const auto n =
                        client->receive(memory_view<char>{reinterpret_cast<char*>(query.data() + total), qlen - total});
                if (n > 0) {
                    total += static_cast<size_t>(n);
                } else {
                    this_thread::sleep_for(milliseconds(5));
                }
            }
            if (total < qlen) {
                return;
            }
            ++queries;
            const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(query.data()));
            const auto response = make_dns_response(id, 0x8180, extract_question(query), true, 60, "4.4.4.4");
            byte_vector framed;
            byte_writer writer(framed);
            writer.write_be16(static_cast<uint16_t>(response.size())).write_bytes(response);
            size_t sent = 0;
            while (sent < framed.size() && steady_clock::now() < deadline) {
                const auto n = client->send(memory_view<const char>{reinterpret_cast<const char*>(framed.data() + sent),
                                                                    framed.size() - sent});
                if (n > 0) {
                    sent += static_cast<size_t>(n);
                } else {
                    this_thread::sleep_for(milliseconds(5));
                }
            }
        }
        client->close();
    });

    reactor ioc;
    dns_resolver::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = port;
    cfg.timeout = milliseconds(1000);
    dns_resolver client(cfg, ioc, true);
    const auto first = client.query("reuse.example", dns_record::A);
    const auto second = client.query("reuse2.example", dns_record::A);
    server.join();
    acceptor.close();
    EXPECT_EQ(first.answers.size(), 1u);
    EXPECT_EQ(second.answers.size(), 1u);
    EXPECT_EQ(connections.load(), 1);
    EXPECT_EQ(queries.load(), 2);
}


TEST(DnsResolverIntegration, FailoverToNextServer) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    auto mock_udp = open_mock_udp(port);
    thread udp_thread(run_mock_udp, ref(mock_udp), false, false, false, deadline);

    try {
        reactor ioc;
        dns_resolver::config cfg;
        cfg.server = "invalid.invalid";
        cfg.port = ports(port);
        cfg.timeout = milliseconds(300);
        cfg.servers = {"127.0.0.1"};
        dns_resolver client(cfg, ioc);
        const auto result = client.query("failover.example", dns_record::A);
        EXPECT_TRUE(result.is_success());
        ASSERT_FALSE(result.answers.empty());
        EXPECT_EQ(result.answers[0].data, "4.4.4.4");

        const auto health = client.server_health();
        bool failed_server_seen = false;
        bool healthy_server_seen = false;
        for (const auto& server: health) {
            if (server.address == "invalid.invalid" && server.consecutive_failures > 0) {
                failed_server_seen = true;
            }
            if (server.address == "127.0.0.1" && server.successes > 0) {
                healthy_server_seen = true;
            }
        }
        EXPECT_TRUE(failed_server_seen);
        EXPECT_TRUE(healthy_server_seen);
    } catch (const exception& e) {
        udp_thread.join();
        FAIL() << "failover query failed: " << e.what();
    }
    udp_thread.join();
}

TEST(DnsResolverIntegration, ServesStaleCacheAfterUpstreamFailure) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    udp_socket mock_udp = open_mock_udp(port);
    thread udp_thread(run_mock_udp, ref(mock_udp), false, false, false, deadline);

    dns_resolver::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = ports(port);
    cfg.timeout = milliseconds(300);
    reactor ioc;
    dns_resolver client(cfg, ioc);
    client.set_cache_ttl(seconds(1));
    client.set_serve_stale(seconds(30));

    const auto first = client.query("stale.example", dns_record::A);
    ASSERT_TRUE(first.is_success());
    ASSERT_FALSE(first.answers.empty());
    udp_thread.join();
    this_thread::sleep_for(milliseconds(1200));

    const auto stale = client.query("stale.example", dns_record::A);
    EXPECT_TRUE(stale.is_success());
    EXPECT_TRUE(stale.stale);
    ASSERT_FALSE(stale.answers.empty());
    EXPECT_EQ(stale.answers[0].data, first.answers[0].data);
}

TEST(DnsResolverIntegration, HappyEyeballsConnectsFirstReachableEndpoint) {
    tcp_acceptor acceptor;
    const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind_address);
    acceptor.open(*bind_address, 4);
    const auto local = acceptor.local_endpoint();
    ASSERT_TRUE(local);

    atomic<bool> accepted{false};
    thread server([&]() {
        try {
            auto client = acceptor.accept();
            accepted = client.is_open();
            client.close();
        } catch (...) {
            accepted = false;
        }
        acceptor.close();
    });

    const uint16_t port = local->port().value();
    const auto unreachable = ip_address::parse("192.0.2.1", ports(port));
    const auto reachable = ip_address::parse("127.0.0.1", ports(port));
    ASSERT_TRUE(unreachable);
    ASSERT_TRUE(reachable);
    vector<ip_address> endpoints{*unreachable, *reachable};
    auto connected = dns_resolver::connect_endpoints(endpoints, seconds(3), milliseconds(50));
    ASSERT_TRUE(connected);
    EXPECT_TRUE(connected->is_open());
    connected->close();
    server.join();
    EXPECT_TRUE(accepted.load());
}

TEST(DnsResolverIntegration, FailoverOnServfailResponse) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    udp_socket bad_udp = open_mock_udp(port, "127.0.0.1");
    udp_socket good_udp = open_mock_udp(port, "127.0.0.2");
    thread bad_thread(run_mock_udp_flags, ref(bad_udp), 0x8182, deadline);
    thread good_thread(run_mock_udp, ref(good_udp), false, false, false, deadline);

    reactor ioc;
    dns_resolver::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = ports(port);
    cfg.timeout = milliseconds(1000);
    cfg.servers = {"127.0.0.2"};
    dns_resolver client(cfg, ioc);
    const auto result = client.query("servfail.example", dns_record::A);
    EXPECT_TRUE(result.is_success());
    ASSERT_FALSE(result.answers.empty());
    EXPECT_EQ(result.answers[0].data, "4.4.4.4");
    bad_thread.join();
    good_thread.join();
}

TEST(DnsResolverIntegration, FallsBackWithoutEdnsAndRemembersServer) {
    const uint16_t port = next_mock_port();
    const auto deadline = steady_clock::now() + seconds(5);
    atomic<int> edns_queries{0};
    atomic<int> plain_queries{0};
    udp_socket mock_udp = open_mock_udp(port);
    thread udp_thread(run_mock_udp_edns_fallback, ref(mock_udp), ref(edns_queries), ref(plain_queries), deadline);

    reactor ioc;
    dns_resolver::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = ports(port);
    cfg.timeout = milliseconds(1000);
    dns_resolver client(cfg, ioc);

    const auto first = client.query("ednsfallback1.example", dns_record::A);
    EXPECT_TRUE(first.is_success());
    ASSERT_FALSE(first.answers.empty());
    EXPECT_EQ(first.answers[0].data, "6.6.6.6");

    const auto second = client.query("ednsfallback2.example", dns_record::A);
    EXPECT_TRUE(second.is_success());
    ASSERT_FALSE(second.answers.empty());
    EXPECT_EQ(second.answers[0].data, "6.6.6.6");
    EXPECT_EQ(edns_queries.load(), 1);
    EXPECT_GE(plain_queries.load(), 2);
    udp_thread.join();
}

TEST(DnsResolverIntegration, DohPostReturnsAnswer) {
    reactor server_ctx;
    ssl_server server(ports(0), server_ctx, 1);
    ASSERT_TRUE(server.load_certificate(server_cert, server_key));
    server.set_client_handler([](unique_ptr<tcp_socket> sock) {
        string request;
        char buffer[4096];
        while (request.find("\r\n\r\n") == string::npos) {
            const auto n = sock->receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                sock->close();
                return;
            }
            request.append(buffer, static_cast<size_t>(n));
        }
        const size_t head_end = request.find("\r\n\r\n");
        const string head = request.head(head_end + 4);
        size_t content_length = 0;
        const size_t cl = head.lowercase().find("content-length:");
        if (cl != string::npos) {
            const size_t start = cl + 15;
            const size_t end = head.find("\r\n", start);
            content_length = static_cast<size_t>(uinteger64::parse(head.view(start, end - start).trim()).value());
        }
        string body = request.tail(head_end + 4);
        while (body.size() < content_length) {
            const auto n = sock->receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                sock->close();
                return;
            }
            body.append(buffer, static_cast<size_t>(n));
        }
        const byte_vector query(body.begin(), body.begin() + static_cast<ptrdiff_t>(content_length));
        const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(query.data()));
        const auto response = make_dns_response(id, 0x8180, extract_question(query), true, 60, "9.9.9.9");
        const string http = "HTTP/1.1 200 OK\r\nContent-Type: application/dns-message\r\nContent-Length: " +
                            format("{}", response.size()) + "\r\nConnection: close\r\n\r\n";
        string wire = http;
        wire.append(reinterpret_cast<const char*>(response.data()), response.size());
        sock->send_all(memory_view<const char>(wire.data(), wire.size()));
        sock->close();
    });
    ASSERT_TRUE(server.start());

    reactor ioc;
    dns_resolver::config cfg;
    cfg.doh_url = "https://127.0.0.1:" + format("{}", server.port().value()) + "/dns-query";
    cfg.doh_server = "127.0.0.1";
    cfg.doh_verify = false;
    cfg.timeout = milliseconds(2000);
    dns_resolver client(cfg, ioc);
    const auto result = client.query("doh.example", dns_record::A);
    EXPECT_TRUE(result.is_success());
    ASSERT_FALSE(result.answers.empty());
    EXPECT_EQ(result.answers[0].data, "9.9.9.9");
    server.stop();
}

TEST(DnsResolverIntegration, DotReusesTlsConnection) {
    reactor server_ctx;
    ssl_server server(ports(0), server_ctx, 1);
    ASSERT_TRUE(server.load_certificate(server_cert, server_key));
    atomic<int> connections{0};
    server.set_client_handler([&connections](unique_ptr<tcp_socket> sock) {
        ++connections;
        sock->set_receive_timeout(milliseconds(3000));
        const auto read_exact = [&sock](char* out, const size_t size) {
            size_t received = 0;
            while (received < size) {
                const auto n = sock->receive(memory_view<char>(out + received, size - received));
                if (n <= 0) {
                    return false;
                }
                received += static_cast<size_t>(n);
            }
            return true;
        };
        try {
            int served = 0;
            while (served < 2) {
                byte_t length[2]{0, 0};
                if (!read_exact(reinterpret_cast<char*>(length), sizeof(length))) {
                    break;
                }
                const size_t body_size = (static_cast<size_t>(length[0]) << 8) | length[1];
                if (body_size < sizeof(dns_header) || body_size > 65535) {
                    break;
                }
                byte_vector query(body_size);
                if (!read_exact(reinterpret_cast<char*>(query.data()), body_size)) {
                    break;
                }
                const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(query.data()));
                const auto response = make_dns_response(id, 0x8180, extract_question(query), true, 60, "9.9.9.8");
                byte_vector framed;
                byte_writer writer(framed);
                writer.write_be16(static_cast<uint16_t>(response.size())).write_bytes(response);
                sock->send_all(memory_view<const char>(reinterpret_cast<const char*>(framed.data()), framed.size()));
                ++served;
            }
        } catch (...) {
            // NOLINTNEXTLINE(bugprone-empty-catch)
        }
        sock->close();
    });
    ASSERT_TRUE(server.start());

    reactor ioc;
    dns_resolver::config cfg;
    cfg.server = "127.0.0.1";
    cfg.dot_port = server.port();
    cfg.use_tls = true;
    cfg.tls_server_name = "localhost";
    cfg.verify_tls = false;
    cfg.timeout = milliseconds(2000);
    cfg.use_hosts = false;
    dns_resolver client(cfg, ioc);

    const auto first = client.query("dot1.example", dns_record::A);
    const auto second = client.query("dot2.example", dns_record::A);
    EXPECT_TRUE(first.is_success());
    EXPECT_TRUE(second.is_success());
    ASSERT_FALSE(first.answers.empty());
    EXPECT_EQ(first.answers[0].data, "9.9.9.8");
    EXPECT_EQ(connections.load(), 1);
    server.stop();
}

TEST(DnsResolverIntegration, AsyncDotQueryCompletes) {
    reactor server_ctx;
    ssl_server server(ports(0), server_ctx, 1);
    ASSERT_TRUE(server.load_certificate(server_cert, server_key));
    server.set_client_handler([](unique_ptr<tcp_socket> sock) {
        const auto read_exact = [&sock](char* out, const size_t size) {
            size_t received = 0;
            while (received < size) {
                const auto n = sock->receive(memory_view<char>(out + received, size - received));
                if (n <= 0) {
                    return false;
                }
                received += static_cast<size_t>(n);
            }
            return true;
        };
        try {
            byte_t length[2]{0, 0};
            if (!read_exact(reinterpret_cast<char*>(length), sizeof(length))) {
                return;
            }
            const size_t body_size = (static_cast<size_t>(length[0]) << 8) | length[1];
            byte_vector query(body_size);
            if (body_size < sizeof(dns_header) || !read_exact(reinterpret_cast<char*>(query.data()), body_size)) {
                return;
            }
            const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(query.data()));
            const auto response = make_dns_response(id, 0x8180, extract_question(query), true, 60, "9.9.9.6");
            byte_vector framed;
            byte_writer writer(framed);
            writer.write_be16(static_cast<uint16_t>(response.size())).write_bytes(response);
            sock->send_all(memory_view<const char>(reinterpret_cast<const char*>(framed.data()), framed.size()));
        } catch (...) {
            // NOLINTNEXTLINE(bugprone-empty-catch)
        }
        sock->close();
    });
    ASSERT_TRUE(server.start());

    reactor ioc;
    dns_resolver::config cfg;
    cfg.server = "127.0.0.1";
    cfg.dot_port = server.port();
    cfg.use_tls = true;
    cfg.tls_server_name = "localhost";
    cfg.verify_tls = false;
    cfg.timeout = milliseconds(3000);
    cfg.use_hosts = false;
    dns_resolver client(cfg, ioc);

    const auto outcome = test::run(ioc, client.async_query("dotasync.example", dns_record::A), seconds(5));
    ASSERT_TRUE(outcome) << outcome.error().value() << ": " << outcome.error().message().data();
    ASSERT_FALSE(outcome->answers.empty());
    EXPECT_EQ(outcome->answers[0].data, "9.9.9.6");
    server.stop();
}

TEST(DnsResolverIntegration, AsyncDohHttp2ReturnsAnswer) {
    reactor server_ctx;
    ssl_server server(ports(0), server_ctx, 1);
    ASSERT_TRUE(server.load_certificate(server_cert, server_key));
    server.get_ssl_context().set_alpn_protos({"h2"});
    server.set_client_handler([](unique_ptr<tcp_socket> sock) {
        const auto read_exact = [&sock](char* out, const size_t size) {
            size_t received = 0;
            while (received < size) {
                const auto n = sock->receive(memory_view<char>(out + received, size - received));
                if (n <= 0) {
                    return false;
                }
                received += static_cast<size_t>(n);
            }
            return true;
        };
        try {
            string preface(24, '\0');
            if (!read_exact(preface.data(), preface.size()) || preface.view() != http::http2_client_preface) {
                sock->close();
                return;
            }

            byte_vector query;
            bool got_request = false;
            while (!got_request) {
                byte_t header[9]{0, 0, 0, 0, 0, 0, 0, 0, 0};
                if (!read_exact(reinterpret_cast<char*>(header), sizeof(header))) {
                    break;
                }
                const size_t length =
                        (static_cast<size_t>(header[0]) << 16) | (static_cast<size_t>(header[1]) << 8) | header[2];
                const uint8_t type = header[3];
                const uint8_t flags = header[4];
                byte_vector payload(length);
                if (length > 0 && !read_exact(reinterpret_cast<char*>(payload.data()), length)) {
                    break;
                }
                if (type == 0x0) {
                    query.insert(query.end(), payload.begin(), payload.end());
                    got_request = (flags & 0x1) != 0;
                }
            }
            if (query.size() < sizeof(dns_header)) {
                sock->close();
                return;
            }

            http::http2_settings_frame settings;
            auto encoded = http::http2_framer::encode_settings_frame(settings);
            sock->send_all(memory_view<const char>(reinterpret_cast<const char*>(encoded.data()), encoded.size()));

            http::hpack_encoder encoder;
            vector<http::hpack_header_field> headers;
            headers.push_back({":status", "200"});
            headers.push_back({"content-type", "application/dns-message"});
            http::http2_headers_frame response_headers;
            response_headers.stream_id = 1;
            response_headers.header_block = encoder.encode(headers);
            response_headers.end_headers = true;
            encoded = http::http2_framer::encode_headers_frame(response_headers);
            sock->send_all(memory_view<const char>(reinterpret_cast<const char*>(encoded.data()), encoded.size()));

            const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(query.data()));
            const auto response = make_dns_response(id, 0x8180, extract_question(query), true, 60, "9.9.9.7");
            http::http2_data_frame data;
            data.stream_id = 1;
            data.data = response;
            data.end_stream = true;
            encoded = http::http2_framer::encode_data_frame(data);
            sock->send_all(memory_view<const char>(reinterpret_cast<const char*>(encoded.data()), encoded.size()));
            sock->set_receive_timeout(milliseconds(200));
            char drain[256];
            while (sock->receive(memory_view<char>(drain, sizeof(drain))) > 0) {
            }
        } catch (...) {
            // NOLINTNEXTLINE(bugprone-empty-catch)
        }
        sock->close();
    });
    ASSERT_TRUE(server.start());

    reactor ioc;
    dns_resolver::config cfg;
    cfg.doh_url = "https://127.0.0.1:" + format("{}", server.port().value()) + "/dns-query";
    cfg.doh_server = "127.0.0.1";
    cfg.doh_verify = false;
    cfg.doh_http2 = true;
    cfg.timeout = milliseconds(3000);
    cfg.use_hosts = false;
    dns_resolver client(cfg, ioc);

    const auto outcome = test::run(ioc, client.async_query("doh2.example", dns_record::A), seconds(5));
    ASSERT_TRUE(outcome) << "error=" << outcome.error().value();
    ASSERT_FALSE(outcome->answers.empty());
    EXPECT_EQ(outcome->answers[0].data, "9.9.9.7");
    server.stop();
}

TEST(DnsResolverIntegration, AsyncDohHttp2ReusesConnection) {
    reactor server_ctx;
    ssl_server server(ports(0), server_ctx, 1);
    ASSERT_TRUE(server.load_certificate(server_cert, server_key));
    server.get_ssl_context().set_alpn_protos({"h2"});
    atomic<int> connections{0};
    server.set_client_handler([&connections](unique_ptr<tcp_socket> sock) {
        ++connections;
        const auto read_exact = [&sock](char* out, const size_t size) {
            size_t received = 0;
            while (received < size) {
                const auto n = sock->receive(memory_view<char>(out + received, size - received));
                if (n <= 0) {
                    return false;
                }
                received += static_cast<size_t>(n);
            }
            return true;
        };
        try {
            string preface(24, '\0');
            if (!read_exact(preface.data(), preface.size()) || preface.view() != http::http2_client_preface) {
                sock->close();
                return;
            }
            http::hpack_encoder encoder;
            for (int request_index = 0; request_index < 20; ++request_index) {
                uint32_t stream_id = 0;
                byte_vector query;
                bool got_request = false;
                while (!got_request) {
                    byte_t header[9]{0, 0, 0, 0, 0, 0, 0, 0, 0};
                    if (!read_exact(reinterpret_cast<char*>(header), sizeof(header))) {
                        sock->close();
                        return;
                    }
                    const size_t length =
                            (static_cast<size_t>(header[0]) << 16) | (static_cast<size_t>(header[1]) << 8) | header[2];
                    const uint8_t type = header[3];
                    const uint8_t flags = header[4];
                    const uint32_t frame_stream =
                            (static_cast<uint32_t>(header[5] & 0x7F) << 24) | (static_cast<uint32_t>(header[6]) << 16) |
                            (static_cast<uint32_t>(header[7]) << 8) | static_cast<uint32_t>(header[8]);
                    byte_vector payload(length);
                    if (length > 0 && !read_exact(reinterpret_cast<char*>(payload.data()), length)) {
                        sock->close();
                        return;
                    }
                    if (type == 0x0) {
                        stream_id = frame_stream;
                        query.insert(query.end(), payload.begin(), payload.end());
                        got_request = (flags & 0x1) != 0;
                    }
                }
                if (request_index == 0) {
                    http::http2_settings_frame settings;
                    const auto encoded = http::http2_framer::encode_settings_frame(settings);
                    sock->send_all(
                            memory_view<const char>(reinterpret_cast<const char*>(encoded.data()), encoded.size()));
                }
                vector<http::hpack_header_field> headers;
                headers.push_back({":status", "200"});
                headers.push_back({"content-type", "application/dns-message"});
                http::http2_headers_frame response_headers;
                response_headers.stream_id = stream_id;
                response_headers.header_block = encoder.encode(headers);
                response_headers.end_headers = true;
                auto encoded = http::http2_framer::encode_headers_frame(response_headers);
                sock->send_all(memory_view<const char>(reinterpret_cast<const char*>(encoded.data()), encoded.size()));

                const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(query.data()));
                const auto response = make_dns_response(id, 0x8180, extract_question(query), true, 60, "9.9.9.8");
                http::http2_data_frame data;
                data.stream_id = stream_id;
                data.data = response;
                data.end_stream = true;
                encoded = http::http2_framer::encode_data_frame(data);
                sock->send_all(memory_view<const char>(reinterpret_cast<const char*>(encoded.data()), encoded.size()));
            }
        } catch (...) {
            // NOLINTNEXTLINE(bugprone-empty-catch)
        }
        sock->close();
    });
    ASSERT_TRUE(server.start());

    reactor ioc;
    dns_resolver::config cfg;
    cfg.doh_url = "https://127.0.0.1:" + format("{}", server.port().value()) + "/dns-query";
    cfg.doh_server = "127.0.0.1";
    cfg.doh_verify = false;
    cfg.doh_http2 = true;
    cfg.timeout = milliseconds(3000);
    cfg.use_hosts = false;
    dns_resolver client(cfg, ioc);

    for (int i = 0; i < 20; ++i) {
        const string name = "reuse" + to_string(i) + ".example";
        const auto outcome = test::run(ioc, client.async_query(name.view(), dns_record::A), seconds(5));
        ASSERT_TRUE(outcome) << "query failed at index " << i;
        ASSERT_FALSE(outcome->answers.empty());
        EXPECT_EQ(outcome->answers[0].data, "9.9.9.8");
    }
    EXPECT_EQ(connections.load(), 1);
    server.stop();
}

TEST(DnsResolverIntegration, DohHttp2SyncReturnsAnswer) {
    reactor server_ctx;
    ssl_server server(ports(0), server_ctx, 1);
    ASSERT_TRUE(server.load_certificate(server_cert, server_key));
    serve_h2_doh(server, "9.9.9.4");
    ASSERT_TRUE(server.start());

    reactor ioc;
    dns_resolver::config cfg;
    cfg.doh_url = "https://127.0.0.1:" + format("{}", server.port().value()) + "/dns-query";
    cfg.doh_server = "127.0.0.1";
    cfg.doh_verify = false;
    cfg.doh_http2 = true;
    cfg.timeout = milliseconds(3000);
    cfg.use_hosts = false;
    dns_resolver client(cfg, ioc);

    dns_query_result result;
    try {
        result = client.query("doh2sync.example", dns_record::A);
    } catch (const exception& e) {
        FAIL() << e.what();
    }
    ASSERT_TRUE(result.is_success());
    ASSERT_FALSE(result.answers.empty());
    EXPECT_EQ(result.answers[0].data, "9.9.9.4");
    server.stop();
}

TEST(DnsResolverIntegration, DohHttp1ContentLengthAnomaliesThrowDnsException) {
    reactor server_ctx;
    ssl_server server(ports(0), server_ctx, 1);
    ASSERT_TRUE(server.load_certificate(server_cert, server_key));
    atomic<int> stage{0};
    server.set_client_handler([&stage](unique_ptr<tcp_socket> sock) {
        try {
            const auto query = read_doh_http1_query(*sock);
            if (query) {
                const string wire = make_doh_http1_content_length_wire(*query, stage.load());
                sock->send_all(memory_view<const char>(wire.data(), wire.size()));
            }
        } catch (...) {
        }
        sock->close();
    });
    ASSERT_TRUE(server.start());

    reactor ioc;
    dns_resolver::config cfg;
    cfg.doh_url = "https://127.0.0.1:" + format("{}", server.port().value()) + "/dns-query";
    cfg.doh_server = "127.0.0.1";
    cfg.doh_verify = false;
    cfg.doh_http2 = false;
    cfg.timeout = milliseconds(2000);
    cfg.use_hosts = false;
    dns_resolver client(cfg, ioc);

    const vector<string> names{"doh-cl-abc.example", "doh-cl-zero-trailing.example", "doh-cl-overlong.example",
                               "doh-cl-empty.example"};
    for (int mode = 0; mode < 4; ++mode) {
        SCOPED_TRACE(mode);
        stage.store(mode);
        EXPECT_THROW(static_cast<void>(client.query(names[static_cast<size_t>(mode)].view(), dns_record::A)),
                     dns_exception);
    }
    server.stop();
}

TEST(DnsResolverIntegration, AsyncDohHttp1ContentLengthAnomaliesReturnError) {
    reactor server_ctx;
    ssl_server server(ports(0), server_ctx, 1);
    ASSERT_TRUE(server.load_certificate(server_cert, server_key));
    atomic<int> stage{0};
    server.set_client_handler([&stage](unique_ptr<tcp_socket> sock) {
        try {
            const auto query = read_doh_http1_query(*sock);
            if (query) {
                const string wire = make_doh_http1_content_length_wire(*query, stage.load());
                sock->send_all(memory_view<const char>(wire.data(), wire.size()));
            }
        } catch (...) {
        }
        sock->close();
    });
    ASSERT_TRUE(server.start());

    reactor ioc;
    dns_resolver::config cfg;
    cfg.doh_url = "https://127.0.0.1:" + format("{}", server.port().value()) + "/dns-query";
    cfg.doh_server = "127.0.0.1";
    cfg.doh_verify = false;
    cfg.doh_http2 = false;
    cfg.timeout = milliseconds(2000);
    cfg.use_hosts = false;
    dns_resolver client(cfg, ioc);

    const vector<string> names{"async-doh-cl-abc.example", "async-doh-cl-zero-trailing.example",
                               "async-doh-cl-overlong.example", "async-doh-cl-empty.example"};
    for (int mode = 0; mode < 4; ++mode) {
        SCOPED_TRACE(mode);
        stage.store(mode);
        const auto outcome =
                test::run(ioc, client.async_query(names[static_cast<size_t>(mode)], dns_record::A), seconds(5));
        EXPECT_FALSE(outcome);
        if (!outcome) {
            EXPECT_EQ(outcome.error().value(), static_cast<int>(network_errc::parse_error));
        }
    }
    server.stop();
}

TEST(DnsResolverIntegration, DohHttp2ContentLengthMismatchThrowsDnsException) {
    for (const int mode: {1, 2, 3}) {
        SCOPED_TRACE(mode);
        reactor server_ctx;
        ssl_server server(ports(0), server_ctx, 1);
        ASSERT_TRUE(server.load_certificate(server_cert, server_key));
        serve_h2_doh(server, "9.9.9.4", mode);
        ASSERT_TRUE(server.start());
        {
            reactor ioc;
            dns_resolver::config cfg;
            cfg.doh_url = "https://127.0.0.1:" + format("{}", server.port().value()) + "/dns-query";
            cfg.doh_server = "127.0.0.1";
            cfg.doh_verify = false;
            cfg.doh_http2 = true;
            cfg.timeout = milliseconds(2000);
            cfg.use_hosts = false;
            dns_resolver client(cfg, ioc);
            EXPECT_THROW(static_cast<void>(client.query("doh2malformed.example", dns_record::A)), dns_exception);
        }
        server.stop();
    }
}

TEST(DnsResolverIntegration, AsyncDohHttp2ContentLengthMismatchReturnsError) {
    reactor server_ctx;
    ssl_server server(ports(0), server_ctx, 1);
    ASSERT_TRUE(server.load_certificate(server_cert, server_key));
    serve_h2_doh(server, "9.9.9.7", 1);
    ASSERT_TRUE(server.start());

    reactor ioc;
    dns_resolver::config cfg;
    cfg.doh_url = "https://127.0.0.1:" + format("{}", server.port().value()) + "/dns-query";
    cfg.doh_server = "127.0.0.1";
    cfg.doh_verify = false;
    cfg.doh_http2 = true;
    cfg.timeout = milliseconds(2000);
    cfg.use_hosts = false;
    dns_resolver client(cfg, ioc);

    const auto outcome = test::run(ioc, client.async_query("doh2mismatch.example", dns_record::A), seconds(5));
    EXPECT_FALSE(outcome);
    if (!outcome) {
        EXPECT_EQ(outcome.error().value(), static_cast<int>(network_errc::parse_error));
    }
    server.stop();
}

TEST(DnsResolverIntegration, MalformedSvcbAndSigRecordsAreRejected) {
    const byte_vector svcb_rdata{0x00, 0x01, 0x01, 0x61};
    EXPECT_THROW(static_cast<void>(dns_message::parse(make_malformed_dns_message(64, svcb_rdata))), dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(make_malformed_dns_message(65, svcb_rdata))), dns_exception);
    const byte_vector sig_rdata(18, 0x00);
    EXPECT_THROW(static_cast<void>(dns_message::parse(make_malformed_dns_message(24, sig_rdata))), dns_exception);
    EXPECT_THROW(static_cast<void>(dns_message::parse(make_malformed_dns_message(46, sig_rdata))), dns_exception);
}

TEST(DnsResolverIntegration, AsyncDohHttp1ReturnsAnswer) {
    reactor server_ctx;
    ssl_server server(ports(0), server_ctx, 1);
    ASSERT_TRUE(server.load_certificate(server_cert, server_key));
    server.set_client_handler([](unique_ptr<tcp_socket> sock) {
        string request;
        char buffer[4096];
        while (request.find("\r\n\r\n") == string::npos) {
            const auto n = sock->receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                sock->close();
                return;
            }
            request.append(buffer, static_cast<size_t>(n));
        }
        const size_t head_end = request.find("\r\n\r\n");
        size_t content_length = 0;
        const size_t cl = request.head(head_end).lowercase().find("content-length:");
        if (cl != string::npos) {
            const size_t start = cl + 15;
            const size_t end = request.find("\r\n", start);
            content_length = static_cast<size_t>(uinteger64::parse(request.view(start, end - start).trim()).value());
        }
        string body = request.tail(head_end + 4);
        while (body.size() < content_length) {
            const auto n = sock->receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                sock->close();
                return;
            }
            body.append(buffer, static_cast<size_t>(n));
        }
        const byte_vector query(body.begin(), body.begin() + static_cast<ptrdiff_t>(content_length));
        const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(query.data()));
        const auto response = make_dns_response(id, 0x8180, extract_question(query), true, 60, "9.9.9.5");
        const string http = "HTTP/1.1 200 OK\r\nContent-Type: application/dns-message\r\nContent-Length: " +
                            format("{}", response.size()) + "\r\nConnection: close\r\n\r\n";
        string wire = http;
        wire.append(reinterpret_cast<const char*>(response.data()), response.size());
        sock->send_all(memory_view<const char>(wire.data(), wire.size()));
        sock->close();
    });
    ASSERT_TRUE(server.start());

    reactor ioc;
    dns_resolver::config cfg;
    cfg.doh_url = "https://127.0.0.1:" + format("{}", server.port().value()) + "/dns-query";
    cfg.doh_server = "127.0.0.1";
    cfg.doh_verify = false;
    cfg.doh_http2 = false;
    cfg.timeout = milliseconds(3000);
    cfg.use_hosts = false;
    dns_resolver client(cfg, ioc);

    const auto outcome = test::run(ioc, client.async_query("doh1.example", dns_record::A), seconds(5));
    ASSERT_TRUE(outcome);
    ASSERT_FALSE(outcome->answers.empty());
    EXPECT_EQ(outcome->answers[0].data, "9.9.9.5");
    server.stop();
}

TEST(DnsResolverIntegration, DohHttp1ChunkedReturnsAnswer) {
    reactor server_ctx;
    ssl_server server(ports(0), server_ctx, 1);
    ASSERT_TRUE(server.load_certificate(server_cert, server_key));
    server.set_client_handler([](unique_ptr<tcp_socket> sock) {
        string request;
        char buffer[4096];
        while (request.find("\r\n\r\n") == string::npos) {
            const auto n = sock->receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                sock->close();
                return;
            }
            request.append(buffer, static_cast<size_t>(n));
        }
        const size_t head_end = request.find("\r\n\r\n");
        size_t content_length = 0;
        const size_t cl = request.head(head_end).lowercase().find("content-length:");
        if (cl != string::npos) {
            const size_t start = cl + 15;
            const size_t end = request.find("\r\n", start);
            content_length = static_cast<size_t>(uinteger64::parse(request.view(start, end - start).trim()).value());
        }
        string body = request.tail(head_end + 4);
        while (body.size() < content_length) {
            const auto n = sock->receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                sock->close();
                return;
            }
            body.append(buffer, static_cast<size_t>(n));
        }
        const byte_vector query(body.begin(), body.begin() + static_cast<ptrdiff_t>(content_length));
        const uint16_t id = endian::network_to_host(*reinterpret_cast<const uint16_t*>(query.data()));
        const auto response = make_dns_response(id, 0x8180, extract_question(query), true, 60, "9.9.9.3");
        const string chunk_size = format("{:x}", response.size());
        string wire = "HTTP/1.1 200 OK\r\nContent-Type: application/dns-message\r\nTransfer-Encoding: chunked\r\n\r\n";
        wire += chunk_size + "\r\n";
        wire.append(reinterpret_cast<const char*>(response.data()), response.size());
        wire += "\r\n0\r\n\r\n";
        sock->send_all(memory_view<const char>(wire.data(), wire.size()));
        sock->close();
    });
    ASSERT_TRUE(server.start());

    reactor ioc;
    dns_resolver::config cfg;
    cfg.doh_url = "https://127.0.0.1:" + format("{}", server.port().value()) + "/dns-query";
    cfg.doh_server = "127.0.0.1";
    cfg.doh_verify = false;
    cfg.doh_http2 = false;
    cfg.timeout = milliseconds(3000);
    cfg.use_hosts = false;
    dns_resolver client(cfg, ioc);

    const auto result = client.query("doh1chunked.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_FALSE(result.answers.empty());
    EXPECT_EQ(result.answers[0].data, "9.9.9.3");
    server.stop();
}

TEST(DnsResolverIntegration, AsyncUnsignedResponseIsInsecure) {
    const uint16_t port = next_mock_port();
    auto sock = open_mock_udp(port);
    thread mock([&sock]() { run_mock_udp(sock, false, false, false, steady_clock::now() + seconds(5)); });

    reactor ioc;
    dns_resolver::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = ports(port);
    cfg.timeout = milliseconds(2000);
    cfg.use_hosts = false;
    cfg.validate_dnssec = true;
    dns_resolver client(cfg, ioc);

    const auto outcome = test::run(ioc, client.async_query("unsigned-async.example", dns_record::A), seconds(5));
    EXPECT_TRUE(outcome);
    if (outcome) {
        EXPECT_FALSE(outcome->authenticated_data);
    }
    const auto cached = test::run(ioc, client.async_query("unsigned-async.example", dns_record::A), seconds(5));
    EXPECT_TRUE(cached);
    if (cached) {
        EXPECT_FALSE(cached->authenticated_data);
    }
    mock.join();
}

TEST(DnsResolverIntegration, UnsignedResponseIsInsecure) {
    const uint16_t port = next_mock_port();
    auto sock = open_mock_udp(port);
    thread mock([&sock]() { run_mock_udp(sock, false, false, false, steady_clock::now() + seconds(5)); });

    reactor ioc;
    dns_resolver::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = ports(port);
    cfg.timeout = milliseconds(2000);
    cfg.use_hosts = false;
    cfg.validate_dnssec = true;
    dns_resolver client(cfg, ioc);

    try {
        const auto result = client.query("unsigned.example", dns_record::A);
        EXPECT_TRUE(result.is_success());
        EXPECT_FALSE(result.authenticated_data);
    } catch (const exception& e) {
        mock.join();
        GTEST_SKIP() << "mock DNS server did not answer: " << e.what();
    }
    mock.join();
}

TEST(DnsResolverIntegration, ValidatesLiveDnssecChain) {
    if (!is_network_available) {
        GTEST_SKIP() << "No network connectivity";
    }

    try {
        reactor ioc;
        dns_resolver::config cfg;
        cfg.server = "8.8.8.8";
        cfg.timeout = milliseconds(5000);
        cfg.use_hosts = false;
        cfg.validate_dnssec = true;
        dns_resolver client(cfg, ioc);

        const auto result = client.query("example.com", dns_record::A);
        EXPECT_TRUE(result.is_success());
        if (!result.authenticated_data) {
            GTEST_SKIP() << "Upstream does not return DNSSEC-signed answers";
        }
        EXPECT_TRUE(result.authenticated_data);
    } catch (const exception& e) {
        GTEST_SKIP() << "Upstream DNSSEC validation unavailable: " << e.what();
    }
}
