#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/time/duration.hpp>
#include <gtest/gtest.h>
#include "../../../helper/utils.hpp"
using namespace neforce;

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

    void* exported = nullptr;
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
        exported = client.get_ssl_stream().export_session();
        ASSERT_TRUE(exported != nullptr);
        client.close();
    }

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
    client.init_client_ssl(client_ctx, "localhost", exported);
    EXPECT_TRUE(client.get_ssl_stream().session_reused());
    client.close();
    ssl_stream::free_session(exported);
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

    void* exported = nullptr;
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
        exported = client.get_ssl_stream().export_session();
        ASSERT_TRUE(exported != nullptr);
        client.close();
    }

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(server.endpoint(), milliseconds(5000)));
    client.init_client_ssl(client_ctx, "localhost", exported);
    EXPECT_TRUE(client.get_ssl_stream().session_reused());
    client.close();
    ssl_stream::free_session(exported);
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
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_ctx.load_verify_locations(server_cert, path()));
    server_ctx.require_client_certificate();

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
    ASSERT_TRUE(client_ctx.load_certificate(server_cert, server_key));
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
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_ctx.load_verify_locations(server_cert, path()));
    server_ctx.set_max_version(tls_version::tls_1_2);
    server_ctx.require_client_certificate();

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
    ASSERT_TRUE(client_ctx.load_certificate(server_cert, server_key));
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
