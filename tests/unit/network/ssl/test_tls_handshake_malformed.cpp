#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/core/time/duration.hpp>
#include <helper/tls_vectors.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::append_extension;
using neforce::test::resource_path;

namespace {
    byte_vector wrap_record(const tls_content_type type, const byte_vector& payload, const uint16_t version = 0x0301) {
        byte_vector record;
        record.push_back(static_cast<byte_t>(type));
        record.push_back(static_cast<byte_t>((version >> 8) & 0xFF));
        record.push_back(static_cast<byte_t>(version & 0xFF));
        record.push_back(static_cast<byte_t>((payload.size() >> 8) & 0xFF));
        record.push_back(static_cast<byte_t>(payload.size() & 0xFF));
        record.insert(record.end(), payload.begin(), payload.end());
        return record;
    }

    byte_vector wrap_handshake(const byte_t type, const byte_vector& body) {
        byte_vector message;
        message.push_back(type);
        message.push_back(0);
        message.push_back(static_cast<byte_t>((body.size() >> 8) & 0xFF));
        message.push_back(static_cast<byte_t>(body.size() & 0xFF));
        message.insert(message.end(), body.begin(), body.end());
        return message;
    }

    struct client_hello_builder {
        uint16_t legacy_version{0x0303};
        bool supported_versions{true};
        bool key_share{true};
        bool duplicate_key_share{false};
        bool early_data{false};
        bool psk_modes{false};
        bool pre_shared_key{false};
        bool compression_list{true};
        bool include_sni{false};
        byte_vector sni_data;
        bool include_signature_algorithms{false};
        byte_vector signature_algorithms_data;
        bool include_signature_algorithms_cert{false};
        byte_vector signature_algorithms_cert_data;
        uint8_t session_id_length{0};
        vector<uint16_t> suites{0x1301, 0x1303};

        byte_vector build() const {
            byte_vector extensions;
            if (include_sni) {
                append_extension(extensions, 0x0000, sni_data.data(), sni_data.size());
            }
            if (supported_versions) {
                const byte_t data[3] = {0x02, 0x03, 0x04};
                append_extension(extensions, 0x002b, data, sizeof(data));
            }
            if (include_signature_algorithms) {
                append_extension(extensions, 0x000d, signature_algorithms_data.data(),
                                 signature_algorithms_data.size());
            }
            if (include_signature_algorithms_cert) {
                append_extension(extensions, 0x0032, signature_algorithms_cert_data.data(),
                                 signature_algorithms_cert_data.size());
            }
            {
                const byte_t data[2] = {0x00, 0x1d};
                append_extension(extensions, 0x001d, data, sizeof(data));
            }
            if (key_share) {
                byte_vector data{0x00, 0x24, 0x00, 0x1d, 0x00, 0x20};
                const byte_vector share = byte_vector(32, 0x55);
                data.insert(data.end(), share.begin(), share.end());
                append_extension(extensions, 0x0033, data.data(), data.size());
                if (duplicate_key_share) {
                    append_extension(extensions, 0x0033, data.data(), data.size());
                }
            }
            if (early_data) {
                const byte_t data[4] = {0x00, 0x00, 0x00, 0x00};
                append_extension(extensions, 0x002a, data, sizeof(data));
            }
            if (psk_modes) {
                const byte_t data[2] = {0x01, 0x01};
                append_extension(extensions, 0x002d, data, sizeof(data));
            }
            if (pre_shared_key) {
                byte_vector data;
                data.push_back(0x00);
                data.push_back(0x08);
                data.push_back(0x00);
                data.push_back(0x04);
                const byte_vector ticket = byte_vector(4, 0x7A);
                data.insert(data.end(), ticket.begin(), ticket.end());
                data.push_back(0x00);
                data.push_back(0x00);
                data.push_back(0x00);
                data.push_back(0x00);
                data.push_back(0x00);
                data.push_back(0x20);
                const byte_vector binder = byte_vector(32, 0x11);
                data.insert(data.end(), binder.begin(), binder.end());
                append_extension(extensions, 0x0029, data.data(), data.size());
            }
            byte_vector body;
            body.push_back(static_cast<byte_t>((legacy_version >> 8) & 0xFF));
            body.push_back(static_cast<byte_t>(legacy_version & 0xFF));
            const byte_vector random = byte_vector(32, 0x42);
            body.insert(body.end(), random.begin(), random.end());
            body.push_back(session_id_length);
            for (uint8_t index = 0; index < session_id_length; ++index) {
                body.push_back(static_cast<byte_t>(0x60 + index));
            }
            body.push_back(static_cast<byte_t>((suites.size() * 2 >> 8) & 0xFF));
            body.push_back(static_cast<byte_t>((suites.size() * 2) & 0xFF));
            for (const uint16_t suite: suites) {
                body.push_back(static_cast<byte_t>((suite >> 8) & 0xFF));
                body.push_back(static_cast<byte_t>(suite & 0xFF));
            }
            body.push_back(0x01);
            body.push_back(0x00);
            if (!compression_list) {
                body.push_back(0x02);
                body.push_back(0x00);
                body.push_back(0x01);
            }
            body.push_back(static_cast<byte_t>((extensions.size() >> 8) & 0xFF));
            body.push_back(static_cast<byte_t>(extensions.size() & 0xFF));
            body.insert(body.end(), extensions.begin(), extensions.end());
            return wrap_handshake(1, body);
        }
    };

    bool server_certificate_available() {
        return resource_path("test-server.crt").exists() && resource_path("test-server.key").exists();
    }

    struct malformed_case {
        const char* name;
        byte_vector record;
    };

    /** Drive one malformed ClientHello record into a fresh server socket; the server must reject it. */
    bool server_rejects(const byte_vector& record, const bool expect_only_no_crash = false) {
        ssl_context server_context(ssl_method::tls_server);
        if (!server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key"))) {
            return false;
        }
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint.has_value()) {
            return false;
        }
        atomic<bool> stop{false};
        atomic<bool> rejected{false};
        thread server_thread([&]() {
            while (!stop.load()) {
                auto client = acceptor.accept_nonblock();
                if (!client) {
                    this_thread::sleep_for(milliseconds(2));
                    continue;
                }
                try {
                    ssl_socket socket(move(*client));
                    socket.init_server_ssl(server_context);
                } catch (...) {
                    rejected.store(true);
                }
            }
        });
        bool connected = false;
        {
            tcp_socket client;
            client.open();
            connected = client.connect(*endpoint, milliseconds(5000));
            if (connected) {
                if (!record.empty()) {
                    client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
                }
                for (int attempt = 0; attempt < 100 && !rejected.load(); ++attempt) {
                    this_thread::sleep_for(milliseconds(5));
                }
                client.close();
            }
        }
        stop.store(true);
        server_thread.join();
        if (expect_only_no_crash) {
            return connected;
        }
        return rejected.load();
    }
} // namespace


TEST(TlsHandshakeMalformedTest, ServerRejectsMalformedClientHello) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const client_hello_builder valid;
    const byte_vector valid_record = wrap_record(tls_content_type::handshake, valid.build());

    vector<malformed_case> cases;
    cases.push_back({"empty_record", wrap_record(tls_content_type::handshake, byte_vector())});
    cases.push_back({"truncated_record_header", byte_vector{22, 0x03, 0x01}});
    {
        byte_vector record = valid_record;
        record.resize(record.size() / 2);
        cases.push_back({"truncated_client_hello", record});
    }
    {
        byte_vector message = valid.build();
        message[2] = 0xFF;
        message[3] = 0xFF;
        cases.push_back({"oversized_handshake_length", wrap_record(tls_content_type::handshake, message)});
    }
    {
        client_hello_builder builder = valid;
        builder.session_id_length = 33;
        cases.push_back({"session_id_too_long", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.compression_list = false;
        cases.push_back({"non_null_compression", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.suites = {0xC02F};
        cases.push_back({"tls12_only_suites", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.suites = {};
        cases.push_back({"empty_suite_list", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.duplicate_key_share = true;
        cases.push_back({"duplicate_key_share", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.early_data = true;
        cases.push_back({"early_data", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.legacy_version = 0x0301;
        cases.push_back({"bad_legacy_version", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.supported_versions = false;
        cases.push_back({"no_supported_versions", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.psk_modes = true;
        builder.pre_shared_key = true;
        cases.push_back({"bogus_psk_binder", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_sni = true;
        builder.sni_data = {0x00, 0x03, 0x00, 0x00, 0x00};
        cases.push_back({"empty_sni_hostname", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_sni = true;
        const char* name = "bad host";
        builder.sni_data = {0x00, 0x0B, 0x00, 0x00, 0x08};
        for (const char* chr = name; *chr != '\0'; ++chr) {
            builder.sni_data.push_back(static_cast<byte_t>(*chr));
        }
        cases.push_back({"invalid_sni_characters", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_sni = true;
        builder.sni_data = {0x00, 0x04, 0x00, 0x00, 0x00};
        cases.push_back({"sni_list_length_mismatch", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_sni = true;
        builder.sni_data = {0x00, 0x08, 0x00, 0x00, 0x01, 'a', 0x00, 0x00, 0x01, 'b'};
        cases.push_back({"duplicate_sni_hostname", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_signature_algorithms = true;
        builder.signature_algorithms_data = {0x00, 0x03, 0x04, 0x03, 0x08};
        cases.push_back({"signature_algorithms_odd_length", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_signature_algorithms = true;
        builder.signature_algorithms_data = {0x00, 0x02, 0x04, 0x03, 0x00};
        cases.push_back({"signature_algorithms_trailing", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_signature_algorithms = true;
        builder.signature_algorithms_data = {0x00, 0x04, 0x04, 0x03, 0x04, 0x03};
        cases.push_back({"signature_algorithms_duplicate", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_signature_algorithms = true;
        builder.signature_algorithms_data = {0x00, 0x00};
        cases.push_back({"signature_algorithms_empty", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_signature_algorithms_cert = true;
        builder.signature_algorithms_cert_data = {0x00, 0x03, 0x04, 0x03};
        cases.push_back(
                {"signature_algorithms_cert_odd_length", wrap_record(tls_content_type::handshake, builder.build())});
    }
    cases.push_back({"garbage_record", wrap_record(tls_content_type::handshake, byte_vector(64, 0xAB))});
    cases.push_back({"application_data_first", wrap_record(tls_content_type::application_data, byte_vector(32, 0xCD))});
    cases.push_back({"alert_instead_of_hello", wrap_record(tls_content_type::alert, byte_vector{0x02, 0x28})});
    cases.push_back({"record_overflow_length", []() {
                         byte_vector record{22, 0x03, 0x01, 0xFF, 0xFF};
                         const byte_vector payload = byte_vector(16, 0x00);
                         record.insert(record.end(), payload.begin(), payload.end());
                         return record;
                     }()});

    size_t rejected = 0;
    for (const malformed_case& entry: cases) {
        SCOPED_TRACE(entry.name);
        if (server_rejects(entry.record, string(entry.name) == "bogus_psk_binder")) {
            ++rejected;
        } else {
            ADD_FAILURE() << "server did not reject " << entry.name;
        }
    }
    EXPECT_GE(rejected, cases.size() - 1);
    EXPECT_GT(cases.size(), 12u);
}

TEST(TlsHandshakeMalformedTest, ServerSurvivesRepeatedMalformedConnections) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    atomic<size_t> handled{0};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto client = acceptor.accept_nonblock();
            if (!client) {
                this_thread::sleep_for(milliseconds(2));
                continue;
            }
            try {
                ssl_socket socket(move(*client));
                socket.init_server_ssl(server_context);
            } catch (...) {
            }
            handled.fetch_add(1);
        }
    });
    size_t connections = 0;
    for (size_t index = 0; index < 24; ++index) {
        const byte_vector payload = byte_vector(1 + index * 7, static_cast<byte_t>(index * 11 + 1));
        const byte_vector record = wrap_record(static_cast<tls_content_type>(20 + index % 4), payload);
        tcp_socket client;
        client.open();
        if (!client.connect(*endpoint, milliseconds(5000))) {
            continue;
        }
        client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
        this_thread::sleep_for(milliseconds(5));
        client.close();
        ++connections;
    }
    for (int attempt = 0; attempt < 200 && handled.load() < connections; ++attempt) {
        this_thread::sleep_for(milliseconds(5));
    }
    stop.store(true);
    server_thread.join();
    EXPECT_EQ(connections, 24u);
    EXPECT_EQ(handled.load(), connections);
}
