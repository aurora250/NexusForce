#include <NeForce/core/container/map.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/network/smtp/smtp_security.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;
using namespace neforce::smtp;

namespace {
    using dmarc_record_provider = dmarc_evaluator::record_provider;

    string canon_test_header(const string& raw, const bool relaxed) {
        if (!relaxed) {
            return raw + "\r\n";
        }
        const size_t colon = raw.find(':');
        string name = colon == string::npos ? raw.lowercase().trim() : raw.substr(0, colon).lowercase().trim();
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

    byte_vector load_fixture(const string_view name) {
        optional<byte_vector> data = fixture_bytes(name);
        if (!data) {
            return byte_vector();
        }
        return move(*data);
    }

    string load_fixture_text(const string_view name) {
        const byte_vector bytes = load_fixture(name);
        if (bytes.empty()) {
            return string();
        }
        return string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }

    string public_key_record() {
        const byte_vector spki = load_fixture("smtp_dkim/rsa-2048-spki.der");
        return "v=DKIM1; k=rsa; p=" + encode_base64(spki);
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

    signed_message make_signed_message(const string& case_name, const string& domain, const string& selector,
                                       const string& body, const bool relaxed, const bool sha1,
                                       const bool include_length) {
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

        const string reference_name = string("smtp_dkim/") + case_name + (sha1 ? ".sha1" : "");
        const string reference_header = load_fixture_text((reference_name + ".signed.bin").view());
        EXPECT_EQ(header_data, reference_header);

        const byte_vector signature = load_fixture((reference_name + ".sig.bin").view());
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

    string ed25519_public_record(const bool der) {
        const byte_vector key =
                der ? load_fixture("smtp_dkim/ed25519-spki.der") : load_fixture("smtp_dkim/ed25519-public-raw.bin");
        return "v=DKIM1; k=ed25519; p=" + encode_base64(key);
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
    dns_resolver resolver;
    record_store store;
    store.txt("sel._domainkey.example.com", public_key_record());

    const signed_message relaxed =
            make_signed_message("relaxed-hello", "example.com", "sel", "Hello world\r\n", true, true, false);
    const dkim_result relaxed_result = dkim_verifier(resolver, dkim_provider(store)).verify(relaxed.message.view());
    EXPECT_EQ(relaxed_result.status, dkim_status::pass);
    EXPECT_EQ(relaxed_result.domain, "example.com");
    EXPECT_EQ(relaxed_result.selector, "sel");

    const signed_message simple =
            make_signed_message("simple-hello", "example.com", "sel", "Hello world\r\n", false, false, false);
    const dkim_result simple_result = dkim_verifier(resolver, dkim_provider(store)).verify(simple.message.view());
    EXPECT_EQ(simple_result.status, dkim_status::pass);
}

TEST(SmtpSecurityDkim, TamperedBodyFails) {
    dns_resolver resolver;
    record_store store;
    store.txt("sel._domainkey.example.com", public_key_record());

    signed_message signed_mail =
            make_signed_message("relaxed-hello", "example.com", "sel", "Hello world\r\n", true, false, false);
    signed_mail.message += "Tampered line\r\n";

    const dkim_result result = dkim_verifier(resolver, dkim_provider(store)).verify(signed_mail.message.view());
    EXPECT_EQ(result.status, dkim_status::fail);
}

TEST(SmtpSecurityDkim, TamperedHeaderFails) {
    dns_resolver resolver;
    record_store store;
    store.txt("sel._domainkey.example.com", public_key_record());

    signed_message signed_mail =
            make_signed_message("relaxed-hello", "example.com", "sel", "Hello world\r\n", true, false, false);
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
    dns_resolver resolver;
    record_store store;
    store.txt("sel._domainkey.example.com", public_key_record());

    const signed_message valid =
            make_signed_message("relaxed-hello", "example.com", "sel", "Hello world\r\n", true, false, false);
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
    dns_resolver resolver;
    record_store store;
    store.txt("sel._domainkey.example.com", public_key_record());

    signed_message signed_mail =
            make_signed_message("relaxed-length", "example.com", "sel", "Signed body\r\n", true, false, true);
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
    dns_resolver resolver;
    record_store store;
    store.txt("rsa._domainkey.example.com", public_key_record());

    const string pem = load_fixture_text("smtp_dkim/rsa-2048-private.pkcs8.txt");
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
    dns_resolver resolver;
    record_store store;
    store.txt("ed._domainkey.example.com", ed25519_public_record(false));

    const string pem = load_fixture_text("smtp_dkim/ed25519-private.pkcs8.txt");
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
    dns_resolver resolver;
    record_store store;
    store.txt("ed._domainkey.example.com", ed25519_public_record(true));

    const string pem = load_fixture_text("smtp_dkim/ed25519-private.pkcs8.txt");
    ASSERT_FALSE(pem.empty());
    dkim_signer signer(pem.view());
    const string message =
            sign_message(signer, plain_message("Der key\r\n"), make_signing_options("example.com", "ed", true));
    EXPECT_EQ(dkim_verifier(resolver, dkim_provider(store)).verify(message.view()).status, dkim_status::pass);
}

TEST(SmtpSecurityDkim, SignerTamperedBodyFails) {
    dns_resolver resolver;
    record_store store;
    store.txt("rsa._domainkey.example.com", public_key_record());

    const string pem = load_fixture_text("smtp_dkim/rsa-2048-private.pkcs8.txt");
    ASSERT_FALSE(pem.empty());
    dkim_signer signer(pem.view());
    string message =
            sign_message(signer, plain_message("Hello world\r\n"), make_signing_options("example.com", "rsa", true));
    message += "Tampered line\r\n";
    EXPECT_EQ(dkim_verifier(resolver, dkim_provider(store)).verify(message.view()).status, dkim_status::fail);
}

TEST(SmtpSecurityDkim, SignerHeaderListControlsCoverage) {
    dns_resolver resolver;
    record_store store;
    store.txt("rsa._domainkey.example.com", public_key_record());

    const string pem = load_fixture_text("smtp_dkim/rsa-2048-private.pkcs8.txt");
    ASSERT_FALSE(pem.empty());
    dkim_signer signer(pem.view());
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
    dns_resolver resolver;
    record_store store;
    store.txt("rsa._domainkey.example.com", public_key_record());

    const string pem = load_fixture_text("smtp_dkim/rsa-2048-private.pkcs8.txt");
    ASSERT_FALSE(pem.empty());
    dkim_signer signer(pem.view());
    const string body = "Signed body\r\n";
    dkim_signing_options options = make_signing_options("example.com", "rsa", true);
    options.body_length = static_cast<uint64_t>(body.size());
    string message = sign_message(signer, plain_message(body), options);
    message += "Appended trailer\r\n";
    EXPECT_EQ(dkim_verifier(resolver, dkim_provider(store)).verify(message.view()).status, dkim_status::pass);
}

TEST(SmtpSecurityDkim, MultipleSignaturesRsaAndEd25519) {
    dns_resolver resolver;
    record_store store;
    store.txt("rsa._domainkey.example.com", public_key_record());
    store.txt("ed._domainkey.example.com", ed25519_public_record(false));

    const string rsa_pem = load_fixture_text("smtp_dkim/rsa-2048-private.pkcs8.txt");
    const string ed_pem = load_fixture_text("smtp_dkim/ed25519-private.pkcs8.txt");
    ASSERT_FALSE(rsa_pem.empty());
    ASSERT_FALSE(ed_pem.empty());
    dkim_signer rsa_signer(rsa_pem.view());
    dkim_signer ed_signer(ed_pem.view());
    string message = sign_message(rsa_signer, plain_message("Multi signature\r\n"),
                                  make_signing_options("example.com", "rsa", true));
    message = sign_message(ed_signer, message, make_signing_options("example.com", "ed", true));

    dkim_verifier verifier(resolver, dkim_provider(store));
    EXPECT_EQ(verifier.verify(message.view()).status, dkim_status::pass);

    message += "Tampered\r\n";
    EXPECT_EQ(verifier.verify(message.view()).status, dkim_status::fail);
}

TEST(SmtpSecurityDkim, FixtureKeysMatchPublicRecords) {
    const string rsa_pem = load_fixture_text("smtp_dkim/rsa-2048-private.pkcs8.txt");
    ASSERT_FALSE(rsa_pem.empty());
    const optional<pem_block> rsa_block = pem_decode(rsa_pem.view());
    ASSERT_TRUE(rsa_block.has_value());
    const optional<private_key> rsa_private = private_key::parse({rsa_block->der.data(), rsa_block->der.size()});
    ASSERT_TRUE(rsa_private.has_value());
    EXPECT_EQ(rsa_private->type(), public_key::algorithm::rsa);

    const string signed_data = load_fixture_text("smtp_dkim/relaxed-hello.signed.bin");
    const byte_vector signature = load_fixture("smtp_dkim/relaxed-hello.sig.bin");
    ASSERT_FALSE(signed_data.empty());
    ASSERT_FALSE(signature.empty());
    const const_byte_view message{reinterpret_cast<const byte_t*>(signed_data.data()), signed_data.size()};

    const public_key derived = rsa_private->corresponding_public_key();
    ASSERT_TRUE(derived.is_valid());
    EXPECT_TRUE(derived.verify(signature_algorithm::rsa_pkcs1_sha256, message, signature.view()));

    const byte_vector spki = load_fixture("smtp_dkim/rsa-2048-spki.der");
    const optional<public_key> parsed = public_key::parse(spki.view());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->type(), public_key::algorithm::rsa);
    EXPECT_TRUE(parsed->verify(signature_algorithm::rsa_pkcs1_sha256, message, signature.view()));

    const string ed_pem = load_fixture_text("smtp_dkim/ed25519-private.pkcs8.txt");
    ASSERT_FALSE(ed_pem.empty());
    const optional<private_key> ed_key = private_key::parse_pem(ed_pem.view());
    ASSERT_TRUE(ed_key.has_value());
    EXPECT_EQ(ed_key->type(), public_key::algorithm::ed25519);
    const public_key ed_derived = ed_key->corresponding_public_key();
    ASSERT_TRUE(ed_derived.is_valid());

    const byte_vector raw = load_fixture("smtp_dkim/ed25519-public-raw.bin");
    ASSERT_EQ(raw.size(), static_cast<size_t>(32));
    ed25519_public_key raw_key{};
    for (size_t i = 0; i < raw.size(); ++i) {
        raw_key[i] = raw[i];
    }
    const byte_vector digest = digest_bytes(signed_data, false);
    const byte_vector ed_signature = ed_key->sign(signature_algorithm::ed25519, digest.view());
    EXPECT_TRUE(ed_derived.verify(signature_algorithm::ed25519, digest.view(), ed_signature.view()));

    const optional<public_key> raw_parsed = public_key::from_ed25519(raw_key);
    ASSERT_TRUE(raw_parsed.has_value());
    EXPECT_TRUE(raw_parsed->verify(signature_algorithm::ed25519, digest.view(), ed_signature.view()));

    const byte_vector ed_spki = load_fixture("smtp_dkim/ed25519-spki.der");
    const optional<public_key> ed_parsed = public_key::parse(ed_spki.view());
    ASSERT_TRUE(ed_parsed.has_value());
    EXPECT_EQ(ed_parsed->type(), public_key::algorithm::ed25519);
    EXPECT_TRUE(ed_parsed->verify(signature_algorithm::ed25519, digest.view(), ed_signature.view()));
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

TEST(SmtpSecuritySpf, MalformedRecordsOptionsAndIpv6) {
    dns_resolver resolver;
    record_store store;
    store.txt("q.example.com", "v=spf1 +ip4:192.0.2.1 ?ip4:192.0.2.2 ~ip4:192.0.2.3 -all");
    store.txt("bad.example.com", "v=spf1 unknownmechanism -all");
    store.txt("badip.example.com", "v=spf1 ip4:999.1.1.1 -all");
    store.txt("ip6.example.com", "v=spf1 ip6:2001:db8::/32 -all");
    store.txt("cidr.example.com", "v=spf1 a:mail.cidr.example.com/24 -all");
    store.a("mail.cidr.example.com", "203.0.113.10");
    store.txt("hostonly.example.com", "v=spf1 a -all");
    store.a("hostonly.example.com", "203.0.113.20");
    store.txt("empty.example.com", "v=spf1");
    store.txt("loop1.example.com", "v=spf1 include:loop2.example.com -all");
    store.txt("loop2.example.com", "v=spf1 include:loop1.example.com -all");
    store.txt("throw.example.com", "v=spf1 -all");
    store.txt("filtered.example.com", "not spf\nv=spf1 -all");
    store.txt("dupredirect.example.com", "v=spf1 redirect=a.example.com redirect=b.example.com");
    store.txt("dupexp.example.com", "v=spf1 exp=a.example.com exp=b.example.com -all");
    store.txt("includevoid.example.com", "v=spf1 include:missing.example.com -all");
    store.txt("redirectvoid.example.com", "v=spf1 redirect=missing.example.com");
    store.txt("bada.example.com", "v=spf1 a:host.example.com/33 -all");
    store.txt("bada2.example.com", "v=spf1 a:host.example.com/bad -all");
    store.txt("badptr.example.com", "v=spf1 ptr:host.example.com/24 -all");
    store.txt("badmacro.example.com", "v=spf1 exists:%{d -all");
    store.txt("badescape.example.com", "v=spf1 exists:%z.%{d} -all");
    store.txt("zeromacro.example.com", "v=spf1 exists:%{d0}.%{d} -all");
    store.txt("delimmacro.example.com", "v=spf1 exists:%{d!}.%{d} -all");
    store.txt("explainmacro.example.com", "v=spf1 exists:%{c}.%{d} -all");
    store.txt("exp.example.com", "v=spf1 -all exp=explain.exp.example.com");
    store.txt("explain.exp.example.com", "line one\nline two");
    store.txt("badip4cidr.example.com", "v=spf1 ip4:192.0.2.0/33 -all");
    store.txt("badip4.example.com", "v=spf1 ip6:192.0.2.1 -all");
    store.txt("throwterm.example.com", "v=spf1 a:throwterm.example.com -all");

    const spf_record_provider base = spf_provider(store);
    spf_checker checker(resolver, [&](const string_view name, const dns_record::raw type) -> optional<string> {
        if (name == "throw.example.com" && type == dns_record::TXT) {
            throw value_exception("provider failure");
        }
        if (name == "throwterm.example.com" && type == dns_record::A) {
            throw value_exception("address lookup failure");
        }
        return base(name, type);
    });
    EXPECT_EQ(checker.check("not-an-ip", "helo", "user@example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@").status, spf_status::none);
    EXPECT_EQ(checker.check("192.0.2.1", "", "<>").status, spf_status::none);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@q.example.com").status, spf_status::pass);
    EXPECT_EQ(checker.check("192.0.2.2", "helo", "user@q.example.com").status, spf_status::neutral);
    EXPECT_EQ(checker.check("192.0.2.3", "helo", "user@q.example.com").status, spf_status::softfail);
    EXPECT_EQ(checker.check("192.0.2.4", "helo", "user@q.example.com").status, spf_status::fail);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@bad.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@badip.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("2001:db8::1", "helo", "user@ip6.example.com").status, spf_status::pass);
    EXPECT_EQ(checker.check("2001:db9::1", "helo", "user@ip6.example.com").status, spf_status::fail);
    EXPECT_EQ(checker.check("203.0.113.10", "helo", "user@cidr.example.com").status, spf_status::pass);
    EXPECT_EQ(checker.check("203.0.113.20", "helo", "user@hostonly.example.com").status, spf_status::pass);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@empty.example.com").status, spf_status::neutral);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@loop1.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@throw.example.com").status, spf_status::temperror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@filtered.example.com").status, spf_status::fail);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@dupredirect.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@dupexp.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@includevoid.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@redirectvoid.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@bada.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@bada2.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@badptr.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@badmacro.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@badescape.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@zeromacro.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@delimmacro.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@explainmacro.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@badip4cidr.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("2001:db8::1", "helo", "user@badip4.example.com").status, spf_status::permerror);
    EXPECT_EQ(checker.check("192.0.2.1", "helo", "user@throwterm.example.com").status, spf_status::temperror);
    const spf_result multi_line_exp = checker.check("192.0.2.1", "helo", "user@exp.example.com");
    EXPECT_EQ(multi_line_exp.status, spf_status::fail);
    EXPECT_NE(multi_line_exp.explanation.find("SPF fail"), string::npos);

    spf_options options = checker.options();
    options.max_dns_lookups = 0;
    checker.set_options(options);
    EXPECT_EQ(checker.options().max_dns_lookups, 0);
    spf_options disabled;
    disabled.enable_exp = false;
    spf_checker disabled_checker(resolver, base, disabled);
    EXPECT_EQ(disabled_checker.check("192.0.2.1", "helo", "user@exp.example.com").status, spf_status::fail);
    spf_checker default_checker(resolver);
    EXPECT_EQ(default_checker.options().max_dns_lookups, 10);
}

TEST(SmtpSecurityDkim, MalformedSignatureTagsAndKeyRecords) {
    const signed_message base =
            make_signed_message("relaxed-hello", "example.com", "sel", "Hello world\r\n", true, false, false);
    dns_resolver resolver;
    record_store store;
    store.txt("sel._domainkey.example.com", public_key_record());
    const dkim_verifier verifier(resolver, dkim_provider(store));
    const auto replace_first = [](string text, const string& from, const string& to) {
        const size_t position = text.find(from);
        if (position == string::npos) {
            return text;
        }
        return text.substr(0, position) + to + text.tail(position + from.size());
    };
    const auto replace_tag = [](string text, const string& tag, const string& value) {
        const size_t position = text.find(tag);
        if (position == string::npos) {
            return text;
        }
        const size_t start = position + tag.size();
        size_t end = text.find(';', start);
        if (end == string::npos) {
            end = text.find("\r\n", start);
        }
        if (end == string::npos) {
            end = text.size();
        }
        return text.substr(0, start) + value + text.substr(end);
    };
    const auto expect_result = [&](const string& message, const dkim_status expected, const char* fragment) {
        const dkim_result result = verifier.verify(message.view());
        EXPECT_EQ(result.status, expected);
        if (fragment != nullptr) {
            EXPECT_NE(result.reason.find(fragment), string::npos);
        }
    };

    expect_result(replace_first(base.message, "v=1;", "v=1;broken;"), dkim_status::permerror,
                  "malformed DKIM-Signature tags");
    expect_result(replace_first(base.message, "v=1;", "v=1; v=1;"), dkim_status::permerror,
                  "malformed DKIM-Signature tags");
    expect_result(replace_first(base.message, "v=1", "v=2"), dkim_status::permerror, "unsupported DKIM version");
    expect_result(replace_first(base.message, "a=rsa-sha256", "a=rsa-md5"), dkim_status::permerror,
                  "unsupported signature algorithm");
    expect_result(replace_tag(base.message, "; s=", ""), dkim_status::permerror, "missing d= or s= tag");
    expect_result(replace_tag(base.message, "; d=", ""), dkim_status::permerror, "missing d= or s= tag");
    expect_result(replace_first(base.message, "c=relaxed/relaxed", "c=relaxed/relaxed/x"), dkim_status::permerror,
                  "malformed c= tag");
    expect_result(replace_first(base.message, "c=relaxed/relaxed", "c=bad/relaxed"), dkim_status::permerror,
                  "unsupported canonicalization");
    expect_result(replace_first(base.message, "v=1;", "v=1; q=file;"), dkim_status::permerror,
                  "unsupported key query method");
    expect_result(replace_first(base.message, "; bh=", "; l=abc; bh="), dkim_status::permerror, "invalid l= tag");
    expect_result(replace_first(base.message, "; bh=", "; l=999999; bh="), dkim_status::fail,
                  "l= exceeds canonical body length");
    expect_result(replace_first(base.message, "; bh=", "; x=abc; bh="), dkim_status::permerror, "invalid x= tag");
    expect_result(replace_first(base.message, "; bh=", "; x=1; bh="), dkim_status::fail, "signature expired");
    expect_result(replace_tag(base.message, "; t=", "abc"), dkim_status::permerror, "invalid t= tag");
    expect_result(replace_first(base.message, "; bh=", "; i=user@other.com; bh="), dkim_status::permerror,
                  "i= domain is outside d=");
    expect_result(replace_first(base.message, "bh=", "xx="), dkim_status::permerror, "invalid bh= tag");
    expect_result(replace_tag(base.message, "bh=", "!!!"), dkim_status::permerror, "invalid bh= tag");
    expect_result(replace_tag(base.message, "; b=", "!!!"), dkim_status::permerror, "invalid b= tag");
    expect_result(replace_tag(base.message, "; b=", ""), dkim_status::permerror, "empty b= tag");
    expect_result(replace_tag(base.message, "; b=", "AAAA"), dkim_status::fail, "signature verification failed");
    expect_result(replace_tag(base.message, "; h=", ""), dkim_status::permerror, "missing h= tag");
    expect_result(replace_tag(base.message, "; h=", "from::subject"), dkim_status::permerror, "empty h= entry");

    const size_t p_position = public_key_record().find("p=");
    const string p_part = public_key_record().substr(p_position);
    const auto verify_custom = [&](const optional<string>& record, const string& message) {
        return dkim_verifier(resolver, [record](string_view) { return record; }).verify(message.view());
    };
    const dkim_result not_found = verify_custom(optional<string>(), base.message);
    EXPECT_EQ(not_found.status, dkim_status::permerror);
    EXPECT_NE(not_found.reason.find("key record not found"), string::npos);
    const dkim_result provider_error = dkim_verifier(resolver, [](string_view) -> optional<string> {
                                           throw value_exception("lookup failed");
                                       }).verify(base.message.view());
    EXPECT_EQ(provider_error.status, dkim_status::temperror);
    EXPECT_NE(provider_error.reason.find("key record lookup failed"), string::npos);
    const dkim_result no_p = verify_custom(optional<string>("v=DKIM1; k=rsa"), base.message);
    EXPECT_EQ(no_p.status, dkim_status::permerror);
    EXPECT_NE(no_p.reason.find("key record has no p= tag"), string::npos);
    const dkim_result malformed_key = verify_custom(optional<string>("v=DKIM1; broken; " + p_part), base.message);
    EXPECT_EQ(malformed_key.status, dkim_status::permerror);
    EXPECT_NE(malformed_key.reason.find("malformed key record"), string::npos);
    const dkim_result bad_version = verify_custom(optional<string>("v=DKIM2; " + p_part), base.message);
    EXPECT_EQ(bad_version.status, dkim_status::permerror);
    EXPECT_NE(bad_version.reason.find("unsupported key record version"), string::npos);
    const dkim_result bad_kind = verify_custom(optional<string>("v=DKIM1; k=ecdsa; " + p_part), base.message);
    EXPECT_EQ(bad_kind.status, dkim_status::permerror);
    EXPECT_NE(bad_kind.reason.find("unsupported key type"), string::npos);
    const dkim_result kind_mismatch = verify_custom(optional<string>("v=DKIM1; k=ed25519; " + p_part), base.message);
    EXPECT_EQ(kind_mismatch.status, dkim_status::permerror);
    EXPECT_NE(kind_mismatch.reason.find("key type does not match algorithm"), string::npos);
    const dkim_result hash_not_allowed =
            verify_custom(optional<string>("v=DKIM1; k=rsa; h=sha1; " + p_part), base.message);
    EXPECT_EQ(hash_not_allowed.status, dkim_status::permerror);
    EXPECT_NE(hash_not_allowed.reason.find("hash algorithm not allowed by key record"), string::npos);
    const dkim_result invalid_p = verify_custom(optional<string>("v=DKIM1; p=!!!"), base.message);
    EXPECT_EQ(invalid_p.status, dkim_status::permerror);
    EXPECT_NE(invalid_p.reason.find("invalid p= public key"), string::npos);
    const dkim_result revoked_p = verify_custom(optional<string>("v=DKIM1; p="), base.message);
    EXPECT_EQ(revoked_p.status, dkim_status::permerror);
    EXPECT_NE(revoked_p.reason.find("revoked public key"), string::npos);
    const string strict_message = replace_first(base.message, "; bh=", "; i=user@sub.example.com; bh=");
    const dkim_result strict_violation =
            verify_custom(optional<string>("v=DKIM1; k=rsa; t=s; " + p_part), strict_message);
    EXPECT_EQ(strict_violation.status, dkim_status::permerror);
    EXPECT_NE(strict_violation.reason.find("strict identity flag violation"), string::npos);

    const string quoted_record = "\"" + public_key_record() + "\"";
    EXPECT_EQ(verify_custom(optional<string>(quoted_record), base.message).status, dkim_status::pass);
    const string multiline_record = "v=DKIM1;\r\nk=rsa; " + p_part;
    EXPECT_EQ(verify_custom(optional<string>(multiline_record), base.message).status, dkim_status::pass);

    dkim_verifier default_verifier(resolver);
    const dkim_result none_result = default_verifier.verify("Subject: plain\r\n\r\nbody");
    EXPECT_EQ(none_result.status, dkim_status::none);
    EXPECT_EQ(verify_dkim("Subject: plain\r\n\r\nbody", resolver).status, dkim_status::none);
}

TEST(SmtpSecurityDkim, SignerOptionAndMoveValidation) {
    dns_resolver resolver;
    record_store store;
    store.txt("rsa._domainkey.example.com", public_key_record());
    const string pem = load_fixture_text("smtp_dkim/rsa-2048-private.pkcs8.txt");
    ASSERT_FALSE(pem.empty());
    EXPECT_THROW(dkim_signer(string_view{}), value_exception);
    dkim_signer signer(pem.view());
    EXPECT_TRUE(signer.valid());
    EXPECT_EQ(signer.algorithm(), "rsa-sha256");
    dkim_signer moved(move(signer));
    EXPECT_TRUE(moved.valid());
    EXPECT_FALSE(signer.valid());
    const dkim_signing_options defaults = make_signing_options("example.com", "rsa", true);
    EXPECT_THROW((void) signer.sign_header(plain_message("body\r\n").view(), defaults), value_exception);
    dkim_signing_options bad_domain = defaults;
    bad_domain.domain.clear();
    EXPECT_THROW((void) moved.sign_header(plain_message("body\r\n").view(), bad_domain), value_exception);
    dkim_signing_options bad_selector = defaults;
    bad_selector.selector.clear();
    EXPECT_THROW((void) moved.sign_header(plain_message("body\r\n").view(), bad_selector), value_exception);
    dkim_signing_options bad_identity = defaults;
    bad_identity.identity = "user@other.com";
    EXPECT_THROW((void) moved.sign_header(plain_message("body\r\n").view(), bad_identity), value_exception);
    dkim_signing_options empty_header = defaults;
    empty_header.signed_headers.push_back("From");
    empty_header.signed_headers.push_back("");
    EXPECT_THROW((void) moved.sign_header(plain_message("body\r\n").view(), empty_header), value_exception);
    dkim_signing_options missing_from = defaults;
    missing_from.signed_headers.push_back("To");
    EXPECT_THROW((void) moved.sign_header(plain_message("body\r\n").view(), missing_from), value_exception);
    dkim_signing_options missing_header = defaults;
    missing_header.signed_headers.push_back("From");
    missing_header.signed_headers.push_back("X-Not-Present");
    EXPECT_NO_THROW((void) moved.sign_header(plain_message("body\r\n").view(), missing_header));
    dkim_signing_options no_from_in_message = defaults;
    no_from_in_message.signed_headers.clear();
    no_from_in_message.signed_headers.push_back("From");
    EXPECT_THROW((void) moved.sign_header("Subject: no from\r\n\r\nbody", no_from_in_message), value_exception);
    dkim_signing_options too_long = defaults;
    too_long.body_length = static_cast<uint64_t>(100000);
    EXPECT_THROW((void) moved.sign_header(plain_message("body\r\n").view(), too_long), value_exception);
    dkim_signing_options extra_options = defaults;
    extra_options.include_timestamp = false;
    extra_options.expiration = static_cast<uint64_t>(1900000000);
    extra_options.identity = "user@example.com";
    const string header = moved.sign_header(plain_message("body\r\n").view(), extra_options);
    EXPECT_NE(header.find("x=1900000000"), string::npos);
    EXPECT_NE(header.find("i=user@example.com"), string::npos);
    EXPECT_EQ(header.find(" t="), string::npos);
    const string signed_message_text = moved.sign(plain_message("body\r\n").view(), defaults);
    EXPECT_EQ(dkim_verifier(resolver, dkim_provider(store)).verify(signed_message_text.view()).status,
              dkim_status::pass);
    dkim_signer reassigned(pem.view());
    reassigned = move(moved);
    EXPECT_TRUE(reassigned.valid());
}

TEST(SmtpSecurityDmarc, RecordParsingFallbacksAndOptions) {
    dns_resolver resolver;
    record_store store;
    store.txt("_dmarc.multi.example", "v=DMARC1; p=reject\nv=DMARC1; p=none");
    store.txt("_dmarc.invalidp.example", "v=DMARC1; p=bogus; rua=mailto:a@invalidp.example");
    store.txt("_dmarc.badp.example", "v=DMARC1; p=bogus");
    store.txt("_dmarc.badtag.example", "v=DMARC1; p=reject; broken");
    store.txt("_dmarc.filtered.example", "v=DMARC1x; p=reject");
    store.txt("_dmarc.nosemi.example", "v=DMARC1;p=reject");
    store.txt("_dmarc.tags.example",
              "v=DMARC1; p=reject; sp=bogus; adkim=x; aspf=x; pct=101; fo=bad; rf=AFRF:IODEF; ri=notnum; "
              "rua=mailto:a@tags.example,mailto:b@tags.example; ruf=mailto:f@tags.example");
    store.txt("_dmarc.sp.example", "v=DMARC1; p=reject; sp=none; fo=0:s; rf=; ri=4294967296");
    store.txt("_dmarc.localhost", "v=DMARC1; p=reject");

    spf_result spf;
    spf.status = spf_status::pass;
    spf.domain = "example.com";
    dkim_result dkim;
    dkim.status = dkim_status::fail;

    const auto aligned_spf = [&](const string_view domain) {
        spf_result value = spf;
        value.domain = string(domain);
        return value;
    };
    const dmarc_evaluator evaluator(resolver, dmarc_provider(store));
    EXPECT_EQ(evaluator.evaluate("", spf, dkim).reason, "empty From domain");
    EXPECT_EQ(evaluator.evaluate("<>", spf, dkim).reason, "empty From domain");

    const dmarc_result multiple = evaluator.evaluate("multi.example", spf, dkim);
    EXPECT_EQ(multiple.policy, dmarc_policy::none);
    EXPECT_EQ(multiple.reason, "multiple DMARC records");

    const dmarc_result invalid_p = evaluator.evaluate("invalidp.example", aligned_spf("invalidp.example"), dkim);
    EXPECT_EQ(invalid_p.policy, dmarc_policy::none);
    EXPECT_EQ(invalid_p.rua.size(), static_cast<size_t>(1));
    EXPECT_NE(invalid_p.reason.find("aligned"), string::npos);

    const dmarc_result bad_p = evaluator.evaluate("badp.example", aligned_spf("badp.example"), dkim);
    EXPECT_EQ(bad_p.reason, "no DMARC record");

    const dmarc_result bad_tag = evaluator.evaluate("badtag.example", aligned_spf("badtag.example"), dkim);
    EXPECT_EQ(bad_tag.reason, "no DMARC record");

    const dmarc_result filtered = evaluator.evaluate("filtered.example", spf, dkim);
    EXPECT_EQ(filtered.reason, "no DMARC record");

    const dmarc_result nosemi = evaluator.evaluate("nosemi.example", spf, dkim);
    EXPECT_EQ(nosemi.policy, dmarc_policy::reject);

    const dmarc_result tags = evaluator.evaluate("tags.example", aligned_spf("tags.example"), dkim);
    EXPECT_EQ(tags.policy, dmarc_policy::reject);
    EXPECT_EQ(tags.pct, static_cast<uint8_t>(100));
    EXPECT_TRUE(tags.fo.on_all_fail);
    ASSERT_EQ(tags.rf.size(), static_cast<size_t>(2));
    EXPECT_EQ(tags.rf[0], "afrf");
    EXPECT_EQ(tags.rf[1], "iodef");
    EXPECT_EQ(tags.ri, seconds(86400));
    EXPECT_EQ(tags.dkim_alignment, dmarc_alignment_mode::relaxed);
    EXPECT_EQ(tags.spf_alignment, dmarc_alignment_mode::relaxed);
    EXPECT_NE(tags.reason.find("aligned"), string::npos);
    EXPECT_EQ(tags.domain, "tags.example");

    const dmarc_result sp = evaluator.evaluate("sp.example", aligned_spf("sp.example"), dkim);
    EXPECT_EQ(sp.policy, dmarc_policy::reject);
    EXPECT_TRUE(sp.fo.on_all_fail);
    EXPECT_TRUE(sp.fo.on_spf_fail);
    EXPECT_EQ(sp.ri, seconds(86400));
    ASSERT_EQ(sp.rf.size(), static_cast<size_t>(1));
    EXPECT_EQ(sp.rf[0], "afrf");

    const dmarc_result localhost = evaluator.evaluate("localhost", aligned_spf("localhost"), dkim);
    EXPECT_EQ(localhost.organizational_domain, "localhost");
    EXPECT_EQ(localhost.policy, dmarc_policy::reject);

    const dmarc_result lookup_failed = dmarc_evaluator(resolver, [](string_view) -> optional<string> {
                                           throw value_exception("dns failure");
                                       }).evaluate("sub.example.com", spf, dkim);
    EXPECT_EQ(lookup_failed.reason, "DMARC record lookup failed");

    dmarc_options throwing_suffix;
    throwing_suffix.public_suffix = [](string_view) -> optional<string> { throw value_exception("psl failure"); };
    const dmarc_result suffix_fallback =
            dmarc_evaluator(resolver, dmarc_provider(store), throwing_suffix).evaluate("sp.example", spf, dkim);
    EXPECT_EQ(suffix_fallback.organizational_domain, "sp.example");

    dmarc_options empty_suffix;
    empty_suffix.public_suffix = [](string_view) { return optional<string>(""); };
    const dmarc_result empty_suffix_result =
            dmarc_evaluator(resolver, dmarc_provider(store), empty_suffix).evaluate("sp.example", spf, dkim);
    EXPECT_EQ(empty_suffix_result.organizational_domain, "sp.example");

    dmarc_options owned_options;
    owned_options.pct_sampler = []() { return 0u; };
    dmarc_evaluator settable(resolver, owned_options);
    EXPECT_TRUE(static_cast<bool>(settable.options().pct_sampler));
    dmarc_options replacement;
    settable.set_options(replacement);
    EXPECT_FALSE(static_cast<bool>(settable.options().pct_sampler));
    const dmarc_result empty_domain = settable.evaluate("", spf, dkim);
    EXPECT_EQ(empty_domain.reason, "empty From domain");
}

TEST(SmtpSecurityDmarc, ReportOptionalFields) {
    dmarc_aggregate_report report;
    report.org_name = "Org";
    report.email = "org@example.com";
    report.extra_contact_info = "https://example.com/contact";
    report.report_id = "id";
    report.domain = "example.com";
    report.policy = dmarc_policy::none;
    report.subdomain_policy = dmarc_policy::quarantine;
    dmarc_report_record record;
    record.source_ip = "192.0.2.1";
    record.count = 1;
    record.disposition = dmarc_policy::quarantine;
    record.dkim_result = "none";
    record.spf_result = "none";
    record.header_from = "example.com";
    dmarc_report_dkim_auth dkim_auth;
    dkim_auth.domain = "example.com";
    dkim_auth.result = "none";
    record.dkim_auth.push_back(dkim_auth);
    report.records.push_back(record);
    const string xml = build_dmarc_aggregate_report_xml(report);
    EXPECT_NE(xml.find("<extra_contact_info>https://example.com/contact</extra_contact_info>"), string::npos);
    EXPECT_EQ(xml.find("<selector>"), string::npos);
    EXPECT_NE(xml.find("<sp>quarantine</sp>"), string::npos);
    EXPECT_NE(xml.find("<p>none</p>"), string::npos);
    EXPECT_NE(xml.find("<disposition>quarantine</disposition>"), string::npos);
    EXPECT_NE(xml.find("<auth_results>"), string::npos);
    EXPECT_NE(xml.find("</feedback>"), string::npos);
}

TEST(SmtpSecuritySpam, ScoringBranchesAndBlocklists) {
    {
        smtp_transaction transaction;
        transaction.from = "sender@example.com";
        transaction.recipients.push_back("receiver@example.com");
        transaction.data = "From: sender@example.com\r\nSubject: BUY NOW\r\n\r\nBody";
        spam_filter filter;
        EXPECT_GE(filter.score(transaction), 4);
        EXPECT_TRUE(filter.is_spam(transaction));
    }
    {
        smtp_transaction transaction;
        transaction.from = "sender@example.com";
        transaction.recipients.push_back("receiver@example.com");
        transaction.data = "From: sender@example.com\r\nDate: Tue, 01 Dec 2026 00:00:00 +0000\r\n"
                           "Message-ID: <x@example.com>\r\nContent-Type: application/octet-stream; "
                           "name=payload.BAT\r\n\r\nBody";
        spam_filter::config config;
        config.dangerous_extensions.push_back("");
        config.spam_threshold = 100;
        spam_filter filter(config);
        EXPECT_GE(filter.score(transaction), 3);
        EXPECT_FALSE(filter.is_spam(transaction));
    }
    {
        smtp_transaction transaction;
        transaction.from = "sender@example.com";
        transaction.recipients.push_back("blocked@example.com");
        transaction.helo_domain = "bad.example";
        transaction.data = spam_header("normal");
        smtp_transaction helo_blocked = transaction;
        helo_blocked.recipients = {"ok@example.com"};
        spam_filter::config config;
        config.blocked_domains.push_back("BAD.example");
        config.blocked_addresses.push_back("blocked@example.com");
        config.spam_threshold = 100;
        spam_filter filter(config);
        EXPECT_TRUE(filter.is_spam(transaction));
        EXPECT_TRUE(filter.is_spam(helo_blocked));
        EXPECT_GE(filter.score(helo_blocked), 10);
    }
    {
        smtp_transaction transaction;
        transaction.from = "sender@example.com";
        transaction.recipients.push_back("receiver@example.com");
        transaction.data = spam_header("normal");
        spam_filter::config config;
        config.missing_date_score = -5;
        config.missing_message_id_score = -5;
        config.excess_recipients_score = -5;
        config.uppercase_subject_score = -5;
        config.dangerous_attachment_score = -5;
        config.keyword_score = -5;
        config.blocked_score = -5;
        config.max_recipients = 0;
        config.keywords.push_back("normal");
        config.spam_threshold = 0;
        spam_filter filter(config);
        EXPECT_EQ(filter.score(transaction), 0);
        EXPECT_TRUE(filter.is_spam(transaction));
    }
}
