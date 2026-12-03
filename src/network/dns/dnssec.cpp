#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/container/map.hpp>
#include <NeForce/core/encoding/base32.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/dns/dnssec.hpp>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#include <openssl/params.h>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

namespace {
    constexpr int64_t dnssec_clock_skew = 300;

    int64_t current_unix_seconds() noexcept { return system_clock::now().since_epoch().to_sec().count(); }

    bool read_u16(const byte_vector& data, const size_t offset, uint16_t& value) noexcept {
        if (offset > data.size() || data.size() - offset < 2) {
            return false;
        }
        value = static_cast<uint16_t>((static_cast<uint16_t>(data[offset]) << 8) | data[offset + 1]);
        return true;
    }

    bool read_u32(const byte_vector& data, const size_t offset, uint32_t& value) noexcept {
        if (offset > data.size() || data.size() - offset < 4) {
            return false;
        }
        value = (static_cast<uint32_t>(data[offset]) << 24) | (static_cast<uint32_t>(data[offset + 1]) << 16) |
                (static_cast<uint32_t>(data[offset + 2]) << 8) | static_cast<uint32_t>(data[offset + 3]);
        return true;
    }

    void append_u16(byte_vector& data, const uint16_t value) {
        data.push_back(static_cast<byte_t>((value >> 8) & 0xFF));
        data.push_back(static_cast<byte_t>(value & 0xFF));
    }

    void append_u32(byte_vector& data, const uint32_t value) {
        data.push_back(static_cast<byte_t>((value >> 24) & 0xFF));
        data.push_back(static_cast<byte_t>((value >> 16) & 0xFF));
        data.push_back(static_cast<byte_t>((value >> 8) & 0xFF));
        data.push_back(static_cast<byte_t>(value & 0xFF));
    }

    string normalize_name(const string_view name) {
        size_t end = name.size();
        while (end > 0 && name[end - 1] == '.') {
            --end;
        }
        string result(name.substr(0, end));
        for (char& chr: result) {
            if (chr >= 'A' && chr <= 'Z') {
                chr = static_cast<char>(chr - 'A' + 'a');
            }
        }
        return result;
    }

    size_t label_count(const string_view name) noexcept {
        if (name.empty()) {
            return 0;
        }
        size_t count = 1;
        for (size_t i = 0; i < name.size(); ++i) {
            if (name[i] == '.') {
                ++count;
            }
        }
        return count;
    }

    string last_labels(const string& name, const size_t count) {
        if (count == 0) {
            return {};
        }
        size_t pos = name.size();
        size_t remaining = count;
        while (remaining > 0) {
            const size_t dot = name.rfind('.', pos == 0 ? 0 : pos - 1);
            if (dot == string::npos) {
                return name;
            }
            pos = dot;
            --remaining;
        }
        return name.substr(pos + 1);
    }

    bool is_subdomain(const string_view child, const string_view parent) {
        if (parent.empty()) {
            return true;
        }
        if (child.size() < parent.size()) {
            return false;
        }
        if (child.compare(parent) == 0) {
            return true;
        }
        const size_t offset = child.size() - parent.size();
        if (child.substr(offset).compare(parent) != 0) {
            return false;
        }
        return offset > 0 && child[offset - 1] == '.';
    }

    bool append_name(byte_vector& data, const string_view name) {
        if (name.empty()) {
            data.push_back(0);
            return true;
        }
        size_t start = 0;
        for (;;) {
            const size_t dot = name.find('.', start);
            const size_t end = dot == string_view::npos ? name.size() : dot;
            if (end == start || end - start > 63) {
                return false;
            }
            data.push_back(static_cast<byte_t>(end - start));
            for (size_t i = start; i < end; ++i) {
                char chr = name[i];
                if (chr >= 'A' && chr <= 'Z') {
                    chr = static_cast<char>(chr - 'A' + 'a');
                }
                data.push_back(static_cast<byte_t>(chr));
            }
            if (dot == string_view::npos) {
                break;
            }
            start = dot + 1;
        }
        data.push_back(0);
        return true;
    }

    vector<string_view> split_fields(const string_view text) {
        vector<string_view> fields;
        size_t pos = 0;
        while (pos < text.size()) {
            while (pos < text.size() && is_space(text[pos])) {
                ++pos;
            }
            const size_t start = pos;
            while (pos < text.size() && !is_space(text[pos])) {
                ++pos;
            }
            if (pos > start) {
                fields.push_back(text.substr(start, pos - start));
            }
        }
        return fields;
    }

    bool parse_uint(const string_view text, const uint64_t maximum, uint64_t& value) noexcept {
        if (text.empty()) {
            return false;
        }
        uint64_t result = 0;
        for (size_t i = 0; i < text.size(); ++i) {
            const char chr = text[i];
            if (chr < '0' || chr > '9') {
                return false;
            }
            result = result * 10 + static_cast<uint64_t>(chr - '0');
            if (result > maximum) {
                return false;
            }
        }
        value = result;
        return true;
    }

    int hex_value(const char chr) noexcept {
        if (chr >= '0' && chr <= '9') {
            return chr - '0';
        }
        if (chr >= 'a' && chr <= 'f') {
            return chr - 'a' + 10;
        }
        if (chr >= 'A' && chr <= 'F') {
            return chr - 'A' + 10;
        }
        return -1;
    }

    bool hex_decode(const string_view text, byte_vector& output) {
        if (text.empty() || text.size() % 2 != 0) {
            return false;
        }
        byte_vector decoded;
        decoded.reserve(text.size() / 2);
        for (size_t i = 0; i < text.size(); i += 2) {
            const int high = hex_value(text[i]);
            const int low = hex_value(text[i + 1]);
            if (high < 0 || low < 0) {
                return false;
            }
            decoded.push_back(static_cast<byte_t>((high << 4) | low));
        }
        output = move(decoded);
        return true;
    }

    bool byte_vector_to_wire(const string& raw, byte_vector& output) {
        output.assign(reinterpret_cast<const byte_t*>(raw.data()),
                      reinterpret_cast<const byte_t*>(raw.data()) + raw.size());
        return true;
    }

    bool parse_name_from_wire(const byte_vector& data, const size_t offset, string& name, size_t& next) {
        size_t pos = offset;
        name.clear();
        for (;;) {
            if (pos >= data.size()) {
                return false;
            }
            const uint8_t length = data[pos++];
            if ((length & 0xC0) != 0) {
                return false;
            }
            if (length == 0) {
                next = pos;
                return true;
            }
            if (pos + length > data.size()) {
                return false;
            }
            if (!name.empty()) {
                name += '.';
            }
            name.append(reinterpret_cast<const char*>(&data[pos]), length);
            pos += length;
        }
    }

    uint16_t compute_key_tag(const byte_vector& rdata) noexcept {
        uint64_t accumulator = 0;
        for (size_t i = 0; i < rdata.size(); ++i) {
            accumulator += (i & 1) == 0 ? (static_cast<uint64_t>(rdata[i]) << 8) : static_cast<uint64_t>(rdata[i]);
        }
        accumulator += (accumulator >> 16) & 0xFFFF;
        return static_cast<uint16_t>(accumulator & 0xFFFF);
    }

    bool rdata_less(const byte_vector& lhs, const byte_vector& rhs) noexcept {
        const size_t common = lhs.size() < rhs.size() ? lhs.size() : rhs.size();
        for (size_t i = 0; i < common; ++i) {
            if (lhs[i] != rhs[i]) {
                return lhs[i] < rhs[i];
            }
        }
        return lhs.size() < rhs.size();
    }

    const ::EVP_MD* digest_md(const uint8_t digest_type) noexcept {
        switch (digest_type) {
            case 1:
                return ::EVP_sha1();
            case 2:
                return ::EVP_sha256();
            case 4:
                return ::EVP_sha384();
            default:
                return nullptr;
        }
    }

    const ::EVP_MD* signature_md(const uint8_t algorithm) noexcept {
        switch (algorithm) {
            case 5:
            case 7:
                return ::EVP_sha1();
            case 8:
            case 13:
                return ::EVP_sha256();
            case 10:
                return ::EVP_sha512();
            case 14:
                return ::EVP_sha384();
            default:
                return nullptr;
        }
    }

    struct pkey_deleter {
        void operator()(::EVP_PKEY* pointer) const noexcept { ::EVP_PKEY_free(pointer); }
    };

    struct pkey_ctx_deleter {
        void operator()(::EVP_PKEY_CTX* pointer) const noexcept { ::EVP_PKEY_CTX_free(pointer); }
    };

    struct md_ctx_deleter {
        void operator()(::EVP_MD_CTX* pointer) const noexcept { ::EVP_MD_CTX_free(pointer); }
    };

    struct param_bld_deleter {
        void operator()(::OSSL_PARAM_BLD* pointer) const noexcept { ::OSSL_PARAM_BLD_free(pointer); }
    };

    struct params_deleter {
        void operator()(::OSSL_PARAM* pointer) const noexcept { ::OSSL_PARAM_free(pointer); }
    };

    struct bn_deleter {
        void operator()(::BIGNUM* pointer) const noexcept { ::BN_free(pointer); }
    };

    struct ecdsa_sig_deleter {
        void operator()(::ECDSA_SIG* pointer) const noexcept { ::ECDSA_SIG_free(pointer); }
    };

    bool set_error(string* error, const string& message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    }

    bool digest_verify(::EVP_PKEY* pkey, const ::EVP_MD* md, const byte_vector& signature, const byte_vector& data) {
        unique_ptr<::EVP_MD_CTX, md_ctx_deleter> context(::EVP_MD_CTX_new());
        if (!context) {
            return false;
        }
        if (::EVP_DigestVerifyInit(context.get(), nullptr, md, nullptr, pkey) != 1) {
            return false;
        }
        return ::EVP_DigestVerify(context.get(), signature.data(), signature.size(), data.data(), data.size()) == 1;
    }

    bool verify_rsa(const byte_vector& public_key, const ::EVP_MD* md, const byte_vector& signature,
                    const byte_vector& data, string* error) {
        if (public_key.size() < 3) {
            return set_error(error, "RSA public key is too short");
        }
        size_t offset = 0;
        size_t exponent_length = public_key[offset++];
        if (exponent_length == 0) {
            if (offset + 2 > public_key.size()) {
                return set_error(error, "truncated RSA exponent length");
            }
            exponent_length = (static_cast<size_t>(public_key[offset]) << 8) | public_key[offset + 1];
            offset += 2;
        }
        if (exponent_length == 0 || offset + exponent_length >= public_key.size()) {
            return set_error(error, "invalid RSA public key layout");
        }
        const size_t modulus_offset = offset + exponent_length;
        unique_ptr<::BIGNUM, bn_deleter> exponent(
                ::BN_bin2bn(public_key.data() + offset, static_cast<int>(exponent_length), nullptr));
        unique_ptr<::BIGNUM, bn_deleter> modulus(::BN_bin2bn(
                public_key.data() + modulus_offset, static_cast<int>(public_key.size() - modulus_offset), nullptr));
        if (!exponent || !modulus) {
            return set_error(error, "failed to decode RSA public key");
        }

        unique_ptr<::EVP_PKEY_CTX, pkey_ctx_deleter> context(::EVP_PKEY_CTX_new_from_name(nullptr, "RSA", nullptr));
        unique_ptr<::OSSL_PARAM_BLD, param_bld_deleter> builder(::OSSL_PARAM_BLD_new());
        if (!context || !builder) {
            return set_error(error, "failed to create RSA key context");
        }
        if (::OSSL_PARAM_BLD_push_BN(builder.get(), OSSL_PKEY_PARAM_RSA_N, modulus.get()) != 1 ||
            ::OSSL_PARAM_BLD_push_BN(builder.get(), OSSL_PKEY_PARAM_RSA_E, exponent.get()) != 1) {
            return set_error(error, "failed to build RSA key parameters");
        }
        unique_ptr<::OSSL_PARAM, params_deleter> params(::OSSL_PARAM_BLD_to_param(builder.get()));
        if (!params || ::EVP_PKEY_fromdata_init(context.get()) != 1) {
            return set_error(error, "failed to initialize RSA public key import");
        }
        ::EVP_PKEY* raw_key = nullptr;
        if (::EVP_PKEY_fromdata(context.get(), &raw_key, EVP_PKEY_PUBLIC_KEY, params.get()) != 1 ||
            raw_key == nullptr) {
            return set_error(error, "failed to import RSA public key");
        }
        unique_ptr<::EVP_PKEY, pkey_deleter> pkey(raw_key);
        if (!digest_verify(pkey.get(), md, signature, data)) {
            return set_error(error, "RSA signature verification failed");
        }
        return true;
    }

    bool verify_ecdsa(const byte_vector& public_key, const char* group, const size_t field_size, const EVP_MD* md,
                      const byte_vector& signature, const byte_vector& data, string* error) {
        if (public_key.size() != field_size * 2) {
            return set_error(error, "invalid ECDSA public key length");
        }
        if (signature.size() != field_size * 2) {
            return set_error(error, "invalid ECDSA signature length");
        }

        byte_vector point;
        point.reserve(public_key.size() + 1);
        point.push_back(0x04);
        point.insert(point.end(), public_key.begin(), public_key.end());

        unique_ptr<::EVP_PKEY_CTX, pkey_ctx_deleter> context(::EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr));
        unique_ptr<::OSSL_PARAM_BLD, param_bld_deleter> builder(::OSSL_PARAM_BLD_new());
        if (!context || !builder) {
            return set_error(error, "failed to create EC key context");
        }
        if (::OSSL_PARAM_BLD_push_utf8_string(builder.get(), OSSL_PKEY_PARAM_GROUP_NAME, group, 0) != 1 ||
            ::OSSL_PARAM_BLD_push_octet_string(builder.get(), OSSL_PKEY_PARAM_PUB_KEY, point.data(), point.size()) !=
                    1) {
            return set_error(error, "failed to build EC key parameters");
        }
        unique_ptr<::OSSL_PARAM, params_deleter> params(::OSSL_PARAM_BLD_to_param(builder.get()));
        if (!params || ::EVP_PKEY_fromdata_init(context.get()) != 1) {
            return set_error(error, "failed to initialize EC public key import");
        }
        ::EVP_PKEY* raw_key = nullptr;
        if (::EVP_PKEY_fromdata(context.get(), &raw_key, EVP_PKEY_PUBLIC_KEY, params.get()) != 1 ||
            raw_key == nullptr) {
            return set_error(error, "failed to import EC public key");
        }

        unique_ptr<::EVP_PKEY, pkey_deleter> pkey(raw_key);
        unique_ptr<::ECDSA_SIG, ecdsa_sig_deleter> ecdsa(::ECDSA_SIG_new());
        if (!ecdsa) {
            return set_error(error, "failed to allocate ECDSA signature");
        }
        ::BIGNUM* r = ::BN_bin2bn(signature.data(), static_cast<int>(field_size), nullptr);
        ::BIGNUM* s = ::BN_bin2bn(signature.data() + field_size, static_cast<int>(field_size), nullptr);
        if (r == nullptr || s == nullptr) {
            ::BN_free(r);
            ::BN_free(s);
            return set_error(error, "failed to decode ECDSA signature");
        }
        if (::ECDSA_SIG_set0(ecdsa.get(), r, s) != 1) {
            ::BN_free(r);
            ::BN_free(s);
            return set_error(error, "failed to convert ECDSA signature");
        }
        const int der_length = ::i2d_ECDSA_SIG(ecdsa.get(), nullptr);
        if (der_length <= 0) {
            return set_error(error, "failed to encode ECDSA signature");
        }
        byte_vector der(static_cast<size_t>(der_length));
        unsigned char* cursor = der.data();
        if (::i2d_ECDSA_SIG(ecdsa.get(), &cursor) != der_length) {
            return set_error(error, "failed to encode ECDSA signature");
        }
        if (!digest_verify(pkey.get(), md, der, data)) {
            return set_error(error, "ECDSA signature verification failed");
        }
        return true;
    }

    bool verify_ed25519(const byte_vector& public_key, const byte_vector& signature, const byte_vector& data,
                        string* error) {
        if (public_key.size() != 32) {
            return set_error(error, "invalid Ed25519 public key length");
        }
        if (signature.size() != 64) {
            return set_error(error, "invalid Ed25519 signature length");
        }
        unique_ptr<::EVP_PKEY_CTX, pkey_ctx_deleter> context(::EVP_PKEY_CTX_new_from_name(nullptr, "ED25519", nullptr));
        unique_ptr<::OSSL_PARAM_BLD, param_bld_deleter> builder(::OSSL_PARAM_BLD_new());
        if (!context || !builder) {
            return set_error(error, "failed to create Ed25519 key context");
        }
        if (::OSSL_PARAM_BLD_push_octet_string(builder.get(), OSSL_PKEY_PARAM_PUB_KEY, public_key.data(),
                                               public_key.size()) != 1) {
            return set_error(error, "failed to build Ed25519 key parameters");
        }
        unique_ptr<::OSSL_PARAM, params_deleter> params(::OSSL_PARAM_BLD_to_param(builder.get()));
        if (!params || ::EVP_PKEY_fromdata_init(context.get()) != 1) {
            return set_error(error, "failed to initialize Ed25519 public key import");
        }
        ::EVP_PKEY* raw_key = nullptr;
        if (::EVP_PKEY_fromdata(context.get(), &raw_key, EVP_PKEY_PUBLIC_KEY, params.get()) != 1 ||
            raw_key == nullptr) {
            return set_error(error, "failed to import Ed25519 public key");
        }
        unique_ptr<::EVP_PKEY, pkey_deleter> pkey(raw_key);
        if (!digest_verify(pkey.get(), nullptr, signature, data)) {
            return set_error(error, "Ed25519 signature verification failed");
        }
        return true;
    }

    bool verify_ed448(const byte_vector& public_key, const byte_vector& signature, const byte_vector& data,
                      string* error) {
        if (public_key.size() != 57) {
            return set_error(error, "invalid Ed448 public key length");
        }
        if (signature.size() != 114) {
            return set_error(error, "invalid Ed448 signature length");
        }
        unique_ptr<::EVP_PKEY, pkey_deleter> pkey(
                ::EVP_PKEY_new_raw_public_key_ex(nullptr, "ED448", nullptr, public_key.data(), public_key.size()));
        if (!pkey) {
            return set_error(error, "failed to import Ed448 public key");
        }
        if (!digest_verify(pkey.get(), nullptr, signature, data)) {
            return set_error(error, "Ed448 signature verification failed");
        }
        return true;
    }

    bool verify_signature(const uint8_t algorithm, const byte_vector& public_key, const byte_vector& signature,
                          const byte_vector& data, string* error) {
        switch (algorithm) {
            case 5:
            case 7:
            case 8:
            case 10:
                return verify_rsa(public_key, signature_md(algorithm), signature, data, error);
            case 13:
                return verify_ecdsa(public_key, "prime256v1", 32, EVP_sha256(), signature, data, error);
            case 14:
                return verify_ecdsa(public_key, "secp384r1", 48, EVP_sha384(), signature, data, error);
            case 15:
                return verify_ed25519(public_key, signature, data, error);
            case 16:
                return verify_ed448(public_key, signature, data, error);
            default:
                return set_error(error, "unsupported DNSSEC algorithm");
        }
    }

    bool parse_dnskey_rdata(const byte_vector& rdata, dnssec_dnskey& key, byte_vector& wire) {
        if (rdata.size() < 5) {
            return false;
        }
        uint16_t flags = 0;
        if (!read_u16(rdata, 0, flags)) {
            return false;
        }
        if (rdata[2] != 3) {
            return false;
        }
        key.flags = flags;
        key.protocol = rdata[2];
        key.algorithm = rdata[3];
        key.public_key.assign(rdata.begin() + 4, rdata.end());
        if (key.public_key.empty()) {
            return false;
        }
        wire = rdata;
        key.key_tag = compute_key_tag(wire);
        return true;
    }

    bool parse_dnskey_impl(const dns_record& record, dnssec_dnskey& key, byte_vector& wire) {
        if (!record.rdata.empty()) {
            return parse_dnskey_rdata(record.rdata, key, wire);
        }
        const auto fields = split_fields(record.data.view());
        if (fields.size() < 4) {
            return false;
        }
        uint64_t flags = 0;
        uint64_t protocol = 0;
        uint64_t algorithm = 0;
        if (!parse_uint(fields[0], 0xFFFF, flags) || !parse_uint(fields[1], 0xFF, protocol) ||
            !parse_uint(fields[2], 0xFF, algorithm)) {
            return false;
        }
        byte_vector public_key;
        try {
            string decoded = base64_decode(fields[3]);
            byte_vector_to_wire(decoded, public_key);
        } catch (...) {
            return false;
        }
        if (public_key.empty()) {
            return false;
        }
        byte_vector rdata;
        append_u16(rdata, static_cast<uint16_t>(flags));
        rdata.push_back(static_cast<byte_t>(protocol));
        rdata.push_back(static_cast<byte_t>(algorithm));
        rdata.insert(rdata.end(), public_key.begin(), public_key.end());
        dnssec_dnskey parsed;
        byte_vector built;
        if (!parse_dnskey_rdata(rdata, parsed, built)) {
            return false;
        }
        key = move(parsed);
        wire = move(built);
        return true;
    }

    bool parse_ds_rdata(const byte_vector& rdata, dnssec_ds& ds, byte_vector& wire) {
        if (rdata.size() < 5) {
            return false;
        }
        uint16_t key_tag_value = 0;
        if (!read_u16(rdata, 0, key_tag_value)) {
            return false;
        }
        ds.key_tag = key_tag_value;
        ds.algorithm = rdata[2];
        ds.digest_type = rdata[3];
        ds.digest.assign(rdata.begin() + 4, rdata.end());
        if (ds.digest.empty()) {
            return false;
        }
        wire = rdata;
        return true;
    }

    bool parse_ds_impl(const dns_record& record, dnssec_ds& ds, byte_vector& wire) {
        if (!record.rdata.empty()) {
            return parse_ds_rdata(record.rdata, ds, wire);
        }
        const auto fields = split_fields(record.data.view());
        if (fields.size() < 4) {
            return false;
        }
        uint64_t key_tag_value = 0;
        uint64_t algorithm = 0;
        uint64_t digest_type = 0;
        if (!parse_uint(fields[0], 0xFFFF, key_tag_value) || !parse_uint(fields[1], 0xFF, algorithm) ||
            !parse_uint(fields[2], 0xFF, digest_type)) {
            return false;
        }
        byte_vector digest;
        if (!hex_decode(fields[3], digest)) {
            return false;
        }
        byte_vector rdata;
        append_u16(rdata, static_cast<uint16_t>(key_tag_value));
        rdata.push_back(static_cast<byte_t>(algorithm));
        rdata.push_back(static_cast<byte_t>(digest_type));
        rdata.insert(rdata.end(), digest.begin(), digest.end());
        dnssec_ds parsed;
        byte_vector built;
        if (!parse_ds_rdata(rdata, parsed, built)) {
            return false;
        }
        ds = move(parsed);
        wire = move(built);
        return true;
    }

    bool parse_rrsig_rdata(const byte_vector& rdata, dnssec_rrsig& sig) {
        if (rdata.size() < 20) {
            return false;
        }
        uint16_t type_covered = 0;
        uint32_t original_ttl = 0;
        uint32_t expiration = 0;
        uint32_t inception = 0;
        uint16_t key_tag_value = 0;
        if (!read_u16(rdata, 0, type_covered) || !read_u32(rdata, 4, original_ttl) || !read_u32(rdata, 8, expiration) ||
            !read_u32(rdata, 12, inception) || !read_u16(rdata, 16, key_tag_value)) {
            return false;
        }
        sig.type_covered = type_covered;
        sig.algorithm = rdata[2];
        sig.labels = rdata[3];
        sig.original_ttl = timestamp{original_ttl};
        sig.expiration = timestamp{expiration};
        sig.inception = timestamp{inception};
        sig.key_tag = key_tag_value;

        size_t next = 0;
        string signer;
        if (!parse_name_from_wire(rdata, 18, signer, next)) {
            return false;
        }
        if (next >= rdata.size()) {
            return false;
        }
        sig.signer = normalize_name(signer.view());
        sig.signature.assign(rdata.begin() + static_cast<ptrdiff_t>(next), rdata.end());
        return !sig.signature.empty();
    }

    bool parse_rrsig_impl(const dns_record& record, dnssec_rrsig& sig) {
        if (!record.rdata.empty()) {
            return parse_rrsig_rdata(record.rdata, sig);
        }
        const auto fields = split_fields(record.data.view());
        if (fields.size() < 8) {
            return false;
        }
        uint64_t type_covered = 0;
        uint64_t algorithm = 0;
        uint64_t labels = 0;
        uint64_t original_ttl = 0;
        uint64_t expiration = 0;
        uint64_t inception = 0;
        uint64_t key_tag_value = 0;
        if (!parse_uint(fields[0], 0xFFFF, type_covered) || !parse_uint(fields[1], 0xFF, algorithm) ||
            !parse_uint(fields[2], 0xFF, labels) || !parse_uint(fields[3], 0xFFFFFFFF, original_ttl) ||
            !parse_uint(fields[4], 0xFFFFFFFF, expiration) || !parse_uint(fields[5], 0xFFFFFFFF, inception) ||
            !parse_uint(fields[6], 0xFFFF, key_tag_value)) {
            return false;
        }
        const bool root_signer = fields.size() == 8;
        const string_view signer_view = root_signer ? "" : fields[7];
        const string_view signature_view = root_signer ? fields[7] : fields[8];
        byte_vector signature;
        try {
            string decoded = base64_decode(signature_view);
            byte_vector_to_wire(decoded, signature);
        } catch (...) {
            return false;
        }
        if (signature.empty()) {
            return false;
        }
        byte_vector rdata;
        append_u16(rdata, static_cast<uint16_t>(type_covered));
        rdata.push_back(static_cast<byte_t>(algorithm));
        rdata.push_back(static_cast<byte_t>(labels));
        append_u32(rdata, static_cast<uint32_t>(original_ttl));
        append_u32(rdata, static_cast<uint32_t>(expiration));
        append_u32(rdata, static_cast<uint32_t>(inception));
        append_u16(rdata, static_cast<uint16_t>(key_tag_value));
        if (!append_name(rdata, signer_view)) {
            return false;
        }
        rdata.insert(rdata.end(), signature.begin(), signature.end());
        dnssec_rrsig parsed;
        if (!parse_rrsig_rdata(rdata, parsed)) {
            return false;
        }
        sig = move(parsed);
        return true;
    }

    bool canonical_rdata(const dns_record& record, byte_vector& output) {
        if (!record.rdata.empty()) {
            output = record.rdata;
            return true;
        }
        dnssec_dnskey dnskey;
        dnssec_ds ds;
        if (record.type == dns_record::DNSKEY) {
            return parse_dnskey_impl(record, dnskey, output);
        }
        if (record.type == dns_record::DS) {
            return parse_ds_impl(record, ds, output);
        }
        return false;
    }

    bool cname_target(const dns_record& record, string& target) {
        if (!record.rdata.empty()) {
            size_t next = 0;
            string name;
            if (!parse_name_from_wire(record.rdata, 0, name, next)) {
                return false;
            }
            target = normalize_name(name.view());
            return true;
        }
        target = normalize_name(record.data.view());
        return true;
    }

    constexpr auto type_nsec3 = static_cast<dns_record::raw>(50);

    struct nsec_data {
        string owner;
        string next;
        byte_vector bitmap;
    };

    struct nsec3_data {
        string owner;
        byte_vector owner_hash;
        uint8_t algorithm{0};
        uint8_t flags{0};
        uint16_t iterations{0};
        byte_vector salt;
        byte_vector next_hash;
        byte_vector bitmap;
    };

    struct verified_nsec_entry {
        nsec_data data;
        string zone;
        seconds ttl{0};
    };

    struct verified_nsec3_entry {
        nsec3_data data;
        string zone;
        seconds ttl{0};
    };

    bool bitmap_is_valid(const byte_vector& bitmap) {
        size_t pos = 0;
        int previous_window = -1;
        while (pos < bitmap.size()) {
            if (pos + 2 > bitmap.size()) {
                return false;
            }
            const int window = bitmap[pos];
            const size_t length = bitmap[pos + 1];
            if (window <= previous_window || length == 0 || length > 32) {
                return false;
            }
            previous_window = window;
            pos += 2;
            if (pos + length > bitmap.size()) {
                return false;
            }
            pos += length;
        }
        return true;
    }

    bool bitmap_contains(const byte_vector& bitmap, const uint16_t type) {
        size_t pos = 0;
        while (pos + 2 <= bitmap.size()) {
            const uint16_t window = bitmap[pos];
            const size_t length = bitmap[pos + 1];
            pos += 2;
            if (pos + length > bitmap.size()) {
                return false;
            }
            if (window == (type >> 8)) {
                const size_t bit = type & 0xFF;
                const size_t byte_index = bit / 8;
                const size_t bit_index = 7 - (bit % 8);
                return byte_index < length && (bitmap[pos + byte_index] & (1U << bit_index)) != 0;
            }
            pos += length;
        }
        return false;
    }

    bool parse_nsec_record(const dns_record& record, nsec_data& output) {
        output.owner = normalize_name(record.name.view());
        if (!record.rdata.empty()) {
            size_t next = 0;
            string name;
            if (!parse_name_from_wire(record.rdata, 0, name, next)) {
                return false;
            }
            output.next = normalize_name(name.view());
            output.bitmap.assign(record.rdata.begin() + static_cast<ptrdiff_t>(next), record.rdata.end());
        } else {
            const auto fields = split_fields(record.data.view());
            if (fields.size() < 2) {
                return false;
            }
            output.next = normalize_name(fields[0]);
            if (!hex_decode(fields[1], output.bitmap)) {
                return false;
            }
        }
        return bitmap_is_valid(output.bitmap);
    }

    bool parse_nsec3_record(const dns_record& record, nsec3_data& output) {
        const auto& rdata = record.rdata;
        if (rdata.size() < 6) {
            return false;
        }
        output.owner = normalize_name(record.name.view());
        output.algorithm = rdata[0];
        output.flags = rdata[1];
        if (!read_u16(rdata, 2, output.iterations)) {
            return false;
        }
        const size_t salt_length = rdata[4];
        size_t pos = 5;
        if (pos + salt_length > rdata.size()) {
            return false;
        }
        output.salt.assign(rdata.begin() + static_cast<ptrdiff_t>(pos),
                           rdata.begin() + static_cast<ptrdiff_t>(pos + salt_length));
        pos += salt_length;
        if (pos >= rdata.size()) {
            return false;
        }
        const size_t hash_length = rdata[pos++];
        if (hash_length == 0 || pos + hash_length > rdata.size()) {
            return false;
        }
        output.next_hash.assign(rdata.begin() + static_cast<ptrdiff_t>(pos),
                                rdata.begin() + static_cast<ptrdiff_t>(pos + hash_length));
        pos += hash_length;
        output.bitmap.assign(rdata.begin() + static_cast<ptrdiff_t>(pos), rdata.end());
        if (!bitmap_is_valid(output.bitmap)) {
            return false;
        }
        const size_t dot = output.owner.find('.');
        const string_view label = dot == string::npos ? output.owner.view() : output.owner.view(0, dot);
        try {
            output.owner_hash = base32::decode_hex(label);
        } catch (...) {
            return false;
        }
        return !output.owner_hash.empty();
    }

    int canonical_label_compare(const string_view lhs, const string_view rhs) noexcept {
        const size_t common = lhs.size() < rhs.size() ? lhs.size() : rhs.size();
        for (size_t i = 0; i < common; ++i) {
            char left = lhs[i];
            char right = rhs[i];
            if (left >= 'A' && left <= 'Z') {
                left = static_cast<char>(left - 'A' + 'a');
            }
            if (right >= 'A' && right <= 'Z') {
                right = static_cast<char>(right - 'A' + 'a');
            }
            if (left != right) {
                return static_cast<unsigned char>(left) < static_cast<unsigned char>(right) ? -1 : 1;
            }
        }
        if (lhs.size() == rhs.size()) {
            return 0;
        }
        return lhs.size() < rhs.size() ? -1 : 1;
    }

    vector<string_view> split_name_labels(const string_view name) {
        vector<string_view> labels;
        if (name.empty()) {
            return labels;
        }
        size_t start = 0;
        for (;;) {
            const size_t dot = name.find('.', start);
            const size_t end = dot == string_view::npos ? name.size() : dot;
            labels.push_back(name.substr(start, end - start));
            if (dot == string_view::npos) {
                break;
            }
            start = dot + 1;
        }
        return labels;
    }

    int canonical_name_compare(const string_view lhs, const string_view rhs) {
        const auto left_labels = split_name_labels(lhs);
        const auto right_labels = split_name_labels(rhs);
        const size_t common = left_labels.size() < right_labels.size() ? left_labels.size() : right_labels.size();
        for (size_t i = 1; i <= common; ++i) {
            const int compared =
                    canonical_label_compare(left_labels[left_labels.size() - i], right_labels[right_labels.size() - i]);
            if (compared != 0) {
                return compared;
            }
        }
        if (left_labels.size() == right_labels.size()) {
            return 0;
        }
        return left_labels.size() < right_labels.size() ? -1 : 1;
    }

    bool nsec_covers(const string& owner, const string& next, const string& name) {
        const int ordering = canonical_name_compare(owner.view(), next.view());
        if (ordering == 0) {
            return false;
        }
        const bool before_owner = canonical_name_compare(owner.view(), name.view()) < 0;
        const bool before_next = canonical_name_compare(name.view(), next.view()) < 0;
        if (ordering < 0) {
            return before_owner && before_next;
        }
        return before_owner || before_next;
    }

    string longest_common_suffix(const string& lhs, const string& rhs) {
        const auto left_labels = split_name_labels(lhs.view());
        const auto right_labels = split_name_labels(rhs.view());
        size_t matched = 0;
        const size_t common = left_labels.size() < right_labels.size() ? left_labels.size() : right_labels.size();
        while (matched < common && canonical_label_compare(left_labels[left_labels.size() - 1 - matched],
                                                           right_labels[right_labels.size() - 1 - matched]) == 0) {
            ++matched;
        }
        return matched == 0 ? string() : last_labels(lhs, matched);
    }

    int hash_compare(const byte_vector& lhs, const byte_vector& rhs) noexcept {
        const size_t common = lhs.size() < rhs.size() ? lhs.size() : rhs.size();
        for (size_t i = 0; i < common; ++i) {
            if (lhs[i] != rhs[i]) {
                return lhs[i] < rhs[i] ? -1 : 1;
            }
        }
        if (lhs.size() == rhs.size()) {
            return 0;
        }
        return lhs.size() < rhs.size() ? -1 : 1;
    }

    bool hash_covers(const byte_vector& owner, const byte_vector& next, const byte_vector& target) {
        const int ordering = hash_compare(owner, next);
        if (ordering == 0) {
            return false;
        }
        const bool before_owner = hash_compare(owner, target) < 0;
        const bool before_next = hash_compare(target, next) < 0;
        if (ordering < 0) {
            return before_owner && before_next;
        }
        return before_owner || before_next;
    }

    bool nsec3_hash(const string& name, const byte_vector& salt, const uint16_t iterations, byte_vector& output) {
        byte_vector input;
        if (!append_name(input, name.view())) {
            return false;
        }
        input.insert(input.end(), salt.begin(), salt.end());
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int length = 0;
        if (::EVP_Digest(input.data(), input.size(), digest, &length, EVP_sha1(), nullptr) != 1) {
            return false;
        }
        for (uint16_t iteration = 0; iteration < iterations; ++iteration) {
            input.assign(digest, digest + length);
            input.insert(input.end(), salt.begin(), salt.end());
            if (::EVP_Digest(input.data(), input.size(), digest, &length, EVP_sha1(), nullptr) != 1) {
                return false;
            }
        }
        output.assign(digest, digest + length);
        return true;
    }

    void collect_rrset(const vector<dns_record>& records, const string& owner, const dns_record::raw type,
                       vector<dns_record>& output) {
        for (const auto& record: records) {
            if (record.type != type) {
                continue;
            }
            if (normalize_name(record.name.view()).compare(owner) == 0) {
                output.push_back(record);
            }
        }
    }

    void collect_rrset(const dns_query_result& result, const string& owner, const dns_record::raw type,
                       vector<dns_record>& output) {
        collect_rrset(result.answers, owner, type, output);
        collect_rrset(result.authorities, owner, type, output);
    }

    string parent_zone(const string& zone) {
        const size_t dot = zone.find('.');
        return dot == string::npos ? string() : zone.substr(dot + 1);
    }
} // namespace


struct dns_trust_anchor_store::impl {
    using state_type = dns_trust_anchor_store::anchor_state;

    struct observed_key {
        uint16_t key_tag{0};
        uint8_t algorithm{0};
        uint16_t flags{0};
        byte_vector public_key;
        byte_vector wire;
        dns_record record;
        bool ambiguous{false};

        NEFORCE_NODISCARD bool secure_entry_point() const noexcept { return (flags & 0x0001) != 0; }
        NEFORCE_NODISCARD bool zone_key() const noexcept { return (flags & 0x0100) != 0; }
        NEFORCE_NODISCARD bool revoked() const noexcept { return (flags & 0x0080) != 0; }
    };

    struct anchor_entry {
        uint16_t key_tag{0};
        uint8_t algorithm{0};
        dns_record record;
        byte_vector public_key;
        bool has_public_key{false};
        state_type state{state_type::valid};
        int64_t first_seen{0};
        int64_t remove_at{0};
    };

    seconds hold_down{0};
    map<string, anchor_entry> entries;

    static string entry_key(const uint16_t key_tag, const uint8_t algorithm) {
        return to_string(key_tag) + "/" + to_string(algorithm);
    }

    NEFORCE_NODISCARD bool matches(const anchor_entry& entry, const observed_key& key) const {
        if (entry.has_public_key) {
            return entry.algorithm == key.algorithm && entry.public_key == key.public_key;
        }
        dns_record candidate = key.record;
        if (key.revoked()) {
            if (candidate.rdata.size() < 4) {
                return false;
            }
            // The REVOKE bit changes the key tag, so the DS digest is checked with the bit cleared.
            candidate.rdata[1] = static_cast<byte_t>(candidate.rdata[1] & 0x7F);
        }
        return dnssec_validator::verify_ds(entry.record, candidate);
    }

    dns_record make_ds(const observed_key& key) const {
        dnssec_dnskey parsed;
        byte_vector wire;
        if (!parse_dnskey_impl(key.record, parsed, wire)) {
            return {};
        }
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int length = 0;
        if (EVP_Digest(wire.data(), wire.size(), digest, &length, EVP_sha256(), nullptr) != 1) {
            return {};
        }
        dns_record record;
        record.name = normalize_name(key.record.name.view());
        record.type = dns_record::DS;
        record.class_type = dns_class::internet;
        record.ttl = key.record.ttl;
        append_u16(record.rdata, parsed.key_tag);
        record.rdata.push_back(parsed.algorithm);
        record.rdata.push_back(2);
        record.rdata.insert(record.rdata.end(), digest, digest + length);
        return record;
    }
};

dns_trust_anchor_store::dns_trust_anchor_store(const seconds hold_down_seconds, vector<dns_record> initial_anchors) :
impl_(new impl()) {
    impl_->hold_down = hold_down_seconds;
    for (const auto& anchor: initial_anchors) {
        if (anchor.type == dns_record::DS) {
            dnssec_ds ds;
            byte_vector wire;
            if (!parse_ds_impl(anchor, ds, wire)) {
                continue;
            }
            const string map_key = impl::entry_key(ds.key_tag, ds.algorithm);
            if (impl_->entries.find(map_key) != impl_->entries.end()) {
                continue;
            }
            impl::anchor_entry entry;
            entry.key_tag = ds.key_tag;
            entry.algorithm = ds.algorithm;
            entry.record = anchor;
            entry.state = impl::state_type::valid;
            impl_->entries[map_key] = move(entry);
        } else if (anchor.type == dns_record::DNSKEY) {
            dnssec_dnskey key;
            byte_vector wire;
            if (!parse_dnskey_impl(anchor, key, wire)) {
                continue;
            }
            const string map_key = impl::entry_key(key.key_tag, key.algorithm);
            if (impl_->entries.find(map_key) != impl_->entries.end()) {
                continue;
            }
            impl::anchor_entry entry;
            entry.key_tag = key.key_tag;
            entry.algorithm = key.algorithm;
            entry.record = anchor;
            entry.public_key = key.public_key;
            entry.has_public_key = true;
            entry.state = impl::state_type::valid;
            impl_->entries[map_key] = move(entry);
        }
    }
}

dns_trust_anchor_store::~dns_trust_anchor_store() = default;

vector<dns_record> dns_trust_anchor_store::observe(const vector<dns_record>& dnskey_rrset, const uint32_t now) {
    vector<impl::observed_key> observed;
    for (const auto& record: dnskey_rrset) {
        if (record.type != dns_record::DNSKEY) {
            continue;
        }
        dnssec_dnskey key;
        byte_vector wire;
        if (!parse_dnskey_impl(record, key, wire)) {
            continue;
        }
        impl::observed_key item;
        item.key_tag = key.key_tag;
        item.algorithm = key.algorithm;
        item.flags = key.flags;
        item.public_key = key.public_key;
        item.wire = move(wire);
        item.record = record;
        observed.push_back(move(item));
    }

    for (size_t i = 0; i < observed.size(); ++i) {
        for (size_t j = i + 1; j < observed.size(); ++j) {
            if (observed[i].key_tag == observed[j].key_tag && observed[i].algorithm == observed[j].algorithm &&
                observed[i].wire != observed[j].wire) {
                // Same key tag and algorithm with different key material is a contradictory RRset.
                observed[i].ambiguous = true;
                observed[j].ambiguous = true;
            }
        }
    }

    vector<string> rollback_keys;
    for (auto iter = impl_->entries.begin(); iter != impl_->entries.end();) {
        auto& entry = iter->second;
        const impl::observed_key* match = nullptr;
        for (const auto& key: observed) {
            if (!key.ambiguous && impl_->matches(entry, key)) {
                match = &key;
                break;
            }
        }

        switch (entry.state) {
            case impl::state_type::valid: {
                if (match != nullptr) {
                    if (match->revoked()) {
                        entry.state = impl::state_type::remove_pending;
                        entry.remove_at = static_cast<int64_t>(now) + impl_->hold_down.count();
                    } else if (!entry.has_public_key) {
                        entry.public_key = match->public_key;
                        entry.has_public_key = true;
                    }
                }
                ++iter;
                break;
            }
            case impl::state_type::add_pending: {
                if (match == nullptr || match->revoked() || !match->secure_entry_point() || !match->zone_key()) {
                    rollback_keys.push_back(iter->first);
                    ++iter;
                    break;
                }
                if (static_cast<int64_t>(now) - entry.first_seen >= impl_->hold_down.count()) {
                    entry.state = impl::state_type::valid;
                }
                ++iter;
                break;
            }
            case impl::state_type::remove_pending: {
                if (static_cast<int64_t>(now) >= entry.remove_at) {
                    entry.state = impl::state_type::removed;
                }
                ++iter;
                break;
            }
            case impl::state_type::removed: {
                ++iter;
                break;
            }
        }
    }

    for (const auto& key: rollback_keys) {
        impl_->entries.erase(key);
    }

    for (const auto& key: observed) {
        if (key.ambiguous || key.revoked() || !key.secure_entry_point() || !key.zone_key()) {
            continue;
        }
        const string map_key = impl::entry_key(key.key_tag, key.algorithm);
        if (impl_->entries.find(map_key) != impl_->entries.end()) {
            continue;
        }
        impl::anchor_entry entry;
        entry.key_tag = key.key_tag;
        entry.algorithm = key.algorithm;
        entry.record = impl_->make_ds(key);
        if (entry.record.rdata.empty()) {
            continue;
        }
        entry.public_key = key.public_key;
        entry.has_public_key = true;
        entry.state = impl::state_type::add_pending;
        entry.first_seen = static_cast<int64_t>(now);
        impl_->entries[map_key] = move(entry);
    }

    return anchors();
}

vector<dns_record> dns_trust_anchor_store::anchors() const {
    vector<dns_record> result;
    for (const auto& item: impl_->entries) {
        if (item.second.state == impl::state_type::valid) {
            result.push_back(item.second.record);
        }
    }
    return result;
}

dns_trust_anchor_store::anchor_state dns_trust_anchor_store::state_for(const uint16_t key_tag,
                                                                       const uint8_t algorithm) const {
    const auto found = impl_->entries.find(impl::entry_key(key_tag, algorithm));
    if (found == impl_->entries.end()) {
        return anchor_state::removed;
    }
    return found->second.state;
}


struct dnssec_validator::impl {
    enum class chain_state : uint8_t {
        ok,
        insecure,
        bogus
    };

    struct chain_result {
        chain_state state{chain_state::bogus};
        string reason;

        NEFORCE_NODISCARD bool is_ok() const noexcept { return state == chain_state::ok; }
    };

    struct denial_cache_entry {
        string zone;
        int64_t expires_at{0};
    };

    struct denial_zone_proof {
        vector<verified_nsec_entry> nsecs;
        vector<verified_nsec3_entry> nsec3s;
        int64_t expires_at{0};
    };

    dnssec_fetch fetch;
    vector<dns_record> trust_anchors;
    mutable map<string, vector<dns_record>> zone_keys;
    mutable map<string, denial_cache_entry> denial_cache;
    mutable map<string, denial_zone_proof> denial_zone_cache;

    static string denial_cache_key(const string& qname, const dns_record::raw qtype, const bool name_error) {
        string key(qname);
        key += '#';
        key += to_string(static_cast<uint16_t>(qtype));
        key += name_error ? "#nx" : "#nodata";
        return key;
    }

    NEFORCE_NODISCARD bool cached_denial(const string& qname, const dns_record::raw qtype,
                                         const bool name_error) const {
        const string key = denial_cache_key(qname, qtype, name_error);
        const auto found = denial_cache.find(key);
        if (found == denial_cache.end()) {
            return false;
        }
        if (current_unix_seconds() >= found->second.expires_at) {
            denial_cache.erase(found);
            return false;
        }
        return zone_keys.find(found->second.zone) != zone_keys.end();
    }

    NEFORCE_NODISCARD bool cached_denial_proof(const string& qname, const dns_record::raw qtype,
                                               const bool name_error) const {
        vector<string> zones;
        vector<string> expired;
        const int64_t now = current_unix_seconds();
        for (const auto& item: denial_zone_cache) {
            if (now >= item.second.expires_at) {
                expired.push_back(item.first);
                continue;
            }
            if (zone_keys.find(item.first) == zone_keys.end()) {
                continue;
            }
            if (!is_subdomain(qname.view(), item.first.view())) {
                continue;
            }
            zones.push_back(item.first);
        }
        for (const auto& zone: expired) {
            denial_zone_cache.erase(zone);
        }
        while (!zones.empty()) {
            size_t best = 0;
            for (size_t i = 1; i < zones.size(); ++i) {
                if (label_count(zones[i].view()) > label_count(zones[best].view())) {
                    best = i;
                }
            }
            const string zone = zones[best];
            zones[best] = zones.back();
            zones.pop_back();
            const auto found = denial_zone_cache.find(zone);
            if (found == denial_zone_cache.end()) {
                continue;
            }
            if (!found->second.nsecs.empty() &&
                validate_nsec_proof(qname, qtype, name_error, found->second.nsecs).is_ok()) {
                return true;
            }
            if (!found->second.nsec3s.empty() &&
                validate_nsec3_proof(qname, qtype, name_error, found->second.nsec3s).is_ok()) {
                return true;
            }
        }
        return false;
    }

    void remember_denial(const string& qname, const dns_record::raw qtype, const bool name_error, const string& zone,
                         const int64_t ttl_seconds) const {
        denial_cache_entry entry;
        entry.zone = zone;
        entry.expires_at = current_unix_seconds() + (ttl_seconds > 0 ? ttl_seconds : 0);
        denial_cache[denial_cache_key(qname, qtype, name_error)] = move(entry);
    }

    static chain_result result(const chain_state state, string reason) {
        chain_result value;
        value.state = state;
        value.reason = move(reason);
        return value;
    }

    static dnssec_validation to_validation(const chain_result& value) {
        dnssec_validation validation;
        validation.secure = value.state == chain_state::ok;
        validation.bogus = value.state == chain_state::bogus;
        validation.reason = value.reason;
        return validation;
    }

    chain_result validate_root() const;

    chain_result ensure_zone_keys(const string& zone) const;

    chain_result verify_answer_rrset(const vector<dns_record>& answers, const string& owner,
                                     dns_record::raw type) const;

    chain_result verify_denial_rrset(const vector<dns_record>& authorities, const string& owner, dns_record::raw type,
                                     string* zone) const;

    chain_result validate_denial(const dns_query_result& result, const string& qname, dns_record::raw qtype,
                                 bool name_error) const;

    chain_result validate_nsec_proof(const string& qname, dns_record::raw qtype, bool name_error,
                                     const vector<verified_nsec_entry>& records) const;

    chain_result validate_nsec3_proof(const string& qname, dns_record::raw qtype, bool name_error,
                                      const vector<verified_nsec3_entry>& records) const;
};

dnssec_validator::impl::chain_result dnssec_validator::impl::validate_root() const {
    const string root_name;
    if (trust_anchors.empty()) {
        return result(chain_state::insecure, "insecure");
    }
    if (zone_keys.find(root_name) != zone_keys.end()) {
        return result(chain_state::ok, {});
    }
    if (!fetch) {
        return result(chain_state::insecure, "insecure");
    }

    dns_query_result response;
    try {
        response = fetch(string_view(), dns_record::DNSKEY);
    } catch (...) {
        return result(chain_state::insecure, "insecure");
    }

    vector<dns_record> keys;
    vector<dns_record> signatures;
    collect_rrset(response, root_name, dns_record::DNSKEY, keys);
    collect_rrset(response, root_name, dns_record::RRSIG, signatures);
    if (keys.empty()) {
        return result(chain_state::bogus, "root zone DNSKEY RRset is missing");
    }

    for (const auto& signature_record: signatures) {
        const auto signature = dnssec_validator::parse_rrsig(signature_record);
        if (!signature || signature->type_covered != dns_record::DNSKEY) {
            continue;
        }
        if (!normalize_name(signature->signer.view()).empty()) {
            continue;
        }
        for (const auto& key_record: keys) {
            const auto key = dnssec_validator::parse_dnskey(key_record);
            if (!key || key->key_tag != signature->key_tag || key->algorithm != signature->algorithm) {
                continue;
            }
            string error;
            if (!dnssec_validator::verify_rrsig(keys, signature_record, key_record, 0, &error)) {
                continue;
            }
            for (const auto& anchor: trust_anchors) {
                if (dnssec_validator::verify_ds(anchor, key_record)) {
                    zone_keys[root_name] = keys;
                    return result(chain_state::ok, {});
                }
            }
        }
    }
    return result(chain_state::bogus, "root DNSKEY RRset does not match any trust anchor");
}

dnssec_validator::impl::chain_result dnssec_validator::impl::ensure_zone_keys(const string& zone) const {
    if (zone.empty()) {
        return validate_root();
    }
    if (zone_keys.find(zone) != zone_keys.end()) {
        return result(chain_state::ok, {});
    }
    const auto parent = ensure_zone_keys(parent_zone(zone));
    if (!parent.is_ok()) {
        return parent;
    }
    if (!fetch) {
        return result(chain_state::insecure, "insecure");
    }

    dns_query_result ds_response;
    try {
        ds_response = fetch(zone.view(), dns_record::DS);
    } catch (...) {
        return result(chain_state::insecure, "insecure");
    }
    vector<dns_record> ds_records;
    vector<dns_record> ds_signatures;
    collect_rrset(ds_response, zone, dns_record::DS, ds_records);
    collect_rrset(ds_response, zone, dns_record::RRSIG, ds_signatures);
    if (ds_records.empty()) {
        return result(chain_state::insecure, "insecure");
    }

    const auto parent_keys = zone_keys.find(parent_zone(zone));
    if (parent_keys == zone_keys.end()) {
        return result(chain_state::insecure, "insecure");
    }

    bool ds_verified = false;
    for (const auto& signature_record: ds_signatures) {
        const auto signature = dnssec_validator::parse_rrsig(signature_record);
        if (!signature || signature->type_covered != dns_record::DS) {
            continue;
        }
        for (const auto& key_record: parent_keys->second) {
            const auto key = dnssec_validator::parse_dnskey(key_record);
            if (!key || key->key_tag != signature->key_tag || key->algorithm != signature->algorithm) {
                continue;
            }
            string error;
            if (dnssec_validator::verify_rrsig(ds_records, signature_record, key_record, 0, &error)) {
                ds_verified = true;
                break;
            }
        }
        if (ds_verified) {
            break;
        }
    }
    if (!ds_verified) {
        return result(chain_state::bogus, "DS RRset signature verification failed for " + zone);
    }

    dns_query_result key_response;
    try {
        key_response = fetch(zone.view(), dns_record::DNSKEY);
    } catch (...) {
        return result(chain_state::insecure, "insecure");
    }
    vector<dns_record> keys;
    vector<dns_record> key_signatures;
    collect_rrset(key_response, zone, dns_record::DNSKEY, keys);
    collect_rrset(key_response, zone, dns_record::RRSIG, key_signatures);
    if (keys.empty()) {
        return result(chain_state::bogus, "DNSKEY RRset is missing for " + zone);
    }

    for (const auto& ds_record: ds_records) {
        for (const auto& key_record: keys) {
            if (!dnssec_validator::verify_ds(ds_record, key_record)) {
                continue;
            }
            const auto key = dnssec_validator::parse_dnskey(key_record);
            if (!key) {
                continue;
            }
            for (const auto& signature_record: key_signatures) {
                const auto signature = dnssec_validator::parse_rrsig(signature_record);
                if (!signature || signature->type_covered != dns_record::DNSKEY) {
                    continue;
                }
                if (signature->key_tag != key->key_tag || signature->algorithm != key->algorithm) {
                    continue;
                }
                string error;
                if (dnssec_validator::verify_rrsig(keys, signature_record, key_record, 0, &error)) {
                    zone_keys[zone] = keys;
                    return result(chain_state::ok, {});
                }
            }
        }
    }
    return result(chain_state::bogus, "DNSKEY RRset signature verification failed for " + zone);
}

dnssec_validator::impl::chain_result dnssec_validator::impl::verify_answer_rrset(const vector<dns_record>& answers,
                                                                                 const string& owner,
                                                                                 const dns_record::raw type) const {
    vector<dns_record> rrset;
    collect_rrset(answers, owner, type, rrset);
    if (rrset.empty()) {
        return result(chain_state::bogus, "answer RRset is empty");
    }
    vector<dns_record> signatures;
    collect_rrset(answers, owner, dns_record::RRSIG, signatures);

    bool had_signature = false;
    bool had_insecure_chain = false;
    string last_error;
    for (const auto& signature_record: signatures) {
        const auto signature = dnssec_validator::parse_rrsig(signature_record);
        if (!signature || signature->type_covered != type) {
            continue;
        }
        had_signature = true;
        const string signer = normalize_name(signature->signer.view());
        auto chain = ensure_zone_keys(signer);
        if (chain.state == chain_state::bogus) {
            return move(chain);
        }
        if (chain.state == chain_state::insecure) {
            had_insecure_chain = true;
            continue;
        }
        const auto keys = zone_keys.find(signer);
        if (keys == zone_keys.end()) {
            had_insecure_chain = true;
            continue;
        }
        for (const auto& key_record: keys->second) {
            const auto key = dnssec_validator::parse_dnskey(key_record);
            if (!key || key->key_tag != signature->key_tag || key->algorithm != signature->algorithm) {
                continue;
            }
            string error;
            if (dnssec_validator::verify_rrsig(rrset, signature_record, key_record, 0, &error)) {
                return result(chain_state::ok, {});
            }
            last_error = error;
        }
    }
    if (!had_signature || had_insecure_chain) {
        return result(chain_state::insecure, "insecure");
    }
    if (last_error.empty()) {
        last_error = "no trusted DNSKEY matches the RRSIG for " + owner;
    }
    return result(chain_state::bogus, last_error);
}

dnssec_validator::impl::chain_result dnssec_validator::impl::verify_denial_rrset(const vector<dns_record>& authorities,
                                                                                 const string& owner,
                                                                                 const dns_record::raw type,
                                                                                 string* zone) const {
    vector<dns_record> rrset;
    collect_rrset(authorities, owner, type, rrset);
    if (rrset.empty()) {
        return result(chain_state::bogus, "denial RRset is empty");
    }
    vector<dns_record> signatures;
    collect_rrset(authorities, owner, dns_record::RRSIG, signatures);

    bool had_insecure_chain = false;
    string last_error;
    for (const auto& signature_record: signatures) {
        const auto signature = dnssec_validator::parse_rrsig(signature_record);
        if (!signature || signature->type_covered != type) {
            continue;
        }
        const string signer = normalize_name(signature->signer.view());
        const auto chain = ensure_zone_keys(signer);
        if (chain.state == chain_state::bogus) {
            return chain;
        }
        if (chain.state == chain_state::insecure) {
            had_insecure_chain = true;
            continue;
        }
        const auto keys = zone_keys.find(signer);
        if (keys == zone_keys.end()) {
            had_insecure_chain = true;
            continue;
        }
        for (const auto& key_record: keys->second) {
            const auto key = dnssec_validator::parse_dnskey(key_record);
            if (!key || key->key_tag != signature->key_tag || key->algorithm != signature->algorithm) {
                continue;
            }
            string error;
            if (dnssec_validator::verify_rrsig(rrset, signature_record, key_record, 0, &error)) {
                if (zone != nullptr) {
                    *zone = signer;
                }
                return result(chain_state::ok, {});
            }
            last_error = error;
        }
    }
    if (had_insecure_chain) {
        return result(chain_state::insecure, "insecure");
    }
    if (last_error.empty()) {
        last_error = "denial RRset has no usable RRSIG for " + owner;
    }
    return result(chain_state::bogus, last_error);
}

dnssec_validator::impl::chain_result dnssec_validator::impl::validate_denial(const dns_query_result& response,
                                                                             const string& qname,
                                                                             const dns_record::raw qtype,
                                                                             const bool name_error) const {
    bool has_denial_records = false;
    for (const auto& record: response.authorities) {
        if (record.type == dns_record::NSEC || record.type == type_nsec3) {
            has_denial_records = true;
            break;
        }
    }
    if (!has_denial_records && (!name_error || response.answers.empty()) &&
        (cached_denial(qname, qtype, name_error) || cached_denial_proof(qname, qtype, name_error))) {
        return result(chain_state::ok, {});
    }

    vector<verified_nsec_entry> nsecs;
    vector<verified_nsec3_entry> nsec3s;

    vector<string> nsec_owners;
    for (const auto& record: response.authorities) {
        if (record.type != dns_record::NSEC) {
            continue;
        }
        const string owner = normalize_name(record.name.view());
        bool seen = false;
        for (const auto& existing: nsec_owners) {
            if (existing == owner) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            nsec_owners.push_back(owner);
        }
    }
    for (const auto& owner: nsec_owners) {
        string zone;
        auto verified = verify_denial_rrset(response.authorities, owner, dns_record::NSEC, &zone);
        if (verified.state != chain_state::ok) {
            return move(verified);
        }
        for (const auto& record: response.authorities) {
            if (record.type != dns_record::NSEC || normalize_name(record.name.view()) != owner) {
                continue;
            }
            nsec_data parsed;
            if (!parse_nsec_record(record, parsed)) {
                return result(chain_state::bogus, "invalid NSEC record");
            }
            verified_nsec_entry entry;
            entry.data = move(parsed);
            entry.zone = zone;
            entry.ttl = record.ttl;
            nsecs.push_back(move(entry));
        }
    }

    vector<string> nsec3_owners;
    for (const auto& record: response.authorities) {
        if (record.type != type_nsec3) {
            continue;
        }
        const string owner = normalize_name(record.name.view());
        bool seen = false;
        for (const auto& existing: nsec3_owners) {
            if (existing == owner) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            nsec3_owners.push_back(owner);
        }
    }
    for (const auto& owner: nsec3_owners) {
        string zone;
        auto verified = verify_denial_rrset(response.authorities, owner, type_nsec3, &zone);
        if (verified.state != chain_state::ok) {
            return move(verified);
        }
        for (const auto& record: response.authorities) {
            if (record.type != type_nsec3 || normalize_name(record.name.view()) != owner) {
                continue;
            }
            nsec3_data parsed;
            if (!parse_nsec3_record(record, parsed)) {
                return result(chain_state::bogus, "invalid NSEC3 record");
            }
            if (parsed.algorithm != 1) {
                return result(chain_state::insecure, "insecure: unsupported NSEC3 hash algorithm");
            }
            // The iterations count is a uint16 on the wire (<= 65535), so the work is bounded by the format.
            if (parsed.salt.size() > 255) {
                return result(chain_state::insecure, "insecure: NSEC3 salt exceeds the supported length");
            }
            if (parsed.owner_hash.size() != 20 || parsed.next_hash.size() != 20) {
                return result(chain_state::bogus, "invalid NSEC3 hash length");
            }
            verified_nsec3_entry entry;
            entry.data = move(parsed);
            entry.zone = zone;
            entry.ttl = record.ttl;
            nsec3s.push_back(move(entry));
        }
    }

    if (nsecs.empty() && nsec3s.empty()) {
        return result(chain_state::insecure, "insecure");
    }

    string selected_zone;
    bool selected = false;
    for (const auto& entry: nsecs) {
        if (!is_subdomain(qname.view(), entry.zone.view())) {
            continue;
        }
        if (!selected || label_count(entry.zone.view()) > label_count(selected_zone.view())) {
            selected_zone = entry.zone;
            selected = true;
        }
    }
    for (const auto& entry: nsec3s) {
        if (!is_subdomain(qname.view(), entry.zone.view())) {
            continue;
        }
        if (!selected || label_count(entry.zone.view()) > label_count(selected_zone.view())) {
            selected_zone = entry.zone;
            selected = true;
        }
    }
    if (!selected) {
        return result(chain_state::insecure, "insecure");
    }

    vector<verified_nsec_entry> zone_nsecs;
    for (const auto& entry: nsecs) {
        if (entry.zone == selected_zone) {
            zone_nsecs.push_back(entry);
        }
    }
    vector<verified_nsec3_entry> zone_nsec3s;
    for (const auto& entry: nsec3s) {
        if (entry.zone == selected_zone) {
            zone_nsec3s.push_back(entry);
        }
    }
    chain_result proof = result(chain_state::insecure, "insecure");
    if (!zone_nsecs.empty()) {
        proof = validate_nsec_proof(qname, qtype, name_error, zone_nsecs);
    } else if (!zone_nsec3s.empty()) {
        proof = validate_nsec3_proof(qname, qtype, name_error, zone_nsec3s);
    }
    if (proof.state == chain_state::ok) {
        int64_t minimum_ttl = -1;
        for (const auto& entry: zone_nsecs) {
            const int64_t candidate = entry.ttl.count();
            if (minimum_ttl < 0 || candidate < minimum_ttl) {
                minimum_ttl = candidate;
            }
        }
        for (const auto& entry: zone_nsec3s) {
            const int64_t candidate = entry.ttl.count();
            if (minimum_ttl < 0 || candidate < minimum_ttl) {
                minimum_ttl = candidate;
            }
        }
        for (const auto& record: response.authorities) {
            if (record.type != dns_record::RRSIG) {
                continue;
            }
            const int64_t candidate = record.ttl.count();
            if (minimum_ttl < 0 || candidate < minimum_ttl) {
                minimum_ttl = candidate;
            }
        }
        remember_denial(qname, qtype, name_error, selected_zone, minimum_ttl);

        denial_zone_proof zone_cache;
        zone_cache.nsecs = zone_nsecs;
        zone_cache.nsec3s = move(zone_nsec3s);
        zone_cache.expires_at = current_unix_seconds() + (minimum_ttl > 0 ? minimum_ttl : 0);
        denial_zone_cache[selected_zone] = move(zone_cache);
    }
    return proof;
}

dnssec_validator::impl::chain_result
dnssec_validator::impl::validate_nsec_proof(const string& qname, const dns_record::raw qtype, const bool name_error,
                                            const vector<verified_nsec_entry>& records) const {
    const nsec_data* matching = nullptr;
    for (const auto& entry: records) {
        if (entry.data.owner == qname) {
            matching = &entry.data;
            break;
        }
    }

    if (!name_error) {
        if (matching == nullptr) {
            return result(chain_state::bogus, "NODATA answer has no matching NSEC record");
        }
        if (bitmap_contains(matching->bitmap, static_cast<uint16_t>(qtype)) ||
            bitmap_contains(matching->bitmap, static_cast<uint16_t>(dns_record::CNAME))) {
            return result(chain_state::bogus, "NSEC type bitmap contradicts the NODATA answer");
        }
        return result(chain_state::ok, {});
    }

    if (matching != nullptr) {
        return result(chain_state::bogus, "NSEC proves that the NXDOMAIN name exists");
    }

    const nsec_data* covering = nullptr;
    for (const auto& entry: records) {
        if (nsec_covers(entry.data.owner, entry.data.next, qname)) {
            covering = &entry.data;
            break;
        }
    }
    if (covering == nullptr) {
        return result(chain_state::bogus, "no NSEC record covers the NXDOMAIN name");
    }

    string closest_encloser = longest_common_suffix(qname, covering->owner);
    const string closest_from_next = longest_common_suffix(qname, covering->next);
    if (label_count(closest_from_next.view()) > label_count(closest_encloser.view())) {
        closest_encloser = closest_from_next;
    }
    const string wildcard = closest_encloser.empty() ? string("*") : "*." + closest_encloser;

    for (const auto& entry: records) {
        if (entry.data.owner == wildcard) {
            return result(chain_state::bogus, "NSEC proves that a matching wildcard exists");
        }
    }
    for (const auto& entry: records) {
        if (nsec_covers(entry.data.owner, entry.data.next, wildcard)) {
            return result(chain_state::ok, {});
        }
    }
    return result(chain_state::bogus, "no NSEC record covers the closest encloser wildcard");
}

dnssec_validator::impl::chain_result
dnssec_validator::impl::validate_nsec3_proof(const string& qname, const dns_record::raw qtype, const bool name_error,
                                             const vector<verified_nsec3_entry>& records) const {
    const nsec3_data& first = records.front().data;
    for (const auto& entry: records) {
        if (entry.data.algorithm != first.algorithm || entry.data.iterations != first.iterations ||
            entry.data.salt != first.salt) {
            return result(chain_state::bogus, "inconsistent NSEC3 parameters in the authority section");
        }
    }
    const byte_vector& salt = first.salt;
    const uint16_t iterations = first.iterations;
    bool zone_opt_out = false;
    for (const auto& entry: records) {
        if ((entry.data.flags & 0x01) != 0) {
            zone_opt_out = true;
            break;
        }
    }

    if (!name_error) {
        byte_vector target;
        if (!nsec3_hash(qname, salt, iterations, target)) {
            return result(chain_state::bogus, "failed to hash the NODATA name");
        }
        for (const auto& entry: records) {
            if (hash_compare(entry.data.owner_hash, target) != 0) {
                continue;
            }
            if (bitmap_contains(entry.data.bitmap, static_cast<uint16_t>(qtype)) ||
                bitmap_contains(entry.data.bitmap, static_cast<uint16_t>(dns_record::CNAME))) {
                return result(chain_state::bogus, "NSEC3 type bitmap contradicts the NODATA answer");
            }
            if ((entry.data.flags & 0x01) != 0 && qtype == dns_record::DS) {
                return result(chain_state::insecure, "insecure: NSEC3 opt-out delegation");
            }
            return result(chain_state::ok, {});
        }
        if (zone_opt_out) {
            return result(chain_state::insecure, "insecure: NSEC3 opt-out delegation");
        }
        return result(chain_state::bogus, "NODATA answer has no matching NSEC3 record");
    }

    const auto labels = split_name_labels(qname.view());
    string closest_encloser;
    bool closest_found = false;
    for (int count = static_cast<int>(labels.size()) - 1; count >= 0; --count) {
        const string ancestor = last_labels(qname, static_cast<size_t>(count));
        byte_vector ancestor_hash;
        if (!nsec3_hash(ancestor, salt, iterations, ancestor_hash)) {
            return result(chain_state::bogus, "failed to hash a closest encloser candidate");
        }
        bool matched = false;
        for (const auto& entry: records) {
            if (hash_compare(entry.data.owner_hash, ancestor_hash) == 0) {
                matched = true;
                break;
            }
        }
        if (matched) {
            closest_encloser = ancestor;
            closest_found = true;
            break;
        }
    }
    if (!closest_found) {
        if (zone_opt_out) {
            return result(chain_state::insecure, "insecure: NSEC3 opt-out delegation");
        }
        return result(chain_state::bogus, "no NSEC3 record matches the closest encloser");
    }

    const size_t closest_labels = label_count(closest_encloser.view());
    const string next_closer = last_labels(qname, closest_labels + 1);
    byte_vector next_closer_hash;
    if (!nsec3_hash(next_closer, salt, iterations, next_closer_hash)) {
        return result(chain_state::bogus, "failed to hash the next closer name");
    }
    const verified_nsec3_entry* next_cover = nullptr;
    for (const auto& entry: records) {
        if (hash_covers(entry.data.owner_hash, entry.data.next_hash, next_closer_hash)) {
            next_cover = &entry;
            break;
        }
    }
    if (next_cover == nullptr) {
        if (zone_opt_out) {
            return result(chain_state::insecure, "insecure: NSEC3 opt-out delegation");
        }
        return result(chain_state::bogus, "no NSEC3 record covers the next closer name");
    }
    if ((next_cover->data.flags & 0x01) != 0) {
        return result(chain_state::insecure, "insecure: NSEC3 opt-out delegation");
    }

    const string wildcard = closest_encloser.empty() ? string("*") : "*." + closest_encloser;
    byte_vector wildcard_hash;
    if (!nsec3_hash(wildcard, salt, iterations, wildcard_hash)) {
        return result(chain_state::bogus, "failed to hash the closest encloser wildcard");
    }
    for (const auto& entry: records) {
        if (hash_compare(entry.data.owner_hash, wildcard_hash) == 0) {
            return result(chain_state::bogus, "NSEC3 proves that a matching wildcard exists");
        }
    }
    for (const auto& entry: records) {
        if (!hash_covers(entry.data.owner_hash, entry.data.next_hash, wildcard_hash)) {
            continue;
        }
        if ((entry.data.flags & 0x01) != 0) {
            return result(chain_state::insecure, "insecure: NSEC3 opt-out delegation");
        }
        return result(chain_state::ok, {});
    }
    if (zone_opt_out) {
        return result(chain_state::insecure, "insecure: NSEC3 opt-out delegation");
    }
    return result(chain_state::bogus, "no NSEC3 record covers the closest encloser wildcard");
}

dnssec_validator::dnssec_validator(dnssec_fetch fetch, vector<dns_record> trust_anchors) :
impl_(make_shared<impl>()) {
    impl_->fetch = move(fetch);
    impl_->trust_anchors = move(trust_anchors);
    if (impl_->trust_anchors.empty()) {
        impl_->trust_anchors = default_trust_anchors();
    }
}

dnssec_validation dnssec_validator::validate(const dns_query_result& result, const string_view qname,
                                             const dns_record::raw qtype) const {
    dnssec_validation validation;
    if (!impl_) {
        validation.reason = "validator is not initialized";
        return validation;
    }
    const string owner = normalize_name(qname);
    if (owner.empty()) {
        validation.reason = "empty question name";
        return validation;
    }
    if (!result.is_success()) {
        if (result.response_code == dns_response::name_error) {
            return impl::to_validation(impl_->validate_denial(result, owner, qtype, true));
        }
        validation.reason = "upstream query failed";
        return validation;
    }

    string current = owner;
    for (size_t depth = 0; depth < 16; ++depth) {
        vector<dns_record> cname_records;
        collect_rrset(result.answers, current, dns_record::CNAME, cname_records);
        if (!cname_records.empty()) {
            const auto chain = impl_->verify_answer_rrset(result.answers, current, dns_record::CNAME);
            if (!chain.is_ok()) {
                return impl::to_validation(chain);
            }
            if (qtype == dns_record::CNAME) {
                return impl::to_validation(chain);
            }
            string target;
            if (!cname_target(cname_records.front(), target) || target.empty()) {
                validation.bogus = true;
                validation.reason = "invalid CNAME target";
                return validation;
            }
            current = target;
            continue;
        }
        vector<dns_record> records;
        collect_rrset(result.answers, current, qtype, records);
        if (records.empty()) {
            return impl::to_validation(impl_->validate_denial(result, current, qtype, false));
        }
        return impl::to_validation(impl_->verify_answer_rrset(result.answers, current, qtype));
    }

    validation.bogus = true;
    validation.reason = "CNAME chain exceeds the supported depth";
    return validation;
}

optional<dnssec_dnskey> dnssec_validator::parse_dnskey(const dns_record& record) {
    dnssec_dnskey key;
    byte_vector wire;
    if (!parse_dnskey_impl(record, key, wire)) {
        return none;
    }
    return key;
}

optional<dnssec_ds> dnssec_validator::parse_ds(const dns_record& record) {
    dnssec_ds ds;
    byte_vector wire;
    if (!parse_ds_impl(record, ds, wire)) {
        return none;
    }
    return ds;
}

optional<dnssec_rrsig> dnssec_validator::parse_rrsig(const dns_record& record) {
    dnssec_rrsig signature;
    if (!parse_rrsig_impl(record, signature)) {
        return none;
    }
    return signature;
}

uint16_t dnssec_validator::key_tag(const dns_record& dnskey) {
    dnssec_dnskey key;
    byte_vector wire;
    if (!parse_dnskey_impl(dnskey, key, wire)) {
        return 0;
    }
    return compute_key_tag(wire);
}

bool dnssec_validator::verify_ds(const dns_record& ds, const dns_record& dnskey) {
    dnssec_ds parsed_ds;
    byte_vector ds_wire;
    if (!parse_ds_impl(ds, parsed_ds, ds_wire)) {
        return false;
    }
    dnssec_dnskey parsed_key;
    byte_vector key_wire;
    if (!parse_dnskey_impl(dnskey, parsed_key, key_wire)) {
        return false;
    }
    if (parsed_ds.key_tag != parsed_key.key_tag || parsed_ds.algorithm != parsed_key.algorithm) {
        return false;
    }
    const ::EVP_MD* md = digest_md(parsed_ds.digest_type);
    if (md == nullptr) {
        return false;
    }
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_length = 0;
    if (::EVP_Digest(key_wire.data(), key_wire.size(), digest, &digest_length, md, nullptr) != 1) {
        return false;
    }
    if (parsed_ds.digest.size() != digest_length) {
        return false;
    }
    unsigned char difference = 0;
    for (size_t i = 0; i < parsed_ds.digest.size(); ++i) {
        difference |= static_cast<unsigned char>(parsed_ds.digest[i] ^ digest[i]);
    }
    return difference == 0;
}

bool dnssec_validator::verify_rrsig(const vector<dns_record>& rrset, const dns_record& rrsig, const dns_record& dnskey,
                                    const uint32_t now, string* error) {
    if (error != nullptr) {
        error->clear();
    }
    if (rrset.empty()) {
        return set_error(error, "empty RRset");
    }
    const auto signature = parse_rrsig(rrsig);
    if (!signature) {
        return set_error(error, "invalid RRSIG record");
    }
    if (!is_supported_algorithm(signature->algorithm)) {
        return set_error(error,
                         "unsupported DNSSEC algorithm " + to_string(static_cast<uint32_t>(signature->algorithm)));
    }
    const auto key = parse_dnskey(dnskey);
    if (!key) {
        return set_error(error, "invalid DNSKEY record");
    }
    if (key->algorithm != signature->algorithm) {
        return set_error(error, "DNSKEY algorithm does not match RRSIG");
    }
    if (key->key_tag != signature->key_tag) {
        return set_error(error, "DNSKEY key tag does not match RRSIG");
    }
    const dns_record::raw expected_type = rrset.front().type;
    const dns_class expected_class = rrset.front().class_type;
    if (signature->type_covered != expected_type) {
        return set_error(error, "RRSIG type covered does not match the RRset");
    }
    const string owner = normalize_name(rrset.front().name.view());
    for (size_t i = 1; i < rrset.size(); ++i) {
        if (rrset[i].type != expected_type) {
            return set_error(error, "RRset contains mixed record types");
        }
        if (rrset[i].class_type != expected_class) {
            return set_error(error, "RRset contains mixed DNS classes");
        }
        if (normalize_name(rrset[i].name.view()).compare(owner) != 0) {
            return set_error(error, "RRset contains mixed owner names");
        }
    }

    const string signer = normalize_name(signature->signer.view());
    if (!is_subdomain(owner.view(), signer.view())) {
        return set_error(error, "RRSIG signer is not an ancestor of the RRset owner");
    }
    const size_t owner_labels = label_count(owner.view());
    if (signature->labels > owner_labels) {
        return set_error(error, "RRSIG labels exceed the owner name label count");
    }
    if (signature->labels < label_count(signer.view())) {
        return set_error(error, "RRSIG labels are fewer than the signer label count");
    }

    string signed_owner = owner;
    if (owner_labels > signature->labels) {
        signed_owner = signature->labels == 0 ? string("*") : "*." + last_labels(owner, signature->labels);
        if (!is_subdomain(signed_owner.view(), signer.view())) {
            return set_error(error, "wildcard owner is outside the signer zone");
        }
    }

    const int64_t current = now == 0 ? static_cast<int64_t>(system_clock::now().since_epoch().to_sec().count())
                                     : static_cast<int64_t>(now);
    if (current + dnssec_clock_skew < static_cast<int64_t>(signature->inception)) {
        return set_error(error, "RRSIG is not yet valid");
    }
    if (current > static_cast<int64_t>(signature->expiration) + dnssec_clock_skew) {
        return set_error(error, "RRSIG has expired");
    }

    vector<byte_vector> rdatas;
    rdatas.reserve(rrset.size());
    for (const auto& record: rrset) {
        byte_vector rdata;
        if (!canonical_rdata(record, rdata)) {
            return set_error(error, "record has no canonical RDATA");
        }
        rdatas.push_back(move(rdata));
    }
    sort(rdatas.begin(), rdatas.end(),
         [](const byte_vector& lhs, const byte_vector& rhs) { return rdata_less(lhs, rhs); });

    byte_vector signed_data;
    signed_data.reserve(64 + rdatas.size() * 64);
    append_u16(signed_data, signature->type_covered);
    signed_data.push_back(signature->algorithm);
    signed_data.push_back(signature->labels);
    append_u32(signed_data, signature->original_ttl.value());
    append_u32(signed_data, signature->expiration.value());
    append_u32(signed_data, signature->inception.value());
    append_u16(signed_data, signature->key_tag);
    if (!append_name(signed_data, signer.view())) {
        return set_error(error, "invalid signer name");
    }
    for (const auto& rdata: rdatas) {
        if (!append_name(signed_data, signed_owner.view())) {
            return set_error(error, "invalid owner name");
        }
        append_u16(signed_data, static_cast<uint16_t>(expected_type));
        append_u16(signed_data, static_cast<uint16_t>(expected_class));
        append_u32(signed_data, signature->original_ttl.value());
        if (rdata.size() > 0xFFFF) {
            return set_error(error, "RDATA exceeds the maximum wire length");
        }
        append_u16(signed_data, static_cast<uint16_t>(rdata.size()));
        signed_data.insert(signed_data.end(), rdata.begin(), rdata.end());
    }

    return verify_signature(signature->algorithm, key->public_key, signature->signature, signed_data, error);
}

bool dnssec_validator::is_supported_algorithm(const uint8_t algorithm) noexcept {
    switch (algorithm) {
        case 5:
        case 7:
        case 8:
        case 10:
        case 13:
        case 14:
        case 15:
        case 16:
            return true;
        default:
            return false;
    }
}

vector<dns_record> dnssec_validator::default_trust_anchors() {
    dns_record anchor;
    anchor.name = ".";
    anchor.type = dns_record::DS;
    anchor.class_type = dns_class::internet;
    anchor.ttl = seconds{172800};
    anchor.data = "20326 8 2 E06D44B80B8F1D39A95C0B0D7C65D08458E880409BBC683457104237C7F8EC8D";
    anchor.rdata = {0x4F, 0x66, 0x08, 0x02, 0xE0, 0x6D, 0x44, 0xB8, 0x0B, 0x8F, 0x1D, 0x39,
                    0xA9, 0x5C, 0x0B, 0x0D, 0x7C, 0x65, 0xD0, 0x84, 0x58, 0xE8, 0x80, 0x40,
                    0x9B, 0xBC, 0x68, 0x34, 0x57, 0x10, 0x42, 0x37, 0xC7, 0xF8, 0xEC, 0x8D};
    vector<dns_record> anchors;
    anchors.push_back(move(anchor));
    return anchors;
}

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
