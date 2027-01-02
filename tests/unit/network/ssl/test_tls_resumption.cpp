#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/time/duration.hpp>
#include <helper/tls_vectors.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::append_extension;
using neforce::test::resource_path;

namespace {
    class loopback_server {
    public:
        loopback_server() {
            acceptor_.open(ip_address::loopback());
            endpoint_ = acceptor_.local_endpoint();
        }

        ~loopback_server() { acceptor_.close(); }

        NEFORCE_NODISCARD const ip_address& endpoint() const { return *endpoint_; }

        template <typename Handler>
        void run(const int count, Handler handler) {
            for (int index = 0; index < count; ++index) {
                handler(acceptor_.accept());
            }
        }

    private:
        tcp_acceptor acceptor_;
        optional<ip_address> endpoint_;
    };

    void echo(ssl_socket& socket) {
        char buffer[64];
        const ssize_t received = socket.receive({buffer, sizeof(buffer)});
        if (received > 0) {
            (void) socket.send_all({buffer, static_cast<size_t>(received)});
        }
    }

    bool receive_tls_record(tcp_socket& socket, byte_t& type, byte_vector& payload) {
        byte_vector header;
        header.resize(5);
        size_t received = 0;
        while (received < header.size()) {
            const ssize_t count =
                    socket.receive({reinterpret_cast<char*>(header.data()) + received, header.size() - received});
            if (count <= 0) {
                return false;
            }
            received += static_cast<size_t>(count);
        }
        const size_t length = (static_cast<size_t>(header[3]) << 8) | header[4];
        payload.resize(length);
        size_t body_received = 0;
        while (body_received < length) {
            const ssize_t count =
                    socket.receive({reinterpret_cast<char*>(payload.data()) + body_received, length - body_received});
            if (count <= 0) {
                return false;
            }
            body_received += static_cast<size_t>(count);
        }
        type = header[0];
        return true;
    }

    byte_vector make_sni_data(const string& hostname) {
        byte_vector name;
        byte_writer name_writer(name);
        name_writer.write_u8(0);
        name_writer.write_be16(static_cast<uint16_t>(hostname.size()));
        name_writer.write_bytes(reinterpret_cast<const byte_t*>(hostname.data()), hostname.size());
        byte_vector list;
        byte_writer list_writer(list);
        list_writer.write_be16(static_cast<uint16_t>(name.size()));
        list_writer.write_bytes(name);
        return list;
    }

    byte_vector make_tls12_client_hello(const byte_vector& random, const byte_vector& session_id,
                                        const vector<tls_cipher_suite>& suites, const byte_vector& extensions) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(0x0303);
        writer.write_bytes(random);
        writer.write_u8(static_cast<uint8_t>(session_id.size()));
        writer.write_bytes(session_id);
        writer.write_be16(static_cast<uint16_t>(suites.size() * 2));
        for (const tls_cipher_suite suite: suites) {
            writer.write_be16(static_cast<uint16_t>(suite));
        }
        writer.write_u8(1);
        writer.write_u8(0);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        byte_vector message;
        byte_writer message_writer(message);
        message_writer.write_u8(1);
        message_writer.write_be24(static_cast<uint32_t>(body.size()));
        message_writer.write_bytes(body);
        return message;
    }

    shared_ptr<tls_session> without_verification_metadata(const shared_ptr<tls_session>& session) {
        if (session == nullptr) {
            return nullptr;
        }
        const optional<tls_session> stripped = tls_session::create(
                session->version(), session->cipher_suite(), session->id(), session->secret(), session->ticket(),
                session->created(), session->lifetime(), session->extended_master_secret(), session->age_add(),
                session->client_certificate_fingerprint());
        if (!stripped) {
            return nullptr;
        }
        return make_shared<tls_session>(*stripped);
    }
} // namespace


TEST(TlsResumptionTest, Tls13SessionTicketIsOfferedAndReused) {
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_cert, server_key));
    server_ctx.enable_session_reuse(true);

    loopback_server server;
    thread server_thread([&]() {
        server.run(2, [&](auto client) {
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    client_ctx.enable_session_reuse(true);
    const char* message = "ping";

    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost");
        client.send_all({message, 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        const shared_ptr<tls_session> session = client.get_ssl_stream().session();
        ASSERT_TRUE(session != nullptr);
        EXPECT_TRUE(session->resumable());
        EXPECT_EQ(session->version(), tls_version::tls_1_3);
        exported = session;
        ASSERT_TRUE(exported != nullptr);
        client.close();
    }

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
    client.init_client_ssl(client_ctx, "localhost", exported);
    EXPECT_TRUE(client.get_ssl_stream().session_reused());
    client.close();
    server_thread.join();
}

TEST(TlsResumptionTest, Tls12SessionIdIsResumed) {
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_cert, server_key));
    server_ctx.set_max_version(tls_version::tls_1_2);
    server_ctx.enable_tls12_short_connection_acceleration(true);

    loopback_server server;
    thread server_thread([&]() {
        server.run(2, [&](auto client) {
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    client_ctx.set_max_version(tls_version::tls_1_2);
    client_ctx.enable_tls12_short_connection_acceleration(true);
    const char* message = "ping";

    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost");
        client.send_all({message, 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        EXPECT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_2);
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        const shared_ptr<tls_session> session = client.get_ssl_stream().session();
        ASSERT_TRUE(session != nullptr);
        EXPECT_TRUE(session->resumable());
        EXPECT_EQ(session->version(), tls_version::tls_1_2);
        EXPECT_TRUE(session->extended_master_secret());
        exported = session;
        ASSERT_TRUE(exported != nullptr);
        client.close();
    }

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
    client.init_client_ssl(client_ctx, "localhost", exported);
    EXPECT_TRUE(client.get_ssl_stream().session_reused());
    client.close();
    server_thread.join();
}

TEST(TlsFallbackTest, Tls13ClientFallsBackToTls12Server) {
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_cert, server_key));
    server_ctx.set_max_version(tls_version::tls_1_2);

    loopback_server server;
    thread server_thread([&]() {
        server.run(1, [&](auto client) {
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    const char* text = "ping";

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
    client.init_client_ssl(client_ctx, "localhost");
    EXPECT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_2);
    client.send_all({text, 4});
    char buffer[16];
    ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
    EXPECT_EQ(string_view(buffer, 4), "ping");
    client.close();
    server_thread.join();
}

TEST(TlsClientCertificateTest, Tls13MutualAuthenticationSucceeds) {
    const path server_certificate = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path server_private_key = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path client_certificate = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path client_private_key = test::resource_path("crypto/ecc-dtls/client-rsa.key");
    const path ca_certificate = test::resource_path("crypto/ecc-dtls/ca.crt");
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_certificate, server_private_key));
    ASSERT_TRUE(server_ctx.load_verify_locations(ca_certificate, path()));
    server_ctx.require_client_certificate();
    server_ctx.set_revocation_policy(ssl_revocation_policy::strict);

    loopback_server server;
    thread server_thread([&]() {
        server.run(1, [&](auto client) {
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(client_ctx.load_certificate(client_certificate, client_private_key));
    const char* text = "ping";

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
    client.init_client_ssl(client_ctx, "localhost");
    client.send_all({text, 4});
    char buffer[16];
    ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
    EXPECT_EQ(string_view(buffer, 4), "ping");
    client.close();
    server_thread.join();
}

TEST(TlsClientCertificateTest, Tls12MutualAuthenticationSucceeds) {
    const path server_certificate = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path server_private_key = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path client_certificate = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path client_private_key = test::resource_path("crypto/ecc-dtls/client-rsa.key");
    const path ca_certificate = test::resource_path("crypto/ecc-dtls/ca.crt");
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_certificate, server_private_key));
    ASSERT_TRUE(server_ctx.load_verify_locations(ca_certificate, path()));
    server_ctx.set_max_version(tls_version::tls_1_2);
    server_ctx.require_client_certificate();
    server_ctx.set_revocation_policy(ssl_revocation_policy::strict);

    loopback_server server;
    thread server_thread([&]() {
        server.run(1, [&](auto client) {
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    client_ctx.set_max_version(tls_version::tls_1_2);
    ASSERT_TRUE(client_ctx.load_certificate(client_certificate, client_private_key));
    const char* text = "ping";

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
    client.init_client_ssl(client_ctx, "localhost");
    client.send_all({text, 4});
    char buffer[16];
    ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
    EXPECT_EQ(string_view(buffer, 4), "ping");
    client.close();
    server_thread.join();
}

TEST(TlsResumptionTest, Tls12SessionIsNotResumedAcrossDifferentSni) {
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_cert, server_key));
    server_ctx.set_max_version(tls_version::tls_1_2);
    server_ctx.enable_tls12_short_connection_acceleration(true);

    loopback_server server;
    thread server_thread([&]() {
        server.run(2, [&](auto client) {
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    client_ctx.set_max_version(tls_version::tls_1_2);
    client_ctx.enable_tls12_short_connection_acceleration(true);
    const char* message = "ping";

    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost");
        client.send_all({message, 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        exported = client.get_ssl_stream().session();
        ASSERT_TRUE(exported != nullptr);
        client.close();
    }

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
    client.init_client_ssl(client_ctx, "other.example", exported);
    EXPECT_FALSE(client.get_ssl_stream().session_reused());
    client.close();
    server_thread.join();
}

TEST(TlsResumptionTest, Tls12SessionIsNotResumedAcrossDifferentAlpn) {
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_cert, server_key));
    server_ctx.set_max_version(tls_version::tls_1_2);
    server_ctx.enable_tls12_short_connection_acceleration(true);
    server_ctx.set_alpn_protos({"http/1.1", "h2"});

    loopback_server server;
    thread server_thread([&]() {
        server.run(2, [&](auto client) {
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    client_ctx.set_max_version(tls_version::tls_1_2);
    client_ctx.enable_tls12_short_connection_acceleration(true);
    client_ctx.set_alpn_protos({"http/1.1"});
    const char* message = "ping";

    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost");
        EXPECT_EQ(client.get_alpn_negotiated(), "http/1.1");
        client.send_all({message, 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        exported = client.get_ssl_stream().session();
        ASSERT_TRUE(exported != nullptr);
        client.close();
    }

    client_ctx.set_alpn_protos({"h2"});
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
    client.init_client_ssl(client_ctx, "localhost", exported);
    EXPECT_EQ(client.get_alpn_negotiated(), "h2");
    EXPECT_FALSE(client.get_ssl_stream().session_reused());
    client.close();
    server_thread.join();
}

TEST(TlsResumptionTest, Tls12SessionRequiresMatchingExtendedMasterSecret) {
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_cert, server_key));
    server_ctx.set_max_version(tls_version::tls_1_2);
    server_ctx.enable_tls12_short_connection_acceleration(true);

    atomic<int> served{0};
    atomic<bool> resumed_observed{false};
    loopback_server server;
    thread server_thread([&]() {
        server.run(2, [&](auto client) {
            const int index = served.fetch_add(1);
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                if (index == 0) {
                    echo(socket);
                }
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    client_ctx.set_max_version(tls_version::tls_1_2);
    client_ctx.enable_tls12_short_connection_acceleration(true);
    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost");
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        exported = client.get_ssl_stream().session();
        ASSERT_TRUE(exported != nullptr);
        ASSERT_EQ(exported->id().size(), 32u);
        client.close();
    }

    byte_vector session_id;
    session_id.assign(exported->id().begin(), exported->id().end());
    byte_vector random(32, 0x33);
    byte_vector extensions;
    const byte_vector sni = make_sni_data("localhost");
    append_extension(extensions, 0x0000, sni.data(), sni.size());
    const vector<tls_cipher_suite> suites{tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256};
    const byte_vector hello = make_tls12_client_hello(random, session_id, suites, extensions);

    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
    byte_vector record;
    record.push_back(22);
    record.push_back(0x03);
    record.push_back(0x01);
    record.push_back(static_cast<byte_t>((hello.size() >> 8) & 0xFF));
    record.push_back(static_cast<byte_t>(hello.size() & 0xFF));
    record.insert(record.end(), hello.begin(), hello.end());
    client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});

    byte_t first_type = 0;
    byte_vector first_payload;
    ASSERT_TRUE(receive_tls_record(client, first_type, first_payload));
    EXPECT_EQ(first_type, 22);
    ASSERT_GE(first_payload.size(), 4u);
    EXPECT_EQ(first_payload[0], 2);

    byte_t second_type = 0;
    byte_vector second_payload;
    ASSERT_TRUE(receive_tls_record(client, second_type, second_payload));
    if (second_type == 22 && !second_payload.empty() && second_payload[0] == 11) {
        resumed_observed.store(false);
    } else {
        resumed_observed.store(true);
    }
    client.close();
    server_thread.join();
    EXPECT_FALSE(resumed_observed.load());
}

TEST(TlsResumptionTest, Tls13ExporterWorksAcrossResumption) {
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_cert, server_key));
    server_ctx.enable_session_reuse(true);
    const string label("resumption-exporter");
    const byte_t context[3] = {1, 2, 3};
    const const_byte_view context_view(context, sizeof(context));
    const size_t length = 32;
    byte_vector server_exports[2];
    atomic<int> served{0};
    loopback_server server;
    thread server_thread([&]() {
        server.run(2, [&](auto client) {
            const int index = served.fetch_add(1);
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                if (index >= 0 && index < 2) {
                    server_exports[index] =
                            socket.get_ssl_stream().export_keying_material(label.view(), context_view, length);
                }
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    client_ctx.enable_session_reuse(true);
    const char* message = "ping";
    byte_vector client_exports[2];
    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost");
        client_exports[0] = client.get_ssl_stream().export_keying_material(label.view(), context_view, length);
        client.send_all({message, 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        exported = client.get_ssl_stream().session();
        ASSERT_TRUE(exported != nullptr);
        client.close();
    }
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost", exported);
        EXPECT_TRUE(client.get_ssl_stream().session_reused());
        client_exports[1] = client.get_ssl_stream().export_keying_material(label.view(), context_view, length);
        client.send_all({message, 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        client.close();
    }
    server_thread.join();
    EXPECT_EQ(client_exports[0].size(), length);
    EXPECT_EQ(client_exports[1].size(), length);
    EXPECT_EQ(client_exports[0], server_exports[0]);
    EXPECT_EQ(client_exports[1], server_exports[1]);
}

TEST(TlsResumptionTest, Tls12ResumedConnectionRestoresPeerCertificate) {
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_cert, server_key));
    server_ctx.set_max_version(tls_version::tls_1_2);
    server_ctx.enable_tls12_short_connection_acceleration(true);

    loopback_server server;
    thread server_thread([&]() {
        server.run(2, [&](auto client) {
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    client_ctx.set_max_version(tls_version::tls_1_2);
    client_ctx.enable_tls12_short_connection_acceleration(true);

    shared_ptr<tls_session> exported;
    byte_vector original_der;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost");
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        const x509_cert original = client.get_ssl_stream().peer_certificate();
        ASSERT_TRUE(original.is_valid());
        original_der = original.der();
        exported = client.get_ssl_stream().session();
        ASSERT_TRUE(exported != nullptr);
        EXPECT_FALSE(exported->peer_certificates().empty());
        client.close();
    }

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
    client.init_client_ssl(client_ctx, "localhost", exported);
    EXPECT_TRUE(client.get_ssl_stream().session_reused());
    const x509_cert restored = client.get_ssl_stream().peer_certificate();
    EXPECT_TRUE(restored.is_valid());
    EXPECT_EQ(restored.der(), original_der);
    client.close();
    server_thread.join();
}

TEST(TlsResumptionTest, Tls13ResumedConnectionRestoresPeerCertificate) {
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_cert, server_key));
    server_ctx.enable_session_reuse(true);

    loopback_server server;
    thread server_thread([&]() {
        server.run(2, [&](auto client) {
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    client_ctx.enable_session_reuse(true);

    shared_ptr<tls_session> exported;
    byte_vector original_der;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost");
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        const x509_cert original = client.get_ssl_stream().peer_certificate();
        ASSERT_TRUE(original.is_valid());
        original_der = original.der();
        exported = client.get_ssl_stream().session();
        ASSERT_TRUE(exported != nullptr);
        EXPECT_FALSE(exported->peer_certificates().empty());
        client.close();
    }

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
    client.init_client_ssl(client_ctx, "localhost", exported);
    EXPECT_TRUE(client.get_ssl_stream().session_reused());
    const x509_cert restored = client.get_ssl_stream().peer_certificate();
    EXPECT_TRUE(restored.is_valid());
    EXPECT_EQ(restored.der(), original_der);
    client.close();
    server_thread.join();
}

TEST(TlsResumptionTest, Tls12ServerResumesWithoutClientCertificate) {
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_cert, server_key));
    server_ctx.set_max_version(tls_version::tls_1_2);
    server_ctx.enable_tls12_short_connection_acceleration(true);

    atomic<int> served{0};
    atomic<bool> first_reused{true};
    atomic<bool> second_reused{false};
    atomic<bool> first_has_peer_certificate{true};
    atomic<bool> second_has_peer_certificate{true};
    loopback_server server;
    thread server_thread([&]() {
        server.run(2, [&](auto client) {
            const int index = served.fetch_add(1);
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                const bool reused = socket.session_reused();
                const bool has_peer_certificate = socket.get_ssl_stream().peer_certificate().is_valid();
                if (index == 0) {
                    first_reused.store(reused);
                    first_has_peer_certificate.store(has_peer_certificate);
                } else {
                    second_reused.store(reused);
                    second_has_peer_certificate.store(has_peer_certificate);
                }
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    client_ctx.set_max_version(tls_version::tls_1_2);
    client_ctx.enable_tls12_short_connection_acceleration(true);

    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost");
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        exported = client.get_ssl_stream().session();
        ASSERT_TRUE(exported != nullptr);
        client.close();
    }

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
    client.init_client_ssl(client_ctx, "localhost", exported);
    EXPECT_TRUE(client.get_ssl_stream().session_reused());
    client.close();
    server_thread.join();
    EXPECT_FALSE(first_reused.load());
    EXPECT_TRUE(second_reused.load());
    EXPECT_FALSE(first_has_peer_certificate.load());
    EXPECT_FALSE(second_has_peer_certificate.load());
}

TEST(TlsResumptionTest, Tls13CachedVerificationMismatchFallsBack) {
    const path test_cert = resource_path("test-server.crt");
    const path test_key = resource_path("test-server.key");
    if (!test_cert.exists() || !test_key.exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(test_cert, test_key));
    server_ctx.enable_session_reuse(true);

    loopback_server server;
    thread server_thread([&]() {
        server.run(4, [&](auto client) {
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::peer);
    ASSERT_TRUE(client_ctx.load_verify_locations(test_cert, path()));
    client_ctx.enable_session_reuse(true);
    client_ctx.set_revocation_policy(ssl_revocation_policy::strict);

    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost");
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        exported = client.get_ssl_stream().session();
        ASSERT_TRUE(exported != nullptr);
        client.close();
    }
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "127.0.0.1", exported);
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        client.close();
    }
    {
        const shared_ptr<tls_session> stripped = without_verification_metadata(exported);
        ASSERT_TRUE(stripped != nullptr);
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost", stripped);
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        client.close();
    }
    {
        ssl_context required_ctx(ssl_method::tls_client);
        required_ctx.set_verify_mode(ssl_verify::peer);
        ASSERT_TRUE(required_ctx.load_verify_locations(test_cert, path()));
        required_ctx.enable_session_reuse(true);
        required_ctx.set_revocation_policy(ssl_revocation_policy::required);
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(required_ctx, "localhost", exported);
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        client.close();
    }
    server_thread.join();
}

TEST(TlsResumptionTest, Tls12CachedVerificationMismatchFallsBack) {
    const path test_cert = resource_path("test-server.crt");
    const path test_key = resource_path("test-server.key");
    if (!test_cert.exists() || !test_key.exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(test_cert, test_key));
    server_ctx.set_max_version(tls_version::tls_1_2);
    server_ctx.enable_tls12_short_connection_acceleration(true);
    server_ctx.enable_session_reuse(true);

    loopback_server server;
    thread server_thread([&]() {
        server.run(4, [&](auto client) {
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::peer);
    ASSERT_TRUE(client_ctx.load_verify_locations(test_cert, path()));
    client_ctx.set_max_version(tls_version::tls_1_2);
    client_ctx.enable_tls12_short_connection_acceleration(true);
    client_ctx.enable_session_reuse(true);
    client_ctx.set_revocation_policy(ssl_revocation_policy::strict);

    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost");
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        exported = client.get_ssl_stream().session();
        ASSERT_TRUE(exported != nullptr);
        client.close();
    }
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "127.0.0.1", exported);
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        client.close();
    }
    {
        const shared_ptr<tls_session> stripped = without_verification_metadata(exported);
        ASSERT_TRUE(stripped != nullptr);
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(client_ctx, "localhost", stripped);
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        client.close();
    }
    {
        ssl_context required_ctx(ssl_method::tls_client);
        required_ctx.set_verify_mode(ssl_verify::peer);
        ASSERT_TRUE(required_ctx.load_verify_locations(test_cert, path()));
        required_ctx.set_max_version(tls_version::tls_1_2);
        required_ctx.enable_tls12_short_connection_acceleration(true);
        required_ctx.enable_session_reuse(true);
        required_ctx.set_revocation_policy(ssl_revocation_policy::required);
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(required_ctx, "localhost", exported);
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        client.close();
    }
    server_thread.join();
}

TEST(TlsResumptionTest, Tls13ClientCertificateChangeFallsBack) {
    const path test_cert = resource_path("test-server.crt");
    const path test_key = resource_path("test-server.key");
    const path ca_path = resource_path("crypto/ecc-dtls/ca.crt");
    const path first_cert = resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path first_key = resource_path("crypto/ecc-dtls/client-rsa.key");
    const path second_cert = resource_path("crypto/ecc-dtls/client-ec.crt");
    const path second_key = resource_path("crypto/ecc-dtls/client-ec.key");
    if (!test_cert.exists() || !test_key.exists() || !ca_path.exists() || !first_cert.exists() || !first_key.exists() ||
        !second_cert.exists() || !second_key.exists()) {
        GTEST_SKIP() << "mTLS fixtures are missing";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(test_cert, test_key));
    ASSERT_TRUE(server_ctx.load_verify_locations(ca_path, path()));
    server_ctx.require_client_certificate();
    server_ctx.set_revocation_policy(ssl_revocation_policy::strict);

    loopback_server server;
    thread server_thread([&]() {
        server.run(2, [&](auto client) {
            try {
                ssl_socket socket(move(client));
                socket.init_server_ssl(server_ctx);
                echo(socket);
                socket.close();
            } catch (...) {
            }
        });
    });

    ssl_context first_ctx(ssl_method::tls_client);
    first_ctx.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(first_ctx.load_certificate(first_cert, first_key));
    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(first_ctx, "localhost");
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        exported = client.get_ssl_stream().session();
        ASSERT_TRUE(exported != nullptr);
        EXPECT_EQ(exported->client_certificate_fingerprint().size(), 32u);
        client.close();
    }

    ssl_context second_ctx(ssl_method::tls_client);
    second_ctx.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(second_ctx.load_certificate(second_cert, second_key));
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
        client.init_client_ssl(second_ctx, "localhost", exported);
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        client.close();
    }
    server_thread.join();
}
