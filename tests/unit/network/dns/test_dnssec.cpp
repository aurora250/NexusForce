#include <NeForce/core/container/map.hpp>
#include <NeForce/core/encoding/base32.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/network/dns/dnssec.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <gtest/gtest.h>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
using namespace neforce;
using namespace neforce::dns;

namespace {
    void put_u16(byte_vector& bytes, const uint16_t value) {
        const uint16_t encoded = endian::host_to_network(value);
        bytes.insert(bytes.end(), reinterpret_cast<const byte_t*>(&encoded),
                     reinterpret_cast<const byte_t*>(&encoded) + 2);
    }

    void put_u32(byte_vector& bytes, const uint32_t value) {
        const uint32_t encoded = endian::host_to_network(value);
        bytes.insert(bytes.end(), reinterpret_cast<const byte_t*>(&encoded),
                     reinterpret_cast<const byte_t*>(&encoded) + 4);
    }

    const uint32_t test_now = static_cast<uint32_t>(system_clock::now().since_epoch().to_sec().count());
    constexpr dns_record::raw nsec3_type = static_cast<dns_record::raw>(50);

    void put_u16_2(byte_vector& bytes, const uint16_t value) {
        const uint16_t encoded = endian::host_to_network(value);
        bytes.insert(bytes.end(), reinterpret_cast<const byte_t*>(&encoded),
                     reinterpret_cast<const byte_t*>(&encoded) + 2);
    }

    void put_u32_2(byte_vector& bytes, const uint32_t value) {
        const uint32_t encoded = endian::host_to_network(value);
        bytes.insert(bytes.end(), reinterpret_cast<const byte_t*>(&encoded),
                     reinterpret_cast<const byte_t*>(&encoded) + 4);
    }

    void append_name_2(byte_vector& bytes, const string& name) {
        if (name.empty() || name == ".") {
            bytes.push_back(0);
            return;
        }
        size_t start = 0;
        for (;;) {
            const size_t dot = name.find('.', start);
            const size_t length = (dot == string::npos ? name.size() : dot) - start;
            bytes.push_back(static_cast<byte_t>(length));
            for (size_t i = 0; i < length; ++i) {
                char chr = name[start + i];
                if (chr >= 'A' && chr <= 'Z') {
                    chr = static_cast<char>(chr - 'A' + 'a');
                }
                bytes.push_back(static_cast<byte_t>(chr));
            }
            if (dot == string::npos) {
                break;
            }
            start = dot + 1;
        }
        bytes.push_back(0);
    }

    byte_vector name_wire(const string& name) {
        byte_vector bytes;
        append_name_2(bytes, name);
        return bytes;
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

    size_t label_count(const string& name) {
        if (name.empty()) {
            return 0;
        }
        size_t count = 1;
        for (const char chr: name) {
            if (chr == '.') {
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

    string hex_encode(const byte_vector& bytes) {
        constexpr string_view digits = "0123456789ABCDEF";
        string result;
        result.reserve(bytes.size() * 2);
        for (const byte_t byte: bytes) {
            result += digits[(byte >> 4) & 0x0F];
            result += digits[byte & 0x0F];
        }
        return result;
    }

    uint16_t reference_key_tag(const byte_vector& rdata) {
        uint32_t accumulator = 0;
        for (size_t i = 0; i < rdata.size(); ++i) {
            accumulator += (i & 1) == 0 ? static_cast<uint32_t>(rdata[i]) << 8 : static_cast<uint32_t>(rdata[i]);
        }
        accumulator += (accumulator >> 16) & 0xFFFF;
        return static_cast<uint16_t>(accumulator & 0xFFFF);
    }

    byte_vector digest_bytes(const byte_vector& data, const EVP_MD* md) {
        unsigned char output[EVP_MAX_MD_SIZE];
        unsigned int length = 0;
        if (EVP_Digest(data.data(), data.size(), output, &length, md, nullptr) != 1) {
            return {};
        }
        return {output, output + length};
    }

    struct test_key {
        EVP_PKEY* key{nullptr};
        uint8_t algorithm{0};
        byte_vector dnskey_rdata;

        test_key() = default;
        test_key(const test_key&) = delete;
        test_key& operator=(const test_key&) = delete;

        test_key(test_key&& other) noexcept :
        key(other.key),
        algorithm(other.algorithm),
        dnskey_rdata(_NEFORCE move(other.dnskey_rdata)) {
            other.key = nullptr;
        }

        test_key& operator=(test_key&& other) noexcept {
            if (this != &other) {
                if (key != nullptr) {
                    EVP_PKEY_free(key);
                }
                key = other.key;
                other.key = nullptr;
                algorithm = other.algorithm;
                dnskey_rdata = _NEFORCE move(other.dnskey_rdata);
            }
            return *this;
        }

        ~test_key() {
            if (key != nullptr) {
                EVP_PKEY_free(key);
            }
        }

        NEFORCE_NODISCARD uint16_t tag() const { return reference_key_tag(dnskey_rdata); }

        NEFORCE_NODISCARD bool valid() const { return key != nullptr && dnskey_rdata.size() > 4; }
    };

    test_key make_rsa_key(const uint8_t algorithm) {
        test_key result;
        result.algorithm = algorithm;
        result.key = EVP_PKEY_Q_keygen(nullptr, nullptr, "RSA", static_cast<size_t>(2048));
        if (result.key == nullptr) {
            return result;
        }
        BIGNUM* modulus = nullptr;
        BIGNUM* exponent = nullptr;
        if (EVP_PKEY_get_bn_param(result.key, OSSL_PKEY_PARAM_RSA_N, &modulus) != 1 ||
            EVP_PKEY_get_bn_param(result.key, OSSL_PKEY_PARAM_RSA_E, &exponent) != 1) {
            BN_free(modulus);
            BN_free(exponent);
            return result;
        }
        const int exponent_length = BN_num_bytes(exponent);
        const int modulus_length = BN_num_bytes(modulus);
        if (exponent_length <= 0 || modulus_length <= 0) {
            BN_free(modulus);
            BN_free(exponent);
            return result;
        }
        byte_vector public_key;
        if (exponent_length < 256) {
            public_key.push_back(static_cast<byte_t>(exponent_length));
        } else {
            public_key.push_back(0);
            put_u16_2(public_key, static_cast<uint16_t>(exponent_length));
        }
        const size_t exponent_offset = public_key.size();
        public_key.resize(exponent_offset + static_cast<size_t>(exponent_length));
        BN_bn2bin(exponent, public_key.data() + exponent_offset);
        const size_t modulus_offset = public_key.size();
        public_key.resize(modulus_offset + static_cast<size_t>(modulus_length));
        BN_bn2bin(modulus, public_key.data() + modulus_offset);
        BN_free(modulus);
        BN_free(exponent);

        byte_vector rdata;
        put_u16_2(rdata, 257);
        rdata.push_back(3);
        rdata.push_back(algorithm);
        rdata.insert(rdata.end(), public_key.begin(), public_key.end());
        result.dnskey_rdata = _NEFORCE move(rdata);
        return result;
    }

    test_key make_ec_key(const uint8_t algorithm, const char* curve) {
        test_key result;
        result.algorithm = algorithm;
        result.key = EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", curve);
        if (result.key == nullptr) {
            return result;
        }
        size_t length = 0;
        if (EVP_PKEY_get_octet_string_param(result.key, OSSL_PKEY_PARAM_PUB_KEY, nullptr, 0, &length) != 1 ||
            length < 2) {
            return result;
        }
        byte_vector point(length);
        if (EVP_PKEY_get_octet_string_param(result.key, OSSL_PKEY_PARAM_PUB_KEY, point.data(), point.size(), &length) !=
            1) {
            return result;
        }
        point.resize(length);
        byte_vector public_key(point.begin() + 1, point.end());

        byte_vector rdata;
        put_u16_2(rdata, 257);
        rdata.push_back(3);
        rdata.push_back(algorithm);
        rdata.insert(rdata.end(), public_key.begin(), public_key.end());
        result.dnskey_rdata = _NEFORCE move(rdata);
        return result;
    }

    test_key make_ed25519_key() {
        test_key result;
        result.algorithm = 15;
        result.key = EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519");
        if (result.key == nullptr) {
            return result;
        }
        size_t length = 0;
        if (EVP_PKEY_get_octet_string_param(result.key, OSSL_PKEY_PARAM_PUB_KEY, nullptr, 0, &length) != 1 ||
            length != 32) {
            return result;
        }
        byte_vector public_key(length);
        if (EVP_PKEY_get_octet_string_param(result.key, OSSL_PKEY_PARAM_PUB_KEY, public_key.data(), public_key.size(),
                                            &length) != 1) {
            return result;
        }
        byte_vector rdata;
        put_u16_2(rdata, 257);
        rdata.push_back(3);
        rdata.push_back(15);
        rdata.insert(rdata.end(), public_key.begin(), public_key.end());
        result.dnskey_rdata = move(rdata);
        return result;
    }

    test_key make_ed448_key() {
        test_key result;
        result.algorithm = 16;
        result.key = EVP_PKEY_Q_keygen(nullptr, nullptr, "ED448");
        if (result.key == nullptr) {
            return result;
        }
        size_t length = 0;
        if (EVP_PKEY_get_raw_public_key(result.key, nullptr, &length) != 1 || length != 57) {
            return result;
        }
        byte_vector public_key(length);
        if (EVP_PKEY_get_raw_public_key(result.key, public_key.data(), &length) != 1) {
            return result;
        }
        byte_vector rdata;
        put_u16_2(rdata, 257);
        rdata.push_back(3);
        rdata.push_back(16);
        rdata.insert(rdata.end(), public_key.begin(), public_key.end());
        result.dnskey_rdata = move(rdata);
        return result;
    }

    byte_vector sign_data(const test_key& key, const byte_vector& data) {
        const EVP_MD* md = nullptr;
        switch (key.algorithm) {
            case 5:
            case 7:
                md = EVP_sha1();
                break;
            case 8:
            case 13:
                md = EVP_sha256();
                break;
            case 10:
                md = EVP_sha512();
                break;
            case 14:
                md = EVP_sha384();
                break;
            default:
                break;
        }
        EVP_MD_CTX* context = EVP_MD_CTX_new();
        if (context == nullptr) {
            return {};
        }
        if (EVP_DigestSignInit(context, nullptr, md, nullptr, key.key) != 1) {
            EVP_MD_CTX_free(context);
            return {};
        }
        size_t length = 0;
        if (EVP_DigestSign(context, nullptr, &length, data.data(), data.size()) != 1) {
            EVP_MD_CTX_free(context);
            return {};
        }
        byte_vector signature(length);
        if (EVP_DigestSign(context, signature.data(), &length, data.data(), data.size()) != 1) {
            EVP_MD_CTX_free(context);
            return {};
        }
        signature.resize(length);
        EVP_MD_CTX_free(context);

        if (key.algorithm == 13 || key.algorithm == 14) {
            const size_t field_size = key.algorithm == 13 ? 32 : 48;
            const unsigned char* cursor = signature.data();
            ECDSA_SIG* ecdsa = d2i_ECDSA_SIG(nullptr, &cursor, static_cast<long>(signature.size()));
            if (ecdsa == nullptr) {
                return {};
            }
            byte_vector raw(field_size * 2);
            BN_bn2binpad(ECDSA_SIG_get0_r(ecdsa), raw.data(), static_cast<int>(field_size));
            BN_bn2binpad(ECDSA_SIG_get0_s(ecdsa), raw.data() + field_size, static_cast<int>(field_size));
            ECDSA_SIG_free(ecdsa);
            return raw;
        }
        return signature;
    }

    dns_record make_dnskey_record(const string& owner, const test_key& key) {
        dns_record record;
        record.name = owner;
        record.type = dns_record::DNSKEY;
        record.class_type = dns_class::internet;
        record.ttl = seconds{3600};
        record.rdata = key.dnskey_rdata;
        const byte_vector public_key(key.dnskey_rdata.begin() + 4, key.dnskey_rdata.end());
        record.data = string("257 3 ") + to_string(key.algorithm) + " " + base64_encode(public_key);
        return record;
    }

    dns_record make_ds_record(const string& owner, const byte_vector& dnskey_rdata, const uint16_t key_tag,
                              const uint8_t algorithm, const uint8_t digest_type, const bool corrupt = false) {
        const EVP_MD* md = digest_type == 1 ? EVP_sha1() : (digest_type == 2 ? EVP_sha256() : EVP_sha384());
        byte_vector digest = digest_bytes(dnskey_rdata, md);
        if (corrupt && !digest.empty()) {
            digest.front() ^= 0xFF;
        }
        dns_record record;
        record.name = owner;
        record.type = dns_record::DS;
        record.class_type = dns_class::internet;
        record.ttl = seconds{3600};
        put_u16_2(record.rdata, key_tag);
        record.rdata.push_back(algorithm);
        record.rdata.push_back(digest_type);
        record.rdata.insert(record.rdata.end(), digest.begin(), digest.end());
        record.data = to_string(key_tag) + " " + to_string(algorithm) + " " + to_string(digest_type) + " " +
                      hex_encode(digest);
        return record;
    }

    dns_record make_ds_record(const string& owner, const test_key& key, const uint8_t digest_type = 2,
                              const bool corrupt = false) {
        return make_ds_record(owner, key.dnskey_rdata, key.tag(), key.algorithm, digest_type, corrupt);
    }

    struct rrsig_params {
        string owner;
        string signer;
        dns_record::raw type{dns_record::A};
        dns_class class_type{dns_class::internet};
        uint16_t key_tag{0};
        uint8_t algorithm{0};
        uint8_t labels{0};
        seconds original_ttl{3600};
        uint32_t expiration{0};
        uint32_t inception{0};
        byte_vector signature;
    };

    dns_record make_rrsig_record(const rrsig_params& params) {
        dns_record record;
        record.name = params.owner;
        record.type = dns_record::RRSIG;
        record.class_type = params.class_type;
        record.ttl = params.original_ttl;
        put_u16_2(record.rdata, static_cast<uint16_t>(params.type));
        record.rdata.push_back(params.algorithm);
        record.rdata.push_back(params.labels);
        put_u32_2(record.rdata, params.original_ttl.count());
        put_u32_2(record.rdata, params.expiration);
        put_u32_2(record.rdata, params.inception);
        put_u16_2(record.rdata, params.key_tag);
        append_name_2(record.rdata, params.signer);
        record.rdata.insert(record.rdata.end(), params.signature.begin(), params.signature.end());
        record.data = to_string(static_cast<uint16_t>(params.type)) + " " + to_string(params.algorithm) + " " +
                      to_string(params.labels) + " " + to_string(params.original_ttl.count()) + " " +
                      to_string(params.expiration) + " " + to_string(params.inception) + " " +
                      to_string(params.key_tag) + " " + params.signer + " " + base64_encode(params.signature);
        return record;
    }

    void sort_rdatas(vector<byte_vector>& rdatas) {
        for (size_t i = 1; i < rdatas.size(); ++i) {
            byte_vector value = _NEFORCE move(rdatas[i]);
            size_t j = i;
            auto less = [](const byte_vector& lhs, const byte_vector& rhs) {
                const size_t common = lhs.size() < rhs.size() ? lhs.size() : rhs.size();
                for (size_t k = 0; k < common; ++k) {
                    if (lhs[k] != rhs[k]) {
                        return lhs[k] < rhs[k];
                    }
                }
                return lhs.size() < rhs.size();
            };
            while (j > 0 && less(value, rdatas[j - 1])) {
                rdatas[j] = _NEFORCE move(rdatas[j - 1]);
                --j;
            }
            rdatas[j] = _NEFORCE move(value);
        }
    }

    byte_vector make_signed_data(const rrsig_params& params, const vector<byte_vector>& rdatas) {
        byte_vector data;
        put_u16_2(data, static_cast<uint16_t>(params.type));
        data.push_back(params.algorithm);
        data.push_back(params.labels);
        put_u32_2(data, params.original_ttl.count());
        put_u32_2(data, params.expiration);
        put_u32_2(data, params.inception);
        put_u16_2(data, params.key_tag);
        append_name_2(data, params.signer);

        string signed_owner = params.owner;
        if (label_count(params.owner) > params.labels) {
            signed_owner = params.labels == 0 ? string("*") : "*." + last_labels(params.owner, params.labels);
        }
        vector<byte_vector> sorted = rdatas;
        sort_rdatas(sorted);
        for (const auto& rdata: sorted) {
            append_name_2(data, signed_owner);
            put_u16_2(data, static_cast<uint16_t>(params.type));
            put_u16_2(data, static_cast<uint16_t>(params.class_type));
            put_u32_2(data, params.original_ttl.count());
            put_u16_2(data, static_cast<uint16_t>(rdata.size()));
            data.insert(data.end(), rdata.begin(), rdata.end());
        }
        return data;
    }

    dns_record make_rrsig_at(const string& owner, const string& signer, const test_key& metadata_key,
                             const test_key& signing_key, const dns_record::raw type, const dns_class class_type,
                             const vector<byte_vector>& rdatas, const uint8_t labels, const uint32_t expiration,
                             const uint32_t inception) {
        rrsig_params params;
        params.owner = owner;
        params.signer = signer;
        params.type = type;
        params.class_type = class_type;
        params.key_tag = metadata_key.tag();
        params.algorithm = metadata_key.algorithm;
        params.labels = labels;
        params.original_ttl = seconds{3600};
        params.expiration = expiration;
        params.inception = inception;
        const auto data = make_signed_data(params, rdatas);
        params.signature = sign_data(signing_key, data);
        return make_rrsig_record(params);
    }

    dns_record make_rrsig_for(const string& owner, const string& signer, const test_key& key,
                              const dns_record::raw type, const dns_class class_type, const vector<byte_vector>& rdatas,
                              const uint8_t labels) {
        return make_rrsig_at(owner, signer, key, key, type, class_type, rdatas, labels, test_now + 86400,
                             test_now - 3600);
    }

    dns_record make_record(const string& owner, const dns_record::raw type, const byte_vector& rdata) {
        dns_record record;
        record.name = owner;
        record.type = type;
        record.class_type = dns_class::internet;
        record.ttl = seconds{3600};
        record.rdata = rdata;
        return record;
    }

    dns_record make_dnskey_with_flags(const string& owner, const test_key& key, const uint16_t flags) {
        byte_vector rdata = key.dnskey_rdata;
        if (rdata.size() >= 2) {
            rdata[0] = static_cast<byte_t>(flags >> 8);
            rdata[1] = static_cast<byte_t>(flags & 0xFF);
        }
        return make_record(owner, dns_record::DNSKEY, rdata);
    }

    dns_record make_key_with_tag(const test_key& original, const uint16_t desired_tag) {
        for (uint32_t attempt = 0; attempt < 300000; ++attempt) {
            byte_vector candidate = original.dnskey_rdata;
            candidate[candidate.size() - 1] = static_cast<byte_t>(attempt & 0xFF);
            candidate[candidate.size() - 2] = static_cast<byte_t>((attempt >> 8) & 0xFF);
            if (reference_key_tag(candidate) == desired_tag) {
                return make_record("", dns_record::DNSKEY, candidate);
            }
        }
        return {};
    }

    byte_vector make_type_bitmap(const vector<uint16_t>& types) {
        map<uint16_t, byte_vector> windows;
        for (const uint16_t type: types) {
            const uint16_t window = static_cast<uint16_t>(type / 256);
            const uint16_t bit = static_cast<uint16_t>(type % 256);
            byte_vector& block = windows[window];
            if (block.empty()) {
                block.resize(static_cast<size_t>(32), static_cast<byte_t>(0));
            }
            const size_t index = bit / 8;
            block[index] = static_cast<byte_t>(block[index] | static_cast<byte_t>(0x80U >> (bit % 8)));
        }
        byte_vector bitmap;
        for (const auto& item: windows) {
            size_t length = item.second.size();
            while (length > 0 && item.second[length - 1] == 0) {
                --length;
            }
            bitmap.push_back(static_cast<byte_t>(item.first));
            bitmap.push_back(static_cast<byte_t>(length));
            for (size_t i = 0; i < length; ++i) {
                bitmap.push_back(item.second[i]);
            }
        }
        return bitmap;
    }

    byte_vector nsec3_hash_value(const string& name, const byte_vector& salt, const uint16_t iterations) {
        byte_vector input = name_wire(name);
        input.insert(input.end(), salt.begin(), salt.end());
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int length = 0;
        EVP_Digest(input.data(), input.size(), digest, &length, EVP_sha1(), nullptr);
        for (uint16_t iteration = 0; iteration < iterations; ++iteration) {
            input.assign(digest, digest + length);
            input.insert(input.end(), salt.begin(), salt.end());
            EVP_Digest(input.data(), input.size(), digest, &length, EVP_sha1(), nullptr);
        }
        return {digest, digest + length};
    }

    string nsec3_label(const byte_vector& hash) {
        string encoded = base32::encode_hex(hash.view());
        const size_t padding = encoded.find('=');
        if (padding != string::npos) {
            encoded = encoded.substr(0, padding);
        }
        return encoded;
    }

    dns_record make_nsec_record(const string& owner, const string& next, const vector<uint16_t>& types) {
        byte_vector rdata = name_wire(next);
        const auto bitmap = make_type_bitmap(types);
        rdata.insert(rdata.end(), bitmap.begin(), bitmap.end());
        return make_record(owner, dns_record::NSEC, rdata);
    }

    dns_record make_nsec3_record(const string& owner, const uint8_t flags, const uint16_t iterations,
                                 const byte_vector& salt, const byte_vector& next_hash, const vector<uint16_t>& types) {
        byte_vector rdata;
        rdata.push_back(1);
        rdata.push_back(flags);
        put_u16_2(rdata, iterations);
        rdata.push_back(static_cast<byte_t>(salt.size()));
        rdata.insert(rdata.end(), salt.begin(), salt.end());
        rdata.push_back(static_cast<byte_t>(next_hash.size()));
        rdata.insert(rdata.end(), next_hash.begin(), next_hash.end());
        const auto bitmap = make_type_bitmap(types);
        rdata.insert(rdata.end(), bitmap.begin(), bitmap.end());
        return make_record(owner, nsec3_type, rdata);
    }

    dns_query_result make_denial_result(vector<dns_record> authorities, const bool nxdomain) {
        dns_query_result result;
        result.authorities = _NEFORCE move(authorities);
        if (nxdomain) {
            result.response_code = dns_response::name_error;
        }
        return result;
    }

    dns_query_result make_result(vector<dns_record> answers) {
        dns_query_result result;
        result.answers = _NEFORCE move(answers);
        return result;
    }

    string response_key(const string& name, const dns_record::raw type) {
        return name + "#" + to_string(static_cast<uint16_t>(type));
    }

    struct chain_environment {
        test_key root_key;
        test_key com_key;
        test_key example_key;
        map<string, dns_query_result> responses;
        shared_ptr<int> fetch_count;

        chain_environment() :
        root_key(make_rsa_key(8)),
        com_key(make_rsa_key(8)),
        example_key(make_rsa_key(8)),
        fetch_count(make_shared<int>(0)) {}
    };

    struct chain_options {
        bool corrupt_example_ds{false};
        bool wrong_answer_key{false};
        bool omit_com_ds{false};
        bool with_cname{false};
    };

    void build_chain(chain_environment& env, const chain_options& options) {
        const dns_record root_dnskey = make_dnskey_record("", env.root_key);
        const dns_record root_sig = make_rrsig_for("", "", env.root_key, dns_record::DNSKEY, dns_class::internet,
                                                   {env.root_key.dnskey_rdata}, 0);
        env.responses[response_key("", dns_record::DNSKEY)] = make_result({root_dnskey, root_sig});

        if (!options.omit_com_ds) {
            const dns_record com_ds = make_ds_record("com", env.com_key);
            const dns_record com_ds_sig =
                    make_rrsig_for("com", "", env.root_key, dns_record::DS, dns_class::internet, {com_ds.rdata}, 1);
            env.responses[response_key("com", dns_record::DS)] = make_result({com_ds, com_ds_sig});
        }

        const dns_record com_dnskey = make_dnskey_record("com", env.com_key);
        const dns_record com_sig = make_rrsig_for("com", "com", env.com_key, dns_record::DNSKEY, dns_class::internet,
                                                  {env.com_key.dnskey_rdata}, 1);
        env.responses[response_key("com", dns_record::DNSKEY)] = make_result({com_dnskey, com_sig});

        const dns_record example_ds = make_ds_record("example.com", env.example_key, 2, options.corrupt_example_ds);
        const dns_record example_ds_sig = make_rrsig_for("example.com", "com", env.com_key, dns_record::DS,
                                                         dns_class::internet, {example_ds.rdata}, 2);
        env.responses[response_key("example.com", dns_record::DS)] = make_result({example_ds, example_ds_sig});

        const dns_record example_dnskey = make_dnskey_record("example.com", env.example_key);
        const dns_record example_sig = make_rrsig_for("example.com", "example.com", env.example_key, dns_record::DNSKEY,
                                                      dns_class::internet, {env.example_key.dnskey_rdata}, 2);
        env.responses[response_key("example.com", dns_record::DNSKEY)] = make_result({example_dnskey, example_sig});
    }

    dns_query_result make_answer(chain_environment& env, const chain_options& options) {
        const byte_vector address = {192, 0, 2, 1};
        const dns_record a_record = make_record("www.example.com", dns_record::A, address);
        const dns_record a_sig = make_rrsig_at("www.example.com", "example.com", env.example_key,
                                               options.wrong_answer_key ? env.com_key : env.example_key, dns_record::A,
                                               dns_class::internet, {address}, 3, test_now + 86400, test_now - 3600);
        if (!options.with_cname) {
            return make_result({a_record, a_sig});
        }

        const string target = "host.example.com";
        const dns_record cname_record = make_record("www.example.com", dns_record::CNAME, name_wire(target));
        const dns_record cname_sig = make_rrsig_for("www.example.com", "example.com", env.example_key,
                                                    dns_record::CNAME, dns_class::internet, {name_wire(target)}, 3);
        const dns_record host_record = make_record(target, dns_record::A, address);
        const dns_record host_sig = make_rrsig_for(target, "example.com", env.example_key, dns_record::A,
                                                   dns_class::internet, {address}, 3);
        return make_result({cname_record, cname_sig, host_record, host_sig});
    }

    dnssec_fetch make_fetch(chain_environment& env) {
        return [&env](const string_view name, const dns_record::raw type) {
            ++*env.fetch_count;
            const auto found = env.responses.find(response_key(normalize_name(name), type));
            if (found != env.responses.end()) {
                return found->second;
            }
            return dns_query_result{};
        };
    }

    void expect_algorithm_verifies(const test_key& key) {
        const vector<byte_vector> rdatas = {{192, 0, 2, 1}, {192, 0, 2, 2}};
        vector<dns_record> rrset;
        for (const auto& rdata: rdatas) {
            rrset.push_back(make_record("www.example.com", dns_record::A, rdata));
        }
        const dns_record rrsig =
                make_rrsig_for("www.example.com", "example.com", key, dns_record::A, dns_class::internet, rdatas, 3);
        const dns_record dnskey = make_dnskey_record("example.com", key);
        string error;
        EXPECT_TRUE(dnssec_validator::verify_rrsig(rrset, rrsig, dnskey, test_now, &error));
        EXPECT_TRUE(error.empty());
    }

    vector<dns_record> make_nsec3_nxdomain_records(chain_environment& env, const uint8_t cover_flags) {
        const byte_vector salt;
        const auto closest_hash = nsec3_hash_value("example.com", salt, 0);
        const string closest_owner = nsec3_label(closest_hash) + ".example.com";
        const dns_record closest = make_nsec3_record(closest_owner, 0, 0, salt, closest_hash, {2, 6, 46, 48, 50});
        const dns_record closest_sig = make_rrsig_for(closest_owner, "example.com", env.example_key, nsec3_type,
                                                      dns_class::internet, {closest.rdata}, 3);
        const byte_vector zero(static_cast<size_t>(20), static_cast<byte_t>(0));
        const byte_vector ones(static_cast<size_t>(20), static_cast<byte_t>(0xFF));
        const string covering_owner = nsec3_label(zero) + ".example.com";
        const dns_record covering = make_nsec3_record(covering_owner, cover_flags, 0, salt, ones, {46, 50});
        const dns_record covering_sig = make_rrsig_for(covering_owner, "example.com", env.example_key, nsec3_type,
                                                       dns_class::internet, {covering.rdata}, 3);
        return {closest, closest_sig, covering, covering_sig};
    }
} // namespace


TEST(DnsDnssec, ParsesAuthenticatedDataFlag) {
    byte_vector response;
    put_u16(response, 0x1234);
    put_u16(response, 0x81A0);
    put_u16(response, 0);
    put_u16(response, 0);
    put_u16(response, 0);
    put_u16(response, 0);
    const auto result = dns_resolver::parse_response(response, 0x1234);
    EXPECT_TRUE(result.authenticated_data);
    EXPECT_TRUE(result.is_success());
}

TEST(DnsDnssec, RequirePolicyEnablesDoAndRejectsUnvalidatedByDefault) {
    dns_resolver resolver;
    EXPECT_FALSE(resolver.require_dnssec());
    resolver.set_require_dnssec(true);
    EXPECT_TRUE(resolver.require_dnssec());
}

TEST(DnssecKeys, ComputesKeyTagFromRfc4034) {
    dns_record dnskey;
    dnskey.type = dns_record::DNSKEY;
    dnskey.rdata = {0x01, 0x01, 0x03, 0x08, 0x03, 0x01, 0x00, 0x01, 0xAB, 0xCD, 0xEF, 0x12, 0x34};
    EXPECT_EQ(dnssec_validator::key_tag(dnskey), 0xD5EB);
    EXPECT_EQ(dnssec_validator::key_tag(dnskey), reference_key_tag(dnskey.rdata));

    const auto parsed = dnssec_validator::parse_dnskey(dnskey);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->flags, 257);
    EXPECT_EQ(parsed->protocol, 3);
    EXPECT_EQ(parsed->algorithm, 8);
    EXPECT_EQ(parsed->key_tag, 0xD5EB);
    ASSERT_EQ(parsed->public_key.size(), 9u);

    dnskey.rdata = {0x01, 0x01};
    EXPECT_EQ(dnssec_validator::key_tag(dnskey), 0);
}

TEST(DnssecKeys, ParsesWireAndPresentationFormats) {
    const byte_vector public_key = {0x03, 0x01, 0x00, 0x01, 0x10, 0x20, 0x30};
    dns_record dnskey;
    dnskey.type = dns_record::DNSKEY;
    put_u16_2(dnskey.rdata, 257);
    dnskey.rdata.push_back(3);
    dnskey.rdata.push_back(13);
    dnskey.rdata.insert(dnskey.rdata.end(), public_key.begin(), public_key.end());

    const auto wire_parsed = dnssec_validator::parse_dnskey(dnskey);
    ASSERT_TRUE(wire_parsed.has_value());
    EXPECT_EQ(wire_parsed->algorithm, 13);
    EXPECT_EQ(wire_parsed->public_key, public_key);

    dnskey.rdata.clear();
    dnskey.data = string("257 3 13 ") + base64_encode(public_key);
    const auto text_parsed = dnssec_validator::parse_dnskey(dnskey);
    ASSERT_TRUE(text_parsed.has_value());
    EXPECT_EQ(text_parsed->public_key, public_key);
    EXPECT_EQ(text_parsed->key_tag, wire_parsed->key_tag);

    dnskey.data = "257 3 13 !!!";
    EXPECT_FALSE(dnssec_validator::parse_dnskey(dnskey).has_value());

    dns_record ds;
    ds.type = dns_record::DS;
    ds.data = "20326 8 2 E06D44B80B8F1D39A95C0B0D7C65D08458E880409BBC683457104237C7F8EC8D";
    const auto ds_parsed = dnssec_validator::parse_ds(ds);
    ASSERT_TRUE(ds_parsed.has_value());
    EXPECT_EQ(ds_parsed->key_tag, 20326);
    EXPECT_EQ(ds_parsed->algorithm, 8);
    EXPECT_EQ(ds_parsed->digest_type, 2);
    ASSERT_EQ(ds_parsed->digest.size(), 32u);
    EXPECT_EQ(ds_parsed->digest[0], 0xE0);

    dns_record empty_ds;
    empty_ds.type = dns_record::DS;
    empty_ds.data = "20326 8 2 ZZZZ";
    EXPECT_FALSE(dnssec_validator::parse_ds(empty_ds).has_value());
}

TEST(DnssecKeys, ParsesRrsigWireAndPresentationFormats) {
    const byte_vector signature = {0x01, 0x02, 0x03, 0x04};
    rrsig_params params;
    params.owner = "www.example.com";
    params.signer = "example.com";
    params.type = dns_record::A;
    params.key_tag = 12345;
    params.algorithm = 8;
    params.labels = 3;
    params.expiration = test_now + 86400;
    params.inception = test_now - 3600;
    params.signature = signature;
    const dns_record record = make_rrsig_record(params);

    const auto wire_parsed = dnssec_validator::parse_rrsig(record);
    ASSERT_TRUE(wire_parsed.has_value());
    EXPECT_EQ(wire_parsed->type_covered, dns_record::A);
    EXPECT_EQ(wire_parsed->algorithm, 8);
    EXPECT_EQ(wire_parsed->labels, 3);
    EXPECT_EQ(wire_parsed->key_tag, 12345);
    EXPECT_EQ(wire_parsed->signer, "example.com");
    EXPECT_EQ(wire_parsed->signature, signature);

    dns_record text_record = record;
    text_record.rdata.clear();
    const auto text_parsed = dnssec_validator::parse_rrsig(text_record);
    ASSERT_TRUE(text_parsed.has_value());
    EXPECT_EQ(text_parsed->signer, "example.com");
    EXPECT_EQ(text_parsed->signature, signature);

    dns_record truncated;
    truncated.type = dns_record::RRSIG;
    truncated.rdata = {0x00, 0x01, 0x08};
    EXPECT_FALSE(dnssec_validator::parse_rrsig(truncated).has_value());
}

TEST(DnssecAlgorithms, VerifiesRsaEcdsaAndEd25519) {
    const test_key rsa = make_rsa_key(8);
    ASSERT_TRUE(rsa.valid());
    expect_algorithm_verifies(rsa);

    const test_key ecdsa = make_ec_key(13, "P-256");
    ASSERT_TRUE(ecdsa.valid());
    expect_algorithm_verifies(ecdsa);

    const test_key ed25519 = make_ed25519_key();
    ASSERT_TRUE(ed25519.valid());
    expect_algorithm_verifies(ed25519);
}

TEST(DnssecAlgorithms, VerifiesAdditionalSupportedAlgorithms) {
    const test_key rsa_sha1 = make_rsa_key(5);
    ASSERT_TRUE(rsa_sha1.valid());
    expect_algorithm_verifies(rsa_sha1);

    const test_key rsa_sha1_alternate = make_rsa_key(7);
    ASSERT_TRUE(rsa_sha1_alternate.valid());
    expect_algorithm_verifies(rsa_sha1_alternate);

    const test_key rsa_sha512 = make_rsa_key(10);
    ASSERT_TRUE(rsa_sha512.valid());
    expect_algorithm_verifies(rsa_sha512);

    const test_key ecdsa_p384 = make_ec_key(14, "P-384");
    ASSERT_TRUE(ecdsa_p384.valid());
    expect_algorithm_verifies(ecdsa_p384);

    EXPECT_TRUE(dnssec_validator::is_supported_algorithm(5));
    EXPECT_TRUE(dnssec_validator::is_supported_algorithm(7));
    EXPECT_TRUE(dnssec_validator::is_supported_algorithm(8));
    EXPECT_TRUE(dnssec_validator::is_supported_algorithm(10));
    EXPECT_TRUE(dnssec_validator::is_supported_algorithm(13));
    EXPECT_TRUE(dnssec_validator::is_supported_algorithm(14));
    EXPECT_TRUE(dnssec_validator::is_supported_algorithm(15));
    EXPECT_TRUE(dnssec_validator::is_supported_algorithm(16));
    EXPECT_FALSE(dnssec_validator::is_supported_algorithm(1));
    EXPECT_FALSE(dnssec_validator::is_supported_algorithm(3));
    EXPECT_FALSE(dnssec_validator::is_supported_algorithm(12));
    EXPECT_FALSE(dnssec_validator::is_supported_algorithm(99));
}

TEST(DnssecAlgorithms, VerifiesEd448) {
    const test_key ed448 = make_ed448_key();
    ASSERT_TRUE(ed448.valid());
    ASSERT_EQ(ed448.dnskey_rdata.size(), 61u);
    expect_algorithm_verifies(ed448);
}

TEST(DnssecAlgorithms, RejectsInvalidEd448Signatures) {
    const test_key key = make_ed448_key();
    ASSERT_TRUE(key.valid());
    const test_key wrong = make_ed448_key();
    ASSERT_TRUE(wrong.valid());

    const vector<byte_vector> rdatas = {{192, 0, 2, 16}};
    vector<dns_record> rrset;
    for (const auto& rdata: rdatas) {
        rrset.push_back(make_record("www.example.com", dns_record::A, rdata));
    }
    const dns_record rrsig =
            make_rrsig_for("www.example.com", "example.com", key, dns_record::A, dns_class::internet, rdatas, 3);
    const dns_record dnskey = make_dnskey_record("example.com", key);
    const dns_record wrong_dnskey = make_dnskey_record("example.com", wrong);
    string error;
    EXPECT_FALSE(dnssec_validator::verify_rrsig(rrset, rrsig, wrong_dnskey, test_now, &error));
    EXPECT_FALSE(error.empty());

    dns_record tampered = rrsig;
    tampered.rdata.back() ^= 0x01;
    EXPECT_FALSE(dnssec_validator::verify_rrsig(rrset, tampered, dnskey, test_now, &error));
    EXPECT_FALSE(error.empty());
}

TEST(DnssecRrsig, RejectsTamperedDataAndWrongKey) {
    const test_key key = make_rsa_key(8);
    ASSERT_TRUE(key.valid());
    const test_key wrong = make_rsa_key(8);
    ASSERT_TRUE(wrong.valid());

    const vector<byte_vector> rdatas = {{192, 0, 2, 1}, {192, 0, 2, 2}};
    vector<dns_record> rrset;
    for (const auto& rdata: rdatas) {
        rrset.push_back(make_record("www.example.com", dns_record::A, rdata));
    }
    const dns_record rrsig =
            make_rrsig_for("www.example.com", "example.com", key, dns_record::A, dns_class::internet, rdatas, 3);
    const dns_record dnskey = make_dnskey_record("example.com", key);

    vector<dns_record> tampered = rrset;
    tampered[1].rdata[3] ^= 0x01;
    string error;
    EXPECT_FALSE(dnssec_validator::verify_rrsig(tampered, rrsig, dnskey, test_now, &error));
    EXPECT_FALSE(error.empty());

    const dns_record wrong_dnskey = make_dnskey_record("example.com", wrong);
    EXPECT_FALSE(dnssec_validator::verify_rrsig(rrset, rrsig, wrong_dnskey, test_now, &error));
    EXPECT_FALSE(error.empty());

    EXPECT_TRUE(dnssec_validator::verify_rrsig(rrset, rrsig, dnskey, test_now, &error));
    EXPECT_TRUE(error.empty());
}

TEST(DnssecRrsig, EnforcesValidityWindowWithClockSkew) {
    const test_key key = make_ec_key(13, "P-256");
    ASSERT_TRUE(key.valid());
    const vector<byte_vector> rdatas = {{192, 0, 2, 1}};
    const vector<dns_record> rrset = {make_record("www.example.com", dns_record::A, rdatas.front())};
    const dns_record dnskey = make_dnskey_record("example.com", key);

    const dns_record expired = make_rrsig_at("www.example.com", "example.com", key, key, dns_record::A,
                                             dns_class::internet, rdatas, 3, test_now - 1000, test_now - 5000);
    string error;
    EXPECT_FALSE(dnssec_validator::verify_rrsig(rrset, expired, dnskey, test_now, &error));
    EXPECT_NE(error.find("expired"), string::npos);

    const dns_record future = make_rrsig_at("www.example.com", "example.com", key, key, dns_record::A,
                                            dns_class::internet, rdatas, 3, test_now + 5000, test_now + 1000);
    EXPECT_FALSE(dnssec_validator::verify_rrsig(rrset, future, dnskey, test_now, &error));
    EXPECT_NE(error.find("not yet"), string::npos);

    const dns_record within_skew = make_rrsig_at("www.example.com", "example.com", key, key, dns_record::A,
                                                 dns_class::internet, rdatas, 3, test_now - 100, test_now + 200);
    EXPECT_TRUE(dnssec_validator::verify_rrsig(rrset, within_skew, dnskey, test_now, &error));
}

TEST(DnssecRrsig, VerifiesWildcardExpandedOwner) {
    const test_key key = make_ec_key(13, "P-256");
    ASSERT_TRUE(key.valid());
    const vector<byte_vector> rdatas = {{192, 0, 2, 9}};
    const vector<dns_record> rrset = {make_record("a.example.com", dns_record::A, rdatas.front())};
    const dns_record rrsig =
            make_rrsig_for("a.example.com", "example.com", key, dns_record::A, dns_class::internet, rdatas, 2);
    const dns_record dnskey = make_dnskey_record("example.com", key);
    string error;
    EXPECT_TRUE(dnssec_validator::verify_rrsig(rrset, rrsig, dnskey, test_now, &error));

    const dns_record wrong_labels =
            make_rrsig_for("a.example.com", "example.com", key, dns_record::A, dns_class::internet, rdatas, 4);
    EXPECT_FALSE(dnssec_validator::verify_rrsig(rrset, wrong_labels, dnskey, test_now, &error));
}

TEST(DnssecRrsig, RejectsUnsupportedAlgorithmAndMalformedInput) {
    const test_key key = make_rsa_key(8);
    ASSERT_TRUE(key.valid());
    const vector<byte_vector> rdatas = {{192, 0, 2, 1}};
    const vector<dns_record> rrset = {make_record("www.example.com", dns_record::A, rdatas.front())};

    rrsig_params params;
    params.owner = "www.example.com";
    params.signer = "example.com";
    params.type = dns_record::A;
    params.key_tag = key.tag();
    params.algorithm = 99;
    params.labels = 3;
    params.expiration = test_now + 3600;
    params.inception = test_now - 3600;
    params.signature = {0x01};
    const dns_record record = make_rrsig_record(params);
    string error;
    EXPECT_FALSE(
            dnssec_validator::verify_rrsig(rrset, record, make_dnskey_record("example.com", key), test_now, &error));
    EXPECT_NE(error.find("unsupported"), string::npos);

    EXPECT_FALSE(dnssec_validator::verify_rrsig({}, record, make_dnskey_record("example.com", key), test_now, &error));
}

TEST(DnssecDs, VerifiesDigestsAndKeyTag) {
    const test_key key = make_rsa_key(8);
    ASSERT_TRUE(key.valid());
    const dns_record dnskey = make_dnskey_record("example.com", key);

    for (const uint8_t digest_type: {static_cast<uint8_t>(1), static_cast<uint8_t>(2), static_cast<uint8_t>(4)}) {
        const dns_record ds = make_ds_record("example.com", key, digest_type);
        EXPECT_TRUE(dnssec_validator::verify_ds(ds, dnskey));
    }
    EXPECT_FALSE(dnssec_validator::verify_ds(make_ds_record("example.com", key, 2, true), dnskey));

    const dns_record wrong_tag = make_ds_record("example.com", key.dnskey_rdata, key.tag() + 1, key.algorithm, 2);
    EXPECT_FALSE(dnssec_validator::verify_ds(wrong_tag, dnskey));

    const dns_record wrong_algorithm = make_ds_record("example.com", key.dnskey_rdata, key.tag(), 10, 2);
    EXPECT_FALSE(dnssec_validator::verify_ds(wrong_algorithm, dnskey));

    const dns_record unsupported_digest = make_ds_record("example.com", key.dnskey_rdata, key.tag(), key.algorithm, 3);
    EXPECT_FALSE(dnssec_validator::verify_ds(unsupported_digest, dnskey));

    dns_record text_dnskey = dnskey;
    text_dnskey.rdata.clear();
    dns_record text_ds = make_ds_record("example.com", key);
    text_ds.rdata.clear();
    EXPECT_TRUE(dnssec_validator::verify_ds(text_ds, text_dnskey));
}

TEST(DnssecTrustAnchors, ProvidesRootKsk2017) {
    const auto anchors = dnssec_validator::default_trust_anchors();
    ASSERT_EQ(anchors.size(), 1u);
    EXPECT_EQ(anchors.front().type, dns_record::DS);
    const auto ds = dnssec_validator::parse_ds(anchors.front());
    ASSERT_TRUE(ds.has_value());
    EXPECT_EQ(ds->key_tag, 20326);
    EXPECT_EQ(ds->algorithm, 8);
    EXPECT_EQ(ds->digest_type, 2);
    ASSERT_EQ(ds->digest.size(), 32u);
    EXPECT_EQ(ds->digest[0], 0xE0);
    EXPECT_EQ(ds->digest[31], 0x8D);
}

TEST(DnssecChain, ValidatesRootComExampleAnswer) {
    chain_environment env;
    ASSERT_TRUE(env.root_key.valid());
    ASSERT_TRUE(env.com_key.valid());
    ASSERT_TRUE(env.example_key.valid());
    build_chain(env, {});
    const auto answer = make_answer(env, {});
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result = validator.validate(answer, "www.example.com", dns_record::A);
    EXPECT_TRUE(result.secure);
    EXPECT_FALSE(result.bogus);
    EXPECT_TRUE(result.reason.empty());

    const int fetched = *env.fetch_count;
    const auto cached = validator.validate(answer, "www.example.com", dns_record::A);
    EXPECT_TRUE(cached.secure);
    EXPECT_EQ(*env.fetch_count, fetched);
}

TEST(DnssecChain, FollowsCnameChain) {
    chain_environment env;
    ASSERT_TRUE(env.example_key.valid());
    build_chain(env, {});
    chain_options options;
    options.with_cname = true;
    const auto answer = make_answer(env, options);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result = validator.validate(answer, "www.example.com", dns_record::A);
    EXPECT_TRUE(result.secure);
    EXPECT_FALSE(result.bogus);
}

TEST(DnssecChain, DetectsCorruptedDsDigest) {
    chain_environment env;
    ASSERT_TRUE(env.example_key.valid());
    chain_options options;
    options.corrupt_example_ds = true;
    build_chain(env, options);
    const auto answer = make_answer(env, {});
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result = validator.validate(answer, "www.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
    EXPECT_FALSE(result.reason.empty());
}

TEST(DnssecChain, DetectsAnswerSignedByWrongKey) {
    chain_environment env;
    ASSERT_TRUE(env.example_key.valid());
    build_chain(env, {});
    chain_options options;
    options.wrong_answer_key = true;
    const auto answer = make_answer(env, options);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result = validator.validate(answer, "www.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
}

TEST(DnssecChain, ReportsInsecureWithoutDelegation) {
    chain_environment env;
    ASSERT_TRUE(env.com_key.valid());
    chain_options options;
    options.omit_com_ds = true;
    build_chain(env, options);
    const auto answer = make_answer(env, {});
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result = validator.validate(answer, "www.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_FALSE(result.bogus);
    EXPECT_EQ(result.reason, "insecure");
}

TEST(DnssecDenial, AuthenticatesNsecNodata) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    const dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {nsec.rdata}, 3);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result =
            validator.validate(make_denial_result({nsec, nsec_sig}, false), "host.example.com", dns_record::A);
    EXPECT_TRUE(result.secure);
    EXPECT_FALSE(result.bogus);
}

TEST(DnssecDenial, AuthenticatesNsecNxdomain) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    const dns_record cover = make_nsec_record("a.example.com", "z.example.com", {46, 47});
    const dns_record cover_sig = make_rrsig_for("a.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                dns_class::internet, {cover.rdata}, 3);
    const dns_record wildcard = make_nsec_record("example.com", "a.example.com", {2, 6, 46, 47, 48});
    const dns_record wildcard_sig = make_rrsig_for("example.com", "example.com", env.example_key, dns_record::NSEC,
                                                   dns_class::internet, {wildcard.rdata}, 2);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result = validator.validate(make_denial_result({cover, cover_sig, wildcard, wildcard_sig}, true),
                                           "missing.example.com", dns_record::A);
    EXPECT_TRUE(result.secure);
    EXPECT_FALSE(result.bogus);
}

TEST(DnssecDenial, RejectsNsecBitmapContradiction) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    const dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {1, 46, 47});
    const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {nsec.rdata}, 3);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result =
            validator.validate(make_denial_result({nsec, nsec_sig}, false), "host.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
}

TEST(DnssecDenial, RejectsTamperedNsecSignature) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    const dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                         dns_class::internet, {nsec.rdata}, 3);
    nsec_sig.rdata.back() ^= 0x01;
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result =
            validator.validate(make_denial_result({nsec, nsec_sig}, false), "host.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
}

TEST(DnssecDenial, AuthenticatesNsec3Nodata) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    const byte_vector salt;
    const auto owner_hash = nsec3_hash_value("host.example.com", salt, 0);
    const string owner = nsec3_label(owner_hash) + ".example.com";
    const dns_record nsec3 =
            make_nsec3_record(owner, 0, 0, salt, nsec3_hash_value("zzz.example.com", salt, 0), {28, 46, 50});
    const dns_record nsec3_sig =
            make_rrsig_for(owner, "example.com", env.example_key, nsec3_type, dns_class::internet, {nsec3.rdata}, 3);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result =
            validator.validate(make_denial_result({nsec3, nsec3_sig}, false), "host.example.com", dns_record::A);
    EXPECT_TRUE(result.secure);
    EXPECT_FALSE(result.bogus);
}

TEST(DnssecDenial, AuthenticatesNsec3Nxdomain) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result = validator.validate(make_denial_result(make_nsec3_nxdomain_records(env, 0), true),
                                           "missing.example.com", dns_record::A);
    EXPECT_TRUE(result.secure);
    EXPECT_FALSE(result.bogus);
}

TEST(DnssecDenial, ReportsInsecureForNsec3OptOut) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result = validator.validate(make_denial_result(make_nsec3_nxdomain_records(env, 1), true),
                                           "missing.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_FALSE(result.bogus);
    EXPECT_NE(result.reason.find("opt-out"), string::npos);
}

TEST(DnssecDenial, ReportsInsecureForOptOutDsNodata) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    const byte_vector salt;
    const auto owner_hash = nsec3_hash_value("child.example.com", salt, 0);
    const string owner = nsec3_label(owner_hash) + ".example.com";
    const dns_record nsec3 =
            make_nsec3_record(owner, 1, 0, salt, nsec3_hash_value("zzz.example.com", salt, 0), {2, 46, 50});
    const dns_record nsec3_sig =
            make_rrsig_for(owner, "example.com", env.example_key, nsec3_type, dns_class::internet, {nsec3.rdata}, 3);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result =
            validator.validate(make_denial_result({nsec3, nsec3_sig}, false), "child.example.com", dns_record::DS);
    EXPECT_FALSE(result.secure);
    EXPECT_FALSE(result.bogus);
    EXPECT_NE(result.reason.find("opt-out"), string::npos);
}

TEST(DnssecDenial, RejectsTamperedOptOutSignature) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    auto records = make_nsec3_nxdomain_records(env, 1);
    records.back().rdata.back() ^= 0x01;
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result =
            validator.validate(make_denial_result(_NEFORCE move(records), true), "missing.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
}

TEST(DnssecDenial, ReportsInsecureForIncompleteOptOutNxdomain) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    const byte_vector salt;
    const auto closest_hash = nsec3_hash_value("example.com", salt, 0);
    const string closest_owner = nsec3_label(closest_hash) + ".example.com";
    const dns_record closest = make_nsec3_record(closest_owner, 1, 0, salt, closest_hash, {2, 6, 46, 50});
    const dns_record closest_sig = make_rrsig_for(closest_owner, "example.com", env.example_key, nsec3_type,
                                                  dns_class::internet, {closest.rdata}, 3);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result =
            validator.validate(make_denial_result({closest, closest_sig}, true), "missing.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_FALSE(result.bogus);
    EXPECT_NE(result.reason.find("opt-out"), string::npos);
}

TEST(DnssecDenial, RejectsNsec3BitmapContradiction) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    const byte_vector salt;
    const auto owner_hash = nsec3_hash_value("host.example.com", salt, 0);
    const string owner = nsec3_label(owner_hash) + ".example.com";
    const dns_record nsec3 =
            make_nsec3_record(owner, 0, 0, salt, nsec3_hash_value("zzz.example.com", salt, 0), {1, 46, 50});
    const dns_record nsec3_sig =
            make_rrsig_for(owner, "example.com", env.example_key, nsec3_type, dns_class::internet, {nsec3.rdata}, 3);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result =
            validator.validate(make_denial_result({nsec3, nsec3_sig}, false), "host.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
}

TEST(DnssecDenial, RejectsTamperedNsec3Signature) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    const byte_vector salt;
    const auto owner_hash = nsec3_hash_value("host.example.com", salt, 0);
    const string owner = nsec3_label(owner_hash) + ".example.com";
    const dns_record nsec3 =
            make_nsec3_record(owner, 0, 0, salt, nsec3_hash_value("zzz.example.com", salt, 0), {28, 46, 50});
    dns_record nsec3_sig =
            make_rrsig_for(owner, "example.com", env.example_key, nsec3_type, dns_class::internet, {nsec3.rdata}, 3);
    nsec3_sig.rdata.back() ^= 0x01;
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result =
            validator.validate(make_denial_result({nsec3, nsec3_sig}, false), "host.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
}

TEST(DnssecDenial, AcceptsLargeNsec3Iterations) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    for (const uint16_t iterations: {static_cast<uint16_t>(3000), static_cast<uint16_t>(5000)}) {
        SCOPED_TRACE(iterations);
        const byte_vector salt;
        const auto owner_hash = nsec3_hash_value("host.example.com", salt, iterations);
        const string owner = nsec3_label(owner_hash) + ".example.com";
        const dns_record nsec3 = make_nsec3_record(owner, 0, iterations, salt,
                                                   nsec3_hash_value("zzz.example.com", salt, iterations), {28, 46, 50});
        const dns_record nsec3_sig = make_rrsig_for(owner, "example.com", env.example_key, nsec3_type,
                                                    dns_class::internet, {nsec3.rdata}, 3);
        const auto result =
                validator.validate(make_denial_result({nsec3, nsec3_sig}, false), "host.example.com", dns_record::A);
        EXPECT_TRUE(result.secure);
        EXPECT_FALSE(result.bogus);
    }
}

TEST(DnssecDenial, ReportsInsecureWhenDenialRecordsAreMissing) {
    dnssec_validator validator(dnssec_fetch{});
    dns_query_result nxdomain;
    nxdomain.response_code = dns_response::name_error;
    const auto nxdomain_result = validator.validate(nxdomain, "missing.example.com", dns_record::A);
    EXPECT_FALSE(nxdomain_result.secure);
    EXPECT_FALSE(nxdomain_result.bogus);
    EXPECT_EQ(nxdomain_result.reason, "insecure");

    dns_query_result nodata;
    const auto nodata_result = validator.validate(nodata, "www.example.com", dns_record::AAAA);
    EXPECT_FALSE(nodata_result.secure);
    EXPECT_FALSE(nodata_result.bogus);
    EXPECT_EQ(nodata_result.reason, "insecure");
}

TEST(DnssecTrustAnchorStore, AcceptsDsAndDnskeyAnchors) {
    const test_key key = make_rsa_key(8);
    ASSERT_TRUE(key.valid());
    dns_trust_anchor_store ds_store(seconds{1000}, {make_ds_record("", key)});
    ASSERT_EQ(ds_store.anchors().size(), 1u);
    EXPECT_EQ(ds_store.anchors().front().type, dns_record::DS);
    EXPECT_EQ(ds_store.state_for(key.tag(), 8), dns_trust_anchor_store::anchor_state::valid);

    dns_trust_anchor_store dnskey_store(seconds{1000}, {make_dnskey_record("", key)});
    ASSERT_EQ(dnskey_store.anchors().size(), 1u);
    EXPECT_EQ(dnskey_store.anchors().front().type, dns_record::DNSKEY);
    EXPECT_EQ(dnskey_store.state_for(key.tag(), 8), dns_trust_anchor_store::anchor_state::valid);
}

TEST(DnssecTrustAnchorStore, AddsKeyAfterContinuousHoldDown) {
    const test_key anchor = make_rsa_key(8);
    const test_key candidate = make_rsa_key(8);
    ASSERT_TRUE(anchor.valid());
    ASSERT_TRUE(candidate.valid());
    dns_trust_anchor_store store(seconds{1000}, {make_ds_record("", anchor)});
    const vector<dns_record> rrset = {make_dnskey_with_flags("", anchor, 257),
                                      make_dnskey_with_flags("", candidate, 257)};

    EXPECT_EQ(store.observe(rrset, 100).size(), 1u);
    EXPECT_EQ(store.state_for(candidate.tag(), 8), dns_trust_anchor_store::anchor_state::add_pending);
    EXPECT_EQ(store.observe(rrset, 1099).size(), 1u);
    EXPECT_EQ(store.state_for(candidate.tag(), 8), dns_trust_anchor_store::anchor_state::add_pending);

    const auto anchors = store.observe(rrset, 1100);
    EXPECT_EQ(anchors.size(), 2u);
    EXPECT_EQ(store.state_for(candidate.tag(), 8), dns_trust_anchor_store::anchor_state::valid);
}

TEST(DnssecTrustAnchorStore, ResetsPendingKeyWhenObservationGaps) {
    const test_key anchor = make_rsa_key(8);
    const test_key candidate = make_rsa_key(8);
    ASSERT_TRUE(anchor.valid());
    ASSERT_TRUE(candidate.valid());
    dns_trust_anchor_store store(seconds{1000}, {make_ds_record("", anchor)});
    const vector<dns_record> with_candidate = {make_dnskey_with_flags("", anchor, 257),
                                               make_dnskey_with_flags("", candidate, 257)};
    const vector<dns_record> anchor_only = {make_dnskey_with_flags("", anchor, 257)};

    store.observe(with_candidate, 100);
    EXPECT_EQ(store.state_for(candidate.tag(), 8), dns_trust_anchor_store::anchor_state::add_pending);
    store.observe(anchor_only, 200);
    EXPECT_EQ(store.state_for(candidate.tag(), 8), dns_trust_anchor_store::anchor_state::removed);

    store.observe(with_candidate, 300);
    EXPECT_EQ(store.state_for(candidate.tag(), 8), dns_trust_anchor_store::anchor_state::add_pending);
    store.observe(with_candidate, 1299);
    EXPECT_EQ(store.state_for(candidate.tag(), 8), dns_trust_anchor_store::anchor_state::add_pending);
    store.observe(with_candidate, 1300);
    EXPECT_EQ(store.state_for(candidate.tag(), 8), dns_trust_anchor_store::anchor_state::valid);
}

TEST(DnssecTrustAnchorStore, RemovesRevokedAnchorAfterHoldDown) {
    const test_key anchor = make_rsa_key(8);
    ASSERT_TRUE(anchor.valid());
    dns_trust_anchor_store store(seconds{1000}, {make_ds_record("", anchor)});
    const vector<dns_record> revoked = {make_dnskey_with_flags("", anchor, 257 | 0x0080)};

    EXPECT_TRUE(store.observe(revoked, 1000).empty());
    EXPECT_EQ(store.state_for(anchor.tag(), 8), dns_trust_anchor_store::anchor_state::remove_pending);
    EXPECT_TRUE(store.observe(revoked, 1999).empty());
    EXPECT_EQ(store.state_for(anchor.tag(), 8), dns_trust_anchor_store::anchor_state::remove_pending);
    EXPECT_TRUE(store.observe(revoked, 2000).empty());
    EXPECT_EQ(store.state_for(anchor.tag(), 8), dns_trust_anchor_store::anchor_state::removed);
}

TEST(DnssecTrustAnchorStore, RejectsContradictoryAndRevokedUnknownKeys) {
    const test_key anchor = make_rsa_key(8);
    ASSERT_TRUE(anchor.valid());
    dns_trust_anchor_store store(seconds{1000}, {make_ds_record("", anchor)});

    const dns_record fake = make_key_with_tag(anchor, anchor.tag());
    ASSERT_FALSE(fake.rdata.empty());
    store.observe({make_dnskey_with_flags("", anchor, 257), fake}, 100);
    EXPECT_EQ(store.anchors().size(), 1u);
    EXPECT_EQ(store.state_for(anchor.tag(), 8), dns_trust_anchor_store::anchor_state::valid);

    store.observe({fake}, 5000);
    EXPECT_EQ(store.anchors().size(), 1u);
    EXPECT_EQ(store.state_for(anchor.tag(), 8), dns_trust_anchor_store::anchor_state::valid);

    const test_key unknown = make_rsa_key(8);
    ASSERT_TRUE(unknown.valid());
    store.observe({make_dnskey_with_flags("", anchor, 257), make_dnskey_with_flags("", unknown, 257 | 0x0080)}, 5000);
    EXPECT_EQ(store.anchors().size(), 1u);
}

TEST(DnssecNegativeCache, ReusesValidatedNsecNodata) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    const dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {nsec.rdata}, 3);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto first =
            validator.validate(make_denial_result({nsec, nsec_sig}, false), "host.example.com", dns_record::A);
    ASSERT_TRUE(first.secure);

    dns_query_result cached_response;
    const auto second = validator.validate(cached_response, "host.example.com", dns_record::A);
    EXPECT_TRUE(second.secure);
    EXPECT_FALSE(second.bogus);

    const auto other_type = validator.validate(cached_response, "host.example.com", dns_record::AAAA);
    EXPECT_FALSE(other_type.secure);
    EXPECT_FALSE(other_type.bogus);

    const auto absent_type = validator.validate(cached_response, "host.example.com", dns_record::MX);
    EXPECT_TRUE(absent_type.secure);
    EXPECT_FALSE(absent_type.bogus);
}

TEST(DnssecNegativeCache, ReusesValidatedNsecNxdomain) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    const dns_record cover = make_nsec_record("a.example.com", "z.example.com", {46, 47});
    const dns_record cover_sig = make_rrsig_for("a.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                dns_class::internet, {cover.rdata}, 3);
    const dns_record wildcard = make_nsec_record("example.com", "a.example.com", {2, 6, 46, 47, 48});
    const dns_record wildcard_sig = make_rrsig_for("example.com", "example.com", env.example_key, dns_record::NSEC,
                                                   dns_class::internet, {wildcard.rdata}, 2);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto first = validator.validate(make_denial_result({cover, cover_sig, wildcard, wildcard_sig}, true),
                                          "missing.example.com", dns_record::A);
    ASSERT_TRUE(first.secure);

    dns_query_result cached_response;
    cached_response.response_code = dns_response::name_error;
    const auto second = validator.validate(cached_response, "missing.example.com", dns_record::A);
    EXPECT_TRUE(second.secure);
    EXPECT_FALSE(second.bogus);

    dns_query_result aggressive_response;
    aggressive_response.response_code = dns_response::name_error;
    const auto aggressive = validator.validate(aggressive_response, "other.example.com", dns_record::A);
    EXPECT_TRUE(aggressive.secure);
    EXPECT_FALSE(aggressive.bogus);
}

TEST(DnssecNegativeCache, ReusesValidatedNsec3Nodata) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    const byte_vector salt;
    const auto owner_hash = nsec3_hash_value("host.example.com", salt, 0);
    const string owner = nsec3_label(owner_hash) + ".example.com";
    const dns_record nsec3 =
            make_nsec3_record(owner, 0, 0, salt, nsec3_hash_value("zzz.example.com", salt, 0), {28, 46, 50});
    const dns_record nsec3_sig =
            make_rrsig_for(owner, "example.com", env.example_key, nsec3_type, dns_class::internet, {nsec3.rdata}, 3);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto first =
            validator.validate(make_denial_result({nsec3, nsec3_sig}, false), "host.example.com", dns_record::A);
    ASSERT_TRUE(first.secure);

    dns_query_result cached_response;
    const auto second = validator.validate(cached_response, "host.example.com", dns_record::A);
    EXPECT_TRUE(second.secure);
    EXPECT_FALSE(second.bogus);
}

TEST(DnssecNegativeCache, ReusesValidatedNsec3NxdomainAggressively) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto first = validator.validate(make_denial_result(make_nsec3_nxdomain_records(env, 0), true),
                                          "missing.example.com", dns_record::A);
    ASSERT_TRUE(first.secure);

    dns_query_result cached_response;
    cached_response.response_code = dns_response::name_error;
    const auto second = validator.validate(cached_response, "other.example.com", dns_record::A);
    EXPECT_TRUE(second.secure);
    EXPECT_FALSE(second.bogus);
}

TEST(DnssecNegativeCache, ExpiresCachedDenial) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    nsec.ttl = seconds{0};
    const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {nsec.rdata}, 3);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto first =
            validator.validate(make_denial_result({nsec, nsec_sig}, false), "host.example.com", dns_record::A);
    ASSERT_TRUE(first.secure);

    dns_query_result cached_response;
    const auto second = validator.validate(cached_response, "host.example.com", dns_record::A);
    EXPECT_FALSE(second.secure);
    EXPECT_FALSE(second.bogus);
    EXPECT_EQ(second.reason, "insecure");
}
