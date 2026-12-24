#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <helper/async.hpp>
#include <helper/network_helpers.hpp>
#include <helper/tls_vectors.hpp>
#include <gtest/gtest.h>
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
        uint16_t port{0};
        thread worker;
        function<byte_vector(const byte_vector&)> on_udp;
        function<byte_vector(const byte_vector&)> on_tcp;

        ~resolver_stub_server() { finish(); }

        bool start(const bool with_tcp = false) {
            udp.open(ip_family::inet4);
            bool bound = false;
            for (int attempt = 0; attempt < 10 && !bound; ++attempt) {
                try {
                    udp.bind(*ip_address::parse(bind_address, ports{0}));
                    bound = true;
                } catch (...) {
                }
            }
            if (!bound) {
                return false;
            }
            const auto endpoint = udp.local_endpoint();
            if (!endpoint) {
                return false;
            }
            port = endpoint->port().value();
            udp.set_nonblocking(true);
            if (with_tcp) {
                tcp = make_unique<tcp_acceptor>();
                const auto tcp_address = ip_address::parse(bind_address, ports{port});
                if (!tcp_address) {
                    return false;
                }
                tcp->open(*tcp_address);
                tcp->set_nonblocking(true);
            }
            worker = thread([this]() { serve(); });
            return true;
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
                        const byte_vector query(buffer.begin(), buffer.begin() + received.first);
                        if (on_udp) {
                            const byte_vector response = on_udp(query);
                            if (!response.empty()) {
                                udp.send_to(memory_view<const char>(reinterpret_cast<const char*>(response.data()),
                                                                    response.size()),
                                            received.second);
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
                    this_thread::sleep_for(milliseconds(2));
                }
            }
        }

        void serve_tcp(tcp_socket client) {
            try {
                client.set_nonblocking(false);
                client.set_receive_timeout(milliseconds(200));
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
                    writer.write_be16(static_cast<uint16_t>(response.size())).write_bytes(response);
                    client.send_all(
                            memory_view<const char>(reinterpret_cast<const char*>(framed.data()), framed.size()));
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

    struct dns_tls_server {
        ssl_context context{ssl_method::tls_server};
        tcp_acceptor acceptor;
        thread worker;
        atomic<bool> stop{false};
        atomic<int> accepts{0};
        atomic<int> requests{0};
        bool tls_http{false};
        function<string(const string&)> on_http;
        function<byte_vector(const byte_vector&)> on_dns;

        ~dns_tls_server() { finish(); }

        bool start(const bool http_mode) {
            tls_http = http_mode;
            if (!context.load_certificate(neforce::test::resource_path("test-server.crt"),
                                          neforce::test::resource_path("test-server.key"))) {
                return false;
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
                        socket.init_server_ssl(context, milliseconds(2000));
                        if (tls_http) {
                            serve_http(socket);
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

        void serve_http(ssl_socket& socket) {
            try {
                socket.set_receive_timeout(milliseconds(2000));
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

TEST(DnsStubResolver, HostsSearchCandidatesAndSortlist) {
    const path hosts_path = path::current_path() / "dns_resolver_hosts_features.txt";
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
    auto cfg = stub_config(1, milliseconds(100));
    cfg.use_hosts = true;
    cfg.hosts_file = hosts_path;
    cfg.server = "192.0.2.1";
    cfg.search_domains = {"example.com", "other.example"};
    cfg.ndots = 1;
    dns_resolver resolver(cfg, ctx);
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

    const path sort_hosts = path::current_path() / "dns_resolver_hosts_sortlist.txt";
    filesystem::remove(sort_hosts);
    ASSERT_TRUE(filesystem::create_and_write(sort_hosts, "10.1.1.1 sorted.example\n"
                                                         "192.168.2.2 sorted.example\n"
                                                         "2001:db8::9 sorted.example\n"));
    auto sort_cfg = stub_config(1, milliseconds(100));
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
    auto connected = dns_resolver::connect_endpoints(endpoints, milliseconds(1000), milliseconds(10));
    ASSERT_NE(connected, nullptr);
    EXPECT_TRUE(connected->is_open());
    connected->close();

    const path hosts_path = path::current_path() / "dns_resolver_hosts_connect.txt";
    filesystem::remove(hosts_path);
    ASSERT_TRUE(filesystem::create_and_write(hosts_path, "127.0.0.1 connect.example\n"));
    reactor ctx;
    auto cfg = stub_config(1, milliseconds(100));
    cfg.use_hosts = true;
    cfg.hosts_file = hosts_path;
    cfg.server = "192.0.2.1";
    dns_resolver resolver(cfg, ctx);
    resolver.set_max_udp_retries(0);
    auto via_host = resolver.connect_host("connect.example", to_string(up).view(), milliseconds(1000), false);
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
    dns_resolver resolver(doh_config(server.port), ctx);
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
    dns_resolver resolver(doh_config(server.port), ctx);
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
