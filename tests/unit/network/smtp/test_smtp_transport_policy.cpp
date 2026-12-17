#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha512.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/smtp/smtp_transport_policy.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <helper/network_helpers.hpp>
#include <helper/tls_vectors.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;
using namespace neforce::smtp;
using neforce::test::encode_name;
using neforce::test::question_end;
using neforce::test::question_name;
using neforce::test::question_type;

namespace {
    using mta_sts_http_provider = mta_sts_resolver::http_provider;

    const optional<x509_cert>& server_certificate() {
        static const optional<x509_cert> certificate = []() -> optional<x509_cert> {
            const path certificate_file = test::resource_path("test-server.crt");
            if (!certificate_file.exists()) {
                return none;
            }
            file input;
            if (!input.open(certificate_file, false, file_access::read)) {
                return none;
            }
            const string pem = input.read_binary();
            const optional<pem_block> block = pem_decode(pem.view());
            if (!block.has_value()) {
                return none;
            }
            return x509_cert::parse(const_byte_view(block->der.data(), block->der.size()));
        }();
        return certificate;
    }

    bool certificate_available() { return server_certificate().has_value(); }

    dns_resolver& shared_resolver() {
        static dns_resolver resolver;
        return resolver;
    }

    byte_vector certificate_der() {
        const optional<x509_cert>& certificate = server_certificate();
        return certificate.has_value() ? certificate->der() : byte_vector{};
    }

    byte_vector spki_der() {
        const optional<x509_cert>& certificate = server_certificate();
        return certificate.has_value() ? certificate->subject_public_key_info() : byte_vector{};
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

    class mock_dns_server {
    public:
        using handler = function<byte_vector(const byte_vector&)>;

        explicit mock_dns_server(handler respond) :
        respond_(move(respond)) {}

        ~mock_dns_server() { stop(); }

        bool start() {
            try {
                socket_.open();
                socket_.bind(*ip_address::parse("127.0.0.1", ports{0}));
                socket_.set_nonblocking(true);
                const auto local = socket_.local_endpoint();
                if (!local) {
                    return false;
                }
                port_ = local->port();
                running_.store(true);
                worker_ = thread([this] { run(); });
                return true;
            } catch (...) {
                socket_.close();
                return false;
            }
        }

        void stop() {
            running_.store(false);
            if (worker_.joinable()) {
                worker_.join();
            }
            socket_.close();
        }

        ports port() const { return port_; }

    private:
        void run() {
            byte_vector buffer(65535);
            const auto deadline = steady_clock::now() + seconds(30);
            while (running_.load() && steady_clock::now() < deadline) {
                try {
                    const auto received = socket_.receive_from(
                            memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
                    if (received.first <= 0) {
                        this_thread::sleep_for(milliseconds(1));
                        continue;
                    }
                    const byte_vector query(buffer.begin(), buffer.begin() + received.first);
                    const byte_vector response = respond_(query);
                    if (!response.empty()) {
                        socket_.send_to(memory_view<const char>(reinterpret_cast<const char*>(response.data()),
                                                                response.size()),
                                        received.second);
                    }
                } catch (...) {
                    this_thread::sleep_for(milliseconds(1));
                }
            }
        }

        handler respond_;
        udp_socket socket_;
        ports port_{};
        thread worker_;
        atomic<bool> running_{false};
    };

    byte_vector dns_reply_header(const byte_vector& query, const uint16_t flags, const uint16_t ancount) {
        byte_vector message;
        byte_writer writer(message);
        writer.write_be16(endian::read_be16(query.data()))
                .write_be16(static_cast<uint16_t>(flags | (endian::read_be16(query.data() + 2) & 0x0100)))
                .write_be16(1)
                .write_be16(ancount)
                .write_be16(0)
                .write_be16(0);
        const size_t end = question_end(query);
        writer.write_bytes(query.data() + 12, static_cast<size_t>(end - 12));
        return message;
    }

    void add_dns_record(byte_vector& message, const string_view owner, const uint16_t type, const byte_vector& rdata) {
        byte_writer writer(message);
        writer.write_bytes(encode_name(string(owner)))
                .write_be16(type)
                .write_be16(1)
                .write_be32(60)
                .write_be16(static_cast<uint16_t>(rdata.size()));
        writer.write_bytes(rdata);
    }

    byte_vector txt_rdata(const string& text) {
        byte_vector data;
        data.push_back(static_cast<byte_t>(text.size()));
        for (const char chr: text) {
            data.push_back(static_cast<byte_t>(chr));
        }
        return data;
    }

    dns_resolver::config iterative_dns_config(const ports dns_port) {
        dns_resolver::config cfg;
        cfg.iterative = true;
        cfg.root_servers = {"127.0.0.1"};
        cfg.port = dns_port;
        cfg.timeout = milliseconds(2000);
        cfg.use_hosts = false;
        return cfg;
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
            [](string_view name) -> vector<string> { throw value_exception("TXT provider lookup failed"); },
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
    if (!certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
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
    if (!certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const byte_vector der = certificate_der();
    byte_vector altered = der;
    altered.back() = static_cast<byte_t>(altered.back() ^ 0xFF);
    const byte_vector record = tlsa_rdata(3, 0, 0, altered);
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    const dane_policy result = checker.check("mail.example.com", 25, der);
    EXPECT_EQ(result.status, dane_status::invalid);
}

TEST(SmtpTransportPolicyDane, Sha256CertificateMatch) {
    if (!certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const byte_vector der = certificate_der();
    const byte_vector record = tlsa_rdata(3, 0, 1, digest(der, false));
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    EXPECT_EQ(checker.check("mail.example.com", 25, der).status, dane_status::valid);
}

TEST(SmtpTransportPolicyDane, SpkiSha512Match) {
    if (!certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const byte_vector der = certificate_der();
    const byte_vector record = tlsa_rdata(3, 1, 2, digest(spki_der(), true));
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    EXPECT_EQ(checker.check("mail.example.com", 25, der).status, dane_status::valid);
}

TEST(SmtpTransportPolicyDane, SpkiExactMatch) {
    if (!certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const byte_vector der = certificate_der();
    const byte_vector record = tlsa_rdata(3, 1, 0, spki_der());
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    EXPECT_EQ(checker.check("mail.example.com", 25, der).status, dane_status::valid);
}

TEST(SmtpTransportPolicyDane, NoRecords) {
    if (!certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dane_checker checker(shared_resolver(), [](string_view) { return vector<byte_vector>{}; });
    const dane_policy result = checker.check("mail.example.com", 25, certificate_der());
    EXPECT_EQ(result.status, dane_status::none);
}

TEST(SmtpTransportPolicyDane, UnsupportedUsageIsInsecure) {
    if (!certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const byte_vector der = certificate_der();
    const byte_vector record = tlsa_rdata(2, 0, 0, der);
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    const dane_policy result = checker.check("mail.example.com", 25, der);
    EXPECT_EQ(result.status, dane_status::insecure);
    ASSERT_EQ(result.records.size(), 1u);
}

TEST(SmtpTransportPolicyDane, MalformedRecordIsInvalid) {
    if (!certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const byte_vector record = tlsa_rdata(9, 0, 0, {});
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    EXPECT_EQ(checker.check("mail.example.com", 25, certificate_der()).status, dane_status::invalid);
}

TEST(SmtpTransportPolicyDane, ProviderFailureIsTemperror) {
    if (!certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dane_checker checker(shared_resolver(),
                         [](string_view) -> vector<byte_vector> { throw value_exception("dns server failure"); });
    EXPECT_EQ(checker.check("mail.example.com", 25, certificate_der()).status, dane_status::temperror);
}

TEST(SmtpTransportPolicyDane, CheckCertificateOverload) {
    if (!certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const byte_vector record = tlsa_rdata(3, 0, 1, digest(certificate_der(), false));
    dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
    const byte_vector der = certificate_der();
    const optional<x509_cert> certificate = x509_cert::parse(const_byte_view(der.data(), der.size()));
    ASSERT_TRUE(certificate.has_value());
    const dane_policy result = checker.check_certificate("mail.example.com", 25, *certificate);
    EXPECT_EQ(result.status, dane_status::valid);
}

TEST(SmtpTransportPolicyMtaSts, ParseTxtEdgeCases) {
    EXPECT_FALSE(mta_sts_resolver::parse_txt("").has_value());
    EXPECT_FALSE(mta_sts_resolver::parse_txt("v=STSv1x; id=1").has_value());
    EXPECT_FALSE(mta_sts_resolver::parse_txt("v=STSv1; bogus").has_value());
    EXPECT_FALSE(mta_sts_resolver::parse_txt("v=STSv1; =value").has_value());
    const optional<mta_sts_txt_record> spaced = mta_sts_resolver::parse_txt("v=STSv1 id=42");
    ASSERT_TRUE(spaced.has_value());
    EXPECT_EQ(spaced->id, "42");
    const optional<mta_sts_txt_record> duplicate = mta_sts_resolver::parse_txt("v=STSv1;; id=first; id=second");
    ASSERT_TRUE(duplicate.has_value());
    EXPECT_EQ(duplicate->id, "first");
}

TEST(SmtpTransportPolicyMtaSts, ParsePolicyEdgeCases) {
    EXPECT_EQ(mta_sts_resolver::parse_policy("version STSv1\nmode: none\nmax_age: 0\n").status,
              mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("mode: none\nmax_age: 0\n").status, mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\nmax_age: 0\n").status, mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\nmode: none\n").status, mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\nmode: enforce\nmax_age: 1\n").status,
              mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\nmode: enforce\nmax_age: \nmx: a.example\n").status,
              mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\nmode: enforce\nmax_age: 12a\nmx: a.example\n").status,
              mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\nmode: enforce\nmax_age: 12345678901\nmx: a.example\n")
                      .status,
              mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\nmode: none\nmax_age: 0\nmx: \n").status,
              mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\nmode: none\nmax_age: 0\nmx: .\n").status,
              mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\nmode: none\nmax_age: 0\nmx: a..b\n").status,
              mta_sts_status::invalid_policy);
    EXPECT_EQ(mta_sts_resolver::parse_policy("version: STSv1\nmode: none\nmax_age: 0\nmx: a!.b\n").status,
              mta_sts_status::invalid_policy);
    const mta_sts_result none =
            mta_sts_resolver::parse_policy("version: STSv1\nmode: none\nmax_age: 0\nmx: Mail.Example.COM.\n");
    ASSERT_TRUE(none.is_ok());
    ASSERT_EQ(none.policy.mx.size(), 1u);
    EXPECT_EQ(none.policy.mx[0], "mail.example.com");
}

TEST(SmtpTransportPolicyMtaSts, PermitsEdgeCases) {
    mta_sts_policy policy;
    policy.mode = mta_sts_mode::enforce;
    policy.mx.push_back("");
    policy.mx.push_back(".");
    policy.mx.push_back("*.");
    policy.mx.push_back("mail.example.com");
    EXPECT_FALSE(permits(policy, ""));
    EXPECT_FALSE(permits(policy, "mail.example.org"));
    EXPECT_TRUE(permits(policy, "mail.example.com"));

    mta_sts_policy wildcard;
    wildcard.mode = mta_sts_mode::enforce;
    wildcard.mx.push_back("*.example.com");
    EXPECT_FALSE(permits(wildcard, "nodot"));
    EXPECT_FALSE(permits(wildcard, "sub.other.net"));
    EXPECT_TRUE(permits(wildcard, "sub.example.com"));
}

TEST(SmtpTransportPolicyMtaSts, ResolverSettingsAndEmptyCacheKeys) {
    dns_resolver resolver;
    reactor ctx;
    mta_sts_resolver owned(resolver, &ctx);
    EXPECT_EQ(owned.timeout().count(), 5000);
    owned.set_timeout(milliseconds(1234));
    EXPECT_EQ(owned.timeout().count(), 1234);
    owned.set_max_policy_size(10);
    owned.set_max_redirects(2);
    EXPECT_FALSE(owned.cached("").has_value());
    EXPECT_FALSE(owned.invalidate(""));
    EXPECT_FALSE(owned.cached("example.com").has_value());
    EXPECT_FALSE(owned.invalidate("example.com"));
}

TEST(SmtpTransportPolicyMtaSts, ProviderFailuresAndTxtSelection) {
    const mta_sts_http_provider body =
            static_body(policy_text("testing", "60", {"mx.example.com"}), make_shared<int>(0));
    {
        mta_sts_resolver resolver(
                shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
                [](string_view) -> mta_sts_http_response { throw value_exception("http bug"); });
        const mta_sts_result result = resolver.fetch("http-exception.test");
        EXPECT_EQ(result.status, mta_sts_status::fetch_error);
        EXPECT_NE(result.reason.find("http bug"), string::npos);
    }
    {
        mta_sts_resolver resolver(
                shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
                [](string_view) -> mta_sts_http_response { throw 7; });
        const mta_sts_result result = resolver.fetch("http-unknown.test");
        EXPECT_EQ(result.status, mta_sts_status::fetch_error);
        EXPECT_EQ(result.reason, "HTTP provider failed");
    }
    {
        mta_sts_resolver resolver(shared_resolver(), [](string_view) -> vector<string> { throw 5; }, body);
        const mta_sts_result result = resolver.fetch("txt-unknown.test");
        EXPECT_EQ(result.status, mta_sts_status::dns_error);
        EXPECT_EQ(result.reason, "TXT provider failed");
    }
    {
        mta_sts_resolver resolver(shared_resolver(), [](string_view) { return vector<string>{"not sts"}; }, body);
        const mta_sts_result result = resolver.fetch("txt-other.test");
        EXPECT_EQ(result.status, mta_sts_status::no_record);
        EXPECT_EQ(result.reason, "no MTA-STS TXT record");
    }
    {
        mta_sts_resolver resolver(
                shared_resolver(), [](string_view) { return vector<string>{"v=STSv1; id=one", "v=STSv1; id=two"}; },
                body);
        const mta_sts_result result = resolver.fetch("txt-multi.test");
        EXPECT_EQ(result.status, mta_sts_status::no_record);
        EXPECT_EQ(result.reason, "multiple MTA-STS TXT records");
    }
    {
        mta_sts_resolver resolver(
                shared_resolver(), [](string_view) { return vector<string>{"v=STSv1; id=bad-id"}; }, body);
        const mta_sts_result result = resolver.fetch("txt-malformed.test");
        EXPECT_EQ(result.status, mta_sts_status::invalid_record);
        EXPECT_EQ(result.reason, "malformed MTA-STS TXT record");
    }
    {
        mta_sts_resolver resolver(
                shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
                [](string_view) {
                    mta_sts_http_response response;
                    response.error = "response too large";
                    return response;
                });
        EXPECT_EQ(resolver.fetch("oversize.test").status, mta_sts_status::too_large);
    }
    {
        mta_sts_resolver resolver(
                shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
                [](string_view) {
                    mta_sts_http_response response;
                    response.error = "random network failure";
                    return response;
                });
        EXPECT_EQ(resolver.fetch("unknown-error.test").status, mta_sts_status::fetch_error);
    }
    {
        mta_sts_resolver resolver(
                shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
                [](string_view) {
                    mta_sts_http_response response;
                    response.status_code = 302;
                    return response;
                });
        const mta_sts_result result = resolver.fetch("missing-location.test");
        EXPECT_EQ(result.status, mta_sts_status::fetch_error);
        EXPECT_EQ(result.reason, "redirect without Location header");
    }
    {
        mta_sts_resolver resolver(
                shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; },
                [](string_view) {
                    mta_sts_http_response response;
                    response.status_code = 302;
                    response.location = "https://";
                    return response;
                });
        resolver.set_max_redirects(1);
        const mta_sts_result result = resolver.fetch("bad-location.test");
        EXPECT_EQ(result.status, mta_sts_status::fetch_error);
        EXPECT_EQ(result.reason, "policy redirect has an invalid Location header");
    }
    {
        mta_sts_resolver resolver(
                shared_resolver(), [](string_view) { return vector<string>{txt_record("id1")}; }, body);
        const mta_sts_result result = resolver.fetch("");
        EXPECT_EQ(result.status, mta_sts_status::invalid_record);
        EXPECT_EQ(result.reason, "empty policy domain");
    }
    {
        const shared_ptr<bool> fail_txt = make_shared<bool>(false);
        mta_sts_resolver resolver(
                shared_resolver(),
                [fail_txt](string_view) {
                    if (*fail_txt) {
                        return vector<string>{};
                    }
                    return vector<string>{txt_record("id1")};
                },
                body);
        ASSERT_TRUE(resolver.fetch("discovery.test").is_ok());
        *fail_txt = true;
        const mta_sts_result fallback = resolver.fetch("discovery.test");
        EXPECT_TRUE(fallback.is_ok());
        EXPECT_TRUE(fallback.from_cache);
        EXPECT_EQ(fallback.policy.policy_id, "id1");
    }
}

TEST(SmtpTransportPolicyDane, ProviderAndCertificateEdgeCases) {
    {
        dane_checker checker(shared_resolver());
        const dane_policy empty = checker.check("mail.example.com", 25, byte_vector{});
        EXPECT_EQ(empty.status, dane_status::invalid);
        EXPECT_EQ(empty.reason, "empty certificate DER");
        x509_cert invalid_cert;
        EXPECT_FALSE(invalid_cert.is_valid());
        const dane_policy invalid = checker.check_certificate("mail.example.com", 25, invalid_cert);
        EXPECT_EQ(invalid.status, dane_status::invalid);
        EXPECT_EQ(invalid.reason, "invalid X.509 certificate");
    }
    {
        dane_checker checker(shared_resolver(), [](string_view) -> vector<byte_vector> { throw 3; });
        const dane_policy result = checker.check("mail.example.com", 25, byte_vector{1, 2, 3});
        EXPECT_EQ(result.status, dane_status::temperror);
        EXPECT_EQ(result.reason, "TLSA provider failed");
    }
    {
        const byte_vector record = tlsa_rdata(3, 1, 0, byte_vector{1, 2, 3});
        dane_checker checker(shared_resolver(), [record](string_view) { return vector<byte_vector>{record}; });
        const dane_policy result = checker.check("mail.example.com", 25, byte_vector{1, 2, 3, 4});
        EXPECT_EQ(result.status, dane_status::invalid);
        EXPECT_NE(result.reason.find("does not match"), string::npos);
    }
}

TEST(SmtpTransportPolicyDane, DefaultDnsResolverPaths) {
    {
        mock_dns_server dns([](const byte_vector& query) -> byte_vector {
            if (question_type(query) == dns_record::TLSA) {
                return dns_reply_header(query, 0x8403, 0);
            }
            return dns_reply_header(query, 0x8403, 0);
        });
        ASSERT_TRUE(dns.start());
        dns_resolver resolver;
        resolver.set_config(iterative_dns_config(dns.port()));
        dane_checker checker(resolver);
        const dane_policy result = checker.check("mail.example.com", 25, byte_vector{1, 2, 3});
        EXPECT_EQ(result.status, dane_status::none);
        EXPECT_EQ(result.reason, "no TLSA record");
        dns.stop();
    }
    {
        mock_dns_server dns([](const byte_vector& query) -> byte_vector {
            if (question_type(query) == dns_record::TLSA) {
                return dns_reply_header(query, 0x8402, 0);
            }
            return dns_reply_header(query, 0x8403, 0);
        });
        ASSERT_TRUE(dns.start());
        dns_resolver resolver;
        resolver.set_config(iterative_dns_config(dns.port()));
        dane_checker checker(resolver);
        const dane_policy result = checker.check("mail.example.com", 25, byte_vector{1, 2, 3});
        EXPECT_EQ(result.status, dane_status::temperror);
        EXPECT_NE(result.reason.find("TLSA lookup failed"), string::npos);
        dns.stop();
    }
    {
        mock_dns_server dns([](const byte_vector& query) -> byte_vector {
            if (question_type(query) == dns_record::TLSA) {
                return dns_reply_header(query, 0x8400, 1);
            }
            return dns_reply_header(query, 0x8403, 0);
        });
        ASSERT_TRUE(dns.start());
        dns_resolver resolver;
        resolver.set_config(iterative_dns_config(dns.port()));
        dane_checker checker(resolver);
        const dane_policy result = checker.check("mail.example.com", 25, byte_vector{1, 2, 3});
        EXPECT_EQ(result.status, dane_status::temperror);
        EXPECT_NE(result.reason.find("TLSA lookup failed"), string::npos);
        dns.stop();
    }
    if (!certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const byte_vector der = certificate_der();
    mock_dns_server dns([der](const byte_vector& query) -> byte_vector {
        const string name = question_name(query);
        if (question_type(query) == dns_record::TLSA && name == "_25._tcp.mail.example.com") {
            byte_vector response = dns_reply_header(query, 0x8400, 1);
            add_dns_record(response, name.view(), dns_record::TLSA, tlsa_rdata(3, 0, 0, der));
            return response;
        }
        return dns_reply_header(query, 0x8403, 0);
    });
    ASSERT_TRUE(dns.start());
    dns_resolver resolver;
    resolver.set_config(iterative_dns_config(dns.port()));
    dane_checker checker(resolver);
    const dane_policy result = checker.check("mail.example.com", 25, der);
    EXPECT_EQ(result.status, dane_status::valid);
    ASSERT_EQ(result.records.size(), 1u);
    dns.stop();
}

TEST(SmtpTransportPolicyMtaSts, DefaultDnsResolverPaths) {
    {
        mock_dns_server dns([](const byte_vector& query) -> byte_vector {
            if (question_type(query) == dns_record::TXT) {
                return dns_reply_header(query, 0x8403, 0);
            }
            return dns_reply_header(query, 0x8403, 0);
        });
        ASSERT_TRUE(dns.start());
        dns_resolver resolver;
        resolver.set_config(iterative_dns_config(dns.port()));
        mta_sts_resolver sts(resolver, mta_sts_resolver::txt_provider{},
                             static_body(policy_text("testing", "60", {"mx.example.com"}), make_shared<int>(0)));
        const mta_sts_result result = sts.fetch("nxdomain.test");
        EXPECT_EQ(result.status, mta_sts_status::no_record);
        EXPECT_EQ(result.reason, "MTA-STS TXT record does not exist");
        dns.stop();
    }
    {
        mock_dns_server dns([](const byte_vector& query) -> byte_vector {
            if (question_type(query) == dns_record::TXT) {
                return dns_reply_header(query, 0x8402, 0);
            }
            return dns_reply_header(query, 0x8403, 0);
        });
        ASSERT_TRUE(dns.start());
        dns_resolver resolver;
        resolver.set_config(iterative_dns_config(dns.port()));
        mta_sts_resolver sts(resolver, mta_sts_resolver::txt_provider{},
                             static_body(policy_text("testing", "60", {"mx.example.com"}), make_shared<int>(0)));
        const mta_sts_result result = sts.fetch("servfail.test");
        EXPECT_EQ(result.status, mta_sts_status::dns_error);
        EXPECT_NE(result.reason.find("MTA-STS TXT lookup failed"), string::npos);
        dns.stop();
    }
    {
        mock_dns_server dns([](const byte_vector& query) -> byte_vector {
            if (question_type(query) == dns_record::TXT) {
                return dns_reply_header(query, 0x8400, 1);
            }
            return dns_reply_header(query, 0x8403, 0);
        });
        ASSERT_TRUE(dns.start());
        dns_resolver resolver;
        resolver.set_config(iterative_dns_config(dns.port()));
        mta_sts_resolver sts(resolver, mta_sts_resolver::txt_provider{},
                             static_body(policy_text("testing", "60", {"mx.example.com"}), make_shared<int>(0)));
        const mta_sts_result result = sts.fetch("brokentxt.test");
        EXPECT_EQ(result.status, mta_sts_status::dns_error);
        EXPECT_NE(result.reason.find("MTA-STS TXT lookup failed"), string::npos);
        dns.stop();
    }
    {
        mock_dns_server dns([](const byte_vector& query) -> byte_vector {
            const string name = question_name(query);
            if (question_type(query) == dns_record::TXT && name == "_mta-sts.example.com") {
                byte_vector response = dns_reply_header(query, 0x8400, 1);
                add_dns_record(response, name.view(), dns_record::TXT, txt_rdata("v=STSv1; id=resolved1"));
                return response;
            }
            return dns_reply_header(query, 0x8403, 0);
        });
        ASSERT_TRUE(dns.start());
        dns_resolver resolver;
        resolver.set_config(iterative_dns_config(dns.port()));
        mta_sts_resolver sts(resolver, mta_sts_resolver::txt_provider{},
                             static_body(policy_text("testing", "60", {"mx.example.com"}), make_shared<int>(0)));
        const mta_sts_result result = sts.fetch("example.com");
        ASSERT_TRUE(result.is_ok());
        EXPECT_EQ(result.policy.policy_id, "resolved1");
        EXPECT_EQ(result.policy.mode, mta_sts_mode::testing);
        EXPECT_TRUE(sts.cached("example.com").has_value());
        dns.stop();
    }
}
