#include <gtest/gtest.h>
#include <NeForce/core/container/map.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/network/smtp/smtp_security.hpp>
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
using namespace neforce;
using namespace neforce::dns;
using namespace neforce::smtp;

namespace {

    using dmarc_record_provider = dmarc_evaluator::record_provider;

    string lower_case(const string& value) {
        string result = value;
        result.lowercase();
        return result;
    }

    string trim_copy(const string& value) {
        string result = value;
        result.trim();
        return result;
    }

    string canon_test_header(const string& raw, const bool relaxed) {
        if (!relaxed) {
            return raw + "\r\n";
        }
        const size_t colon = raw.find(':');
        string name = lower_case(trim_copy(colon == string::npos ? raw : raw.substr(0, colon)));
        string unfolded;
        const string value = colon == string::npos ? string{} : raw.substr(colon + 1);
        for (size_t i = 0; i < value.size(); ++i) {
            if (value[i] == '\r' && i + 2 < value.size() && value[i + 1] == '\n' &&
                (value[i + 2] == ' ' || value[i + 2] == '\t')) {
                ++i;
                unfolded += value[++i];
                continue;
            }
            unfolded += value[i];
        }
        string collapsed;
        bool pending_space = false;
        for (const char chr: unfolded) {
            if (chr == ' ' || chr == '\t') {
                pending_space = true;
                continue;
            }
            if (pending_space && !collapsed.empty()) {
                collapsed += ' ';
            }
            pending_space = false;
            collapsed += chr;
        }
        return name + ":" + collapsed + "\r\n";
    }

    string canon_test_body(const string& body, const bool relaxed) {
        vector<string> lines;
        size_t position = 0;
        while (position <= body.size()) {
            const size_t eol = body.find("\r\n", position);
            const size_t end = eol == string::npos ? body.size() : eol;
            lines.push_back(body.substr(position, end - position));
            if (eol == string::npos) {
                break;
            }
            position = eol + 2;
        }
        if (relaxed) {
            for (string& line: lines) {
                string reduced;
                bool pending_space = false;
                for (const char chr: line) {
                    if (chr == ' ' || chr == '\t') {
                        pending_space = true;
                        continue;
                    }
                    if (pending_space) {
                        reduced += ' ';
                    }
                    pending_space = false;
                    reduced += chr;
                }
                line = reduced;
            }
        }
        while (!lines.empty() && lines.back().empty()) {
            lines.pop_back();
        }
        if (lines.empty()) {
            return relaxed ? string{} : string("\r\n");
        }
        string result;
        for (const string& line: lines) {
            result += line;
            result += "\r\n";
        }
        return result;
    }

    byte_vector digest_bytes(const string& data, const bool sha1) {
        const const_byte_view view{reinterpret_cast<const byte_t*>(data.data()), data.size()};
        return sha1 ? SHA1::hash(view) : SHA256::hash(view);
    }

    string encode_base64(const byte_vector& data) { return base64::encode(const_byte_view{data.data(), data.size()}); }

    struct rsa_key {
        EVP_PKEY* key{nullptr};

        ~rsa_key() {
            if (key != nullptr) {
                EVP_PKEY_free(key);
            }
        }
    };

    bool generate_rsa_key(rsa_key& holder) {
        EVP_PKEY_CTX* context = EVP_PKEY_CTX_new_from_name(nullptr, "RSA", nullptr);
        if (context == nullptr) {
            return false;
        }
        bool success = EVP_PKEY_keygen_init(context) == 1 && EVP_PKEY_CTX_set_rsa_keygen_bits(context, 2048) == 1 &&
                       EVP_PKEY_keygen(context, &holder.key) == 1;
        EVP_PKEY_CTX_free(context);
        return success;
    }

    string public_key_record(EVP_PKEY* key) {
        const int length = i2d_PUBKEY(key, nullptr);
        if (length <= 0) {
            return {};
        }
        byte_vector der;
        der.resize(static_cast<size_t>(length));
        unsigned char* cursor = der.data();
        if (i2d_PUBKEY(key, &cursor) != length) {
            return {};
        }
        return "v=DKIM1; k=rsa; p=" + encode_base64(der);
    }

    byte_vector sign_data(EVP_PKEY* key, const string& data, const bool sha1) {
        EVP_MD_CTX* context = EVP_MD_CTX_new();
        if (context == nullptr) {
            return {};
        }
        if (EVP_DigestSignInit(context, nullptr, sha1 ? EVP_sha1() : EVP_sha256(), nullptr, key) != 1) {
            EVP_MD_CTX_free(context);
            return {};
        }
        size_t length = 0;
        if (EVP_DigestSign(context, nullptr, &length, reinterpret_cast<const unsigned char*>(data.data()),
                           data.size()) != 1) {
            EVP_MD_CTX_free(context);
            return {};
        }
        byte_vector signature;
        signature.resize(length);
        if (EVP_DigestSign(context, signature.data(), &length, reinterpret_cast<const unsigned char*>(data.data()),
                           data.size()) != 1) {
            EVP_MD_CTX_free(context);
            return {};
        }
        EVP_MD_CTX_free(context);
        signature.resize(length);
        return signature;
    }

    struct signed_message {
        string message;
        string signature_header;
    };

    vector<string> signed_header_names() {
        vector<string> names;
        names.push_back("From");
        names.push_back("To");
        names.push_back("Subject");
        names.push_back("Date");
        names.push_back("Message-ID");
        return names;
    }

    vector<string> signed_header_lines() {
        vector<string> lines;
        lines.push_back("From: Alice <alice@example.com>");
        lines.push_back("To: Bob <bob@example.com>");
        lines.push_back("Subject: Quarterly report");
        lines.push_back("Date: Tue, 01 Dec 2026 00:00:00 +0000");
        lines.push_back("Message-ID: <report-1@example.com>");
        return lines;
    }

    signed_message make_signed_message(EVP_PKEY* key, const string& domain, const string& selector, const string& body,
                                       const bool relaxed, const bool sha1, const bool include_length) {
        const vector<string> names = signed_header_names();
        const vector<string> lines = signed_header_lines();
        const string canonicalization = relaxed ? "relaxed/relaxed" : "simple/simple";
        const string algorithm = sha1 ? "rsa-sha1" : "rsa-sha256";

        const string canonical_body = canon_test_body(body, relaxed);
        const string body_hash = encode_base64(digest_bytes(canonical_body, sha1));

        string signature_value = "v=1; a=" + algorithm + "; c=" + canonicalization + "; d=" + domain +
                                 "; s=" + selector +
                                 "; t=1700000000; h=from:to:subject:date:message-id; bh=" + body_hash;
        if (include_length) {
            signature_value += "; l=" + to_string(canonical_body.size());
        }
        signature_value += "; b=";

        string header_data;
        for (size_t i = 0; i < names.size(); ++i) {
            header_data += canon_test_header(lines[i], relaxed);
        }
        string canonical_signature = canon_test_header("DKIM-Signature: " + signature_value, relaxed);
        canonical_signature = canonical_signature.substr(0, canonical_signature.size() - 2);
        header_data += canonical_signature;

        const byte_vector signature = sign_data(key, header_data, sha1);
        signed_message result;
        result.signature_header = "DKIM-Signature: " + signature_value + encode_base64(signature);
        result.message = result.signature_header + "\r\n";
        for (const string& line: lines) {
            result.message += line;
            result.message += "\r\n";
        }
        result.message += "\r\n";
        result.message += body;
        return result;
    }

    struct record_store {
        map<string, string> values;

        void put(const string& type, const string& name, const string& value) { values[type + ":" + name] = value; }

        void txt(const string& name, const string& value) { put("16", name, value); }

        void a(const string& name, const string& value) { put("1", name, value); }

        void aaaa(const string& name, const string& value) { put("28", name, value); }

        void mx(const string& name, const string& value) { put("15", name, value); }

        void ptr(const string& name, const string& value) { put("12", name, value); }
    };

    string type_prefix(const dns_record::raw type) {
        switch (type) {
            case dns_record::TXT:
                return "16";
            case dns_record::A:
                return "1";
            case dns_record::AAAA:
                return "28";
            case dns_record::MX:
                return "15";
            case dns_record::PTR:
                return "12";
            default:
                return "0";
        }
    }

    spf_record_provider spf_provider(record_store store) {
        return [store](const string_view name, const dns_record::raw type) -> optional<string> {
            const string key = type_prefix(type) + ":" + string(name);
            const auto iterator = store.values.find(key);
            if (iterator == store.values.end()) {
                return optional<string>();
            }
            return optional<string>(iterator->second);
        };
    }

    dkim_key_provider dkim_provider(record_store store) {
        return [store](const string_view name) -> optional<string> {
            const auto iterator = store.values.find("16:" + string(name));
            if (iterator == store.values.end()) {
                return optional<string>();
            }
            return optional<string>(iterator->second);
        };
    }

    dmarc_record_provider dmarc_provider(record_store store) {
        return [store](const string_view name) -> optional<string> {
            const auto iterator = store.values.find("16:" + string(name));
            if (iterator == store.values.end()) {
                return optional<string>();
            }
            return optional<string>(iterator->second);
        };
    }

    string spam_header(const string& subject) {
        return "From: sender@example.com\r\n"
               "To: receiver@example.com\r\n"
               "Subject: " +
               subject +
               "\r\n"
               "Date: Tue, 01 Dec 2026 00:00:00 +0000\r\n"
               "Message-ID: <mail-1@example.com>\r\n"
               "\r\n"
               "Hello, this is a normal message.\r\n";
    }

} // namespace

TEST(SmtpSecuritySpf, PassFailSoftfail) {
    dns_resolver resolver;
    record_store store;
    store.txt("example.com", "v=spf1 ip4:192.0.2.1 -all");
    store.txt("soft.example.com", "v=spf1 ip4:192.0.2.1 ~all");

    spf_checker checker(resolver, spf_provider(store));
    const spf_result pass = checker.check("192.0.2.1", "mail.example.com", "user@example.com");
    EXPECT_EQ(pass.status, spf_status::pass);
    EXPECT_EQ(pass.domain, "example.com");

    const spf_result fail = checker.check("192.0.2.99", "mail.example.com", "user@example.com");
    EXPECT_EQ(fail.status, spf_status::fail);

    const spf_result softfail = checker.check("192.0.2.99", "mail.soft.example.com", "user@soft.example.com");
    EXPECT_EQ(softfail.status, spf_status::softfail);

    const spf_result none = checker.check("192.0.2.1", "mail.unknown.example", "user@unknown.example");
    EXPECT_EQ(none.status, spf_status::none);
}

TEST(SmtpSecuritySpf, IncludeAndRedirect) {
    dns_resolver resolver;
    record_store store;
    store.txt("example.com", "v=spf1 include:_spf.example.com -all");
    store.txt("_spf.example.com", "v=spf1 ip4:198.51.100.0/24 -all");
    store.txt("redirect.example.com", "v=spf1 redirect=_spf.example.com");

    spf_checker checker(resolver, spf_provider(store));
    EXPECT_EQ(checker.check("198.51.100.7", "mail.example.com", "user@example.com").status, spf_status::pass);
    EXPECT_EQ(checker.check("203.0.113.7", "mail.example.com", "user@example.com").status, spf_status::fail);
    EXPECT_EQ(checker.check("198.51.100.8", "mail.redirect.example.com", "user@redirect.example.com").status,
              spf_status::pass);
}

TEST(SmtpSecuritySpf, AAndMxMechanisms) {
    dns_resolver resolver;
    record_store store;
    store.txt("a.example.com", "v=spf1 a:mail.a.example.com -all");
    store.a("mail.a.example.com", "203.0.113.9");
    store.txt("mx.example.com", "v=spf1 mx -all");
    store.mx("mx.example.com", "10 mail.mx.example.com");
    store.a("mail.mx.example.com", "203.0.113.10");

    spf_checker checker(resolver, spf_provider(store));
    EXPECT_EQ(checker.check("203.0.113.9", "helo.example.com", "user@a.example.com").status, spf_status::pass);
    EXPECT_EQ(checker.check("203.0.113.10", "helo.example.com", "user@mx.example.com").status, spf_status::pass);
    EXPECT_EQ(checker.check("203.0.113.11", "helo.example.com", "user@mx.example.com").status, spf_status::fail);
}

TEST(SmtpSecuritySpf, NullMailFromUsesHelo) {
    dns_resolver resolver;
    record_store store;
    store.txt("helo.example.com", "v=spf1 ip4:192.0.2.1 -all");

    spf_checker checker(resolver, spf_provider(store));
    const spf_result result = checker.check("192.0.2.1", "helo.example.com", "<>");
    EXPECT_EQ(result.status, spf_status::pass);
    EXPECT_EQ(result.domain, "helo.example.com");
}

TEST(SmtpSecuritySpf, MultipleRecordsAndLookupLimit) {
    dns_resolver resolver;
    record_store store;
    store.txt("multi.example.com", "v=spf1 -all\nv=spf1 +all");

    spf_checker checker(resolver, spf_provider(store));
    EXPECT_EQ(checker.check("192.0.2.1", "helo.example.com", "user@multi.example.com").status, spf_status::permerror);

    record_store chain;
    for (int i = 0; i <= 11; ++i) {
        chain.txt("d" + to_string(i) + ".example.com", "v=spf1 include:d" + to_string(i + 1) + ".example.com -all");
    }
    spf_checker chain_checker(resolver, spf_provider(chain));
    EXPECT_EQ(chain_checker.check("192.0.2.1", "helo.example.com", "user@d0.example.com").status,
              spf_status::permerror);
}

TEST(SmtpSecurityDkim, PassRelaxedAndSimple) {
    rsa_key key;
    ASSERT_TRUE(generate_rsa_key(key));
    dns_resolver resolver;
    record_store store;
    store.txt("sel._domainkey.example.com", public_key_record(key.key));

    const signed_message relaxed =
            make_signed_message(key.key, "example.com", "sel", "Hello world\r\n", true, false, false);
    const dkim_result relaxed_result = dkim_verifier(resolver, dkim_provider(store)).verify(relaxed.message.view());
    EXPECT_EQ(relaxed_result.status, dkim_status::pass);
    EXPECT_EQ(relaxed_result.domain, "example.com");
    EXPECT_EQ(relaxed_result.selector, "sel");

    const signed_message simple =
            make_signed_message(key.key, "example.com", "sel", "Hello world\r\n", false, false, false);
    const dkim_result simple_result = dkim_verifier(resolver, dkim_provider(store)).verify(simple.message.view());
    EXPECT_EQ(simple_result.status, dkim_status::pass);
}

TEST(SmtpSecurityDkim, TamperedBodyFails) {
    rsa_key key;
    ASSERT_TRUE(generate_rsa_key(key));
    dns_resolver resolver;
    record_store store;
    store.txt("sel._domainkey.example.com", public_key_record(key.key));

    signed_message signed_mail =
            make_signed_message(key.key, "example.com", "sel", "Hello world\r\n", true, false, false);
    signed_mail.message += "Tampered line\r\n";

    const dkim_result result = dkim_verifier(resolver, dkim_provider(store)).verify(signed_mail.message.view());
    EXPECT_EQ(result.status, dkim_status::fail);
}

TEST(SmtpSecurityDkim, TamperedHeaderFails) {
    rsa_key key;
    ASSERT_TRUE(generate_rsa_key(key));
    dns_resolver resolver;
    record_store store;
    store.txt("sel._domainkey.example.com", public_key_record(key.key));

    signed_message signed_mail =
            make_signed_message(key.key, "example.com", "sel", "Hello world\r\n", true, false, false);
    const size_t position = signed_mail.message.find("Subject: Quarterly report");
    ASSERT_NE(position, string::npos);
    signed_mail.message = signed_mail.message.substr(0, position) + "Subject: Different subject" +
                          signed_mail.message.tail(position + 25);

    const dkim_result result = dkim_verifier(resolver, dkim_provider(store)).verify(signed_mail.message.view());
    EXPECT_EQ(result.status, dkim_status::fail);
}

TEST(SmtpSecurityDkim, NoSignatureIsNone) {
    dns_resolver resolver;
    const dkim_result result = dkim_verifier(resolver).verify(
            "From: alice@example.com\r\nTo: bob@example.com\r\nSubject: Unsigned\r\n\r\nBody\r\n");
    EXPECT_EQ(result.status, dkim_status::none);
}

TEST(SmtpSecurityDkim, MultipleSignaturesAnyPass) {
    rsa_key key;
    ASSERT_TRUE(generate_rsa_key(key));
    dns_resolver resolver;
    record_store store;
    store.txt("sel._domainkey.example.com", public_key_record(key.key));

    const signed_message valid =
            make_signed_message(key.key, "example.com", "sel", "Hello world\r\n", true, false, false);
    string broken_header = valid.signature_header;
    const size_t b_position = broken_header.find("b=");
    ASSERT_NE(b_position, string::npos);
    ASSERT_GT(broken_header.size(), b_position + 2);
    broken_header[b_position + 2] = broken_header[b_position + 2] == 'A' ? 'B' : 'A';

    const string message = broken_header + "\r\n" + valid.message;
    const dkim_result result = dkim_verifier(resolver, dkim_provider(store)).verify(message.view());
    EXPECT_EQ(result.status, dkim_status::pass);
}

TEST(SmtpSecurityDkim, BodyLengthIsHonored) {
    rsa_key key;
    ASSERT_TRUE(generate_rsa_key(key));
    dns_resolver resolver;
    record_store store;
    store.txt("sel._domainkey.example.com", public_key_record(key.key));

    signed_message signed_mail =
            make_signed_message(key.key, "example.com", "sel", "Signed body\r\n", true, false, true);
    signed_mail.message += "Appended trailer\r\n";
    EXPECT_EQ(dkim_verifier(resolver, dkim_provider(store)).verify(signed_mail.message.view()).status,
              dkim_status::pass);
}

TEST(SmtpSecurityDmarc, AlignedPolicyReject) {
    dns_resolver resolver;
    record_store store;
    store.txt("_dmarc.example.com", "v=DMARC1; p=reject; adkim=s; aspf=s");

    spf_result spf;
    spf.status = spf_status::pass;
    spf.domain = "example.com";
    dkim_result dkim;
    dkim.status = dkim_status::pass;
    dkim.domain = "example.com";

    const dmarc_result result = dmarc_evaluator(resolver, dmarc_provider(store)).evaluate("example.com", spf, dkim);
    EXPECT_EQ(result.policy, dmarc_policy::reject);
    EXPECT_TRUE(result.aligned);
    EXPECT_TRUE(result.spf_aligned);
    EXPECT_TRUE(result.dkim_aligned);
}

TEST(SmtpSecurityDmarc, StrictAlignmentFails) {
    dns_resolver resolver;
    record_store store;
    store.txt("_dmarc.example.com", "v=DMARC1; p=reject; adkim=s; aspf=s");

    spf_result spf;
    spf.status = spf_status::pass;
    spf.domain = "mail.example.com";
    dkim_result dkim;
    dkim.status = dkim_status::fail;

    const dmarc_result result = dmarc_evaluator(resolver, dmarc_provider(store)).evaluate("example.com", spf, dkim);
    EXPECT_FALSE(result.aligned);
    EXPECT_FALSE(result.spf_aligned);
    EXPECT_EQ(result.policy, dmarc_policy::reject);
}

TEST(SmtpSecurityDmarc, SubdomainPolicyAndRelaxedAlignment) {
    dns_resolver resolver;
    record_store store;
    store.txt("_dmarc.example.com", "v=DMARC1; p=none; sp=quarantine");

    spf_result spf;
    spf.status = spf_status::pass;
    spf.domain = "example.com";
    dkim_result dkim;
    dkim.status = dkim_status::fail;

    const dmarc_result result =
            dmarc_evaluator(resolver, dmarc_provider(store)).evaluate("mail.example.com", spf, dkim);
    EXPECT_TRUE(result.aligned);
    EXPECT_EQ(result.policy, dmarc_policy::quarantine);
    EXPECT_EQ(result.domain, "example.com");
}

TEST(SmtpSecurityDmarc, MissingRecordIsNone) {
    dns_resolver resolver;
    record_store store;

    spf_result spf;
    spf.status = spf_status::pass;
    spf.domain = "example.com";
    dkim_result dkim;
    dkim.status = dkim_status::pass;
    dkim.domain = "example.com";

    const dmarc_result result = dmarc_evaluator(resolver, dmarc_provider(store)).evaluate("example.com", spf, dkim);
    EXPECT_EQ(result.policy, dmarc_policy::none);
    EXPECT_TRUE(result.aligned);
}

TEST(SmtpSecuritySpam, NormalMessageScoresZero) {
    smtp_transaction transaction;
    transaction.from = "sender@example.com";
    transaction.recipients.push_back("receiver@example.com");
    transaction.data = spam_header("Weekly status");

    spam_filter filter;
    EXPECT_EQ(filter.score(transaction), 0);
    EXPECT_FALSE(filter.is_spam(transaction));
}

TEST(SmtpSecuritySpam, SuspiciousMessageScores) {
    smtp_transaction transaction;
    transaction.from = "sender@example.com";
    transaction.recipients.push_back("a@example.com");
    transaction.recipients.push_back("b@example.com");
    transaction.recipients.push_back("c@example.com");
    transaction.data = "From: sender@example.com\r\nSubject: BUY NOW\r\n\r\nBody";

    spam_filter::config config;
    config.max_recipients = 2;
    spam_filter filter(config);
    EXPECT_GE(filter.score(transaction), 5);
    EXPECT_TRUE(filter.is_spam(transaction));
}

TEST(SmtpSecuritySpam, BlocklistOverridesThreshold) {
    smtp_transaction transaction;
    transaction.from = "spammer@blocked.example";
    transaction.recipients.push_back("receiver@example.com");
    transaction.data = spam_header("Hello");

    spam_filter::config config;
    config.blocked_domains.push_back("blocked.example");
    config.spam_threshold = 100;
    spam_filter filter(config);
    EXPECT_GE(filter.score(transaction), 10);
    EXPECT_TRUE(filter.is_spam(transaction));
}

TEST(SmtpSecuritySpam, DangerousAttachmentAndKeyword) {
    smtp_transaction transaction;
    transaction.from = "sender@example.com";
    transaction.recipients.push_back("receiver@example.com");
    transaction.data = "From: sender@example.com\r\n"
                       "Subject: cheap viagra offer\r\n"
                       "Content-Disposition: attachment; filename=\"invoice.exe\"\r\n"
                       "\r\n"
                       "Body";

    spam_filter::config config;
    config.keywords.push_back("viagra");
    config.spam_threshold = 4;
    spam_filter filter(config);
    EXPECT_GE(filter.score(transaction), 4);
    EXPECT_TRUE(filter.is_spam(transaction));
    EXPECT_EQ(filter.configuration().keywords.size(), 1u);
}

TEST(SmtpSecuritySpam, CustomBlockedAddress) {
    smtp_transaction transaction;
    transaction.from = "bad@example.com";
    transaction.recipients.push_back("receiver@example.com");
    transaction.data = spam_header("Hello");

    spam_filter::config config;
    config.blocked_addresses.push_back("bad@example.com");
    spam_filter filter;
    filter.set_config(config);
    EXPECT_TRUE(filter.is_spam(transaction));
}

namespace {

    bool generate_ed25519_key(rsa_key& holder) {
        EVP_PKEY_CTX* context = EVP_PKEY_CTX_new_from_name(nullptr, "ED25519", nullptr);
        if (context == nullptr) {
            return false;
        }
        const bool success = EVP_PKEY_keygen_init(context) == 1 && EVP_PKEY_keygen(context, &holder.key) == 1;
        EVP_PKEY_CTX_free(context);
        return success;
    }

    string export_private_key_pem(EVP_PKEY* key) {
        BIO* bio = BIO_new(BIO_s_mem());
        if (bio == nullptr) {
            return {};
        }
        if (PEM_write_bio_PrivateKey(bio, key, nullptr, nullptr, 0, nullptr, nullptr) != 1) {
            BIO_free(bio);
            return {};
        }
        BUF_MEM* buffer = nullptr;
        BIO_get_mem_ptr(bio, &buffer);
        string pem;
        if (buffer != nullptr) {
            pem = string(buffer->data, buffer->length);
        }
        BIO_free(bio);
        return pem;
    }

    string ed25519_public_record(EVP_PKEY* key, const bool der) {
        if (der) {
            const int length = i2d_PUBKEY(key, nullptr);
            if (length <= 0) {
                return {};
            }
            byte_vector encoded;
            encoded.resize(static_cast<size_t>(length));
            unsigned char* cursor = encoded.data();
            if (i2d_PUBKEY(key, &cursor) != length) {
                return {};
            }
            return "v=DKIM1; k=ed25519; p=" + encode_base64(encoded);
        }
        byte_vector raw;
        raw.resize(32);
        size_t length = raw.size();
        if (EVP_PKEY_get_raw_public_key(key, raw.data(), &length) != 1) {
            return {};
        }
        raw.resize(length);
        return "v=DKIM1; k=ed25519; p=" + encode_base64(raw);
    }

    string plain_message(const string& body) {
        return "From: Alice <alice@example.com>\r\n"
               "To: Bob <bob@example.com>\r\n"
               "Subject: Quarterly report\r\n"
               "Date: Tue, 01 Dec 2026 00:00:00 +0000\r\n"
               "Message-ID: <report-1@example.com>\r\n"
               "\r\n" +
               body;
    }

    dkim_signing_options make_signing_options(const string& domain, const string& selector, const bool relaxed) {
        dkim_signing_options options;
        options.domain = domain;
        options.selector = selector;
        options.header_canonicalization = relaxed ? dkim_canonicalization::relaxed : dkim_canonicalization::simple;
        options.body_canonicalization = relaxed ? dkim_canonicalization::relaxed : dkim_canonicalization::simple;
        options.timestamp = static_cast<uint64_t>(1700000000);
        return options;
    }

    string sign_message(dkim_signer& signer, const string& message, const dkim_signing_options& options) {
        return signer.sign(message.view(), options);
    }

} // namespace

TEST(SmtpSecuritySpf, MacroMechanismExpansion) {
    dns_resolver resolver;
    record_store store;
    store.txt("macro.example.com", "v=spf1 exists:%{l}.%{d} -all");
    store.a("user.macro.example.com", "192.0.2.1");
    store.txt("ip.example.com", "v=spf1 exists:%{ir}.%{v}._spf.%{d} -all");
    store.a("1.2.0.192.in-addr._spf.ip.example.com", "192.0.2.1");
    store.txt("helo.example.com", "v=spf1 exists:%{h}.%{d} -all");
    store.a("mail.helo.example.com.helo.example.com", "192.0.2.1");

    spf_checker checker(resolver, spf_provider(store));
    EXPECT_EQ(checker.check("192.0.2.1", "helo.example.com", "user@macro.example.com").status, spf_status::pass);
    EXPECT_EQ(checker.check("192.0.2.1", "helo.example.com", "user@ip.example.com").status, spf_status::pass);
    EXPECT_EQ(checker.check("192.0.2.2", "helo.example.com", "user@ip.example.com").status, spf_status::fail);
    EXPECT_EQ(checker.check("192.0.2.1", "mail.helo.example.com", "user@helo.example.com").status, spf_status::pass);
}

TEST(SmtpSecuritySpf, MacroTransformersAndEscapes) {
    dns_resolver resolver;
    record_store store;
    store.txt("exp.example.com", "v=spf1 -all exp=explain.%{d}");
    store.txt("explain.exp.example.com", "%{s} from %{o} client %{i} domain %{d2} sep%_dash%-percent%%");

    spf_checker checker(resolver, spf_provider(store));
    const spf_result result = checker.check("192.0.2.99", "helo.example.com", "user@exp.example.com");
    EXPECT_EQ(result.status, spf_status::fail);
    EXPECT_EQ(result.explanation,
              "user@exp.example.com from exp.example.com client 192.0.2.99 domain example.com sep dash%20percent%");
}

TEST(SmtpSecuritySpf, MacroExpansionFailureIsPermerror) {
    dns_resolver resolver;
    record_store store;
    store.txt("bad.example.com", "v=spf1 exists:%{z}.%{d} -all");
    store.txt("bad2.example.com", "v=spf1 exists:%(i).%{d} -all");

    spf_checker checker(resolver, spf_provider(store));
    EXPECT_EQ(checker.check("192.0.2.1", "helo.example.com", "user@bad.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo.example.com", "user@bad2.example.com").status, spf_status::permerror);
}

TEST(SmtpSecuritySpf, PtrMechanism) {
    dns_resolver resolver;
    record_store store;
    store.txt("ptr.example.com", "v=spf1 ptr -all");
    store.ptr("55.2.0.192.in-addr.arpa", "mail.ptr.example.com");
    store.ptr("56.2.0.192.in-addr.arpa", "mail.ptr.example.com");
    store.a("mail.ptr.example.com", "192.0.2.55");

    spf_checker checker(resolver, spf_provider(store));
    EXPECT_EQ(checker.check("192.0.2.55", "helo.example.com", "user@ptr.example.com").status, spf_status::pass);
    EXPECT_EQ(checker.check("192.0.2.56", "helo.example.com", "user@ptr.example.com").status, spf_status::fail);
}

TEST(SmtpSecuritySpf, PtrCanBeDisabled) {
    dns_resolver resolver;
    record_store store;
    store.txt("ptr.example.com", "v=spf1 ptr -all");
    store.ptr("55.2.0.192.in-addr.arpa", "mail.ptr.example.com");
    store.a("mail.ptr.example.com", "192.0.2.55");

    spf_options options;
    options.enable_ptr = false;
    spf_checker checker(resolver, spf_provider(store), options);
    EXPECT_EQ(checker.check("192.0.2.55", "helo.example.com", "user@ptr.example.com").status, spf_status::fail);
}

TEST(SmtpSecuritySpf, VoidLookupLimit) {
    dns_resolver resolver;
    record_store store;
    store.txt("void.example.com", "v=spf1 a:v1.example.com a:v2.example.com a:v3.example.com -all");
    store.txt("void2.example.com", "v=spf1 a:v1.example.com a:v2.example.com -all");

    spf_checker checker(resolver, spf_provider(store));
    EXPECT_EQ(checker.check("192.0.2.1", "helo.example.com", "user@void.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo.example.com", "user@void2.example.com").status, spf_status::fail);
}

TEST(SmtpSecurityDkim, SignerRsaRoundTrip) {
    rsa_key key;
    ASSERT_TRUE(generate_rsa_key(key));
    dns_resolver resolver;
    record_store store;
    store.txt("rsa._domainkey.example.com", public_key_record(key.key));

    const string pem = export_private_key_pem(key.key);
    ASSERT_FALSE(pem.empty());
    dkim_signer signer(pem.view());
    EXPECT_EQ(signer.algorithm(), "rsa-sha256");
    dkim_verifier verifier(resolver, dkim_provider(store));

    const string relaxed_message =
            sign_message(signer, plain_message("Hello world\r\n"), make_signing_options("example.com", "rsa", true));
    EXPECT_EQ(verifier.verify(relaxed_message.view()).status, dkim_status::pass);

    const string simple_message =
            sign_message(signer, plain_message("Hello world\r\n"), make_signing_options("example.com", "rsa", false));
    EXPECT_EQ(verifier.verify(simple_message.view()).status, dkim_status::pass);

    const string free_signed = sign_dkim(plain_message("Free function\r\n").view(), pem.view(),
                                         make_signing_options("example.com", "rsa", true));
    EXPECT_EQ(verifier.verify(free_signed.view()).status, dkim_status::pass);
}

TEST(SmtpSecurityDkim, SignerEd25519RoundTrip) {
    rsa_key key;
    ASSERT_TRUE(generate_ed25519_key(key));
    dns_resolver resolver;
    record_store store;
    store.txt("ed._domainkey.example.com", ed25519_public_record(key.key, false));

    const string pem = export_private_key_pem(key.key);
    ASSERT_FALSE(pem.empty());
    dkim_signer signer(pem.view());
    EXPECT_EQ(signer.algorithm(), "ed25519-sha256");
    dkim_verifier verifier(resolver, dkim_provider(store));

    const string relaxed_message =
            sign_message(signer, plain_message("Hello world\r\n"), make_signing_options("example.com", "ed", true));
    EXPECT_EQ(verifier.verify(relaxed_message.view()).status, dkim_status::pass);

    const string simple_message =
            sign_message(signer, plain_message("Hello world\r\n"), make_signing_options("example.com", "ed", false));
    EXPECT_EQ(verifier.verify(simple_message.view()).status, dkim_status::pass);
}

TEST(SmtpSecurityDkim, SignerEd25519DerPublicKey) {
    rsa_key key;
    ASSERT_TRUE(generate_ed25519_key(key));
    dns_resolver resolver;
    record_store store;
    store.txt("ed._domainkey.example.com", ed25519_public_record(key.key, true));

    const string pem = export_private_key_pem(key.key);
    ASSERT_FALSE(pem.empty());
    dkim_signer signer(pem.view());
    const string message =
            sign_message(signer, plain_message("Der key\r\n"), make_signing_options("example.com", "ed", true));
    EXPECT_EQ(dkim_verifier(resolver, dkim_provider(store)).verify(message.view()).status, dkim_status::pass);
}

TEST(SmtpSecurityDkim, SignerTamperedBodyFails) {
    rsa_key key;
    ASSERT_TRUE(generate_rsa_key(key));
    dns_resolver resolver;
    record_store store;
    store.txt("rsa._domainkey.example.com", public_key_record(key.key));

    dkim_signer signer(export_private_key_pem(key.key).view());
    string message =
            sign_message(signer, plain_message("Hello world\r\n"), make_signing_options("example.com", "rsa", true));
    message += "Tampered line\r\n";
    EXPECT_EQ(dkim_verifier(resolver, dkim_provider(store)).verify(message.view()).status, dkim_status::fail);
}

TEST(SmtpSecurityDkim, SignerHeaderListControlsCoverage) {
    rsa_key key;
    ASSERT_TRUE(generate_rsa_key(key));
    dns_resolver resolver;
    record_store store;
    store.txt("rsa._domainkey.example.com", public_key_record(key.key));

    dkim_signer signer(export_private_key_pem(key.key).view());
    dkim_signing_options options = make_signing_options("example.com", "rsa", true);
    options.signed_headers.push_back("From");
    options.signed_headers.push_back("Subject");
    string message = sign_message(signer, plain_message("Hello world\r\n"), options);

    dkim_verifier verifier(resolver, dkim_provider(store));
    EXPECT_EQ(verifier.verify(message.view()).status, dkim_status::pass);

    const size_t date_position = message.find("Tue, 01 Dec 2026");
    ASSERT_NE(date_position, string::npos);
    message = message.substr(0, date_position) + "Wed, 02 Dec 2026" + message.tail(date_position + 16);
    EXPECT_EQ(verifier.verify(message.view()).status, dkim_status::pass);

    const size_t subject_position = message.find("Subject: Quarterly report");
    ASSERT_NE(subject_position, string::npos);
    message = message.substr(0, subject_position) + "Subject: Different report" + message.tail(subject_position + 25);
    EXPECT_EQ(verifier.verify(message.view()).status, dkim_status::fail);
}

TEST(SmtpSecurityDkim, SignerBodyLength) {
    rsa_key key;
    ASSERT_TRUE(generate_rsa_key(key));
    dns_resolver resolver;
    record_store store;
    store.txt("rsa._domainkey.example.com", public_key_record(key.key));

    dkim_signer signer(export_private_key_pem(key.key).view());
    const string body = "Signed body\r\n";
    dkim_signing_options options = make_signing_options("example.com", "rsa", true);
    options.body_length = static_cast<uint64_t>(body.size());
    string message = sign_message(signer, plain_message(body), options);
    message += "Appended trailer\r\n";
    EXPECT_EQ(dkim_verifier(resolver, dkim_provider(store)).verify(message.view()).status, dkim_status::pass);
}

TEST(SmtpSecurityDkim, MultipleSignaturesRsaAndEd25519) {
    rsa_key rsa;
    ASSERT_TRUE(generate_rsa_key(rsa));
    rsa_key ed;
    ASSERT_TRUE(generate_ed25519_key(ed));
    dns_resolver resolver;
    record_store store;
    store.txt("rsa._domainkey.example.com", public_key_record(rsa.key));
    store.txt("ed._domainkey.example.com", ed25519_public_record(ed.key, false));

    dkim_signer rsa_signer(export_private_key_pem(rsa.key).view());
    dkim_signer ed_signer(export_private_key_pem(ed.key).view());
    string message = sign_message(rsa_signer, plain_message("Multi signature\r\n"),
                                  make_signing_options("example.com", "rsa", true));
    message = sign_message(ed_signer, message, make_signing_options("example.com", "ed", true));

    dkim_verifier verifier(resolver, dkim_provider(store));
    EXPECT_EQ(verifier.verify(message.view()).status, dkim_status::pass);

    message += "Tampered\r\n";
    EXPECT_EQ(verifier.verify(message.view()).status, dkim_status::fail);
}

TEST(SmtpSecurityDkim, SignerRejectsInvalidKey) {
    EXPECT_THROW(dkim_signer(string_view("not a private key")), value_exception);
}

TEST(SmtpSecurityDmarc, PublicSuffixListAlignment) {
    dns_resolver resolver;
    record_store store;
    store.txt("_dmarc.example.co.uk", "v=DMARC1; p=reject");

    spf_result spf;
    spf.status = spf_status::pass;
    spf.domain = "mail.example.co.uk";
    dkim_result dkim;
    dkim.status = dkim_status::fail;

    const dmarc_result aligned =
            dmarc_evaluator(resolver, dmarc_provider(store)).evaluate("shop.example.co.uk", spf, dkim);
    EXPECT_TRUE(aligned.spf_aligned);
    EXPECT_TRUE(aligned.aligned);
    EXPECT_EQ(aligned.organizational_domain, "example.co.uk");
    EXPECT_EQ(aligned.policy, dmarc_policy::reject);

    spf.domain = "other.co.uk";
    const dmarc_result misaligned =
            dmarc_evaluator(resolver, dmarc_provider(store)).evaluate("shop.example.co.uk", spf, dkim);
    EXPECT_FALSE(misaligned.spf_aligned);
    EXPECT_FALSE(misaligned.aligned);
}

TEST(SmtpSecurityDmarc, CustomPublicSuffixProvider) {
    dns_resolver resolver;
    record_store store;
    store.txt("_dmarc.shop.example.internal", "v=DMARC1; p=reject");

    spf_result spf;
    spf.status = spf_status::pass;
    spf.domain = "other.example.internal";
    dkim_result dkim;
    dkim.status = dkim_status::fail;

    const dmarc_result builtin =
            dmarc_evaluator(resolver, dmarc_provider(store)).evaluate("shop.example.internal", spf, dkim);
    EXPECT_TRUE(builtin.spf_aligned);

    dmarc_options options;
    options.public_suffix = [](const string_view domain) -> optional<string> {
        const string value(domain);
        if (value == "shop.example.internal" || value == "other.example.internal") {
            return optional<string>("example.internal");
        }
        return optional<string>();
    };
    const dmarc_result custom =
            dmarc_evaluator(resolver, dmarc_provider(store), options).evaluate("shop.example.internal", spf, dkim);
    EXPECT_FALSE(custom.spf_aligned);
    EXPECT_FALSE(custom.aligned);
}

TEST(SmtpSecurityDmarc, PctSampling) {
    dns_resolver resolver;
    record_store store;
    store.txt("_dmarc.pct.example", "v=DMARC1; p=reject; pct=50");
    store.txt("_dmarc.zero.example", "v=DMARC1; p=reject; pct=0");

    spf_result spf;
    spf.status = spf_status::fail;
    dkim_result dkim;
    dkim.status = dkim_status::fail;

    dmarc_options selected;
    selected.pct_sampler = []() { return 10u; };
    const dmarc_result selected_result =
            dmarc_evaluator(resolver, dmarc_provider(store), selected).evaluate("pct.example", spf, dkim);
    EXPECT_TRUE(selected_result.pct_sampled);
    EXPECT_EQ(selected_result.published_policy, dmarc_policy::reject);
    EXPECT_EQ(selected_result.policy, dmarc_policy::reject);

    dmarc_options skipped;
    skipped.pct_sampler = []() { return 90u; };
    const dmarc_result skipped_result =
            dmarc_evaluator(resolver, dmarc_provider(store), skipped).evaluate("pct.example", spf, dkim);
    EXPECT_FALSE(skipped_result.pct_sampled);
    EXPECT_EQ(skipped_result.published_policy, dmarc_policy::reject);
    EXPECT_EQ(skipped_result.policy, dmarc_policy::quarantine);

    const dmarc_result zero_result =
            dmarc_evaluator(resolver, dmarc_provider(store)).evaluate("zero.example", spf, dkim);
    EXPECT_FALSE(zero_result.pct_sampled);
    EXPECT_EQ(zero_result.pct, 0);
    EXPECT_EQ(zero_result.policy, dmarc_policy::quarantine);
}

TEST(SmtpSecurityDmarc, ReportsAndFailureOptions) {
    dns_resolver resolver;
    record_store store;
    store.txt("_dmarc.tags.example", "v=DMARC1; p=reject; sp=none; adkim=s; aspf=r; pct=25; fo=1:d; rf=afrf; ri=7200; "
                                     "rua=mailto:a@tags.example,mailto:b@tags.example; ruf=mailto:f@tags.example");

    spf_result spf;
    spf.status = spf_status::fail;
    dkim_result dkim;
    dkim.status = dkim_status::fail;

    const dmarc_result result = dmarc_evaluator(resolver, dmarc_provider(store)).evaluate("tags.example", spf, dkim);
    EXPECT_EQ(result.pct, 25);
    EXPECT_EQ(result.dkim_alignment, dmarc_alignment_mode::strict);
    EXPECT_EQ(result.spf_alignment, dmarc_alignment_mode::relaxed);
    EXPECT_TRUE(result.fo.on_any_fail);
    EXPECT_TRUE(result.fo.on_dkim_fail);
    EXPECT_FALSE(result.fo.on_all_fail);
    EXPECT_EQ(result.rf.size(), 1u);
    EXPECT_EQ(result.rf.front(), "afrf");
    EXPECT_EQ(result.ri, seconds(7200));
    EXPECT_EQ(result.rua.size(), 2u);
    EXPECT_EQ(result.ruf.size(), 1u);
}

TEST(SmtpSecurityDmarc, AggregateReportXmlEscaping) {
    dmarc_aggregate_report report;
    report.org_name = "A&B <Corp> \"Q\"";
    report.email = "o'brien@example.com";
    report.report_id = "id-1";
    report.date_begin = 1700000000;
    report.date_end = 1700086400;
    report.domain = "example.com";
    report.policy = dmarc_policy::reject;
    report.subdomain_policy = dmarc_policy::quarantine;
    report.pct = 50;
    report.fo = "1:d";

    dmarc_report_record record;
    record.source_ip = "192.0.2.1";
    record.count = 3;
    record.disposition = dmarc_policy::reject;
    record.dkim_result = "pass";
    record.spf_result = "fail";
    record.header_from = "example.com";
    dmarc_report_dkim_auth dkim_auth;
    dkim_auth.domain = "example.com";
    dkim_auth.selector = "sel";
    dkim_auth.result = "pass";
    record.dkim_auth.push_back(dkim_auth);
    dmarc_report_spf_auth spf_auth;
    spf_auth.domain = "example.com";
    spf_auth.result = "fail";
    record.spf_auth.push_back(spf_auth);
    report.records.push_back(record);

    const string xml = build_dmarc_aggregate_report_xml(report);
    EXPECT_NE(xml.find("<org_name>A&amp;B &lt;Corp&gt; &quot;Q&quot;</org_name>"), string::npos);
    EXPECT_NE(xml.find("<email>o&apos;brien@example.com</email>"), string::npos);
    EXPECT_NE(xml.find("<policy_published>"), string::npos);
    EXPECT_NE(xml.find("<disposition>reject</disposition>"), string::npos);
    EXPECT_NE(xml.find("<source_ip>192.0.2.1</source_ip>"), string::npos);
    EXPECT_NE(xml.find("<result>pass</result>"), string::npos);
    EXPECT_NE(xml.find("<pct>50</pct>"), string::npos);
    EXPECT_EQ(xml.find("<org_name>A&B"), string::npos);
}
