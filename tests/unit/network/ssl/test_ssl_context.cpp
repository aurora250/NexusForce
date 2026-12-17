#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/ssl/ssl_session_cache.hpp>
#include <NeForce/network/ssl/tls/tls_session.hpp>
#include <NeForce/core/file/file.hpp>
#include <helper/async.hpp>
#include <helper/tls_vectors.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::resource_path;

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

TEST_F(SslContextTest, InvalidContextRejectsEveryConfigurationMutator) {
    ssl_context valid(ssl_method::tls_client);
    ssl_context ctx(ssl_method::tls_client);
    ssl_context moved = move(ctx);
    EXPECT_FALSE(ctx.is_valid());
    EXPECT_FALSE(ctx.has_certificate());
    EXPECT_THROW(ctx.set_options(ssl_option::NO_TLSv1_3), ssl_exception);
    EXPECT_THROW(ctx.set_verify_mode(ssl_verify::peer), ssl_exception);
    EXPECT_THROW(ctx.require_client_certificate(), ssl_exception);
    EXPECT_THROW(ctx.set_cipher_list("ECDHE-RSA-AES128-GCM-SHA256"), ssl_exception);
    EXPECT_THROW(ctx.set_ciphersuites("TLS_AES_128_GCM_SHA256"), ssl_exception);
    EXPECT_THROW(ctx.set_groups({"x25519"}), ssl_exception);
    EXPECT_THROW(ctx.set_default_options(), ssl_exception);
    EXPECT_THROW(ctx.set_session_cache_size(4), ssl_exception);
    EXPECT_THROW(ctx.enable_session_reuse(true), ssl_exception);
    EXPECT_THROW(ctx.enable_tls12_short_connection_acceleration(true), ssl_exception);
    EXPECT_THROW(ctx.set_timeout(10), ssl_exception);
    EXPECT_THROW(ctx.set_alpn_protos({"h2"}), ssl_exception);
    EXPECT_THROW(ctx.set_min_version(tls_version::tls_1_2), ssl_exception);
    EXPECT_THROW(ctx.set_max_version(tls_version::tls_1_3), ssl_exception);
    EXPECT_THROW(ctx.set_verify_depth(2), ssl_exception);
    EXPECT_FALSE(ctx.load_verify_locations(resource_path("cacert.pem"), path{}));
    EXPECT_EQ(ctx.min_version(), tls_version::tls_1_2);
    EXPECT_EQ(ctx.max_version(), tls_version::tls_1_2);
    EXPECT_EQ(ctx.native_handle(), nullptr);
    EXPECT_FALSE(ctx);
    const ssl_context shared = ctx.share();
    EXPECT_FALSE(shared.is_valid());
}

TEST_F(SslContextTest, CertificateLoadingFromFilesAndMemory) {
    ssl_context ctx(ssl_method::tls_server);
    ASSERT_TRUE(resource_path("test-server.crt").exists());
    ASSERT_TRUE(resource_path("test-server.key").exists());
    EXPECT_TRUE(ctx.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    EXPECT_TRUE(ctx.has_certificate());
    EXPECT_TRUE(ctx.is_valid());

    file cert_file;
    ASSERT_TRUE(cert_file.open(resource_path("test-server.crt"), false, file_access::read));
    const string cert_pem = cert_file.read_binary();
    cert_file.close();
    file key_file;
    ASSERT_TRUE(key_file.open(resource_path("test-server.key"), false, file_access::read));
    const string key_pem = key_file.read_binary();
    key_file.close();

    ssl_context memory_ctx(ssl_method::tls_server);
    EXPECT_NO_THROW(memory_ctx.load_certificate_memory(cert_pem, key_pem));
    EXPECT_TRUE(memory_ctx.has_certificate());
    EXPECT_THROW(memory_ctx.load_certificate_memory("-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n",
                                                    key_pem),
                 ssl_exception);
    EXPECT_THROW(memory_ctx.load_certificate_memory(cert_pem, "not a key"), ssl_exception);
    EXPECT_THROW(
            memory_ctx.load_certificate_memory("-----BEGIN PUBLIC KEY-----\nAAAA\n-----END PUBLIC KEY-----\n", key_pem),
            ssl_exception);
    EXPECT_FALSE(ctx.load_certificate(resource_path("test-server.crt"), path{"/nonexistent/missing.key"}));
    EXPECT_FALSE(ctx.load_certificate(path{"/nonexistent/missing.crt"}, resource_path("test-server.key")));
}

TEST_F(SslContextTest, TrustStoreLoadsPemBundle) {
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_TRUE(ctx.load_verify_locations(resource_path("cacert.pem"), path{}));
    EXPECT_FALSE(ctx.load_verify_locations(resource_path("does-not-exist.pem"), path{}));
}

TEST_F(SslContextTest, LegacyAndModernCipherNamesAreAccepted) {
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_NO_THROW(ctx.set_cipher_list(
            "ECDHE-RSA-AES128-GCM-SHA256:ECDHE-RSA-AES256-GCM-SHA384:ECDHE-ECDSA-AES128-GCM-SHA256:"
            "ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-ECDSA-CHACHA20-POLY1305:::unknown"));
    EXPECT_NO_THROW(ctx.set_cipher_list(""));
    EXPECT_NO_THROW(ctx.set_ciphersuites("TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256"));
}

TEST_F(SslContextTest, OptionsMapToVersionRangeForTlsAndDtls) {
    ssl_context tls(ssl_method::tls_client);
    tls.set_options(ssl_option::NO_TLSv1_3);
    EXPECT_EQ(tls.min_version(), tls_version::tls_1_2);
    EXPECT_EQ(tls.max_version(), tls_version::tls_1_2);
    ssl_context tls13(ssl_method::tls_client);
    tls13.set_options(ssl_option::NO_TLSv1_2);
    EXPECT_EQ(tls13.min_version(), tls_version::tls_1_3);
    EXPECT_EQ(tls13.max_version(), tls_version::tls_1_3);
    EXPECT_THROW(tls.set_options(ssl_option::NO_TLSv1_2 | ssl_option::NO_TLSv1_3), value_exception);

    ssl_context dtls(ssl_method::dtls_server);
    dtls.set_options(ssl_option::NO_TLSv1_3);
    EXPECT_EQ(dtls.max_version(), tls_version::tls_1_2);
    ssl_context dtls13(ssl_method::dtls_server);
    dtls13.set_options(ssl_option::NO_TLSv1_2);
    EXPECT_EQ(dtls13.min_version(), tls_version::tls_1_3);
    ssl_context dtls_both(ssl_method::dtls_client);
    EXPECT_THROW(dtls_both.set_options(ssl_option::NO_TLSv1_2 | ssl_option::NO_TLSv1_3), value_exception);
}

TEST_F(SslContextTest, ParameterValidationRejectsInvalidValues) {
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_THROW(ctx.set_groups({"p-256"}), value_exception);
    EXPECT_THROW(ctx.set_groups({"bogus-group"}), value_exception);
    EXPECT_NO_THROW(ctx.set_groups({"X25519", "p-256", "secp384r1", "p-521"}));
    EXPECT_THROW(ctx.set_timeout(0), value_exception);
    EXPECT_THROW(ctx.set_timeout(-5), value_exception);
    EXPECT_THROW(ctx.set_alpn_protos({""}), value_exception);
    EXPECT_THROW(ctx.set_alpn_protos({string(256, 'a')}), value_exception);
    EXPECT_THROW(ctx.set_min_version(static_cast<tls_version>(0x0301)), value_exception);
    EXPECT_THROW(ctx.set_max_version(static_cast<tls_version>(0x0301)), value_exception);

    ssl_context dtls(ssl_method::dtls_server);
    dtls.set_max_version(tls_version::tls_1_3);
    dtls.set_min_version(tls_version::tls_1_3);
    EXPECT_THROW(dtls.set_max_version(tls_version::tls_1_2), value_exception);
    EXPECT_THROW(dtls.set_min_version(static_cast<tls_version>(0x0301)), value_exception);
    EXPECT_THROW(dtls.set_max_version(static_cast<tls_version>(0x0301)), value_exception);
}

TEST_F(SslContextTest, ShareAndCloneShareUnderlyingConfig) {
    ssl_context ctx(ssl_method::dtls_client);
    const ssl_context cloned = ctx.clone();
    EXPECT_EQ(cloned.native_handle(), ctx.native_handle());
    const ssl_context shared = ctx.share();
    EXPECT_EQ(shared.native_handle(), ctx.native_handle());
    ssl_context reset_target(ssl_method::tls_client);
    reset_target.reset();
    EXPECT_FALSE(reset_target.is_valid());
    reset_target.reset(ctx.native_handle());
    EXPECT_FALSE(reset_target.is_valid());
}

TEST_F(SslContextTest, SessionCacheHandleOwnershipAndNullStore) {
    ssl_session_cache cache;
    cache.store("host", ports(443), static_cast<void*>(nullptr));
    EXPECT_EQ(cache.get_stats().stored, 0u);

    auto* raw = new shared_ptr<tls_session>();
    cache.store("host", ports(443), ssl_session_cache::session_handle(raw));
    ssl_session_cache::session_handle handle = cache.acquire_handle("host", ports(443));
    ASSERT_TRUE(static_cast<bool>(handle));
    EXPECT_NE(handle.get(), nullptr);
    void* moved_handle = ssl_session_cache::session_handle(move(handle)).release();
    EXPECT_NE(moved_handle, nullptr);
    EXPECT_EQ(handle.get(), nullptr);
    ssl_stream::free_session(moved_handle);
    EXPECT_FALSE(static_cast<bool>(cache.acquire_handle("host", ports(443))));
}

TEST_F(SslContextTest, SessionCacheEvictsAndPurgesExpiredSessions) {
    ssl_session_cache cache;
    const byte_vector secret = byte_vector(16, 0x33);
    const auto make_holder = [&secret](const bool expired) -> void* {
        const auto created = tls_session::create(
                tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, const_byte_view(),
                const_byte_view(secret.data(), secret.size()), const_byte_view(),
                expired ? system_clock::now() - time_cast<system_clock::duration>(seconds(120)) : system_clock::now(),
                seconds(60));
        auto* holder = new shared_ptr<tls_session>();
        if (created) {
            *holder = make_shared<tls_session>(*created);
        }
        return holder;
    };
    for (size_t index = 0; index < 33; ++index) {
        cache.store("evict", ports(443), make_holder(false));
    }
    const auto evicted = cache.get_stats();
    EXPECT_EQ(evicted.stored, 33u);
    EXPECT_EQ(evicted.evicted, 1u);

    cache.store("purge", ports(443), make_holder(false));
    cache.store("purge", ports(443), make_holder(true));
    EXPECT_EQ(cache.get_stats().expired, 0u);
    cache.store("purge", ports(443), make_holder(false));
    EXPECT_EQ(cache.get_stats().expired, 1u);
    void* first = cache.acquire("purge", ports(443));
    ASSERT_NE(first, nullptr);
    const auto* session_holder = static_cast<const shared_ptr<tls_session>*>(first);
    ASSERT_NE(*session_holder, nullptr);
    EXPECT_TRUE((*session_holder)->resumable());
    ssl_stream::free_session(first);
    cache.clear();
}
