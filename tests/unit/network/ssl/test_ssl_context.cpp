#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/ssl/ssl_session_cache.hpp>
#include <NeForce/network/ssl/tls/tls_session.hpp>
#include <NeForce/core/crypto/crl.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/file/file.hpp>
#include <helper/async.hpp>
#include <helper/tls_vectors.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::resource_path;

namespace {
    byte_vector read_ocsp_fixture() {
        file input;
        if (!input.open(resource_path("crypto/ocsp_good_sha256.der"), false, file_access::read)) {
            return {};
        }
        const string content = input.read_binary();
        return byte_vector(reinterpret_cast<const byte_t*>(content.data()), content.size());
    }

    shared_ptr<tls_session> make_cache_session() {
        const byte_vector secret = byte_vector(32, 0x11);
        const optional<tls_session> created = tls_session::create(
                tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                const_byte_view(secret.data(), secret.size()), const_byte_view(), system_clock::now(), seconds(60));
        return created ? make_shared<tls_session>(*created) : shared_ptr<tls_session>();
    }
} // namespace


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
    const shared_ptr<tls_session> first = make_cache_session();
    const shared_ptr<tls_session> second = make_cache_session();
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
    EXPECT_NO_THROW(ctx.set_options(ssl_option::no_ssl_2 | ssl_option::no_ssl_3));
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
    EXPECT_NO_THROW(ctx.set_session_cache_size(128_B));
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
    EXPECT_THROW(ctx.set_options(ssl_option::no_tls_1_3), ssl_exception);
    EXPECT_THROW(ctx.set_verify_mode(ssl_verify::peer), ssl_exception);
    EXPECT_THROW(ctx.require_client_certificate(), ssl_exception);
    EXPECT_THROW(ctx.set_cipher_list("ECDHE-RSA-AES128-GCM-SHA256"), ssl_exception);
    EXPECT_THROW(ctx.set_ciphersuites("TLS_AES_128_GCM_SHA256"), ssl_exception);
    EXPECT_THROW(ctx.set_groups({"x25519"}), ssl_exception);
    EXPECT_THROW(ctx.set_default_options(), ssl_exception);
    EXPECT_THROW(ctx.set_session_cache_size(4_B), ssl_exception);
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

TEST_F(SslContextTest, CertificateLoadingSkipsMalformedPemBlocks) {
    ASSERT_TRUE(resource_path("test-server.crt").exists());
    ASSERT_TRUE(resource_path("test-server.key").exists());
    file cert_file;
    ASSERT_TRUE(cert_file.open(resource_path("test-server.crt"), false, file_access::read));
    const string cert_pem = cert_file.read_binary();
    cert_file.close();
    file key_file;
    ASSERT_TRUE(key_file.open(resource_path("test-server.key"), false, file_access::read));
    const string key_pem = key_file.read_binary();
    key_file.close();
    const string bad_blocks[] = {
            "-----BEGIN CERTIFICATE-----\n!!!!\n-----END CERTIFICATE-----\n",
            "-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n",
    };
    for (const string& bad: bad_blocks) {
        ssl_context bad_first(ssl_method::tls_server);
        EXPECT_NO_THROW(bad_first.load_certificate_memory(bad + cert_pem, key_pem));
        EXPECT_TRUE(bad_first.has_certificate());
        ssl_context bad_middle(ssl_method::tls_server);
        EXPECT_NO_THROW(bad_middle.load_certificate_memory(cert_pem + bad + cert_pem, key_pem));
        EXPECT_TRUE(bad_middle.has_certificate());
        ssl_context only_bad(ssl_method::tls_server);
        EXPECT_THROW(only_bad.load_certificate_memory(bad, key_pem), ssl_exception);
    }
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
    tls.set_options(ssl_option::no_tls_1_3);
    EXPECT_EQ(tls.min_version(), tls_version::tls_1_2);
    EXPECT_EQ(tls.max_version(), tls_version::tls_1_2);
    ssl_context tls13(ssl_method::tls_client);
    tls13.set_options(ssl_option::no_tls_1_2);
    EXPECT_EQ(tls13.min_version(), tls_version::tls_1_3);
    EXPECT_EQ(tls13.max_version(), tls_version::tls_1_3);
    EXPECT_THROW(tls13.set_options(ssl_option::no_tls_1_3), value_exception);

    ssl_context dtls(ssl_method::dtls_server);
    dtls.set_options(ssl_option::no_tls_1_3);
    EXPECT_EQ(dtls.max_version(), tls_version::tls_1_2);
    EXPECT_THROW(dtls.set_options(ssl_option::no_tls_1_2), value_exception);
    ssl_context dtls13(ssl_method::dtls_server);
    dtls13.set_max_version(tls_version::tls_1_3);
    dtls13.set_options(ssl_option::no_tls_1_2);
    EXPECT_EQ(dtls13.min_version(), tls_version::tls_1_3);
    EXPECT_EQ(dtls13.max_version(), tls_version::tls_1_3);
    ssl_context dtls_both(ssl_method::dtls_client);
    EXPECT_THROW(dtls_both.set_options(ssl_option::no_tls_1_2 | ssl_option::no_tls_1_3), value_exception);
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

TEST_F(SslContextTest, SessionCacheIgnoresNullStoreAndReturnsOwnership) {
    ssl_session_cache cache;
    cache.store("host", ports(443), shared_ptr<tls_session>());
    EXPECT_EQ(cache.get_stats().stored, 0u);

    const shared_ptr<tls_session> session = make_cache_session();
    ASSERT_NE(session, nullptr);
    cache.store("host", ports(443), session);
    const shared_ptr<tls_session> acquired = cache.acquire("host", ports(443));
    ASSERT_NE(acquired, nullptr);
    EXPECT_EQ(acquired, session);
    EXPECT_FALSE(static_cast<bool>(cache.acquire("host", ports(443))));
}

TEST_F(SslContextTest, SessionCacheEvictsAndPurgesExpiredSessions) {
    ssl_session_cache cache;
    const byte_vector secret = byte_vector(16, 0x33);
    const auto make_holder = [&secret](const bool expired) -> shared_ptr<tls_session> {
        const auto created = tls_session::create(
                tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, const_byte_view(),
                const_byte_view(secret.data(), secret.size()), const_byte_view(),
                expired ? system_clock::now() - time_cast<system_clock::duration>(seconds(120)) : system_clock::now(),
                seconds(60));
        return created ? make_shared<tls_session>(*created) : shared_ptr<tls_session>();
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
    const shared_ptr<tls_session> first = cache.acquire("purge", ports(443));
    ASSERT_NE(first, nullptr);
    EXPECT_TRUE(first->resumable());
    cache.clear();
}

TEST_F(SslContextTest, SessionCacheCapsEndpointTable) {
    ssl_session_cache cache;
    const shared_ptr<tls_session> session = make_cache_session();
    ASSERT_NE(session, nullptr);
    for (size_t index = 0; index < 1024; ++index) {
        cache.store("endpoint-" + to_string(index), ports(443), session);
    }
    EXPECT_EQ(cache.get_stats().stored, 1024u);
    EXPECT_EQ(cache.get_stats().evicted, 0u);
    cache.store("overflow", ports(443), session);
    const ssl_session_cache::stats stats = cache.get_stats();
    EXPECT_EQ(stats.stored, 1025u);
    EXPECT_GE(stats.evicted, 1u);
    EXPECT_EQ(cache.acquire("overflow", ports(443)), session);
}

TEST_F(SslContextTest, OcspStaplingSettersValidateResponses) {
    const byte_vector good = read_ocsp_fixture();
    ASSERT_FALSE(good.empty());
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_NO_THROW(ctx.set_ocsp_stapling_responses({good}));
    EXPECT_NO_THROW(ctx.set_ocsp_stapling_responses({byte_vector(), good}));
    EXPECT_THROW(ctx.set_ocsp_stapling_responses({byte_vector{1, 2, 3}}), value_exception);
    EXPECT_THROW(ctx.set_ocsp_stapling_responses({byte_vector{0x30, 0x00}}), value_exception);
    EXPECT_NO_THROW(ctx.set_ocsp_response(const_byte_view(good.data(), good.size())));
    EXPECT_THROW(ctx.set_ocsp_response(const_byte_view(good.data(), 3)), value_exception);
    EXPECT_NO_THROW(ctx.set_ocsp_response(const_byte_view()));
    EXPECT_NO_THROW(ctx.enable_ocsp_stapling());
    EXPECT_NO_THROW(ctx.enable_ocsp_stapling(false));
    EXPECT_NO_THROW(ignore = ctx.clone());

    ssl_context source(ssl_method::tls_server);
    ssl_context moved(move(source));
    EXPECT_THROW(source.set_ocsp_stapling_responses({good}), ssl_exception);
    EXPECT_THROW(source.set_ocsp_response(const_byte_view(good.data(), good.size())), ssl_exception);
    EXPECT_THROW(source.enable_ocsp_stapling(), ssl_exception);
}

TEST_F(SslContextTest, AddCertificateLoadsPrimaryWhenEmpty) {
    const path ec_cert = resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key = resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert.exists() || !ec_key.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_FALSE(ctx.has_certificate());
    EXPECT_TRUE(ctx.add_certificate(ec_cert, ec_key));
    EXPECT_TRUE(ctx.has_certificate());
    ssl_context shared = ctx.share();
    EXPECT_TRUE(shared.has_certificate());
    ssl_context moved = move(ctx);
    EXPECT_TRUE(moved.has_certificate());
    ssl_context assigned(ssl_method::tls_server);
    assigned = move(moved);
    EXPECT_TRUE(assigned.has_certificate());
}

TEST_F(SslContextTest, AddCertificateAppendsAdditionalCredentials) {
    const path rsa_cert = resource_path("test-server.crt");
    const path rsa_key = resource_path("test-server.key");
    const path ec_cert = resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key = resource_path("crypto/ecc-dtls/server-ec.key");
    if (!rsa_cert.exists() || !rsa_key.exists() || !ec_cert.exists() || !ec_key.exists()) {
        GTEST_SKIP() << "certificate fixtures are missing";
    }
    ssl_context ctx(ssl_method::tls_server);
    ASSERT_TRUE(ctx.load_certificate(rsa_cert, rsa_key));
    EXPECT_TRUE(ctx.add_certificate(ec_cert, ec_key));
    EXPECT_TRUE(ctx.has_certificate());
    ssl_context shared = ctx.share();
    EXPECT_TRUE(shared.has_certificate());
    ssl_context cloned = ctx.clone();
    EXPECT_TRUE(cloned.has_certificate());
    EXPECT_FALSE(ctx.add_certificate(path{"/nonexistent/cert.pem"}, path{"/nonexistent/key.pem"}));
    EXPECT_FALSE(ctx.add_certificate(path{"/nonexistent/cert.pem"}, ec_key));
    EXPECT_THROW(ctx.add_certificate(ec_cert, resource_path("cacert.pem")), ssl_exception);
    EXPECT_THROW(ctx.add_certificate_memory("", ""), value_exception);
    EXPECT_THROW(ctx.add_certificate_memory("not-valid-pem", "not-valid-pem"), ssl_exception);
}

TEST_F(SslContextTest, AddCertificateMemorySharesConfigAcrossInstances) {
    const path rsa_cert = resource_path("test-server.crt");
    const path rsa_key = resource_path("test-server.key");
    if (!rsa_cert.exists() || !rsa_key.exists()) {
        GTEST_SKIP() << "certificate fixtures are missing";
    }
    file cert_file;
    ASSERT_TRUE(cert_file.open(rsa_cert, false, file_access::read));
    const string cert_pem = cert_file.read_binary();
    cert_file.close();
    file key_file;
    ASSERT_TRUE(key_file.open(rsa_key, false, file_access::read));
    const string key_pem = key_file.read_binary();
    key_file.close();
    ssl_context base(ssl_method::tls_server);
    EXPECT_FALSE(base.has_certificate());
    ssl_context shared = base.share();
    EXPECT_NO_THROW(shared.add_certificate_memory(cert_pem, key_pem));
    EXPECT_TRUE(shared.has_certificate());
    EXPECT_TRUE(base.has_certificate());
    EXPECT_NO_THROW(base.add_certificate_memory(cert_pem, key_pem));
    EXPECT_TRUE(shared.has_certificate());
    ssl_context invalid = move(base);
    ssl_context invalid_ctx(ssl_method::tls_server);
    ssl_context moved_away = move(invalid_ctx);
    EXPECT_FALSE(invalid_ctx.has_certificate());
    EXPECT_THROW(invalid_ctx.add_certificate_memory(cert_pem, key_pem), ssl_exception);
    (void) invalid;
    (void) moved_away;
}

TEST_F(SslContextTest, LoadCertificateReturnsFalseForExistingInvalidPemFiles) {
    ASSERT_TRUE(resource_path("test-server.crt").exists());
    ASSERT_TRUE(resource_path("cacert.pem").exists());
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_FALSE(ctx.load_certificate(resource_path("cacert.pem"), resource_path("cacert.pem")));
    EXPECT_FALSE(ctx.load_certificate(resource_path("test-server.crt"), resource_path("cacert.pem")));
    EXPECT_FALSE(ctx.has_certificate());
}

TEST_F(SslContextTest, CertificateMemoryPathsRejectEmptyAndInvalidContext) {
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_THROW(ctx.load_certificate_memory("", "key"), value_exception);
    EXPECT_THROW(ctx.load_certificate_memory("cert", ""), value_exception);
    EXPECT_THROW(ctx.add_certificate_memory("", "key"), value_exception);
    EXPECT_THROW(ctx.add_certificate_memory("cert", ""), value_exception);
    ssl_context invalid_source(ssl_method::tls_server);
    ssl_context invalid = move(invalid_source);
    EXPECT_THROW(invalid.load_certificate_memory("cert", "key"), ssl_exception);
    EXPECT_THROW(invalid.add_certificate_memory("cert", "key"), ssl_exception);
}

TEST_F(SslContextTest, SelfMoveAssignmentKeepsContextAndAddCertificateKeyOpenFails) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_context* pointer = &ctx;
    ctx = move(*pointer);
    EXPECT_TRUE(ctx.is_valid());
    ssl_context server(ssl_method::tls_server);
    ASSERT_TRUE(resource_path("test-server.crt").exists());
    EXPECT_FALSE(server.add_certificate(resource_path("test-server.crt"), path{"/nonexistent/key.pem"}));
    EXPECT_FALSE(server.add_certificate(resource_path("test-server.crt"), path{"/nonexistent/key.pem"}));
}

TEST_F(SslContextTest, CipherListsIgnoreWhitespaceAndUnknownTokens) {
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_NO_THROW(ctx.set_cipher_list("   :\t:"));
    EXPECT_NO_THROW(ctx.set_cipher_list("unknown-cipher"));
    EXPECT_NO_THROW(ctx.set_ciphersuites("unknown-suite"));
    EXPECT_TRUE(ctx.is_valid());
}

TEST_F(SslContextTest, GroupAliasesAreAllAcceptedWithX25519) {
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_NO_THROW(ctx.set_groups({"X25519", "p-256"}));
    EXPECT_NO_THROW(ctx.set_groups({"x25519", "secp256r1"}));
    EXPECT_NO_THROW(ctx.set_groups({"X25519", "P-384"}));
    EXPECT_NO_THROW(ctx.set_groups({"x25519", "secp384r1"}));
    EXPECT_NO_THROW(ctx.set_groups({"X25519", "P-521"}));
    EXPECT_NO_THROW(ctx.set_groups({"X25519", "secp521r1"}));
}

TEST_F(SslContextTest, DefaultOptionsRespectDtlsVersionCeiling) {
    ssl_context dtls(ssl_method::dtls_server);
    dtls.set_max_version(tls_version::tls_1_3);
    EXPECT_EQ(dtls.max_version(), tls_version::tls_1_3);
    EXPECT_NO_THROW(dtls.set_default_options());
    EXPECT_EQ(dtls.min_version(), tls_version::tls_1_2);
    EXPECT_EQ(dtls.max_version(), tls_version::tls_1_2);
}

TEST_F(SslContextTest, SetMinVersionAboveMaxIsRejected) {
    ssl_context ctx(ssl_method::tls_client);
    ctx.set_max_version(tls_version::tls_1_2);
    EXPECT_THROW(ctx.set_min_version(tls_version::tls_1_3), value_exception);
    EXPECT_EQ(ctx.min_version(), tls_version::tls_1_2);
    EXPECT_EQ(ctx.max_version(), tls_version::tls_1_2);
}

TEST_F(SslContextTest, VerifyLocationsCombineFileAndDirectory) {
    ssl_context ctx(ssl_method::tls_client);
    const path directory = resource_path("crypto/ecc-dtls");
    ASSERT_TRUE(directory.exists());
    EXPECT_TRUE(ctx.load_verify_locations(resource_path("cacert.pem"), directory));
    EXPECT_TRUE(ctx.load_verify_locations(path{"/nonexistent/ca.pem"}, directory));
    EXPECT_TRUE(ctx.load_verify_locations(resource_path("cacert.pem"), path{"/nonexistent/dir"}));
    EXPECT_FALSE(ctx.load_verify_locations(path{"/nonexistent/ca.pem"}, path{"/nonexistent/dir"}));
}

TEST_F(SslContextTest, OcspStaplingResponseSizeLimitIsEnforced) {
    ssl_context ctx(ssl_method::tls_server);
    const byte_vector oversized(static_cast<size_t>(0xFFFFU - 8U + 1U), 0x30);
    EXPECT_THROW(ctx.set_ocsp_stapling_responses({oversized}), value_exception);
    const byte_vector at_limit(static_cast<size_t>(0xFFFFU - 8U), 0x30);
    EXPECT_THROW(ctx.set_ocsp_stapling_responses({at_limit}), value_exception);
}

TEST_F(SslContextTest, AlpnProtocolLengthBoundaryIsInclusive) {
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_NO_THROW(ctx.set_alpn_protos({string(255, 'a')}));
    EXPECT_NO_THROW(ctx.set_alpn_protos({string(1, 'a'), string(254, 'b')}));
    EXPECT_THROW(ctx.set_alpn_protos({string(256, 'a')}), value_exception);
}

TEST_F(SslContextTest, VerifyDepthMaximumBoundaryIsAccepted) {
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_NO_THROW(ctx.set_verify_depth(static_cast<size_t>(0x7FFFFFFF)));
    EXPECT_THROW(ctx.set_verify_depth(static_cast<size_t>(0x80000000)), value_exception);
}

TEST_F(SslContextTest, OcspStaplingExactLimitReachesResponseValidation) {
    ssl_context ctx(ssl_method::tls_server);
    const size_t limit = static_cast<size_t>(0xFFFFU - 8U);
    const byte_vector at_limit(limit, 0x30);
    try {
        ctx.set_ocsp_stapling_responses({at_limit});
        FAIL() << "expected malformed OCSP response rejection";
    } catch (const value_exception& error) {
        const string message(error.what());
        EXPECT_NE(message.find("Invalid OCSP stapling response"), string::npos);
        EXPECT_EQ(message.find("too large"), string::npos);
    }
    const byte_vector over_limit(limit + 1, 0x30);
    try {
        ctx.set_ocsp_stapling_responses({over_limit});
        FAIL() << "expected oversized OCSP response rejection";
    } catch (const value_exception& error) {
        const string message(error.what());
        EXPECT_NE(message.find("OCSP stapling response is too large"), string::npos);
    }
}

TEST_F(SslContextTest, ClientContextsLoadSystemTrustStoreByDefault) {
    x509_store probe;
    const bool system_store_available = probe.load_default_paths();
    ssl_context tls_client_ctx(ssl_method::tls_client);
    ssl_context dtls_client_ctx(ssl_method::dtls_client);
    ssl_context tls_server_ctx(ssl_method::tls_server);
    ssl_context dtls_server_ctx(ssl_method::dtls_server);
    if (system_store_available) {
        EXPECT_GT(tls_client_ctx.trust_store_size(), 0u);
        EXPECT_GT(dtls_client_ctx.trust_store_size(), 0u);
    } else {
        EXPECT_EQ(tls_client_ctx.trust_store_size(), 0u);
        EXPECT_EQ(dtls_client_ctx.trust_store_size(), 0u);
    }
    EXPECT_EQ(tls_server_ctx.trust_store_size(), 0u);
    EXPECT_EQ(dtls_server_ctx.trust_store_size(), 0u);
    EXPECT_EQ(ssl_context().trust_store_size(), 0u);
}

TEST_F(SslContextTest, ExplicitVerifyLocationsAppendToDefaultTrustStore) {
    ssl_context first(ssl_method::tls_client);
    ssl_context second(ssl_method::tls_client);
    const size_t base = first.trust_store_size();
    EXPECT_EQ(second.trust_store_size(), base);
    EXPECT_TRUE(first.load_verify_locations(resource_path("cacert.pem"), path{}));
    EXPECT_GT(first.trust_store_size(), base);
    EXPECT_EQ(second.trust_store_size(), base);
    EXPECT_FALSE(first.load_verify_locations(path{"/nonexistent/ca.pem"}, path{}));
    EXPECT_GT(first.trust_store_size(), base);
}

TEST_F(SslContextTest, LegacyOptionBitsAreAcceptedAndUnknownBitsRejected) {
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_NO_THROW(ctx.set_options(ssl_option::no_ssl_2));
    EXPECT_NO_THROW(ctx.set_options(ssl_option::no_ssl_3 | ssl_option::no_tls_1 | ssl_option::no_tls_1_1));
    EXPECT_EQ(ctx.min_version(), tls_version::tls_1_2);
    EXPECT_EQ(ctx.max_version(), tls_version::tls_1_3);
    EXPECT_THROW(ctx.set_options(static_cast<ssl_option>(static_cast<uint64_t>(1) << 6)), value_exception);
    EXPECT_THROW(ctx.set_options(ssl_option::no_tls_1_2 | static_cast<ssl_option>(static_cast<uint64_t>(1) << 63)),
                 value_exception);
    EXPECT_EQ(ctx.min_version(), tls_version::tls_1_2);
    EXPECT_EQ(ctx.max_version(), tls_version::tls_1_3);
}

TEST_F(SslContextTest, OptionBitsAreDistinct) {
    const uint64_t bits[] = {
            static_cast<uint64_t>(ssl_option::no_ssl_2),   static_cast<uint64_t>(ssl_option::no_ssl_3),
            static_cast<uint64_t>(ssl_option::no_tls_1),   static_cast<uint64_t>(ssl_option::no_tls_1_1),
            static_cast<uint64_t>(ssl_option::no_tls_1_2), static_cast<uint64_t>(ssl_option::no_tls_1_3)};
    for (const uint64_t bit: bits) {
        EXPECT_NE(bit, 0u);
    }
    for (size_t left = 0; left < 6; ++left) {
        for (size_t right = left + 1; right < 6; ++right) {
            EXPECT_EQ(bits[left] & bits[right], 0u);
        }
    }
}

TEST_F(SslContextTest, DisablingTlsVersionsNeverEnablesOtherVersions) {
    ssl_context only13(ssl_method::tls_client);
    only13.set_options(ssl_option::no_tls_1_2);
    EXPECT_EQ(only13.min_version(), tls_version::tls_1_3);
    EXPECT_EQ(only13.max_version(), tls_version::tls_1_3);
    EXPECT_THROW(only13.set_options(ssl_option::no_tls_1_3), value_exception);
    EXPECT_EQ(only13.min_version(), tls_version::tls_1_3);
    EXPECT_EQ(only13.max_version(), tls_version::tls_1_3);

    ssl_context only12(ssl_method::tls_client);
    only12.set_options(ssl_option::no_tls_1_3);
    EXPECT_EQ(only12.min_version(), tls_version::tls_1_2);
    EXPECT_EQ(only12.max_version(), tls_version::tls_1_2);
    EXPECT_THROW(only12.set_options(ssl_option::no_tls_1_2), value_exception);
    EXPECT_EQ(only12.min_version(), tls_version::tls_1_2);
    EXPECT_EQ(only12.max_version(), tls_version::tls_1_2);

    ssl_context tls_only13(ssl_method::tls_client);
    tls_only13.set_options(ssl_option::no_tls_1_2);
    EXPECT_EQ(tls_only13.min_version(), tls_version::tls_1_3);
    EXPECT_EQ(tls_only13.max_version(), tls_version::tls_1_3);

    ssl_context capped12(ssl_method::tls_client);
    capped12.set_max_version(tls_version::tls_1_2);
    EXPECT_THROW(capped12.set_options(ssl_option::no_tls_1_2), value_exception);
    EXPECT_EQ(capped12.min_version(), tls_version::tls_1_2);
    EXPECT_EQ(capped12.max_version(), tls_version::tls_1_2);

    ssl_context floored13(ssl_method::tls_client);
    floored13.set_min_version(tls_version::tls_1_3);
    EXPECT_THROW(floored13.set_options(ssl_option::no_tls_1_3), value_exception);
    EXPECT_EQ(floored13.min_version(), tls_version::tls_1_3);
    EXPECT_EQ(floored13.max_version(), tls_version::tls_1_3);

    ssl_context both(ssl_method::tls_client);
    EXPECT_THROW(both.set_options(ssl_option::no_tls_1_2 | ssl_option::no_tls_1_3), value_exception);
    EXPECT_EQ(both.min_version(), tls_version::tls_1_2);
    EXPECT_EQ(both.max_version(), tls_version::tls_1_3);
}

TEST_F(SslContextTest, VerifyModeRejectsPostHandshakeAndUnknownBits) {
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_NO_THROW(ctx.set_verify_mode(ssl_verify::peer));
    EXPECT_NO_THROW(ctx.set_verify_mode(ssl_verify::none));
    EXPECT_NO_THROW(ctx.set_verify_mode(ssl_verify::peer | ssl_verify::fail_if_no_peer_cert));
    EXPECT_NO_THROW(ctx.set_verify_mode(ssl_verify::peer | ssl_verify::client_once));
    EXPECT_THROW(ctx.set_verify_mode(ssl_verify::post_handshake), value_exception);
    EXPECT_THROW(ctx.set_verify_mode(ssl_verify::peer | ssl_verify::post_handshake), value_exception);
    EXPECT_THROW(ctx.set_verify_mode(static_cast<ssl_verify>(static_cast<byte_t>(0x10))), value_exception);
    EXPECT_NO_THROW(ctx.set_verify_mode(ssl_verify::none));
}

TEST_F(SslContextTest, Tls12AccelerationRequiresTlsMethodAndTls12Range) {
    ssl_context dtls_client_ctx(ssl_method::dtls_client);
    EXPECT_THROW(dtls_client_ctx.enable_tls12_short_connection_acceleration(), value_exception);
    EXPECT_NO_THROW(dtls_client_ctx.enable_tls12_short_connection_acceleration(false));
    ssl_context dtls_server_ctx(ssl_method::dtls_server);
    EXPECT_THROW(dtls_server_ctx.enable_tls12_short_connection_acceleration(true), value_exception);

    ssl_context default_range(ssl_method::tls_client);
    EXPECT_NO_THROW(default_range.enable_tls12_short_connection_acceleration());
    EXPECT_EQ(default_range.max_version(), tls_version::tls_1_3);

    ssl_context tls13_only(ssl_method::tls_client);
    tls13_only.set_min_version(tls_version::tls_1_3);
    EXPECT_THROW(tls13_only.enable_tls12_short_connection_acceleration(true), value_exception);

    ssl_context tls12_only(ssl_method::tls_client);
    tls12_only.set_max_version(tls_version::tls_1_2);
    EXPECT_NO_THROW(tls12_only.enable_tls12_short_connection_acceleration(true));
}

TEST_F(SslContextTest, Tls12AccelerationRequiresSessionReuse) {
    ssl_context ctx(ssl_method::tls_client);
    ctx.enable_session_reuse(false);
    EXPECT_THROW(ctx.enable_tls12_short_connection_acceleration(true), value_exception);
    ctx.enable_session_reuse(true);
    EXPECT_NO_THROW(ctx.enable_tls12_short_connection_acceleration(true));
    ctx.enable_session_reuse(false);
    EXPECT_NO_THROW(ctx.enable_tls12_short_connection_acceleration(false));
    EXPECT_THROW(ctx.enable_tls12_short_connection_acceleration(true), value_exception);
}

TEST_F(SslContextTest, RevocationAndEarlyDataConfiguration) {
    ssl_context context(ssl_method::tls_client);
    EXPECT_EQ(context.revocation_policy(), ssl_revocation_policy::required);
    context.set_revocation_policy(ssl_revocation_policy::required);
    EXPECT_EQ(context.revocation_policy(), ssl_revocation_policy::required);
    EXPECT_THROW(context.set_revocation_policy(static_cast<ssl_revocation_policy>(99)), value_exception);
    context.set_revocation_policy(ssl_revocation_policy::best_effort);
    EXPECT_EQ(context.revocation_policy(), ssl_revocation_policy::best_effort);

    EXPECT_TRUE(context.load_crl_file(resource_path("crypto/revocation_root.crl")));
    EXPECT_EQ(context.crl_count(), 1u);
    EXPECT_TRUE(context.load_ocsp_response_file(resource_path("crypto/ocsp_good_sha256.der")));
    EXPECT_EQ(context.ocsp_response_count(), 1u);
    EXPECT_FALSE(context.load_crl_data(const_byte_view()));
    EXPECT_FALSE(context.load_ocsp_response_data(const_byte_view()));
    ssl_context data_context(ssl_method::tls_client);
    file crl_input;
    ASSERT_TRUE(crl_input.open(resource_path("crypto/revocation_root.crl"), false, file_access::read));
    const string crl_pem = crl_input.read_binary();
    const optional<crl> parsed_crl = crl::parse_pem(crl_pem.view());
    ASSERT_TRUE(parsed_crl.has_value());
    EXPECT_TRUE(data_context.load_crl_data(parsed_crl->der().view()));
    const byte_vector ocsp = read_ocsp_fixture();
    ASSERT_FALSE(ocsp.empty());
    EXPECT_TRUE(data_context.load_ocsp_response_data(ocsp.view()));

    ssl_context dtls(ssl_method::dtls_client);
    EXPECT_THROW(dtls.require_ocsp_stapling(), value_exception);

    EXPECT_FALSE(context.early_data_enabled());
    context.enable_early_data();
    EXPECT_TRUE(context.early_data_enabled());
    context.enable_early_data(false);
    EXPECT_FALSE(context.early_data_enabled());
    EXPECT_EQ(context.early_data_replay_capacity(), 4096u);
    context.set_early_data_replay_capacity(0);
    EXPECT_EQ(context.early_data_replay_capacity(), 0u);
}
