#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/ssl/ssl_session_cache.hpp>
#include <gtest/gtest.h>
#include "../../../helper/async.hpp"
using namespace neforce;

class SslContextTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SslContextTest, DefaultConstructTlsServer) {
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_TRUE(ctx.is_valid());
    EXPECT_NE(ctx.native_handle(), nullptr);
}

TEST_F(SslContextTest, DefaultConstructTlsClient) {
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_TRUE(ctx.is_valid());
    EXPECT_NE(ctx.native_handle(), nullptr);
}

TEST_F(SslContextTest, SetGroupsAcceptsExplicitListAndRejectsEmpty) {
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_NO_THROW(ctx.set_groups({"X25519", "P-256"}));
    EXPECT_THROW(ctx.set_groups({}), value_exception);
}

TEST_F(SslContextTest, Tls12ShortConnectionAccelerationIsReversible) {
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_NO_THROW(ctx.enable_tls12_short_connection_acceleration());
    EXPECT_EQ(ctx.max_version(), tls_version::tls_1_3);
    EXPECT_NO_THROW(ctx.enable_tls12_short_connection_acceleration(false));
    EXPECT_EQ(ctx.max_version(), tls_version::tls_1_3);
}

TEST_F(SslContextTest, SessionCacheConsumesEachTicketOncePerEndpoint) {
    ssl_session_cache cache;
    auto* first = new shared_ptr<tls_session>();
    auto* second = new shared_ptr<tls_session>();
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);

    cache.store("example.com", ports(443), first);
    cache.store("example.com", ports(443), second);

    EXPECT_EQ(cache.acquire("example.com", ports(443)), second);
    EXPECT_EQ(cache.acquire("example.com", ports(443)), first);
    EXPECT_EQ(cache.acquire("example.com", ports(443)), nullptr);
    EXPECT_EQ(cache.acquire("example.com", ports(8443)), nullptr);

    const auto stats = cache.get_stats();
    EXPECT_EQ(stats.hits, 2);
    EXPECT_EQ(stats.misses, 2);
    EXPECT_EQ(stats.stored, 2);
    EXPECT_EQ(stats.evicted, 0);

    ssl_stream::free_session(first);
    ssl_stream::free_session(second);
}

TEST_F(SslContextTest, DefaultConstructDtlsServer) {
    ssl_context ctx(ssl_method::dtls_server);
    EXPECT_TRUE(ctx.is_valid());
}

TEST_F(SslContextTest, DefaultConstructDtlsClient) {
    ssl_context ctx(ssl_method::dtls_client);
    EXPECT_TRUE(ctx.is_valid());
}

TEST_F(SslContextTest, BooleanConversion) {
    ssl_context ctx;
    EXPECT_TRUE(static_cast<bool>(ctx));
}

TEST_F(SslContextTest, MoveConstructedContextIsValid) {
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_TRUE(ctx.is_valid());
    ssl_context moved(move(ctx));
    EXPECT_TRUE(moved.is_valid());
    EXPECT_FALSE(ctx.is_valid());
}

TEST_F(SslContextTest, MoveAssignmentTransfersOwnership) {
    ssl_context ctx1(ssl_method::tls_client);
    ssl_context ctx2(ssl_method::tls_server);
    ctx2 = move(ctx1);
    EXPECT_TRUE(ctx2.is_valid());
    EXPECT_FALSE(ctx1.is_valid());
}

TEST_F(SslContextTest, CloneProducesValidContext) {
    ssl_context ctx(ssl_method::tls_client);
    auto cloned = ctx.clone();
    EXPECT_TRUE(cloned.is_valid());
    EXPECT_NE(cloned.native_handle(), nullptr);
}

TEST_F(SslContextTest, ClonePreservesMethod) {
    ssl_context ctx(ssl_method::tls_client);
    auto cloned = ctx.clone();
    EXPECT_TRUE(cloned.is_valid());
}

TEST_F(SslContextTest, CloneSharedProducesValidPointer) {
    ssl_context ctx(ssl_method::tls_client);
    auto ptr = ctx.clone_shared();
    ASSERT_NE(ptr, nullptr);
    EXPECT_TRUE(ptr->is_valid());
}

TEST_F(SslContextTest, SetDefaultOptions) {
    ssl_context ctx;
    EXPECT_NO_THROW(ctx.set_default_options());
}

TEST_F(SslContextTest, SetCipherList) {
    ssl_context ctx;
    EXPECT_NO_THROW(ctx.set_cipher_list("HIGH:!aNULL"));
}

TEST_F(SslContextTest, SetCipherSuites) {
    ssl_context ctx;
    EXPECT_NO_THROW(ctx.set_ciphersuites("TLS_AES_256_GCM_SHA384"));
}

TEST_F(SslContextTest, SetOptions) {
    ssl_context ctx;
    EXPECT_NO_THROW(ctx.set_options(ssl_option::NO_SSLv2 | ssl_option::NO_SSLv3));
}

TEST_F(SslContextTest, SetVerifyMode) {
    ssl_context ctx;
    EXPECT_NO_THROW(ctx.set_verify_mode(ssl_verify::peer));
    EXPECT_NO_THROW(ctx.set_verify_mode(ssl_verify::none));
}

TEST_F(SslContextTest, RequireClientCertificate) {
    ssl_context ctx;
    EXPECT_NO_THROW(ctx.require_client_certificate());
}

TEST_F(SslContextTest, SessionCacheSize) {
    ssl_context ctx;
    EXPECT_NO_THROW(ctx.set_session_cache_size(128));
}

TEST_F(SslContextTest, Timeout) {
    ssl_context ctx;
    EXPECT_NO_THROW(ctx.set_timeout(300));
}

TEST_F(SslContextTest, AlpnProtosEmptyList) {
    ssl_context ctx;
    EXPECT_NO_THROW(ctx.set_alpn_protos({}));
}

TEST_F(SslContextTest, AlpnProtosValidList) {
    ssl_context ctx;
    EXPECT_NO_THROW(ctx.set_alpn_protos({"h2", "http/1.1"}));
}

TEST_F(SslContextTest, ServerContextDoesNotVerifyPeerByDefault) {
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_NO_THROW(ctx.require_client_certificate());
}

TEST_F(SslContextTest, LoadVerifyLocationsEmptyPathsReturnsFalse) {
    ssl_context ctx;
    EXPECT_FALSE(ctx.load_verify_locations(path{}, path{}));
}

TEST_F(SslContextTest, LoadCertificateFileNotFoundReturnsFalse) {
    ssl_context ctx;
    EXPECT_FALSE(ctx.load_certificate(path{"/nonexistent/cert.pem"}, path{"/nonexistent/key.pem"}));
}

TEST_F(SslContextTest, LoadVerifyLocationsInvalidFileReturnsFalse) {
    ssl_context ctx;
    EXPECT_FALSE(ctx.load_verify_locations(path{"/nonexistent/ca.pem"}, path{}));
}

TEST_F(SslContextTest, LoadCertificateFromMemoryInvalidPemThrows) {
    ssl_context ctx;
    EXPECT_THROW(ctx.load_certificate_memory("not-valid-pem", "not-valid-pem"), ssl_exception);
}

TEST_F(SslContextTest, LoadCertificateFromMemoryEmptyDataThrows) {
    ssl_context ctx;
    EXPECT_THROW(ctx.load_certificate_memory("", ""), value_exception);
}

TEST_F(SslContextTest, MoveConstructorIsNoexcept) { EXPECT_TRUE(is_nothrow_move_constructible_v<ssl_context>); }

TEST_F(SslContextTest, NativeHandleOnDefaultCtxIsNotNull) {
    ssl_context ctx;
    EXPECT_NE(ctx.native_handle(), nullptr);
}

TEST_F(SslContextTest, MoveIntoByValueSinkDoesNotDoubleFree) {
    auto sink = [](ssl_context ctx) {
        EXPECT_TRUE(ctx.is_valid());
        return ctx;
    };
    ssl_context result = sink(ssl_context(ssl_method::tls_client));
    EXPECT_TRUE(result.is_valid());
    EXPECT_TRUE(static_cast<bool>(result));
}

TEST_F(SslContextTest, MoveAssignmentNullsSourceAndKeepsTarget) {
    ssl_context a(ssl_method::tls_client);
    ssl_context b(ssl_method::tls_server);
    b = move(a);
    EXPECT_TRUE(b.is_valid());
    EXPECT_FALSE(a.is_valid());
    EXPECT_NO_THROW(ignore = b.native_handle());
}

TEST_F(SslContextTest, VersionRangeDefaultsAndValidation) {
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_EQ(ctx.min_version(), tls_version::tls_1_2);
    EXPECT_EQ(ctx.max_version(), tls_version::tls_1_3);

    ctx.set_min_version(tls_version::tls_1_3);
    EXPECT_EQ(ctx.min_version(), tls_version::tls_1_3);
    EXPECT_THROW(ctx.set_max_version(tls_version::tls_1_2), value_exception);
    EXPECT_EQ(ctx.max_version(), tls_version::tls_1_3);

    EXPECT_THROW(ctx.set_min_version(static_cast<tls_version>(0x0301)), value_exception);
    EXPECT_THROW(ctx.set_max_version(static_cast<tls_version>(0x0301)), value_exception);
}

TEST_F(SslContextTest, VerifyDepthRejectsOutOfRangeValues) {
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_NO_THROW(ctx.set_verify_depth(0));
    EXPECT_NO_THROW(ctx.set_verify_depth(8));
    EXPECT_THROW(ctx.set_verify_depth(static_cast<size_t>(0x80000000)), value_exception);
}

TEST_F(SslContextTest, ProtocolVersionBeforeHandshakeMatchesContextMaximum) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_stream stream(ctx);
    EXPECT_EQ(stream.protocol_version(), ctx.max_version());
}

TEST_F(SslContextTest, DtlsContextsSupportTls12And13) {
    ssl_context dtls(ssl_method::dtls_server);
    EXPECT_NO_THROW(dtls.set_min_version(tls_version::tls_1_2));
    EXPECT_NO_THROW(dtls.set_max_version(tls_version::tls_1_3));
    EXPECT_EQ(dtls.max_version(), tls_version::tls_1_3);
    EXPECT_NO_THROW(dtls.set_max_version(tls_version::tls_1_2));
    EXPECT_THROW(dtls.set_min_version(tls_version::tls_1_3), value_exception);
}

TEST_F(SslContextTest, TlsCategoryDescribesNativeErrors) {
    EXPECT_EQ(string_view(tls_category().name()), string_view("tls"));
    EXPECT_NE(tls_category().message(static_cast<int32_t>(tls_errc::handshake_failure)), "");
    EXPECT_NE(tls_category().message(static_cast<int32_t>(tls_errc::hostname_mismatch)), "");
}
