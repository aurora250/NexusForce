#include <gtest/gtest.h>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha512.hpp>
#include <NeForce/core/memory/memory_view.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <NeForce/network/smtp/smtp_transport_policy.hpp>
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
using namespace neforce;
using namespace neforce::dns;
using namespace neforce::smtp;

namespace {
    using mta_sts_http_provider = mta_sts_resolver::http_provider;

    struct test_certificate {
        EVP_PKEY* key{nullptr};
        X509* cert{nullptr};

        test_certificate() {
            EVP_PKEY_CTX* context = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr);
            if (context == nullptr) {
                return;
            }
            EVP_PKEY_keygen_init(context);
            EVP_PKEY_CTX_set_rsa_keygen_bits(context, 2048);
            EVP_PKEY_keygen(context, &key);
            EVP_PKEY_CTX_free(context);
            if (key == nullptr) {
                return;
            }
            cert = X509_new();
            if (cert == nullptr) {
                return;
            }
            X509_set_version(cert, 2);
            ASN1_INTEGER_set(X509_get_serialNumber(cert), 1);
            X509_gmtime_adj(X509_get_notBefore(cert), 0);
            X509_gmtime_adj(X509_get_notAfter(cert), 3600);
            X509_set_pubkey(cert, key);
            X509_NAME* name = X509_get_subject_name(cert);
            X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                                       reinterpret_cast<const unsigned char*>("mail.example.com"), -1, -1, 0);
            X509_set_issuer_name(cert, name);
            X509_sign(cert, key, EVP_sha256());
        }

        ~test_certificate() {
            if (cert != nullptr) {
                X509_free(cert);
            }
            if (key != nullptr) {
                EVP_PKEY_free(key);
            }
        }

        test_certificate(const test_certificate&) = delete;
        test_certificate& operator=(const test_certificate&) = delete;
    };

    const test_certificate& shared_certificate() {
        static test_certificate certificate;
        return certificate;
    }

    dns_resolver& shared_resolver() {
        static dns_resolver resolver;
        return resolver;
    }

    byte_vector certificate_der() {
        unsigned char* raw = nullptr;
        const int length = i2d_X509(shared_certificate().cert, &raw);
        byte_vector result;
        if (length > 0 && raw != nullptr) {
            result.assign(raw, raw + length);
        }
        OPENSSL_free(raw);
        return result;
    }

    byte_vector spki_der() {
        unsigned char* raw = nullptr;
        const int length = i2d_PUBKEY(shared_certificate().key, &raw);
        byte_vector result;
        if (length > 0 && raw != nullptr) {
            result.assign(raw, raw + length);
        }
        OPENSSL_free(raw);
        return result;
    }

    byte_vector digest(const byte_vector& data, const bool sha512) {
        const const_byte_view view{data.data(), data.size()};
        return sha512 ? SHA512::hash(view) : SHA256::hash(view);
    }

    byte_vector tlsa_rdata(const uint8_t usage, const uint8_t selector, const uint8_t matching,
                           const byte_vector& data) {
        byte_vector result;
        result.push_back(static_cast<byte_t>(usage));
        result.push_back(static_cast<byte_t>(selector));
        result.push_back(static_cast<byte_t>(matching));
        for (const byte_t byte: data) {
            result.push_back(byte);
        }
        return result;
    }

    string txt_record(const string& id) { return string("v=STSv1; id=") + id; }

    string policy_text(const string& mode, const string& max_age, const vector<string>& mx) {
        string body = "version: STSv1\r\nmode: " + mode + "\r\n";
        for (const string& pattern: mx) {
            body += "mx: " + pattern + "\r\n";
        }
        body += "max_age: " + max_age + "\r\n";
        return body;
    }

    mta_sts_http_provider static_body(const string& body, const shared_ptr<int>& calls) {
        return [body, calls](string_view url) {
            (void) url;
            ++*calls;
            mta_sts_http_response response;
            response.status_code = 200;
            response.body = body;
            return response;
        };
    }

} // namespace

TEST(SmtpTransportPolicyMtaSts, ParseTxtRecord) {
    const optional<mta_sts_txt_record> parsed = mta_sts_resolver::parse_txt("v=STSv1; id=20160831085700Z;");
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->version, "STSv1");
    EXPECT_EQ(parsed->id, "20160831085700Z");

    EXPECT_FALSE(mta_sts_resolver::parse_txt("v=STSv2; id=1").has_value());
    EXPECT_FALSE(mta_sts_resolver::parse_txt("v=STSv1; id=").has_value());
    EXPECT_FALSE(mta_sts_resolver::parse_txt("v=STSv1; id=bad-id").has_value());
    EXPECT_FALSE(mta_sts_resolver::parse_txt("v=STSv1; id=abcdefghijklmnopqrstuvwxyz0123456").has_value());
}

TEST(SmtpTransportPolicyMtaSts, ParsePolicyEnforce) {
    const mta_sts_result parsed = mta_sts_resolver::parse_policy(
            policy_text("enforce", "604800", {"mail.example.com", "*.example.net"}).view());
    ASSERT_TRUE(parsed.is_ok());
    EXPECT_EQ(parsed.policy.mode, mta_sts_mode::enforce);
    ASSERT_EQ(parsed.policy.mx.size(), 2u);
    EXPECT_EQ(parsed.policy.mx[0], "mail.example.com");
    EXPECT_EQ(parsed.policy.mx[1], "*.example.net");
    EXPECT_EQ(parsed.policy.max_age.count(), 604800);
    EXPECT_FALSE(parsed.policy.raw.empty());
    EXPECT_NE(parsed.policy.fetched, system_clock::time_point{});
}

TEST(SmtpTransportPolicyMtaSts, ParsePolicyTestingAndNone) {
    const mta_sts_result testing =
            mta_sts_resolver::parse_policy(policy_text("testing", "1296000", {"mx1.example.com"}).view());
    ASSERT_TRUE(testing.is_ok());
    EXPECT_EQ(testing.policy.mode, mta_sts_mode::testing);

    const mta_sts_result none = mta_sts_resolver::parse_policy(policy_text("none", "0", {}).view());
    ASSERT_TRUE(none.is_ok());
    EXPECT_EQ(none.policy.mode, mta_sts_mode::none);
    EXPECT_TRUE(none.policy.mx.empty());
}

TEST(SmtpTransportPolicyMtaSts, ParsePolicyInvalid) {
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\r\nmode: bogus\r\nmax_age: 1\r\n").status,
              mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\r\nmode: enforce\r\n").status,
              mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\r\nmode: enforce\r\nmx: mx.example.com\r\n").status,
              mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv2\r\nmode: none\r\nmax_age: 0\r\n").status,
              mta_sts_status::invalid_policy);
    EXPECT_EQ(
            mta_sts_resolver::parse_policy("version: STSv1\r\nmode: enforce\r\nmax_age: 31557601\r\nmx: a.example\r\n")
                    .status,
            mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\r\nmode: enforce\r\nmax_age: 1\r\nmx: *bad.example\r\n")
                      .status,
              mta_sts_status::invalid_policy);
}

TEST(SmtpTransportPolicyMtaSts, ParsePolicyDuplicateAndUnknownFields) {
    const mta_sts_result parsed = mta_sts_resolver::parse_policy(
            "version: STSv1\r\nmode: testing\r\nmode: enforce\r\nmax_age: 86400\r\nmax_age: 1\r\n"
            "mx: mx.example.com\r\nx-extension: ignored\r\n");
    ASSERT_TRUE(parsed.is_ok());
    EXPECT_EQ(parsed.policy.mode, mta_sts_mode::testing);
    EXPECT_EQ(parsed.policy.max_age.count(), 86400);
    ASSERT_EQ(parsed.policy.mx.size(), 1u);
}

TEST(SmtpTransportPolicyMtaSts, PermitsExactAndWildcard) {
    mta_sts_policy policy;
    policy.mode = mta_sts_mode::enforce;
    policy.mx.push_back("mail.example.com");
    policy.mx.push_back("*.example.net");

    EXPECT_TRUE(permits(policy, "mail.example.com"));
    EXPECT_TRUE(permits(policy, "MAIL.EXAMPLE.COM."));
    EXPECT_TRUE(permits(policy, "mx1.example.net"));
    EXPECT_TRUE(permits(policy, "MX1.Example.NET."));
    EXPECT_FALSE(permits(policy, "example.net"));
    EXPECT_FALSE(permits(policy, "foo.bar.example.net"));
    EXPECT_FALSE(permits(policy, "other.example.com"));
    EXPECT_FALSE(permits(policy, ""));
}

TEST(SmtpTransportPolicyMtaSts, FetchSuccess) {
    const string body = policy_text("enforce", "86400", {"mail.example.com", "*.example.net"});
    const shared_ptr<int> txt_calls = make_shared<int>(0);
    const shared_ptr<int> http_calls = make_shared<int>(0);
    const shared_ptr<string> requested_url = make_shared<string>();

    mta_sts_resolver resolver(
            shared_resolver(),
            [txt_calls](string_view name) {
                ++*txt_calls;
                EXPECT_EQ(string(name), "_mta-sts.example.com");
                return vector<string>{txt_record("20240101T000000")};
            },
            [body, http_calls, requested_url](string_view url) {
                ++*http_calls;
                *requested_url = string(url);
                mta_sts_http_response response;
                response.status_code = 200;
                response.body = body;
                return response;
            });

    const mta_sts_result result = resolver.fetch("Example.COM.");
    ASSERT_TRUE(result.is_ok());
    EXPECT_FALSE(result.from_cache);
    EXPECT_EQ(result.policy.mode, mta_sts_mode::enforce);
    EXPECT_EQ(result.policy.policy_id, "20240101T000000");
    EXPECT_EQ(result.policy.max_age.count(), 86400);
    EXPECT_EQ(*txt_calls, 1);
    EXPECT_EQ(*http_calls, 1);
    EXPECT_EQ(*requested_url, "https://mta-sts.example.com/.well-known/mta-sts.txt");

    const optional<mta_sts_policy> cached = resolver.cached("example.com");
    ASSERT_TRUE(cached.has_value());
    EXPECT_EQ(cached->policy_id, "20240101T000000");
}

TEST(SmtpTransportPolicyMtaSts, FetchCacheHit) {
    const shared_ptr<int> http_calls = make_shared<int>(0);
    mta_sts_resolver resolver(
            shared_resolver(), [](string_view) { return vector<string>{txt_record("20240101T000000")}; },
            static_body(policy_text("enforce", "86400", {"mail.example.com"}), http_calls));

    ASSERT_TRUE(resolver.fetch("example.com").is_ok());
    const mta_sts_result second = resolver.fetch("example.com");
    ASSERT_TRUE(second.is_ok());
    EXPECT_TRUE(second.from_cache);
    EXPECT_EQ(*http_calls, 1);
}

TEST(SmtpTransportPolicyMtaSts, FetchRefetchOnIdChange) {
    const shared_ptr<string> id = make_shared<string>("20240101T000000");
    const shared_ptr<int> http_calls = make_shared<int>(0);
    const shared_ptr<string> body = make_shared<string>(policy_text("enforce", "86400", {"mail.example.com"}));

    mta_sts_resolver resolver(
            shared_resolver(), [id](string_view) { return vector<string>{txt_record(*id)}; },
            [body, http_calls](string_view) {
                ++*http_calls;
                mta_sts_http_response response;
                response.status_code = 200;
                response.body = *body;
                return response;
            });

    ASSERT_TRUE(resolver.fetch("example.com").is_ok());
    *id = "20240202T000000";
    *body = policy_text("testing", "3600", {"mx.example.com"});
    const mta_sts_result second = resolver.fetch("example.com");
    ASSERT_TRUE(second.is_ok());
    EXPECT_FALSE(second.from_cache);
    EXPECT_EQ(second.policy.policy_id, "20240202T000000");
    EXPECT_EQ(second.policy.mode, mta_sts_mode::testing);
    EXPECT_EQ(*http_calls, 2);
}

TEST(SmtpTransportPolicyMtaSts, FetchCachedAndInvalidate) {
    const shared_ptr<int> http_calls = make_shared<int>(0);
    mta_sts_resolver resolver(
            shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
            static_body(policy_text("enforce", "86400", {"mail.example.com"}), http_calls));

    ASSERT_TRUE(resolver.fetch("example.com").is_ok());
    EXPECT_TRUE(resolver.invalidate("EXAMPLE.COM."));
    EXPECT_FALSE(resolver.cached("example.com").has_value());
    EXPECT_FALSE(resolver.invalidate("example.com"));
    ASSERT_TRUE(resolver.fetch("example.com").is_ok());
    resolver.clear_cache();
    EXPECT_FALSE(resolver.cached("example.com").has_value());
}

TEST(SmtpTransportPolicyMtaSts, FetchNoRecord) {
    mta_sts_resolver resolver(
            shared_resolver(), [](string_view) { return vector<string>{}; }, static_body("", make_shared<int>(0)));
    const mta_sts_result result = resolver.fetch("example.com");
    EXPECT_EQ(result.status, mta_sts_status::no_record);
    EXPECT_FALSE(result.is_ok());
}

TEST(SmtpTransportPolicyMtaSts, FetchDnsError) {
    mta_sts_resolver resolver(
            shared_resolver(),
            [](string_view name) -> vector<string> { throw std::runtime_error("TXT provider lookup failed"); },
            static_body("", make_shared<int>(0)));
    const mta_sts_result result = resolver.fetch("example.com");
    EXPECT_EQ(result.status, mta_sts_status::dns_error);
}

TEST(SmtpTransportPolicyMtaSts, FetchHttpError) {
    mta_sts_resolver resolver(
            shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
            [](string_view) {
                mta_sts_http_response response;
                response.status_code = 503;
                return response;
            });
    const mta_sts_result result = resolver.fetch("example.com");
    EXPECT_EQ(result.status, mta_sts_status::fetch_error);
}

TEST(SmtpTransportPolicyMtaSts, FetchTooLarge) {
    mta_sts_resolver resolver(
            shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
            static_body(policy_text("enforce", "86400", {"mail.example.com"}), make_shared<int>(0)));
    resolver.set_max_policy_size(16);
    const mta_sts_result result = resolver.fetch("example.com");
    EXPECT_EQ(result.status, mta_sts_status::too_large);
}

TEST(SmtpTransportPolicyMtaSts, FetchInvalidPolicy) {
    mta_sts_resolver resolver(
            shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
            static_body("version: STSv1\r\nmode: enforce\r\n", make_shared<int>(0)));
    const mta_sts_result result = resolver.fetch("example.com");
    EXPECT_EQ(result.status, mta_sts_status::invalid_policy);
}

TEST(SmtpTransportPolicyMtaSts, FetchRedirectRejectedByDefault) {
    mta_sts_resolver resolver(
            shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
            [](string_view) {
                mta_sts_http_response response;
                response.status_code = 302;
                response.location = "https://mta-sts.example.com/other";
                return response;
            });
    const mta_sts_result result = resolver.fetch("example.com");
    EXPECT_EQ(result.status, mta_sts_status::too_many_redirects);
}

TEST(SmtpTransportPolicyMtaSts, FetchInsecureRedirect) {
    mta_sts_resolver resolver(
            shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
            [](string_view) {
                mta_sts_http_response response;
                response.status_code = 302;
                response.location = "http://mta-sts.example.com/other";
                return response;
            });
    resolver.set_max_redirects(3);
    const mta_sts_result result = resolver.fetch("example.com");
    EXPECT_EQ(result.status, mta_sts_status::insecure_redirect);
}

TEST(SmtpTransportPolicyMtaSts, FetchHttpsRedirect) {
    const shared_ptr<int> calls = make_shared<int>(0);
    mta_sts_resolver resolver(
            shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
            [calls](string_view url) {
                mta_sts_http_response response;
                if (*calls == 0) {
                    EXPECT_EQ(string(url), "https://mta-sts.example.com/.well-known/mta-sts.txt");
                    response.status_code = 302;
                    response.location = "https://mta-sts.example.com/v2/policy";
                } else {
                    EXPECT_EQ(string(url), "https://mta-sts.example.com/v2/policy");
                    response.status_code = 200;
                    response.body = policy_text("testing", "600", {"mx.example.com"});
                }
                ++*calls;
                return response;
            });
    resolver.set_max_redirects(2);
    const mta_sts_result result = resolver.fetch("example.com");
    ASSERT_TRUE(result.is_ok());
    EXPECT_EQ(*calls, 2);
    EXPECT_EQ(result.policy.mode, mta_sts_mode::testing);
}

TEST(SmtpTransportPolicyMtaSts, FetchRelativeRedirect) {
    const shared_ptr<int> calls = make_shared<int>(0);
    mta_sts_resolver resolver(
            shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
            [calls](string_view url) {
                mta_sts_http_response response;
                if (*calls == 0) {
                    response.status_code = 302;
                    response.location = "/policies/current";
                } else {
                    EXPECT_EQ(string(url), "https://mta-sts.example.com/policies/current");
                    response.status_code = 200;
                    response.body = policy_text("none", "300", {});
                }
                ++*calls;
                return response;
            });
    resolver.set_max_redirects(1);
    const mta_sts_result result = resolver.fetch("example.com");
    ASSERT_TRUE(result.is_ok());
    EXPECT_EQ(result.policy.mode, mta_sts_mode::none);
    EXPECT_EQ(*calls, 2);
}

TEST(SmtpTransportPolicyMtaSts, FetchTimeout) {
    mta_sts_resolver resolver(
            shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
            [](string_view) {
                mta_sts_http_response response;
                response.error = "connection timed out";
                return response;
            });
    const mta_sts_result result = resolver.fetch("example.com");
    EXPECT_EQ(result.status, mta_sts_status::timeout);
}

TEST(SmtpTransportPolicyMtaSts, FetchMaxAgeZeroNotCached) {
    mta_sts_resolver resolver(
            shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
            static_body(policy_text("testing", "0", {"mx.example.com"}), make_shared<int>(0)));
    const mta_sts_result result = resolver.fetch("example.com");
    ASSERT_TRUE(result.is_ok());
    EXPECT_FALSE(resolver.cached("example.com").has_value());
}

TEST(SmtpTransportPolicyMtaSts, FetchFallbackToCache) {
    const shared_ptr<string> id = make_shared<string>("id1");
    const shared_ptr<int> http_status = make_shared<int>(200);
    const shared_ptr<int> http_calls = make_shared<int>(0);

    mta_sts_resolver resolver(
            shared_resolver(), [id](string_view) { return vector<string>{txt_record(*id)}; },
            [http_status, http_calls](string_view) {
                ++*http_calls;
                mta_sts_http_response response;
                response.status_code = *http_status;
                if (*http_status == 200) {
                    response.body = policy_text("enforce", "3600", {"mail.example.com"});
                }
                return response;
            });

    ASSERT_TRUE(resolver.fetch("example.com").is_ok());
    *id = "id2";
    *http_status = 500;
    const mta_sts_result second = resolver.fetch("example.com");
    ASSERT_TRUE(second.is_ok());
    EXPECT_TRUE(second.from_cache);
    EXPECT_EQ(second.policy.policy_id, "id1");
    EXPECT_EQ(*http_calls, 2);
}

TEST(SmtpTransportPolicyDane, ParseTlsaRecord) {
    const byte_vector data{0xAA, 0xBB, 0xCC};
    const optional<dane_tlsa_record> parsed = dane_checker::parse_tlsa(tlsa_rdata(3, 1, 2, data));
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->usage, 3);
    EXPECT_EQ(parsed->selector, 1);
    EXPECT_EQ(parsed->matching, 2);
    ASSERT_EQ(parsed->data.size(), 3u);
    EXPECT_EQ(parsed->data[0], 0xAA);
}

TEST(SmtpTransportPolicyDane, ParseTlsaInvalid) {
    EXPECT_FALSE(dane_checker::parse_tlsa(byte_vector{}).has_value());
    EXPECT_FALSE(dane_checker::parse_tlsa(byte_vector{3, 0}).has_value());
    EXPECT_FALSE(dane_checker::parse_tlsa(tlsa_rdata(4, 0, 0, {})).has_value());
    EXPECT_FALSE(dane_checker::parse_tlsa(tlsa_rdata(3, 2, 0, {})).has_value());
    EXPECT_FALSE(dane_checker::parse_tlsa(tlsa_rdata(3, 0, 3, {})).has_value());
}

TEST(SmtpTransportPolicyDane, QueryName) {
    EXPECT_EQ(dane_checker::query_name("MAIL.Example.COM.", 2525), "_2525._tcp.mail.example.com");
    EXPECT_EQ(dane_checker::query_name("mail.example.com", 25), "_25._tcp.mail.example.com");
}

TEST(SmtpTransportPolicyDane, ExactCertificateMatch) {
    const byte_vector der = certificate_der();
    const byte_vector record = tlsa_rdata(3, 0, 0, der);
    dane_checker checker(shared_resolver(), [record](string_view name) {
        EXPECT_EQ(string(name), "_25._tcp.mail.example.com");
        return vector<byte_vector>{record};
    });
    const dane_policy result = checker.check("mail.example.com", 25, der);
    EXPECT_EQ(result.status, dane_status::valid);
    ASSERT_EQ(result.records.size(), 1u);
}

TEST(SmtpTransportPolicyDane, CertificateMismatch) {
    const byte_vector der = certificate_der();
    byte_vector altered = der;
    altered.back() = static_cast<byte_t>(altered.back() ^ 0xFF);
    const byte_vector record = tlsa_rdata(3, 0, 0, altered);
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    const dane_policy result = checker.check("mail.example.com", 25, der);
    EXPECT_EQ(result.status, dane_status::invalid);
}

TEST(SmtpTransportPolicyDane, Sha256CertificateMatch) {
    const byte_vector der = certificate_der();
    const byte_vector record = tlsa_rdata(3, 0, 1, digest(der, false));
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    EXPECT_EQ(checker.check("mail.example.com", 25, der).status, dane_status::valid);
}

TEST(SmtpTransportPolicyDane, SpkiSha512Match) {
    const byte_vector der = certificate_der();
    const byte_vector record = tlsa_rdata(3, 1, 2, digest(spki_der(), true));
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    EXPECT_EQ(checker.check("mail.example.com", 25, der).status, dane_status::valid);
}

TEST(SmtpTransportPolicyDane, SpkiExactMatch) {
    const byte_vector der = certificate_der();
    const byte_vector record = tlsa_rdata(3, 1, 0, spki_der());
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    EXPECT_EQ(checker.check("mail.example.com", 25, der).status, dane_status::valid);
}

TEST(SmtpTransportPolicyDane, NoRecords) {
    dane_checker checker(shared_resolver(), [](string_view) { return vector<byte_vector>{}; });
    const dane_policy result = checker.check("mail.example.com", 25, certificate_der());
    EXPECT_EQ(result.status, dane_status::none);
}

TEST(SmtpTransportPolicyDane, UnsupportedUsageIsInsecure) {
    const byte_vector der = certificate_der();
    const byte_vector record = tlsa_rdata(2, 0, 0, der);
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    const dane_policy result = checker.check("mail.example.com", 25, der);
    EXPECT_EQ(result.status, dane_status::insecure);
    ASSERT_EQ(result.records.size(), 1u);
}

TEST(SmtpTransportPolicyDane, MalformedRecordIsInvalid) {
    const byte_vector record = tlsa_rdata(9, 0, 0, {});
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    EXPECT_EQ(checker.check("mail.example.com", 25, certificate_der()).status, dane_status::invalid);
}

TEST(SmtpTransportPolicyDane, ProviderFailureIsTemperror) {
    dane_checker checker(shared_resolver(),
                         [](string_view) -> vector<byte_vector> { throw std::runtime_error("dns server failure"); });
    EXPECT_EQ(checker.check("mail.example.com", 25, certificate_der()).status, dane_status::temperror);
}

TEST(SmtpTransportPolicyDane, CheckCertificateOverload) {
    const byte_vector record = tlsa_rdata(3, 0, 1, digest(certificate_der(), false));
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    x509_certificate certificate(X509_dup(shared_certificate().cert));
    ASSERT_TRUE(certificate.is_valid());
    const dane_policy result = checker.check_certificate("mail.example.com", 25, certificate);
    EXPECT_EQ(result.status, dane_status::valid);
}
