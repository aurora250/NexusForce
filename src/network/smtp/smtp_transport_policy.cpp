/**
 * @file smtp_transport_policy.cpp
 * @brief MTA-STS and DANE transport policy implementation
 */

#include <NeForce/network/smtp/smtp_transport_policy.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha512.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/utility/byte_size.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <openssl/x509.h>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

namespace {
    constexpr int64_t mta_sts_max_age_limit = 31557600;
    constexpr size_t mta_sts_txt_id_limit = 32;

    string normalize_host(const string_view value) {
        string result = value.trim();
        result.lowercase();
        while (!result.empty() && result.back() == '.') {
            result.pop_back();
        }
        return result;
    }

    bool is_domain_pattern(const string_view value) noexcept {
        if (value.empty()) {
            return false;
        }
        bool previous_dot = true;
        for (const char chr: value) {
            if (chr == '.') {
                if (previous_dot) {
                    return false;
                }
                previous_dot = true;
                continue;
            }
            if (!((chr >= 'a' && chr <= 'z') || (chr >= 'A' && chr <= 'Z') || (chr >= '0' && chr <= '9') ||
                  chr == '-')) {
                return false;
            }
            previous_dot = false;
        }
        return !previous_dot;
    }

    bool parse_max_age(const string_view value, int64_t& out) noexcept {
        if (value.empty() || value.size() > 10) {
            return false;
        }
        int64_t result = 0;
        for (const char chr: value) {
            if (chr < '0' || chr > '9') {
                return false;
            }
            result = result * 10 + (chr - '0');
        }
        if (result > mta_sts_max_age_limit) {
            return false;
        }
        out = result;
        return true;
    }

    bool looks_like_timeout(const string& message) {
        const string lowered = message.lowercase();
        return lowered.find("timeout") != string::npos || lowered.find("timed out") != string::npos;
    }

    bool looks_like_oversize(const string& message) {
        const string lowered = message.lowercase();
        return lowered.find("max_response") != string::npos || lowered.find("too large") != string::npos ||
               lowered.find("response size") != string::npos;
    }

    optional<byte_vector> extract_spki(const byte_vector& certificate_der) {
        if (certificate_der.empty()) {
            return none;
        }
        const unsigned char* cursor = certificate_der.data();
        X509* certificate = d2i_X509(nullptr, &cursor, static_cast<long>(certificate_der.size()));
        if (certificate == nullptr) {
            return none;
        }
        EVP_PKEY* public_key = X509_get0_pubkey(certificate);
        if (public_key == nullptr) {
            X509_free(certificate);
            return none;
        }
        unsigned char* raw = nullptr;
        const int length = i2d_PUBKEY(public_key, &raw);
        optional<byte_vector> result;
        if (length > 0 && raw != nullptr) {
            byte_vector spki;
            spki.assign(raw, raw + length);
            result.emplace(move(spki));
        }
        OPENSSL_free(raw);
        X509_free(certificate);
        return result;
    }

    bool tlsa_data_matches(const dane_tlsa_record& record, const byte_vector& candidate) {
        if (candidate.empty()) {
            return false;
        }
        const cbyte_view view{candidate.data(), candidate.size()};
        switch (record.matching) {
            case 0:
                return record.data == candidate;
            case 1:
                return record.data == SHA256::hash(view);
            case 2:
                return record.data == SHA512::hash(view);
            default:
                return false;
        }
    }
} // namespace


mta_sts_resolver::mta_sts_resolver(dns::dns_resolver& resolver, reactor* ctx) :
resolver_(&resolver),
ctx_(ctx) {}

mta_sts_resolver::mta_sts_resolver(dns::dns_resolver& resolver, txt_provider txt_provider,
                                   http_provider http_provider) :
resolver_(&resolver),
txt_provider_(move(txt_provider)),
http_provider_(move(http_provider)) {}

mta_sts_resolver::~mta_sts_resolver() = default;

bool mta_sts_resolver::cache_valid(const mta_sts_policy& policy) const noexcept {
    if (policy.max_age.count() <= 0) {
        return false;
    }
    const auto elapsed = system_clock::now() - policy.fetched;
    return elapsed < policy.max_age;
}

void mta_sts_resolver::store_cache(const string& host, const mta_sts_policy& policy) {
    unique_lock<mutex> guard(mutex_);
    cache_[host] = policy;
}

optional<mta_sts_policy> mta_sts_resolver::cached(const string_view domain) const {
    const string host = normalize_host(domain);
    if (host.empty()) {
        return none;
    }
    unique_lock<mutex> guard(mutex_);
    const auto position = cache_.find(host);
    if (position == cache_.end()) {
        return none;
    }
    if (!cache_valid(position->second)) {
        cache_.erase(position);
        return none;
    }
    return position->second;
}

bool mta_sts_resolver::invalidate(const string_view domain) {
    const string host = normalize_host(domain);
    if (host.empty()) {
        return false;
    }
    unique_lock<mutex> guard(mutex_);
    return cache_.erase(host) > 0;
}

void mta_sts_resolver::clear_cache() {
    unique_lock<mutex> guard(mutex_);
    cache_.clear();
}

void mta_sts_resolver::set_timeout(const milliseconds timeout) { timeout_ = timeout; }

milliseconds mta_sts_resolver::timeout() const noexcept { return timeout_; }

void mta_sts_resolver::set_max_policy_size(const size_t bytes) { max_policy_size_ = bytes; }

void mta_sts_resolver::set_max_redirects(const uint32_t count) { max_redirects_ = count; }

optional<mta_sts_txt_record> mta_sts_resolver::parse_txt(const string_view text) {
    static constexpr string_view prefix = "v=STSv1";

    const string record = text.trim();
    if (!string_view(record.view()).starts_with(prefix)) {
        return none;
    }
    if (record.size() > prefix.size() && record[prefix.size()] != ';' && !is_space(record[prefix.size()])) {
        return none;
    }
    const string rest = record.size() > prefix.size() ? record.substr(prefix.size()) : string{};
    const vector<string> fields = rest.split(';', false);
    string id;
    for (const string& field: fields) {
        const string_view entry = field.view().trim();
        if (entry.empty()) {
            continue;
        }
        const size_t separator = entry.find('=');
        if (separator == string::npos) {
            return none;
        }
        string name = entry.view(0, separator).trim();
        name.lowercase();
        const string_view value = entry.view(separator + 1).trim();
        if (name == "id" && id.empty()) {
            id = value;
        }
    }
    if (id.empty() || id.size() > mta_sts_txt_id_limit) {
        return none;
    }
    for (const char chr: id) {
        if (!is_alpha_or_digit(chr)) {
            return none;
        }
    }
    mta_sts_txt_record result;
    result.version = "STSv1";
    result.id = id;
    return result;
}

mta_sts_result mta_sts_resolver::parse_policy(const string_view text) {
    mta_sts_result result;
    mta_sts_policy policy;
    policy.raw = string(text);

    bool have_version = false;
    bool have_mode = false;
    bool have_max_age = false;
    seconds max_age{0};

    size_t position = 0;
    while (position <= text.size()) {
        const size_t line_break = text.find('\n', position);
        const string_view raw_line =
                text.substr(position, line_break == string_view::npos ? string_view::npos : line_break - position);
        position = line_break == string_view::npos ? text.size() + 1 : line_break + 1;
        const string_view line = raw_line.trim();
        if (line.empty()) {
            continue;
        }
        const size_t separator = line.find(':');
        if (separator == string::npos) {
            result.status = mta_sts_status::invalid_policy;
            result.reason = "policy line without ':' separator";
            return result;
        }
        string key = line.view(0, separator).trim();
        key.lowercase();
        const string_view value = line.view(separator + 1).trim();
        if (key == "version") {
            if (!have_version) {
                if (value != "STSv1") {
                    result.status = mta_sts_status::invalid_policy;
                    result.reason = "unsupported policy version";
                    return result;
                }
                have_version = true;
            }
        } else if (key == "mode") {
            if (!have_mode) {
                if (value == "enforce") {
                    policy.mode = mta_sts_mode::enforce;
                } else if (value == "testing") {
                    policy.mode = mta_sts_mode::testing;
                } else if (value == "none") {
                    policy.mode = mta_sts_mode::none;
                } else {
                    result.status = mta_sts_status::invalid_policy;
                    result.reason = "invalid policy mode";
                    return result;
                }
                have_mode = true;
            }
        } else if (key == "max_age") {
            if (!have_max_age) {
                int64_t seconds_value = 0;
                if (!parse_max_age(value, seconds_value)) {
                    result.status = mta_sts_status::invalid_policy;
                    result.reason = "invalid max_age value";
                    return result;
                }
                max_age = seconds(seconds_value);
                have_max_age = true;
            }
        } else if (key == "mx") {
            if (value.empty()) {
                result.status = mta_sts_status::invalid_policy;
                result.reason = "empty mx pattern";
                return result;
            }
            string pattern = normalize_host(value);
            if (pattern.starts_with("*.")) {
                pattern = pattern.substr(2);
            }
            if (!is_domain_pattern(pattern.view())) {
                result.status = mta_sts_status::invalid_policy;
                result.reason = "invalid mx pattern";
                return result;
            }
            policy.mx.push_back(normalize_host(value));
        } else {
            continue;
        }
    }

    if (!have_version) {
        result.status = mta_sts_status::invalid_policy;
        result.reason = "missing policy version";
        return result;
    }
    if (!have_mode) {
        result.status = mta_sts_status::invalid_policy;
        result.reason = "missing policy mode";
        return result;
    }
    if (!have_max_age) {
        result.status = mta_sts_status::invalid_policy;
        result.reason = "missing max_age";
        return result;
    }
    if (policy.mode != mta_sts_mode::none && policy.mx.empty()) {
        result.status = mta_sts_status::invalid_policy;
        result.reason = "mx is required when mode is not none";
        return result;
    }
    policy.max_age = max_age;
    policy.fetched = system_clock::now();
    result.status = mta_sts_status::ok;
    result.policy = move(policy);
    return result;
}

bool permits(const mta_sts_policy& policy, const string_view mx_host) {
    const string host = normalize_host(mx_host);
    if (host.empty()) {
        return false;
    }
    for (const string& raw_pattern: policy.mx) {
        const string pattern = normalize_host(raw_pattern.view());
        if (pattern.empty()) {
            continue;
        }
        if (pattern.starts_with("*.")) {
            const string suffix = pattern.substr(2);
            if (suffix.empty()) {
                continue;
            }
            const size_t first_dot = host.find('.');
            if (first_dot != string::npos && first_dot + 1 < host.size() && host.substr(first_dot + 1) == suffix) {
                return true;
            }
        } else if (host == pattern) {
            return true;
        }
    }
    return false;
}

mta_sts_result mta_sts_resolver::resolve_txt(const string& host, mta_sts_txt_record& out) {
    mta_sts_result result;
    const string name = "_mta-sts." + host;
    vector<string> records;

    if (txt_provider_) {
        try {
            records = txt_provider_(name.view());
        } catch (const exception& error) {
            result.status = mta_sts_status::dns_error;
            result.reason = string("TXT provider failed: ") + error.what();
            return result;
        } catch (...) {
            result.status = mta_sts_status::dns_error;
            result.reason = "TXT provider failed";
            return result;
        }
    } else {
        if (resolver_ == nullptr) {
            result.status = mta_sts_status::dns_error;
            result.reason = "no DNS resolver";
            return result;
        }
        try {
            const dns::dns_query_result response = resolver_->query(name.view(), dns::dns_record::TXT);
            if (!response.is_success()) {
                if (response.response_code == dns::dns_response::name_error) {
                    result.status = mta_sts_status::no_record;
                    result.reason = "MTA-STS TXT record does not exist";
                } else {
                    result.status = mta_sts_status::dns_error;
                    result.reason = "MTA-STS TXT lookup failed";
                }
                return result;
            }
            for (const dns::dns_record& record: response.answers) {
                if (record.effective_type() == dns::dns_record::TXT) {
                    records.push_back(record.data);
                }
            }
        } catch (const exception& error) {
            result.status = mta_sts_status::dns_error;
            result.reason = string("MTA-STS TXT lookup failed: ") + error.what();
            return result;
        } catch (...) {
            result.status = mta_sts_status::dns_error;
            result.reason = "MTA-STS TXT lookup failed";
            return result;
        }
    }

    vector<string> candidates;
    for (const string& record: records) {
        const string_view text = record.view().trim();
        if (text.starts_with("v=STSv1")) {
            candidates.push_back(text);
        }
    }
    if (candidates.empty()) {
        result.status = mta_sts_status::no_record;
        result.reason = "no MTA-STS TXT record";
        return result;
    }
    if (candidates.size() != 1) {
        result.status = mta_sts_status::no_record;
        result.reason = "multiple MTA-STS TXT records";
        return result;
    }
    const optional<mta_sts_txt_record> parsed = parse_txt(candidates.front().view());
    if (!parsed) {
        result.status = mta_sts_status::invalid_record;
        result.reason = "malformed MTA-STS TXT record";
        return result;
    }
    out = *parsed;
    result.status = mta_sts_status::ok;
    return result;
}

reactor* mta_sts_resolver::http_context() {
    if (ctx_ != nullptr) {
        return ctx_;
    }
    unique_lock<mutex> guard(mutex_);
    if (!owned_ctx_) {
        owned_ctx_ = make_unique<reactor>();
    }
    return owned_ctx_.get();
}

mta_sts_http_response mta_sts_resolver::http_get(const string_view url) {
    mta_sts_http_response response;
    if (http_provider_) {
        try {
            response = http_provider_(url);
        } catch (const exception& error) {
            response.error = error.what();
        } catch (...) {
            response.error = "HTTP provider failed";
        }
        return response;
    }

    reactor* context = http_context();
    if (context == nullptr) {
        response.error = "no HTTP execution context";
        return response;
    }
    try {
        http::http_client::config config;
        config.connect_timeout = timeout_;
        config.send_timeout = timeout_;
        config.receive_timeout = timeout_;
        config.follow_redirects = false;
        config.max_redirects = 0;
        config.keep_alive = false;
        config.verify_ssl = true;
        config.max_response_size = byte_size(static_cast<uint64_t>(max_policy_size_ + 1));
        http::http_client client(*context, config);
        http::http_client_response raw = client.get(url);
        response.status_code = static_cast<int>(raw.status);
        response.location = raw.header("Location");
        response.body = move(raw.body);
    } catch (const exception& error) {
        response.error = error.what();
    } catch (...) {
        response.error = "HTTP request failed";
    }
    return response;
}

mta_sts_result mta_sts_resolver::fetch_policy_text(const string& host, const mta_sts_txt_record& txt) {
    mta_sts_result result;
    string url = "https://mta-sts." + host + "/.well-known/mta-sts.txt";
    uint32_t redirects = 0;

    for (;;) {
        const mta_sts_http_response response = http_get(url.view());
        if (!response.error.empty()) {
            if (looks_like_timeout(response.error)) {
                result.status = mta_sts_status::timeout;
            } else if (looks_like_oversize(response.error)) {
                result.status = mta_sts_status::too_large;
            } else {
                result.status = mta_sts_status::fetch_error;
            }
            result.reason = response.error;
            return result;
        }
        if (response.status_code >= 300 && response.status_code < 400) {
            if (response.location.empty()) {
                result.status = mta_sts_status::fetch_error;
                result.reason = "redirect without Location header";
                return result;
            }
            if (redirects >= max_redirects_) {
                result.status = mta_sts_status::too_many_redirects;
                result.reason = "policy redirect limit exceeded";
                return result;
            }
            const string_view location = response.location.view().trim();
            string next;
            if (location.starts_with("https://")) {
                next = location;
            } else if (location.starts_with("http://")) {
                result.status = mta_sts_status::insecure_redirect;
                result.reason = "policy redirect is not HTTPS";
                return result;
            } else {
                const string base = "https://mta-sts." + host;
                if (!location.empty() && location[0] == '/') {
                    next = base + location;
                } else {
                    next = base + "/.well-known/" + location;
                }
            }
            ++redirects;
            url = move(next);
            continue;
        }
        if (response.status_code != 200) {
            result.status = mta_sts_status::fetch_error;
            result.reason = "policy endpoint returned HTTP " + to_string(response.status_code);
            return result;
        }
        if (response.body.size() > max_policy_size_) {
            result.status = mta_sts_status::too_large;
            result.reason = "policy body exceeds the configured size limit";
            return result;
        }
        result = parse_policy(response.body.view());
        if (!result.is_ok()) {
            return result;
        }
        result.policy.policy_id = txt.id;
        store_cache(host, result.policy);
        return result;
    }
}

mta_sts_result mta_sts_resolver::fetch(const string_view domain) {
    mta_sts_result result;
    const string host = normalize_host(domain);
    if (host.empty()) {
        result.status = mta_sts_status::invalid_record;
        result.reason = "empty policy domain";
        return result;
    }

    mta_sts_txt_record txt;
    result = resolve_txt(host, txt);
    if (!result.is_ok()) {
        const optional<mta_sts_policy> fallback = cached(host.view());
        if (fallback) {
            result.status = mta_sts_status::ok;
            result.policy = *fallback;
            result.from_cache = true;
            if (result.reason.empty()) {
                result.reason = "applied cached policy after discovery failure";
            }
        }
        return result;
    }

    {
        unique_lock<mutex> guard(mutex_);
        const auto position = cache_.find(host);
        if (position != cache_.end() && position->second.policy_id == txt.id && cache_valid(position->second)) {
            result.status = mta_sts_status::ok;
            result.policy = position->second;
            result.from_cache = true;
            return result;
        }
    }

    result = fetch_policy_text(host, txt);
    if (!result.is_ok()) {
        const optional<mta_sts_policy> fallback = cached(host.view());
        if (fallback) {
            result.status = mta_sts_status::ok;
            result.policy = *fallback;
            result.from_cache = true;
            if (result.reason.empty()) {
                result.reason = "applied cached policy after fetch failure";
            }
        }
    }
    return result;
}

dane_checker::dane_checker(dns::dns_resolver& resolver) :
resolver_(&resolver) {}

dane_checker::dane_checker(dns::dns_resolver& resolver, tlsa_provider provider) :
resolver_(&resolver),
provider_(move(provider)) {}

string dane_checker::query_name(const string_view host, const uint16_t port) {
    return "_" + to_string(port) + "._tcp." + normalize_host(host);
}

optional<dane_tlsa_record> dane_checker::parse_tlsa(const byte_vector& rdata) {
    if (rdata.size() < 3) {
        return none;
    }
    if (rdata[0] > 3 || rdata[1] > 1 || rdata[2] > 2) {
        return none;
    }
    dane_tlsa_record record;
    record.usage = rdata[0];
    record.selector = rdata[1];
    record.matching = rdata[2];
    record.data.assign(rdata.begin() + 3, rdata.end());
    return record;
}

dane_policy dane_checker::check(const string_view host, const uint16_t port, const byte_vector& certificate_der) const {
    dane_policy result;
    if (certificate_der.empty()) {
        result.status = dane_status::invalid;
        result.reason = "empty certificate DER";
        return result;
    }

    const string name = query_name(host, port);
    vector<byte_vector> blobs;
    if (provider_) {
        try {
            blobs = provider_(name.view());
        } catch (const exception& error) {
            result.status = dane_status::temperror;
            result.reason = string("TLSA provider failed: ") + error.what();
            return result;
        } catch (...) {
            result.status = dane_status::temperror;
            result.reason = "TLSA provider failed";
            return result;
        }
    } else {
        if (resolver_ == nullptr) {
            result.status = dane_status::temperror;
            result.reason = "no DNS resolver";
            return result;
        }
        try {
            const dns::dns_query_result response = resolver_->query(name.view(), dns::dns_record::TLSA);
            if (!response.is_success()) {
                if (response.response_code == dns::dns_response::name_error) {
                    result.status = dane_status::none;
                    result.reason = "no TLSA record";
                } else {
                    result.status = dane_status::temperror;
                    result.reason = "TLSA lookup failed";
                }
                return result;
            }
            for (const dns::dns_record& record: response.answers) {
                if (record.effective_type() == dns::dns_record::TLSA) {
                    blobs.push_back(record.rdata);
                }
            }
        } catch (const exception& error) {
            result.status = dane_status::temperror;
            result.reason = string("TLSA lookup failed: ") + error.what();
            return result;
        } catch (...) {
            result.status = dane_status::temperror;
            result.reason = "TLSA lookup failed";
            return result;
        }
    }

    if (blobs.empty()) {
        result.status = dane_status::none;
        result.reason = "no TLSA record";
        return result;
    }

    bool malformed = false;
    bool have_usable = false;
    bool matched = false;
    optional<byte_vector> spki;
    bool spki_ready = false;

    for (const byte_vector& blob: blobs) {
        const optional<dane_tlsa_record> parsed = parse_tlsa(blob);
        if (!parsed) {
            malformed = true;
            continue;
        }
        result.records.push_back(*parsed);
        if (parsed->usage != 3) {
            continue;
        }
        have_usable = true;
        const byte_vector* candidate = &certificate_der;
        if (parsed->selector == 1) {
            if (!spki_ready) {
                spki = extract_spki(certificate_der);
                spki_ready = true;
            }
            if (!spki) {
                continue;
            }
            candidate = &*spki;
        }
        if (tlsa_data_matches(*parsed, *candidate)) {
            matched = true;
        }
    }

    if (matched) {
        result.status = dane_status::valid;
        result.reason = "certificate matches a DANE-EE TLSA record";
        return result;
    }
    if (have_usable) {
        result.status = dane_status::invalid;
        result.reason = "certificate does not match any DANE-EE TLSA record";
        return result;
    }
    if (malformed) {
        result.status = dane_status::invalid;
        result.reason = "malformed TLSA record";
        return result;
    }
    result.status = dane_status::insecure;
    result.reason = "no DANE-EE (usage 3) TLSA record";
    return result;
}

dane_policy dane_checker::check_certificate(const string_view host, const uint16_t port,
                                            const x509_certificate& certificate) const {
    dane_policy result;
    if (!certificate.is_valid()) {
        result.status = dane_status::invalid;
        result.reason = "invalid X.509 certificate";
        return result;
    }
    unsigned char* raw = nullptr;
    const int length = i2d_X509(static_cast<X509*>(certificate.native_handle()), &raw);
    if (length <= 0 || raw == nullptr) {
        OPENSSL_free(raw);
        result.status = dane_status::invalid;
        result.reason = "failed to encode certificate as DER";
        return result;
    }
    byte_vector der;
    der.assign(raw, raw + length);
    OPENSSL_free(raw);
    return check(host, port, der);
}

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
