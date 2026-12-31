#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/async/coroutine/cancellation.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/network/http/http2/http2_protocol.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <helper/async.hpp>
#include <helper/network_helpers.hpp>
#include <helper/tls_vectors.hpp>
#include <gtest/gtest.h>
#if defined(NEFORCE_PLATFORM_LINUX) && defined(__has_include)
#    if __has_include(<valgrind/valgrind.h>)
#        include <valgrind/valgrind.h>
#        define NEFORCE_TEST_VALGRIND_HEADER 1
#    endif
#endif
using namespace neforce;
using namespace neforce::dns;
using neforce::test::append_a_record;
using neforce::test::append_question;
using neforce::test::encode_name;
using neforce::test::make_header;
using neforce::test::question_end;
using neforce::test::question_name;
using neforce::test::question_type;

namespace {
    bool running_on_valgrind() noexcept {
#ifdef NEFORCE_TEST_VALGRIND_HEADER
        return RUNNING_ON_VALGRIND != 0;
#else
        return false;
#endif
    }

    dns_query_result make_ttl_result(const vector<uint32_t>& ttls, const bool success = true) {
        dns_query_result result;
        result.response_code = success ? dns_response::non_error : dns_response::name_error;
        for (const uint32_t ttl: ttls) {
            result.answers.push_back(dns_record("www.example.com", dns_record::A, dns_class::internet, ttl, "1.2.3.4"));
        }
        return result;
    }


    void add_record(byte_vector& message, const string_view owner, const uint16_t type, const uint32_t ttl,
                    const byte_vector& rdata) {
        byte_writer writer(message);
        writer.write_bytes(encode_name(owner))
                .write_be16(type)
                .write_be16(1)
                .write_be32(ttl)
                .write_be16(static_cast<uint16_t>(rdata.size()))
                .write_bytes(rdata);
    }

    byte_vector make_header_2(const byte_vector& query, const uint16_t flags, const uint16_t ancount,
                              const uint16_t nscount, const uint16_t arcount) {
        byte_vector message;
        byte_writer writer(message);
        writer.write_be16(endian::read_be16(query.data()))
                .write_be16(static_cast<uint16_t>(flags | (endian::read_be16(query.data() + 2) & 0x0100)))
                .write_be16(1)
                .write_be16(ancount)
                .write_be16(nscount)
                .write_be16(arcount);
        const size_t end = question_end(query);
        writer.write_bytes(query.data() + 12, static_cast<size_t>(end - 12));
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
        add_record(message, zone, 2, 60, encode_name(ns));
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
        add_record(message, owner, 5, 60, encode_name(target));
        return message;
    }

    byte_vector make_nxdomain(const byte_vector& query) { return make_header_2(query, 0x8003, 0, 0, 0); }

    byte_vector make_servfail(const byte_vector& query) { return make_header_2(query, 0x8002, 0, 0, 0); }

    uint16_t pick_port() {
        for (int attempt = 0; attempt < 10; ++attempt) {
            udp_socket socket;
            socket.open();
            socket.bind(*ip_address::parse("127.0.0.1", ports{0}));
            const optional<ip_address> endpoint = socket.local_endpoint();
            const uint16_t port = endpoint ? endpoint->port().value() : 0;
            socket.close();
            if (port != 0) {
                return port;
            }
        }
        return 0;
    }

    string unique_test_name(const string& base) { return base + "_" + to_string(process::current_id()); }

    template <typename Predicate>
    bool wait_until(Predicate predicate, const milliseconds timeout = milliseconds(1000)) {
        const auto deadline = steady_clock::now() + timeout;
        while (steady_clock::now() < deadline) {
            if (predicate()) {
                return true;
            }
            this_thread::sleep_for(milliseconds(2));
        }
        return predicate();
    }

    string expect_dns_failure(dns_resolver& resolver, const string_view domain) {
        try {
            static_cast<void>(resolver.query(domain, dns_record::A));
        } catch (const dns_exception& e) {
            return string(e.what());
        } catch (const exception& e) {
            return string(e.what());
        }
        return {};
    }

    path make_hosts_file() {
        const path file_path = path::current_path() / unique_test_name("dns_feature_hosts.txt").view();
        static_cast<void>(filesystem::remove(file_path));
        file hosts;
        static_cast<void>(hosts.open(file_path, false, file_access::write, file_shared::share_read_write,
                                     file_creation::create_force));
        hosts.write("127.0.0.1 myhost.example\n::1 myhost.example\n192.0.2.10 myhost.example\n");
        hosts.close();
        return file_path;
    }

    byte_vector rr_wire(const string& owner, const uint16_t type, const uint32_t ttl, const byte_vector& rdata,
                        const uint16_t klass = 1) {
        byte_vector out = encode_name(owner);
        byte_writer writer(out);
        writer.write_be16(type).write_be16(klass).write_be32(ttl).write_be16(static_cast<uint16_t>(rdata.size()));
        writer.write_bytes(rdata);
        return out;
    }

    byte_vector resp_with_rdata(const uint16_t type, const byte_vector& rdata, const uint16_t flags = 0x8180,
                                const uint32_t ttl = 60, const uint16_t klass = 1, const uint16_t id = 1234) {
        byte_vector response = make_header(id, flags, 1, 1, 0, 0);
        append_question(response, "example.com", type);
        const byte_vector record = rr_wire("example.com", type, ttl, rdata, klass);
        response.insert(response.end(), record.begin(), record.end());
        return response;
    }

    byte_vector char_string(const string& value) {
        byte_vector out;
        out.push_back(static_cast<byte_t>(value.size()));
        out.insert(out.end(), value.begin(), value.end());
        return out;
    }

    void append_u16(byte_vector& out, const uint16_t value) {
        byte_writer writer(out);
        writer.write_be16(value);
    }

    void append_u32(byte_vector& out, const uint32_t value) {
        byte_writer writer(out);
        writer.write_be32(value);
    }

    byte_vector signed_rdata(const string& signer, const byte_vector& signature, const uint16_t covered = 1,
                             const uint32_t expiration = 200, const uint32_t inception = 100) {
        byte_vector rdata;
        byte_writer writer(rdata);
        writer.write_be16(covered).write_u8(8).write_u8(2).write_be32(300).write_be32(expiration).write_be32(inception);
        writer.write_be16(1234);
        const byte_vector name = encode_name(signer);
        writer.write_bytes(name).write_bytes(signature);
        return rdata;
    }

    byte_vector svcb_rdata(const uint16_t priority, const string& target, const byte_vector& params) {
        byte_vector rdata;
        byte_writer writer(rdata);
        writer.write_be16(priority);
        const byte_vector name = encode_name(target);
        writer.write_bytes(name).write_bytes(params);
        return rdata;
    }

    byte_vector svcb_param(const uint16_t key, const byte_vector& value) {
        byte_vector out;
        byte_writer writer(out);
        writer.write_be16(key).write_be16(static_cast<uint16_t>(value.size())).write_bytes(value);
        return out;
    }

    byte_vector opt_rr(const uint16_t payload, const uint32_t ttl, const byte_vector& options) {
        byte_vector out{0x00};
        byte_writer writer(out);
        writer.write_be16(41).write_be16(payload).write_be32(ttl).write_be16(static_cast<uint16_t>(options.size()));
        writer.write_bytes(options);
        return out;
    }

    byte_vector stub_ipv6_rdata(const string& address) {
        const auto parsed = ip_address::parse(string(address));
        EXPECT_TRUE(parsed.has_value());
        const auto* bytes = reinterpret_cast<const byte_t*>(&parsed->address().get<::sockaddr_in6>().sin6_addr);
        return byte_vector(bytes, bytes + 16);
    }

    byte_vector stub_response_header(const byte_vector& query, const uint16_t flags, const uint16_t ancount,
                                     const uint16_t nscount = 0, const uint16_t arcount = 0) {
        byte_vector response;
        byte_writer writer(response);
        writer.write_be16(endian::read_be16(query.data()))
                .write_be16(flags)
                .write_be16(1)
                .write_be16(ancount)
                .write_be16(nscount)
                .write_be16(arcount);
        const size_t end = question_end(query);
        writer.write_bytes(query.data() + 12, end - 12);
        return response;
    }

    byte_vector stub_rr(const byte_vector& owner_wire, const uint16_t type, const uint32_t ttl,
                        const byte_vector& rdata, const uint16_t klass = 1) {
        byte_vector out = owner_wire;
        byte_writer writer(out);
        writer.write_be16(type).write_be16(klass).write_be32(ttl).write_be16(static_cast<uint16_t>(rdata.size()));
        writer.write_bytes(rdata);
        return out;
    }

    const byte_vector stub_owner_pointer{0xC0, 0x0C};

    byte_vector stub_a_answer(const string& ip, const uint32_t ttl = 60) {
        return stub_rr(stub_owner_pointer, 1, ttl, ipv4_rdata(ip.view()));
    }

    byte_vector stub_aaaa_answer(const string& ip, const uint32_t ttl = 60) {
        return stub_rr(stub_owner_pointer, 28, ttl, stub_ipv6_rdata(ip));
    }

    byte_vector stub_cname_answer(const string& target, const uint32_t ttl = 60) {
        return stub_rr(stub_owner_pointer, 5, ttl, encode_name(target));
    }

    byte_vector stub_mx_answer(const uint16_t preference, const string& target, const uint32_t ttl = 60) {
        byte_vector rdata;
        byte_writer writer(rdata);
        writer.write_be16(preference);
        const byte_vector name = encode_name(target);
        writer.write_bytes(name);
        return stub_rr(stub_owner_pointer, 15, ttl, rdata);
    }

    byte_vector stub_txt_answer(const string& text, const uint32_t ttl = 60) {
        byte_vector rdata;
        rdata.push_back(static_cast<byte_t>(text.size()));
        rdata.insert(rdata.end(), text.begin(), text.end());
        return stub_rr(stub_owner_pointer, 16, ttl, rdata);
    }

    byte_vector stub_srv_answer(const uint16_t priority, const uint16_t weight, const uint16_t port,
                                const string& target, const uint32_t ttl = 60) {
        byte_vector rdata;
        byte_writer writer(rdata);
        writer.write_be16(priority).write_be16(weight).write_be16(port);
        const byte_vector name = encode_name(target);
        writer.write_bytes(name);
        return stub_rr(stub_owner_pointer, 33, ttl, rdata);
    }

    byte_vector stub_soa_rdata(const string& mname, const string& rname, const uint32_t serial,
                               const uint32_t minimum) {
        byte_vector rdata = encode_name(mname);
        byte_writer writer(rdata);
        const byte_vector encoded_rname = encode_name(rname);
        writer.write_bytes(encoded_rname).write_be32(serial).write_be32(3600).write_be32(600).write_be32(86400);
        writer.write_be32(minimum);
        return rdata;
    }

    byte_vector stub_soa_answer(const string& mname, const string& rname, const uint32_t serial, const uint32_t minimum,
                                const uint32_t ttl = 60) {
        return stub_rr(stub_owner_pointer, 6, ttl, stub_soa_rdata(mname, rname, serial, minimum));
    }

    byte_vector stub_ptr_answer(const string& target, const uint32_t ttl = 60) {
        return stub_rr(stub_owner_pointer, 12, ttl, encode_name(target));
    }

    byte_vector stub_opt_record(const uint32_t ttl_extension, const byte_vector& options) {
        byte_vector out{0x00};
        byte_writer writer(out);
        writer.write_be16(41).write_be16(1232).write_be32(ttl_extension);
        writer.write_be16(static_cast<uint16_t>(options.size())).write_bytes(options);
        return out;
    }

    vector<dns_edns_option> stub_query_options(const byte_vector& query) {
        vector<dns_edns_option> options;
        if (query.size() < sizeof(dns_header) || endian::read_be16(query.data() + 10) == 0) {
            return options;
        }
        size_t offset = question_end(query);
        if (offset >= query.size()) {
            return options;
        }
        offset += 1;
        if (offset + 10 > query.size()) {
            return options;
        }
        offset += 2;
        offset += 6;
        const uint16_t rdlength = endian::read_be16(query.data() + offset);
        offset += 2;
        if (offset + rdlength > query.size()) {
            return options;
        }
        const size_t end = offset + rdlength;
        while (offset + 4 <= end) {
            dns_edns_option option;
            option.code = endian::read_be16(query.data() + offset);
            const uint16_t length = endian::read_be16(query.data() + offset + 2);
            offset += 4;
            if (offset + length > end) {
                break;
            }
            option.data.assign(query.begin() + static_cast<ptrdiff_t>(offset),
                               query.begin() + static_cast<ptrdiff_t>(offset + length));
            offset += length;
            options.push_back(move(option));
        }
        return options;
    }

    struct resolver_stub_server {
        string bind_address{"127.0.0.1"};
        udp_socket udp;
        unique_ptr<tcp_acceptor> tcp;
        atomic<bool> stop{false};
        atomic<int> udp_requests{0};
        atomic<int> tcp_requests{0};
        atomic<int> tcp_accepts{0};
        atomic<uint16_t> last_client_port{0};
        atomic<int> client_port_changes{0};
        uint16_t port{0};
        thread worker;
        function<byte_vector(const byte_vector&)> on_udp;
        function<byte_vector(const byte_vector&)> on_tcp;
        vector<byte_vector> extra_udp_datagrams;
        size_t hold_udp_responses_until{0};
        milliseconds udp_response_pacing{0};
        milliseconds idle_sleep{2};
        vector<pair<byte_vector, ip_address>> held_udp_responses;
        int tcp_declared_length{-1};

        ~resolver_stub_server() { finish(); }

        void send_udp_datagram(const byte_vector& data, const ip_address& endpoint) {
            if (data.empty()) {
                return;
            }
            const auto deadline = steady_clock::now() + milliseconds(250);
            while (!stop.load() && steady_clock::now() < deadline) {
                try {
                    const ssize_t sent = udp.send_to(
                            memory_view<const char>(reinterpret_cast<const char*>(data.data()), data.size()), endpoint);
                    if (sent == static_cast<ssize_t>(data.size())) {
                        return;
                    }
                } catch (...) {
                }
                this_thread::sleep_for(milliseconds(1));
            }
        }

        void pace_udp_response() {
            if (stop.load()) {
                return;
            }
            if (udp_response_pacing.count() > 0) {
                this_thread::sleep_for(udp_response_pacing);
            } else {
                this_thread::yield();
            }
        }

        bool start(const bool with_tcp = false) {
            for (int attempt = 0; attempt < 256; ++attempt) {
                if (attempt >= 20) {
                    this_thread::sleep_for(milliseconds(1));
                }
                unique_ptr<tcp_acceptor> candidate_tcp;
                uint16_t candidate_port = 0;
                if (with_tcp) {
                    try {
                        candidate_tcp = make_unique<tcp_acceptor>();
                        candidate_tcp->open(*ip_address::parse(bind_address, ports{0}));
                        candidate_tcp->set_nonblocking(true);
                        const auto tcp_endpoint = candidate_tcp->local_endpoint();
                        if (!tcp_endpoint) {
                            continue;
                        }
                        candidate_port = tcp_endpoint->port().value();
                    } catch (...) {
                        continue;
                    }
                }
                udp_socket candidate;
                try {
                    candidate.open(ip_family::inet4);
                    if (with_tcp) {
                        static_cast<void>(candidate.set_reuse_address(true));
                        candidate.bind(*ip_address::parse(bind_address, ports{candidate_port}));
                    } else {
                        candidate.bind(*ip_address::parse(bind_address, ports{0}));
                    }
                } catch (...) {
                    candidate.close();
                    continue;
                }
                const auto endpoint = candidate.local_endpoint();
                if (!endpoint) {
                    candidate.close();
                    continue;
                }
                if (!with_tcp) {
                    candidate_port = endpoint->port().value();
                }
                candidate.set_nonblocking(true);
                udp = move(candidate);
                tcp = move(candidate_tcp);
                port = candidate_port;
                try {
                    worker = thread([this]() { serve(); });
                } catch (...) {
                    tcp.reset();
                    udp.close();
                    port = 0;
                    continue;
                }
                return true;
            }
            return false;
        }

        void serve() {
            byte_vector buffer(65535);
            while (!stop.load()) {
                bool activity = false;
                try {
                    const auto received =
                            udp.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
                    if (received.first > 0) {
                        activity = true;
                        udp_requests.fetch_add(1);
                        const uint16_t client_port = received.second.port().value();
                        const uint16_t previous_port = last_client_port.exchange(client_port);
                        if (previous_port != 0 && previous_port != client_port) {
                            client_port_changes.fetch_add(1);
                        }
                        const byte_vector query(buffer.begin(), buffer.begin() + received.first);
                        byte_vector response;
                        if (on_udp) {
                            response = on_udp(query);
                        }
                        const bool holding =
                                hold_udp_responses_until > 0 && udp_requests.load() < hold_udp_responses_until;
                        if (holding) {
                            if (!response.empty()) {
                                held_udp_responses.emplace_back(move(response), received.second);
                            }
                            for (const auto& extra: extra_udp_datagrams) {
                                held_udp_responses.emplace_back(extra, received.second);
                            }
                        } else {
                            if (!held_udp_responses.empty()) {
                                for (const auto& held: held_udp_responses) {
                                    send_udp_datagram(held.first, held.second);
                                    pace_udp_response();
                                }
                                held_udp_responses.clear();
                            }
                            if (!response.empty()) {
                                send_udp_datagram(response, received.second);
                                pace_udp_response();
                            }
                            for (const auto& extra: extra_udp_datagrams) {
                                send_udp_datagram(extra, received.second);
                                pace_udp_response();
                            }
                        }
                    }
                } catch (...) {
                }
                if (tcp) {
                    try {
                        auto client = tcp->accept_nonblock();
                        if (client) {
                            activity = true;
                            tcp_accepts.fetch_add(1);
                            serve_tcp(move(*client));
                        }
                    } catch (...) {
                    }
                }
                if (!activity) {
                    if (idle_sleep.count() > 0) {
                        this_thread::sleep_for(idle_sleep);
                    }
                }
            }
        }

        void serve_tcp(tcp_socket client) {
            try {
                client.set_nonblocking(false);
                client.set_receive_timeout(milliseconds(5000));
                client.set_send_timeout(milliseconds(200));
                while (!stop.load()) {
                    const vector<char> prefix = client.receive_all(2);
                    if (prefix.size() != 2) {
                        break;
                    }
                    const size_t length =
                            (static_cast<size_t>(static_cast<byte_t>(prefix[0])) << 8) | static_cast<byte_t>(prefix[1]);
                    if (length == 0) {
                        break;
                    }
                    const vector<char> raw = client.receive_all(length);
                    if (raw.size() != length) {
                        break;
                    }
                    tcp_requests.fetch_add(1);
                    const byte_vector query(raw.begin(), raw.end());
                    if (!on_tcp) {
                        break;
                    }
                    const byte_vector response = on_tcp(query);
                    if (response.empty()) {
                        break;
                    }
                    byte_vector framed;
                    byte_writer writer(framed);
                    const uint16_t declared_length = tcp_declared_length >= 0
                                                             ? static_cast<uint16_t>(tcp_declared_length)
                                                             : static_cast<uint16_t>(response.size());
                    writer.write_be16(declared_length).write_bytes(response);
                    client.send_all(
                            memory_view<const char>(reinterpret_cast<const char*>(framed.data()), framed.size()));
                    if (tcp_declared_length >= 0) {
                        break;
                    }
                }
            } catch (...) {
            }
            client.close();
        }

        void finish() {
            stop.store(true);
            if (worker.joinable()) {
                worker.join();
            }
            udp.close();
            if (tcp) {
                tcp->close();
            }
        }
    };

    dns_resolver::config stub_config(const uint16_t port, const milliseconds timeout = milliseconds(400)) {
        dns_resolver::config cfg{};
        cfg.server = "127.0.0.1";
        cfg.port = ports{port};
        cfg.timeout = timeout;
        cfg.use_hosts = false;
        cfg.health.min_timeout = milliseconds(20);
        cfg.health.max_timeout = milliseconds(500);
        cfg.health.default_timeout = timeout;
        cfg.health.probe_probability = 0.0;
        return cfg;
    }

    string stub_hex_lower(const size_t value) {
        if (value == 0) {
            return "0";
        }
        string digits;
        size_t remaining = value;
        while (remaining > 0) {
            digits.push_back("0123456789abcdef"[remaining & 0xF]);
            remaining >>= 4;
        }
        string reversed;
        for (size_t index = digits.size(); index > 0; --index) {
            reversed.push_back(digits[index - 1]);
        }
        return reversed;
    }

    byte_vector stub_http_body_query(const string& request) {
        const size_t header_end = request.find("\r\n\r\n");
        if (header_end == string::npos) {
            return {};
        }
        const string head = request.head(header_end + 4);
        const size_t cl = head.lowercase().find("content-length:");
        if (cl == string::npos) {
            return {};
        }
        const size_t value_start = cl + 15;
        const size_t value_end = head.find("\r\n", value_start);
        if (value_end == string::npos) {
            return {};
        }
        const size_t length = static_cast<size_t>(to_uint64(head.view(value_start, value_end - value_start).trim()));
        if (request.size() < header_end + 4 + length) {
            return {};
        }
        byte_vector body;
        body.assign(request.begin() + static_cast<ptrdiff_t>(header_end + 4),
                    request.begin() + static_cast<ptrdiff_t>(header_end + 4 + length));
        return body;
    }

    string stub_http_dns_response(const byte_vector& query, const string& flags, const bool chunked) {
        uint16_t parsed_flags = 0x8180;
        if (flags == "ad") {
            parsed_flags = 0x81A0;
        } else if (flags == "plain") {
            parsed_flags = 0x8180;
        }
        byte_vector response = stub_response_header(query, parsed_flags, 1);
        const byte_vector answer = stub_a_answer("192.0.2.44", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        const string body(reinterpret_cast<const char*>(response.data()), response.size());
        if (chunked) {
            return "HTTP/1.1 200 OK\r\nContent-Type: application/dns-message\r\nTransfer-Encoding: chunked\r\n\r\n" +
                   stub_hex_lower(body.size()) + "\r\n" + body + "\r\n0\r\n\r\n";
        }
        return "HTTP/1.1 200 OK\r\nContent-Type: application/dns-message\r\nContent-Length: " + to_string(body.size()) +
               "\r\nConnection: close\r\n\r\n" + body;
    }

    byte_vector h2_raw_frame(const uint8_t type, const uint8_t flags, const uint32_t stream_id,
                             const byte_vector& payload) {
        byte_vector out;
        byte_writer writer(out);
        writer.write_u8(static_cast<uint8_t>((payload.size() >> 16) & 0xFF))
                .write_u8(static_cast<uint8_t>((payload.size() >> 8) & 0xFF))
                .write_u8(static_cast<uint8_t>(payload.size() & 0xFF))
                .write_u8(type)
                .write_u8(flags)
                .write_u8(static_cast<uint8_t>((stream_id >> 24) & 0x7F))
                .write_u8(static_cast<uint8_t>((stream_id >> 16) & 0xFF))
                .write_u8(static_cast<uint8_t>((stream_id >> 8) & 0xFF))
                .write_u8(static_cast<uint8_t>(stream_id & 0xFF))
                .write_bytes(payload);
        return out;
    }

    byte_vector h2_frame(const http::http2_frame_type type, const http::http2_flag flags, const uint32_t stream_id,
                         const byte_vector& payload = byte_vector()) {
        return h2_raw_frame(static_cast<uint8_t>(type), static_cast<uint8_t>(flags), stream_id, payload);
    }

    void h2_append(byte_vector& target, const byte_vector& source) {
        target.insert(target.end(), source.begin(), source.end());
    }

    void h2_send(ssl_socket& socket, const byte_vector& frames) {
        if (!frames.empty()) {
            socket.send_all(memory_view<const char>(reinterpret_cast<const char*>(frames.data()), frames.size()));
        }
    }

    byte_vector h2_headers_bytes(const byte_vector& header_block, const uint32_t stream_id, const bool end_stream,
                                 const bool end_headers) {
        http::http2_headers_frame frame;
        frame.stream_id = stream_id;
        frame.header_block = header_block;
        frame.end_stream = end_stream;
        frame.end_headers = end_headers;
        return http::http2_framer::encode_headers_frame(frame);
    }

    byte_vector h2_headers_frame(http::hpack_encoder& encoder, const uint32_t stream_id,
                                 const vector<http::hpack_header_field>& fields, const bool end_stream,
                                 const bool end_headers = true) {
        return h2_headers_bytes(encoder.encode(fields), stream_id, end_stream, end_headers);
    }

    byte_vector h2_continuation_bytes(const byte_vector& header_block, const uint32_t stream_id,
                                      const bool end_headers) {
        http::http2_continuation_frame frame;
        frame.stream_id = stream_id;
        frame.header_block = header_block;
        frame.end_headers = end_headers;
        return http::http2_framer::encode_continuation_frame(frame);
    }

    byte_vector h2_data_bytes(const uint32_t stream_id, const byte_vector& data, const bool end_stream) {
        http::http2_data_frame frame;
        frame.stream_id = stream_id;
        frame.data = data;
        frame.end_stream = end_stream;
        return http::http2_framer::encode_data_frame(frame);
    }

    byte_vector h2_answer_body(const byte_vector& query, const string& address = "192.0.2.77",
                               const uint16_t flags = 0x8180) {
        byte_vector response = stub_response_header(query, flags, 1);
        const byte_vector answer = stub_a_answer(address, 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    }

    byte_vector h2_doh_response(http::hpack_encoder& encoder, const uint32_t stream_id, const byte_vector& body,
                                const uint16_t status = 200, const bool include_content_length = true) {
        vector<http::hpack_header_field> fields;
        fields.push_back({":status", to_string(status)});
        fields.push_back({"content-type", "application/dns-message"});
        if (include_content_length) {
            fields.push_back({"content-length", to_string(body.size())});
        }
        byte_vector frames = h2_headers_frame(encoder, stream_id, fields, false);
        h2_append(frames, h2_data_bytes(stream_id, body, true));
        return frames;
    }

    struct dns_tls_server {
        ssl_context context{ssl_method::tls_server};
        tcp_acceptor acceptor;
        thread worker;
        atomic<bool> stop{false};
        atomic<int> accepts{0};
        atomic<int> requests{0};
        atomic<int> h2_settings_acks{0};
        atomic<int> h2_ping_acks{0};
        atomic<uint64_t> h2_ping_ack_payload{0};
        atomic<int> h2_rst_streams{0};
        atomic<int> h2_window_updates{0};
        atomic<bool> close_after_response{false};
        bool close_without_tls_shutdown{false};
        bool keep_http_open_after_response{false};
        bool tls_http{false};
        bool tls_http2{false};
        function<string(const string&)> on_http;
        function<byte_vector(const byte_vector&)> on_dns;
        function<void(ssl_socket&, const byte_vector&, uint32_t, http::hpack_encoder&)> on_h2;

        ~dns_tls_server() { finish(); }

        bool start(const bool http_mode, const bool h2_mode = false) {
            tls_http = http_mode;
            tls_http2 = h2_mode;
            if (!context.load_certificate(neforce::test::resource_path("test-server.crt"),
                                          neforce::test::resource_path("test-server.key"))) {
                return false;
            }
            if (tls_http2) {
                context.set_alpn_protos({"h2", "http/1.1"});
            }
            const auto bind = ip_address::parse("127.0.0.1", ports{0});
            if (!bind) {
                return false;
            }
            acceptor.open(*bind, 4);
            const auto endpoint = acceptor.local_endpoint();
            if (!endpoint) {
                return false;
            }
            port = endpoint->port().value();
            acceptor.set_nonblocking(true);
            worker = thread([this]() { serve(); });
            return true;
        }

        uint16_t port{0};

        void serve() {
            while (!stop.load()) {
                try {
                    auto client = acceptor.accept_nonblock();
                    if (!client) {
                        this_thread::sleep_for(milliseconds(2));
                        continue;
                    }
                    accepts.fetch_add(1);
                    ssl_socket socket(move(*client));
                    try {
                        socket.init_server_ssl(context,
                                               running_on_valgrind() ? milliseconds(15000) : milliseconds(2000));
                        if (tls_http) {
                            if (tls_http2) {
                                serve_h2(socket);
                            } else {
                                serve_http(socket);
                            }
                        } else {
                            serve_dot(socket);
                        }
                    } catch (...) {
                    }
                    socket.close();
                } catch (...) {
                    this_thread::sleep_for(milliseconds(2));
                }
            }
        }

        void serve_h2(ssl_socket& socket) {
            http::hpack_encoder encoder;
            http::hpack_decoder decoder;
            byte_vector buffer;
            byte_vector body;
            bool preface_seen = false;
            close_after_response.store(false);
            try {
                socket.set_receive_timeout(running_on_valgrind() ? milliseconds(15000) : milliseconds(3000));
                socket.set_send_timeout(running_on_valgrind() ? milliseconds(10000) : milliseconds(2000));
                while (!stop.load()) {
                    char chunk[4096];
                    const ssize_t received = socket.receive(memory_view<char>(chunk, sizeof(chunk)));
                    if (received <= 0) {
                        break;
                    }
                    buffer.insert(buffer.end(), reinterpret_cast<const byte_t*>(chunk),
                                  reinterpret_cast<const byte_t*>(chunk) + received);
                    if (!preface_seen) {
                        const size_t preface_size = http::http2_client_preface.size();
                        if (buffer.size() < preface_size) {
                            continue;
                        }
                        bool matches = true;
                        for (size_t i = 0; i < preface_size; ++i) {
                            if (buffer[i] != static_cast<byte_t>(http::http2_client_preface[i])) {
                                matches = false;
                                break;
                            }
                        }
                        if (!matches) {
                            break;
                        }
                        buffer.erase(buffer.begin(), buffer.begin() + static_cast<ptrdiff_t>(preface_size));
                        preface_seen = true;
                        const auto settings = http::http2_framer::encode_settings_frame(http::http2_settings_frame{});
                        socket.send_all(memory_view<const char>(reinterpret_cast<const char*>(settings.data()),
                                                                settings.size()));
                    }
                    while (buffer.size() >= 9) {
                        const size_t length = (static_cast<size_t>(buffer[0]) << 16) |
                                              (static_cast<size_t>(buffer[1]) << 8) | static_cast<size_t>(buffer[2]);
                        if (buffer.size() < 9 + length) {
                            break;
                        }
                        const auto type = static_cast<http::http2_frame_type>(buffer[3]);
                        const uint8_t flags = buffer[4];
                        const uint32_t stream_id = (static_cast<uint32_t>(buffer[5] & 0x7F) << 24) |
                                                   (static_cast<uint32_t>(buffer[6]) << 16) |
                                                   (static_cast<uint32_t>(buffer[7]) << 8) |
                                                   static_cast<uint32_t>(buffer[8]);
                        byte_vector payload(buffer.begin() + 9, buffer.begin() + 9 + static_cast<ptrdiff_t>(length));
                        buffer.erase(buffer.begin(), buffer.begin() + 9 + static_cast<ptrdiff_t>(length));
                        if (type == http::http2_frame_type::settings) {
                            if ((flags & static_cast<uint8_t>(http::http2_flag::ack)) == 0) {
                                http::http2_settings_frame ack;
                                ack.ack = true;
                                const auto encoded = http::http2_framer::encode_settings_frame(ack);
                                socket.send_all(memory_view<const char>(reinterpret_cast<const char*>(encoded.data()),
                                                                        encoded.size()));
                            } else {
                                h2_settings_acks.fetch_add(1);
                            }
                        } else if (type == http::http2_frame_type::ping) {
                            if ((flags & static_cast<uint8_t>(http::http2_flag::ack)) != 0) {
                                uint64_t ack_payload = 0;
                                for (size_t i = 0; i < payload.size() && i < 8; ++i) {
                                    ack_payload = (ack_payload << 8) | payload[i];
                                }
                                h2_ping_ack_payload.store(ack_payload);
                                h2_ping_acks.fetch_add(1);
                            } else {
                                http::http2_ping_frame pong;
                                pong.ack = true;
                                pong.opaque_data = 0;
                                for (size_t i = 0; i < payload.size() && i < 8; ++i) {
                                    pong.opaque_data = (pong.opaque_data << 8) | payload[i];
                                }
                                const auto encoded = http::http2_framer::encode_ping_frame(pong);
                                socket.send_all(memory_view<const char>(reinterpret_cast<const char*>(encoded.data()),
                                                                        encoded.size()));
                            }
                        } else if (type == http::http2_frame_type::rst_stream) {
                            h2_rst_streams.fetch_add(1);
                        } else if (type == http::http2_frame_type::window_update) {
                            h2_window_updates.fetch_add(1);
                        } else if (type == http::http2_frame_type::headers) {
                            http::http2_headers_payload parsed;
                            auto error = http::http2_error::no_error;
                            if (http::http2_framer::parse_headers_payload(static_cast<http::http2_flag>(flags),
                                                                          payload.data(), payload.size(), parsed,
                                                                          error)) {
                                vector<http::hpack_header_field> fields;
                                auto decode_error = http::hpack_error::none;
                                decoder.decode(parsed.header_block.data(), parsed.header_block.size(), fields,
                                               decode_error);
                            }
                        } else if (type == http::http2_frame_type::data) {
                            body.insert(body.end(), payload.begin(), payload.end());
                            if ((flags & static_cast<uint8_t>(http::http2_flag::end_stream)) != 0) {
                                byte_vector query = move(body);
                                body.clear();
                                requests.fetch_add(1);
                                if (on_h2) {
                                    on_h2(socket, query, stream_id, encoder);
                                }
                                if (close_after_response.exchange(false)) {
                                    return;
                                }
                            }
                        }
                    }
                }
            } catch (...) {
            }
            socket.close();
        }

        void serve_http(ssl_socket& socket) {
            try {
                socket.set_receive_timeout(running_on_valgrind() ? milliseconds(10000) : milliseconds(2000));
                string request;
                char buffer[4096];
                bool ready = false;
                while (!stop.load() && !ready) {
                    const ssize_t count = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
                    if (count <= 0) {
                        break;
                    }
                    request.append(buffer, static_cast<size_t>(count));
                    const size_t header_end = request.find("\r\n\r\n");
                    if (header_end == string::npos) {
                        continue;
                    }
                    const string head = request.head(header_end + 4);
                    const size_t cl = head.lowercase().find("content-length:");
                    size_t length = 0;
                    if (cl != string::npos) {
                        const size_t value_start = cl + 15;
                        const size_t value_end = head.find("\r\n", value_start);
                        if (value_end != string::npos) {
                            length = static_cast<size_t>(
                                    to_uint64(head.view(value_start, value_end - value_start).trim()));
                        }
                    }
                    if (request.size() >= header_end + 4 + length) {
                        ready = true;
                    }
                }
                if (!ready) {
                    return;
                }
                requests.fetch_add(1);
                if (!on_http) {
                    return;
                }
                const string response = on_http(request);
                if (!response.empty()) {
                    socket.send_all(memory_view<const char>(response.data(), response.size()));
                }
                if (keep_http_open_after_response) {
                    while (!stop.load()) {
                        this_thread::sleep_for(milliseconds(2));
                    }
                    return;
                }
                if (!close_without_tls_shutdown) {
                    socket.get_ssl_stream().shutdown();
                }
            } catch (...) {
            }
        }

        void serve_dot(ssl_socket& socket) {
            try {
                while (!stop.load()) {
                    byte_t prefix[2] = {0, 0};
                    size_t received = 0;
                    while (received < 2) {
                        const ssize_t count = socket.receive(
                                memory_view<char>(reinterpret_cast<char*>(prefix + received), 2 - received));
                        if (count <= 0) {
                            return;
                        }
                        received += static_cast<size_t>(count);
                    }
                    const size_t length = (static_cast<size_t>(prefix[0]) << 8) | static_cast<size_t>(prefix[1]);
                    if (length == 0) {
                        return;
                    }
                    byte_vector query(length);
                    received = 0;
                    while (received < length) {
                        const ssize_t count = socket.receive(
                                memory_view<char>(reinterpret_cast<char*>(query.data() + received), length - received));
                        if (count <= 0) {
                            return;
                        }
                        received += static_cast<size_t>(count);
                    }
                    requests.fetch_add(1);
                    if (!on_dns) {
                        return;
                    }
                    const byte_vector response = on_dns(query);
                    if (response.empty()) {
                        return;
                    }
                    byte_vector framed;
                    byte_writer writer(framed);
                    writer.write_be16(static_cast<uint16_t>(response.size())).write_bytes(response);
                    socket.send_all(
                            memory_view<const char>(reinterpret_cast<const char*>(framed.data()), framed.size()));
                }
            } catch (...) {
            }
        }

        void finish() {
            stop.store(true);
            if (worker.joinable()) {
                worker.join();
            }
            acceptor.close();
        }
    };

    dns_resolver::config doh_config(const uint16_t port, const string& host = "127.0.0.1") {
        auto cfg = stub_config(1, milliseconds(700));
        cfg.server = "192.0.2.1";
        cfg.port = ports{1};
        cfg.use_hosts = false;
        cfg.doh_url = "https://" + host + ":" + to_string(port) + "/dns-query";
        cfg.doh_http2 = false;
        cfg.doh_verify = false;
        return cfg;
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
    byte_writer writer(resp);
    writer.write_be16(1).write_be16(1).write_be32(300).write_be16(4);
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
    byte_writer writer(resp);
    writer.write_be16(1).write_be16(1).write_be32(300).write_be16(3);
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
    byte_writer writer(resp);
    writer.write_be16(28).write_be16(1).write_be32(300).write_be16(4);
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
    byte_writer writer(resp);
    writer.write_be16(15).write_be16(1).write_be32(300).write_be16(1);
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
    byte_writer writer(resp);
    writer.write_be16(33).write_be16(1).write_be32(300).write_be16(5);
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
    byte_writer writer(resp);
    writer.write_be16(6).write_be16(1).write_be32(300).write_be16(5);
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
    byte_writer writer(resp);
    writer.write_be16(16).write_be16(1).write_be32(300).write_be16(5);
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
    byte_writer writer(resp);
    writer.write_be16(1).write_be16(1).write_be32(300).write_be16(100);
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
    byte_writer writer(resp);
    writer.write_be16(5).write_be16(1).write_be32(300).write_be16(2);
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
    byte_writer writer(resp);
    writer.write_be16(1).write_be16(1).write_be32(300).write_be16(4);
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
    byte_writer writer(resp);
    writer.write_be16(41).write_be16(1232).write_be32(0).write_be16(0);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, OPTRecordWrongType) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    resp.push_back(0x00);
    byte_writer writer(resp);
    writer.write_be16(1).write_be16(1232).write_be32(0).write_be16(0);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, IncompleteResourceRecord) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 1, 0, 0);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    auto enc = encode_name("example.com");
    resp.insert(resp.end(), enc.begin(), enc.end());
    byte_writer writer(resp);
    writer.write_be16(1);

    EXPECT_THROW({ dns_resolver::parse_response(resp, 1234); }, dns_exception);
}

TEST(ParseEdgeCases, IncompleteOPTRecord) {
    byte_vector resp;
    auto hdr = make_header(1234, 0x8180, 1, 0, 0, 1);
    resp.insert(resp.end(), hdr.begin(), hdr.end());
    append_question(resp, "example.com", 1);

    resp.push_back(0x00);
    byte_writer writer(resp);
    writer.write_be16(41);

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

TEST(DnsResolverCache, EffectiveTTLIgnoresNonSoaAuthorities) {
    dns_query_result result;
    result.response_code = dns_response::name_error;
    result.authorities.emplace_back("example.com", dns_record::A, dns_class::internet, 30, "192.0.2.1");
    result.authorities.emplace_back("example.com", dns_record::SOA, dns_class::internet, 3600,
                                    "ns.example.com hostmaster.example.com 1 2 3 4 5");
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(300)), seconds(5));
}

TEST(DnsResolverCache, EffectiveTTLSoaWithoutMinimumUsesTtl) {
    dns_query_result result;
    result.response_code = dns_response::non_error;
    result.authorities.emplace_back("example.com", dns_record::SOA, dns_class::internet, 120, "malformed");
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(300)), seconds(120));
}

TEST(DnsResolverCache, EffectiveTTLSoaInvalidMinimumUsesTtl) {
    dns_query_result result;
    result.response_code = dns_response::non_error;
    result.authorities.emplace_back("example.com", dns_record::SOA, dns_class::internet, 120,
                                    "ns.example.com hostmaster.example.com 1 2 3 4 notanumber");
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(300)), seconds(120));
}

TEST(DnsResolverCache, EffectiveTTLNegativeCapBoundaries) {
    dns_query_result result;
    result.response_code = dns_response::name_error;
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(10)), seconds(10));
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(-5)), seconds(0));
}

TEST(DnsResolverCache, EffectiveTTLNxdomainUsesSoaMinimum) {
    dns_query_result result;
    result.response_code = dns_response::name_error;
    result.authorities.emplace_back("example.com", dns_record::SOA, dns_class::internet, 3600,
                                    "ns.example.com hostmaster.example.com 1 2 3 4 7");
    EXPECT_EQ(dns_resolver::effective_cache_ttl(result, seconds(300)), seconds(7));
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
    const path file_path = path::current_path() / unique_test_name("dns_hosts_test.txt").view();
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

TEST(DnsHosts, NormalizesUppercaseNames) {
    const path file_path = path::current_path() / unique_test_name("dns_hosts_case.txt").view();
    static_cast<void>(filesystem::remove(file_path));
    ASSERT_TRUE(filesystem::create_and_write(file_path, "127.0.0.1 AZ.Example\n"));
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("10.9.9.9", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor context;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.use_hosts = true;
    cfg.hosts_file = file_path;
    dns_resolver resolver(cfg, context);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("AZ.EXAMPLE", dns_record::A);
    ASSERT_FALSE(result.answers.empty());
    EXPECT_EQ(result.answers[0].data, "127.0.0.1");
    static_cast<void>(filesystem::remove(file_path));
}

TEST(DnsConfig, UsesStandardDotPortByDefault) {
    dns_resolver::config cfg;
    EXPECT_EQ(cfg.port.value(), 53);
    EXPECT_EQ(cfg.dot_port.value(), 853);
    EXPECT_EQ(static_cast<uint16_t>(ports::dot), 853);
}

TEST(DnsConfig, ParsesServerEndpointFormats) {
    struct endpoint_case {
        string server;
        string address;
        uint16_t port;
    };
    const vector<endpoint_case> cases{
            {"127.0.0.1:5353", "127.0.0.1", 5353},
            {"127.0.0.1:80", "127.0.0.1", 80},
            {"127.0.0.1:65535", "127.0.0.1", 65535},
            {"127.0.0.1:65536", "127.0.0.1:65536", 53},
            {"127.0.0.1:0", "127.0.0.1:0", 53},
            {"127.0.0.1:", "127.0.0.1:", 53},
            {"127.0.0.1:8a", "127.0.0.1:8a", 53},
            {"127.0.0.1:999999999999999999999999", "127.0.0.1:999999999999999999999999", 53},
            {"[::1]:5353", "::1", 5353},
            {"[::1]", "::1", 53},
            {"[::1]:bad", "[::1]:bad", 53},
            {"[::1]x", "[::1]x", 53},
            {"::1", "::1", 53},
    };
    for (const auto& item: cases) {
        dns_resolver::config cfg;
        cfg.server = item.server;
        reactor ctx;
        dns_resolver resolver(cfg, ctx);
        const auto health = resolver.server_health();
        ASSERT_EQ(health.size(), 1u) << item.server.view().data();
        EXPECT_EQ(health[0].address, item.address) << item.server.view().data();
        EXPECT_EQ(health[0].port.value(), item.port) << item.server.view().data();
    }
}

TEST(DnsConfig, ParsesMultipleServerEndpoints) {
    dns_resolver::config cfg;
    cfg.server = "192.0.2.1";
    cfg.servers = {"[2001:db8::1]:853", "192.0.2.2:5353", "192.0.2.3:bad"};
    reactor ctx;
    dns_resolver resolver(cfg, ctx);
    const auto health = resolver.server_health();
    ASSERT_EQ(health.size(), 4U);
    EXPECT_EQ(health[0].address, "192.0.2.1");
    EXPECT_EQ(health[1].address, "2001:db8::1");
    EXPECT_EQ(health[1].port.value(), 853);
    EXPECT_EQ(health[2].address, "192.0.2.2");
    EXPECT_EQ(health[2].port.value(), 5353);
    EXPECT_EQ(health[3].address, "192.0.2.3:bad");
    EXPECT_EQ(health[3].port.value(), 53);
}

TEST(DnsResolverFeatures, ServiceNamesAndPorts) {
    const path hosts_path = path::current_path() / unique_test_name("dns_resolver_services.txt").view();
    static_cast<void>(filesystem::remove(hosts_path));
    ASSERT_TRUE(filesystem::create_and_write(hosts_path, "127.0.0.1 svc.example\n::1 svc.example\n"));
    dns_resolver::config cfg;
    cfg.server = "192.0.2.1";
    cfg.hosts_file = hosts_path;
    cfg.use_hosts = true;
    reactor ctx;
    dns_resolver resolver(cfg, ctx);
    const auto check_port = [&resolver](const string& service, const uint16_t port) {
        const auto endpoints = resolver.resolve_endpoints("svc.example", service.view(), false);
        ASSERT_FALSE(endpoints.empty()) << service.view().data();
        EXPECT_EQ(endpoints[0].port.value(), port) << service.view().data();
    };
    check_port("http", 80);
    check_port("HTTP", 80);
    check_port("https", 443);
    check_port("domain", 53);
    check_port("dns", 53);
    check_port("ssh", 22);
    check_port("smtp", 25);
    check_port("ftp", 21);
    check_port("8080", 8080);
    check_port("65535", 65535);
    const string empty_service;
    check_port(empty_service, 0);
    EXPECT_THROW(static_cast<void>(resolver.resolve_endpoints("svc.example", "65536", false)), dns_exception);
    EXPECT_THROW(static_cast<void>(resolver.resolve_endpoints("svc.example", "8a", false)), dns_exception);
    EXPECT_THROW(static_cast<void>(resolver.resolve_endpoints("svc.example", "unknown", false)), dns_exception);
    EXPECT_THROW(static_cast<void>(resolver.resolve_endpoints("svc.example", "999999999999999999999999999999", false)),
                 dns_exception);
    static_cast<void>(filesystem::remove(hosts_path));
}

class DnsRecursiveTest : public ::testing::Test {
protected:
    void SetUp() override {
#ifdef NEFORCE_PLATFORM_MACOS
        GTEST_SKIP() << "recursive resolver tests require Linux 127.0.0.0/8 loopback aliases";
#endif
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
        if ((endian::read_be16(query.data() + 2) & 0x0100) != 0) {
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

TEST_F(DnsRecursiveTest, QnameMinimizationKeepsNameEqualToZone) {
    serve("127.0.0.1", [](const byte_vector& query) {
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.2");
    });
    serve("127.0.0.2", [](const byte_vector& query) {
        if (question_name(query) == "example.test" && question_type(query) == 1) {
            return make_answer(query, "example.test", "10.9.9.9");
        }
        if (question_name(query).empty() && question_type(query) == 2) {
            return make_answer(query, ".", "10.0.0.1");
        }
        return make_nxdomain(query);
    });

    reactor ioc;
    auto cfg = config();
    cfg.qname_minimization = true;
    dns_resolver resolver(cfg, ioc);
    const auto result = resolver.query("example.test", dns_record::A);

    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_EQ(result.answers[0].data, "10.9.9.9");
}

TEST_F(DnsRecursiveTest, AsyncIterativeResolution) {
    serve("127.0.0.1", [](const byte_vector& query) { return make_referral(query, "test", "ns.test", "127.0.0.2"); });
    serve("127.0.0.2", [](const byte_vector& query) {
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [](const byte_vector& query) { return make_answer(query, "async.example.test", "10.8.8.8"); });

    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto outcome = ::test::run(
            ioc, resolver.async_query("async.example.test", dns_record::A, dns_class::internet), seconds(5));
    ASSERT_TRUE(outcome);
    ASSERT_FALSE(outcome->answers.empty());
    EXPECT_EQ(outcome->answers[0].data, "10.8.8.8");
}

TEST_F(DnsRecursiveTest, MaxDepthRejectsNameserverLookup) {
    serve("127.0.0.1", [](const byte_vector& query) { return make_referral(query, "test", "ns.test", ""); });
    reactor ioc;
    auto cfg = config();
    cfg.max_iterative_depth = 0;
    dns_resolver resolver(cfg, ioc);
    EXPECT_THROW(static_cast<void>(resolver.query("www.example.test", dns_record::A)), dns_exception);
}

TEST_F(DnsRecursiveTest, RejectsWhenRootDoesNotRespond) {
    reactor ioc;
    auto cfg = config();
    cfg.timeout = milliseconds(100);
    dns_resolver resolver(cfg, ioc);
    resolver.set_max_udp_retries(0);
    EXPECT_THROW(static_cast<void>(resolver.query("www.example.test", dns_record::A)), dns_exception);
}

TEST_F(DnsRecursiveTest, ResolvesNameserverAtMaxDepth) {
    serve("127.0.0.1", [](const byte_vector& query) {
        if (question_name(query) == "ns.test" && question_type(query) == 1) {
            return make_answer(query, "ns.test", "127.0.0.2");
        }
        return make_referral(query, "test", "ns.test", "");
    });
    serve("127.0.0.2", [](const byte_vector& query) { return make_answer(query, "www.example.test", "10.5.5.5"); });
    reactor ioc;
    auto cfg = config();
    cfg.max_iterative_depth = 1;
    dns_resolver resolver(cfg, ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_EQ(result.answers[0].data, "10.5.5.5");
}

TEST_F(DnsRecursiveTest, FollowsEightCnameHops) {
    serve("127.0.0.1", [](const byte_vector& query) {
        const string name = question_name(query);
        if (name == "c0.example") {
            return make_cname(query, "c0.example", "c1.example");
        }
        if (name == "c1.example") {
            return make_cname(query, "c1.example", "c2.example");
        }
        if (name == "c2.example") {
            return make_cname(query, "c2.example", "c3.example");
        }
        if (name == "c3.example") {
            return make_cname(query, "c3.example", "c4.example");
        }
        if (name == "c4.example") {
            return make_cname(query, "c4.example", "c5.example");
        }
        if (name == "c5.example") {
            return make_cname(query, "c5.example", "c6.example");
        }
        if (name == "c6.example") {
            return make_cname(query, "c6.example", "c7.example");
        }
        if (name == "c7.example") {
            return make_cname(query, "c7.example", "c8.example");
        }
        return make_answer(query, "c8.example", "10.6.6.6");
    });
    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("c0.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    EXPECT_FALSE(result.answers.empty());
    EXPECT_EQ(result.answers.back().data, "10.6.6.6");
}

TEST_F(DnsRecursiveTest, QnameMinimizationFallsBackAfterNxdomain) {
    serve("127.0.0.1", [](const byte_vector& query) {
        if (question_name(query) == "test" && question_type(query) == 2) {
            return make_nxdomain(query);
        }
        return make_answer(query, "www.example.test", "10.1.1.1");
    });
    reactor ioc;
    auto cfg = config();
    cfg.qname_minimization = true;
    dns_resolver resolver(cfg, ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "10.1.1.1");
}

TEST_F(DnsRecursiveTest, QnameMinimizationFallsBackAfterEmptyAnswer) {
    serve("127.0.0.1", [](const byte_vector& query) {
        if (question_name(query) == "test" && question_type(query) == 2) {
            return make_header_2(query, 0x8000, 0, 0, 0);
        }
        return make_answer(query, "www.example.test", "10.1.1.2");
    });
    reactor ioc;
    auto cfg = config();
    cfg.qname_minimization = true;
    dns_resolver resolver(cfg, ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "10.1.1.2");
}

TEST_F(DnsRecursiveTest, QnameMinimizationUsesAuthoritativeNsAnswer) {
    serve("127.0.0.1", [](const byte_vector& query) {
        byte_vector message = make_header_2(query, 0x8400, 1, 0, 1);
        add_record(message, "test", 2, 60, encode_name("ns.test"));
        add_record(message, "ns.test", 1, 60, ipv4_rdata("127.0.0.2"));
        return message;
    });
    serve("127.0.0.2", [](const byte_vector& query) { return make_answer(query, "example.test", "10.2.2.2"); });
    reactor ioc;
    auto cfg = config();
    cfg.qname_minimization = true;
    dns_resolver resolver(cfg, ioc);
    const auto result = resolver.query("example.test", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_EQ(result.answers[0].data, "10.2.2.2");
}

TEST_F(DnsRecursiveTest, IgnoresUnrelatedReferral) {
    serve("127.0.0.1",
          [](const byte_vector& query) { return make_referral(query, "other.test", "ns.other.test", ""); });
    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);
    EXPECT_TRUE(result.is_success());
    EXPECT_TRUE(result.answers.empty());
}

TEST_F(DnsRecursiveTest, IgnoresReferralWithNonParentZone) {
    serve("127.0.0.1", [](const byte_vector& query) { return make_referral(query, "test", "ns.test", "127.0.0.2"); });
    serve("127.0.0.2", [](const byte_vector& query) {
        byte_vector message = make_header_2(query, 0x8000, 0, 2, 1);
        add_record(message, "test", 2, 60, encode_name("ns.test"));
        add_record(message, "other.test", 2, 60, encode_name("ns.other.test"));
        add_record(message, "ns.test", 1, 60, ipv4_rdata("127.0.0.3"));
        return message;
    });
    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);
    EXPECT_TRUE(result.is_success());
    EXPECT_TRUE(result.answers.empty());
}

TEST_F(DnsRecursiveTest, UsesAnswerSectionAddressesAndDeduplicatesGlue) {
    serve("127.0.0.1", [](const byte_vector& query) {
        byte_vector message = make_header_2(query, 0x8000, 3, 2, 1);
        add_record(message, "ns.test", 1, 60, ipv4_rdata("127.0.0.2"));
        add_record(message, "ns1.test", 1, 60, ipv4_rdata("127.0.0.2"));
        add_record(message, "ns2.test", 1, 60, ipv4_rdata("127.0.0.2"));
        add_record(message, "test", 2, 60, encode_name("ns1.test"));
        add_record(message, "test", 2, 60, encode_name("ns2.test"));
        add_record(message, "other.test", 1, 60, ipv4_rdata("127.0.0.9"));
        return message;
    });
    serve("127.0.0.2", [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8400, 1);
        const byte_vector answer = stub_aaaa_answer("2001:db8::33");
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    });
    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("www.example.test", dns_record::AAAA);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_EQ(result.answers[0].data, "2001:db8::33");
}

TEST_F(DnsRecursiveTest, FollowsReferralAddressInAnswerSection) {
    serve("127.0.0.1", [](const byte_vector& query) {
        byte_vector message = make_header_2(query, 0x8000, 1, 1, 2);
        add_record(message, "ns.test", 1, 60, ipv4_rdata("127.0.0.2"));
        add_record(message, "test", 2, 60, encode_name("ns.test"));
        add_record(message, "other.test", 1, 60, ipv4_rdata("127.0.0.9"));
        add_record(message, "ns.test", 5, 60, encode_name("alias.test"));
        return message;
    });
    serve("127.0.0.2", [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8400, 1);
        const byte_vector answer = stub_aaaa_answer("2001:db8::44");
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    });
    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("www.example.test", dns_record::AAAA);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_EQ(result.answers[0].data, "2001:db8::44");
}

TEST_F(DnsRecursiveTest, NormalizesUppercaseGlueOwner) {
    serve("127.0.0.1", [](const byte_vector& query) {
        byte_vector message = make_header_2(query, 0x8000, 0, 1, 1);
        add_record(message, "test", 2, 60, encode_name("ns.az"));
        add_record(message, "NS.AZ", 1, 60, ipv4_rdata("127.0.0.2"));
        return message;
    });
    serve("127.0.0.2", [](const byte_vector& query) { return make_answer(query, "www.example.test", "10.7.7.7"); });
    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_EQ(result.answers[0].data, "10.7.7.7");
}

TEST(DnsStubResolver, IterativeTcpFallbackOnTruncatedUdp) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) { return make_header_2(query, 0x8380, 0, 0, 0); };
    server.on_tcp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.90", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(500));
    cfg.iterative = true;
    cfg.root_servers = {"127.0.0.1"};
    cfg.use_hosts = false;
    dns_resolver resolver(cfg, ctx);
    const auto result = resolver.query("iterative-tcp.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.90");
    EXPECT_GE(server.udp_requests.load(), 1);
    EXPECT_GE(server.tcp_requests.load(), 1);
}

TEST(DnsStubResolver, IterativeTcpRejectsShortResponse) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) { return make_header_2(query, 0x8380, 0, 0, 0); };
    server.on_tcp = [](const byte_vector&) { return byte_vector(5, 0x00); };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(500));
    cfg.iterative = true;
    cfg.root_servers = {"127.0.0.1"};
    cfg.use_hosts = false;
    dns_resolver resolver(cfg, ctx);
    EXPECT_THROW(static_cast<void>(resolver.query("iterative-short.example", dns_record::A)), dns_exception);
    EXPECT_GE(server.tcp_requests.load(), 1);
}

TEST(DnsStubResolver, IterativeTcpConnectFailure) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) { return make_header_2(query, 0x8380, 0, 0, 0); };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(500));
    cfg.iterative = true;
    cfg.root_servers = {"127.0.0.1"};
    cfg.use_hosts = false;
    dns_resolver resolver(cfg, ctx);
    EXPECT_THROW(static_cast<void>(resolver.query("iterative-refused.example", dns_record::A)), dns_exception);
    EXPECT_GE(server.udp_requests.load(), 1);
}

TEST(DnsStubResolver, IterativeUdpRetriesSecondAttempt) {
    resolver_stub_server server;
    atomic<int> calls{0};
    server.on_udp = [&](const byte_vector& query) {
        if (calls.fetch_add(1) == 0) {
            return byte_vector();
        }
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.91", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(100));
    cfg.iterative = true;
    cfg.root_servers = {"127.0.0.1"};
    cfg.use_hosts = false;
    dns_resolver resolver(cfg, ctx);
    const auto result = resolver.query("iterative-retry.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.91");
    EXPECT_EQ(calls.load(), 2);
}

TEST(DnsStubResolver, IterativeUdpGivesUpAfterTwoAttempts) {
    resolver_stub_server server;
    atomic<int> calls{0};
    server.on_udp = [&](const byte_vector& query) {
        if (calls.fetch_add(1) + 1 < 3) {
            return byte_vector();
        }
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.92", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(100));
    cfg.iterative = true;
    cfg.root_servers = {"127.0.0.1"};
    cfg.use_hosts = false;
    dns_resolver resolver(cfg, ctx);
    EXPECT_THROW(static_cast<void>(resolver.query("iterative-giveup.example", dns_record::A)), dns_exception);
    EXPECT_EQ(calls.load(), 2);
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

TEST(DnsResolverFeatures, ZeroSystemTimeoutKeepsConfiguredTimeout) {
    dns_resolver resolver;
    resolver.set_timeout(milliseconds(777));
    dns_system_config system_config;
    system_config.timeout = milliseconds(0);
    resolver.set_system_config(system_config);
    EXPECT_EQ(resolver.timeout().count(), 777);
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

TEST(DnsResolverFeatures, OrderSrvWeightedRecordsDrawsBoth) {
    vector<dns_srv_record> records;
    records.emplace_back(10, 1, 443, "first.example");
    records.emplace_back(10, 1, 444, "second.example");
    bool saw_first = false;
    bool saw_second = false;
    for (int attempt = 0; attempt < 256 && !(saw_first && saw_second); ++attempt) {
        const auto ordered = dns_resolver::order_srv_records(records);
        ASSERT_EQ(ordered.size(), 2U);
        if (ordered[0].target == "first.example") {
            saw_first = true;
        }
        if (ordered[0].target == "second.example") {
            saw_second = true;
        }
    }
    EXPECT_TRUE(saw_first);
    EXPECT_TRUE(saw_second);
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

TEST(DnsResolverFeatures, ParsesDnssecTrustAnchors) {
    vector<string> anchors;
    anchors.push_back("12345 13 2 " + string(64, 'a'));
    anchors.push_back("65535 255 255 " + string(64, 'b'));
    anchors.push_back("12345 13 2");
    anchors.push_back("70000 13 2 " + string(64, 'a'));
    anchors.push_back("12345 256 2 " + string(64, 'a'));
    anchors.push_back("12345 13 256 " + string(64, 'a'));
    anchors.push_back("12a 13 2 " + string(64, 'a'));
    anchors.push_back("12345 13 2 zz");
    anchors.push_back("12345 13 2 abc");
    anchors.push_back("12345 13 2 ");
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) { return make_servfail(query); };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port);
    cfg.dnssec_trust_anchors = anchors;
    dns_resolver resolver(cfg, ctx);
    resolver.set_validate_dnssec(true);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("dnssec-anchor.example", dns_record::A);
    EXPECT_EQ(result.response_code, dns_response::server_failure);
    EXPECT_FALSE(result.authenticated_data);
}

TEST(DnsResponseValidation, HeaderAndQuestionChecksRejectInvalidResponses) {
    const byte_vector short_response(11, 0x00);
    EXPECT_THROW(dns_resolver::parse_response(short_response), dns_exception);

    byte_vector no_qr = make_header(7, 0x0180, 1, 0, 0, 0);
    append_question(no_qr, "example.com", 1);
    EXPECT_THROW(dns_resolver::parse_response(no_qr), dns_exception);

    byte_vector bad_opcode = make_header(7, 0x8980, 1, 0, 0, 0);
    append_question(bad_opcode, "example.com", 1);
    EXPECT_THROW(dns_resolver::parse_response(bad_opcode), dns_exception);

    byte_vector bad_z = make_header(7, 0x81C0, 1, 0, 0, 0);
    append_question(bad_z, "example.com", 1);
    EXPECT_THROW(dns_resolver::parse_response(bad_z), dns_exception);

    byte_vector no_question = make_header(7, 0x8180, 0, 0, 0, 0);
    EXPECT_THROW(dns_resolver::parse_response(no_question, 0, "example.com"), dns_exception);

    byte_vector wrong_id = make_header(8, 0x8180, 1, 0, 0, 0);
    append_question(wrong_id, "example.com", 1);
    EXPECT_THROW(dns_resolver::parse_response(wrong_id, 7), dns_exception);
    EXPECT_NO_THROW(dns_resolver::parse_response(wrong_id, 0));

    byte_vector case_mismatch = make_header(7, 0x8180, 1, 0, 0, 0);
    append_question(case_mismatch, "example.com", 1);
    EXPECT_THROW(dns_resolver::parse_response(case_mismatch, 0, "Example.com"), dns_exception);
    EXPECT_NO_THROW(dns_resolver::parse_response(case_mismatch, 0, "example.com."));

    byte_vector question_truncated = make_header(7, 0x8180, 1, 0, 0, 0);
    const byte_vector question_name_wire = encode_name("example.com");
    question_truncated.insert(question_truncated.end(), question_name_wire.begin(), question_name_wire.end());
    question_truncated.push_back(0x00);
    question_truncated.push_back(0x01);
    EXPECT_THROW(dns_resolver::parse_response(question_truncated), dns_exception);

    byte_vector two_questions = make_header(9, 0x8180, 2, 0, 0, 0);
    append_question(two_questions, "example.com", 1);
    two_questions.push_back(0xC0);
    two_questions.push_back(0x0C);
    append_u16(two_questions, 28);
    append_u16(two_questions, 1);
    const auto parsed = dns_resolver::parse_response(two_questions);
    EXPECT_EQ(parsed.response_code, dns_response::non_error);
}

TEST(DnsResponseValidation, FlagsAndAdditionalSectionRules) {
    byte_vector response = make_header(1, 0x85B5, 1, 0, 0, 0);
    append_question(response, "example.com", 1);
    const auto parsed = dns_resolver::parse_response(response);
    EXPECT_TRUE(parsed.authoritative);
    EXPECT_TRUE(parsed.recursive_available);
    EXPECT_TRUE(parsed.authenticated_data);
    EXPECT_TRUE(parsed.checking_disabled);
    EXPECT_FALSE(parsed.is_success());
    EXPECT_EQ(parsed.response_code, dns_response::refused);

    byte_vector answer_opt = make_header(1, 0x8180, 1, 1, 0, 0);
    append_question(answer_opt, "example.com", 1);
    const byte_vector opt = opt_rr(1232, 0, byte_vector());
    answer_opt.insert(answer_opt.end(), opt.begin(), opt.end());
    EXPECT_THROW(dns_resolver::parse_response(answer_opt), dns_exception);

    byte_vector authority_opt = make_header(1, 0x8180, 1, 0, 1, 0);
    append_question(authority_opt, "example.com", 1);
    authority_opt.insert(authority_opt.end(), opt.begin(), opt.end());
    EXPECT_THROW(dns_resolver::parse_response(authority_opt), dns_exception);

    byte_vector multiple_opt = make_header(1, 0x8180, 1, 0, 0, 2);
    append_question(multiple_opt, "example.com", 1);
    multiple_opt.insert(multiple_opt.end(), opt.begin(), opt.end());
    multiple_opt.insert(multiple_opt.end(), opt.begin(), opt.end());
    EXPECT_THROW(dns_resolver::parse_response(multiple_opt), dns_exception);

    byte_vector additional_a = make_header(1, 0x8180, 1, 0, 0, 1);
    append_question(additional_a, "example.com", 1);
    const byte_vector a_record = rr_wire("extra.example", 1, 120, byte_vector{1, 2, 3, 4});
    additional_a.insert(additional_a.end(), a_record.begin(), a_record.end());
    const auto with_additional = dns_resolver::parse_response(additional_a);
    ASSERT_EQ(with_additional.additional.size(), 1u);
    EXPECT_EQ(with_additional.additional[0].name, "extra.example");
    EXPECT_EQ(with_additional.additional[0].data, "1.2.3.4");

    byte_vector truncated_additional = make_header(1, 0x8180, 1, 0, 0, 1);
    append_question(truncated_additional, "example.com", 1);
    truncated_additional.push_back(0x00);
    EXPECT_THROW(dns_resolver::parse_response(truncated_additional), dns_exception);

    byte_vector truncated_question_response = make_header(1, 0x8180, 1, 0, 0, 0);
    append_question(truncated_question_response, "example.com", 1);
    truncated_question_response.resize(truncated_question_response.size() - 2);
    EXPECT_THROW(dns_resolver::parse_response(truncated_question_response), dns_exception);
}

TEST(DnsResponseValidation, EdnsOptionsAndExtendedRcodeAreParsed) {
    byte_vector options;
    byte_writer writer(options);
    writer.write_be16(8).write_be16(4).write_be16(1).write_be16(24);
    writer.write_be16(12).write_be16(2).write_be16(0);
    byte_vector response = make_header(3, 0x8180, 1, 0, 0, 1);
    append_question(response, "example.com", 1);
    const uint32_t ttl = (2U << edns::ext_rcode_shift) | (1U << edns::version_shift) | edns::do_bit;
    const byte_vector opt = opt_rr(1400, ttl, options);
    response.insert(response.end(), opt.begin(), opt.end());
    const auto parsed = dns_resolver::parse_response(response);
    EXPECT_EQ(parsed.extended_rcode, 2u);
    EXPECT_EQ(parsed.edns_version, 1u);
    EXPECT_TRUE(parsed.dnssec_ok);
    EXPECT_EQ(parsed.udp_payload_size, 1400u);
    ASSERT_EQ(parsed.edns_options.size(), 2u);
    EXPECT_EQ(parsed.edns_options[0].code, 8u);
    EXPECT_EQ(parsed.edns_options[0].data.size(), 4u);
    EXPECT_EQ(parsed.edns_options[1].code, 12u);
    EXPECT_EQ(parsed.edns_options[1].data.size(), 2u);

    byte_vector bad_version = make_header(3, 0x8180, 1, 0, 0, 1);
    append_question(bad_version, "example.com", 1);
    const byte_vector bad_version_opt = opt_rr(1400, (1U << edns::version_shift), byte_vector());
    bad_version.insert(bad_version.end(), bad_version_opt.begin(), bad_version_opt.end());
    const auto badvers = dns_resolver::parse_response(bad_version);
    EXPECT_EQ(badvers.extended_rcode, 1u);
    EXPECT_EQ(badvers.full_rcode(), 16u);
    EXPECT_FALSE(badvers.is_success());

    byte_vector truncated_header = make_header(3, 0x8180, 1, 0, 0, 1);
    append_question(truncated_header, "example.com", 1);
    const byte_vector malformed_options = opt_rr(1400, 0, byte_vector{0x00, 0x0C});
    truncated_header.insert(truncated_header.end(), malformed_options.begin(), malformed_options.end());
    EXPECT_THROW(dns_resolver::parse_response(truncated_header), dns_exception);

    byte_vector option_overrun = make_header(3, 0x8180, 1, 0, 0, 1);
    append_question(option_overrun, "example.com", 1);
    byte_vector overrun_data;
    byte_writer overrun_writer(overrun_data);
    overrun_writer.write_be16(12).write_be16(9).write_u8(0);
    const byte_vector overrun_opt = opt_rr(1400, 0, overrun_data);
    option_overrun.insert(option_overrun.end(), overrun_opt.begin(), overrun_opt.end());
    EXPECT_THROW(dns_resolver::parse_response(option_overrun), dns_exception);

    byte_vector rdata_overrun = make_header(3, 0x8180, 1, 0, 0, 1);
    append_question(rdata_overrun, "example.com", 1);
    byte_vector raw_opt{0x00};
    byte_writer raw_writer(raw_opt);
    raw_writer.write_be16(41).write_be16(1400).write_be32(0).write_be16(100);
    rdata_overrun.insert(rdata_overrun.end(), raw_opt.begin(), raw_opt.end());
    EXPECT_THROW(dns_resolver::parse_response(rdata_overrun), dns_exception);

    byte_vector opt_missing = make_header(3, 0x8180, 1, 0, 0, 1);
    append_question(opt_missing, "example.com", 1);
    opt_missing.push_back(0x00);
    EXPECT_THROW(dns_resolver::parse_response(opt_missing), dns_exception);
}

TEST(DnsRecordParsing, ParsesNameAndTextBasedRecords) {
    const auto a = dns_resolver::parse_response(resp_with_rdata(1, byte_vector{192, 0, 2, 5}));
    ASSERT_EQ(a.answers.size(), 1u);
    EXPECT_EQ(a.answers[0].data, "192.0.2.5");
    EXPECT_EQ(a.answers[0].type, dns_record::A);
    EXPECT_EQ(a.answers[0].ttl.count(), 60);

    byte_vector aaaa_rdata(16, 0);
    aaaa_rdata[0] = 0x20;
    aaaa_rdata[1] = 0x01;
    aaaa_rdata[15] = 1;
    const auto aaaa = dns_resolver::parse_response(resp_with_rdata(28, aaaa_rdata));
    ASSERT_EQ(aaaa.answers.size(), 1u);
    EXPECT_EQ(aaaa.answers[0].data, "2001::1");

    const byte_vector target = encode_name("Target.Example");
    const byte_vector canonical_target = encode_name("target.example");
    for (const uint16_t type: {uint16_t(2), uint16_t(5), uint16_t(12)}) {
        const auto result = dns_resolver::parse_response(resp_with_rdata(type, target));
        ASSERT_EQ(result.answers.size(), 1u);
        EXPECT_EQ(result.answers[0].data, "Target.Example");
        EXPECT_EQ(result.answers[0].rdata, canonical_target);
    }

    byte_vector mx_rdata;
    append_u16(mx_rdata, 10);
    const byte_vector mail = encode_name("Mail.Example");
    mx_rdata.insert(mx_rdata.end(), mail.begin(), mail.end());
    const auto mx = dns_resolver::parse_response(resp_with_rdata(15, mx_rdata));
    ASSERT_EQ(mx.answers.size(), 1u);
    EXPECT_EQ(mx.answers[0].data, "10 Mail.Example");
    byte_vector expected_mx;
    append_u16(expected_mx, 10);
    const byte_vector canonical_mail = encode_name("mail.example");
    expected_mx.insert(expected_mx.end(), canonical_mail.begin(), canonical_mail.end());
    EXPECT_EQ(mx.answers[0].rdata, expected_mx);

    byte_vector txt_rdata = char_string("hello");
    const byte_vector empty_chunk = char_string("");
    txt_rdata.insert(txt_rdata.end(), empty_chunk.begin(), empty_chunk.end());
    const byte_vector second_chunk = char_string(" world");
    txt_rdata.insert(txt_rdata.end(), second_chunk.begin(), second_chunk.end());
    const auto txt = dns_resolver::parse_response(resp_with_rdata(16, txt_rdata));
    ASSERT_EQ(txt.answers.size(), 1u);
    EXPECT_EQ(txt.answers[0].data, "hello world");
    const auto empty_txt = dns_resolver::parse_response(resp_with_rdata(16, byte_vector()));
    ASSERT_EQ(empty_txt.answers.size(), 1u);
    EXPECT_EQ(empty_txt.answers[0].data, "");

    byte_vector srv_rdata;
    byte_writer srv_writer(srv_rdata);
    srv_writer.write_be16(10).write_be16(20).write_be16(8080);
    const byte_vector srv_target = encode_name("Srv.Example");
    srv_writer.write_bytes(srv_target);
    const auto srv = dns_resolver::parse_response(resp_with_rdata(33, srv_rdata));
    ASSERT_EQ(srv.answers.size(), 1u);
    EXPECT_EQ(srv.answers[0].data, "10 20 8080 Srv.Example");
    byte_vector expected_srv;
    byte_writer expected_srv_writer(expected_srv);
    expected_srv_writer.write_be16(10).write_be16(20).write_be16(8080);
    const byte_vector canonical_srv = encode_name("srv.example");
    expected_srv_writer.write_bytes(canonical_srv);
    EXPECT_EQ(srv.answers[0].rdata, expected_srv);

    byte_vector soa_rdata;
    const byte_vector mname = encode_name("ns.example");
    const byte_vector rname = encode_name("hostmaster.example");
    soa_rdata.insert(soa_rdata.end(), mname.begin(), mname.end());
    soa_rdata.insert(soa_rdata.end(), rname.begin(), rname.end());
    byte_writer soa_writer(soa_rdata);
    soa_writer.write_be32(1).write_be32(2).write_be32(3).write_be32(4).write_be32(5);
    const auto soa = dns_resolver::parse_response(resp_with_rdata(6, soa_rdata));
    ASSERT_EQ(soa.answers.size(), 1u);
    EXPECT_EQ(soa.answers[0].data, "ns.example hostmaster.example 1 2 3 4 5");
    EXPECT_EQ(soa.answers[0].rdata.size(), mname.size() + rname.size() + 20);
}

TEST(DnsRecordParsing, CanonicalizesUppercaseNames) {
    const byte_vector target = encode_name("AZ.Example");
    const byte_vector canonical = encode_name("az.example");
    for (const uint16_t type: {uint16_t(2), uint16_t(5), uint16_t(12)}) {
        const auto result = dns_resolver::parse_response(resp_with_rdata(type, target));
        ASSERT_EQ(result.answers.size(), 1u);
        EXPECT_EQ(result.answers[0].rdata, canonical);
    }
}

TEST(DnsRecordParsing, PreservesMaximumTtl) {
    const auto result =
            dns_resolver::parse_response(resp_with_rdata(1, byte_vector{192, 0, 2, 5}, 0x8180, 0x7FFFFFFFU));
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].ttl.count(), 0x7FFFFFFF);
}

TEST(DnsRecordParsing, ParsesSecurityAndServiceRecords) {
    byte_vector hinfo = char_string("x86_64");
    const byte_vector hinfo_os = char_string("Linux");
    hinfo.insert(hinfo.end(), hinfo_os.begin(), hinfo_os.end());
    const auto hinfo_result = dns_resolver::parse_response(resp_with_rdata(13, hinfo));
    ASSERT_EQ(hinfo_result.answers.size(), 1u);
    EXPECT_EQ(hinfo_result.answers[0].data, "x86_64 Linux");

    const byte_vector sshfp_rdata{1, 2, 0xAB, 0xCD};
    const auto sshfp = dns_resolver::parse_response(resp_with_rdata(44, sshfp_rdata));
    ASSERT_EQ(sshfp.answers.size(), 1u);
    EXPECT_EQ(sshfp.answers[0].data, "1 2 abcd");

    byte_vector uri_rdata;
    byte_writer uri_writer(uri_rdata);
    uri_writer.write_be16(10).write_be16(20);
    uri_writer.write_string(string_view("https://example"));
    const auto uri = dns_resolver::parse_response(resp_with_rdata(256, uri_rdata));
    ASSERT_EQ(uri.answers.size(), 1u);
    EXPECT_EQ(uri.answers[0].data, "10 20 https://example");

    byte_vector nsec3_rdata;
    byte_writer nsec3_writer(nsec3_rdata);
    nsec3_writer.write_u8(1).write_u8(0).write_be16(2).write_u8(2).write_u8(0xAA).write_u8(0xBB).write_u8(2);
    nsec3_writer.write_u8(0xCC).write_u8(0xDD).write_u8(0x40).write_u8(0x01);
    const auto nsec3 = dns_resolver::parse_response(resp_with_rdata(50, nsec3_rdata));
    ASSERT_EQ(nsec3.answers.size(), 1u);
    EXPECT_EQ(nsec3.answers[0].data, "1 0 2 aabb ccdd 4001");

    byte_vector nsec3param_rdata;
    byte_writer nsec3param_writer(nsec3param_rdata);
    nsec3param_writer.write_u8(1).write_u8(0).write_be16(2).write_u8(2).write_u8(0xAA).write_u8(0xBB);
    const auto nsec3param = dns_resolver::parse_response(resp_with_rdata(51, nsec3param_rdata));
    ASSERT_EQ(nsec3param.answers.size(), 1u);
    EXPECT_EQ(nsec3param.answers[0].data, "1 0 2 aabb");

    const byte_vector signature{1, 2, 3};
    const byte_vector sig_rdata = signed_rdata("signer.example", signature);
    const auto sig = dns_resolver::parse_response(resp_with_rdata(24, sig_rdata));
    ASSERT_EQ(sig.answers.size(), 1u);
    EXPECT_TRUE(sig.answers[0].data.starts_with("1 8 2 300 200 100 1234 signer.example "));

    byte_vector dnskey_rdata;
    byte_writer dnskey_writer(dnskey_rdata);
    dnskey_writer.write_be16(257).write_u8(3).write_u8(8).write_bytes(byte_vector{0xAA, 0xBB, 0xCC});
    const auto dnskey = dns_resolver::parse_response(resp_with_rdata(48, dnskey_rdata));
    ASSERT_EQ(dnskey.answers.size(), 1u);
    EXPECT_TRUE(dnskey.answers[0].data.starts_with("257 3 8 "));

    byte_vector ds_rdata;
    byte_writer ds_writer(ds_rdata);
    ds_writer.write_be16(12345).write_u8(8).write_u8(2).write_bytes(byte_vector{0xDE, 0xAD});
    const auto ds = dns_resolver::parse_response(resp_with_rdata(43, ds_rdata));
    ASSERT_EQ(ds.answers.size(), 1u);
    EXPECT_EQ(ds.answers[0].data, "12345 8 2 dead");

    const byte_vector rrsig_rdata = signed_rdata("Signer.Example", signature, 1, 300, 200);
    const auto rrsig = dns_resolver::parse_response(resp_with_rdata(46, rrsig_rdata));
    ASSERT_EQ(rrsig.answers.size(), 1u);
    EXPECT_TRUE(rrsig.answers[0].data.starts_with("1 8 2 300 300 200 1234 Signer.Example "));
    byte_vector expected_rrsig;
    expected_rrsig.insert(expected_rrsig.end(), rrsig_rdata.begin(), rrsig_rdata.begin() + 18);
    const byte_vector canonical_signer = encode_name("signer.example");
    expected_rrsig.insert(expected_rrsig.end(), canonical_signer.begin(), canonical_signer.end());
    expected_rrsig.insert(expected_rrsig.end(), signature.begin(), signature.end());
    EXPECT_EQ(rrsig.answers[0].rdata, expected_rrsig);

    byte_vector nsec_rdata = encode_name("Next.Example");
    nsec_rdata.push_back(0x00);
    nsec_rdata.push_back(0x01);
    const auto nsec = dns_resolver::parse_response(resp_with_rdata(47, nsec_rdata));
    ASSERT_EQ(nsec.answers.size(), 1u);
    EXPECT_EQ(nsec.answers[0].data, "Next.Example 0001");
    EXPECT_EQ(nsec.answers[0].rdata.size(), nsec_rdata.size());

    byte_vector caa_rdata;
    caa_rdata.push_back(0);
    const byte_vector tag = char_string("issue");
    caa_rdata.insert(caa_rdata.end(), tag.begin(), tag.end());
    const string caa_value = "ca.example";
    for (const char c: caa_value) {
        caa_rdata.push_back(static_cast<byte_t>(c));
    }
    const auto caa = dns_resolver::parse_response(resp_with_rdata(257, caa_rdata));
    ASSERT_EQ(caa.answers.size(), 1u);
    EXPECT_EQ(caa.answers[0].data, "0 issue ca.example");

    byte_vector naptr_rdata;
    byte_writer naptr_writer(naptr_rdata);
    naptr_writer.write_be16(10).write_be16(20);
    const byte_vector flags = char_string("s");
    const byte_vector services = char_string("SIP+D2U");
    const byte_vector regexp = char_string("!^.*$!sip:x@y!");
    const byte_vector replacement = encode_name("replacement.example");
    naptr_writer.write_bytes(flags).write_bytes(services).write_bytes(regexp).write_bytes(replacement);
    const auto naptr = dns_resolver::parse_response(resp_with_rdata(35, naptr_rdata));
    ASSERT_EQ(naptr.answers.size(), 1u);
    EXPECT_EQ(naptr.answers[0].data, "10 20 s SIP+D2U !^.*$!sip:x@y! replacement.example");

    byte_vector naptr_root;
    byte_writer naptr_root_writer(naptr_root);
    naptr_root_writer.write_be16(1).write_be16(2);
    const byte_vector empty = char_string("");
    naptr_root_writer.write_bytes(empty).write_bytes(empty).write_bytes(empty).write_u8(0);
    const auto naptr_dot = dns_resolver::parse_response(resp_with_rdata(35, naptr_root));
    ASSERT_EQ(naptr_dot.answers.size(), 1u);
    EXPECT_EQ(naptr_dot.answers[0].data, "1 2    .");

    const byte_vector tlsa_rdata{3, 1, 1, 0xAA, 0xBB};
    const auto tlsa = dns_resolver::parse_response(resp_with_rdata(52, tlsa_rdata));
    ASSERT_EQ(tlsa.answers.size(), 1u);
    EXPECT_EQ(tlsa.answers[0].data, "3 1 1 aabb");

    byte_vector params;
    const byte_vector mandatory_values{0x00, 0x01, 0x00, 0x03};
    const byte_vector mandatory = svcb_param(0, mandatory_values);
    const byte_vector alpn = svcb_param(1, byte_vector{2, 'h', '2'});
    const byte_vector no_default = svcb_param(2, byte_vector());
    const byte_vector port = svcb_param(3, byte_vector{0x01, 0xBB});
    const byte_vector ipv4 = svcb_param(4, byte_vector{127, 0, 0, 1});
    const byte_vector ipv6 = svcb_param(6, byte_vector(16, 0));
    params.insert(params.end(), mandatory.begin(), mandatory.end());
    params.insert(params.end(), alpn.begin(), alpn.end());
    params.insert(params.end(), no_default.begin(), no_default.end());
    params.insert(params.end(), port.begin(), port.end());
    params.insert(params.end(), ipv4.begin(), ipv4.end());
    params.insert(params.end(), ipv6.begin(), ipv6.end());
    const byte_vector svcb = svcb_rdata(1, "svc.example", params);
    const auto svcb_result = dns_resolver::parse_response(resp_with_rdata(64, svcb));
    ASSERT_EQ(svcb_result.answers.size(), 1u);
    EXPECT_EQ(svcb_result.answers[0].data, "1 svc.example " + to_hex(params));
    const auto https_result = dns_resolver::parse_response(resp_with_rdata(65, svcb));
    ASSERT_EQ(https_result.answers.size(), 1u);
    EXPECT_EQ(https_result.answers[0].data, "1 svc.example " + to_hex(params));

    const byte_vector unknown_rdata{0xDE, 0xAD, 0xBE, 0xEF};
    const auto unknown = dns_resolver::parse_response(resp_with_rdata(9999, unknown_rdata));
    ASSERT_EQ(unknown.answers.size(), 1u);
    EXPECT_EQ(unknown.answers[0].data, "deadbeef");
    EXPECT_EQ(unknown.answers[0].rdata, unknown_rdata);
    EXPECT_EQ(unknown.answers[0].ttl.count(), 60);
}

TEST(DnsRecordParsing, ParsesCompressedNamesAndHighBitTtl) {
    byte_vector response = make_header(11, 0x8180, 1, 1, 0, 0);
    append_question(response, "example.com", 1);
    response.push_back(0xC0);
    response.push_back(0x0C);
    byte_writer writer(response);
    writer.write_be16(5).write_be16(1).write_be32(0x80000000U).write_be16(2);
    writer.write_u8(0xC0).write_u8(0x0C);
    const auto parsed = dns_resolver::parse_response(response);
    ASSERT_EQ(parsed.answers.size(), 1u);
    EXPECT_EQ(parsed.answers[0].name, "example.com");
    EXPECT_EQ(parsed.answers[0].data, "example.com");
    EXPECT_EQ(parsed.answers[0].ttl.count(), 0);
    EXPECT_EQ(parsed.answers[0].rdata, encode_name("example.com"));
}

TEST(DnsRecordParsing, RejectsMalformedRecordRdata) {
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(1, byte_vector{1, 2, 3})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(28, byte_vector(15, 0))), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(15, byte_vector{0})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(33, byte_vector(5, 0))), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(6, byte_vector(2, 0))), dns_exception);
    byte_vector bad_txt = char_string("abc");
    bad_txt[0] = 5;
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(16, bad_txt)), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(48, byte_vector{1, 2, 3})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(43, byte_vector{1, 2, 3})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(46, byte_vector(17, 0))), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(24, byte_vector(17, 0))), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(257, byte_vector{0})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(257, byte_vector{0, 0})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(257, byte_vector{0, 5, 'a'})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(257, byte_vector{0, 3})), dns_exception);
    byte_vector bad_caa_tag;
    bad_caa_tag.push_back(0);
    const byte_vector bad_tag = char_string("a-b");
    bad_caa_tag.insert(bad_caa_tag.end(), bad_tag.begin(), bad_tag.end());
    const string bad_caa_value = "value";
    for (const char c: bad_caa_value) {
        bad_caa_tag.push_back(static_cast<byte_t>(c));
    }
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(257, bad_caa_tag)), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(35, byte_vector(3, 0))), dns_exception);
    byte_vector bad_naptr;
    byte_writer naptr_writer(bad_naptr);
    naptr_writer.write_be16(1).write_be16(2).write_u8(5).write_u8('a');
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(35, bad_naptr)), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(52, byte_vector{1, 2})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(13, byte_vector{5, 'a'})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(44, byte_vector{1})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(256, byte_vector{0, 1, 0})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(50, byte_vector{1, 0, 0, 0, 5, 0})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(51, byte_vector{1, 0, 0, 0, 5, 0})), dns_exception);
}

TEST(DnsRecordParsing, ReportsExactBoundaryErrorMessages) {
    const auto expect_message = [](const byte_vector& response, const string_view fragment) {
        try {
            static_cast<void>(dns_resolver::parse_response(response));
        } catch (const dns_exception& e) {
            EXPECT_TRUE(string(e.what()).contains(fragment)) << e.what();
            return;
        } catch (const exception& e) {
            ADD_FAILURE() << e.what();
            return;
        }
        ADD_FAILURE() << "expected dns_exception";
    };

    expect_message(resp_with_rdata(static_cast<uint16_t>(dns_record::MX), byte_vector{0, 0}),
                   "Domain name is not terminated");
    expect_message(resp_with_rdata(static_cast<uint16_t>(dns_record::SRV), byte_vector(6, 0)),
                   "Domain name is not terminated");
    expect_message(resp_with_rdata(static_cast<uint16_t>(dns_record::SVCB), byte_vector{0, 1}),
                   "Domain name is not terminated");
    expect_message(resp_with_rdata(static_cast<uint16_t>(dns_record::RRSIG), byte_vector(18, 0)),
                   "Domain name is not terminated");
    expect_message(resp_with_rdata(static_cast<uint16_t>(dns_record::CAA), byte_vector{0, 0}),
                   "CAA tag must not be empty");

    const byte_vector naptr_rdata{0, 0, 0, 1, 3, 'a', 'b', 'c'};
    expect_message(resp_with_rdata(static_cast<uint16_t>(dns_record::NAPTR), naptr_rdata),
                   "NAPTR services exceed RDATA");

    byte_vector duplicate_params = svcb_param(2, byte_vector());
    const byte_vector duplicate_second = svcb_param(2, byte_vector());
    duplicate_params.insert(duplicate_params.end(), duplicate_second.begin(), duplicate_second.end());
    expect_message(resp_with_rdata(static_cast<uint16_t>(dns_record::SVCB), svcb_rdata(1, "", duplicate_params)),
                   "SVCB parameters must be strictly increasing");

    byte_vector additional_truncated = make_header(7, 0x8180, 1, 0, 0, 1);
    append_question(additional_truncated, "example.com", 1);
    additional_truncated.push_back(0x00);
    additional_truncated.push_back(0x00);
    additional_truncated.push_back(0x29);
    expect_message(additional_truncated, "Incomplete OPT record");

    byte_vector pointer_to_end = make_header(8, 0x8180, 1, 0, 0, 0);
    pointer_to_end.push_back(0xC0);
    pointer_to_end.push_back(0x0E);
    expect_message(pointer_to_end, "Pointer exceeds buffer");

    byte_vector truncated_label = make_header(9, 0x8180, 1, 0, 0, 0);
    truncated_label.push_back(1);
    truncated_label.push_back('a');
    expect_message(truncated_label, "Domain name is not terminated");
}

TEST(DnsRecordParsing, AcceptsExactBoundaryFieldLengths) {
    const auto ds = dns_resolver::parse_response(
            resp_with_rdata(static_cast<uint16_t>(dns_record::DS), byte_vector{0, 1, 2, 3}));
    ASSERT_EQ(ds.answers.size(), 1u);
    EXPECT_EQ(ds.answers[0].data, "1 2 3 ");

    byte_vector rrsig_rdata(18, 0);
    const byte_vector signer = encode_name("example.com");
    rrsig_rdata.insert(rrsig_rdata.end(), signer.begin(), signer.end());
    const auto rrsig =
            dns_resolver::parse_response(resp_with_rdata(static_cast<uint16_t>(dns_record::RRSIG), rrsig_rdata));
    ASSERT_EQ(rrsig.answers.size(), 1u);
    EXPECT_TRUE(rrsig.answers[0].data.contains("example.com"));

    const auto nsec = dns_resolver::parse_response(
            resp_with_rdata(static_cast<uint16_t>(dns_record::NSEC), encode_name("example.com")));
    ASSERT_EQ(nsec.answers.size(), 1u);
    EXPECT_EQ(nsec.answers[0].data, "example.com ");

    const auto caa = dns_resolver::parse_response(
            resp_with_rdata(static_cast<uint16_t>(dns_record::CAA), byte_vector{0, 1, 'a'}));
    ASSERT_EQ(caa.answers.size(), 1u);
    EXPECT_EQ(caa.answers[0].data, "0 a ");

    const auto tlsa = dns_resolver::parse_response(
            resp_with_rdata(static_cast<uint16_t>(dns_record::TLSA), byte_vector{1, 2, 3}));
    ASSERT_EQ(tlsa.answers.size(), 1u);
    EXPECT_EQ(tlsa.answers[0].data, "1 2 3 ");

    const auto svcb_header = dns_resolver::parse_response(
            resp_with_rdata(static_cast<uint16_t>(dns_record::SVCB), svcb_rdata(1, "", svcb_param(2, byte_vector()))));
    ASSERT_EQ(svcb_header.answers.size(), 1u);
    EXPECT_TRUE(svcb_header.answers[0].data.starts_with("1 . "));

    const auto svcb_mandatory = dns_resolver::parse_response(resp_with_rdata(
            static_cast<uint16_t>(dns_record::SVCB), svcb_rdata(1, "", svcb_param(0, byte_vector{0, 2}))));
    ASSERT_EQ(svcb_mandatory.answers.size(), 1u);
    EXPECT_TRUE(svcb_mandatory.answers[0].data.starts_with("1 . "));
}

TEST(DnsRecordParsing, RejectsMalformedSvcbParameters) {
    const byte_vector svcb_type = {64};
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(64, byte_vector{0, 1})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(64, svcb_rdata(1, "", byte_vector{0, 1, 0}))),
                 dns_exception);
    {
        byte_vector params = svcb_param(1, byte_vector{1, 'a'});
        append_u16(params, 2);
        append_u16(params, 5);
        EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(64, svcb_rdata(1, "", params))), dns_exception);
    }
    {
        byte_vector params = svcb_param(3, byte_vector{0, 1});
        const byte_vector smaller = svcb_param(1, byte_vector{1, 'h'});
        params.insert(params.end(), smaller.begin(), smaller.end());
        EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(64, svcb_rdata(1, "", params))), dns_exception);
    }
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(64, svcb_rdata(1, "", svcb_param(0, byte_vector{0, 0})))),
                 dns_exception);
    EXPECT_THROW(
            dns_resolver::parse_response(resp_with_rdata(64, svcb_rdata(1, "", svcb_param(0, byte_vector{0, 1, 0})))),
            dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(
                         resp_with_rdata(64, svcb_rdata(1, "", svcb_param(0, byte_vector{0, 1, 0, 1})))),
                 dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(64, svcb_rdata(1, "", svcb_param(1, byte_vector())))),
                 dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(64, svcb_rdata(1, "", svcb_param(2, byte_vector{1})))),
                 dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(64, svcb_rdata(1, "", svcb_param(3, byte_vector{1})))),
                 dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(64, svcb_rdata(1, "", svcb_param(4, byte_vector())))),
                 dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(64, svcb_rdata(1, "", svcb_param(4, byte_vector(3, 0))))),
                 dns_exception);
    EXPECT_THROW(
            dns_resolver::parse_response(resp_with_rdata(64, svcb_rdata(1, "", svcb_param(6, byte_vector(15, 0))))),
            dns_exception);
    (void) svcb_type;
}

TEST(DnsRecordParsing, RejectsMalformedCompressedNames) {
    byte_vector forward_pointer = make_header(1, 0x8180, 1, 1, 0, 0);
    append_question(forward_pointer, "example.com", 1);
    const size_t owner_offset = forward_pointer.size();
    forward_pointer.push_back(0xC0);
    forward_pointer.push_back(static_cast<byte_t>(owner_offset + 2));
    byte_writer writer(forward_pointer);
    writer.write_be16(1).write_be16(1).write_be32(60).write_be16(4);
    writer.write_bytes(byte_vector{1, 2, 3, 4});
    EXPECT_THROW(dns_resolver::parse_response(forward_pointer), dns_exception);

    byte_vector pointer_exceeds = make_header(1, 0x8180, 1, 1, 0, 0);
    append_question(pointer_exceeds, "example.com", 1);
    pointer_exceeds.push_back(0xC0);
    pointer_exceeds.push_back(0xFF);
    byte_writer exceeds_writer(pointer_exceeds);
    exceeds_writer.write_be16(1).write_be16(1).write_be32(60).write_be16(4);
    exceeds_writer.write_bytes(byte_vector{1, 2, 3, 4});
    EXPECT_THROW(dns_resolver::parse_response(pointer_exceeds), dns_exception);

    byte_vector truncated_pointer = make_header(1, 0x8180, 1, 1, 0, 0);
    append_question(truncated_pointer, "example.com", 1);
    truncated_pointer.push_back(0xC0);
    EXPECT_THROW(dns_resolver::parse_response(truncated_pointer), dns_exception);

    byte_vector reserved_label = make_header(1, 0x8180, 1, 1, 0, 0);
    append_question(reserved_label, "example.com", 1);
    reserved_label.push_back(0x40);
    byte_writer reserved_writer(reserved_label);
    reserved_writer.write_be16(1).write_be16(1).write_be32(60).write_be16(4);
    reserved_writer.write_bytes(byte_vector{1, 2, 3, 4});
    EXPECT_THROW(dns_resolver::parse_response(reserved_label), dns_exception);

    byte_vector long_name = make_header(1, 0x8180, 1, 1, 0, 0);
    append_question(long_name, "example.com", 1);
    byte_vector long_rdata;
    for (int label = 0; label < 4; ++label) {
        long_rdata.push_back(63);
        for (int i = 0; i < 63; ++i) {
            long_rdata.push_back(static_cast<byte_t>('a' + label));
        }
    }
    long_rdata.push_back(0);
    const byte_vector record = rr_wire("example.com", 5, 60, long_rdata);
    long_name.insert(long_name.end(), record.begin(), record.end());
    EXPECT_THROW(dns_resolver::parse_response(long_name), dns_exception);

    byte_vector unterminated_rdata{3, 'a', 'b', 'c'};
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(5, unterminated_rdata)), dns_exception);
    byte_vector overrun_label{5, 'a', 'b', 'c'};
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(5, overrun_label)), dns_exception);
}

TEST(DnsQueryBuilding, EncodesEdgeCaseNamesAndOptions) {
    const byte_vector root = dns_resolver::build_query(".", dns_record::A, dns_class::internet, true, false);
    ASSERT_GE(root.size(), 17u);
    EXPECT_EQ(root[12], 0x00);
    EXPECT_EQ(root.size(), 12u + 1u + 4u);
    const auto root_parsed = dns_resolver::parse_response([&root]() {
        byte_vector response = make_header(endian::read_be16(root.data()), 0x8180, 1, 0, 0, 0);
        response.insert(response.end(), root.begin() + 12, root.end());
        return response;
    }());
    EXPECT_EQ(root_parsed.response_code, dns_response::non_error);

    EXPECT_THROW(dns_resolver::build_query(""), dns_exception);
    EXPECT_THROW(dns_resolver::build_query("a..b"), dns_exception);
    string too_long(254, 'a');
    EXPECT_THROW(dns_resolver::build_query(too_long.view()), dns_exception);
    string label_too_long(64, 'a');
    label_too_long += ".example";
    EXPECT_THROW(dns_resolver::build_query(label_too_long.view()), dns_exception);

    string max_name;
    for (int label = 0; label < 3; ++label) {
        max_name += string(63, static_cast<char>('a' + label));
        max_name += ".";
    }
    max_name += string(61, 'z');
    EXPECT_EQ(max_name.size(), 253u);
    EXPECT_NO_THROW(dns_resolver::build_query(max_name.view()));
    EXPECT_NO_THROW(dns_resolver::build_query("Example.COM..."));
    const byte_vector stripped = dns_resolver::build_query("example.com...");
    EXPECT_EQ(question_name(stripped), "example.com");

    const byte_vector clamped_low =
            dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, true, 100);
    EXPECT_EQ(question_end(clamped_low) + 11, clamped_low.size());
    const size_t opt_offset = question_end(clamped_low);
    EXPECT_EQ((static_cast<uint16_t>(clamped_low[opt_offset + 3]) << 8) | clamped_low[opt_offset + 4], 512u);
    const byte_vector clamped_high =
            dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, false, 60000);
    const size_t high_opt_offset = question_end(clamped_high);
    EXPECT_EQ((static_cast<uint16_t>(clamped_high[high_opt_offset + 3]) << 8) | clamped_high[high_opt_offset + 4],
              4096u);

    vector<dns_edns_option> options;
    dns_edns_option option;
    option.code = edns::padding;
    option.data.assign(33000, 0);
    options.push_back(option);
    options.push_back(option);
    EXPECT_THROW(dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, false,
                                           edns::default_udp_payload, {}, options),
                 dns_exception);

    const byte_vector with_case = dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true,
                                                            false, false, edns::default_udp_payload, "ExAmPlE.CoM");
    EXPECT_EQ(question_name(with_case), "example.com");
    EXPECT_EQ(with_case.size(), 12u + encode_name("ExAmPlE.CoM").size() + 4u);
}

TEST(DnsQueryBuilding, AcceptsFinalLabel63AndMaximumWireName) {
    const string domain = string("a.") + string(63, 'b');
    EXPECT_NO_THROW(dns_resolver::build_query(domain.view()));

    string max_name;
    for (int label = 0; label < 3; ++label) {
        max_name += string(63, static_cast<char>('a' + label));
        max_name += ".";
    }
    max_name += string(61, 'z');
    byte_vector response = make_header(77, 0x8180, 1, 0, 0, 0);
    append_question(response, max_name, 1);
    EXPECT_NO_THROW(static_cast<void>(dns_resolver::parse_response(response)));
}

TEST(DnsQueryBuilding, EdnsOptionLimitBoundary) {
    dns_edns_option option;
    option.code = edns::padding;
    option.data.assign(65531, 0);
    EXPECT_NO_THROW(dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, false,
                                              edns::default_udp_payload, {}, vector<dns_edns_option>{option}));
    option.data.assign(65532, 0);
    EXPECT_THROW(dns_resolver::build_query("example.com", dns_record::A, dns_class::internet, true, true, false,
                                           edns::default_udp_payload, {}, vector<dns_edns_option>{option}),
                 dns_exception);
}


TEST(DnsStubResolver, AnswersAndCachesPlainQueries) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("203.0.113.9", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    dns_resolver resolver(stub_config(server.port), ctx);
    const auto first = resolver.query("Cache.Example", dns_record::A);
    ASSERT_TRUE(first.is_success());
    ASSERT_EQ(first.answers.size(), 1u);
    EXPECT_EQ(first.answers[0].data, "203.0.113.9");
    EXPECT_EQ(first.answers[0].name.lowercase(), "cache.example");
    EXPECT_EQ(server.udp_requests.load(), 1);

    const auto second = resolver.query("cache.example.", dns_record::A);
    ASSERT_EQ(second.answers.size(), 1u);
    EXPECT_EQ(second.answers[0].data, "203.0.113.9");
    EXPECT_EQ(server.udp_requests.load(), 1);
    const auto stats = resolver.cache_stats();
    EXPECT_EQ(stats.inserts, 1u);
    EXPECT_EQ(stats.hits, 1u);

    resolver.clear_cache();
    static_cast<void>(resolver.query("cache.example", dns_record::A));
    EXPECT_EQ(server.udp_requests.load(), 2);
}

TEST(DnsStubResolver, CacheKeyNormalizesAzCase) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("203.0.113.10", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    dns_resolver resolver(stub_config(server.port), ctx);
    const auto first = resolver.query("az.example", dns_record::A);
    ASSERT_TRUE(first.is_success());
    const auto second = resolver.query("AZ.EXAMPLE", dns_record::A);
    ASSERT_TRUE(second.is_success());
    ASSERT_EQ(second.answers.size(), 1u);
    EXPECT_EQ(second.answers[0].data, "203.0.113.10");
    EXPECT_EQ(server.udp_requests.load(), 1);
}

TEST(DnsStubResolver, ZeroDynamicTimeoutFallsBackToConfiguredTimeout) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("203.0.113.11", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.use_edns = false;
    cfg.health.min_timeout = milliseconds(0);
    cfg.health.max_timeout = milliseconds(0);
    cfg.health.default_timeout = milliseconds(0);
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("dynamic-timeout.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "203.0.113.11");
}

TEST(DnsStubResolver, RetriesAfterTimeoutAndFailsWhenWaitingExhausts) {
    resolver_stub_server server;
    atomic<int> attempts{0};
    server.on_udp = [&attempts](const byte_vector& query) {
        if (attempts.fetch_add(1) == 0) {
            return byte_vector();
        }
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("198.51.100.7", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(120));
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(1);
    const auto answer = resolver.query("retry.example", dns_record::A);
    ASSERT_EQ(answer.answers.size(), 1u);
    EXPECT_EQ(answer.answers[0].data, "198.51.100.7");
    EXPECT_EQ(server.udp_requests.load(), 2);

    server.on_udp = [](const byte_vector&) { return byte_vector(); };
    resolver.clear_cache();
    resolver.set_max_udp_retries(0);
    const auto start = steady_clock::now();
    EXPECT_THROW(static_cast<void>(resolver.query("timeout.example", dns_record::A)), system_exception);
    EXPECT_LT(time_cast<milliseconds>(steady_clock::now() - start).count(), 1500);
}

TEST(DnsStubResolver, EdnsFallbackRetriesWithoutOpt) {
    resolver_stub_server server;
    atomic<int> edns_queries{0};
    atomic<int> plain_queries{0};
    server.on_udp = [&](const byte_vector& query) {
        const bool has_edns = endian::read_be16(query.data() + 10) != 0;
        if (has_edns) {
            edns_queries.fetch_add(1);
            return stub_response_header(query, 0x8001, 0);
        }
        plain_queries.fetch_add(1);
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.77", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    dns_resolver resolver(stub_config(server.port), ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("fallback.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.77");
    EXPECT_EQ(edns_queries.load(), 1);
    EXPECT_EQ(plain_queries.load(), 1);

    static_cast<void>(resolver.query("second.example", dns_record::A));
    EXPECT_EQ(edns_queries.load(), 1);
    EXPECT_EQ(plain_queries.load(), 2);
    const auto health = resolver.server_health();
    ASSERT_EQ(health.size(), 1u);
    EXPECT_GE(health[0].successes, 2u);
    resolver.reset_server_health();
    EXPECT_EQ(resolver.server_health()[0].successes, 0u);
}

TEST(DnsStubResolver, CookieNegotiationReusesServerCookie) {
    resolver_stub_server server;
    atomic<int> calls{0};
    byte_vector last_client_cookie;
    byte_vector seen_server_cookie;
    server.on_udp = [&](const byte_vector& query) {
        const int call = calls.fetch_add(1) + 1;
        const auto options = stub_query_options(query);
        byte_vector cookie;
        for (const auto& option: options) {
            if (option.code == edns::cookie) {
                cookie = option.data;
                break;
            }
        }
        if (call == 1) {
            last_client_cookie = cookie;
            byte_vector response = stub_response_header(query, 0x8007, 0, 0, 1);
            const byte_vector opt = stub_opt_record(1U << edns::ext_rcode_shift, byte_vector());
            response.insert(response.end(), opt.begin(), opt.end());
            return response;
        }
        if (call == 2) {
            last_client_cookie = cookie;
            byte_vector server_cookie{0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
            seen_server_cookie = server_cookie;
            byte_vector combined = cookie;
            combined.insert(combined.end(), server_cookie.begin(), server_cookie.end());
            byte_vector option_data;
            byte_writer writer(option_data);
            writer.write_be16(edns::cookie).write_be16(static_cast<uint16_t>(combined.size())).write_bytes(combined);
            byte_vector response = stub_response_header(query, 0x8180, 1, 0, 1);
            const byte_vector answer = stub_a_answer("192.0.2.11", 60);
            response.insert(response.end(), answer.begin(), answer.end());
            const byte_vector opt = stub_opt_record(0, option_data);
            response.insert(response.end(), opt.begin(), opt.end());
            return response;
        }
        for (const auto& option: options) {
            if (option.code == edns::cookie) {
                seen_server_cookie = option.data;
            }
        }
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.22", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port);
    cfg.use_cookies = true;
    dns_resolver resolver(cfg, ctx);
    EXPECT_TRUE(resolver.cookies());
    const auto result = resolver.query("cookie.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    EXPECT_EQ(calls.load(), 2);
    EXPECT_EQ(last_client_cookie.size(), 8u);

    const auto third = resolver.query("cookie2.example", dns_record::A);
    ASSERT_TRUE(third.is_success());
    EXPECT_EQ(calls.load(), 3);
    EXPECT_EQ(seen_server_cookie.size(), 16u);
    EXPECT_EQ(seen_server_cookie[8], 0x11);
    EXPECT_EQ(seen_server_cookie[15], 0x88);

    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8007, 0, 0, 1);
        const byte_vector opt = stub_opt_record(1U << edns::ext_rcode_shift, byte_vector());
        response.insert(response.end(), opt.begin(), opt.end());
        return response;
    };
    resolver.clear_cache();
    EXPECT_THROW(static_cast<void>(resolver.query("badcookie.example", dns_record::A)), dns_exception);
    resolver.set_cookies(false);
    EXPECT_FALSE(resolver.cookies());
    resolver.set_dnssec_ok(true);
    resolver.set_require_dnssec(true);
    EXPECT_TRUE(resolver.require_dnssec());
    resolver.set_require_dnssec(false);
    EXPECT_FALSE(resolver.require_dnssec());
    resolver.set_validate_dnssec(true);
    EXPECT_TRUE(resolver.validate_dnssec());
    resolver.set_validate_dnssec(false);
    EXPECT_FALSE(resolver.validate_dnssec());
}

TEST(DnsStubResolver, FailoverAcrossServerPoolAndHealthTracking) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "server pool test requires Linux loopback alias 127.0.0.2";
#endif
    resolver_stub_server first;
    resolver_stub_server second;
    second.bind_address = "127.0.0.2";
    first.on_udp = [](const byte_vector& query) { return stub_response_header(query, 0x8002, 0); };
    second.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.55", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(first.start());
    ASSERT_TRUE(second.start());
    reactor ctx;
    auto cfg = stub_config(53, milliseconds(300));
    cfg.server = "127.0.0.1:" + to_string(first.port);
    cfg.servers = {"127.0.0.2:" + to_string(second.port)};
    cfg.health.max_failures = 1;
    cfg.health.isolation_time = seconds(5);
    cfg.health.probe_probability = 0.0;
    cfg.health.min_timeout = milliseconds(150);
    cfg.health.max_timeout = milliseconds(500);
    cfg.health.default_timeout = milliseconds(300);
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("failover.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.55");
    EXPECT_EQ(first.udp_requests.load(), 1);
    EXPECT_EQ(second.udp_requests.load(), 1);
    const auto health = resolver.server_health();
    ASSERT_EQ(health.size(), 2u);
    EXPECT_EQ(health[0].address, "127.0.0.1");
    EXPECT_EQ(health[0].consecutive_failures, 1u);
    EXPECT_EQ(health[1].address, "127.0.0.2");
    EXPECT_EQ(health[1].successes, 1u);

    resolver.clear_cache();
    const auto second_result = resolver.query("again.example", dns_record::A);
    ASSERT_TRUE(second_result.is_success());
    EXPECT_EQ(first.udp_requests.load(), 1);
    EXPECT_EQ(second.udp_requests.load(), 2);
}

TEST(DnsStubResolver, FailoverAfterTimeoutInServerPool) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "server pool test requires Linux loopback alias 127.0.0.2";
#endif
    resolver_stub_server silent;
    resolver_stub_server healthy;
    healthy.bind_address = "127.0.0.2";
    healthy.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.66", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(silent.start());
    ASSERT_TRUE(healthy.start());
    reactor ctx;
    auto cfg = stub_config(53, milliseconds(100));
    cfg.server = "127.0.0.1:" + to_string(silent.port);
    cfg.servers = {"127.0.0.2:" + to_string(healthy.port)};
    cfg.health.max_failures = 2;
    cfg.health.default_timeout = milliseconds(100);
    cfg.health.min_timeout = milliseconds(50);
    cfg.health.max_timeout = milliseconds(200);
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("timeoutfail.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.66");
    const auto health = resolver.server_health();
    ASSERT_EQ(health.size(), 2u);
    EXPECT_EQ(health[0].consecutive_failures, 1u);
    EXPECT_EQ(health[1].successes, 1u);
}

TEST(DnsStubResolver, ServerPoolEdnsFallbackOnSecondaryPath) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "server pool test requires Linux loopback alias 127.0.0.2";
#endif
    resolver_stub_server first;
    resolver_stub_server second;
    second.bind_address = "127.0.0.2";
    first.on_udp = [](const byte_vector& query) {
        if (endian::read_be16(query.data() + 10) != 0) {
            return stub_response_header(query, 0x8001, 0);
        }
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.70", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    second.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.71", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(first.start());
    ASSERT_TRUE(second.start());
    reactor ctx;
    auto cfg = stub_config(53, milliseconds(300));
    cfg.server = "127.0.0.1:" + to_string(first.port);
    cfg.servers = {"127.0.0.2:" + to_string(second.port)};
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("pool-edns.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.70");
    EXPECT_EQ(first.udp_requests.load(), 2);
    EXPECT_EQ(second.udp_requests.load(), 0);
}

TEST(DnsStubResolver, ServerPoolAllServfailReturnsLastResult) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "server pool test requires Linux loopback alias 127.0.0.2";
#endif
    resolver_stub_server first;
    resolver_stub_server second;
    second.bind_address = "127.0.0.2";
    first.on_udp = [](const byte_vector& query) { return stub_response_header(query, 0x8002, 0); };
    second.on_udp = [](const byte_vector& query) { return stub_response_header(query, 0x8002, 0); };
    ASSERT_TRUE(first.start());
    ASSERT_TRUE(second.start());
    reactor ctx;
    auto cfg = stub_config(53, milliseconds(200));
    cfg.server = "127.0.0.1:" + to_string(first.port);
    cfg.servers = {"127.0.0.2:" + to_string(second.port)};
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("pool-servfail.example", dns_record::A);
    EXPECT_EQ(result.response_code, dns_response::server_failure);
    EXPECT_EQ(first.udp_requests.load(), 1);
    EXPECT_EQ(second.udp_requests.load(), 1);
}

TEST(DnsStubResolver, ServerPoolAllFailuresRethrow) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "server pool test requires Linux loopback alias 127.0.0.2";
#endif
    resolver_stub_server first;
    resolver_stub_server second;
    second.bind_address = "127.0.0.2";
    first.on_udp = [](const byte_vector&) { return byte_vector(); };
    second.on_udp = [](const byte_vector&) { return byte_vector(); };
    ASSERT_TRUE(first.start());
    ASSERT_TRUE(second.start());
    reactor ctx;
    auto cfg = stub_config(53, milliseconds(80));
    cfg.server = "127.0.0.1:" + to_string(first.port);
    cfg.servers = {"127.0.0.2:" + to_string(second.port)};
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    EXPECT_THROW(static_cast<void>(resolver.query("pool-fail.example", dns_record::A)), exception);
    EXPECT_EQ(first.udp_requests.load(), 1);
    EXPECT_EQ(second.udp_requests.load(), 1);
}

TEST(DnsStubResolver, ForcedTcpRetriesTwiceThenFails) {
    resolver_stub_server server;
    server.on_tcp = [](const byte_vector&) { return byte_vector(); };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(200));
    dns_resolver resolver(cfg, ctx, true);
    EXPECT_THROW(static_cast<void>(resolver.query("tcpfail.example", dns_record::A)), dns_exception);
    EXPECT_EQ(server.tcp_accepts.load(), 2);
    EXPECT_EQ(server.tcp_requests.load(), 2);
}

TEST(DnsStubResolver, ForcedTcpAcceptsHeaderSizedResponse) {
    resolver_stub_server server;
    server.on_tcp = [](const byte_vector&) {
        byte_vector response(12, 0x00);
        response[2] = 0x81;
        response[3] = 0x80;
        return response;
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(200));
    dns_resolver resolver(cfg, ctx, true);
    const string message = expect_dns_failure(resolver, "tcpheader.example");
    EXPECT_TRUE(message.contains("question count must be one")) << message.view().data();
    EXPECT_EQ(server.tcp_requests.load(), 1);
}

TEST(DnsStubResolver, TruncatedUdpFallsBackToTcp) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) { return stub_response_header(query, 0x8380, 0); };
    server.on_tcp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("203.0.113.7", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(500));
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("truncated.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "203.0.113.7");
    EXPECT_EQ(server.udp_requests.load(), 1);
    EXPECT_EQ(server.tcp_requests.load(), 1);

    static_cast<void>(resolver.query("truncated.example", dns_record::A));
    EXPECT_EQ(server.udp_requests.load(), 1);
    EXPECT_EQ(server.tcp_requests.load(), 1);
}

TEST(DnsStubResolver, ForcedTcpSyncReusesPooledConnection) {
    resolver_stub_server server;
    server.on_tcp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("203.0.113.8", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(500));
    dns_resolver resolver(cfg, ctx, true);
    const auto first = resolver.query("tcpone.example", dns_record::A);
    ASSERT_TRUE(first.is_success());
    ASSERT_EQ(first.answers.size(), 1u);
    EXPECT_EQ(first.answers[0].data, "203.0.113.8");
    const auto second = resolver.query("tcptwo.example", dns_record::A);
    ASSERT_TRUE(second.is_success());
    EXPECT_EQ(server.tcp_requests.load(), 2);
    EXPECT_EQ(server.tcp_accepts.load(), 1);
    EXPECT_EQ(server.udp_requests.load(), 0);
}

TEST(DnsStubResolver, AsyncQueryResolvesLocallyAndRemotely) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("198.51.100.44", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    dns_resolver resolver(stub_config(server.port, milliseconds(300)), ctx);
    resolver.set_max_udp_retries(0);
    const auto local = ::test::run(ctx, resolver.async_query("localhost", dns_record::AAAA), seconds(2));
    ASSERT_TRUE(local);
    ASSERT_EQ(local->answers.size(), 1u);
    EXPECT_EQ(local->answers[0].data, "::1");
    const auto remote = ::test::run(ctx, resolver.async_query("async.example", dns_record::A), seconds(2));
    ASSERT_TRUE(remote) << "async query failed";
    ASSERT_EQ(remote->answers.size(), 1u);
    EXPECT_EQ(remote->answers[0].data, "198.51.100.44");

    const auto empty = ::test::run(ctx, resolver.async_query("", dns_record::A), seconds(2));
    EXPECT_FALSE(empty);
    dns_resolver unbound;
    const auto unbound_outcome = ::test::run(ctx, unbound.async_query("noctx.example", dns_record::A), seconds(2));
    EXPECT_FALSE(unbound_outcome);
}

TEST(DnsStubResolver, AsyncQueryReportsTimeout) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector&) { return byte_vector(); };
    ASSERT_TRUE(server.start());
    reactor ctx;
    dns_resolver resolver(stub_config(server.port, milliseconds(100)), ctx);
    resolver.set_max_udp_retries(0);
    const auto outcome = ::test::run(ctx, resolver.async_query("asynctimeout.example", dns_record::A), seconds(2));
    EXPECT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
    EXPECT_EQ(server.udp_requests.load(), 1);
}

TEST(DnsStubResolver, AsyncQueryFallsBackToTcpWhenTruncated) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) { return stub_response_header(query, 0x8380, 0); };
    server.on_tcp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("203.0.113.70", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    dns_resolver resolver(stub_config(server.port, milliseconds(500)), ctx);
    resolver.set_max_udp_retries(0);
    const auto outcome = ::test::run(ctx, resolver.async_query("asynctrunc.example", dns_record::A), seconds(3));
    ASSERT_TRUE(outcome);
    ASSERT_EQ(outcome->answers.size(), 1u);
    EXPECT_EQ(outcome->answers[0].data, "203.0.113.70");
    EXPECT_EQ(server.udp_requests.load(), 1);
    EXPECT_EQ(server.tcp_requests.load(), 1);
}

TEST(DnsStubResolver, AsyncForcedTcpResolvesThroughTcpPath) {
    resolver_stub_server server;
    server.on_tcp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("203.0.113.71", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    dns_resolver resolver(stub_config(server.port, milliseconds(500)), ctx);
    resolver.set_use_tcp(true);
    resolver.set_max_udp_retries(0);
    const auto outcome = ::test::run(ctx, resolver.async_query("asyncforcedtcp.example", dns_record::A), seconds(3));
    ASSERT_TRUE(outcome);
    ASSERT_EQ(outcome->answers.size(), 1u);
    EXPECT_EQ(outcome->answers[0].data, "203.0.113.71");
    EXPECT_EQ(server.udp_requests.load(), 0);
    EXPECT_EQ(server.tcp_requests.load(), 1);
}

TEST(DnsStubResolver, ResolvesRecordTypesThroughStub) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        const string name = question_name(query);
        const uint16_t qtype = question_type(query);
        byte_vector response;
        if (name == "a.example" && qtype == 1) {
            response = stub_response_header(query, 0x8180, 2);
            const byte_vector first = stub_a_answer("192.0.2.1");
            const byte_vector second = stub_a_answer("192.0.2.2");
            response.insert(response.end(), first.begin(), first.end());
            response.insert(response.end(), second.begin(), second.end());
        } else if (name == "alias.example" && qtype == 1) {
            response = stub_response_header(query, 0x8180, 1);
            const byte_vector cname = stub_cname_answer("a.example");
            response.insert(response.end(), cname.begin(), cname.end());
        } else if (name == "v6.example" && qtype == 28) {
            response = stub_response_header(query, 0x8180, 1);
            const byte_vector aaaa = stub_aaaa_answer("2001:db8::1");
            response.insert(response.end(), aaaa.begin(), aaaa.end());
        } else if (name == "dual.example" && qtype == 28) {
            response = stub_response_header(query, 0x8180, 1);
            const byte_vector aaaa = stub_aaaa_answer("2001:db8::5");
            response.insert(response.end(), aaaa.begin(), aaaa.end());
        } else if (name == "dual.example" && qtype == 1) {
            response = stub_response_header(query, 0x8180, 1);
            const byte_vector a = stub_a_answer("192.0.2.5");
            response.insert(response.end(), a.begin(), a.end());
        } else if (name == "cname.example" && qtype == 5) {
            response = stub_response_header(query, 0x8180, 1);
            const byte_vector cname = stub_cname_answer("target.example");
            response.insert(response.end(), cname.begin(), cname.end());
        } else if (name == "mx.example" && qtype == 15) {
            response = stub_response_header(query, 0x8180, 1);
            const byte_vector mx = stub_mx_answer(10, "mail.example");
            response.insert(response.end(), mx.begin(), mx.end());
        } else if (name == "txt.example" && qtype == 16) {
            response = stub_response_header(query, 0x8180, 1);
            const byte_vector txt = stub_txt_answer("v=spf1 -all");
            response.insert(response.end(), txt.begin(), txt.end());
        } else if (name == "_sip._tcp.example" && qtype == 33) {
            response = stub_response_header(query, 0x8180, 2);
            const byte_vector late = stub_srv_answer(20, 0, 8443, "late.example");
            const byte_vector early = stub_srv_answer(10, 0, 443, "early.example");
            response.insert(response.end(), late.begin(), late.end());
            response.insert(response.end(), early.begin(), early.end());
        } else if (name == "soa.example" && qtype == 6) {
            response = stub_response_header(query, 0x8180, 1);
            const byte_vector soa = stub_soa_answer("ns.example", "hostmaster.example", 42, 300);
            response.insert(response.end(), soa.begin(), soa.end());
        } else if (name == "33.2.0.192.in-addr.arpa" && qtype == 12) {
            response = stub_response_header(query, 0x8180, 1);
            const byte_vector ptr = stub_ptr_answer("host.example");
            response.insert(response.end(), ptr.begin(), ptr.end());
        } else {
            response = stub_response_header(query, 0x8183, 0);
        }
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    dns_resolver resolver(stub_config(server.port, milliseconds(400)), ctx);
    resolver.set_max_udp_retries(0);

    const auto a_records = resolver.resolve_a("a.example");
    ASSERT_EQ(a_records.size(), 2u);
    EXPECT_EQ(a_records[0], "192.0.2.1");
    EXPECT_EQ(a_records[1], "192.0.2.2");
    const auto alias = resolver.resolve_a("alias.example");
    ASSERT_EQ(alias.size(), 2u);
    const auto v6 = resolver.resolve_aaaa("v6.example");
    ASSERT_EQ(v6.size(), 1u);
    EXPECT_EQ(v6[0], "2001:db8::1");
    const auto cname = resolver.resolve_cname("cname.example");
    ASSERT_EQ(cname.size(), 1u);
    EXPECT_EQ(cname[0], "target.example");
    const auto mx = resolver.resolve_mx("mx.example");
    ASSERT_EQ(mx.size(), 1u);
    EXPECT_EQ(mx[0], "10 mail.example");
    const auto txt = resolver.resolve_txt("txt.example");
    ASSERT_EQ(txt.size(), 1u);
    EXPECT_EQ(txt[0], "v=spf1 -all");
    const auto srv = resolver.resolve_srv("_sip._tcp.example");
    ASSERT_EQ(srv.size(), 2u);
    const auto ordered = resolver.resolve_srv_ordered("_sip._tcp.example");
    ASSERT_EQ(ordered.size(), 2u);
    EXPECT_EQ(ordered[0].priority, 10);
    EXPECT_EQ(ordered[0].target, "early.example");
    EXPECT_EQ(ordered[1].priority, 20);
    const auto selected = resolver.select_srv("_sip._tcp.example");
    ASSERT_TRUE(selected.has_value());
    EXPECT_EQ(selected->port, 443);
    const auto soa = resolver.resolve_soa("soa.example");
    ASSERT_TRUE(soa.has_value());
    EXPECT_EQ(soa->mname, "ns.example");
    EXPECT_EQ(soa->serial, 42u);
    EXPECT_EQ(soa->minimum.count(), 300);
    EXPECT_EQ(resolver.reverse_query("192.0.2.33"), "host.example");
    EXPECT_THROW(static_cast<void>(resolver.reverse_query("bad-ip")), dns_exception);

    const auto dual = resolver.resolve_host("dual.example", ports(8443), false);
    ASSERT_EQ(dual.size(), 2u);
    EXPECT_TRUE(dual[0].is_ipv6());
    EXPECT_TRUE(dual[1].is_ipv4());
    EXPECT_EQ(dual[0].port().value(), 8443);
    const auto endpoints = resolver.resolve_endpoints("dual.example", "https", true);
    ASSERT_EQ(endpoints.size(), 2u);
    EXPECT_EQ(endpoints[0].port.value(), 443);
    EXPECT_THROW(static_cast<void>(resolver.resolve_endpoints("dual.example", "unknown-service")), dns_exception);
}

TEST(DnsStubResolver, ResolveAaaaFollowsCnameChain) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        if (question_name(query) == "alias.example" && question_type(query) == 28) {
            byte_vector response = stub_response_header(query, 0x8180, 1);
            const byte_vector cname = stub_cname_answer("target.example");
            response.insert(response.end(), cname.begin(), cname.end());
            return response;
        }
        if (question_name(query) == "target.example" && question_type(query) == 28) {
            byte_vector response = stub_response_header(query, 0x8180, 1);
            const byte_vector aaaa = stub_aaaa_answer("2001:db8::91");
            response.insert(response.end(), aaaa.begin(), aaaa.end());
            return response;
        }
        return stub_response_header(query, 0x8183, 0);
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    dns_resolver resolver(stub_config(server.port, milliseconds(400)), ctx);
    resolver.set_max_udp_retries(0);
    const auto records = resolver.resolve_aaaa("alias.example");
    ASSERT_EQ(records.size(), 1u);
    EXPECT_EQ(records[0], "2001:db8::91");
}

TEST(DnsStubResolver, ResolveStopsAfterFiveCnameHops) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        const string name = question_name(query);
        const uint16_t qtype = question_type(query);
        if (name == "c0.example") {
            return make_cname(query, "c0.example", "c1.example");
        }
        if (name == "c1.example") {
            return make_cname(query, "c1.example", "c2.example");
        }
        if (name == "c2.example") {
            return make_cname(query, "c2.example", "c3.example");
        }
        if (name == "c3.example") {
            return make_cname(query, "c3.example", "c4.example");
        }
        if (name == "c4.example") {
            return make_cname(query, "c4.example", "c5.example");
        }
        if (name == "c5.example" && qtype == 1) {
            return make_answer(query, "c5.example", "192.0.2.95");
        }
        if (name == "c5.example" && qtype == 28) {
            byte_vector response = stub_response_header(query, 0x8180, 1);
            const byte_vector aaaa = stub_aaaa_answer("2001:db8::95");
            response.insert(response.end(), aaaa.begin(), aaaa.end());
            return response;
        }
        return stub_response_header(query, 0x8183, 0);
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    dns_resolver resolver(stub_config(server.port, milliseconds(400)), ctx);
    resolver.set_max_udp_retries(0);
    EXPECT_TRUE(resolver.resolve_a("c0.example").empty());
    EXPECT_TRUE(resolver.resolve_aaaa("c0.example").empty());
}

TEST(DnsStubResolver, ResolveSoaReturnsNoneWithoutSoaAnswer) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.63");
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    dns_resolver resolver(stub_config(server.port, milliseconds(400)), ctx);
    resolver.set_max_udp_retries(0);
    EXPECT_FALSE(resolver.resolve_soa("no-soa.example").has_value());
}

TEST(DnsStubResolver, CachesEcsScopedResponses) {
    resolver_stub_server server;
    atomic<int> scope{0};
    server.on_udp = [&](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1, 0, 1);
        const byte_vector answer = stub_a_answer("192.0.2.60", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        byte_vector options;
        const byte_vector ecs{0x00, 0x01, 24, static_cast<byte_t>(scope.load()), 0xC0, 0x00, 0x02};
        const byte_vector ecs_option = svcb_param(edns::client_subnet, ecs);
        options.insert(options.end(), ecs_option.begin(), ecs_option.end());
        const byte_vector short_ecs = svcb_param(edns::client_subnet, byte_vector{0x00, 0x01, 24});
        options.insert(options.end(), short_ecs.begin(), short_ecs.end());
        const byte_vector other = svcb_param(edns::cookie, byte_vector());
        options.insert(options.end(), other.begin(), other.end());
        const byte_vector opt = stub_opt_record(0, options);
        response.insert(response.end(), opt.begin(), opt.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port);
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);

    const auto zero = resolver.query("ecs-zero.example", dns_record::A);
    ASSERT_TRUE(zero.is_success());
    EXPECT_EQ(server.udp_requests.load(), 1);
    const auto zero_cached = resolver.query("ecs-zero.example", dns_record::A);
    ASSERT_TRUE(zero_cached.is_success());
    EXPECT_EQ(server.udp_requests.load(), 1);

    dns_edns_option ecs_query;
    ecs_query.code = edns::client_subnet;
    ecs_query.data = byte_vector{0x00, 0x01, 24, 0x00, 0xC0, 0x00, 0x02};
    resolver.set_edns_options(vector<dns_edns_option>{ecs_query});
    scope.store(8);
    const auto scoped = resolver.query("ecs-scoped.example", dns_record::A);
    ASSERT_TRUE(scoped.is_success());
    EXPECT_EQ(server.udp_requests.load(), 2);
    const auto scoped_cached = resolver.query("ecs-scoped.example", dns_record::A);
    ASSERT_TRUE(scoped_cached.is_success());
    EXPECT_EQ(server.udp_requests.load(), 2);

    resolver.set_edns_options(vector<dns_edns_option>());
    scope.store(9);
    const auto unscoped = resolver.query("ecs-unscoped.example", dns_record::A);
    ASSERT_TRUE(unscoped.is_success());
    EXPECT_EQ(server.udp_requests.load(), 3);
    const auto unscoped_again = resolver.query("ecs-unscoped.example", dns_record::A);
    ASSERT_TRUE(unscoped_again.is_success());
    EXPECT_EQ(server.udp_requests.load(), 4);
}

TEST(DnsStubResolver, EcsOptionOfFourBytesRequiresScopedKey) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1, 0, 1);
        const byte_vector answer = stub_a_answer("192.0.2.64", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        const byte_vector option = svcb_param(edns::client_subnet, byte_vector{0x00, 0x01, 0x00, 0x01});
        const byte_vector opt = stub_opt_record(0, option);
        response.insert(response.end(), opt.begin(), opt.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    dns_resolver resolver(stub_config(server.port, milliseconds(400)), ctx);
    resolver.set_max_udp_retries(0);
    const auto first = resolver.query("ecs-four.example", dns_record::A);
    ASSERT_TRUE(first.is_success());
    const auto second = resolver.query("ecs-four.example", dns_record::A);
    ASSERT_TRUE(second.is_success());
    EXPECT_EQ(server.udp_requests.load(), 2);
}

TEST(DnsStubResolver, PrefetchPopulatesCache) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.61", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port);
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    resolver.prefetch("prefetch.example", dns_record::A);
    ASSERT_TRUE(wait_until([&]() { return resolver.cache_stats().inserts >= 1; }, seconds(3)));
    const auto result = resolver.query("prefetch.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.61");
    EXPECT_EQ(server.udp_requests.load(), 1);
}

TEST(DnsStubResolver, ServesStaleCacheWhenUpstreamFails) {
    resolver_stub_server server;
    atomic<bool> fail{false};
    server.on_udp = [&](const byte_vector& query) {
        if (fail.load()) {
            return byte_vector();
        }
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.62", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(100));
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    resolver.set_cache_ttl(seconds(1));
    resolver.set_serve_stale(seconds(30));
    const auto fresh = resolver.query("stale.example", dns_record::A);
    ASSERT_TRUE(fresh.is_success());
    EXPECT_FALSE(fresh.stale);
    fail.store(true);
    this_thread::sleep_for(milliseconds(1100));
    const auto stale = resolver.query("stale.example", dns_record::A);
    ASSERT_TRUE(stale.is_success());
    EXPECT_TRUE(stale.stale);
    ASSERT_EQ(stale.answers.size(), 1u);
    EXPECT_EQ(stale.answers[0].data, "192.0.2.62");
    EXPECT_EQ(resolver.cache_stats().stale_hits, 1u);
}

TEST(DnsStubResolver, BatchQueryAggregatesSuccessAndFailure) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        if (question_name(query) == "slow.example") {
            return byte_vector();
        }
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.99", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    dns_resolver resolver(stub_config(server.port, milliseconds(100)), ctx);
    resolver.set_max_udp_retries(0);
    const vector<string> empty_domains;
    EXPECT_TRUE(resolver.batch_query(empty_domains).empty());
    dns_resolver unbound;
    EXPECT_THROW(static_cast<void>(unbound.batch_query(vector<string>{"a.example"})), dns_exception);

    const vector<string> domains{"ok.example", "slow.example", "ok2.example"};
    const auto results = resolver.batch_query(domains, dns_record::A);
    ASSERT_EQ(results.size(), 3u);
    EXPECT_TRUE(results[0].is_success());
    EXPECT_EQ(results[0].answers[0].data, "192.0.2.99");
    EXPECT_FALSE(results[1].is_success());
    EXPECT_EQ(results[1].response_code, dns_response::server_failure);
    EXPECT_TRUE(results[2].is_success());
}

TEST(DnsStubResolver, LocalhostAndUnboundErrors) {
    dns_resolver resolver;
    EXPECT_THROW(static_cast<void>(resolver.query("", dns_record::A)), dns_exception);
    EXPECT_THROW(static_cast<void>(resolver.query("example.com", dns_record::A)), dns_exception);
    const auto local = resolver.query("LOCALHOST.", dns_record::A);
    ASSERT_EQ(local.answers.size(), 1u);
    EXPECT_EQ(local.answers[0].data, "127.0.0.1");
    EXPECT_TRUE(local.authoritative);
    const auto local6 = resolver.query("sub.localhost", dns_record::AAAA);
    ASSERT_EQ(local6.answers.size(), 1u);
    EXPECT_EQ(local6.answers[0].data, "::1");
    EXPECT_THROW(static_cast<void>(resolver.query("missing.example", dns_record::A)), dns_exception);
    EXPECT_TRUE(resolver.resolve_host("missing.example").empty());
    EXPECT_THROW(dns_resolver::reverse_name(""), dns_exception);
}

TEST(DnsStubResolver, UnboundResolverWithFailoverServersThrows) {
    dns_resolver resolver;
    dns_resolver::config cfg;
    cfg.server = "192.0.2.1";
    cfg.servers = {"192.0.2.2"};
    resolver.set_config(cfg);
    EXPECT_THROW(static_cast<void>(resolver.query("failover-unbound.example", dns_record::A)), dns_exception);
}

TEST(DnsStubResolver, SearchCandidatesNdotsBoundary) {
    const path hosts_path = path::current_path() / unique_test_name("dns_resolver_ndots.txt").view();
    static_cast<void>(filesystem::remove(hosts_path));
    ASSERT_TRUE(filesystem::create_and_write(hosts_path, "10.7.7.2 boundary.example.search\n"));
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("10.7.7.1", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.use_hosts = true;
    cfg.hosts_file = hosts_path;
    cfg.search_domains = {"search"};
    cfg.ndots = 1;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("boundary.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_FALSE(result.answers.empty());
    EXPECT_EQ(result.answers[0].data, "10.7.7.1");
    static_cast<void>(filesystem::remove(hosts_path));
}

TEST(DnsStubResolver, HostsSearchCandidatesAndSortlist) {
    const path hosts_path = path::current_path() / unique_test_name("dns_resolver_hosts_features.txt").view();
    filesystem::remove(hosts_path);
    ASSERT_TRUE(filesystem::create_and_write(hosts_path, "# comment\n"
                                                         "10.0.0.1 test.example.com\n"
                                                         "10.0.0.2 test\n"
                                                         "10.0.0.3 sub.other.example\n"
                                                         "10.0.0.4 duplicate.example\n"
                                                         "10.0.0.4 duplicate.example\n"
                                                         "2001:db8::7 v6host.example\n"
                                                         "not-an-ip ignored.example\n"
                                                         "\n"));
    reactor ctx;
    auto cfg = stub_config(1, milliseconds(300));
    cfg.use_hosts = true;
    cfg.hosts_file = hosts_path;
    cfg.server = "192.0.2.1";
    cfg.search_domains = {"example.com", "other.example"};
    cfg.ndots = 1;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto searched = resolver.query("test");
    ASSERT_FALSE(searched.answers.empty());
    EXPECT_EQ(searched.answers[0].data, "10.0.0.2");
    const auto other = resolver.query("sub");
    ASSERT_FALSE(other.answers.empty());
    EXPECT_EQ(other.answers[0].data, "10.0.0.3");
    const auto v6 = resolver.query("v6host.example", dns_record::AAAA);
    ASSERT_FALSE(v6.answers.empty());
    EXPECT_EQ(v6.answers[0].data, "2001:db8::7");
    const auto dedup = resolver.query("duplicate.example", dns_record::A);
    ASSERT_EQ(dedup.answers.size(), 1u);
    EXPECT_EQ(dedup.answers[0].data, "10.0.0.4");

    const path sort_hosts = path::current_path() / unique_test_name("dns_resolver_hosts_sortlist.txt").view();
    filesystem::remove(sort_hosts);
    ASSERT_TRUE(filesystem::create_and_write(sort_hosts, "10.1.1.1 sorted.example\n"
                                                         "192.168.2.2 sorted.example\n"
                                                         "2001:db8::9 sorted.example\n"));
    auto sort_cfg = stub_config(1, milliseconds(300));
    sort_cfg.use_hosts = true;
    sort_cfg.hosts_file = sort_hosts;
    sort_cfg.server = "192.0.2.1";
    dns_resolver sort_resolver(sort_cfg, ctx);
    dns_system_config system_config;
    system_config.nameservers = {"192.0.2.1"};
    system_config.timeout = milliseconds(250);
    system_config.rotate = true;
    system_config.sortlist = dns_system_config::parse_sortlist("192.168.0.0/16 10.0.0.0/8 2001:db8::/32");
    sort_resolver.set_system_config(system_config);
    EXPECT_EQ(sort_resolver.timeout().count(), 250);
    const auto sorted = sort_resolver.resolve_host("sorted.example", ports(443), false);
    ASSERT_EQ(sorted.size(), 3u);
    EXPECT_TRUE(sorted[0].is_ipv6());
    EXPECT_EQ(sorted[0].to_string(), "[2001:db8::9]:443");
    EXPECT_EQ(sorted[1].to_string(), "192.168.2.2:443");
    EXPECT_EQ(sorted[2].to_string(), "10.1.1.1:443");
    EXPECT_FALSE(sort_resolver.reload_system_config());
    filesystem::remove(hosts_path);
    filesystem::remove(sort_hosts);
}

TEST(DnsStubResolver, ConnectEndpointsAndHost) {
    const vector<ip_address> empty;
    EXPECT_EQ(dns_resolver::connect_endpoints(empty, milliseconds(50)), nullptr);
    tcp_acceptor listener;
    const auto listen_bind = ip_address::parse("127.0.0.1", ports{0});
    ASSERT_TRUE(listen_bind);
    listener.open(*listen_bind, 4);
    const auto listener_endpoint = listener.local_endpoint();
    ASSERT_TRUE(listener_endpoint);
    const auto up = listener_endpoint->port().value();
    const auto closed = ip_address::parse("127.0.0.1", ports{1});
    ASSERT_TRUE(closed);
    vector<ip_address> endpoints;
    endpoints.push_back(*closed);
    endpoints.push_back(*listener_endpoint);
    auto connected = dns_resolver::connect_endpoints(endpoints, milliseconds(5000), milliseconds(10));
    ASSERT_NE(connected, nullptr);
    EXPECT_TRUE(connected->is_open());
    connected->close();

    const path hosts_path = path::current_path() / unique_test_name("dns_resolver_hosts_connect.txt").view();
    filesystem::remove(hosts_path);
    ASSERT_TRUE(filesystem::create_and_write(hosts_path, "127.0.0.1 connect.example\n"));
    reactor ctx;
    auto cfg = stub_config(1, milliseconds(300));
    cfg.use_hosts = true;
    cfg.hosts_file = hosts_path;
    cfg.server = "192.0.2.1";
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    auto via_host = resolver.connect_host("connect.example", to_string(up).view(), milliseconds(5000), false);
    ASSERT_NE(via_host, nullptr);
    EXPECT_TRUE(via_host->is_open());
    via_host->close();
    filesystem::remove(hosts_path);
}


TEST(DnsDohResolver, Http1ContentLengthAndChunkedResponses) {
    dns_tls_server server;
    atomic<int> posts{0};
    server.on_http = [&](const string& request) {
        if (request.starts_with("POST /dns-query HTTP/1.1")) {
            posts.fetch_add(1);
        }
        const byte_vector query = stub_http_body_query(request);
        if (query.empty()) {
            return string();
        }
        const bool chunked = question_name(query) == "chunked.example";
        return stub_http_dns_response(query, "plain", chunked);
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    if (running_on_valgrind()) {
        cfg.timeout = milliseconds(15000);
    }
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto plain = resolver.query("doh.example", dns_record::A);
    ASSERT_TRUE(plain.is_success());
    ASSERT_EQ(plain.answers.size(), 1u);
    EXPECT_EQ(plain.answers[0].data, "192.0.2.44");
    const auto chunked = resolver.query("chunked.example", dns_record::A);
    ASSERT_TRUE(chunked.is_success());
    ASSERT_EQ(chunked.answers.size(), 1u);
    EXPECT_EQ(chunked.answers[0].data, "192.0.2.44");
    EXPECT_EQ(posts.load(), 2);
    EXPECT_EQ(server.requests.load(), 2);
    EXPECT_EQ(server.accepts.load(), 2);
}

TEST(DnsDohResolver, Http2FallbackReusesTlsConnection) {
    dns_tls_server server;
    atomic<int> posts{0};
    server.on_http = [&](const string& request) {
        if (request.starts_with("POST /dns-query HTTP/1.1")) {
            posts.fetch_add(1);
        }
        const byte_vector query = stub_http_body_query(request);
        if (query.empty()) {
            return string();
        }
        return stub_http_dns_response(query, "plain", false);
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.doh_http2 = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("doh-fallback.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.44");
    EXPECT_EQ(posts.load(), 1);
    EXPECT_EQ(server.requests.load(), 1);
    EXPECT_EQ(server.accepts.load(), 1);
}

TEST(DnsDohResolver, Http2ResolvesAndReusesConnection) {
    dns_tls_server server;
    server.on_h2 = [](ssl_socket& socket, const byte_vector& query, const uint32_t stream_id,
                      http::hpack_encoder& encoder) {
        byte_vector frames = h2_doh_response(encoder, stream_id, h2_answer_body(query, "192.0.2.77"));
        h2_append(frames, h2_frame(http::http2_frame_type::ping, http::http2_flag::none, 0, byte_vector(8, 0x5A)));
        h2_append(frames, h2_frame(http::http2_frame_type::settings, http::http2_flag::ack, 0));
        h2_send(socket, frames);
    };
    ASSERT_TRUE(server.start(true, true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.doh_http2 = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto first = resolver.query("h2one.example", dns_record::A);
    ASSERT_TRUE(first.is_success());
    ASSERT_EQ(first.answers.size(), 1u);
    EXPECT_EQ(first.answers[0].data, "192.0.2.77");
    const auto second = resolver.query("h2two.example", dns_record::A);
    ASSERT_TRUE(second.is_success());
    ASSERT_EQ(second.answers.size(), 1u);
    EXPECT_EQ(second.answers[0].data, "192.0.2.77");
    EXPECT_EQ(server.accepts.load(), 1);
    EXPECT_EQ(server.requests.load(), 2);
    EXPECT_TRUE(wait_until([&]() { return server.h2_settings_acks.load() >= 1; }));
}

TEST(DnsDohResolver, Http2ControlFrameBoundaries) {
    dns_tls_server server;
    server.on_h2 = [](ssl_socket& socket, const byte_vector& query, const uint32_t stream_id,
                      http::hpack_encoder& encoder) {
        const byte_vector body = h2_answer_body(query, "192.0.2.78");
        vector<http::hpack_header_field> fields;
        fields.push_back({":status", "200"});
        fields.push_back({"content-length", to_string(body.size())});
        byte_vector frames = h2_headers_frame(encoder, stream_id, fields, false);
        h2_append(frames, h2_data_bytes(stream_id, byte_vector(), false));
        h2_append(frames, h2_frame(http::http2_frame_type::ping, http::http2_flag::none, 0, byte_vector(8, 0x11)));
        h2_append(frames, h2_frame(http::http2_frame_type::push_promise, http::http2_flag::none, stream_id,
                                   byte_vector{0x00, 0x00, 0x00, 0x02}));
        h2_append(frames, h2_frame(http::http2_frame_type::push_promise, http::http2_flag::none, stream_id,
                                   byte_vector{0x00, 0x00, 0x00}));
        h2_append(frames, h2_frame(http::http2_frame_type::settings, http::http2_flag::ack, 0));
        h2_append(frames,
                  h2_frame(http::http2_frame_type::window_update, http::http2_flag::none, 99, byte_vector(4, 0x00)));
        h2_append(frames, h2_frame(http::http2_frame_type::window_update, http::http2_flag::none, stream_id,
                                   byte_vector(4, 0x00)));
        h2_append(frames, h2_data_bytes(stream_id, body, true));
        h2_send(socket, frames);
    };
    ASSERT_TRUE(server.start(true, true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.doh_http2 = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("h2control.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.78");
    EXPECT_TRUE(wait_until([&]() {
        return server.h2_ping_acks.load() >= 1 && server.h2_rst_streams.load() >= 1 &&
               server.h2_window_updates.load() >= 2;
    }));
    this_thread::sleep_for(milliseconds(50));
    EXPECT_EQ(server.h2_ping_acks.load(), 1);
    EXPECT_EQ(server.h2_ping_ack_payload.load(), 0x1111111111111111ULL);
    EXPECT_EQ(server.h2_rst_streams.load(), 1);
    EXPECT_EQ(server.h2_window_updates.load(), 2);
}

TEST(DnsDohResolver, Http2ContinuationHeaderBlocks) {
    dns_tls_server server;
    server.on_h2 = [](ssl_socket& socket, const byte_vector& query, const uint32_t stream_id,
                      http::hpack_encoder& encoder) {
        const byte_vector body = h2_answer_body(query, "192.0.2.79");
        vector<http::hpack_header_field> fields;
        fields.push_back({":status", "200"});
        fields.push_back({"content-type", "application/dns-message"});
        fields.push_back({"content-length", to_string(body.size())});
        const byte_vector block = encoder.encode(fields);
        const size_t first = block.size() / 3;
        const size_t second = (block.size() * 2) / 3;
        byte_vector frames = h2_headers_bytes(byte_vector(block.begin(), block.begin() + static_cast<ptrdiff_t>(first)),
                                              stream_id, false, false);
        h2_append(frames, h2_continuation_bytes(byte_vector(block.begin() + static_cast<ptrdiff_t>(first),
                                                            block.begin() + static_cast<ptrdiff_t>(second)),
                                                stream_id, false));
        h2_append(frames,
                  h2_continuation_bytes(byte_vector(block.begin() + static_cast<ptrdiff_t>(second), block.end()),
                                        stream_id, true));
        h2_append(frames, h2_data_bytes(stream_id, body, true));
        h2_send(socket, frames);
    };
    ASSERT_TRUE(server.start(true, true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.doh_http2 = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("h2continuation.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.79");
}

TEST(DnsDohResolver, Http2ServerSettingsAndMissingContentLength) {
    dns_tls_server server;
    server.on_h2 = [](ssl_socket& socket, const byte_vector& query, const uint32_t stream_id,
                      http::hpack_encoder& encoder) {
        h2_send(socket, h2_doh_response(encoder, stream_id, h2_answer_body(query, "192.0.2.80"), 200, false));
    };
    ASSERT_TRUE(server.start(true, true));
    reactor ctx;
    auto cfg = doh_config(1);
    cfg.doh_url = "https://doh.example:" + to_string(server.port);
    cfg.doh_server = "127.0.0.1";
    cfg.doh_tls_name = "doh.test";
    cfg.doh_http2 = true;
    cfg.tcp_fastopen = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("h2settings.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.80");
}

TEST(DnsDohResolver, Http2VerifyFailureIsRejected) {
    dns_tls_server server;
    server.on_h2 = [](ssl_socket& socket, const byte_vector& query, const uint32_t stream_id,
                      http::hpack_encoder& encoder) {
        h2_send(socket, h2_doh_response(encoder, stream_id, h2_answer_body(query)));
    };
    ASSERT_TRUE(server.start(true, true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.doh_http2 = true;
    cfg.doh_verify = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    EXPECT_THROW(static_cast<void>(resolver.query("h2verify.example", dns_record::A)), dns_exception);
}

TEST(DnsDohResolver, Http2ConnectFailureIsReported) {
    reactor ctx;
    auto cfg = doh_config(1);
    cfg.doh_http2 = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    EXPECT_THROW(static_cast<void>(resolver.query("h2refused.example", dns_record::A)), socket_exception);
}

TEST(DnsDohResolver, Http2RequireDnssecChecksAuthenticatedData) {
    dns_tls_server server;
    atomic<bool> include_ad{true};
    server.on_h2 = [&](ssl_socket& socket, const byte_vector& query, const uint32_t stream_id,
                       http::hpack_encoder& encoder) {
        const byte_vector body = h2_answer_body(query, "192.0.2.81", include_ad.load() ? 0x81A0 : 0x8180);
        h2_send(socket, h2_doh_response(encoder, stream_id, body));
    };
    ASSERT_TRUE(server.start(true, true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.doh_http2 = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_require_dnssec(true);
    resolver.set_max_udp_retries(0);
    const auto authenticated = resolver.query("h2ad.example", dns_record::A);
    ASSERT_TRUE(authenticated.is_success());
    EXPECT_TRUE(authenticated.authenticated_data);
    include_ad.store(false);
    EXPECT_THROW(static_cast<void>(resolver.query("h2plain.example", dns_record::A)), dns_exception);
}

TEST(DnsDohResolver, Http2RejectsInvalidResponses) {
    dns_tls_server server;
    atomic<int> stage{0};
    server.on_h2 = [&](ssl_socket& socket, const byte_vector& query, const uint32_t stream_id,
                       http::hpack_encoder& encoder) {
        const byte_vector body = h2_answer_body(query);
        vector<http::hpack_header_field> fields;
        byte_vector frames;
        switch (stage.load()) {
            case 0:
                frames = h2_doh_response(encoder, stream_id, body, 500);
                break;
            case 1:
                frames = h2_doh_response(encoder, stream_id, body, 999);
                break;
            case 2:
                fields.push_back({":status", "1000"});
                frames = h2_headers_frame(encoder, stream_id, fields, false);
                h2_append(frames, h2_data_bytes(stream_id, body, true));
                break;
            case 3:
                fields.push_back({":status", "200"});
                fields.push_back({"content-length", "abc"});
                frames = h2_headers_frame(encoder, stream_id, fields, false);
                h2_append(frames, h2_data_bytes(stream_id, body, true));
                break;
            case 4:
                frames = h2_headers_bytes(byte_vector{0xFF}, stream_id, false, true);
                break;
            case 5:
                frames = h2_headers_bytes(byte_vector(), stream_id, true, true);
                break;
            case 6:
                frames = h2_raw_frame(static_cast<uint8_t>(http::http2_frame_type::headers),
                                      static_cast<uint8_t>(http::http2_flag::padded), stream_id, byte_vector{5});
                break;
            case 7:
                fields.push_back({":status", "200"});
                frames = h2_headers_frame(encoder, stream_id, fields, false);
                h2_append(frames,
                          h2_raw_frame(static_cast<uint8_t>(http::http2_frame_type::data),
                                       static_cast<uint8_t>(http::http2_flag::padded), stream_id, byte_vector{5}));
                break;
            case 8:
                frames = h2_raw_frame(0, 0, 0, byte_vector(20000, 0x00));
                break;
            case 9:
                fields.push_back({":status", "200"});
                fields.push_back({"content-length", "10"});
                frames = h2_headers_frame(encoder, stream_id, fields, true);
                break;
            case 10:
                fields.push_back({":status", "200"});
                frames = h2_headers_frame(encoder, stream_id, fields, false);
                h2_append(frames, h2_frame(http::http2_frame_type::rst_stream, http::http2_flag::none, stream_id,
                                           byte_vector(4, 0x00)));
                break;
            case 11:
                frames = h2_frame(http::http2_frame_type::goaway, http::http2_flag::none, 0, byte_vector(8, 0x00));
                break;
            case 12:
                fields.push_back({":status", "200"});
                fields.push_back({"content-length", "0"});
                frames = h2_headers_frame(encoder, stream_id, fields, true);
                break;
            case 13:
                fields.push_back({":status", "200"});
                fields.push_back({"content-length", "0"});
                frames = h2_headers_frame(encoder, stream_id, fields, false);
                h2_append(frames, h2_data_bytes(stream_id, body, true));
                break;
            case 14:
                frames = h2_doh_response(encoder, stream_id, body, 100);
                break;
            default:
                frames = h2_doh_response(encoder, stream_id, body, 200, false);
                break;
        }
        h2_send(socket, frames);
    };
    ASSERT_TRUE(server.start(true, true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.doh_http2 = true;
    cfg.health.max_failures = 0;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);

    const auto expect_failure = [&](const int value, const string_view domain, const string_view fragment) {
        stage.store(value);
        const string message = expect_dns_failure(resolver, domain);
        EXPECT_TRUE(message.contains(fragment)) << "stage " << value << ": " << message.view().data();
    };
    expect_failure(0, "h2-500.example", "non-200");
    expect_failure(1, "h2-999.example", "non-200");
    expect_failure(2, "h2-1000.example", "Invalid HTTP/2 status");
    expect_failure(3, "h2-badlength.example", "Invalid HTTP/2 content-length");
    expect_failure(4, "h2-badhpack.example", "HTTP/2 HPACK decoding failed");
    expect_failure(5, "h2-empty.example", "non-200");
    expect_failure(6, "h2-badheaders.example", "Invalid HTTP/2 HEADERS payload");
    expect_failure(7, "h2-baddata.example", "Invalid HTTP/2 DATA payload");
    expect_failure(8, "h2-badframe.example", "HTTP/2 frame decoding failed");
    expect_failure(9, "h2-mismatch.example", "HTTP/2 content-length mismatch");
    expect_failure(10, "h2-reset.example", "HTTP/2 stream reset");
    expect_failure(11, "h2-goaway.example", "HTTP/2 connection closed by peer");
    expect_failure(12, "h2-zero-length.example", "Response too short");
    expect_failure(13, "h2-zero-mismatch.example", "HTTP/2 content-length mismatch");
    expect_failure(14, "h2-100.example", "non-200");
    stage.store(15);
    const auto result = resolver.query("h2-ok.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.77");
}

TEST(DnsDohResolver, RequireDnssecChecksAuthenticatedData) {
    dns_tls_server server;
    atomic<bool> include_ad{true};
    server.on_http = [&](const string& request) {
        const byte_vector query = stub_http_body_query(request);
        if (query.empty()) {
            return string();
        }
        return stub_http_dns_response(query, include_ad.load() ? "ad" : "plain", false);
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    dns_resolver resolver(cfg, ctx);
    resolver.set_require_dnssec(true);
    resolver.set_max_udp_retries(0);
    const auto authenticated = resolver.query("ad.example", dns_record::A);
    ASSERT_TRUE(authenticated.is_success());
    EXPECT_TRUE(authenticated.authenticated_data);
    include_ad.store(false);
    EXPECT_THROW(static_cast<void>(resolver.query("admissing.example", dns_record::A)), dns_exception);
}

TEST(DnsDohResolver, RejectsInvalidUrlsAndHttpErrors) {
    reactor ctx;
    {
        dns_resolver::config cfg = doh_config(443);
        cfg.doh_url = "http://127.0.0.1:443/dns-query";
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        EXPECT_THROW(static_cast<void>(resolver.query("badurl.example", dns_record::A)), dns_exception);
    }
    {
        dns_resolver::config cfg = doh_config(443, "doh.example");
        cfg.doh_server.clear();
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        EXPECT_THROW(static_cast<void>(resolver.query("badhost.example", dns_record::A)), dns_exception);
    }
    {
        dns_resolver::config cfg = doh_config(1);
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        EXPECT_THROW(static_cast<void>(resolver.query("refused.example", dns_record::A)), dns_exception);
    }
    dns_tls_server server;
    atomic<int> stage{0};
    server.on_http = [&](const string& request) {
        const byte_vector query = stub_http_body_query(request);
        if (query.empty()) {
            return string();
        }
        if (stage.load() == 0) {
            return string("HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\n\r\n");
        }
        if (stage.load() == 1) {
            return string("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\nabc\r\n0\r\n\r\n");
        }
        return string("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
    };
    ASSERT_TRUE(server.start(true));
    dns_resolver resolver(doh_config(server.port), ctx);
    resolver.set_max_udp_retries(0);
    EXPECT_THROW(static_cast<void>(resolver.query("http500.example", dns_record::A)), dns_exception);
    stage.store(1);
    EXPECT_THROW(static_cast<void>(resolver.query("chunkbad.example", dns_record::A)), dns_exception);
    stage.store(2);
    EXPECT_THROW(static_cast<void>(resolver.query("emptybody.example", dns_record::A)), dns_exception);
    EXPECT_EQ(server.requests.load(), 3);
}

TEST(DnsDohResolver, AsyncHttp2ResolvesAndReusesConnection) {
    dns_tls_server server;
    server.on_h2 = [](ssl_socket& socket, const byte_vector& query, const uint32_t stream_id,
                      http::hpack_encoder& encoder) {
        h2_send(socket, h2_doh_response(encoder, stream_id, h2_answer_body(query, "192.0.2.82")));
    };
    ASSERT_TRUE(server.start(true, true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.doh_http2 = true;
    dns_resolver resolver(cfg, ctx);
    const auto first = ::test::run(ctx, resolver.async_query("async-h2-one.example", dns_record::A), seconds(4));
    ASSERT_TRUE(first);
    ASSERT_EQ(first->answers.size(), 1u);
    EXPECT_EQ(first->answers[0].data, "192.0.2.82");
    const auto second = ::test::run(ctx, resolver.async_query("async-h2-two.example", dns_record::A), seconds(4));
    ASSERT_TRUE(second);
    ASSERT_EQ(second->answers.size(), 1u);
    EXPECT_EQ(second->answers[0].data, "192.0.2.82");
    EXPECT_EQ(server.accepts.load(), 1);
    EXPECT_EQ(server.requests.load(), 2);
}

TEST(DnsDohResolver, AsyncHttp2FailureReconnects) {
    dns_tls_server server;
    atomic<bool> fail{true};
    server.on_h2 = [&](ssl_socket& socket, const byte_vector& query, const uint32_t stream_id,
                       http::hpack_encoder& encoder) {
        if (fail.load()) {
            h2_send(socket, h2_frame(http::http2_frame_type::goaway, http::http2_flag::none, 0, byte_vector(8, 0x00)));
            return;
        }
        h2_send(socket, h2_doh_response(encoder, stream_id, h2_answer_body(query, "192.0.2.83")));
    };
    ASSERT_TRUE(server.start(true, true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.doh_http2 = true;
    dns_resolver resolver(cfg, ctx);
    const auto failed = ::test::run(ctx, resolver.async_query("async-h2-fail.example", dns_record::A), seconds(4));
    EXPECT_FALSE(failed);
    fail.store(false);
    const auto recovered =
            ::test::run(ctx, resolver.async_query("async-h2-recover.example", dns_record::A), seconds(4));
    ASSERT_TRUE(recovered);
    ASSERT_EQ(recovered->answers.size(), 1u);
    EXPECT_EQ(recovered->answers[0].data, "192.0.2.83");
}

TEST(DnsDohResolver, AsyncHttp2PooledFailureReconnects) {
    dns_tls_server server;
    atomic<bool> fail_next{false};
    server.on_h2 = [&](ssl_socket& socket, const byte_vector& query, const uint32_t stream_id,
                       http::hpack_encoder& encoder) {
        if (fail_next.exchange(false)) {
            h2_send(socket, h2_frame(http::http2_frame_type::goaway, http::http2_flag::none, 0, byte_vector(8, 0x00)));
            return;
        }
        h2_send(socket, h2_doh_response(encoder, stream_id, h2_answer_body(query, "192.0.2.84")));
    };
    ASSERT_TRUE(server.start(true, true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.doh_http2 = true;
    dns_resolver resolver(cfg, ctx);
    const auto first = ::test::run(ctx, resolver.async_query("async-pool-one.example", dns_record::A), seconds(4));
    ASSERT_TRUE(first);
    fail_next.store(true);
    const auto second = ::test::run(ctx, resolver.async_query("async-pool-two.example", dns_record::A), seconds(4));
    ASSERT_TRUE(second);
    ASSERT_EQ(second->answers.size(), 1u);
    EXPECT_EQ(second->answers[0].data, "192.0.2.84");
    EXPECT_GE(server.requests.load(), 3);
}

TEST(DnsDohResolver, AsyncHttp1ChunkedAndLengthEdges) {
    dns_tls_server server;
    atomic<int> stage{0};
    server.on_http = [&](const string& request) {
        const byte_vector query = stub_http_body_query(request);
        if (query.empty()) {
            return string();
        }
        byte_vector dns = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.86", 60);
        dns.insert(dns.end(), answer.begin(), answer.end());
        const string body(reinterpret_cast<const char*>(dns.data()), dns.size());
        const string head = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
        const auto chunked = [&](const bool upper) {
            const size_t sizes[5] = {1, 9, 10, 15, 16};
            string out;
            size_t position = 0;
            for (const size_t size: sizes) {
                const string piece = body.substr(position, size);
                string hex = stub_hex_lower(piece.size());
                if (upper) {
                    hex.uppercase();
                }
                out += hex + "\r\n" + piece + "\r\n";
                position += size;
            }
            const string tail = body.substr(position, body.size() - position);
            out += stub_hex_lower(tail.size()) + "\r\n" + tail + "\r\n0\r\n\r\n";
            return out;
        };
        switch (stage.load()) {
            case 0:
                return head + chunked(false);
            case 1:
                return head + chunked(true);
            case 2:
                return head + stub_hex_lower(body.size()) + ";ext=1\r\n" + body + "\r\n0\r\n\r\n";
            case 3:
                return head + "abc";
            case 4:
                return head + "ff\r\nabc";
            case 5:
                return head + "1\r\nA";
            case 6:
                return string("garbage");
            case 7:
                return string("HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\n\r\n");
            case 8:
                return string("HTTP/1.1 200 OK\r\nContent-Length: abc\r\n\r\n");
            case 9:
                return string("HTTP/1.1 200 OK\r\nContent-Length: 999999\r\n\r\n") + body;
            case 10:
                return string("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            case 12:
                return string("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n") + body;
            case 13:
                return string("HTTP/1.1 200 OK\r\nContent-Length: 99999999999999999999999999999999999999\r\n\r\n") +
                       body;
            case 14:
                return string("HTTP/1.1 200 OK\r\nContent-Length:  ") + to_string(body.size()) + "  \r\n\r\n" + body;
            default:
                return string("HTTP/1.1 200 OK\r\nContent-Length: ") + to_string(body.size()) + "\r\n\r\n" + body;
        }
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.health.max_failures = 0;
    dns_resolver resolver(cfg, ctx);
    for (int stage_index = 0; stage_index < 15; ++stage_index) {
        stage.store(stage_index);
        const string name = "async-http1-" + to_string(stage_index) + ".example";
        const auto outcome = ::test::run(ctx, resolver.async_query(name, dns_record::A), seconds(3));
        if (stage_index == 0 || stage_index == 1 || stage_index == 2 || stage_index == 11 || stage_index == 14) {
            ASSERT_TRUE(outcome) << "stage " << stage_index << ": " << outcome.error().message().data();
            ASSERT_EQ(outcome->answers.size(), 1u);
            EXPECT_EQ(outcome->answers[0].data, "192.0.2.86");
        } else {
            EXPECT_FALSE(outcome);
            EXPECT_EQ(outcome.error().value(), static_cast<int>(network_errc::parse_error)) << "stage " << stage_index;
            EXPECT_EQ(string(outcome.error().category().name()), "network") << "stage " << stage_index;
        }
    }
    EXPECT_EQ(server.requests.load(), 15);
}

TEST(DnsDotResolver, AsyncQueriesReuseTlsConnection) {
    dns_tls_server server;
    server.on_dns = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.85", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start(false));
    auto cfg = stub_config(1, milliseconds(700));
    cfg.server = "127.0.0.1";
    cfg.port = ports{1};
    cfg.use_tls = true;
    cfg.verify_tls = false;
    cfg.dot_port = ports{server.port};
    reactor ctx;
    dns_resolver resolver(cfg, ctx, false);
    const auto first = ::test::run(ctx, resolver.async_query("async-dot-one.example", dns_record::A), seconds(4));
    ASSERT_TRUE(first) << first.error().value() << ": " << first.error().message().data();
    ASSERT_EQ(first->answers.size(), 1u);
    EXPECT_EQ(first->answers[0].data, "192.0.2.85");
    const auto second = ::test::run(ctx, resolver.async_query("async-dot-two.example", dns_record::A), seconds(4));
    ASSERT_TRUE(second);
    ASSERT_EQ(second->answers.size(), 1u);
    EXPECT_EQ(second->answers[0].data, "192.0.2.85");
    EXPECT_EQ(server.accepts.load(), 1);
    EXPECT_EQ(server.requests.load(), 2);
}

TEST(DnsDotResolver, SyncQueriesUseTlsAndReuseConnection) {
    dns_tls_server server;
    server.on_dns = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.88", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start(false));
    auto cfg = stub_config(1, milliseconds(700));
    cfg.server = "127.0.0.1";
    cfg.port = ports{1};
    cfg.use_tls = true;
    cfg.verify_tls = false;
    cfg.dot_port = ports{server.port};
    reactor ctx;
    dns_resolver resolver(cfg, ctx, false);
    resolver.set_max_udp_retries(0);
    const auto first = resolver.query("dot1.example", dns_record::A);
    ASSERT_TRUE(first.is_success());
    ASSERT_EQ(first.answers.size(), 1u);
    EXPECT_EQ(first.answers[0].data, "192.0.2.88");
    const auto second = resolver.query("dot2.example", dns_record::A);
    ASSERT_TRUE(second.is_success());
    EXPECT_EQ(second.answers[0].data, "192.0.2.88");
    EXPECT_EQ(server.requests.load(), 2);
    EXPECT_EQ(server.accepts.load(), 1);
}

TEST(DnsDotResolver, VerifyFailureIsReportedAsNetworkError) {
    dns_tls_server server;
    server.on_dns = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.88", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start(false));
    auto cfg = stub_config(1, milliseconds(500));
    cfg.server = "127.0.0.1";
    cfg.port = ports{1};
    cfg.use_tls = true;
    cfg.verify_tls = true;
    cfg.dot_port = ports{server.port};
    reactor ctx;
    dns_resolver resolver(cfg, ctx, false);
    resolver.set_max_udp_retries(0);
    EXPECT_THROW(static_cast<void>(resolver.query("dotverify.example", dns_record::A)), dns_exception);
}

TEST(DnsResponseFuzz, TruncationAndMutationNeverCrash) {
    byte_vector response;
    const auto header = make_header(0x4242, 0x8180, 1, 1, 0, 0);
    response.insert(response.end(), header.begin(), header.end());
    append_question(response, "fuzz.example", 1);
    append_a_record(response, "fuzz.example", 60, "203.0.113.99");

    for (size_t cut = 0; cut <= response.size(); ++cut) {
        try {
            static_cast<void>(
                    dns_resolver::parse_response(byte_vector(response.begin(), response.begin() + cut), 0x4242));
        } catch (...) {
        }
    }
    for (size_t index = 0; index < response.size(); ++index) {
        byte_vector mutated = response;
        mutated[index] ^= 0xFF;
        try {
            static_cast<void>(dns_resolver::parse_response(mutated, 0x4242));
        } catch (...) {
        }
    }

    uint32_t state = 0xD15E4u;
    for (size_t iteration = 0; iteration < 2000; ++iteration) {
        state = state * 1664525u + 1013904223u;
        const size_t size = static_cast<size_t>(state % 512u);
        byte_vector wire(size);
        for (auto& byte: wire) {
            state = state * 1664525u + 1013904223u;
            byte = static_cast<byte_t>(state >> 24);
        }
        try {
            static_cast<void>(dns_resolver::parse_response(wire, 0));
        } catch (...) {
        }
    }
}

TEST(DnsStubResolver, StressManySequentialUdpQueries) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.30", 0);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(500));
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    for (int i = 0; i < 200; ++i) {
        const string name = "stress" + to_string(i) + ".example";
        const auto result = resolver.query(name.view(), dns_record::A);
        ASSERT_TRUE(result.is_success());
        ASSERT_EQ(result.answers.size(), 1U);
        EXPECT_EQ(result.answers[0].data, "192.0.2.30");
    }
    EXPECT_EQ(server.udp_requests.load(), 200);
}

TEST(DnsStubResolver, StressTcpPoolReusesOneConnection) {
    resolver_stub_server server;
    server.on_tcp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.31", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(500));
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx, true);
    for (int i = 0; i < 100; ++i) {
        const string name = "tcpstress" + to_string(i) + ".example";
        const auto result = resolver.query(name.view(), dns_record::A);
        ASSERT_TRUE(result.is_success());
        ASSERT_EQ(result.answers.size(), 1U);
        EXPECT_EQ(result.answers[0].data, "192.0.2.31");
    }
    EXPECT_EQ(server.tcp_requests.load(), 100);
    EXPECT_EQ(server.tcp_accepts.load(), 1);
}

TEST(DnsStubResolver, UdpDatagramsWithUnknownOrShortIdsAreIgnored) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.40", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    server.extra_udp_datagrams.push_back(byte_vector{0x5A});
    server.extra_udp_datagrams.push_back(byte_vector{0x00, 0x00});
    server.extra_udp_datagrams.push_back(byte_vector{0x00, 0x00, 0x01});
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("shortdatagram.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.40");
    resolver.poll(milliseconds(50));
    resolver.poll(milliseconds(50));
    EXPECT_EQ(server.udp_requests.load(), 1);
}

TEST(DnsStubResolver, MalformedUdpResponseReportsProtocolError) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        response.push_back(0xC0);
        response.push_back(0x0C);
        response.push_back(0x00);
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    EXPECT_THROW(static_cast<void>(resolver.query("malformedudp.example", dns_record::A)), system_exception);
}

TEST(DnsStubResolver, HostsFileParsingEdges) {
    const path hosts_path = path::current_path() / unique_test_name("dns_resolver_hosts_edges.txt").view();
    filesystem::remove(hosts_path);
    ASSERT_TRUE(filesystem::create_and_write(hosts_path, "\n"
                                                         "# comment line\n"
                                                         "192.0.2.30 trail.example\n"
                                                         "192.0.2.31 inline.example # trailing\n"
                                                         "192.0.2.32 #commentonly\n"
                                                         "192.0.2.33 ignored.example extra tokens\n"));
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("198.51.100.9", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    {
        auto cfg = stub_config(server.port, milliseconds(400));
        cfg.use_hosts = true;
        cfg.hosts_file = hosts_path;
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        const auto trailing = resolver.query("trail.example...", dns_record::A);
        ASSERT_FALSE(trailing.answers.empty());
        EXPECT_EQ(trailing.answers[0].data, "192.0.2.30");
        const auto inline_comment = resolver.query("inline.example", dns_record::A);
        ASSERT_FALSE(inline_comment.answers.empty());
        EXPECT_EQ(inline_comment.answers[0].data, "192.0.2.31");
        const auto non_address = resolver.query("trail.example", dns_record::MX);
        ASSERT_TRUE(non_address.is_success());
        ASSERT_FALSE(non_address.answers.empty());
        EXPECT_EQ(non_address.answers[0].data, "198.51.100.9");
    }
    {
        auto cfg = stub_config(server.port, milliseconds(400));
        cfg.use_hosts = true;
        cfg.hosts_file = path::current_path() / unique_test_name("dns_resolver_missing_hosts.txt").view();
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        const auto fallback = resolver.query("missinghosts.example", dns_record::A);
        ASSERT_TRUE(fallback.is_success());
        ASSERT_FALSE(fallback.answers.empty());
        EXPECT_EQ(fallback.answers[0].data, "198.51.100.9");
    }
    {
        auto cfg = stub_config(server.port, milliseconds(400));
        cfg.use_hosts = true;
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        const string fallback_name = unique_test_name("defaulthosts");
        const auto fallback = resolver.query(fallback_name.view(), dns_record::A);
        ASSERT_TRUE(fallback.is_success());
        ASSERT_FALSE(fallback.answers.empty());
        EXPECT_EQ(fallback.answers[0].data, "198.51.100.9");
    }
    filesystem::remove(hosts_path);
}

TEST(DnsStubResolver, SearchCandidateEdges) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("198.51.100.20", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    {
        dns_resolver resolver(stub_config(server.port, milliseconds(400)), ctx);
        resolver.set_max_udp_retries(0);
        EXPECT_THROW(static_cast<void>(resolver.query(".", dns_record::A)), dns_exception);
    }
    {
        auto cfg = stub_config(server.port, milliseconds(400));
        cfg.search_domains = {"example.", "example", "."};
        cfg.ndots = 2;
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        const auto result = resolver.query("host", dns_record::A);
        ASSERT_TRUE(result.is_success());
        EXPECT_EQ(server.udp_requests.load(), 1);
    }
}

TEST(DnsStubResolver, SortlistFamilyMaskAndMergeEdges) {
    const path hosts_path = path::current_path() / unique_test_name("dns_resolver_sortlist_family.txt").view();
    filesystem::remove(hosts_path);
    ASSERT_TRUE(filesystem::create_and_write(hosts_path, "10.0.0.1 multi.example\n"
                                                         "10.0.0.2 multi.example\n"
                                                         "2001:db8::1 multi.example\n"
                                                         "2001:db8:2::1 multi.example\n"
                                                         "2001:db8:3::1 multi.example\n"
                                                         "2001:db8:4::1 multi.example\n"));
    reactor ctx;
    auto cfg = stub_config(1, milliseconds(200));
    cfg.use_hosts = true;
    cfg.hosts_file = hosts_path;
    cfg.server = "192.0.2.1";
    dns_resolver resolver(cfg, ctx);

    dns_system_config empty_sort;
    empty_sort.nameservers = {"192.0.2.1"};
    resolver.set_system_config(empty_sort);
    const auto unsorted = resolver.resolve_host("multi.example", ports(443), false);
    ASSERT_EQ(unsorted.size(), 6u);

    dns_system_config sorted_config;
    sorted_config.nameservers = {"192.0.2.1"};
    sorted_config.sortlist = dns_system_config::parse_sortlist("10.0.0.0/8 2001:db8::/48");
    resolver.set_system_config(sorted_config);
    const auto sorted = resolver.resolve_host("multi.example", ports(443), false);
    ASSERT_EQ(sorted.size(), 6u);
    EXPECT_EQ(sorted[0].to_string(), "[2001:db8::1]:443");

    dns_system_config mixed_config;
    mixed_config.nameservers = {"192.0.2.1"};
    mixed_config.sortlist = sorted_config.sortlist;
    const auto v4_network = ip_address::parse("10.0.0.0");
    const auto v6_mask = ip_address::parse("::");
    ASSERT_TRUE(v4_network.has_value());
    ASSERT_TRUE(v6_mask.has_value());
    mixed_config.sortlist.insert(mixed_config.sortlist.begin(), pair<ip_address, ip_address>{*v4_network, *v6_mask});
    resolver.set_system_config(mixed_config);
    const auto mixed = resolver.resolve_host("multi.example", ports(443), false);
    ASSERT_EQ(mixed.size(), 6u);
    const auto endpoints = resolver.resolve_endpoints("multi.example", "https", false);
    ASSERT_EQ(endpoints.size(), 6u);
    filesystem::remove(hosts_path);
}

TEST(DnsStubResolver, CookieOptionUpdateBranches) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector client_cookie;
        for (const auto& option: stub_query_options(query)) {
            if (option.code == edns::cookie) {
                client_cookie = option.data;
                break;
            }
        }
        byte_vector options;
        const byte_vector padding = svcb_param(edns::padding, byte_vector{0, 0});
        options.insert(options.end(), padding.begin(), padding.end());
        const byte_vector long_value = svcb_param(edns::cookie, byte_vector(41, 0x11));
        options.insert(options.end(), long_value.begin(), long_value.end());
        const byte_vector short_value = svcb_param(edns::cookie, byte_vector(8, 0x22));
        options.insert(options.end(), short_value.begin(), short_value.end());
        const byte_vector mismatched = svcb_param(edns::cookie, byte_vector(16, 0x33));
        options.insert(options.end(), mismatched.begin(), mismatched.end());
        byte_vector matched = client_cookie;
        const byte_vector server_part{0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB};
        matched.insert(matched.end(), server_part.begin(), server_part.end());
        const byte_vector good = svcb_param(edns::cookie, matched);
        options.insert(options.end(), good.begin(), good.end());
        byte_vector response = stub_response_header(query, 0x8180, 1, 0, 1);
        const byte_vector answer = stub_a_answer("192.0.2.60", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        const byte_vector opt = stub_opt_record(0, options);
        response.insert(response.end(), opt.begin(), opt.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.use_cookies = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("cookieupdate.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.60");
}

TEST(DnsStubResolver, ManualCookieDisablesAutomaticStore) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8007, 0, 0, 1);
        const byte_vector opt = stub_opt_record(1U << edns::ext_rcode_shift, byte_vector());
        response.insert(response.end(), opt.begin(), opt.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.use_cookies = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    dns_edns_option manual;
    manual.code = edns::cookie;
    manual.data = byte_vector{1, 2, 3, 4, 5, 6, 7, 8};
    resolver.set_edns_options(vector<dns_edns_option>{manual});
    EXPECT_THROW(static_cast<void>(resolver.query("manualcookie.example", dns_record::A)), dns_exception);
    EXPECT_EQ(server.udp_requests.load(), 2);
}

TEST(DnsStubResolver, BadCookieResponseWithServerCookieRetries) {
    atomic<int> calls{0};
    resolver_stub_server server;
    server.on_udp = [&](const byte_vector& query) {
        const int call = calls.fetch_add(1);
        if (call == 0) {
            byte_vector client_cookie;
            for (const auto& option: stub_query_options(query)) {
                if (option.code == edns::cookie) {
                    client_cookie = option.data;
                    break;
                }
            }
            const byte_vector server_part{0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
            client_cookie.insert(client_cookie.end(), server_part.begin(), server_part.end());
            const byte_vector options = svcb_param(edns::cookie, client_cookie);
            byte_vector response = stub_response_header(query, 0x8007, 0, 0, 1);
            const byte_vector opt = stub_opt_record(1U << edns::ext_rcode_shift, options);
            response.insert(response.end(), opt.begin(), opt.end());
            return response;
        }
        bool has_server_cookie = false;
        for (const auto& option: stub_query_options(query)) {
            if (option.code == edns::cookie && option.data.size() >= 16) {
                has_server_cookie = true;
                break;
            }
        }
        if (!has_server_cookie) {
            byte_vector response = stub_response_header(query, 0x8007, 0, 0, 1);
            const byte_vector opt = stub_opt_record(1U << edns::ext_rcode_shift, byte_vector());
            response.insert(response.end(), opt.begin(), opt.end());
            return response;
        }
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.61", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.use_cookies = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("badcookiewithserver.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_FALSE(result.answers.empty());
    EXPECT_EQ(result.answers[0].data, "192.0.2.61");
    EXPECT_EQ(calls.load(), 2);
}

TEST(DnsStubResolver, QueryWithoutConfiguredServerThrows) {
    reactor ctx;
    dns_resolver resolver(stub_config(1, milliseconds(200)), ctx);
    resolver.set_max_udp_retries(0);
    dns_resolver::config empty = stub_config(1, milliseconds(200));
    empty.server.clear();
    resolver.set_config(empty);
    EXPECT_THROW(static_cast<void>(resolver.query("noserver.example", dns_record::A)), system_exception);
}

TEST(DnsStubResolver, RequireDnssecAcrossUdpAndTcp) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.70", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    server.on_tcp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.71", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    {
        dns_resolver resolver(stub_config(server.port, milliseconds(400)), ctx);
        resolver.set_require_dnssec(true);
        resolver.set_max_udp_retries(0);
        EXPECT_THROW(static_cast<void>(resolver.query("requireudp.example", dns_record::A)), dns_exception);
    }
    {
        dns_resolver resolver(stub_config(server.port, milliseconds(400)), ctx, true);
        resolver.set_require_dnssec(true);
        EXPECT_THROW(static_cast<void>(resolver.query("requiretcp.example", dns_record::A)), dns_exception);
    }
}

TEST(DnsStubResolver, SingleServerPoolBypassesOuterPath) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.80", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(1, milliseconds(400));
    cfg.server = "127.0.0.1:" + to_string(server.port);
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("pool-colon.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.80");
    EXPECT_EQ(server.udp_requests.load(), 1);
}

TEST(DnsStubResolver, ServerPoolResultFiltering) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "server pool test requires Linux loopback alias 127.0.0.2";
#endif
    {
        resolver_stub_server first;
        resolver_stub_server second;
        second.bind_address = "127.0.0.2";
        first.on_udp = [](const byte_vector& query) { return stub_response_header(query, 0x8183, 0); };
        second.on_udp = [](const byte_vector& query) {
            byte_vector response = stub_response_header(query, 0x8180, 1);
            const byte_vector answer = stub_a_answer("192.0.2.81", 60);
            response.insert(response.end(), answer.begin(), answer.end());
            return response;
        };
        ASSERT_TRUE(first.start());
        ASSERT_TRUE(second.start());
        reactor ctx;
        auto cfg = stub_config(1, milliseconds(400));
        cfg.server = "127.0.0.1:" + to_string(first.port);
        cfg.servers = {"127.0.0.2:" + to_string(second.port)};
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        const auto result = resolver.query("pool-nxdomain.example", dns_record::A);
        ASSERT_TRUE(result.is_success());
        ASSERT_FALSE(result.answers.empty());
        EXPECT_EQ(result.answers[0].data, "192.0.2.81");
        EXPECT_EQ(first.udp_requests.load(), 1);
        EXPECT_EQ(second.udp_requests.load(), 1);
    }
    {
        resolver_stub_server first;
        resolver_stub_server second;
        second.bind_address = "127.0.0.2";
        first.on_udp = [](const byte_vector& query) { return stub_response_header(query, 0x8180, 0); };
        second.on_udp = [](const byte_vector& query) {
            byte_vector response = stub_response_header(query, 0x8180, 1);
            const byte_vector answer = stub_a_answer("192.0.2.82", 60);
            response.insert(response.end(), answer.begin(), answer.end());
            return response;
        };
        ASSERT_TRUE(first.start());
        ASSERT_TRUE(second.start());
        reactor ctx;
        auto cfg = stub_config(1, milliseconds(400));
        cfg.server = "127.0.0.1:" + to_string(first.port);
        cfg.servers = {"127.0.0.2:" + to_string(second.port)};
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        const auto result = resolver.query("pool-empty.example", dns_record::A);
        ASSERT_TRUE(result.is_success());
        ASSERT_FALSE(result.answers.empty());
        EXPECT_EQ(result.answers[0].data, "192.0.2.82");
    }
    {
        resolver_stub_server first;
        resolver_stub_server second;
        second.bind_address = "127.0.0.2";
        first.on_udp = [](const byte_vector& query) {
            byte_vector response = stub_response_header(query, 0x8180, 0, 1);
            const byte_vector soa = stub_soa_answer("ns.example", "hostmaster.example", 1, 300);
            response.insert(response.end(), soa.begin(), soa.end());
            return response;
        };
        second.on_udp = [](const byte_vector& query) {
            byte_vector response = stub_response_header(query, 0x8180, 1);
            const byte_vector answer = stub_a_answer("192.0.2.83", 60);
            response.insert(response.end(), answer.begin(), answer.end());
            return response;
        };
        ASSERT_TRUE(first.start());
        ASSERT_TRUE(second.start());
        reactor ctx;
        auto cfg = stub_config(1, milliseconds(400));
        cfg.server = "127.0.0.1:" + to_string(first.port);
        cfg.servers = {"127.0.0.2:" + to_string(second.port)};
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        const auto result = resolver.query("pool-nodata.example", dns_record::A);
        ASSERT_TRUE(result.is_success());
        EXPECT_TRUE(result.answers.empty());
        EXPECT_FALSE(result.authorities.empty());
        EXPECT_EQ(first.udp_requests.load(), 1);
        EXPECT_EQ(second.udp_requests.load(), 0);
    }
}

TEST(DnsStubResolver, ResolveEmptyAnswersAndReverseNonPtr) {
    atomic<int> mode{0};
    resolver_stub_server server;
    server.on_udp = [&](const byte_vector& query) {
        if (mode.load() == 0) {
            return stub_response_header(query, 0x8183, 0);
        }
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.90", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    EXPECT_TRUE(resolver.resolve_a("emptyq.example").empty());
    EXPECT_TRUE(resolver.resolve_aaaa("emptyq.example").empty());
    EXPECT_TRUE(resolver.reverse_query("192.0.2.90").empty());
    mode.store(1);
    EXPECT_TRUE(resolver.reverse_query("192.0.2.90").empty());
    EXPECT_TRUE(resolver.resolve_cname("emptyq.example").empty());
    EXPECT_TRUE(resolver.resolve_mx("emptyq.example").empty());
    EXPECT_TRUE(resolver.resolve_txt("emptyq.example").empty());
    EXPECT_FALSE(resolver.resolve_soa("emptyq.example").has_value());
    EXPECT_FALSE(resolver.select_srv("nosrv.example").has_value());
}

TEST(DnsStubResolver, ConnectEndpointsSkipsInvalidAndHandlesTimeouts) {
    const vector<ip_address> invalid_only{ip_address{}};
    const auto invalid_start = steady_clock::now();
    EXPECT_EQ(dns_resolver::connect_endpoints(invalid_only, milliseconds(1000)), nullptr);
    EXPECT_LT(time_cast<milliseconds>(steady_clock::now() - invalid_start).count(), 500);
    const auto closed = ip_address::parse("127.0.0.1", ports{1});
    ASSERT_TRUE(closed.has_value());
    const vector<ip_address> closed_list{*closed};
    EXPECT_EQ(dns_resolver::connect_endpoints(closed_list, milliseconds(200), milliseconds(10)), nullptr);
    const vector<ip_address> mixed{ip_address{}, *closed};
    EXPECT_EQ(dns_resolver::connect_endpoints(mixed, milliseconds(200), milliseconds(10)), nullptr);
}

TEST(DnsRecordParsing, RejectsRdataThatSpansPastRecordBoundary) {
    const auto two_record_response = [](const uint16_t qtype, const byte_vector& rdata) {
        byte_vector response = make_header(1, 0x8180, 1, 2, 0, 0);
        append_question(response, "example.com", qtype);
        const byte_vector record = rr_wire("example.com", qtype, 60, rdata);
        response.insert(response.end(), record.begin(), record.end());
        for (int padding = 0; padding < 4; ++padding) {
            response.push_back(0x00);
        }
        return response;
    };
    EXPECT_THROW(dns_resolver::parse_response(two_record_response(64, byte_vector{0, 1, 1, 'a'})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(two_record_response(64, byte_vector{0, 1, 5, 'a'})), dns_exception);
    byte_vector rrsig_rdata(20, 0);
    rrsig_rdata[18] = 1;
    rrsig_rdata[19] = static_cast<byte_t>('a');
    EXPECT_THROW(dns_resolver::parse_response(two_record_response(46, rrsig_rdata)), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(two_record_response(47, byte_vector{1, 'a'})), dns_exception);

    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(64, byte_vector{0})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(64, svcb_rdata(1, "", svcb_param(0, byte_vector{0})))),
                 dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(
                         resp_with_rdata(64, svcb_rdata(1, "", svcb_param(0, byte_vector{0, 1, 0, 0})))),
                 dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(64, svcb_rdata(1, "", svcb_param(6, byte_vector())))),
                 dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(resp_with_rdata(35, byte_vector{0, 0, 0, 1})), dns_exception);

    const auto unknown_key = dns_resolver::parse_response(
            resp_with_rdata(64, svcb_rdata(1, "svc.example", svcb_param(5, byte_vector{1}))));
    ASSERT_EQ(unknown_key.answers.size(), 1u);
    EXPECT_TRUE(unknown_key.answers[0].data.starts_with("1 svc.example "));
    const auto root_cname = dns_resolver::parse_response(resp_with_rdata(5, encode_name(".")));
    ASSERT_EQ(root_cname.answers.size(), 1u);
    EXPECT_TRUE(root_cname.answers[0].data.empty());
    const byte_vector root_rdata{0};
    EXPECT_EQ(root_cname.answers[0].rdata, root_rdata);
    byte_vector expected_response = make_header(7, 0x8180, 1, 1, 0, 0);
    append_question(expected_response, "example.com", 1);
    append_a_record(expected_response, "example.com", 60, "192.0.2.5");
    const auto expected_trailing_dot = dns_resolver::parse_response(expected_response, 0, "example.com.");
    ASSERT_EQ(expected_trailing_dot.answers.size(), 1u);
}

TEST(DnsRecordParsing, RejectsUnterminatedRdataNamesWithTrailingZero) {
    const auto trailing_response = [](const uint16_t qtype, const byte_vector& rdata) {
        byte_vector response = make_header(1, 0x8180, 1, 1, 0, 0);
        append_question(response, "example.com", qtype);
        const byte_vector record = rr_wire("example.com", qtype, 60, rdata);
        response.insert(response.end(), record.begin(), record.end());
        response.push_back(0x00);
        return response;
    };
    for (const uint16_t type: {uint16_t(2), uint16_t(5), uint16_t(12)}) {
        EXPECT_THROW(dns_resolver::parse_response(trailing_response(type, byte_vector{1, 'a'})), dns_exception);
    }
    EXPECT_THROW(dns_resolver::parse_response(trailing_response(35, byte_vector{0, 0, 0, 1, 0, 0, 0, 1, 'a'})),
                 dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(trailing_response(15, byte_vector{0, 10, 1, 'a'})), dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(trailing_response(33, byte_vector{0, 1, 0, 2, 0, 3, 1, 'a'})),
                 dns_exception);
    EXPECT_THROW(dns_resolver::parse_response(trailing_response(5, byte_vector{0xC0})), dns_exception);
}

TEST(DnsStubResolver, TcpFastOpenAndShortBodyEdges) {
    reactor ctx;
    {
        resolver_stub_server server;
        server.on_tcp = [](const byte_vector& query) {
            byte_vector response = stub_response_header(query, 0x8180, 1);
            const byte_vector answer = stub_a_answer("192.0.2.100", 60);
            response.insert(response.end(), answer.begin(), answer.end());
            return response;
        };
        ASSERT_TRUE(server.start(true));
        auto cfg = stub_config(server.port, milliseconds(400));
        cfg.tcp_fastopen = true;
        cfg.cache.enabled = false;
        cfg.use_cookies = true;
        dns_resolver resolver(cfg, ctx, true);
        const auto result = resolver.query("fastopen-tcp.example", dns_record::A);
        ASSERT_TRUE(result.is_success());
        ASSERT_EQ(result.answers.size(), 1u);
        EXPECT_EQ(result.answers[0].data, "192.0.2.100");
    }
    {
        resolver_stub_server server;
        server.on_tcp = [](const byte_vector&) { return byte_vector(5, 0x00); };
        ASSERT_TRUE(server.start(true));
        auto cfg = stub_config(server.port, milliseconds(300));
        cfg.cache.enabled = false;
        dns_resolver resolver(cfg, ctx, true);
        EXPECT_THROW(static_cast<void>(resolver.query("shortbody.example", dns_record::A)), dns_exception);
    }
    {
        dns_resolver::config cfg = stub_config(1, milliseconds(200));
        cfg.server = "invalid-tcp-host";
        cfg.use_hosts = false;
        dns_resolver resolver(cfg, ctx, true);
        EXPECT_THROW(static_cast<void>(resolver.query("invalidtcp.example", dns_record::A)), dns_exception);
    }
}

TEST(DnsDotResolver, FastOpenAndServerNameEdges) {
    dns_tls_server server;
    server.on_dns = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.101", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start(false));
    auto cfg = stub_config(1, milliseconds(700));
    cfg.server = "127.0.0.1";
    cfg.port = ports{1};
    cfg.use_tls = true;
    cfg.verify_tls = false;
    cfg.dot_port = ports{server.port};
    cfg.tcp_fastopen = true;
    cfg.tls_server_name = "dot.test";
    reactor ctx;
    dns_resolver resolver(cfg, ctx, false);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("dotfastopen.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.101");
}

TEST(DnsStubResolver, SyncTcpAndDohConnectTimeouts) {
    reactor ctx;
    {
        auto cfg = stub_config(1, milliseconds(150));
        cfg.server = "192.0.2.1";
        cfg.cache.enabled = false;
        dns_resolver resolver(cfg, ctx, true);
        EXPECT_ANY_THROW(static_cast<void>(resolver.query("tcp-timeout.example", dns_record::A)));
    }
    {
        auto cfg = stub_config(1, milliseconds(150));
        cfg.server = "192.0.2.1";
        cfg.use_tls = true;
        cfg.dot_port = ports{853};
        cfg.verify_tls = false;
        cfg.cache.enabled = false;
        dns_resolver resolver(cfg, ctx, false);
        EXPECT_ANY_THROW(static_cast<void>(resolver.query("dot-timeout.example", dns_record::A)));
    }
    {
        auto cfg = doh_config(853, "192.0.2.1");
        cfg.timeout = milliseconds(150);
        cfg.cache.enabled = false;
        cfg.doh_http2 = true;
        dns_resolver resolver(cfg, ctx);
        EXPECT_ANY_THROW(static_cast<void>(resolver.query("doh-timeout.example", dns_record::A)));
    }
}

TEST(DnsDohResolver, Http1SyncResponseEdges) {
    atomic<int> stage{0};
    dns_tls_server server;
    server.on_http = [&](const string& request) {
        const byte_vector query = stub_http_body_query(request);
        if (query.empty()) {
            return string();
        }
        byte_vector dns = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.110", 60);
        dns.insert(dns.end(), answer.begin(), answer.end());
        const string body(reinterpret_cast<const char*>(dns.data()), dns.size());
        switch (stage.load()) {
            case 0:
                return string("HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\nContent-Length: ") +
                       to_string(dns.size()) + "\r\n\r\n" + body;
            case 1:
                return string("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n") + body;
            case 2:
                return string("HTTP/1.1 200 OK\r\nContent-Length: abc\r\n\r\n") + body;
            case 3:
                return string("garbage");
            case 4:
                return string("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1\r\nA\rX0\r\n\r\n");
            case 5:
                return string("HTTP/1.1 200 OK\r\nContent-Length: 999999\r\n\r\n") + body;
            case 6:
                return string("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n") + stub_hex_lower(body.size()) +
                       "\r\n" + body + "\r\n";
            case 7:
                return string("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n") + body;
            case 8:
                return string("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            case 9:
                return string("HTTP/1.1 200 OK\r\nContent-Length: 99999999999999999999999999999999999999\r\n\r\n") +
                       body;
            case 10:
                return string("HTTP/1.1 200 OK\r\nContent-Length:  ") + to_string(dns.size()) + "  \r\n\r\n" + body;
            case 11:
                return string("HTTP/1.1 200 OK\r\nContent-Length:\r\n\r\n") + body;
            case 12:
                return string("HTTP/1.1 200 OK\r\nContent-Length:   \r\n\r\n") + body;
            case 13:
                return string("HTTP/1.1 200 OK\r\nContent-Length: 18446744073709551615\r\n\r\n") + body;
            case 14:
                return string("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1\r\nA");
            default:
                return string("HTTP/1.1 200 OK\r\nContent-Length: ") + to_string(body.size()) + "\r\n\r\n" + body;
        }
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.cache.enabled = false;
    cfg.health.max_failures = 0;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const vector<string> expected_errors = {"",
                                            "",
                                            "Invalid DoH content-length",
                                            "DoH response is incomplete",
                                            "DoH chunk is not terminated",
                                            "DoH body is incomplete",
                                            "",
                                            "DoH response body is empty",
                                            "DoH response body is empty",
                                            "Invalid DoH content-length",
                                            "",
                                            "Invalid DoH content-length",
                                            "Invalid DoH content-length",
                                            "DoH body is incomplete",
                                            "DoH chunk is not terminated"};
    for (int index = 0; index < 15; ++index) {
        stage.store(index);
        const string name = "http1-sync-" + to_string(index) + ".example";
        const string& expected_error = expected_errors[static_cast<size_t>(index)];
        if (expected_error.empty()) {
            const auto result = resolver.query(name.view(), dns_record::A);
            ASSERT_TRUE(result.is_success()) << "stage " << index;
            ASSERT_EQ(result.answers.size(), 1u);
            EXPECT_EQ(result.answers[0].data, "192.0.2.110");
        } else {
            const string message = expect_dns_failure(resolver, name.view());
            EXPECT_TRUE(message.contains(expected_error)) << "stage " << index << ": " << message.view().data();
        }
    }
    EXPECT_EQ(server.requests.load(), 15);
}

TEST(DnsDohResolver, Http1SyncFastOpen) {
    dns_tls_server server;
    server.on_http = [](const string& request) {
        const byte_vector query = stub_http_body_query(request);
        if (query.empty()) {
            return string();
        }
        return stub_http_dns_response(query, "plain", false);
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.tcp_fastopen = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_dnssec_ok(true);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("httpfastopen.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.44");
}

TEST(DnsDohResolver, Http2DefaultHttpsPortHostHeader) {
    reactor ctx;
    auto cfg = doh_config(443, "127.0.0.1");
    cfg.timeout = milliseconds(200);
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    EXPECT_ANY_THROW(static_cast<void>(resolver.query("defaulthttps.example", dns_record::A)));
}

TEST(DnsDohResolver, Http1ExactContentLengthDoesNotWaitForPeerClose) {
    {
        dns_tls_server server;
        server.keep_http_open_after_response = true;
        server.on_http = [](const string& request) {
            const byte_vector query = stub_http_body_query(request);
            if (query.empty()) {
                return string();
            }
            return stub_http_dns_response(query, "plain", false);
        };
        ASSERT_TRUE(server.start(true));
        reactor ctx;
        auto cfg = doh_config(server.port);
        cfg.cache.enabled = false;
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        const auto result = resolver.query("keep-open-sync.example", dns_record::A);
        ASSERT_TRUE(result.is_success());
        ASSERT_EQ(result.answers.size(), 1u);
        EXPECT_EQ(result.answers[0].data, "192.0.2.44");
    }
    {
        dns_tls_server server;
        server.keep_http_open_after_response = true;
        server.on_http = [](const string& request) {
            const byte_vector query = stub_http_body_query(request);
            if (query.empty()) {
                return string();
            }
            return stub_http_dns_response(query, "plain", false);
        };
        ASSERT_TRUE(server.start(true));
        reactor ctx;
        auto cfg = doh_config(server.port);
        cfg.doh_http2 = false;
        cfg.cache.enabled = false;
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        const auto outcome =
                ::test::run(ctx, resolver.async_query("keep-open-async.example", dns_record::A), seconds(3));
        ASSERT_TRUE(outcome);
        ASSERT_EQ(outcome->answers.size(), 1u);
        EXPECT_EQ(outcome->answers[0].data, "192.0.2.44");
    }
}

TEST(DnsDohResolver, Http1CloseFramedResponseReturnsBeforeTimeout) {
    dns_tls_server server;
    server.on_http = [](const string& request) {
        const byte_vector query = stub_http_body_query(request);
        if (query.empty()) {
            return string();
        }
        byte_vector dns = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.123", 60);
        dns.insert(dns.end(), answer.begin(), answer.end());
        const string body(reinterpret_cast<const char*>(dns.data()), dns.size());
        return string("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n") + body;
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.cache.enabled = false;
    cfg.timeout = running_on_valgrind() ? milliseconds(8000) : milliseconds(2000);
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto start = steady_clock::now();
    const auto result = resolver.query("close-framed.example", dns_record::A);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.123");
    EXPECT_LT(elapsed.count(), running_on_valgrind() ? 5000 : 1000);
}

TEST(DnsDohResolver, Http2StatusAndPingPayloadEdges) {
    atomic<int> stage{0};
    dns_tls_server server;
    server.on_h2 = [&](ssl_socket& socket, const byte_vector& query, const uint32_t stream_id,
                       http::hpack_encoder& encoder) {
        const byte_vector body = h2_answer_body(query, "192.0.2.120");
        vector<http::hpack_header_field> fields;
        if (stage.load() == 0) {
            fields.push_back({":status", "0"});
            byte_vector frames = h2_headers_frame(encoder, stream_id, fields, false);
            h2_append(frames, h2_data_bytes(stream_id, body, true));
            h2_send(socket, frames);
            return;
        }
        fields.push_back({":status", "200"});
        fields.push_back({"content-length", to_string(body.size())});
        byte_vector frames = h2_headers_frame(encoder, stream_id, fields, false);
        h2_append(frames, h2_frame(http::http2_frame_type::ping, http::http2_flag::none, 0, byte_vector(8, 0x01)));
        h2_append(frames, h2_data_bytes(stream_id, body, true));
        h2_send(socket, frames);
    };
    ASSERT_TRUE(server.start(true, true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.doh_http2 = true;
    cfg.health.max_failures = 0;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    stage.store(0);
    const string message = expect_dns_failure(resolver, "h2statusparse.example");
    EXPECT_TRUE(message.contains("Invalid HTTP/2 status")) << message.view().data();
    stage.store(1);
    const auto result = resolver.query("h2shortping.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.120");
}

TEST(DnsStubResolver, AsyncQueryHonorsPreCancelledSlot) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector&) { return byte_vector(); };
    ASSERT_TRUE(server.start());
    reactor ctx;
    dns_resolver resolver(stub_config(server.port, milliseconds(500)), ctx);
    resolver.set_max_udp_retries(0);
    cancellation_source source;
    source.cancel();
    const cancellation_slot slot = source.signal().slot();
    const auto outcome = ::test::run(
            ctx, resolver.async_query("precancel.example", dns_record::A, dns_class::internet, slot), seconds(2));
    EXPECT_FALSE(outcome);
    EXPECT_EQ(server.udp_requests.load(), 0);
}

TEST(DnsStubResolver, AsyncQueryCancellationAbortsPending) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector&) { return byte_vector(); };
    ASSERT_TRUE(server.start());
    reactor ctx;
    dns_resolver resolver(stub_config(server.port, milliseconds(3000)), ctx);
    resolver.set_max_udp_retries(0);
    cancellation_source source;
    const cancellation_slot slot = source.signal().slot();
    auto state = make_shared<::test::coroutine_state<dns_query_result>>();
    detach(spawn(any_executor(ctx.get_executor()),
                 ::test::coroutine_body<dns_query_result>(
                         resolver.async_query("midcancel.example", dns_record::A, dns_class::internet, slot), state)));
    const auto deadline = steady_clock::now() + seconds(3);
    while (server.udp_requests.load() == 0 && steady_clock::now() < deadline) {
        ctx.run_one(20);
    }
    ASSERT_GE(server.udp_requests.load(), 1);
    source.cancel();
    while (!state->done && steady_clock::now() < deadline) {
        ctx.run_one(50);
    }
    ASSERT_TRUE(state->done);
    ASSERT_TRUE(state->outcome.has_value());
    EXPECT_FALSE(*state->outcome);
}

TEST(DnsStubResolver, AsyncForcedTcpRejectsInvalidEndpoint) {
    reactor ctx;
    auto cfg = stub_config(1, milliseconds(300));
    cfg.server = "invalid-async-tcp";
    cfg.use_hosts = false;
    dns_resolver resolver(cfg, ctx, true);
    resolver.set_max_udp_retries(0);
    const auto outcome = ::test::run(ctx, resolver.async_query("asynctcp-invalid.example", dns_record::A), seconds(2));
    EXPECT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST(DnsStubResolver, AsyncForcedTcpConnectionFailure) {
    reactor ctx;
    auto cfg = stub_config(1, milliseconds(300));
    cfg.server = "127.0.0.1";
    cfg.port = ports{1};
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx, true);
    resolver.set_max_udp_retries(0);
    const auto outcome = ::test::run(ctx, resolver.async_query("asynctcp-refused.example", dns_record::A), seconds(2));
    EXPECT_FALSE(outcome);
}

TEST_F(DnsRecursiveTest, AsyncIterativeFailureIsReported) {
    auto cfg = config();
    cfg.timeout = milliseconds(80);
    reactor ioc;
    dns_resolver resolver(cfg, ioc);
    const auto outcome = ::test::run(ioc, resolver.async_query("unreachable.example", dns_record::A), seconds(3));
    EXPECT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST(DnsDotResolver, AsyncFailurePaths) {
    atomic<int> stage{0};
    dns_tls_server server;
    server.on_dns = [&](const byte_vector& query) {
        switch (stage.load()) {
            case 0:
                return byte_vector();
            case 1:
                return byte_vector(5, 0x00);
            case 2: {
                byte_vector response = stub_response_header(query, 0x8180, 1);
                const byte_vector answer = stub_a_answer("192.0.2.130", 60);
                response.insert(response.end(), answer.begin(), answer.end());
                return response;
            }
            default:
                return byte_vector(12, 0x00);
        }
    };
    ASSERT_TRUE(server.start(false));
    reactor ctx;
    const auto base_config = [&]() {
        auto cfg = stub_config(1, milliseconds(700));
        cfg.server = "127.0.0.1";
        cfg.port = ports{1};
        cfg.use_tls = true;
        cfg.verify_tls = false;
        cfg.dot_port = ports{server.port};
        return cfg;
    };
    {
        auto cfg = base_config();
        cfg.server = "invalid-dot-host";
        dns_resolver resolver(cfg, ctx, false);
        const auto outcome = ::test::run(ctx, resolver.async_query("dot-invalid.example", dns_record::A), seconds(3));
        EXPECT_FALSE(outcome);
    }
    {
        auto cfg = base_config();
        cfg.dot_port = ports{1};
        cfg.tcp_fastopen = true;
        dns_resolver resolver(cfg, ctx, false);
        const auto outcome = ::test::run(ctx, resolver.async_query("dot-refused.example", dns_record::A), seconds(3));
        EXPECT_FALSE(outcome);
    }
    {
        stage.store(2);
        auto cfg = base_config();
        cfg.verify_tls = true;
        dns_resolver resolver(cfg, ctx, false);
        const auto outcome = ::test::run(ctx, resolver.async_query("dot-verify.example", dns_record::A), seconds(4));
        EXPECT_FALSE(outcome);
    }
    {
        stage.store(0);
        auto cfg = base_config();
        dns_resolver resolver(cfg, ctx, false);
        const auto outcome = ::test::run(ctx, resolver.async_query("dot-empty.example", dns_record::A), seconds(3));
        EXPECT_FALSE(outcome);
    }
    {
        stage.store(1);
        auto cfg = base_config();
        dns_resolver resolver(cfg, ctx, false);
        const auto outcome = ::test::run(ctx, resolver.async_query("dot-short.example", dns_record::A), seconds(3));
        EXPECT_FALSE(outcome);
    }
    {
        stage.store(2);
        auto cfg = base_config();
        dns_resolver resolver(cfg, ctx, false);
        resolver.set_require_dnssec(true);
        const auto outcome = ::test::run(ctx, resolver.async_query("dot-require.example", dns_record::A), seconds(3));
        EXPECT_FALSE(outcome);
    }
    {
        stage.store(3);
        auto cfg = base_config();
        dns_resolver resolver(cfg, ctx, false);
        const auto outcome = ::test::run(ctx, resolver.async_query("dot-malformed.example", dns_record::A), seconds(3));
        EXPECT_FALSE(outcome);
    }
}

TEST(DnsDohResolver, AsyncFailurePaths) {
    reactor ctx;
    {
        auto cfg = doh_config(443);
        cfg.doh_url = "http://127.0.0.1:443/dns-query";
        dns_resolver resolver(cfg, ctx);
        const auto outcome =
                ::test::run(ctx, resolver.async_query("doh-bad-scheme.example", dns_record::A), seconds(2));
        EXPECT_FALSE(outcome);
    }
    {
        auto cfg = doh_config(443, "doh.invalid");
        cfg.doh_server.clear();
        dns_resolver resolver(cfg, ctx);
        const auto outcome = ::test::run(ctx, resolver.async_query("doh-bad-host.example", dns_record::A), seconds(2));
        EXPECT_FALSE(outcome);
    }
    {
        auto cfg = doh_config(1);
        cfg.tcp_fastopen = true;
        dns_resolver resolver(cfg, ctx);
        const auto outcome = ::test::run(ctx, resolver.async_query("doh-refused.example", dns_record::A), seconds(2));
        EXPECT_FALSE(outcome);
    }
    atomic<int> stage{2};
    dns_tls_server server;
    server.on_http = [&](const string& request) {
        const byte_vector query = stub_http_body_query(request);
        if (query.empty()) {
            return string();
        }
        if (stage.load() == 1) {
            return string("HTTP/1.1 200 OK\r\nContent-Length: 12\r\n\r\n") + string(12, '\0');
        }
        return stub_http_dns_response(query, "plain", false);
    };
    ASSERT_TRUE(server.start(true));
    {
        auto cfg = doh_config(server.port);
        cfg.doh_verify = true;
        cfg.doh_http2 = false;
        dns_resolver resolver(cfg, ctx);
        const auto outcome =
                ::test::run(ctx, resolver.async_query("doh-async-verify.example", dns_record::A), seconds(4));
        EXPECT_FALSE(outcome);
    }
    {
        stage.store(1);
        auto cfg = doh_config(server.port);
        cfg.doh_http2 = false;
        cfg.health.max_failures = 0;
        dns_resolver resolver(cfg, ctx);
        const auto outcome =
                ::test::run(ctx, resolver.async_query("doh-async-malformed.example", dns_record::A), seconds(3));
        EXPECT_FALSE(outcome);
    }
    {
        stage.store(2);
        auto cfg = doh_config(server.port);
        cfg.doh_http2 = false;
        cfg.health.max_failures = 0;
        dns_resolver resolver(cfg, ctx);
        resolver.set_require_dnssec(true);
        const auto outcome =
                ::test::run(ctx, resolver.async_query("doh-async-require.example", dns_record::A), seconds(3));
        EXPECT_FALSE(outcome);
    }
}

TEST(DnsStubResolver, AsyncQueryUsesCachedResult) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.140", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto first = ::test::run(ctx, resolver.async_query("async-cache.example", dns_record::A), seconds(3));
    ASSERT_TRUE(first);
    const auto second = ::test::run(ctx, resolver.async_query("async-cache.example", dns_record::A), seconds(3));
    ASSERT_TRUE(second);
    EXPECT_EQ(server.udp_requests.load(), 1);
}

TEST(DnsStubResolver, AsyncCookieNegotiationRetries) {
    atomic<int> calls{0};
    resolver_stub_server server;
    server.on_udp = [&](const byte_vector& query) {
        if (calls.fetch_add(1) == 0) {
            byte_vector response = stub_response_header(query, 0x8007, 0, 0, 1);
            const byte_vector opt = stub_opt_record(1U << edns::ext_rcode_shift, byte_vector());
            response.insert(response.end(), opt.begin(), opt.end());
            return response;
        }
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.141", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.use_cookies = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = ::test::run(ctx, resolver.async_query("async-cookie.example", dns_record::A), seconds(3));
    ASSERT_TRUE(result);
    ASSERT_EQ(result->answers.size(), 1u);
    EXPECT_EQ(result->answers[0].data, "192.0.2.141");
    EXPECT_EQ(calls.load(), 2);
}

TEST(DnsResolverFeatures, SystemConfigLoadingPaths) {
    reactor ctx;
    auto cfg = stub_config(1, milliseconds(200));
    cfg.use_system_config = true;
    dns_resolver resolver(cfg, ctx);
    EXPECT_EQ(resolver.context(), &ctx);
    static_cast<void>(resolver.load_system_config());
    resolver.set_config(cfg);
    dns_resolver standalone;
    EXPECT_FALSE(standalone.reload_system_config());
    dns_system_config explicit_config;
    explicit_config.nameservers = {"192.0.2.1"};
    resolver.set_system_config(explicit_config);
    EXPECT_FALSE(resolver.reload_system_config());
}

TEST(DnsStubResolver, CacheDisabledAndStaleLookupEdges) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector&) { return byte_vector(); };
    ASSERT_TRUE(server.start());
    reactor ctx;
    {
        auto cfg = stub_config(server.port, milliseconds(80));
        cfg.cache.enabled = false;
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        resolver.set_serve_stale(seconds(30));
        EXPECT_THROW(static_cast<void>(resolver.query("cache-disabled-stale.example", dns_record::A)),
                     system_exception);
    }
    {
        auto cfg = stub_config(server.port, milliseconds(80));
        dns_resolver resolver(cfg, ctx);
        resolver.set_max_udp_retries(0);
        resolver.set_serve_stale(seconds(30));
        EXPECT_THROW(static_cast<void>(resolver.query("stale-miss.example", dns_record::A)), system_exception);
    }
}

TEST(DnsStubResolver, CacheHitTriggersPrefetch) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.50", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(500));
    cfg.cache.prefetch_threshold = seconds(30);
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    resolver.set_cache_ttl(seconds(2));
    const auto first = resolver.query("prefetchhit.example", dns_record::A);
    ASSERT_TRUE(first.is_success());
    EXPECT_EQ(server.udp_requests.load(), 1);
    const auto second = resolver.query("prefetchhit.example", dns_record::A);
    ASSERT_TRUE(second.is_success());
    ASSERT_TRUE(wait_until([&]() { return resolver.cache_stats().inserts >= 2; }, seconds(5)));
    const auto third = resolver.query("prefetchhit.example", dns_record::A);
    ASSERT_TRUE(third.is_success());
    ASSERT_TRUE(wait_until([&]() { return resolver.cache_stats().inserts >= 3; }, seconds(5)));
    resolver.prefetch("prefetchhit.example", dns_record::A);
    ASSERT_TRUE(wait_until([&]() { return resolver.cache_stats().inserts >= 4; }, seconds(5)));
    EXPECT_GE(server.udp_requests.load(), 4);
}

TEST(DnsStubResolver, IterativeRejectsUnusableRootServers) {
    reactor ctx;
    auto cfg = stub_config(1, milliseconds(200));
    cfg.iterative = true;
    cfg.root_servers = {"not-an-ip"};
    cfg.use_hosts = false;
    dns_resolver resolver(cfg, ctx);
    EXPECT_THROW(static_cast<void>(resolver.query("noroots.example", dns_record::A)), dns_exception);
}

TEST_F(DnsRecursiveTest, IterativeReferralHandlesOddAuthorityRecords) {
    serve("127.0.0.1", [](const byte_vector& query) {
        byte_vector message = make_header_2(query, 0x8000, 0, 8, 3);
        add_record(message, "www.example.test", 1, 60, ipv4_rdata("10.9.9.9"));
        add_record(message, ".", 2, 60, encode_name("ns.root.test"));
        add_record(message, "test", 2, 60, encode_name("."));
        add_record(message, "test", 2, 60, encode_name("ns.test"));
        add_record(message, "test", 2, 60, encode_name("ns2.test"));
        add_record(message, "other.test", 2, 60, encode_name("ns.other.test"));
        add_record(message, "example.tesx", 2, 60, encode_name("ns.example.tesx"));
        add_record(message, "sub.www.example.test", 2, 60, encode_name("ns.sub.www.example.test"));
        add_record(message, "ns.test", 1, 60, ipv4_rdata("127.0.0.2"));
        add_record(message, "ns.test", 1, 60, ipv4_rdata("127.0.0.2"));
        add_record(message, "ns2.test", 1, 60, ipv4_rdata("127.0.0.2"));
        return message;
    });
    serve("127.0.0.2", [](const byte_vector& query) {
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [](const byte_vector& query) {
        byte_vector message = make_header_2(query, 0x8000, 0, 2, 1);
        add_record(message, "test", 2, 60, encode_name("ns.test"));
        add_record(message, "www.example.test", 2, 60, encode_name("ns4.test"));
        add_record(message, "ns4.test", 1, 60, ipv4_rdata("127.0.0.4"));
        return message;
    });
    serve("127.0.0.4", [](const byte_vector& query) { return make_answer(query, "www.example.test", "10.20.30.40"); });
    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_FALSE(result.answers.empty());
    EXPECT_EQ(result.answers[0].data, "10.20.30.40");
}

TEST_F(DnsRecursiveTest, RejectsNineCnameHops) {
    serve("127.0.0.1", [](const byte_vector& query) {
        const string name = question_name(query);
        for (int index = 0; index < 9; ++index) {
            const string from = "c" + to_string(index) + ".example";
            const string to = "c" + to_string(index + 1) + ".example";
            if (name == from) {
                return make_cname(query, from.view(), to.view());
            }
        }
        return make_servfail(query);
    });
    reactor ioc;
    dns_resolver resolver(config(), ioc);
    EXPECT_THROW(static_cast<void>(resolver.query("c0.example", dns_record::A)), dns_exception);
}

TEST_F(DnsRecursiveTest, FallsBackToNextRootOnServfail) {
    serve("127.0.0.1", [](const byte_vector& query) { return make_servfail(query); });
    serve("127.0.0.2", [](const byte_vector& query) { return make_answer(query, "rootfallback.example", "10.7.7.7"); });
    auto cfg = config();
    cfg.root_servers = {"127.0.0.1", "127.0.0.2"};
    reactor ioc;
    dns_resolver resolver(cfg, ioc);
    const auto result = resolver.query("rootfallback.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_FALSE(result.answers.empty());
    EXPECT_EQ(result.answers[0].data, "10.7.7.7");
}

TEST_F(DnsRecursiveTest, RequireDnssecRejectsUnsignedAnswer) {
    serve("127.0.0.1", [](const byte_vector& query) { return make_answer(query, "require.example", "10.8.8.8"); });
    reactor ioc;
    dns_resolver resolver(config(), ioc);
    resolver.set_require_dnssec(true);
    EXPECT_THROW(static_cast<void>(resolver.query("require.example", dns_record::A)), dns_exception);
}

TEST(DnsStubResolver, CaseRandomizationCanBeToggled) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.150", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    resolver.set_randomize_case(false);
    const auto plain = resolver.query("MiXeD.example", dns_record::A);
    ASSERT_TRUE(plain.is_success());
    resolver.set_randomize_case(true);
    const auto randomized = resolver.query("MiXeD2.example", dns_record::A);
    ASSERT_TRUE(randomized.is_success());
    EXPECT_EQ(server.udp_requests.load(), 2);
}

TEST(DnsConfig, RejectsMalformedServerPortDelimiters) {
    const vector<string> servers = {"127.0.0.1:!1", "[::1", "127.0.0.1:53:54"};
    for (const auto& server: servers) {
        dns_resolver::config cfg;
        cfg.server = server;
        reactor ctx;
        dns_resolver resolver(cfg, ctx);
        const auto health = resolver.server_health();
        ASSERT_EQ(health.size(), 1u) << server.view().data();
    }
}

TEST(DnsResolverFeatures, ResolveEndpointsRejectsNonNumericServiceCharacters) {
    const path hosts_path = path::current_path() / unique_test_name("dns_resolver_service_edges.txt").view();
    filesystem::remove(hosts_path);
    ASSERT_TRUE(filesystem::create_and_write(hosts_path, "127.0.0.1 svc.example\n"));
    reactor ctx;
    auto cfg = stub_config(1, milliseconds(200));
    cfg.use_hosts = true;
    cfg.hosts_file = hosts_path;
    cfg.server = "192.0.2.1";
    dns_resolver resolver(cfg, ctx);
    EXPECT_THROW(static_cast<void>(resolver.resolve_endpoints("svc.example", "!9", false)), dns_exception);
    EXPECT_THROW(static_cast<void>(resolver.resolve_endpoints("svc.example", "9!", false)), dns_exception);
    filesystem::remove(hosts_path);
}

TEST(DnsStubResolver, IterativeTcpClosedBeforeLengthPrefix) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) { return make_header_2(query, 0x8380, 0, 0, 0); };
    server.on_tcp = [](const byte_vector&) { return byte_vector(); };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.iterative = true;
    cfg.root_servers = {"127.0.0.1"};
    cfg.use_hosts = false;
    dns_resolver resolver(cfg, ctx);
    EXPECT_THROW(static_cast<void>(resolver.query("iterative-tcp-close.example", dns_record::A)), dns_exception);
}

TEST(DnsStubResolver, SequentialQueriesReuseSharedIo) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.151", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto first = resolver.query("reuse-one.example", dns_record::A);
    ASSERT_TRUE(first.is_success());
    const auto second = resolver.query("reuse-two.example", dns_record::A);
    ASSERT_TRUE(second.is_success());
    ASSERT_EQ(second.answers.size(), 1u);
    EXPECT_EQ(second.answers[0].data, "192.0.2.151");
    EXPECT_EQ(server.udp_requests.load(), 2);
}

TEST(DnsResolverFeatures, ParsesDnssecTrustAnchorNegativeKeyTag) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) { return make_servfail(query); };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port);
    cfg.dnssec_trust_anchors = {"-1 13 2 " + string(64, 'a'), "1 13 2 " + string(64, 'a')};
    dns_resolver resolver(cfg, ctx);
    resolver.set_validate_dnssec(true);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("anchor-negative.example", dns_record::A);
    EXPECT_EQ(result.response_code, dns_response::server_failure);
}

TEST(DnsStubResolver, TcpTruncatedBodyResetsPool) {
    resolver_stub_server server;
    server.on_tcp = [](const byte_vector&) { return byte_vector(5, 0x00); };
    server.tcp_declared_length = 20;
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(300));
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx, true);
    EXPECT_ANY_THROW(static_cast<void>(resolver.query("tcp-truncated-body.example", dns_record::A)));
}

TEST(DnsStubResolver, AsyncForcedTcpFailurePaths) {
    reactor ctx;
    {
        resolver_stub_server server;
        server.on_tcp = [](const byte_vector&) { return byte_vector(); };
        ASSERT_TRUE(server.start(true));
        auto cfg = stub_config(server.port, milliseconds(300));
        cfg.cache.enabled = false;
        dns_resolver resolver(cfg, ctx, true);
        resolver.set_max_udp_retries(0);
        const auto outcome =
                ::test::run(ctx, resolver.async_query("asynctcp-empty.example", dns_record::A), seconds(2));
        EXPECT_FALSE(outcome);
    }
    {
        resolver_stub_server server;
        server.on_tcp = [](const byte_vector&) { return byte_vector(12, 0x00); };
        ASSERT_TRUE(server.start(true));
        auto cfg = stub_config(server.port, milliseconds(300));
        cfg.cache.enabled = false;
        dns_resolver resolver(cfg, ctx, true);
        resolver.set_max_udp_retries(0);
        const auto outcome =
                ::test::run(ctx, resolver.async_query("asynctcp-malformed.example", dns_record::A), seconds(2));
        EXPECT_FALSE(outcome);
    }
    {
        resolver_stub_server server;
        server.on_tcp = [](const byte_vector&) { return byte_vector(5, 0x00); };
        server.tcp_declared_length = 20;
        ASSERT_TRUE(server.start(true));
        auto cfg = stub_config(server.port, milliseconds(300));
        cfg.cache.enabled = false;
        dns_resolver resolver(cfg, ctx, true);
        resolver.set_max_udp_retries(0);
        const auto outcome =
                ::test::run(ctx, resolver.async_query("asynctcp-truncated.example", dns_record::A), seconds(2));
        EXPECT_FALSE(outcome);
    }
}

TEST(DnsDohResolver, Http2SyncRejectsContentLengthMismatch) {
    dns_tls_server server;
    server.on_h2 = [](ssl_socket& socket, const byte_vector& query, const uint32_t stream_id,
                      http::hpack_encoder& encoder) {
        const byte_vector body = h2_answer_body(query, "192.0.2.121");
        vector<http::hpack_header_field> fields;
        fields.push_back({":status", "200"});
        fields.push_back({"content-length", to_string(body.size() + 1)});
        byte_vector frames = h2_headers_frame(encoder, stream_id, fields, false);
        h2_append(frames, h2_data_bytes(stream_id, body, true));
        h2_send(socket, frames);
    };
    ASSERT_TRUE(server.start(true, true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.doh_http2 = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    bool threw_dns_exception = false;
    try {
        static_cast<void>(resolver.query("h2-sync-mismatch.example", dns_record::A));
    } catch (const dns_exception& e) {
        threw_dns_exception = true;
        EXPECT_TRUE(string(e.what()).contains("HTTP/2 content-length mismatch")) << e.what();
    } catch (...) {
    }
    EXPECT_TRUE(threw_dns_exception);
}

TEST(DnsStubResolver, SourcePortRotatesAfterQueryThreshold) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.152", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(400));
    cfg.cache.enabled = false;
    cfg.use_hosts = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    uint16_t initial_port = 0;
    for (int index = 0; index < 128; ++index) {
        const string name = "rotate-" + to_string(index) + ".example";
        const auto result = resolver.query(name.view(), dns_record::A);
        ASSERT_TRUE(result.is_success()) << "index " << index;
        if (index == 0) {
            initial_port = server.last_client_port.load();
        }
        if (index < 127) {
            EXPECT_EQ(server.client_port_changes.load(), 0) << "index " << index;
        }
    }
    EXPECT_EQ(server.client_port_changes.load(), 1);
    EXPECT_NE(server.last_client_port.load(), initial_port);
    EXPECT_EQ(server.udp_requests.load(), 128);
}

TEST(DnsDohResolver, AsyncHttp1AbruptCloseWithOverlongContentLengthReturnsParseError) {
    dns_tls_server server;
    server.close_without_tls_shutdown = true;
    server.on_http = [](const string& request) {
        const byte_vector query = stub_http_body_query(request);
        if (query.empty()) {
            return string();
        }
        byte_vector dns = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.122", 60);
        dns.insert(dns.end(), answer.begin(), answer.end());
        const string body(reinterpret_cast<const char*>(dns.data()), dns.size());
        return string("HTTP/1.1 200 OK\r\nContent-Type: application/dns-message\r\nContent-Length: ") +
               to_string(dns.size() + 10) + "\r\nConnection: close\r\n\r\n" + body;
    };
    ASSERT_TRUE(server.start(true));
    reactor ctx;
    auto cfg = doh_config(server.port);
    cfg.doh_http2 = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto outcome =
            ::test::run(ctx, resolver.async_query("async-abrupt-overlong.example", dns_record::A), seconds(3));
    EXPECT_FALSE(outcome);
    if (!outcome) {
        EXPECT_EQ(outcome.error().value(), static_cast<int>(network_errc::parse_error));
        EXPECT_EQ(string(outcome.error().category().name()), "network");
    }
}

TEST(DnsStubResolver, AsyncQueriesWithManyPendingIdsSucceed) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.153", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    server.hold_udp_responses_until = 512;
    server.udp_response_pacing = running_on_valgrind() ? milliseconds(2) : milliseconds(0);
    server.idle_sleep = milliseconds(0);
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(6000));
    if (running_on_valgrind()) {
        cfg.timeout = milliseconds(60000);
    }
    cfg.cache.enabled = false;
    cfg.use_hosts = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    constexpr size_t total = 512;
    constexpr size_t wave_size = 16;
    vector<shared_ptr<::test::coroutine_state<dns_query_result>>> states;
    states.reserve(total);
    const auto start = steady_clock::now();
    for (size_t base = 0; base < total; base += wave_size) {
        const size_t count = (total - base) < wave_size ? (total - base) : wave_size;
        for (size_t index = 0; index < count; ++index) {
            auto state = make_shared<::test::coroutine_state<dns_query_result>>();
            states.push_back(state);
            detach(spawn(any_executor(ctx.get_executor()),
                         ::test::coroutine_body<dns_query_result>(
                                 resolver.async_query("q" + to_string(base + index), dns_record::A), state)));
        }
        const auto wave_deadline = steady_clock::now() + seconds(running_on_valgrind() ? 30 : 3);
        while (server.udp_requests.load() < static_cast<int>(base + count) && steady_clock::now() < wave_deadline) {
            ctx.run_one(10);
        }
        ASSERT_EQ(server.udp_requests.load(), static_cast<int>(base + count));
    }
    const auto deadline = steady_clock::now() + seconds(running_on_valgrind() ? 120 : 10);
    bool all_done = false;
    while (steady_clock::now() < deadline) {
        all_done = true;
        for (const auto& state: states) {
            if (!state->done) {
                all_done = false;
                break;
            }
        }
        if (all_done) {
            break;
        }
        ctx.run_one(20);
    }
    ASSERT_TRUE(all_done);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);
    for (size_t state_index = 0; state_index < states.size(); ++state_index) {
        const auto& state = states[state_index];
        ASSERT_TRUE(state->outcome.has_value());
        const auto& outcome = *state->outcome;
        ASSERT_TRUE(outcome) << "state " << state_index << ": " << outcome.error().message().data();
        ASSERT_EQ(outcome->answers.size(), 1u);
        EXPECT_EQ(outcome->answers[0].data, "192.0.2.153");
    }
    EXPECT_EQ(server.udp_requests.load(), 512);
    EXPECT_LT(elapsed.count(), running_on_valgrind() ? 120000 : 5000);
}

TEST(DnsStubResolver, TwoByteUdpResponseIsRejectedAsProtocolError) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) { return byte_vector{query[0], query[1]}; };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(300));
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto outcome = ::test::run(ctx, resolver.async_query("two-byte-udp.example", dns_record::A), seconds(2));
    EXPECT_FALSE(outcome);
    if (!outcome) {
        EXPECT_EQ(outcome.error().value(), static_cast<int>(errc::protocol_error));
    }
}

TEST(DnsStubResolver, ZeroTtlAnswerIsNotCached) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.154", 0);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(300));
    cfg.cache.enabled = true;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto result = resolver.query("zero-ttl.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    EXPECT_EQ(result.answers[0].data, "192.0.2.154");
    EXPECT_EQ(resolver.cache_stats().inserts, 0u);
}

TEST(DnsStubResolver, AsyncCookieNegotiationStopsAfterTwoAttempts) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8007, 0, 0, 1);
        const byte_vector opt = stub_opt_record(1U << edns::ext_rcode_shift, byte_vector());
        response.insert(response.end(), opt.begin(), opt.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(300));
    cfg.use_cookies = true;
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto outcome =
            ::test::run(ctx, resolver.async_query("async-cookie-limit.example", dns_record::A), seconds(2));
    EXPECT_FALSE(outcome);
    EXPECT_EQ(server.udp_requests.load(), 2);
}

TEST(DnsStubResolver, AsyncCookieExactServerCookieIsAccepted) {
    atomic<int> calls{0};
    resolver_stub_server server;
    server.on_udp = [&](const byte_vector& query) {
        byte_vector cookie;
        for (const auto& option: stub_query_options(query)) {
            if (option.code == edns::cookie) {
                cookie = option.data;
                break;
            }
        }
        if (calls.fetch_add(1) == 0) {
            const byte_vector server_part{0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18};
            cookie.insert(cookie.end(), server_part.begin(), server_part.end());
            byte_vector response = stub_response_header(query, 0x8007, 0, 0, 1);
            const byte_vector opt = stub_opt_record(1U << edns::ext_rcode_shift, svcb_param(edns::cookie, cookie));
            response.insert(response.end(), opt.begin(), opt.end());
            return response;
        }
        if (cookie.size() < 16) {
            byte_vector response = stub_response_header(query, 0x8007, 0, 0, 1);
            const byte_vector opt = stub_opt_record(1U << edns::ext_rcode_shift, byte_vector());
            response.insert(response.end(), opt.begin(), opt.end());
            return response;
        }
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.155", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(300));
    cfg.use_cookies = true;
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto outcome =
            ::test::run(ctx, resolver.async_query("async-cookie-exact.example", dns_record::A), seconds(2));
    ASSERT_TRUE(outcome);
    ASSERT_EQ(outcome->answers.size(), 1u);
    EXPECT_EQ(outcome->answers[0].data, "192.0.2.155");
    EXPECT_EQ(server.udp_requests.load(), 2);
}

TEST(DnsStubResolver, CookieUpdateAcceptsFortyByteServerCookie) {
    atomic<int> calls{0};
    resolver_stub_server server;
    server.on_udp = [&](const byte_vector& query) {
        const int call = calls.fetch_add(1);
        byte_vector cookie;
        for (const auto& option: stub_query_options(query)) {
            if (option.code == edns::cookie) {
                cookie = option.data;
                break;
            }
        }
        if (call == 0) {
            const byte_vector server_part(32, 0x5A);
            cookie.insert(cookie.end(), server_part.begin(), server_part.end());
            byte_vector response = stub_response_header(query, 0x8180, 1, 0, 1);
            const byte_vector answer = stub_a_answer("192.0.2.156", 60);
            response.insert(response.end(), answer.begin(), answer.end());
            const byte_vector opt = stub_opt_record(0, svcb_param(edns::cookie, cookie));
            response.insert(response.end(), opt.begin(), opt.end());
            return response;
        }
        if (cookie.size() != 40) {
            return stub_response_header(query, 0x8182, 0);
        }
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.156", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(300));
    cfg.use_cookies = true;
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const auto first = resolver.query("cookie-forty-one.example", dns_record::A);
    ASSERT_TRUE(first.is_success());
    const auto second = resolver.query("cookie-forty-two.example", dns_record::A);
    ASSERT_TRUE(second.is_success());
    ASSERT_EQ(second.answers.size(), 1u);
    EXPECT_EQ(second.answers[0].data, "192.0.2.156");
    EXPECT_EQ(calls.load(), 2);
}

TEST(DnsStubResolver, RandomizeCasePatternProcessesAllLetterRanges) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector& query) {
        byte_vector response = stub_response_header(query, 0x8180, 1);
        const byte_vector answer = stub_a_answer("192.0.2.158", 60);
        response.insert(response.end(), answer.begin(), answer.end());
        return response;
    };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(300));
    cfg.cache.enabled = false;
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    const string domain =
            string(60, 'a') + "." + string(60, 'z') + "." + string(60, 'A') + "." + string(60, 'Z') + ".example";
    const auto result = resolver.query(domain.view(), dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1u);
    const auto labels = result.answers[0].name.split('.', false);
    ASSERT_EQ(labels.size(), 5U);
    const auto has_char = [](const string& label, const char expected) {
        for (const char c: label) {
            if (c == expected) {
                return true;
            }
        }
        return false;
    };
    EXPECT_TRUE(has_char(labels[0], 'A'));
    EXPECT_TRUE(has_char(labels[1], 'Z'));
    EXPECT_TRUE(has_char(labels[2], 'a'));
    EXPECT_TRUE(has_char(labels[3], 'z'));
    EXPECT_EQ(server.udp_requests.load(), 1);
}

TEST(DnsStubResolver, DisabledServeStaleDoesNotCountStaleMiss) {
    resolver_stub_server server;
    server.on_udp = [](const byte_vector&) { return byte_vector(); };
    ASSERT_TRUE(server.start());
    reactor ctx;
    auto cfg = stub_config(server.port, milliseconds(120));
    cfg.cache.enabled = true;
    cfg.cache.serve_stale = seconds{0};
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    EXPECT_THROW(static_cast<void>(resolver.query("serve-stale-off.example", dns_record::A)), exception);
    const auto stats = resolver.cache_stats();
    EXPECT_EQ(stats.misses, 2u);
}
