#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <helper/async.hpp>
#include <helper/tls_vectors.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::resource_path;

class SslStreamTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SslStreamTest, DefaultConstructorIsNotValid) {
    ssl_stream stream;
    EXPECT_FALSE(stream.is_valid());
    EXPECT_FALSE(static_cast<bool>(stream));
}

TEST_F(SslStreamTest, ConstructFromContextIsValid) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    EXPECT_TRUE(stream.is_valid());
}

TEST_F(SslStreamTest, ResetMakesStreamValid) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream;
    stream.reset(ctx);
    EXPECT_TRUE(stream.is_valid());
}

TEST_F(SslStreamTest, ResetWithInvalidContextThrows) {
    ssl_stream stream;
    ssl_context ctx(ssl_method::tls_client);
    ssl_context moved_from = move(ctx);
    EXPECT_THROW(stream.reset(ctx), ssl_exception);
}

TEST_F(SslStreamTest, ReadWithoutInitReturnsMinusOne) {
    ssl_stream stream;
    char buf[16];
    EXPECT_EQ(stream.read(buf, sizeof(buf)), -1);
}

TEST_F(SslStreamTest, WriteWithoutInitReturnsMinusOne) {
    ssl_stream stream;
    const char* data = "test";
    EXPECT_EQ(stream.write(data, 4), -1);
}

TEST_F(SslStreamTest, ReadWithNullBufferReturnsMinusOne) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    EXPECT_EQ(stream.read(nullptr, 16), -1);
}

TEST_F(SslStreamTest, WriteWithNullBufferReturnsMinusOne) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    EXPECT_EQ(stream.write(nullptr, 16), -1);
}

TEST_F(SslStreamTest, ReadWithZeroSizeReturnsZero) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    char buf[16];
    EXPECT_EQ(stream.read(buf, 0), 0);
}

TEST_F(SslStreamTest, WriteWithZeroSizeReturnsZero) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    const char* data = "test";
    EXPECT_EQ(stream.write(data, 0), 0);
}

TEST_F(SslStreamTest, WriteWithNullBufferAndZeroSizeReturnsZero) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    EXPECT_EQ(stream.write(nullptr, 0), 0);
}

TEST_F(SslStreamTest, SetFdWithoutInitThrows) {
    ssl_stream stream;
    EXPECT_THROW(stream.set_fd(0), ssl_exception);
}

TEST_F(SslStreamTest, SetFdInvalidHandleThrows) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    EXPECT_THROW(stream.set_fd(invalid_socket), value_exception);
}

TEST_F(SslStreamTest, AcceptWithoutInitThrows) {
    ssl_stream stream;
    EXPECT_THROW(stream.accept(), ssl_exception);
}

TEST_F(SslStreamTest, ConnectWithoutInitThrows) {
    ssl_stream stream;
    EXPECT_THROW(stream.connect(), ssl_exception);
}

TEST_F(SslStreamTest, PendingWithoutInitReturnsZero) {
    ssl_stream stream;
    EXPECT_EQ(stream.pending(), 0);
}

TEST_F(SslStreamTest, SetSniHostnameWithoutInitThrows) {
    ssl_stream stream;
    EXPECT_THROW(stream.set_sni_hostname("example.com"), ssl_exception);
}

TEST_F(SslStreamTest, SetSniHostnameEmptyThrows) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    EXPECT_THROW(stream.set_sni_hostname(""), value_exception);
}

TEST_F(SslStreamTest, GetPeerCertificateWithoutInitReturnsNull) {
    ssl_stream stream;
    auto cert = stream.peer_certificate();
    EXPECT_FALSE(cert.is_valid());
}

TEST_F(SslStreamTest, VerifyPeerWithoutInitReturnsFalse) {
    ssl_stream stream;
    EXPECT_FALSE(stream.verify_peer());
}

TEST_F(SslStreamTest, GetCipherNameWithoutInitReturnsEmpty) {
    ssl_stream stream;
    EXPECT_EQ(stream.cipher_name(), "");
}

TEST_F(SslStreamTest, GetVersionWithoutInitReturnsEmpty) {
    ssl_stream stream;
    EXPECT_EQ(stream.version(), "");
}

TEST_F(SslStreamTest, LastErrorInitiallyEmpty) {
    ssl_stream stream;
    EXPECT_TRUE(stream.last_error().empty());
}

TEST_F(SslStreamTest, NativeHandleOnValidStreamIsNotNull) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    EXPECT_NE(stream.native_handle(), nullptr);
}

TEST_F(SslStreamTest, ReleaseReturnsHandleAndNullifies) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    void* state = stream.release();
    EXPECT_NE(state, nullptr);
    EXPECT_FALSE(stream.is_valid());
    EXPECT_NO_THROW(stream.destroy_released(state));
    EXPECT_NO_THROW(stream.destroy_released(nullptr));
}

TEST_F(SslStreamTest, CloseIsSafeOnDefaultConstructed) {
    ssl_stream stream;
    EXPECT_NO_THROW(stream.close());
}

TEST_F(SslStreamTest, CloseIsSafeAfterReset) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    EXPECT_NO_THROW(stream.close());
    EXPECT_FALSE(stream.is_valid());
}

TEST_F(SslStreamTest, MoveConstructorTransfersOwnership) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream1(ctx);
    EXPECT_TRUE(stream1.is_valid());
    ssl_stream stream2(move(stream1));
    EXPECT_TRUE(stream2.is_valid());
    EXPECT_FALSE(stream1.is_valid());
}

TEST_F(SslStreamTest, MoveAssignmentTransfersOwnership) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream1(ctx);
    ssl_stream stream2;
    stream2 = move(stream1);
    EXPECT_TRUE(stream2.is_valid());
    EXPECT_FALSE(stream1.is_valid());
}

TEST_F(SslStreamTest, ReadAllWithoutInitThrows) {
    ssl_stream stream;
    EXPECT_THROW(stream.read_all(1024), ssl_exception);
}

TEST_F(SslStreamTest, ReadAllZeroMaxSizeReturnsEmpty) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    auto result = stream.read_all(0);
    EXPECT_TRUE(result.empty());
}

TEST_F(SslStreamTest, WriteAllWithoutInitReturnsFalse) {
    ssl_stream stream;
    const char* data = "test";
    EXPECT_FALSE(stream.write_all(data, 4));
}

TEST_F(SslStreamTest, WriteAllNullDataReturnsFalse) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    EXPECT_FALSE(stream.write_all(nullptr, 16));
}

TEST_F(SslStreamTest, WriteAllZeroSizeReturnsTrue) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    EXPECT_TRUE(stream.write_all("test", 0));
}

TEST_F(SslStreamTest, DtlsAccessorsExposeConnectionState) {
    ssl_context ctx(ssl_method::dtls_client);
    udp_socket socket;
    socket.open(ip_family::inet4);
    ssl_stream stream(ctx);
    EXPECT_TRUE(stream.is_dtls());
    EXPECT_FALSE(stream.is_dtls13());
    EXPECT_NO_THROW(stream.set_fd(socket.native_handle()));
    EXPECT_TRUE(stream.is_dtls());
    EXPECT_EQ(stream.pending(), 0);
    EXPECT_FALSE(stream.verify_peer());
    EXPECT_FALSE(stream.peer_certificate().is_valid());
    EXPECT_EQ(stream.version(), "DTLSv1.2");
    EXPECT_EQ(stream.protocol_version(), tls_version::tls_1_2);
    EXPECT_FALSE(stream.cipher_name().empty());
    EXPECT_TRUE(stream.alpn_negotiated().empty());
    EXPECT_FALSE(stream.session_reused());
    EXPECT_FALSE(stream.session_resumable());
    EXPECT_FALSE(static_cast<bool>(stream.session()));
    EXPECT_NE(stream.native_handle(), nullptr);
    EXPECT_NO_THROW(stream.set_sni_hostname("example.com"));
    EXPECT_NO_THROW(stream.set_peer_identity("example.com"));
    EXPECT_NO_THROW(stream.set_io_deadline(none));
    EXPECT_NO_THROW(stream.set_server_sni(nullptr));
    EXPECT_NO_THROW(stream.poll_session_tickets());
    EXPECT_NO_THROW(stream.set_session(nullptr));
    EXPECT_FALSE(stream.write_early_data("abc", 3));
    EXPECT_FALSE(stream.early_data_accepted());
    char data[4];
    EXPECT_EQ(stream.read(data, sizeof(data)), -1);
    EXPECT_EQ(stream.write(data, sizeof(data)), -1);
    EXPECT_TRUE(stream.read_all(8).empty());
    EXPECT_FALSE(stream.write_all(data, sizeof(data)));
    stream.shutdown();
    stream.close();
    EXPECT_FALSE(stream.is_valid());
    EXPECT_EQ(stream.pending(), 0);
    EXPECT_EQ(stream.cipher_name(), "");
    EXPECT_EQ(stream.version(), "");
    EXPECT_EQ(stream.protocol_version(), ctx.max_version());
}

TEST_F(SslStreamTest, Dtls13StreamSupportsEarlyDataGuards) {
    ssl_context ctx(ssl_method::dtls_client);
    ctx.set_max_version(tls_version::tls_1_3);
    udp_socket socket;
    socket.open(ip_family::inet4);
    ssl_stream stream(ctx);
    EXPECT_TRUE(stream.is_dtls());
    EXPECT_TRUE(stream.is_dtls13());
    stream.set_fd(socket.native_handle());
    EXPECT_FALSE(stream.write_early_data(nullptr, 0));
    EXPECT_FALSE(stream.write_early_data("abc", 3));
    EXPECT_FALSE(stream.early_data_accepted());
    EXPECT_FALSE(static_cast<bool>(stream.session()));
    stream.close();
}

TEST_F(SslStreamTest, DtlsNullAndZeroIoArgumentsFollowStreamContract) {
    ssl_context ctx(ssl_method::dtls_client);
    ssl_stream stream(ctx);
    EXPECT_EQ(stream.read(nullptr, 4), -1);
    EXPECT_EQ(stream.read(nullptr, 0), 0);
    EXPECT_EQ(stream.write(nullptr, 0), 0);
    EXPECT_EQ(stream.write(nullptr, 4), -1);
    char data[4] = {};
    EXPECT_EQ(stream.write(data, 0), 0);
    EXPECT_TRUE(stream.write_all(data, 0));
    EXPECT_THROW(stream.accept(), ssl_exception);
    EXPECT_FALSE(stream.connect());
    EXPECT_NE(stream.last_error(), "");
    EXPECT_EQ(stream.read(data, sizeof(data)), -1);
    EXPECT_EQ(stream.write(data, sizeof(data)), -1);
    stream.close();
}

TEST_F(SslStreamTest, SetSniHostnameRejectsInvalidSyntax) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    const string cases[] = {string("bad host"),     string("example.com/"), string("-bad.example"),
                            string("bad-.example"), string("a..b"),         string(64, 'a') + string(".example"),
                            string(256, 'a'),       string("127.0.0.1"),    string("."),
                            string("example.com..")};
    for (const string& hostname: cases) {
        EXPECT_THROW(stream.set_sni_hostname(hostname), value_exception) << hostname.data();
    }
    const string valid[] = {string("localhost"), string("example.com"), string("example.com."), string("a-b.example"),
                            string("123.example")};
    for (const string& hostname: valid) {
        EXPECT_NO_THROW(stream.set_sni_hostname(hostname)) << hostname.data();
    }
}

TEST_F(SslStreamTest, DtlsSessionAccessorsRouteToDtlsConnection) {
    ssl_context ctx(ssl_method::dtls_client);
    udp_socket socket;
    socket.open(ip_family::inet4);
    ssl_stream stream(ctx);
    stream.set_fd(socket.native_handle());
    EXPECT_FALSE(stream.session_reused());
    EXPECT_FALSE(stream.session_resumable());
    EXPECT_FALSE(static_cast<bool>(stream.session()));
    EXPECT_NO_THROW(stream.set_session(nullptr));
    EXPECT_NO_THROW(stream.poll_session_tickets());
    EXPECT_FALSE(static_cast<bool>(stream.session()));
    stream.close();
}

TEST_F(SslStreamTest, ResetClearsPreviousTlsSessionState) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    const byte_vector secret(32, 0x11);
    const optional<tls_session> session = tls_session::create(
            tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
            const_byte_view(secret.data(), secret.size()), const_byte_view(), system_clock::now(), seconds(60));
    ASSERT_TRUE(session.has_value());
    stream.set_session(make_shared<tls_session>(*session));
    ASSERT_NE(stream.session(), nullptr);
    stream.reset(ctx);
    EXPECT_EQ(stream.session(), nullptr);
    EXPECT_FALSE(stream.session_reused());
    EXPECT_FALSE(stream.session_resumable());
}

TEST_F(SslStreamTest, ExportKeyingMaterialRejectsUninitializedAndDtls) {
    const byte_t context[2] = {1, 2};
    const const_byte_view view(context, sizeof(context));
    ssl_stream stream;
    EXPECT_THROW(ignore = stream.export_keying_material("label", view, 16), ssl_exception);
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream tls_stream(ctx);
    EXPECT_THROW(ignore = tls_stream.export_keying_material("label", view, 16), ssl_exception);
    ssl_context dtls_ctx(ssl_method::dtls_client);
    udp_socket socket;
    socket.open(ip_family::inet4);
    ssl_stream dtls_stream(dtls_ctx);
    dtls_stream.set_fd(socket.native_handle());
    EXPECT_THROW(ignore = dtls_stream.export_keying_material("label", view, 16), ssl_exception);
    dtls_stream.close();
}

TEST_F(SslStreamTest, PeerOcspResponsesEmptyBeforeHandshakeAndForDtls) {
    ssl_stream stream;
    EXPECT_TRUE(stream.peer_ocsp_responses().empty());
    ssl_context tls_ctx(ssl_method::tls_client);
    ssl_stream tls_stream(tls_ctx);
    EXPECT_TRUE(tls_stream.peer_ocsp_responses().empty());
    ssl_context dtls_ctx(ssl_method::dtls_client);
    udp_socket socket;
    socket.open(ip_family::inet4);
    ssl_stream dtls_stream(dtls_ctx);
    dtls_stream.set_fd(socket.native_handle());
    EXPECT_TRUE(dtls_stream.peer_ocsp_responses().empty());
    dtls_stream.close();
}

TEST_F(SslStreamTest, DefaultStreamAccessorsCoverEmptyBranches) {
    ssl_stream stream;
    EXPECT_FALSE(stream.is_dtls13());
    EXPECT_EQ(stream.native_handle(), nullptr);
    EXPECT_EQ(stream.session(), nullptr);
    EXPECT_EQ(stream.protocol_version(), tls_version::tls_1_2);
    EXPECT_FALSE(stream.write_early_data("x", 1));
    EXPECT_FALSE(stream.early_data_accepted());
    EXPECT_NO_THROW(stream.set_session(nullptr));
    EXPECT_NO_THROW(stream.poll_session_tickets());
    EXPECT_NO_THROW(stream.shutdown());
    EXPECT_EQ(stream.pending(), 0);
}

TEST_F(SslStreamTest, TlsStreamSettersAndAccessorsWithoutHandshake) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    EXPECT_EQ(stream.pending(), 0);
    EXPECT_NO_THROW(stream.set_sni_hostname("example.com"));
    EXPECT_NO_THROW(stream.set_peer_identity("example.com"));
    EXPECT_NO_THROW(stream.set_io_deadline(none));
    EXPECT_NO_THROW(stream.set_server_sni(nullptr));
    EXPECT_NO_THROW(stream.poll_session_tickets());
    EXPECT_NO_THROW(stream.set_session(nullptr));
    EXPECT_NO_THROW(stream.shutdown());
    EXPECT_FALSE(stream.session_reused());
    EXPECT_FALSE(stream.session_resumable());
    EXPECT_FALSE(stream.write_early_data("x", 1));
    EXPECT_FALSE(stream.early_data_accepted());
    EXPECT_NO_THROW(stream.destroy_released(nullptr));
}

TEST_F(SslStreamTest, SetFdAfterReleaseRecreatesTlsConnection) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    void* handle = stream.release();
    ASSERT_NE(handle, nullptr);
    EXPECT_FALSE(stream.is_valid());
    stream.destroy_released(handle);
    tcp_socket socket;
    socket.open(ip_family::inet4);
    EXPECT_NO_THROW(stream.set_fd(socket.native_handle()));
    EXPECT_TRUE(stream.is_valid());
    stream.close();
    socket.close();
}

TEST_F(SslStreamTest, DtlsReleaseAndDestroyUseDtlsType) {
    ssl_context ctx(ssl_method::dtls_client);
    udp_socket socket;
    socket.open(ip_family::inet4);
    ssl_stream stream(ctx);
    stream.set_fd(socket.native_handle());
    void* handle = stream.release();
    ASSERT_NE(handle, nullptr);
    EXPECT_FALSE(stream.is_valid());
    EXPECT_EQ(stream.native_handle(), nullptr);
    EXPECT_NO_THROW(stream.destroy_released(handle));
    stream.close();
    socket.close();
}

TEST_F(SslStreamTest, AsyncGuardsCoverErrorAndEmptyPaths) {
    reactor ioc;
    char buffer[4] = {};
    ssl_stream empty_stream;
    const auto empty_handshake = ::test::run(ioc, empty_stream.async_handshake());
    ASSERT_FALSE(empty_handshake);
    EXPECT_TRUE(empty_handshake.error());
    const auto empty_read = ::test::run(ioc, empty_stream.async_read_some({buffer, sizeof(buffer)}));
    ASSERT_FALSE(empty_read);
    EXPECT_TRUE(empty_read.error());
    const auto empty_write = ::test::run(ioc, empty_stream.async_write_some({"x", 1}));
    ASSERT_FALSE(empty_write);
    EXPECT_TRUE(empty_write.error());

    ssl_context tls_ctx(ssl_method::tls_client);
    ssl_stream tls(tls_ctx);
    const auto tls_handshake = ::test::run(ioc, tls.async_handshake());
    ASSERT_FALSE(tls_handshake);
    EXPECT_TRUE(tls_handshake.error());
    const auto tls_zero_read = ::test::run(ioc, tls.async_read_some(memory_view<char>()));
    ASSERT_TRUE(tls_zero_read);
    EXPECT_EQ(*tls_zero_read, 0u);
    const auto tls_zero_write = ::test::run(ioc, tls.async_write_some(memory_view<const char>()));
    ASSERT_TRUE(tls_zero_write);
    EXPECT_EQ(*tls_zero_write, 0u);
    const auto tls_read = ::test::run(ioc, tls.async_read_some({buffer, sizeof(buffer)}));
    ASSERT_FALSE(tls_read);
    EXPECT_TRUE(tls_read.error());
    const auto tls_write = ::test::run(ioc, tls.async_write_some({"x", 1}));
    ASSERT_FALSE(tls_write);
    EXPECT_TRUE(tls_write.error());

    ssl_context dtls_ctx(ssl_method::dtls_client);
    ssl_stream dtls(dtls_ctx);
    const auto dtls_handshake = ::test::run(ioc, dtls.async_handshake());
    ASSERT_FALSE(dtls_handshake);
    EXPECT_TRUE(dtls_handshake.error());
    const auto dtls_read = ::test::run(ioc, dtls.async_read_some({buffer, sizeof(buffer)}));
    ASSERT_FALSE(dtls_read);
    EXPECT_TRUE(dtls_read.error());
    const auto dtls_write = ::test::run(ioc, dtls.async_write_some({"x", 1}));
    ASSERT_FALSE(dtls_write);
    EXPECT_TRUE(dtls_write.error());

    ssl_context dtls_server_ctx(ssl_method::dtls_server);
    ssl_stream dtls_server(dtls_server_ctx);
    const auto dtls_server_handshake = ::test::run(ioc, dtls_server.async_handshake());
    ASSERT_FALSE(dtls_server_handshake);
    EXPECT_TRUE(dtls_server_handshake.error());
}

TEST_F(SslStreamTest, HandshakeRoundTripExercisesReadAllAndWriteAll) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    tcp_acceptor acceptor;
    const auto bind = ip_address::parse("127.0.0.1", ports{0});
    ASSERT_TRUE(bind);
    acceptor.open(*bind, 4);
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    bool server_ok = false;
    thread server_thread([&]() {
        try {
            tcp_socket tcp = acceptor.accept();
            ssl_stream server(server_ctx);
            server.set_fd(tcp.native_handle());
            server.accept();
            const vector<char> first = server.read_all(16);
            if (!first.empty()) {
                server.write_all(first.data(), first.size());
            }
            char second[8] = {};
            const ssize_t count = server.read(second, sizeof(second));
            if (count > 0) {
                server.write_all(second, static_cast<size_t>(count));
            }
            server_ok = true;
            server.close();
            tcp.close();
        } catch (...) {
        }
    });
    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    tcp_socket tcp;
    tcp.open();
    ASSERT_TRUE(tcp.connect(*endpoint, milliseconds(2000)));
    ssl_stream client(client_ctx);
    client.set_fd(tcp.native_handle());
    reactor ioc;
    const auto handshake = ::test::run(ioc, client.async_handshake());
    ASSERT_TRUE(handshake);
    EXPECT_TRUE(client.is_valid());
    EXPECT_FALSE(client.version().empty());
    EXPECT_FALSE(client.cipher_name().empty());
    EXPECT_TRUE(client.write_all("hello", 5));
    const vector<char> received = client.read_all(8);
    ASSERT_EQ(received.size(), 5u);
    EXPECT_EQ(string_view(received.data(), received.size()), "hello");
    const auto written = ::test::run(ioc, client.async_write_some({"world", 5}));
    ASSERT_TRUE(written);
    EXPECT_EQ(*written, 5u);
    char reply[8] = {};
    const auto read = ::test::run(ioc, client.async_read_some({reply, sizeof(reply)}));
    ASSERT_TRUE(read);
    EXPECT_EQ(*read, 5u);
    EXPECT_EQ(string_view(reply, *read), "world");
    client.close();
    tcp.close();
    server_thread.join();
    EXPECT_TRUE(server_ok);
}

TEST_F(SslStreamTest, Dtls13ClosedStreamShortCircuitsEarlyDataAndVersionQueries) {
    ssl_context ctx(ssl_method::dtls_client);
    ctx.set_max_version(tls_version::tls_1_3);
    ssl_stream stream(ctx);
    EXPECT_TRUE(stream.is_dtls13());
    stream.close();
    EXPECT_FALSE(stream.is_dtls13());
    EXPECT_FALSE(stream.early_data_accepted());
    EXPECT_FALSE(stream.write_early_data("x", 1));
    EXPECT_EQ(stream.protocol_version(), tls_version::tls_1_3);
}

TEST_F(SslStreamTest, SessionResumableCoversUninitializedAndStoredSession) {
    ssl_stream empty;
    EXPECT_FALSE(empty.session_resumable());
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    const byte_vector secret(32, 0x5a);
    const optional<tls_session> session = tls_session::create(
            tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
            const_byte_view(secret.data(), secret.size()), const_byte_view(), system_clock::now(), seconds(60));
    ASSERT_TRUE(session.has_value());
    stream.set_session(make_shared<tls_session>(*session));
    EXPECT_TRUE(stream.session_resumable());
}

TEST_F(SslStreamTest, AsyncReadReturnsZeroAfterPeerCloseNotify) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    tcp_acceptor acceptor;
    const auto bind = ip_address::parse("127.0.0.1", ports{0});
    ASSERT_TRUE(bind);
    acceptor.open(*bind, 4);
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        try {
            tcp_socket tcp = acceptor.accept();
            ssl_stream server(server_ctx);
            server.set_fd(tcp.native_handle());
            server.accept();
            server.write_all("x", 1);
            server.shutdown();
            server.close();
            tcp.close();
        } catch (...) {
        }
    });
    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    tcp_socket tcp;
    tcp.open();
    ASSERT_TRUE(tcp.connect(*endpoint, milliseconds(2000)));
    ssl_stream client(client_ctx);
    client.set_fd(tcp.native_handle());
    reactor ioc;
    const auto handshake = ::test::run(ioc, client.async_handshake());
    ASSERT_TRUE(handshake);
    char buffer[4] = {};
    const auto first = ::test::run(ioc, client.async_read_some({buffer, sizeof(buffer)}));
    ASSERT_TRUE(first);
    ASSERT_EQ(*first, 1u);
    EXPECT_EQ(buffer[0], 'x');
    const auto closed = ::test::run(ioc, client.async_read_some({buffer, sizeof(buffer)}));
    ASSERT_TRUE(closed);
    EXPECT_EQ(*closed, 0u);
    client.close();
    tcp.close();
    server_thread.join();
}
