#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/ocsp.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include "ssl_revocation.hpp"
#include "tls_connection.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t max_ocsp_stapling_response_size = 0xFFFFU - 8U;

    constexpr ssl_option known_ssl_option_bits = ssl_option::no_ssl_2 | ssl_option::no_ssl_3 | ssl_option::no_tls_1 |
                                                 ssl_option::no_tls_1_1 | ssl_option::no_tls_1_2 |
                                                 ssl_option::no_tls_1_3;

    constexpr ssl_verify known_ssl_verify_bits =
            ssl_verify::peer | ssl_verify::fail_if_no_peer_cert | ssl_verify::client_once | ssl_verify::post_handshake;

    bool is_dtls(const ssl_method method) noexcept {
        return method == ssl_method::dtls_server || method == ssl_method::dtls_client;
    }

    const x509_store& system_trust_store() {
        static const x509_store store = []() {
            x509_store loaded;
            static_cast<void>(loaded.load_default_paths());
            return loaded;
        }();
        return store;
    }

    bool load_crl_file_into(const path& crl_file, vector<crl>& crls, x509_store& trust_store) {
        file input;
        if (!input.open(crl_file, false, file_access::read)) {
            return false;
        }
        const string content = input.read_binary();
        if (content.empty()) {
            return false;
        }
        size_t loaded = 0;
        const string_view text(content.view());
        if (text.contains("-----BEGIN ")) {
            string_view cursor = text;
            while (!cursor.empty()) {
                const size_t previous = cursor.size();
                const optional<pem_block> block = pem_decode_next(cursor);
                if (block) {
                    if (block->label == "X509 CRL" || block->label == "CRL") {
                        const optional<crl> list = crl::parse(block->der.view());
                        if (list) {
                            trust_store.add_crl(*list);
                            crls.push_back(*list);
                            ++loaded;
                        }
                    }
                    continue;
                }
                if (cursor.size() >= previous) {
                    break;
                }
            }
        } else {
            const optional<crl> list =
                    crl::parse(const_byte_view(reinterpret_cast<const byte_t*>(content.data()), content.size()));
            if (list) {
                trust_store.add_crl(*list);
                crls.push_back(*list);
                ++loaded;
            }
        }
        return loaded != 0;
    }

    bool load_ocsp_response_file_into(const path& response_file, vector<ocsp_response>& responses,
                                      x509_store& trust_store) {
        file input;
        if (!input.open(response_file, false, file_access::read)) {
            return false;
        }
        const string content = input.read_binary();
        if (content.empty()) {
            return false;
        }
        size_t loaded = 0;
        const string_view text(content.view());
        const auto add = [&trust_store, &responses, &loaded](const ocsp_response& response) {
            trust_store.add_ocsp_response(response);
            responses.push_back(response);
            ++loaded;
        };
        if (text.contains("-----BEGIN ")) {
            string_view cursor = text;
            while (!cursor.empty()) {
                const size_t previous = cursor.size();
                const optional<pem_block> block = pem_decode_next(cursor);
                if (block) {
                    if (block->label == "OCSP RESPONSE") {
                        const optional<ocsp_response> response = ocsp_response::parse(block->der.view());
                        if (response) {
                            add(*response);
                        }
                    }
                    continue;
                }
                if (cursor.size() >= previous) {
                    break;
                }
            }
        } else {
            const optional<ocsp_response> response = ocsp_response::parse(
                    const_byte_view(reinterpret_cast<const byte_t*>(content.data()), content.size()));
            if (response) {
                add(*response);
            }
        }
        return loaded != 0;
    }

    optional<tls_cipher_suite> suite_from_legacy_name(string name) {
        name.lowercase();
        if (name == "ecdhe-rsa-aes128-gcm-sha256") {
            return tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256;
        }
        if (name == "ecdhe-rsa-aes256-gcm-sha384") {
            return tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384;
        }
        if (name == "ecdhe-ecdsa-aes128-gcm-sha256") {
            return tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256;
        }
        if (name == "ecdhe-ecdsa-aes256-gcm-sha384") {
            return tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384;
        }
        if (name == "ecdhe-rsa-chacha20-poly1305") {
            return tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256;
        }
        if (name == "ecdhe-ecdsa-chacha20-poly1305") {
            return tls_cipher_suite::tls_ecdhe_ecdsa_chacha20_poly1305_sha256;
        }
        return none;
    }

    void append_suites_from_list(const string& list, vector<tls_cipher_suite>& suites) {
        for (const string& item: list.split(':')) {
            string token = item.trim();
            if (token.empty()) {
                continue;
            }
            if (optional<tls_cipher_suite> named = cipher_suite_from_name(token.view())) {
                suites.push_back(*named);
                continue;
            }
            if (optional<tls_cipher_suite> mapped = suite_from_legacy_name(token)) {
                suites.push_back(*mapped);
            }
        }
    }

    void parse_certificate_material(const string& cert_pem, const string& key_pem, vector<x509_cert>& chain,
                                    private_key& key) {
        if (cert_pem.empty() || key_pem.empty()) {
            NEFORCE_THROW_EXCEPTION(value_exception("Certificate or key PEM data is empty"));
        }
        chain.clear();
        string_view cursor(cert_pem.view());
        while (!cursor.empty()) {
            const size_t previous = cursor.size();
            const optional<pem_block> block = pem_decode_next(cursor);
            if (!block) {
                if (cursor.size() >= previous) {
                    break;
                }
                continue;
            }
            if (block->label != "CERTIFICATE") {
                continue;
            }
            const optional<x509_cert> certificate = x509_cert::parse(block->der.view());
            if (!certificate) {
                continue;
            }
            chain.push_back(*certificate);
        }
        if (chain.empty()) {
            NEFORCE_THROW_EXCEPTION(ssl_exception("No certificate found in PEM data"));
        }
        optional<private_key> parsed_key = private_key::parse_pem(key_pem.view());
        if (!parsed_key) {
            NEFORCE_THROW_EXCEPTION(ssl_exception("Failed to parse PEM private key"));
        }
        key = move(*parsed_key);
    }
} // namespace


ssl_context::ssl_context(const ssl_method method) :
method_(method) {
    config_ = make_shared<tls_context_config>();
    config_->verify_peer = method == ssl_method::tls_client || method == ssl_method::dtls_client;
    config_->min_version = tls_version::tls_1_2;
    config_->max_version = is_dtls(method) ? tls_version::tls_1_2 : tls_version::tls_1_3;
    if (config_->verify_peer) {
        config_->trust_store = system_trust_store();
    }
    config_->trust_store.set_revocation_mode(x509_revocation_mode::require);
    config_->ticket_key.resize(32);
    for (size_t index = 0; index < config_->ticket_key.size(); ++index) {
        config_->ticket_key[index] = static_cast<byte_t>(secret::next_uint64() & 0xFFU);
    }
}

ssl_context::ssl_context(const ssl_method method, none_t /*none*/) :
method_(method) {}

ssl_context::~ssl_context() = default;

ssl_context::ssl_context(ssl_context&& other) noexcept :
config_(move(other.config_)),
method_(other.method_),
cert_loaded_(other.cert_loaded_) {
    other.method_ = ssl_method::tls_server;
    other.cert_loaded_ = false;
}

ssl_context& ssl_context::operator=(ssl_context&& other) noexcept {
    if (this != &other) {
        config_ = move(other.config_);
        method_ = other.method_;
        cert_loaded_ = other.cert_loaded_;
        other.method_ = ssl_method::tls_server;
        other.cert_loaded_ = false;
    }
    return *this;
}

ssl_context ssl_context::share() const {
    ssl_context copy(method_, none);
    copy.config_ = config_;
    copy.cert_loaded_ = cert_loaded_;
    return copy;
}

ssl_context ssl_context::clone() const { return share(); }

shared_ptr<ssl_context> ssl_context::clone_shared() const { return make_shared<ssl_context>(share()); }

bool ssl_context::load_certificate(const path& cert_file, const path& key_file) {
    return load_certificate(cert_file.str(), key_file.str());
}

bool ssl_context::load_certificate(const string& cert_file, const string& key_file) {
    file cert_input;
    if (!cert_input.open(path(cert_file), false, file_access::read)) {
        return false;
    }
    file key_input;
    if (!key_input.open(path(key_file), false, file_access::read)) {
        return false;
    }
    try {
        load_certificate_memory(cert_input.read_binary(), key_input.read_binary());
    } catch (...) {
        return false;
    }
    return true;
}

void ssl_context::load_certificate_memory(const string& cert_pem, const string& key_pem) {
    if (cert_pem.empty() || key_pem.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Certificate or key PEM data is empty"));
    }
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    vector<x509_cert> chain;
    private_key key;
    parse_certificate_material(cert_pem, key_pem, chain, key);
    config_->certificate_chain = move(chain);
    config_->certificate_key = move(key);
    cert_loaded_ = true;
}

bool ssl_context::add_certificate(const path& cert_file, const path& key_file) {
    return add_certificate(cert_file.str(), key_file.str());
}

bool ssl_context::add_certificate(const string& cert_file, const string& key_file) {
    file cert_input;
    if (!cert_input.open(path(cert_file), false, file_access::read)) {
        return false;
    }
    file key_input;
    if (!key_input.open(path(key_file), false, file_access::read)) {
        return false;
    }
    add_certificate_memory(cert_input.read_binary(), key_input.read_binary());
    return true;
}

void ssl_context::add_certificate_memory(const string& cert_pem, const string& key_pem) {
    if (cert_pem.empty() || key_pem.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Certificate or key PEM data is empty"));
    }
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    vector<x509_cert> chain;
    private_key key;
    parse_certificate_material(cert_pem, key_pem, chain, key);
    if (config_->certificate_chain.empty() || !config_->certificate_key.is_valid()) {
        config_->certificate_chain = move(chain);
        config_->certificate_key = move(key);
        cert_loaded_ = true;
        return;
    }
    tls_context_config::credential entry;
    entry.certificate_chain = move(chain);
    entry.certificate_key = move(key);
    config_->additional_certificates.push_back(move(entry));
}

bool ssl_context::load_verify_locations(const path& ca_file, const path& ca_path) {
    if (!config_) {
        return false;
    }
    bool loaded = false;
    if (!ca_file.empty()) {
        loaded = config_->trust_store.load_file(ca_file) || loaded;
    }
    if (!ca_path.empty()) {
        loaded = config_->trust_store.load_directory(ca_path) || loaded;
    }
    return loaded;
}

void ssl_context::set_options(const ssl_option options) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    if ((options & ~known_ssl_option_bits) != ssl_option::none) {
        NEFORCE_THROW_EXCEPTION(value_exception("Unknown SSL option bits"));
    }
    const bool disable_12 = (options & ssl_option::no_tls_1_2) != ssl_option::none;
    const bool disable_13 = (options & ssl_option::no_tls_1_3) != ssl_option::none;
    tls_version min_version = config_->min_version;
    tls_version max_version = config_->max_version;

    if (disable_12 && min_version == tls_version::tls_1_2) {
        min_version = tls_version::tls_1_3;
    }
    if (disable_13 && max_version == tls_version::tls_1_3) {
        max_version = tls_version::tls_1_2;
    }
    if (static_cast<uint16_t>(min_version) > static_cast<uint16_t>(max_version)) {
        NEFORCE_THROW_EXCEPTION(value_exception("All supported TLS versions are disabled"));
    }

    config_->min_version = min_version;
    config_->max_version = max_version;
}

void ssl_context::set_verify_mode(const ssl_verify mode) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    if ((mode & ~known_ssl_verify_bits) != ssl_verify::none) {
        NEFORCE_THROW_EXCEPTION(value_exception("Unknown SSL verify mode bits"));
    }
    if ((mode & ssl_verify::post_handshake) != ssl_verify::none) {
        NEFORCE_THROW_EXCEPTION(value_exception("Post-handshake authentication is not supported"));
    }
    config_->verify_peer = (mode & ssl_verify::peer) != ssl_verify::none;
    if ((mode & ssl_verify::fail_if_no_peer_cert) != ssl_verify::none) {
        config_->require_client_certificate = true;
        config_->verify_peer = true;
    }
}

void ssl_context::require_client_certificate() {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    config_->require_client_certificate = true;
    config_->verify_peer = true;
}

void ssl_context::set_cipher_list(const string& ciphers) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    vector<tls_cipher_suite> suites;
    append_suites_from_list(ciphers, suites);
    if (!suites.empty()) {
        config_->suites = move(suites);
    }
}

void ssl_context::set_ciphersuites(const string& ciphersuites) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    vector<tls_cipher_suite> suites;
    append_suites_from_list(ciphersuites, suites);
    if (!suites.empty()) {
        config_->suites = move(suites);
    }
}

void ssl_context::set_ocsp_stapling_responses(const vector<byte_vector>& responses) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    vector<byte_vector> validated;
    validated.reserve(responses.size());
    for (size_t index = 0; index < responses.size(); ++index) {
        const byte_vector& response = responses[index];
        if (response.empty()) {
            validated.push_back(byte_vector());
            continue;
        }
        if (response.size() > max_ocsp_stapling_response_size) {
            NEFORCE_THROW_EXCEPTION(value_exception("OCSP stapling response is too large"));
        }
        const optional<ocsp_response> parsed = ocsp_response::parse(const_byte_view(response.data(), response.size()));
        if (!parsed) {
            NEFORCE_THROW_EXCEPTION(value_exception("Invalid OCSP stapling response"));
        }
        if (!config_->certificate_chain.empty()) {
            if (index >= config_->certificate_chain.size()) {
                NEFORCE_THROW_EXCEPTION(value_exception("OCSP stapling response does not match the certificate chain"));
            }
            bool revoked = false;
            if (!inner::validate_ocsp_response_for_certificate(*parsed, config_->certificate_chain[index],
                                                               config_->certificate_chain, config_->trust_store,
                                                               system_clock::now(), revoked)) {
                NEFORCE_THROW_EXCEPTION(value_exception(
                        "OCSP stapling response does not match the configured certificate or is not currently valid"));
            }
        }
        validated.push_back(response);
    }
    config_->ocsp_responses = move(validated);
}

void ssl_context::set_ocsp_response(const const_byte_view der) {
    vector<byte_vector> responses;
    if (!der.empty()) {
        responses.push_back(byte_vector(der.data(), der.size()));
    }
    set_ocsp_stapling_responses(responses);
}

void ssl_context::enable_ocsp_stapling(const bool enable) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    config_->ocsp_stapling = enable;
    if (!enable) {
        config_->require_ocsp_stapling = false;
    }
}

void ssl_context::require_ocsp_stapling(const bool require) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    if (is_dtls(method_)) {
        NEFORCE_THROW_EXCEPTION(value_exception("OCSP stapling is not supported for DTLS"));
    }
    if (require) {
        config_->ocsp_stapling = true;
    }
    config_->require_ocsp_stapling = require;
}

void ssl_context::set_revocation_policy(const ssl_revocation_policy policy) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    if (policy != ssl_revocation_policy::best_effort && policy != ssl_revocation_policy::strict &&
        policy != ssl_revocation_policy::required) {
        NEFORCE_THROW_EXCEPTION(value_exception("Unsupported revocation policy"));
    }
    config_->revocation_policy = policy;
    if (policy == ssl_revocation_policy::best_effort) {
        config_->trust_store.set_revocation_mode(x509_revocation_mode::best_effort);
    } else if (policy == ssl_revocation_policy::strict) {
        config_->trust_store.set_revocation_mode(x509_revocation_mode::strict);
    } else {
        config_->trust_store.set_revocation_mode(x509_revocation_mode::require);
    }
}

ssl_revocation_policy ssl_context::revocation_policy() const noexcept {
    return config_ ? config_->revocation_policy : ssl_revocation_policy::required;
}

bool ssl_context::load_crl_file(const path& crl_file) {
    if (!config_) {
        return false;
    }
    return load_crl_file_into(crl_file, config_->crls, config_->trust_store);
}

bool ssl_context::load_ocsp_response_file(const path& response_file) {
    if (!config_) {
        return false;
    }
    return load_ocsp_response_file_into(response_file, config_->trust_store_ocsp_responses, config_->trust_store);
}

bool ssl_context::load_crl_data(const const_byte_view der) {
    if (!config_ || der.empty()) {
        return false;
    }
    const optional<crl> list = crl::parse(der);
    if (!list) {
        return false;
    }
    config_->trust_store.add_crl(*list);
    config_->crls.push_back(*list);
    return true;
}

bool ssl_context::load_ocsp_response_data(const const_byte_view der) {
    if (!config_ || der.empty()) {
        return false;
    }
    const optional<ocsp_response> response = ocsp_response::parse(der);
    if (!response) {
        return false;
    }
    config_->trust_store.add_ocsp_response(*response);
    config_->trust_store_ocsp_responses.push_back(*response);
    return true;
}

size_t ssl_context::crl_count() const noexcept { return config_ ? config_->crls.size() : 0; }

size_t ssl_context::ocsp_response_count() const noexcept {
    return config_ ? config_->trust_store_ocsp_responses.size() : 0;
}

void ssl_context::set_groups(const vector<string>& groups) {
    if (groups.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Group list is empty"));
    }
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    vector<string> normalized;
    bool has_x25519 = false;
    for (const string& group: groups) {
        string name = group;
        name.lowercase();
        if (name == "x25519") {
            has_x25519 = true;
        } else if (name != "p-256" && name != "secp256r1" && name != "p-384" && name != "secp384r1" &&
                   name != "p-521" && name != "secp521r1") {
            NEFORCE_THROW_EXCEPTION(value_exception("Unsupported key exchange group"));
        }
        normalized.push_back(move(name));
    }
    if (!has_x25519) {
        NEFORCE_THROW_EXCEPTION(value_exception("No supported key exchange group is enabled"));
    }
    config_->groups = move(normalized);
}

void ssl_context::set_default_options() {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    config_->min_version = tls_version::tls_1_2;
    config_->max_version = is_dtls(method_) ? tls_version::tls_1_2 : tls_version::tls_1_3;
    config_->suites.clear();
}

void ssl_context::set_session_cache_size(byte_size size) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    config_->session_cache_size = size > 0 ? size : byte_size{1};
}

void ssl_context::set_early_data_replay_capacity(const size_t capacity) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    config_->early_data_replay_capacity = capacity;
}

size_t ssl_context::early_data_replay_capacity() const noexcept {
    return config_ ? config_->early_data_replay_capacity : 0;
}

void ssl_context::enable_early_data(const bool enable) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    config_->early_data_enabled = enable;
}

bool ssl_context::early_data_enabled() const noexcept { return config_ ? config_->early_data_enabled : false; }

void ssl_context::enable_session_reuse(bool enable) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    config_->session_reuse = enable;
    if (!enable) {
        config_->tls12_short_connection_acceleration = false;
    }
}

void ssl_context::enable_tls12_short_connection_acceleration(bool enable) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    if (!enable) {
        config_->tls12_short_connection_acceleration = false;
        return;
    }
    if (is_dtls(method_)) {
        NEFORCE_THROW_EXCEPTION(value_exception("TLS 1.2 short connection acceleration is only supported for TLS"));
    }
    constexpr auto tls12 = static_cast<uint16_t>(tls_version::tls_1_2);
    if (static_cast<uint16_t>(config_->min_version) > tls12 || static_cast<uint16_t>(config_->max_version) < tls12) {
        NEFORCE_THROW_EXCEPTION(value_exception("TLS 1.2 is not enabled in the current version range"));
    }
    if (!config_->session_reuse) {
        NEFORCE_THROW_EXCEPTION(value_exception("TLS 1.2 short connection acceleration requires session reuse"));
    }
    config_->tls12_short_connection_acceleration = true;
}

void ssl_context::set_timeout(const seconds timeout) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    if (timeout.count() <= 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("Session timeout must be positive"));
    }
    config_->session_timeout = timeout;
}

void ssl_context::set_alpn_protos(const vector<string>& protocols) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    for (const string& protocol: protocols) {
        if (protocol.empty() || protocol.size() > 255) {
            NEFORCE_THROW_EXCEPTION(value_exception("Invalid ALPN protocol length"));
        }
    }
    config_->alpn = protocols;
}

void ssl_context::set_min_version(const tls_version version) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    if (version != tls_version::tls_1_2 && version != tls_version::tls_1_3) {
        NEFORCE_THROW_EXCEPTION(value_exception("Unsupported TLS version"));
    }
    if (is_dtls(method_)) {
        if (static_cast<uint16_t>(version) > static_cast<uint16_t>(config_->max_version)) {
            NEFORCE_THROW_EXCEPTION(value_exception("Minimum DTLS version is greater than the maximum version"));
        }
        config_->min_version = version;
        return;
    }
    if (static_cast<uint16_t>(version) > static_cast<uint16_t>(config_->max_version)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Minimum TLS version is greater than the maximum version"));
    }
    config_->min_version = version;
}

void ssl_context::set_max_version(const tls_version version) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    if (version != tls_version::tls_1_2 && version != tls_version::tls_1_3) {
        NEFORCE_THROW_EXCEPTION(value_exception("Unsupported TLS version"));
    }
    if (is_dtls(method_)) {
        if (static_cast<uint16_t>(version) < static_cast<uint16_t>(config_->min_version)) {
            NEFORCE_THROW_EXCEPTION(value_exception("Maximum DTLS version is less than the minimum version"));
        }
        config_->max_version = version;
        return;
    }
    if (static_cast<uint16_t>(version) < static_cast<uint16_t>(config_->min_version)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Maximum TLS version is less than the minimum version"));
    }
    config_->max_version = version;
}

void ssl_context::set_verify_depth(const size_t depth) {
    if (!config_) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is not initialized"));
    }
    if (depth > static_cast<size_t>(0x7FFFFFFF)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Certificate verification depth is too large"));
    }
    config_->verify_depth = depth;
}


tls_version ssl_context::min_version() const noexcept { return config_ ? config_->min_version : tls_version::tls_1_2; }

tls_version ssl_context::max_version() const noexcept { return config_ ? config_->max_version : tls_version::tls_1_2; }

void* ssl_context::native_handle() const noexcept { return config_.get(); }

ssl_context::operator bool() const noexcept { return config_ != nullptr; }

bool ssl_context::is_valid() const noexcept { return config_ != nullptr; }

bool ssl_context::has_certificate() const noexcept {
    return config_ != nullptr && ((!config_->certificate_chain.empty() && config_->certificate_key.is_valid()) ||
                                  !config_->additional_certificates.empty());
}

size_t ssl_context::trust_store_size() const noexcept { return config_ ? config_->trust_store.size() : 0; }

void ssl_context::reset(void* ctx) noexcept {
    if (ctx == nullptr) {
        config_.reset();
    }
}

NEFORCE_END_NAMESPACE__
