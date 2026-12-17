#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <gtest/gtest.h>
using namespace neforce;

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
    EXPECT_EQ(stream.export_session(), nullptr);
    EXPECT_NE(stream.native_handle(), nullptr);
    EXPECT_NO_THROW(stream.set_sni_hostname("example.com"));
    EXPECT_NO_THROW(stream.set_peer_identity("example.com"));
    EXPECT_NO_THROW(stream.set_io_deadline(none));
    EXPECT_NO_THROW(stream.set_server_sni(nullptr));
    EXPECT_NO_THROW(stream.poll_session_tickets());
    EXPECT_NO_THROW(stream.import_session(nullptr));
    EXPECT_EQ(ssl_stream::duplicate_session(nullptr), nullptr);
    ssl_stream::free_session(nullptr);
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
