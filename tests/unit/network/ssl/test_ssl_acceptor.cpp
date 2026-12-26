#include <NeForce/network/ssl/ssl_acceptor.hpp>
#include <NeForce/network/ssl/sni_manager.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/time/duration.hpp>
#ifndef NEFORCE_PLATFORM_WINDOWS
#    include <sys/socket.h>
#endif
#include <helper/async.hpp>
#include <helper/tls_vectors.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::resource_path;

namespace {
    byte_vector make_name_entry(const uint8_t type, const string& name) {
        byte_vector entry;
        entry.push_back(type);
        entry.push_back(static_cast<byte_t>((name.size() >> 8) & 0xFF));
        entry.push_back(static_cast<byte_t>(name.size() & 0xFF));
        entry.insert(entry.end(), name.begin(), name.end());
        return entry;
    }

    byte_vector make_sni_value(const byte_vector& entries) {
        byte_vector value;
        value.push_back(static_cast<byte_t>((entries.size() >> 8) & 0xFF));
        value.push_back(static_cast<byte_t>(entries.size() & 0xFF));
        value.insert(value.end(), entries.begin(), entries.end());
        return value;
    }

    byte_vector make_extension_block(const uint16_t type, const byte_vector& value) {
        byte_vector extension;
        extension.push_back(static_cast<byte_t>((type >> 8) & 0xFF));
        extension.push_back(static_cast<byte_t>(type & 0xFF));
        extension.push_back(static_cast<byte_t>((value.size() >> 8) & 0xFF));
        extension.push_back(static_cast<byte_t>(value.size() & 0xFF));
        extension.insert(extension.end(), value.begin(), value.end());
        return extension;
    }

    byte_vector make_client_hello_body(const byte_vector& extensions) {
        byte_vector body;
        body.push_back(0x03);
        body.push_back(0x03);
        for (int index = 0; index < 32; ++index) {
            body.push_back(0x42);
        }
        body.push_back(0x00);
        body.push_back(0x00);
        body.push_back(0x02);
        body.push_back(0x13);
        body.push_back(0x01);
        body.push_back(0x01);
        body.push_back(0x00);
        body.push_back(static_cast<byte_t>((extensions.size() >> 8) & 0xFF));
        body.push_back(static_cast<byte_t>(extensions.size() & 0xFF));
        body.insert(body.end(), extensions.begin(), extensions.end());
        return body;
    }

    byte_vector make_tls12_client_hello_body(const byte_vector& extensions) {
        byte_vector body;
        body.push_back(0x03);
        body.push_back(0x03);
        for (int index = 0; index < 32; ++index) {
            body.push_back(0x42);
        }
        body.push_back(0x00);
        body.push_back(0x00);
        body.push_back(0x04);
        body.push_back(0xC0);
        body.push_back(0x2F);
        body.push_back(0xC0);
        body.push_back(0x2B);
        body.push_back(0x01);
        body.push_back(0x00);
        body.push_back(static_cast<byte_t>((extensions.size() >> 8) & 0xFF));
        body.push_back(static_cast<byte_t>(extensions.size() & 0xFF));
        body.insert(body.end(), extensions.begin(), extensions.end());
        return body;
    }

    byte_vector with_tail(const byte_vector& prefix, const byte_vector& tail) {
        byte_vector out = prefix;
        out.insert(out.end(), tail.begin(), tail.end());
        return out;
    }

    byte_vector wrap_client_hello(const byte_vector& body) {
        byte_vector message;
        message.push_back(1);
        message.push_back(static_cast<byte_t>((body.size() >> 16) & 0xFF));
        message.push_back(static_cast<byte_t>((body.size() >> 8) & 0xFF));
        message.push_back(static_cast<byte_t>(body.size() & 0xFF));
        message.insert(message.end(), body.begin(), body.end());
        byte_vector record;
        record.push_back(22);
        record.push_back(0x03);
        record.push_back(0x01);
        record.push_back(static_cast<byte_t>((message.size() >> 8) & 0xFF));
        record.push_back(static_cast<byte_t>(message.size() & 0xFF));
        record.insert(record.end(), message.begin(), message.end());
        return record;
    }

    shared_ptr<sni_manager> make_sni_table() {
        shared_ptr<sni_manager> manager = make_shared<sni_manager>();
        ssl_context special(ssl_method::tls_server);
        manager->add_host("special.example", move(special));
        ssl_context short_name(ssl_method::tls_server);
        manager->add_host("a", move(short_name));
        ssl_context invalid_source(ssl_method::tls_server);
        ssl_context invalid = move(invalid_source);
        manager->add_host("bad.example", move(invalid));
        return manager;
    }

    struct accept_result {
        bool threw{false};
        bool returned{false};
    };

    void reset_close_client(tcp_socket& socket) {
        struct linger option{1, 0};
#ifdef NEFORCE_PLATFORM_WINDOWS
        static_cast<void>(::setsockopt(static_cast<SOCKET>(socket.native_handle()), SOL_SOCKET, SO_LINGER,
                                       reinterpret_cast<const char*>(&option), sizeof(option)));
#else
        static_cast<void>(::setsockopt(static_cast<int>(socket.native_handle()), SOL_SOCKET, SO_LINGER,
                                       reinterpret_cast<const char*>(&option), sizeof(option)));
#endif
        socket.close();
    }

    accept_result accept_with_payload(const byte_vector& payload, const bool with_sni = true,
                                      const bool reset_default = false) {
        ssl_acceptor acceptor;
        ssl_context context(ssl_method::tls_server);
        acceptor.set_ssl_context(move(context));
        if (with_sni) {
            acceptor.set_sni_manager(make_sni_table());
        }
        if (reset_default) {
            acceptor.context().reset();
        }
        acceptor.open(ip_address::loopback());
        accept_result result;
        thread worker([&]() {
            try {
                ssl_socket accepted = acceptor.accept_ssl();
                result.returned = true;
                accepted.close();
            } catch (...) {
                result.threw = true;
            }
        });
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        bool connected = false;
        try {
            tcp_socket client;
            client.open();
            if (endpoint && client.connect(*endpoint, milliseconds(2000))) {
                connected = true;
                if (!payload.empty()) {
                    client.send_all({reinterpret_cast<const char*>(payload.data()), payload.size()});
                }
                client.close();
            }
        } catch (...) {
            connected = false;
        }
        if (!connected) {
            acceptor.close();
        }
        worker.join();
        acceptor.close();
        return result;
    }
} // namespace


class SslAcceptorTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SslAcceptorTest, DefaultConstructor) {
    ssl_acceptor acceptor;
    EXPECT_FALSE(acceptor.is_open());
}

TEST_F(SslAcceptorTest, SetSslContextValid) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_NO_THROW(acceptor.set_ssl_context(move(ctx)));
}

TEST_F(SslAcceptorTest, SetSslContextInvalidThrows) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    ssl_context moved_from = move(ctx);
    EXPECT_THROW(acceptor.set_ssl_context(move(ctx)), ssl_exception);
}

TEST_F(SslAcceptorTest, ContextAccessorReturnsRef) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    EXPECT_TRUE(acceptor.context().is_valid());
}

TEST_F(SslAcceptorTest, AcceptSslWithoutOpenThrows) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    EXPECT_THROW(ignore = acceptor.accept_ssl(), value_exception);
}

TEST_F(SslAcceptorTest, AcceptSslNonblockWithoutOpenReturnsNone) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    auto result = acceptor.accept_ssl_nonblock();
    EXPECT_FALSE(result.has_value());
}

TEST_F(SslAcceptorTest, AsyncAcceptWithoutOpenDeliversError) {
    reactor ioc;
    ssl_acceptor acceptor;
    const auto outcome = ::test::run(ioc, acceptor.async_accept());
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(SslAcceptorTest, InvalidContextIsRejectedByAcceptPaths) {
    ssl_acceptor acceptor;
    acceptor.context().reset();
    acceptor.open(ip_address::loopback());
    EXPECT_THROW(ignore = acceptor.accept_ssl(), ssl_exception);
    EXPECT_THROW(ignore = acceptor.accept_ssl_nonblock(), ssl_exception);
    ssl_context valid_ctx(ssl_method::tls_server);
    ssl_context moved = move(valid_ctx);
    EXPECT_THROW(acceptor.set_ssl_context(move(valid_ctx)), ssl_exception);
    acceptor.set_ssl_context(move(moved));
    EXPECT_TRUE(acceptor.context().is_valid());
    acceptor.close();
}

TEST_F(SslAcceptorTest, NonblockingAcceptReturnsNoneWhenNoClientPending) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    EXPECT_FALSE(acceptor.accept_ssl_nonblock().has_value());
    acceptor.close();
}

TEST_F(SslAcceptorTest, SniManagerLifecycleAndSelectWithoutManager) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    EXPECT_FALSE(acceptor.has_sni_manager());
    auto manager = make_shared<sni_manager>();
    ssl_context special(ssl_method::tls_server);
    manager->add_host("special.example", move(special));
    acceptor.set_sni_manager(manager);
    EXPECT_TRUE(acceptor.has_sni_manager());
    acceptor.clear_sni_manager();
    EXPECT_FALSE(acceptor.has_sni_manager());
    const ssl_acceptor& const_acceptor = acceptor;
    EXPECT_EQ(&const_acceptor.context(), &acceptor.context());
    reactor ioc;
    ssl_acceptor unopened;
    ssl_context async_ctx(ssl_method::tls_server);
    unopened.set_ssl_context(move(async_ctx));
    const auto outcome = ::test::run(ioc, unopened.async_accept());
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(SslAcceptorTest, SniClientHelloParserCoversBodyValidationBranches) {
    byte_vector base;
    base.push_back(0x03);
    base.push_back(0x03);
    for (int index = 0; index < 32; ++index) {
        base.push_back(0x42);
    }
    vector<byte_vector> cases;
    cases.push_back(byte_vector());
    cases.push_back(byte_vector{0x03, 0x03});
    cases.push_back(base);
    cases.push_back(with_tail(base, byte_vector{0x05}));
    cases.push_back(with_tail(base, byte_vector{0x00}));
    cases.push_back(with_tail(base, byte_vector{0x00, 0x00, 0x05, 0x13, 0x01}));
    cases.push_back(with_tail(base, byte_vector{0x00, 0x00, 0x02, 0x13, 0x01}));
    cases.push_back(with_tail(base, byte_vector{0x00, 0x00, 0x02, 0x13, 0x01, 0x05}));
    cases.push_back(with_tail(base, byte_vector{0x00, 0x00, 0x02, 0x13, 0x01, 0x01, 0x00}));
    cases.push_back(with_tail(base, byte_vector{0x00, 0x00, 0x02, 0x13, 0x01, 0x01, 0x00, 0x00, 0x05, 0xAA}));
    cases.push_back(with_tail(base, byte_vector{0x00, 0x00, 0x02, 0x13, 0x01, 0x01, 0x00, 0x00, 0x00, 0xAA}));
    cases.push_back(with_tail(base, byte_vector{0x00, 0x00, 0x02, 0x13, 0x01, 0x01, 0x00, 0x00, 0x02, 0x00, 0x2B}));
    for (size_t index = 0; index < cases.size(); ++index) {
        const accept_result result = accept_with_payload(wrap_client_hello(cases[index]));
        EXPECT_TRUE(result.threw) << "body case " << index;
    }
}

TEST_F(SslAcceptorTest, SniClientHelloParserCoversExtensionSelectionBranches) {
    vector<byte_vector> cases;
    cases.push_back(make_client_hello_body(byte_vector()));
    cases.push_back(make_client_hello_body(make_extension_block(0, byte_vector{0x00})));
    cases.push_back(make_client_hello_body(make_extension_block(0, byte_vector{0x00, 0x05, 0x00, 0x00, 0x01, 'a'})));
    cases.push_back(make_client_hello_body(make_extension_block(0, byte_vector{0x00, 0x00, 0x00, 0x00})));
    cases.push_back(make_client_hello_body(make_extension_block(0, make_sni_value(make_name_entry(1, string("a"))))));
    cases.push_back(make_client_hello_body(make_extension_block(0, byte_vector{0x00, 0x04, 0x00, 0x00, 0x05, 'a'})));
    cases.push_back(make_client_hello_body(make_extension_block(0, make_sni_value(make_name_entry(0, string("a"))))));
    cases.push_back(make_client_hello_body(
            make_extension_block(0, make_sni_value(make_name_entry(0, string("special.example"))))));
    cases.push_back(make_client_hello_body(
            make_extension_block(0, make_sni_value(make_name_entry(0, string("unknown.example"))))));
    cases.push_back(
            make_client_hello_body(make_extension_block(0, make_sni_value(make_name_entry(0, string("bad.example"))))));
    for (size_t index = 0; index < cases.size(); ++index) {
        const accept_result result = accept_with_payload(wrap_client_hello(cases[index]));
        EXPECT_TRUE(result.threw) << "extension case " << index;
    }
}

TEST_F(SslAcceptorTest, SniListLengthBoundaryUsesTrailingName) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context host_context(ssl_method::tls_server);
    ASSERT_TRUE(host_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    host_context.set_max_version(tls_version::tls_1_2);
    shared_ptr<sni_manager> manager = make_shared<sni_manager>();
    manager->add_host("a", move(host_context));
    ssl_acceptor acceptor;
    acceptor.set_ssl_context(ssl_context(ssl_method::tls_server));
    acceptor.context().reset();
    acceptor.set_sni_manager(manager);
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread worker([&]() {
        try {
            ssl_socket accepted = acceptor.accept_ssl();
            accepted.close();
        } catch (...) {
        }
    });
    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(2000)));
    const byte_vector greeting = wrap_client_hello(
            make_tls12_client_hello_body(make_extension_block(0, byte_vector{0x00, 0x03, 0x00, 0x00, 0x01, 'a'})));
    client.send_all({reinterpret_cast<const char*>(greeting.data()), greeting.size()});
    char response[64] = {};
    EXPECT_GT(client.receive({response, sizeof(response)}), 0);
    client.close();
    worker.join();
    acceptor.close();
}

TEST_F(SslAcceptorTest, PeekClientHelloRejectsMalformedRecordStreams) {
    vector<byte_vector> cases;
    cases.push_back(byte_vector());
    cases.push_back(byte_vector{0x16, 0x03, 0x01});
    cases.push_back(byte_vector{0x17, 0x03, 0x01, 0x00, 0x01, 0x41});
    cases.push_back(byte_vector{0x16, 0x03, 0x01, 0x00, 0x00});
    cases.push_back(byte_vector{0x16, 0x03, 0x01, 0x48, 0x01});
    cases.push_back(byte_vector{0x16, 0x03, 0x01, 0x00, 0x05, 0x01});
    cases.push_back(byte_vector{0x16, 0x03, 0x01, 0x00, 0x02, 0x01, 0x02});
    cases.push_back(byte_vector{0x16, 0x03, 0x01, 0x00, 0x04, 0x01, 0x00, 0x50, 0x00});
    cases.push_back(
            byte_vector{0x16, 0x03, 0x01, 0x00, 0x0A, 0x01, 0x00, 0x00, 0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    cases.push_back(byte_vector{0x16, 0x03, 0x01, 0x00, 0x04, 0x02, 0x00, 0x00, 0x00});
    for (size_t index = 0; index < cases.size(); ++index) {
        const accept_result result = accept_with_payload(cases[index]);
        EXPECT_TRUE(result.threw) << "peek case " << index;
    }
    const byte_vector valid_body = make_client_hello_body(byte_vector());
    EXPECT_TRUE(accept_with_payload(wrap_client_hello(valid_body), false).threw);
}

TEST_F(SslAcceptorTest, AcceptSslNonblockProbesResetClientDuringSniSelection) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    acceptor.set_sni_manager(make_shared<sni_manager>());
    acceptor.context().reset();
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(2000)));
    const byte_t partial_client_hello[5] = {0x16, 0x03, 0x01, 0x00, 0x20};
    client.send_all({reinterpret_cast<const char*>(partial_client_hello), sizeof(partial_client_hello)});
    reset_close_client(client);
    bool threw = false;
    bool returned = false;
    for (int attempt = 0; attempt < 400 && !threw && !returned; ++attempt) {
        try {
            optional<ssl_socket> accepted = acceptor.accept_ssl_nonblock();
            if (accepted) {
                returned = true;
                accepted->close();
            }
        } catch (const network_exception&) {
            threw = true;
        } catch (...) {
            break;
        }
        this_thread::sleep_for(milliseconds(2));
    }
    EXPECT_TRUE(threw);
    EXPECT_FALSE(returned);
    acceptor.close();
}

TEST_F(SslAcceptorTest, SniInvalidContextFallsBackToDefaultCertificate) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    shared_ptr<sni_manager> manager = make_shared<sni_manager>();
    ssl_context invalid(ssl_method::tls_server);
    invalid.reset();
    manager->add_host("bad.example", move(invalid));
    ssl_acceptor acceptor;
    acceptor.set_ssl_context(server_ctx.clone());
    acceptor.set_sni_manager(manager);
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    bool server_ok = false;
    thread server_thread([&]() {
        try {
            ssl_socket accepted = acceptor.accept_ssl();
            char buffer[8] = {};
            const ssize_t count = accepted.receive({buffer, sizeof(buffer)});
            if (count == 4 && string_view(buffer, 4) == "ping") {
                server_ok = true;
            }
            const char pong[] = "pong";
            accepted.send_all({pong, 4});
            accepted.close();
        } catch (...) {
        }
    });
    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(2000)));
    client.init_client_ssl(client_ctx, "bad.example");
    const char ping[] = "ping";
    client.send_all({ping, 4});
    char reply[8] = {};
    ASSERT_EQ(client.receive({reply, sizeof(reply)}), 4);
    EXPECT_EQ(string_view(reply, 4), "pong");
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_ok);
    acceptor.close();
}

TEST_F(SslAcceptorTest, AcceptSslWithInvalidDefaultContextAndSniManagerFallsBackAndFails) {
    const accept_result result = accept_with_payload(byte_vector(), true, true);
    EXPECT_TRUE(result.threw);
    EXPECT_FALSE(result.returned);
}

TEST_F(SslAcceptorTest, AcceptSslNonblockWithInvalidContextAndSniManagerReturnsNoneWhenNoClient) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    acceptor.set_sni_manager(make_shared<sni_manager>());
    acceptor.context().reset();
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    EXPECT_FALSE(acceptor.accept_ssl_nonblock().has_value());
    acceptor.close();
}

TEST_F(SslAcceptorTest, AcceptSslCompletesRealTlsHandshakeWithoutSniManager) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    ssl_acceptor acceptor;
    acceptor.set_ssl_context(server_ctx.clone());
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    bool server_ok = false;
    thread server_thread([&]() {
        try {
            ssl_socket accepted = acceptor.accept_ssl();
            char buffer[8] = {};
            const ssize_t count = accepted.receive({buffer, sizeof(buffer)});
            if (count == 4 && string_view(buffer, 4) == "ping") {
                server_ok = true;
            }
            const char pong[] = "pong";
            accepted.send_all({pong, 4});
            accepted.close();
        } catch (...) {
        }
    });
    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(2000)));
    client.init_client_ssl(client_ctx, "localhost");
    const char ping[] = "ping";
    client.send_all({ping, 4});
    char reply[8] = {};
    ASSERT_EQ(client.receive({reply, sizeof(reply)}), 4);
    EXPECT_EQ(string_view(reply, 4), "pong");
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_ok);
    acceptor.close();
}

TEST_F(SslAcceptorTest, AcceptSslNonblockCompletesPendingTlsHandshake) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    ssl_acceptor acceptor;
    acceptor.set_ssl_context(server_ctx.clone());
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> server_ok{false};
    thread server_thread([&]() {
        for (int attempt = 0; attempt < 400; ++attempt) {
            try {
                optional<ssl_socket> accepted = acceptor.accept_ssl_nonblock();
                if (accepted) {
                    char buffer[8] = {};
                    const ssize_t count = accepted->receive({buffer, sizeof(buffer)});
                    if (count == 4 && string_view(buffer, 4) == "ping") {
                        server_ok.store(true);
                    }
                    const char pong[] = "pong";
                    accepted->send_all({pong, 4});
                    accepted->close();
                    break;
                }
            } catch (...) {
                break;
            }
            this_thread::sleep_for(milliseconds(5));
        }
    });
    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(2000)));
    client.init_client_ssl(client_ctx, "localhost");
    const char ping[] = "ping";
    client.send_all({ping, 4});
    char reply[8] = {};
    ASSERT_EQ(client.receive({reply, sizeof(reply)}), 4);
    EXPECT_EQ(string_view(reply, 4), "pong");
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_ok.load());
    acceptor.close();
}

TEST_F(SslAcceptorTest, AcceptSslNonblockClosesClientAndRethrowsOnHandshakeFailure) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    acceptor.set_sni_manager(make_sni_table());
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(2000)));
    const byte_t garbage[6] = {0x17, 0x03, 0x01, 0x00, 0x01, 0x41};
    client.send_all({reinterpret_cast<const char*>(garbage), sizeof(garbage)});
    client.close();
    bool threw = false;
    bool returned = false;
    for (int attempt = 0; attempt < 200 && !threw && !returned; ++attempt) {
        try {
            optional<ssl_socket> accepted = acceptor.accept_ssl_nonblock();
            if (accepted) {
                returned = true;
                accepted->close();
            }
        } catch (const ssl_exception&) {
            threw = true;
        } catch (...) {
            break;
        }
        this_thread::sleep_for(milliseconds(2));
    }
    EXPECT_TRUE(threw);
    EXPECT_FALSE(returned);
    acceptor.close();
}

TEST_F(SslAcceptorTest, AsyncAcceptOnClosedAcceptorReportsError) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    reactor ioc;
    const auto outcome = ::test::run(ioc, acceptor.async_accept());
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(SslAcceptorTest, AsyncAcceptCompletesHandshakeAndSelectsSniContext) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    shared_ptr<sni_manager> manager = make_shared<sni_manager>();
    manager->add_host("special.example", server_ctx.clone());
    ssl_acceptor acceptor;
    acceptor.set_ssl_context(server_ctx.clone());
    acceptor.set_sni_manager(manager);
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread client_thread([&]() {
        ssl_context client_ctx(ssl_method::tls_client);
        client_ctx.set_verify_mode(ssl_verify::none);
        ssl_socket client;
        client.open();
        if (client.connect(*endpoint, milliseconds(3000))) {
            try {
                client.init_client_ssl(client_ctx, "special.example");
            } catch (...) {
            }
        }
        this_thread::sleep_for(milliseconds(100));
        client.close();
    });
    this_thread::sleep_for(milliseconds(200));
    reactor ioc;
    auto accepted = ::test::run(ioc, acceptor.async_accept(), milliseconds(5000));
    ASSERT_TRUE(accepted) << accepted.error().message().data();
    EXPECT_TRUE(accepted->is_ssl());
    accepted->close();
    client_thread.join();
    acceptor.close();
}

TEST_F(SslAcceptorTest, AsyncAcceptReportsErrorWhenDefaultContextIsInvalid) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    acceptor.set_sni_manager(make_shared<sni_manager>());
    acceptor.context().reset();
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread client_thread([&]() {
        tcp_socket client;
        client.open();
        if (client.connect(*endpoint, milliseconds(2000))) {
            this_thread::sleep_for(milliseconds(250));
            client.close();
        }
    });
    this_thread::sleep_for(milliseconds(50));
    reactor ioc;
    const auto outcome = ::test::run(ioc, acceptor.async_accept(), milliseconds(1500));
    ASSERT_FALSE(outcome);
    EXPECT_EQ(outcome.error().value(), 0);
    EXPECT_EQ(string_view(outcome.error().category().name()), string_view("ssl"));
    client_thread.join();
    acceptor.close();
}

TEST_F(SslAcceptorTest, AsyncAcceptReportsHandshakeFailure) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    ssl_acceptor acceptor;
    acceptor.set_ssl_context(server_ctx.clone());
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(2000)));
    const byte_t garbage[6] = {0x17, 0x03, 0x01, 0x00, 0x01, 0x41};
    client.send_all({reinterpret_cast<const char*>(garbage), sizeof(garbage)});
    client.close();
    reactor ioc;
    const auto outcome = ::test::run(ioc, acceptor.async_accept(), milliseconds(3000));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
    acceptor.close();
}
