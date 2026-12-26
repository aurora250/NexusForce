#include <NeForce/core/container/map.hpp>
#include <NeForce/core/crypto/ed448.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/encoding/base32.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/core/utility/pair.hpp>
#include <NeForce/network/dns/dnssec.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;

namespace {

    constexpr uint32_t test_now = 1700000000;
    constexpr uint32_t fixture_inception = 1600000000;
    constexpr uint32_t fixture_expiration = 4102444800;

    optional<string> read_fixture_text(const string& relative) {
        static const path prefixes[] = {path{""}, path{".."}, path{"../.."}, path{"../../.."}};
        for (const path& prefix: prefixes) {
            const path candidate = prefix / "tests/resource/crypto/dnssec/" / relative.view();
            file input;
            if (!input.open(candidate, false, file_access::read)) {
                continue;
            }
            return input.read_binary();
        }
        return none;
    }

    optional<byte_vector> read_fixture_bytes(const string& relative) {
        const optional<string> text = read_fixture_text(relative);
        if (!text) {
            return none;
        }
        return byte_vector(reinterpret_cast<const byte_t*>(text->data()), text->size());
    }

    vector<string> split_lines(const string& text) {
        vector<string> lines;
        size_t start = 0;
        while (start < text.size()) {
            size_t end = text.find('\n', start);
            if (end == string::npos) {
                end = text.size();
            }
            string line = text.substr(start, end - start);
            if (!line.empty() && line[line.size() - 1] == '\r') {
                line.resize(line.size() - 1);
            }
            if (!line.empty()) {
                lines.push_back(move(line));
            }
            start = end + 1;
        }
        return lines;
    }

    vector<string> split_fields(const string& line, const char separator) {
        vector<string> fields;
        size_t start = 0;
        for (;;) {
            const size_t position = line.find(separator, start);
            if (position == string::npos) {
                fields.push_back(line.substr(start));
                return fields;
            }
            fields.push_back(line.substr(start, position - start));
            start = position + 1;
        }
    }

    struct fixture_data {
        map<string, byte_vector> signatures;
        map<string, byte_vector> ds_digests;
        map<string, byte_vector> nsec3_hashes;
    };

    void load_fixture_table(const string& relative, map<string, byte_vector>& output) {
        const optional<string> text = read_fixture_text(relative);
        if (!text) {
            return;
        }
        for (const string& line: split_lines(*text)) {
            const vector<string> fields = split_fields(line, '\t');
            if (fields.size() != 3) {
                continue;
            }
            byte_vector value;
            if (from_hex(fields[2].view(), value)) {
                output[fields[0] + "|" + fields[1]] = move(value);
            }
        }
    }

    void load_fixture_nsec3(const string& relative, map<string, byte_vector>& output) {
        const optional<string> text = read_fixture_text(relative);
        if (!text) {
            return;
        }
        for (const string& line: split_lines(*text)) {
            const vector<string> fields = split_fields(line, '\t');
            if (fields.size() != 4) {
                continue;
            }
            byte_vector value;
            if (from_hex(fields[3].view(), value)) {
                output[fields[0] + "|" + fields[1] + "|" + fields[2]] = move(value);
            }
        }
    }

    const fixture_data& fixtures() {
        static const fixture_data data = [] {
            fixture_data result;
            load_fixture_table("signatures.tsv", result.signatures);
            load_fixture_table("ds_digests.tsv", result.ds_digests);
            load_fixture_nsec3("nsec3_hashes.tsv", result.nsec3_hashes);
            return result;
        }();
        return data;
    }
    constexpr dns_record::raw nsec3_type = static_cast<dns_record::raw>(50);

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

    byte_vector digest_bytes(const byte_vector& data, const uint8_t digest_type) {
        const auto found = fixtures().ds_digests.find(to_hex(data) + "|" + to_string(digest_type));
        if (found == fixtures().ds_digests.end()) {
            return {};
        }
        return found->second;
    }

    struct test_key {
        string label;
        uint8_t algorithm{0};
        byte_vector dnskey_rdata;
        bool available{false};

        NEFORCE_NODISCARD uint16_t tag() const { return reference_key_tag(dnskey_rdata); }

        NEFORCE_NODISCARD bool valid() const { return available; }
    };

    bool check_private_fixture(const string& label, const uint8_t algorithm, const byte_vector& dnskey_rdata) {
        if (algorithm == 16) {
            const optional<byte_vector> seed = read_fixture_bytes("keys/" + label + ".seed");
            const ed448_private_key expected_size{};
            if (!seed || seed->size() != expected_size.size()) {
                return false;
            }
            ed448_private_key private_seed{};
            for (size_t i = 0; i < private_seed.size(); ++i) {
                private_seed[i] = (*seed)[i];
            }
            const ed448_public_key public_value = ed448::public_from_private(private_seed);
            if (dnskey_rdata.size() != 4 + public_value.size()) {
                return false;
            }
            for (size_t i = 0; i < public_value.size(); ++i) {
                if (public_value[i] != dnskey_rdata[4 + i]) {
                    return false;
                }
            }
            return true;
        }

        const optional<byte_vector> der = read_fixture_bytes("keys/" + label + ".der");
        if (!der) {
            return false;
        }
        const optional<private_key> loaded = private_key::parse(const_byte_view(der->data(), der->size()));
        if (!loaded || !loaded->is_valid()) {
            return false;
        }
        const public_key key = loaded->corresponding_public_key();
        if (!key.is_valid()) {
            return false;
        }
        if (algorithm == 5 || algorithm == 7 || algorithm == 8 || algorithm == 10) {
            return key.type() == public_key::algorithm::rsa && key.as_rsa().has_value() && dnskey_rdata.size() > 4;
        }
        if (algorithm == 13 || algorithm == 14) {
            const optional<ec_public_key> ec = key.as_ec();
            if (!ec) {
                return false;
            }
            const byte_vector point = ec->encode();
            if (point.empty() || dnskey_rdata.size() != 4 + point.size() - 1) {
                return false;
            }
            for (size_t i = 0; i + 1 < point.size(); ++i) {
                if (point[i + 1] != dnskey_rdata[4 + i]) {
                    return false;
                }
            }
            return true;
        }
        if (algorithm == 15) {
            const optional<ed25519_public_key> ed = key.as_ed25519();
            if (!ed || dnskey_rdata.size() != 4 + ed->size()) {
                return false;
            }
            for (size_t i = 0; i < ed->size(); ++i) {
                if ((*ed)[i] != dnskey_rdata[4 + i]) {
                    return false;
                }
            }
            return true;
        }
        return false;
    }

    test_key load_key(const string& label, const uint8_t algorithm) {
        test_key result;
        result.label = label;
        result.algorithm = algorithm;
        const optional<byte_vector> rdata = read_fixture_bytes("keys/" + label + ".dnskey");
        if (!rdata) {
            return result;
        }
        result.dnskey_rdata = *rdata;
        result.available = check_private_fixture(label, algorithm, result.dnskey_rdata);
        return result;
    }

    test_key make_rsa_key(const uint8_t algorithm) {
        switch (algorithm) {
            case 5:
                return load_key("rsa_sha1", algorithm);
            case 7:
                return load_key("rsa_sha1_alt", algorithm);
            case 10:
                return load_key("rsa_sha512", algorithm);
            default:
                return load_key("rsa_sha256", algorithm);
        }
    }

    test_key make_ec_key(const uint8_t algorithm, const char*) {
        return load_key(algorithm == 14 ? string("ec_p384") : string("ec_p256"), algorithm);
    }

    test_key make_ed25519_key() { return load_key("ed25519", 15); }

    test_key make_ed448_key() { return load_key("ed448", 16); }

    byte_vector sign_data(const test_key& key, const byte_vector& data) {
        const auto found = fixtures().signatures.find(key.label + "|" + to_hex(data));
        if (found == fixtures().signatures.end()) {
            return {};
        }
        return found->second;
    }

    optional<signature_algorithm> signing_algorithm(const uint8_t algorithm) {
        switch (algorithm) {
            case 8:
                return signature_algorithm::rsa_pkcs1_sha256;
            case 10:
                return signature_algorithm::rsa_pkcs1_sha512;
            case 15:
                return signature_algorithm::ed25519;
            default:
                return none;
        }
    }

    byte_vector derive_signature(const test_key& key, const byte_vector& data) {
        const optional<signature_algorithm> algorithm = signing_algorithm(key.algorithm);
        if (!algorithm) {
            return {};
        }
        const optional<byte_vector> der = read_fixture_bytes("keys/" + key.label + ".der");
        if (!der) {
            return {};
        }
        const optional<private_key> loaded = private_key::parse(const_byte_view(der->data(), der->size()));
        if (!loaded || !loaded->is_valid()) {
            return {};
        }
        try {
            return loaded->sign(*algorithm, const_byte_view(data.data(), data.size()));
        } catch (...) {
            return {};
        }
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
        byte_vector digest = digest_bytes(dnskey_rdata, digest_type);
        if (corrupt && !digest.empty()) {
            digest.front() ^= 0xFF;
        }
        dns_record record;
        record.name = owner;
        record.type = dns_record::DS;
        record.class_type = dns_class::internet;
        record.ttl = seconds{3600};
        byte_writer writer(record.rdata);
        writer.write_be16(key_tag);
        record.rdata.push_back(algorithm);
        record.rdata.push_back(digest_type);
        writer.write_bytes(digest);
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
        byte_writer writer(record.rdata);
        writer.write_be16(static_cast<uint16_t>(params.type));
        record.rdata.push_back(params.algorithm);
        record.rdata.push_back(params.labels);
        writer.write_be32(params.original_ttl.count())
                .write_be32(params.expiration)
                .write_be32(params.inception)
                .write_be16(params.key_tag);
        append_name_2(record.rdata, params.signer);
        writer.write_bytes(params.signature);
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
        byte_writer writer(data);
        writer.write_be16(static_cast<uint16_t>(params.type));
        data.push_back(params.algorithm);
        data.push_back(params.labels);
        writer.write_be32(params.original_ttl.count())
                .write_be32(params.expiration)
                .write_be32(params.inception)
                .write_be16(params.key_tag);
        append_name_2(data, params.signer);

        string signed_owner = params.owner;
        if (label_count(params.owner) > params.labels) {
            signed_owner = params.labels == 0 ? string("*") : "*." + last_labels(params.owner, params.labels);
        }
        vector<byte_vector> sorted = rdatas;
        sort_rdatas(sorted);
        for (const auto& rdata: sorted) {
            append_name_2(data, signed_owner);
            writer.write_be16(static_cast<uint16_t>(params.type))
                    .write_be16(static_cast<uint16_t>(params.class_type))
                    .write_be32(params.original_ttl.count())
                    .write_be16(static_cast<uint16_t>(rdata.size()))
                    .write_bytes(rdata);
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
        const byte_vector signature = sign_data(signing_key, data);
        params.signature = signature.empty() ? derive_signature(signing_key, data) : signature;
        return make_rrsig_record(params);
    }

    dns_record make_rrsig_for(const string& owner, const string& signer, const test_key& key,
                              const dns_record::raw type, const dns_class class_type, const vector<byte_vector>& rdatas,
                              const uint8_t labels) {
        return make_rrsig_at(owner, signer, key, key, type, class_type, rdatas, labels, fixture_expiration,
                             fixture_inception);
    }

    dns_record make_unsigned_rrsig(const string& owner, const string& signer, const test_key& key,
                                   const dns_record::raw type, const uint8_t labels, const byte_vector& signature) {
        rrsig_params params;
        params.owner = owner;
        params.signer = signer;
        params.type = type;
        params.class_type = dns_class::internet;
        params.key_tag = key.tag();
        params.algorithm = key.algorithm;
        params.labels = labels;
        params.original_ttl = seconds{3600};
        params.expiration = test_now + 3600;
        params.inception = test_now - 3600;
        params.signature = signature;
        return make_rrsig_record(params);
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

    byte_vector raw_nsec_rdata(const string& next, const byte_vector& bitmap) {
        byte_vector rdata = name_wire(next);
        rdata.insert(rdata.end(), bitmap.begin(), bitmap.end());
        return rdata;
    }

    byte_vector raw_nsec3_rdata(const uint8_t algorithm, const uint8_t flags, const uint16_t iterations,
                                const byte_vector& salt, const byte_vector& next_hash, const byte_vector& bitmap) {
        byte_vector rdata;
        byte_writer writer(rdata);
        writer.write_u8(algorithm).write_u8(flags).write_be16(iterations);
        rdata.push_back(static_cast<byte_t>(salt.size()));
        rdata.insert(rdata.end(), salt.begin(), salt.end());
        rdata.push_back(static_cast<byte_t>(next_hash.size()));
        rdata.insert(rdata.end(), next_hash.begin(), next_hash.end());
        rdata.insert(rdata.end(), bitmap.begin(), bitmap.end());
        return rdata;
    }

    byte_vector nsec3_hash_value(const string& name, const byte_vector& salt, const uint16_t iterations) {
        const string salt_key = salt.empty() ? string("-") : to_hex(salt);
        const auto found = fixtures().nsec3_hashes.find(name + "|" + to_string(iterations) + "|" + salt_key);
        if (found == fixtures().nsec3_hashes.end()) {
            return {};
        }
        return found->second;
    }

    string nsec3_label(const byte_vector& hash) {
        string encoded = base32::encode_hex(hash.view());
        const size_t padding = encoded.find('=');
        if (padding != string::npos) {
            encoded = encoded.substr(0, padding);
        }
        return encoded;
    }

    string nsec3_owner_for(const byte_vector& owner_hash) { return nsec3_label(owner_hash) + ".example.com"; }

    byte_vector compute_nsec3_hash(const string& name, const byte_vector& salt, const uint16_t iterations) {
        byte_vector input;
        append_name_2(input, name);
        input.insert(input.end(), salt.begin(), salt.end());
        byte_vector digest = SHA1::hash(input.view());
        for (uint16_t iteration = 0; iteration < iterations; ++iteration) {
            input.assign(digest.begin(), digest.end());
            input.insert(input.end(), salt.begin(), salt.end());
            digest = SHA1::hash(input.view());
        }
        return digest;
    }

    test_key replace_key_rdata(const test_key& base, byte_vector rdata, const uint8_t algorithm) {
        test_key result = base;
        result.dnskey_rdata = move(rdata);
        result.algorithm = algorithm;
        return result;
    }

    byte_vector alternate_key_rdata(const byte_vector& original) {
        if (original.size() < 8 || (original.size() % 2) != 0) {
            return original;
        }
        uint64_t total = 0;
        for (size_t i = 0; i < original.size(); i += 2) {
            total += (static_cast<uint64_t>(original[i]) << 8) | original[i + 1];
        }
        const size_t last = original.size();
        const uint64_t high_word = (static_cast<uint64_t>(original[last - 4]) << 8) | original[last - 3];
        const uint64_t low_word = (static_cast<uint64_t>(original[last - 2]) << 8) | original[last - 1];
        const uint64_t base = total - high_word - low_word;
        const uint16_t tag = reference_key_tag(original);
        const uint64_t first_multiple = base <= tag ? 0 : (base - tag + 65534) / 65535;
        for (uint64_t multiple = first_multiple; multiple <= first_multiple + 4; ++multiple) {
            const uint64_t target = static_cast<uint64_t>(tag) + multiple * 65535;
            if (target < base || target > base + 131070) {
                continue;
            }
            const uint64_t delta = target - base;
            const uint64_t high = delta > 65535 ? 65535 : delta;
            const uint64_t low = delta - high;
            byte_vector candidate = original;
            candidate[last - 4] = static_cast<byte_t>((high >> 8) & 0xFF);
            candidate[last - 3] = static_cast<byte_t>(high & 0xFF);
            candidate[last - 2] = static_cast<byte_t>((low >> 8) & 0xFF);
            candidate[last - 1] = static_cast<byte_t>(low & 0xFF);
            if (candidate != original && reference_key_tag(candidate) == tag) {
                return candidate;
            }
        }
        return original;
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
        byte_writer writer(rdata);
        writer.write_u8(1).write_u8(flags).write_be16(iterations);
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
        root_key(load_key("chain_root", 8)),
        com_key(load_key("chain_com", 8)),
        example_key(load_key("chain_example", 8)),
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
        const dns_record a_sig =
                make_rrsig_at("www.example.com", "example.com", env.example_key,
                              options.wrong_answer_key ? env.com_key : env.example_key, dns_record::A,
                              dns_class::internet, {address}, 3, fixture_expiration, fixture_inception);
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
    byte_writer writer(response);
    writer.write_be16(0x1234).write_be16(0x81A0).write_be16(0).write_be16(0).write_be16(0).write_be16(0);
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
    byte_writer writer(dnskey.rdata);
    writer.write_be16(257);
    dnskey.rdata.push_back(3);
    dnskey.rdata.push_back(13);
    writer.write_bytes(public_key);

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
    const test_key wrong = load_key("ed448_wrong", 16);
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
    const test_key wrong = load_key("rsa_wrong", 8);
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
    const test_key anchor = load_key("anchor", 8);
    const test_key candidate = load_key("candidate", 8);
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
    const test_key anchor = load_key("anchor", 8);
    const test_key candidate = load_key("candidate", 8);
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
    const test_key anchor = load_key("anchor", 8);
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
    const test_key anchor = load_key("anchor", 8);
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

    const test_key unknown = load_key("unknown", 8);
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

TEST(DnssecKeys, RejectsMalformedWireAndTextRecords) {
    dns_record dnskey;
    dnskey.type = dns_record::DNSKEY;
    dnskey.rdata = {0, 1, 2, 8};
    EXPECT_FALSE(dnssec_validator::parse_dnskey(dnskey).has_value());
    dnskey.rdata = {0, 1, 3, 8};
    EXPECT_FALSE(dnssec_validator::parse_dnskey(dnskey).has_value());
    dnskey.rdata = {0x01, 0x01, 2, 8, 0xAA};
    EXPECT_FALSE(dnssec_validator::parse_dnskey(dnskey).has_value());
    dnskey.rdata.clear();
    dnskey.data = "257 3 8";
    EXPECT_FALSE(dnssec_validator::parse_dnskey(dnskey).has_value());
    dnskey.data = "70000 3 8 AQID";
    EXPECT_FALSE(dnssec_validator::parse_dnskey(dnskey).has_value());
    dnskey.data = "257 300 8 AQID";
    EXPECT_FALSE(dnssec_validator::parse_dnskey(dnskey).has_value());
    dnskey.data = "257 3 8 !!!";
    EXPECT_FALSE(dnssec_validator::parse_dnskey(dnskey).has_value());
    EXPECT_EQ(dnssec_validator::key_tag(dnskey), 0);

    dns_record ds;
    ds.type = dns_record::DS;
    ds.rdata = {0, 1, 8, 2};
    EXPECT_FALSE(dnssec_validator::parse_ds(ds).has_value());
    ds.rdata = {0, 1, 8, 2, 0xAA};
    EXPECT_TRUE(dnssec_validator::parse_ds(ds).has_value());
    ds.rdata.clear();
    ds.data = "1 2 3";
    EXPECT_FALSE(dnssec_validator::parse_ds(ds).has_value());
    ds.data = "70000 8 2 AABB";
    EXPECT_FALSE(dnssec_validator::parse_ds(ds).has_value());
    ds.data = "1 8 2 !!!";
    EXPECT_FALSE(dnssec_validator::parse_ds(ds).has_value());
    ds.data = "1 8 2 AABB";
    const auto parsed_ds = dnssec_validator::parse_ds(ds);
    ASSERT_TRUE(parsed_ds.has_value());
    ASSERT_EQ(parsed_ds->digest.size(), 2u);
    EXPECT_EQ(parsed_ds->digest[0], 0xAA);

    dns_record rrsig;
    rrsig.type = dns_record::RRSIG;
    rrsig.rdata = byte_vector(19, 0);
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    byte_vector bad_signer(20, 0);
    bad_signer[18] = 5;
    bad_signer[19] = 'a';
    rrsig.rdata = bad_signer;
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    byte_vector root_no_signature(19, 0);
    rrsig.rdata = root_no_signature;
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    rrsig.rdata.clear();
    rrsig.data = "1 8 2 300 200 100 1234";
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    rrsig.data = "1 8 2 300 200 100 70000 signer.example AQID";
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    rrsig.data = "1 8 2 300 200 100 1234 signer.example !!!";
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    rrsig.data = "1 8 2 300 200 100 1234 AQID";
    const auto parsed_root = dnssec_validator::parse_rrsig(rrsig);
    ASSERT_TRUE(parsed_root.has_value());
    EXPECT_TRUE(parsed_root->signer.empty());
    EXPECT_EQ(parsed_root->signature.size(), 3u);
}

TEST(DnssecRrsig, RejectsStructuralRRsetErrors) {
    const test_key key = make_rsa_key(8);
    ASSERT_TRUE(key.valid());
    const vector<byte_vector> rdatas = {{192, 0, 2, 1}};
    const dns_record dnskey = make_dnskey_record("example.com", key);
    rrsig_params valid_params;
    valid_params.owner = "www.example.com";
    valid_params.signer = "example.com";
    valid_params.type = dns_record::A;
    valid_params.class_type = dns_class::internet;
    valid_params.key_tag = key.tag();
    valid_params.algorithm = key.algorithm;
    valid_params.labels = 3;
    valid_params.original_ttl = seconds{3600};
    valid_params.expiration = test_now + 3600;
    valid_params.inception = test_now - 3600;
    valid_params.signature = {1, 2, 3, 4};
    const dns_record valid_sig = make_rrsig_record(valid_params);
    vector<dns_record> rrset = {make_record("www.example.com", dns_record::A, rdatas.front())};
    string error;

    dns_record invalid_sig;
    invalid_sig.type = dns_record::RRSIG;
    EXPECT_FALSE(dnssec_validator::verify_rrsig(rrset, invalid_sig, dnskey, test_now, &error));
    EXPECT_NE(error.find("invalid RRSIG"), string::npos);

    const test_key ec = make_ec_key(13, "P-256");
    ASSERT_TRUE(ec.valid());
    EXPECT_FALSE(
            dnssec_validator::verify_rrsig(rrset, valid_sig, make_dnskey_record("example.com", ec), test_now, &error));
    EXPECT_NE(error.find("algorithm"), string::npos);

    dns_record malformed_key;
    malformed_key.type = dns_record::DNSKEY;
    malformed_key.rdata = {0, 1};
    EXPECT_FALSE(dnssec_validator::verify_rrsig(rrset, valid_sig, malformed_key, test_now, &error));
    EXPECT_NE(error.find("invalid DNSKEY"), string::npos);

    rrsig_params wrong_type_params;
    wrong_type_params.owner = "www.example.com";
    wrong_type_params.signer = "example.com";
    wrong_type_params.type = dns_record::AAAA;
    wrong_type_params.key_tag = key.tag();
    wrong_type_params.algorithm = key.algorithm;
    wrong_type_params.labels = 3;
    wrong_type_params.expiration = test_now + 3600;
    wrong_type_params.inception = test_now - 3600;
    wrong_type_params.signature = {1, 2, 3, 4};
    EXPECT_FALSE(dnssec_validator::verify_rrsig(rrset, make_rrsig_record(wrong_type_params), dnskey, test_now, &error));
    EXPECT_NE(error.find("type covered"), string::npos);

    vector<dns_record> mixed_type = rrset;
    mixed_type.push_back(make_record("www.example.com", dns_record::AAAA, rdatas.front()));
    EXPECT_FALSE(dnssec_validator::verify_rrsig(mixed_type, valid_sig, dnskey, test_now, &error));
    EXPECT_NE(error.find("mixed record types"), string::npos);

    vector<dns_record> mixed_class = rrset;
    mixed_class.push_back(make_record("www.example.com", dns_record::A, rdatas.front()));
    mixed_class.back().class_type = dns_class::chaos;
    EXPECT_FALSE(dnssec_validator::verify_rrsig(mixed_class, valid_sig, dnskey, test_now, &error));
    EXPECT_NE(error.find("mixed DNS classes"), string::npos);

    vector<dns_record> mixed_owner = rrset;
    mixed_owner.push_back(make_record("other.example.com", dns_record::A, rdatas.front()));
    EXPECT_FALSE(dnssec_validator::verify_rrsig(mixed_owner, valid_sig, dnskey, test_now, &error));
    EXPECT_NE(error.find("mixed owner names"), string::npos);

    rrsig_params params;
    params.owner = "www.example.com";
    params.signer = "example.com";
    params.type = dns_record::A;
    params.key_tag = key.tag();
    params.algorithm = key.algorithm;
    params.labels = 3;
    params.expiration = test_now + 3600;
    params.inception = test_now - 3600;
    params.signature = {1, 2, 3, 4};
    rrsig_params bad_signer = params;
    bad_signer.signer = "other.com";
    EXPECT_FALSE(dnssec_validator::verify_rrsig(rrset, make_rrsig_record(bad_signer), dnskey, test_now, &error));
    EXPECT_NE(error.find("signer"), string::npos);

    rrsig_params few_labels = params;
    few_labels.labels = 1;
    EXPECT_FALSE(dnssec_validator::verify_rrsig(rrset, make_rrsig_record(few_labels), dnskey, test_now, &error));
    EXPECT_NE(error.find("labels"), string::npos);

    rrsig_params too_many_labels = params;
    too_many_labels.labels = 5;
    EXPECT_FALSE(dnssec_validator::verify_rrsig(rrset, make_rrsig_record(too_many_labels), dnskey, test_now, &error));
    EXPECT_NE(error.find("labels"), string::npos);

    vector<dns_record> no_rdata = {make_record("www.example.com", dns_record::A, {})};
    dns_record no_rdata_sig = make_rrsig_record(params);
    EXPECT_FALSE(dnssec_validator::verify_rrsig(no_rdata, no_rdata_sig, dnskey, test_now, &error));
    EXPECT_NE(error.find("canonical RDATA"), string::npos);

    vector<dns_record> bad_owner = {make_record("a..b", dns_record::A, rdatas.front())};
    rrsig_params root_signer = params;
    root_signer.owner = "a..b";
    root_signer.signer = "";
    root_signer.labels = 3;
    EXPECT_FALSE(dnssec_validator::verify_rrsig(bad_owner, make_rrsig_record(root_signer), dnskey, test_now, &error));
    EXPECT_NE(error.find("owner name"), string::npos);

    vector<dns_record> huge_rdata = {make_record("www.example.com", dns_record::A, byte_vector(65536, 0x01))};
    EXPECT_FALSE(dnssec_validator::verify_rrsig(huge_rdata, make_rrsig_record(params), dnskey, test_now, &error));
    EXPECT_NE(error.find("RDATA"), string::npos);
}

TEST(DnssecDs, RejectsMalformedInputsAndDigestLengthMismatch) {
    const test_key key = make_rsa_key(8);
    ASSERT_TRUE(key.valid());
    const dns_record dnskey = make_dnskey_record("example.com", key);
    dns_record malformed_ds;
    malformed_ds.type = dns_record::DS;
    malformed_ds.rdata = {0, 1};
    EXPECT_FALSE(dnssec_validator::verify_ds(malformed_ds, dnskey));
    dns_record malformed_key;
    malformed_key.type = dns_record::DNSKEY;
    malformed_key.rdata = {0, 1};
    EXPECT_FALSE(dnssec_validator::verify_ds(make_ds_record("example.com", key), malformed_key));

    byte_vector rdata;
    byte_writer writer(rdata);
    writer.write_be16(key.tag());
    rdata.push_back(8);
    rdata.push_back(2);
    rdata.push_back(0xAA);
    dns_record short_digest;
    short_digest.type = dns_record::DS;
    short_digest.rdata = rdata;
    EXPECT_FALSE(dnssec_validator::verify_ds(short_digest, dnskey));
}

TEST(DnssecChain, ValidatorRejectsInvalidJobsAndEmptyResponses) {
    dnssec_validator validator([](const string_view, const dns_record::raw) { return dns_query_result{}; });
    dns_query_result failure;
    failure.response_code = dns_response::server_failure;
    const auto failed = validator.validate(failure, "www.example.com", dns_record::A);
    EXPECT_FALSE(failed.secure);
    EXPECT_FALSE(failed.bogus);
    EXPECT_NE(failed.reason.find("upstream"), string::npos);

    const auto empty_name = validator.validate(dns_query_result{}, "", dns_record::A);
    EXPECT_FALSE(empty_name.secure);
    EXPECT_FALSE(empty_name.bogus);
    EXPECT_NE(empty_name.reason.find("empty"), string::npos);

    dns_query_result nxdomain;
    nxdomain.response_code = dns_response::name_error;
    const auto denial = validator.validate(nxdomain, "missing.example.com", dns_record::A);
    EXPECT_FALSE(denial.secure);
}

TEST(DnssecTrustAnchorStore, SkipsMalformedAndDuplicateInitialAnchors) {
    const test_key key = make_rsa_key(8);
    ASSERT_TRUE(key.valid());
    const dns_record valid_ds = make_ds_record("", key);
    const test_key ec = make_ec_key(13, "P-256");
    ASSERT_TRUE(ec.valid());
    const dns_record valid_key = make_dnskey_record("", ec);
    dns_record bad_ds;
    bad_ds.type = dns_record::DS;
    bad_ds.rdata = {0, 1};
    dns_record bad_key;
    bad_key.type = dns_record::DNSKEY;
    bad_key.rdata = {0, 1};
    vector<dns_record> anchors;
    anchors.push_back(bad_ds);
    anchors.push_back(bad_key);
    anchors.push_back(valid_ds);
    anchors.push_back(valid_ds);
    anchors.push_back(valid_key);
    anchors.push_back(valid_key);
    dns_trust_anchor_store store(seconds{60}, anchors);
    ASSERT_EQ(store.anchors().size(), 2u);
    const auto state = store.state_for(key.tag(), key.algorithm);
    EXPECT_EQ(state, dns_trust_anchor_store::anchor_state::valid);
    EXPECT_EQ(store.state_for(ec.tag(), ec.algorithm), dns_trust_anchor_store::anchor_state::valid);
    EXPECT_EQ(store.state_for(static_cast<uint16_t>(key.tag() + 1), key.algorithm),
              dns_trust_anchor_store::anchor_state::removed);

    vector<dns_record> observed;
    dns_record non_key;
    non_key.type = dns_record::A;
    non_key.rdata = {192, 0, 2, 1};
    observed.push_back(non_key);
    observed.push_back(bad_key);
    const auto active = store.observe(observed, 1000);
    EXPECT_EQ(active.size(), 2u);
}

TEST(DnssecKeys, ParsesBoundaryWireAndTextInputs) {
    dns_record dnskey;
    dnskey.type = dns_record::DNSKEY;
    dnskey.rdata = {0, 1, 3, 8, 0xAA};
    const auto minimal = dnssec_validator::parse_dnskey(dnskey);
    ASSERT_TRUE(minimal.has_value());
    EXPECT_EQ(minimal->flags, 1);
    EXPECT_EQ(minimal->algorithm, 8);
    ASSERT_EQ(minimal->public_key.size(), 1u);
    EXPECT_EQ(minimal->public_key[0], 0xAA);

    dnskey.rdata.clear();
    dnskey.data = "65535 3 8 AQID";
    const auto maximum_flags = dnssec_validator::parse_dnskey(dnskey);
    ASSERT_TRUE(maximum_flags.has_value());
    EXPECT_EQ(maximum_flags->flags, 65535);

    dnskey.data = "257 2 8 AQID";
    EXPECT_FALSE(dnssec_validator::parse_dnskey(dnskey).has_value());
    dnskey.data = "x 3 8 AQID";
    EXPECT_FALSE(dnssec_validator::parse_dnskey(dnskey).has_value());
    dnskey.data = "257 x 8 AQID";
    EXPECT_FALSE(dnssec_validator::parse_dnskey(dnskey).has_value());
    dnskey.data = "257 3 x AQID";
    EXPECT_FALSE(dnssec_validator::parse_dnskey(dnskey).has_value());

    dns_record ds;
    ds.type = dns_record::DS;
    ds.data = "x 8 2 AABB";
    EXPECT_FALSE(dnssec_validator::parse_ds(ds).has_value());
    ds.data = "1 x 2 AABB";
    EXPECT_FALSE(dnssec_validator::parse_ds(ds).has_value());
    ds.data = "1 8 x AABB";
    EXPECT_FALSE(dnssec_validator::parse_ds(ds).has_value());

    dns_record rrsig;
    rrsig.type = dns_record::RRSIG;
    rrsig.data = "70000 8 2 300 200 100 1234 AQID";
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    rrsig.data = "1 300 2 300 200 100 1234 AQID";
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    rrsig.data = "1 8 300 300 200 100 1234 AQID";
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    rrsig.data = "1 8 2 4294967296 200 100 1234 AQID";
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    rrsig.data = "1 8 2 300 4294967296 100 1234 AQID";
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    rrsig.data = "1 8 2 300 200 4294967296 1234 AQID";
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    rrsig.data = "1 8 2 300 200 100 1234 A..B AQID";
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    rrsig.data = "1 8 2 300 200 100 1234 " + string(64, 'a') + ".com AQID";
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
    rrsig.data = "1 8 2 300 200 100 1234 " + string(63, 'a') + ".com AQID";
    const auto maximum_label = dnssec_validator::parse_rrsig(rrsig);
    ASSERT_TRUE(maximum_label.has_value());
    EXPECT_EQ(maximum_label->signer.size(), 67u);

    rrsig.data = "1 8 2 300 200 100 1234 AQID ";
    const auto trailing_space = dnssec_validator::parse_rrsig(rrsig);
    ASSERT_TRUE(trailing_space.has_value());
    EXPECT_TRUE(trailing_space->signer.empty());
    EXPECT_EQ(trailing_space->signature.size(), 3u);

    rrsig.data = "1 8 2 300 200 100 1234 EXAMPLE.COM AQID";
    const auto uppercase_signer = dnssec_validator::parse_rrsig(rrsig);
    ASSERT_TRUE(uppercase_signer.has_value());
    EXPECT_EQ(uppercase_signer->signer, "example.com");

    rrsig.rdata.assign(18, 0);
    rrsig.rdata.push_back(0);
    rrsig.rdata.push_back(0xAA);
    const auto exact_root = dnssec_validator::parse_rrsig(rrsig);
    ASSERT_TRUE(exact_root.has_value());
    EXPECT_TRUE(exact_root->signer.empty());
    ASSERT_EQ(exact_root->signature.size(), 1u);
    EXPECT_EQ(exact_root->signature[0], 0xAA);

    rrsig.rdata.assign(18, 0);
    rrsig.rdata.push_back(1);
    rrsig.rdata.push_back('a');
    rrsig.rdata.push_back(0);
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());

    rrsig.rdata.assign(18, 0);
    rrsig.rdata.push_back(3);
    rrsig.rdata.push_back('a');
    rrsig.rdata.push_back('b');
    rrsig.rdata.push_back('c');
    EXPECT_FALSE(dnssec_validator::parse_rrsig(rrsig).has_value());
}

TEST(DnssecAlgorithms, RejectsMalformedAlgorithmKeys) {
    const test_key rsa = make_rsa_key(8);
    const test_key ec = make_ec_key(13, "P-256");
    const test_key ed25519 = make_ed25519_key();
    const test_key ed448 = make_ed448_key();
    ASSERT_TRUE(rsa.valid());
    ASSERT_TRUE(ec.valid());
    ASSERT_TRUE(ed25519.valid());
    ASSERT_TRUE(ed448.valid());

    const byte_vector address = {192, 0, 2, 1};
    const vector<dns_record> rrset = {make_record("www.example.com", dns_record::A, address)};
    auto rdata_with_public = [](const test_key& key, const byte_vector& public_key) {
        byte_vector rdata(key.dnskey_rdata.begin(), key.dnskey_rdata.begin() + 4);
        rdata.insert(rdata.end(), public_key.begin(), public_key.end());
        return rdata;
    };
    auto expect_failure = [&](const test_key& key, const byte_vector& signature, const string& needle) {
        const dns_record rrsig =
                make_unsigned_rrsig("www.example.com", "example.com", key, dns_record::A, 3, signature);
        string error;
        EXPECT_FALSE(
                dnssec_validator::verify_rrsig(rrset, rrsig, make_dnskey_record("example.com", key), test_now, &error));
        EXPECT_NE(error.find(needle), string::npos);
    };

    expect_failure(replace_key_rdata(rsa, rdata_with_public(rsa, byte_vector(2, 0)), 8), {1, 2, 3, 4},
                   "RSA public key is too short");
    expect_failure(replace_key_rdata(rsa, rdata_with_public(rsa, byte_vector(3, 0)), 8), {1, 2, 3, 4},
                   "invalid RSA public key layout");
    expect_failure(replace_key_rdata(rsa, rdata_with_public(rsa, byte_vector{2, 1, 2}), 8), {1, 2, 3, 4},
                   "invalid RSA public key layout");
    expect_failure(replace_key_rdata(rsa, rdata_with_public(rsa, byte_vector{1, 3, 0, 0, 0}), 8), {1, 2, 3, 4},
                   "failed to import RSA public key");

    byte_vector extended_public = {0, 0, 3, 1, 0, 1};
    extended_public.insert(extended_public.end(), rsa.dnskey_rdata.begin() + 8, rsa.dnskey_rdata.end());
    const test_key extended = replace_key_rdata(rsa, rdata_with_public(rsa, extended_public), 8);
    const dns_record extended_sig =
            make_rrsig_at("www.example.com", "example.com", extended, rsa, dns_record::A, dns_class::internet,
                          {address}, 3, fixture_expiration, fixture_inception);
    string error;
    EXPECT_TRUE(dnssec_validator::verify_rrsig(rrset, extended_sig, make_dnskey_record("example.com", extended),
                                               test_now, &error));
    EXPECT_TRUE(error.empty());

    expect_failure(replace_key_rdata(ec, rdata_with_public(ec, byte_vector(1, 0)), 13), byte_vector(64, 0),
                   "invalid ECDSA public key length");
    expect_failure(ec, {1, 2, 3}, "invalid ECDSA signature length");
    expect_failure(replace_key_rdata(ec, rdata_with_public(ec, byte_vector(64, 0)), 13), byte_vector(64, 0),
                   "failed to import EC public key");
    expect_failure(ec, byte_vector(64, 0), "ECDSA signature verification failed");

    expect_failure(replace_key_rdata(ed25519, rdata_with_public(ed25519, byte_vector(1, 0)), 15), byte_vector(64, 0),
                   "invalid Ed25519 public key length");
    expect_failure(ed25519, {1}, "invalid Ed25519 signature length");
    expect_failure(ed25519, byte_vector(64, 0), "Ed25519 signature verification failed");

    expect_failure(replace_key_rdata(ed448, rdata_with_public(ed448, byte_vector(1, 0)), 16), byte_vector(114, 0),
                   "invalid Ed448 public key length");
    expect_failure(ed448, {1}, "invalid Ed448 signature length");
}

TEST(DnssecRrsig, EnforcesExpirationBoundaryAndRdataBoundaries) {
    const test_key rsa = make_rsa_key(8);
    ASSERT_TRUE(rsa.valid());
    const test_key example = load_key("chain_example", 8);
    ASSERT_TRUE(example.valid());
    const byte_vector address = {192, 0, 2, 1};
    const vector<dns_record> rrset = {make_record("www.example.com", dns_record::A, address)};
    const dns_record dnskey = make_dnskey_record("example.com", rsa);

    const dns_record boundary = make_rrsig_at("www.example.com", "example.com", rsa, rsa, dns_record::A,
                                              dns_class::internet, {address}, 3, test_now - 300, test_now - 3600);
    string error;
    EXPECT_TRUE(dnssec_validator::verify_rrsig(rrset, boundary, dnskey, test_now, &error));
    EXPECT_TRUE(error.empty());

    const dns_record inception_boundary =
            make_rrsig_at("www.example.com", "example.com", rsa, rsa, dns_record::A, dns_class::internet, {address}, 3,
                          test_now + 3600, test_now + 300);
    EXPECT_TRUE(dnssec_validator::verify_rrsig(rrset, inception_boundary, dnskey, test_now, &error));
    EXPECT_TRUE(error.empty());

    const vector<byte_vector> duplicate_rdatas = {address, address};
    const vector<dns_record> duplicate_rrset = {make_record("www.example.com", dns_record::A, address),
                                                make_record("www.example.com", dns_record::A, address)};
    const dns_record duplicate_sig =
            make_rrsig_at("www.example.com", "example.com", example, example, dns_record::A, dns_class::internet,
                          duplicate_rdatas, 3, fixture_expiration, fixture_inception);
    EXPECT_TRUE(dnssec_validator::verify_rrsig(duplicate_rrset, duplicate_sig,
                                               make_dnskey_record("example.com", example), test_now, &error));

    const vector<byte_vector> mixed_rdatas = {{192, 0, 2, 1}, {192, 0, 2, 2, 3}};
    const vector<dns_record> mixed_rrset = {make_record("www.example.com", dns_record::A, mixed_rdatas[0]),
                                            make_record("www.example.com", dns_record::A, mixed_rdatas[1])};
    const dns_record mixed_sig =
            make_rrsig_at("www.example.com", "example.com", example, example, dns_record::A, dns_class::internet,
                          mixed_rdatas, 3, fixture_expiration, fixture_inception);
    EXPECT_TRUE(dnssec_validator::verify_rrsig(mixed_rrset, mixed_sig, make_dnskey_record("example.com", example),
                                               test_now, &error));

    const vector<dns_record> maximum_rrset = {make_record("www.example.com", dns_record::A, byte_vector(65535, 0x01))};
    const dns_record maximum_sig =
            make_unsigned_rrsig("www.example.com", "example.com", example, dns_record::A, 3, {1, 2, 3, 4});
    EXPECT_FALSE(dnssec_validator::verify_rrsig(maximum_rrset, maximum_sig, make_dnskey_record("example.com", example),
                                                test_now, &error));
    EXPECT_EQ(error.find("RDATA exceeds the maximum wire length"), string::npos);
}

TEST(DnssecRrsig, AcceptsDefaultErrorAndRootWildcard) {
    const test_key example = load_key("chain_example", 8);
    ASSERT_TRUE(example.valid());
    const byte_vector address = {192, 0, 2, 1};
    const vector<dns_record> rrset = {make_record("www.example.com", dns_record::A, address)};
    const dns_record rrsig =
            make_rrsig_for("www.example.com", "example.com", example, dns_record::A, dns_class::internet, {address}, 3);
    const dns_record dnskey = make_dnskey_record("example.com", example);
    EXPECT_TRUE(dnssec_validator::verify_rrsig(rrset, rrsig, dnskey));
    EXPECT_FALSE(dnssec_validator::verify_rrsig({}, rrsig, dnskey));

    const vector<dns_record> wildcard_rrset = {make_record("a.example.com", dns_record::A, address)};
    const dns_record root_wildcard =
            make_rrsig_at("a.example.com", "", example, example, dns_record::A, dns_class::internet, {address}, 0,
                          fixture_expiration, fixture_inception);
    string error;
    EXPECT_TRUE(dnssec_validator::verify_rrsig(wildcard_rrset, root_wildcard, dnskey, test_now, &error));
    EXPECT_TRUE(error.empty());
}

TEST(DnssecChain, RejectsInvalidCnameTargets) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});

    const vector<byte_vector> targets = {{0xC0}, {0}};
    for (const byte_vector& target: targets) {
        const dns_record cname = make_record("www.example.com", dns_record::CNAME, target);
        const dns_record cname_sig = make_rrsig_for("www.example.com", "example.com", env.example_key,
                                                    dns_record::CNAME, dns_class::internet, {target}, 3);
        const auto result = validator.validate(make_result({cname, cname_sig}), "www.example.com", dns_record::A);
        EXPECT_FALSE(result.secure);
        EXPECT_TRUE(result.bogus);
        EXPECT_NE(result.reason.find("invalid CNAME target"), string::npos);
    }
}

TEST(DnssecChain, ValidatesCnameQueryTypeAndFailure) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    chain_options options;
    options.with_cname = true;
    const auto answer = make_answer(env, options);
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto cname_query = validator.validate(answer, "www.example.com", dns_record::CNAME);
    EXPECT_TRUE(cname_query.secure);
    EXPECT_FALSE(cname_query.bogus);

    dns_query_result tampered = answer;
    tampered.answers[1].rdata.back() ^= 0x01;
    const auto broken = validator.validate(tampered, "www.example.com", dns_record::A);
    EXPECT_FALSE(broken.secure);
    EXPECT_TRUE(broken.bogus);
}

TEST(DnssecChain, RejectsExcessiveCnameDepth) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector address = {192, 0, 2, 1};
    vector<dns_record> answers;
    for (int index = 0; index < 16; ++index) {
        const string owner = "c" + to_string(index) + ".example.com";
        const string target = "c" + to_string(index + 1) + ".example.com";
        const byte_vector rdata = name_wire(target);
        const dns_record cname = make_record(owner, dns_record::CNAME, rdata);
        const dns_record cname_sig = make_rrsig_for(owner, "example.com", env.example_key, dns_record::CNAME,
                                                    dns_class::internet, {rdata}, 3);
        answers.push_back(cname);
        answers.push_back(cname_sig);
    }
    const string final_owner = "c16.example.com";
    answers.push_back(make_record(final_owner, dns_record::A, address));
    answers.push_back(make_rrsig_for(final_owner, "example.com", env.example_key, dns_record::A, dns_class::internet,
                                     {address}, 3));
    const auto result = validator.validate(make_result(_NEFORCE move(answers)), "c0.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
    EXPECT_NE(result.reason.find("CNAME chain exceeds the supported depth"), string::npos);
}

TEST(DnssecRoot, HandlesCachedKeysAndMissingKeys) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto first = validator.validate(make_answer(env, {}), "www.example.com", dns_record::A);
    ASSERT_TRUE(first.secure);

    const byte_vector address = {192, 0, 2, 99};
    const dns_record net_record = make_record("www.net", dns_record::A, address);
    const dns_record net_sig = make_unsigned_rrsig("www.net", "net", env.root_key, dns_record::A, 3, {1, 2, 3, 4});
    const auto net_result = validator.validate(make_result({net_record, net_sig}), "www.net", dns_record::A);
    EXPECT_FALSE(net_result.secure);
    EXPECT_FALSE(net_result.bogus);
    EXPECT_EQ(net_result.reason, "insecure");

    dnssec_validator missing(dnssec_fetch([&](const string_view, const dns_record::raw) { return dns_query_result{}; }),
                             {make_ds_record("", env.root_key)});
    const auto missing_result = missing.validate(make_answer(env, {}), "www.example.com", dns_record::A);
    EXPECT_FALSE(missing_result.secure);
    EXPECT_TRUE(missing_result.bogus);
    EXPECT_NE(missing_result.reason.find("root zone DNSKEY RRset is missing"), string::npos);
}

TEST(DnssecRoot, ReportsInsecureWhenFetchIsUnavailable) {
    chain_environment env;
    ASSERT_TRUE(env.example_key.valid());
    const auto answer = make_answer(env, {});
    dnssec_validator no_fetch(dnssec_fetch{}, {make_ds_record("", env.root_key)});
    const auto unavailable = no_fetch.validate(answer, "www.example.com", dns_record::A);
    EXPECT_FALSE(unavailable.secure);
    EXPECT_FALSE(unavailable.bogus);
    EXPECT_EQ(unavailable.reason, "insecure");

    dnssec_validator throwing(dnssec_fetch([](const string_view, const dns_record::raw) -> dns_query_result {
                                  NEFORCE_THROW_EXCEPTION(value_exception("fetch failure"));
                                  return dns_query_result{};
                              }),
                              {make_ds_record("", env.root_key)});
    const auto failed = throwing.validate(answer, "www.example.com", dns_record::A);
    EXPECT_FALSE(failed.secure);
    EXPECT_FALSE(failed.bogus);
    EXPECT_EQ(failed.reason, "insecure");
}

TEST(DnssecRoot, RejectsMalformedAndMismatchedRootSets) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.root_key.valid());
    ASSERT_TRUE(env.example_key.valid());

    dns_record malformed;
    malformed.type = dns_record::DNSKEY;
    malformed.rdata = {0, 1};
    vector<dns_record> root_records;
    root_records.push_back(make_dnskey_record("", env.root_key));
    root_records.push_back(malformed);
    root_records.push_back(make_unsigned_rrsig("", "", env.root_key, dns_record::A, 0, {1}));
    root_records.push_back(make_unsigned_rrsig("", "example.com", env.root_key, dns_record::DNSKEY, 0, {1}));
    root_records.push_back(make_unsigned_rrsig("", "", env.com_key, dns_record::DNSKEY, 0, {1}));
    root_records.push_back(make_unsigned_rrsig("", "", env.root_key, dns_record::DNSKEY, 0, {1, 2, 3, 4}));
    root_records.push_back(make_record("", dns_record::RRSIG, {0, 1}));

    const auto fetch_root = dnssec_fetch([&](const string_view name, const dns_record::raw type) {
        if (normalize_name(name).empty() && type == dns_record::DNSKEY) {
            return make_result(root_records);
        }
        return dns_query_result{};
    });
    dnssec_validator invalid_root(fetch_root, {make_ds_record("", env.root_key)});
    const auto bad = invalid_root.validate(make_answer(env, {}), "www.example.com", dns_record::A);
    EXPECT_FALSE(bad.secure);
    EXPECT_TRUE(bad.bogus);
    EXPECT_NE(bad.reason.find("root DNSKEY RRset does not match any trust anchor"), string::npos);

    vector<dns_record> self_signed = {make_dnskey_record("", env.root_key),
                                      make_rrsig_for("", "", env.root_key, dns_record::DNSKEY, dns_class::internet,
                                                     {env.root_key.dnskey_rdata}, 0)};
    const auto fetch_valid = dnssec_fetch([&](const string_view name, const dns_record::raw type) {
        if (normalize_name(name).empty() && type == dns_record::DNSKEY) {
            return make_result(self_signed);
        }
        return dns_query_result{};
    });
    dnssec_validator wrong_anchor(fetch_valid, {make_ds_record("", env.com_key)});
    const auto mismatch = wrong_anchor.validate(make_answer(env, {}), "www.example.com", dns_record::A);
    EXPECT_FALSE(mismatch.secure);
    EXPECT_TRUE(mismatch.bogus);
    EXPECT_NE(mismatch.reason.find("root DNSKEY RRset does not match any trust anchor"), string::npos);
}

TEST(DnssecChain, RejectsBrokenDsSignatures) {
    for (int variant = 0; variant < 2; ++variant) {
        SCOPED_TRACE(variant);
        chain_environment env;
        build_chain(env, {});
        ASSERT_TRUE(env.root_key.valid());
        const dns_record com_ds = make_ds_record("com", env.com_key);
        dns_record signature;
        if (variant == 0) {
            signature = make_unsigned_rrsig("com", "", env.root_key, dns_record::DNSKEY, 1, {1, 2, 3});
        } else {
            signature = make_rrsig_for("com", "", env.root_key, dns_record::DS, dns_class::internet, {com_ds.rdata}, 1);
            signature.rdata.back() ^= 0x01;
        }
        env.responses[response_key("com", dns_record::DS)] = make_result({com_ds, signature});
        dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
        const auto result = validator.validate(make_answer(env, {}), "www.example.com", dns_record::A);
        EXPECT_FALSE(result.secure);
        EXPECT_TRUE(result.bogus);
        EXPECT_NE(result.reason.find("DS RRset signature verification failed for com"), string::npos);
    }
}

TEST(DnssecChain, RejectsMissingDelegationKeys) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    env.responses[response_key("com", dns_record::DNSKEY)] = make_result({});
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result = validator.validate(make_answer(env, {}), "www.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
    EXPECT_NE(result.reason.find("DNSKEY RRset is missing for com"), string::npos);
}

TEST(DnssecChain, IgnoresUnusableDelegationSignatures) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.root_key.valid());
    ASSERT_TRUE(env.com_key.valid());
    const dns_record com_ds = make_ds_record("com", env.com_key);
    const dns_record com_ds_sig =
            make_rrsig_for("com", "", env.root_key, dns_record::DS, dns_class::internet, {com_ds.rdata}, 1);
    dns_record malformed;
    malformed.name = "com";
    malformed.type = dns_record::RRSIG;
    malformed.rdata = {0, 1, 2};
    env.responses[response_key("com", dns_record::DS)] =
            make_result({com_ds, make_unsigned_rrsig("com", "", env.root_key, dns_record::DNSKEY, 1, {1}), malformed,
                         com_ds_sig, com_ds_sig});

    const dns_record com_dnskey = make_dnskey_record("com", env.com_key);
    const dns_record valid_sig =
            make_rrsig_for("com", "com", env.com_key, dns_record::DNSKEY, dns_class::internet, {com_dnskey.rdata}, 1);
    dns_record tampered = valid_sig;
    tampered.rdata.back() ^= 0x01;
    env.responses[response_key("com", dns_record::DNSKEY)] = make_result(
            {com_dnskey, malformed, make_unsigned_rrsig("com", "com", env.com_key, dns_record::A, 1, {1}),
             make_unsigned_rrsig("com", "com", env.root_key, dns_record::DNSKEY, 1, {1}), tampered, valid_sig});

    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result = validator.validate(make_answer(env, {}), "www.example.com", dns_record::A);
    EXPECT_TRUE(result.secure);
    EXPECT_FALSE(result.bogus);
}

TEST(DnssecChain, ValidatesWithMultipleParentKeys) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.root_key.valid());
    ASSERT_TRUE(env.com_key.valid());
    const dns_record root_key = make_dnskey_record("", env.root_key);
    const dns_record com_key = make_dnskey_record("", env.com_key);
    dns_record malformed;
    malformed.name = "";
    malformed.type = dns_record::DNSKEY;
    malformed.class_type = dns_class::internet;
    malformed.rdata = {0, 1};
    const dns_record root_sig =
            make_rrsig_at("", "", env.root_key, env.root_key, dns_record::DNSKEY, dns_class::internet,
                          {malformed.rdata, com_key.rdata, root_key.rdata}, 0, fixture_expiration, fixture_inception);
    env.responses[response_key("", dns_record::DNSKEY)] = make_result({malformed, com_key, root_key, root_sig});
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto result = validator.validate(make_answer(env, {}), "www.example.com", dns_record::A);
    EXPECT_TRUE(result.secure);
    EXPECT_FALSE(result.bogus);
}

TEST(DnssecChain, ReportsInsecureWhenDelegationFetchThrows) {
    for (int variant = 0; variant < 2; ++variant) {
        SCOPED_TRACE(variant);
        chain_environment env;
        build_chain(env, {});
        ASSERT_TRUE(env.example_key.valid());
        const auto base = make_fetch(env);
        const dns_record::raw failing_type = variant == 0 ? dns_record::DS : dns_record::DNSKEY;
        dnssec_fetch fetcher = [&base, failing_type](const string_view name, const dns_record::raw type) {
            if (type == failing_type && normalize_name(name) == "com") {
                NEFORCE_THROW_EXCEPTION(value_exception("delegation fetch failure"));
                return dns_query_result{};
            }
            return base(name, type);
        };
        dnssec_validator validator(move(fetcher), {make_ds_record("", env.root_key)});
        const auto result = validator.validate(make_answer(env, {}), "www.example.com", dns_record::A);
        EXPECT_FALSE(result.secure);
        EXPECT_FALSE(result.bogus);
        EXPECT_EQ(result.reason, "insecure");
    }
}

TEST(DnssecDenial, RejectsMalformedSignedNsecRecords) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    vector<byte_vector> malformed;
    malformed.push_back(byte_vector{3, 'a', 'b', 'c'});
    malformed.push_back(byte_vector{0xC0, 0x00});
    malformed.push_back(raw_nsec_rdata("zzz.example.com", byte_vector{0}));
    malformed.push_back(raw_nsec_rdata("zzz.example.com", byte_vector{0, 0}));
    malformed.push_back(raw_nsec_rdata("zzz.example.com", byte_vector{0, 33}));
    malformed.push_back(raw_nsec_rdata("zzz.example.com", byte_vector{0, 5, 0x00}));
    malformed.push_back(raw_nsec_rdata("zzz.example.com", byte_vector{0, 1, 0x80, 0, 1, 0x80}));
    for (const byte_vector& rdata: malformed) {
        const dns_record nsec = make_record("host.example.com", dns_record::NSEC, rdata);
        const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                   dns_class::internet, {rdata}, 3);
        const auto result =
                validator.validate(make_denial_result({nsec, nsec_sig}, false), "host.example.com", dns_record::A);
        EXPECT_FALSE(result.secure);
        EXPECT_TRUE(result.bogus);
        EXPECT_NE(result.reason.find("invalid NSEC record"), string::npos);
    }
}

TEST(DnssecDenial, AcceptsNsecBitmapsAtTheBlockBoundary) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    byte_vector bitmap;
    bitmap.push_back(0);
    bitmap.push_back(16);
    bitmap.insert(bitmap.end(), 16, static_cast<byte_t>(0));
    bitmap.push_back(255);
    bitmap.push_back(1);
    bitmap.push_back(0);
    const byte_vector rdata = raw_nsec_rdata("zzz.example.com", bitmap);
    const dns_record nsec = make_record("host.example.com", dns_record::NSEC, rdata);
    const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {rdata}, 3);
    const auto result = validator.validate(make_denial_result({nsec, nsec_sig}, false), "host.example.com",
                                           static_cast<dns_record::raw>(128));
    EXPECT_TRUE(result.secure);
    EXPECT_FALSE(result.bogus);

    const auto absent = validator.validate(make_denial_result({nsec, nsec_sig}, false), "host.example.com",
                                           static_cast<dns_record::raw>(300));
    EXPECT_TRUE(absent.secure);
    EXPECT_FALSE(absent.bogus);

    const dns_record full = make_nsec_record("host.example.com", "zzz.example.com", {255});
    const dns_record full_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {full.rdata}, 3);
    const auto full_result =
            validator.validate(make_denial_result({full, full_sig}, false), "host.example.com", dns_record::A);
    EXPECT_TRUE(full_result.secure);
    EXPECT_FALSE(full_result.bogus);
}

TEST(DnssecDenial, RejectsMalformedSignedNsec3Records) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector empty_salt;
    vector<pair<string, byte_vector>> malformed;
    malformed.push_back({"host.example.com", byte_vector{1, 0, 0}});
    malformed.push_back({"host.example.com", byte_vector{1, 0, 0, 0, 0, 0}});
    malformed.push_back({"host.example.com", byte_vector{1, 0, 0, 0, 5, 0xAA}});
    malformed.push_back({"host.example.com", byte_vector{1, 0, 0, 0, 1, 0xAA}});
    malformed.push_back({"host.example.com", byte_vector{1, 0, 0, 0, 0, 5, 0xAA}});
    malformed.push_back(
            {"host.example.com", raw_nsec3_rdata(1, 0, 0, empty_salt, byte_vector(20, 0), {0, 1, 0x80, 0, 1, 0x80})});
    malformed.push_back({"!!!.example.com", raw_nsec3_rdata(1, 0, 0, empty_salt, byte_vector(20, 0), {0, 1, 0x80})});
    for (const auto& item: malformed) {
        const dns_record nsec3 = make_record(item.first, nsec3_type, item.second);
        const dns_record nsec3_sig = make_rrsig_for(item.first, "example.com", env.example_key, nsec3_type,
                                                    dns_class::internet, {item.second}, 3);
        const auto result =
                validator.validate(make_denial_result({nsec3, nsec3_sig}, false), "host.example.com", dns_record::A);
        EXPECT_FALSE(result.secure);
        EXPECT_TRUE(result.bogus);
        EXPECT_NE(result.reason.find("invalid NSEC3 record"), string::npos);
    }
}

TEST(DnssecDenial, AcceptsNsec3WithoutBitmap) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector salt;
    const string owner = nsec3_owner_for(nsec3_hash_value("host.example.com", salt, 0));
    const dns_record nsec3 = make_nsec3_record(owner, 0, 0, salt, nsec3_hash_value("zzz.example.com", salt, 0), {});
    const dns_record nsec3_sig =
            make_rrsig_for(owner, "example.com", env.example_key, nsec3_type, dns_class::internet, {nsec3.rdata}, 3);
    const auto result =
            validator.validate(make_denial_result({nsec3, nsec3_sig}, false), "host.example.com", dns_record::A);
    EXPECT_TRUE(result.secure);
    EXPECT_FALSE(result.bogus);
}

TEST(DnssecDenial, RejectsNsec3SaltAtTheLengthBoundary) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector salt(255, 0x01);
    const byte_vector owner_hash(20, 0);
    const string owner = nsec3_owner_for(owner_hash);
    const byte_vector rdata = raw_nsec3_rdata(1, 0, 0, salt, byte_vector(20, 0), {0, 1, 0x80});
    const dns_record nsec3 = make_record(owner, nsec3_type, rdata);
    const dns_record nsec3_sig =
            make_rrsig_for(owner, "example.com", env.example_key, nsec3_type, dns_class::internet, {rdata}, 3);
    const auto result =
            validator.validate(make_denial_result({nsec3, nsec3_sig}, false), "host.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
    EXPECT_NE(result.reason.find("NODATA answer has no matching NSEC3 record"), string::npos);
}

TEST(DnssecDenial, ValidatesNsec3ParametersAndHashFailures) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector empty_salt;

    const string owner0 = nsec3_owner_for(nsec3_hash_value("host.example.com", empty_salt, 0));
    const string owner3000 = nsec3_owner_for(nsec3_hash_value("host.example.com", empty_salt, 3000));
    const dns_record lower = make_nsec3_record(owner0, 0, 0, empty_salt,
                                               nsec3_hash_value("zzz.example.com", empty_salt, 0), {28, 46, 50});
    const dns_record higher = make_nsec3_record(owner3000, 0, 3000, empty_salt,
                                                nsec3_hash_value("zzz.example.com", empty_salt, 3000), {28, 46, 50});
    const auto inconsistent =
            validator.validate(make_denial_result({lower,
                                                   make_rrsig_for(owner0, "example.com", env.example_key, nsec3_type,
                                                                  dns_class::internet, {lower.rdata}, 3),
                                                   higher,
                                                   make_rrsig_for(owner3000, "example.com", env.example_key, nsec3_type,
                                                                  dns_class::internet, {higher.rdata}, 3)},
                                                  false),
                               "host.example.com", dns_record::A);
    EXPECT_FALSE(inconsistent.secure);
    EXPECT_TRUE(inconsistent.bogus);
    EXPECT_NE(inconsistent.reason.find("inconsistent NSEC3 parameters"), string::npos);

    const string algorithm_owner = nsec3_owner_for(byte_vector(20, 0));
    const byte_vector unsupported = raw_nsec3_rdata(2, 0, 0, empty_salt, byte_vector(20, 0), {0, 1, 0x80});
    const auto algorithm =
            validator.validate(make_denial_result({make_record(algorithm_owner, nsec3_type, unsupported),
                                                   make_rrsig_for(algorithm_owner, "example.com", env.example_key,
                                                                  nsec3_type, dns_class::internet, {unsupported}, 3)},
                                                  false),
                               "host.example.com", dns_record::A);
    EXPECT_FALSE(algorithm.secure);
    EXPECT_FALSE(algorithm.bogus);
    EXPECT_NE(algorithm.reason.find("unsupported NSEC3 hash algorithm"), string::npos);

    const byte_vector hash19(19, 0x11);
    const string short_owner = nsec3_owner_for(hash19);
    const byte_vector short_rdata = raw_nsec3_rdata(1, 0, 0, empty_salt, hash19, {0, 1, 0x80});
    const auto short_hash =
            validator.validate(make_denial_result({make_record(short_owner, nsec3_type, short_rdata),
                                                   make_rrsig_for(short_owner, "example.com", env.example_key,
                                                                  nsec3_type, dns_class::internet, {short_rdata}, 3)},
                                                  false),
                               "host.example.com", dns_record::A);
    EXPECT_FALSE(short_hash.secure);
    EXPECT_TRUE(short_hash.bogus);
    EXPECT_NE(short_hash.reason.find("invalid NSEC3 hash length"), string::npos);

    const string host_owner = nsec3_owner_for(nsec3_hash_value("host.example.com", empty_salt, 0));
    const dns_record host_nsec3 = make_nsec3_record(host_owner, 0, 0, empty_salt,
                                                    nsec3_hash_value("zzz.example.com", empty_salt, 0), {28, 46, 50});
    const dns_record host_sig = make_rrsig_for(host_owner, "example.com", env.example_key, nsec3_type,
                                               dns_class::internet, {host_nsec3.rdata}, 3);
    const auto nodata_hash =
            validator.validate(make_denial_result({host_nsec3, host_sig}, false), "a..example.com", dns_record::A);
    EXPECT_TRUE(nodata_hash.bogus);
    EXPECT_NE(nodata_hash.reason.find("failed to hash the NODATA name"), string::npos);

    const auto closest_hash =
            validator.validate(make_denial_result({host_nsec3, host_sig}, true), "a..example.com", dns_record::A);
    EXPECT_TRUE(closest_hash.bogus);
    EXPECT_NE(closest_hash.reason.find("failed to hash a closest encloser candidate"), string::npos);

    const string closest_owner = nsec3_owner_for(nsec3_hash_value("example.com", empty_salt, 0));
    const dns_record closest = make_nsec3_record(closest_owner, 0, 0, empty_salt,
                                                 nsec3_hash_value("example.com", empty_salt, 0), {2, 6, 46, 48, 50});
    const dns_record closest_sig = make_rrsig_for(closest_owner, "example.com", env.example_key, nsec3_type,
                                                  dns_class::internet, {closest.rdata}, 3);
    const string long_name = string(64, 'a') + ".example.com";
    const auto next_closer_hash =
            validator.validate(make_denial_result({closest, closest_sig}, true), long_name.view(), dns_record::A);
    EXPECT_TRUE(next_closer_hash.bogus);
    EXPECT_NE(next_closer_hash.reason.find("failed to hash the next closer name"), string::npos);
}

TEST(DnssecDenial, RejectsNsecProofsWithMissingOrExistingNames) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});

    const dns_record host = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    const dns_record host_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {host.rdata}, 3);
    const auto missing_owner =
            validator.validate(make_denial_result({host, host_sig}, false), "other.example.com", dns_record::A);
    EXPECT_FALSE(missing_owner.secure);
    EXPECT_TRUE(missing_owner.bogus);
    EXPECT_NE(missing_owner.reason.find("NODATA answer has no matching NSEC record"), string::npos);

    const byte_vector existing_rdata = raw_nsec_rdata("zzz.example.com", make_type_bitmap({28, 46, 47}));
    const dns_record existing = make_record("missing.example.com", dns_record::NSEC, existing_rdata);
    const dns_record existing_sig = make_rrsig_for("missing.example.com", "example.com", env.example_key,
                                                   dns_record::NSEC, dns_class::internet, {existing_rdata}, 3);
    const auto existing_name = validator.validate(make_denial_result({existing, existing_sig}, true),
                                                  "missing.example.com", dns_record::A);
    EXPECT_FALSE(existing_name.secure);
    EXPECT_TRUE(existing_name.bogus);
    EXPECT_NE(existing_name.reason.find("NSEC proves that the NXDOMAIN name exists"), string::npos);
}

TEST(DnssecDenial, RejectsNsecThatMissesTheWildcard) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const dns_record cover = make_nsec_record("a.example.com", "z.example.com", {46, 47});
    const dns_record cover_sig = make_rrsig_for("a.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                dns_class::internet, {cover.rdata}, 3);
    const auto result =
            validator.validate(make_denial_result({cover, cover_sig}, true), "missing.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
    EXPECT_NE(result.reason.find("no NSEC record covers the closest encloser wildcard"), string::npos);
}

TEST(DnssecDenial, SelectsClosestEncloserFromNextName) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector rdata = raw_nsec_rdata("z.missing.example.com", make_type_bitmap({46, 47}));
    const dns_record cover = make_record("a.example.com", dns_record::NSEC, rdata);
    const dns_record cover_sig = make_rrsig_for("a.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                dns_class::internet, {rdata}, 3);
    const auto result =
            validator.validate(make_denial_result({cover, cover_sig}, true), "missing.example.com", dns_record::A);
    EXPECT_TRUE(result.secure);
    EXPECT_FALSE(result.bogus);
}

TEST(DnssecDenial, RejectsNsecProvingAWildcardExists) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const dns_record cover = make_nsec_record("a.example.com", "z.example.com", {46, 47});
    const dns_record cover_sig = make_rrsig_for("a.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                dns_class::internet, {cover.rdata}, 3);
    const byte_vector wildcard_rdata = raw_nsec_rdata("a.example.com", make_type_bitmap({2, 6, 46, 47, 48}));
    const dns_record wildcard = make_record("*.example.com", dns_record::NSEC, wildcard_rdata);
    const dns_record wildcard_sig = make_rrsig_for("*.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                   dns_class::internet, {wildcard_rdata}, 3);
    const auto result = validator.validate(make_denial_result({cover, cover_sig, wildcard, wildcard_sig}, true),
                                           "missing.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
    EXPECT_NE(result.reason.find("NSEC proves that a matching wildcard exists"), string::npos);
}

TEST(DnssecDenial, HandlesWrappingAndCanonicalNsecOrdering) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});

    const byte_vector wrap_rdata = raw_nsec_rdata("a.example.com", make_type_bitmap({46, 47}));
    const dns_record wrap = make_record("z.example.com", dns_record::NSEC, wrap_rdata);
    const dns_record wrap_sig = make_rrsig_for("z.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {wrap_rdata}, 3);
    const auto wrapped =
            validator.validate(make_denial_result({wrap, wrap_sig}, true), "zzz.example.com", dns_record::A);
    EXPECT_TRUE(wrapped.secure);
    EXPECT_FALSE(wrapped.bogus);

    const byte_vector next_equal_rdata = raw_nsec_rdata("b.example.com", make_type_bitmap({46, 47}));
    const dns_record next_equal = make_record("a.example.com", dns_record::NSEC, next_equal_rdata);
    const dns_record next_equal_sig = make_rrsig_for("a.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                     dns_class::internet, {next_equal_rdata}, 3);
    const auto boundary =
            validator.validate(make_denial_result({next_equal, next_equal_sig}, true), "b.example.com", dns_record::A);
    EXPECT_FALSE(boundary.secure);
    EXPECT_TRUE(boundary.bogus);
    EXPECT_NE(boundary.reason.find("no NSEC record covers the NXDOMAIN name"), string::npos);

    const byte_vector self_rdata = raw_nsec_rdata("a.example.com", make_type_bitmap({46, 47}));
    const dns_record self = make_record("a.example.com", dns_record::NSEC, self_rdata);
    const dns_record self_sig = make_rrsig_for("a.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {self_rdata}, 3);
    const auto self_loop =
            validator.validate(make_denial_result({self, self_sig}, true), "missing.example.com", dns_record::A);
    EXPECT_TRUE(self_loop.bogus);
    EXPECT_NE(self_loop.reason.find("no NSEC record covers the NXDOMAIN name"), string::npos);

    const byte_vector different_labels_rdata = raw_nsec_rdata("www.example.com", make_type_bitmap({46, 47}));
    const dns_record different_labels = make_record("example.com", dns_record::NSEC, different_labels_rdata);
    const dns_record different_labels_sig =
            make_rrsig_for("example.com", "example.com", env.example_key, dns_record::NSEC, dns_class::internet,
                           {different_labels_rdata}, 2);
    const auto different_labels_result = validator.validate(
            make_denial_result({different_labels, different_labels_sig}, true), "missing.example.com", dns_record::A);
    EXPECT_TRUE(different_labels_result.secure);
    EXPECT_FALSE(different_labels_result.bogus);

    const byte_vector prefix_rdata = raw_nsec_rdata("aa.example.com", make_type_bitmap({46, 47}));
    const dns_record prefix = make_record("a.example.com", dns_record::NSEC, prefix_rdata);
    const dns_record prefix_sig = make_rrsig_for("a.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                 dns_class::internet, {prefix_rdata}, 3);
    const auto prefix_result =
            validator.validate(make_denial_result({prefix, prefix_sig}, true), "b.example.com", dns_record::A);
    EXPECT_TRUE(prefix_result.bogus);
    EXPECT_NE(prefix_result.reason.find("no NSEC record covers the NXDOMAIN name"), string::npos);
}

TEST(DnssecDenial, HandlesRootZoneNsecRecords) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.root_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector rdata = raw_nsec_rdata("", make_type_bitmap({46, 47}));
    const dns_record root_nsec = make_record("", dns_record::NSEC, rdata);
    const dns_record root_sig = make_rrsig_for("", "", env.root_key, dns_record::NSEC, dns_class::internet, {rdata}, 0);
    const auto result =
            validator.validate(make_denial_result({root_nsec, root_sig}, true), "example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
    EXPECT_NE(result.reason.find("no NSEC record covers the NXDOMAIN name"), string::npos);
}

TEST(DnssecDenial, HandlesNsec3NxdomainSpecialCases) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector salt;
    const byte_vector zero_hash(20, 0);
    const byte_vector ones_hash(20, 0xFF);

    for (const uint8_t flags: {static_cast<uint8_t>(0), static_cast<uint8_t>(1)}) {
        const string owner = nsec3_owner_for(zero_hash);
        const dns_record nsec3 = make_nsec3_record(owner, flags, 0, salt, ones_hash, {46, 50});
        const dns_record nsec3_sig = make_rrsig_for(owner, "example.com", env.example_key, nsec3_type,
                                                    dns_class::internet, {nsec3.rdata}, 3);
        const auto result =
                validator.validate(make_denial_result({nsec3, nsec3_sig}, true), "missing.example.com", dns_record::A);
        EXPECT_FALSE(result.secure);
        if (flags == 0) {
            EXPECT_TRUE(result.bogus);
            EXPECT_NE(result.reason.find("no NSEC3 record matches the closest encloser"), string::npos);
        } else {
            EXPECT_FALSE(result.bogus);
            EXPECT_NE(result.reason.find("opt-out"), string::npos);
        }
    }

    const byte_vector closest_hash = compute_nsec3_hash("example.com", salt, 0);
    const string closest_owner = nsec3_owner_for(closest_hash);
    const dns_record closest = make_nsec3_record(closest_owner, 0, 0, salt, closest_hash, {2, 6, 46, 48, 50});
    const dns_record closest_sig = make_rrsig_for(closest_owner, "example.com", env.example_key, nsec3_type,
                                                  dns_class::internet, {closest.rdata}, 3);
    const auto no_next_cover =
            validator.validate(make_denial_result({closest, closest_sig}, true), "missing.example.com", dns_record::A);
    EXPECT_TRUE(no_next_cover.bogus);
    EXPECT_NE(no_next_cover.reason.find("no NSEC3 record covers the next closer name"), string::npos);

    auto records = make_nsec3_nxdomain_records(env, 0);
    const string wildcard_owner = nsec3_owner_for(compute_nsec3_hash("*.example.com", salt, 0));
    const dns_record wildcard = make_nsec3_record(wildcard_owner, 0, 0, salt, byte_vector(20, 0), {46, 50});
    const dns_record wildcard_sig = make_rrsig_for(wildcard_owner, "example.com", env.example_key, nsec3_type,
                                                   dns_class::internet, {wildcard.rdata}, 3);
    records.push_back(wildcard);
    records.push_back(wildcard_sig);
    const auto matching_wildcard =
            validator.validate(make_denial_result(_NEFORCE move(records), true), "missing.example.com", dns_record::A);
    EXPECT_TRUE(matching_wildcard.bogus);
    EXPECT_NE(matching_wildcard.reason.find("NSEC3 proves that a matching wildcard exists"), string::npos);
}

TEST(DnssecDenial, HandlesNsec3WildcardCoverage) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector salt;
    const byte_vector zero_hash(20, 0);
    const byte_vector ones_hash(20, 0xFF);
    const byte_vector next_closer = compute_nsec3_hash("missing.example.com", salt, 0);
    const byte_vector wildcard_hash = compute_nsec3_hash("*.example.com", salt, 0);
    bool next_closer_before_wildcard = false;
    for (size_t index = 0; index < next_closer.size(); ++index) {
        if (next_closer[index] != wildcard_hash[index]) {
            next_closer_before_wildcard = next_closer[index] < wildcard_hash[index];
            break;
        }
    }
    ASSERT_TRUE(next_closer_before_wildcard);
    byte_vector predecessor = wildcard_hash;
    for (size_t index = predecessor.size(); index > 0; --index) {
        if (predecessor[index - 1] != 0) {
            --predecessor[index - 1];
            break;
        }
        predecessor[index - 1] = 0xFF;
    }

    auto append_entry = [&](vector<dns_record>& records, const byte_vector& owner_hash, const byte_vector& next_hash,
                            const uint8_t flags) {
        const string owner = nsec3_owner_for(owner_hash);
        const dns_record record = make_nsec3_record(owner, flags, 0, salt, next_hash, {46, 50});
        const dns_record signature = make_rrsig_for(owner, "example.com", env.example_key, nsec3_type,
                                                    dns_class::internet, {record.rdata}, 3);
        records.push_back(record);
        records.push_back(signature);
    };
    const byte_vector closest_hash = compute_nsec3_hash("example.com", salt, 0);

    vector<dns_record> plain;
    append_entry(plain, closest_hash, closest_hash, 0);
    append_entry(plain, zero_hash, wildcard_hash, 0);
    const auto missing_wildcard =
            validator.validate(make_denial_result(_NEFORCE move(plain), true), "missing.example.com", dns_record::A);
    EXPECT_FALSE(missing_wildcard.secure);
    EXPECT_TRUE(missing_wildcard.bogus);
    EXPECT_NE(missing_wildcard.reason.find("no NSEC3 record covers the closest encloser wildcard"), string::npos);

    vector<dns_record> opt_out;
    append_entry(opt_out, closest_hash, closest_hash, 1);
    append_entry(opt_out, zero_hash, wildcard_hash, 0);
    const auto opted_out =
            validator.validate(make_denial_result(_NEFORCE move(opt_out), true), "missing.example.com", dns_record::A);
    EXPECT_FALSE(opted_out.secure);
    EXPECT_FALSE(opted_out.bogus);
    EXPECT_NE(opted_out.reason.find("opt-out"), string::npos);

    vector<dns_record> covering_opt_out;
    append_entry(covering_opt_out, closest_hash, closest_hash, 0);
    append_entry(covering_opt_out, zero_hash, wildcard_hash, 0);
    append_entry(covering_opt_out, predecessor, ones_hash, 1);
    const auto covered = validator.validate(make_denial_result(_NEFORCE move(covering_opt_out), true),
                                            "missing.example.com", dns_record::A);
    EXPECT_FALSE(covered.secure);
    EXPECT_FALSE(covered.bogus);
    EXPECT_NE(covered.reason.find("opt-out"), string::npos);
}

TEST(DnssecNegativeCache, SkipsUnrelatedCachedZones) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {nsec.rdata}, 3);
    const auto first =
            validator.validate(make_denial_result({nsec, nsec_sig}, false), "host.example.com", dns_record::A);
    ASSERT_TRUE(first.secure);

    dns_query_result cached_response;
    const auto other = validator.validate(cached_response, "host.other.com", dns_record::A);
    EXPECT_FALSE(other.secure);
    EXPECT_FALSE(other.bogus);
    EXPECT_EQ(other.reason, "insecure");
}

TEST(DnssecNegativeCache, CachesMostSpecificZoneProof) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.com_key.valid());
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});

    const dns_record com_nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    const dns_record com_sig = make_rrsig_for("host.example.com", "com", env.com_key, dns_record::NSEC,
                                              dns_class::internet, {com_nsec.rdata}, 3);
    const auto com_proof =
            validator.validate(make_denial_result({com_nsec, com_sig}, false), "host.example.com", dns_record::A);
    ASSERT_TRUE(com_proof.secure);

    const dns_record example_nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    const dns_record example_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                  dns_class::internet, {example_nsec.rdata}, 3);
    const auto example_proof = validator.validate(make_denial_result({example_nsec, example_sig}, false),
                                                  "host.example.com", dns_record::MX);
    ASSERT_TRUE(example_proof.secure);

    dns_query_result cached_response;
    const auto cached = validator.validate(cached_response, "host.example.com", dns_record::TXT);
    EXPECT_TRUE(cached.secure);
    EXPECT_FALSE(cached.bogus);
}

TEST(DnssecNegativeCache, CachesSubzoneBeforeParent) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.com_key.valid());
    ASSERT_TRUE(env.example_key.valid());
    const dns_record subzone_ds = make_ds_record("a.example.com", env.example_key);
    env.responses[response_key("a.example.com", dns_record::DS)] =
            make_result({subzone_ds, make_rrsig_for("a.example.com", "example.com", env.example_key, dns_record::DS,
                                                    dns_class::internet, {subzone_ds.rdata}, 3)});
    const dns_record subzone_key = make_dnskey_record("a.example.com", env.example_key);
    env.responses[response_key("a.example.com", dns_record::DNSKEY)] =
            make_result({subzone_key, make_rrsig_for("a.example.com", "a.example.com", env.example_key,
                                                     dns_record::DNSKEY, dns_class::internet, {subzone_key.rdata}, 3)});
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});

    const dns_record com_nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    const dns_record com_sig = make_rrsig_for("host.example.com", "com", env.com_key, dns_record::NSEC,
                                              dns_class::internet, {com_nsec.rdata}, 3);
    const auto com_proof =
            validator.validate(make_denial_result({com_nsec, com_sig}, false), "host.example.com", dns_record::A);
    ASSERT_TRUE(com_proof.secure);

    const byte_vector subzone_rdata = raw_nsec_rdata("z.a.example.com", make_type_bitmap({28, 46, 47}));
    const dns_record subzone_nsec = make_record("host.a.example.com", dns_record::NSEC, subzone_rdata);
    const dns_record subzone_sig = make_rrsig_for("host.a.example.com", "a.example.com", env.example_key,
                                                  dns_record::NSEC, dns_class::internet, {subzone_rdata}, 4);
    const auto subzone_proof = validator.validate(make_denial_result({subzone_nsec, subzone_sig}, false),
                                                  "host.a.example.com", dns_record::MX);
    ASSERT_TRUE(subzone_proof.secure);

    dns_query_result cached_response;
    const auto cached = validator.validate(cached_response, "host.a.example.com", dns_record::TXT);
    EXPECT_TRUE(cached.secure);
    EXPECT_FALSE(cached.bogus);
}

TEST(DnssecNegativeCache, EnforcesMinimumDenialTtl) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector salt;
    dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    nsec.ttl = seconds{0};
    const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {nsec.rdata}, 3);
    const dns_record extra = make_nsec_record("a.example.com", "z.example.com", {46, 47});
    const dns_record extra_sig = make_rrsig_for("a.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                dns_class::internet, {extra.rdata}, 3);
    const string owner = nsec3_owner_for(nsec3_hash_value("host.example.com", salt, 0));
    const dns_record nsec3 =
            make_nsec3_record(owner, 0, 0, salt, nsec3_hash_value("zzz.example.com", salt, 0), {28, 46, 50});
    const dns_record nsec3_sig =
            make_rrsig_for(owner, "example.com", env.example_key, nsec3_type, dns_class::internet, {nsec3.rdata}, 3);
    const auto first =
            validator.validate(make_denial_result({nsec, nsec_sig, extra, extra_sig, nsec3, nsec3_sig}, false),
                               "host.example.com", dns_record::A);
    ASSERT_TRUE(first.secure);

    dns_query_result cached_response;
    const auto second = validator.validate(cached_response, "host.example.com", dns_record::A);
    EXPECT_FALSE(second.secure);
    EXPECT_FALSE(second.bogus);
    EXPECT_EQ(second.reason, "insecure");
}

TEST(DnssecNegativeCache, TracksSmallestDenialTtl) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    dns_record host = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    host.ttl = seconds{7200};
    dns_record host_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                         dns_class::internet, {host.rdata}, 3);
    host_sig.ttl = seconds{3600};
    dns_record cover = make_nsec_record("a.example.com", "z.example.com", {46, 47});
    cover.ttl = seconds{9000};
    dns_record cover_sig = make_rrsig_for("a.example.com", "example.com", env.example_key, dns_record::NSEC,
                                          dns_class::internet, {cover.rdata}, 3);
    cover_sig.ttl = seconds{100};
    dns_record apex = make_nsec_record("example.com", "a.example.com", {2, 6, 46, 47, 48});
    apex.ttl = seconds{3600};
    dns_record apex_sig = make_rrsig_for("example.com", "example.com", env.example_key, dns_record::NSEC,
                                         dns_class::internet, {apex.rdata}, 2);
    apex_sig.ttl = seconds{3600};
    auto nsec3_records = make_nsec3_nxdomain_records(env, 0);
    nsec3_records[0].ttl = seconds{4000};
    nsec3_records[2].ttl = seconds{3000};
    vector<dns_record> authorities = {host, host_sig, cover, cover_sig, apex, apex_sig};
    for (const dns_record& record: nsec3_records) {
        authorities.push_back(record);
    }
    const auto result = validator.validate(make_denial_result(_NEFORCE move(authorities), false), "host.example.com",
                                           dns_record::A);
    EXPECT_TRUE(result.secure);
    EXPECT_FALSE(result.bogus);
}

TEST(DnssecChain, RejectsAnswerAndDenialProofsWithoutUsableKeys) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.com_key.valid());
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector address = {192, 0, 2, 1};
    const dns_record a = make_record("www.example.com", dns_record::A, address);
    const dns_record unmatched_sig =
            make_unsigned_rrsig("www.example.com", "example.com", env.com_key, dns_record::A, 3, {1, 2, 3, 4});
    const auto unmatched = validator.validate(make_result({a, unmatched_sig}), "www.example.com", dns_record::A);
    EXPECT_FALSE(unmatched.secure);
    EXPECT_TRUE(unmatched.bogus);
    EXPECT_NE(unmatched.reason.find("no trusted DNSKEY matches the RRSIG for www.example.com"), string::npos);

    const dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    const dns_record unmatched_denial =
            make_unsigned_rrsig("host.example.com", "example.com", env.com_key, dns_record::NSEC, 3, {1, 2, 3, 4});
    const auto denial =
            validator.validate(make_denial_result({nsec, unmatched_denial}, false), "host.example.com", dns_record::A);
    EXPECT_FALSE(denial.secure);
    EXPECT_TRUE(denial.bogus);
    EXPECT_NE(denial.reason.find("denial RRset has no usable RRSIG for host.example.com"), string::npos);

    const dns_record unsigned_answer = make_record("www.example.com", dns_record::A, address);
    dnssec_validator empty_chain(dnssec_fetch{});
    const auto unsigned_result = empty_chain.validate(make_result({unsigned_answer}), "www.example.com", dns_record::A);
    EXPECT_FALSE(unsigned_result.secure);
    EXPECT_FALSE(unsigned_result.bogus);
    EXPECT_EQ(unsigned_result.reason, "insecure");
}

TEST(DnssecChain, IgnoresUnusableAnswerAndDenialSignatures) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector address = {192, 0, 2, 1};
    const dns_record a = make_record("www.example.com", dns_record::A, address);
    const dns_record answer_sig = make_rrsig_for("www.example.com", "example.com", env.example_key, dns_record::A,
                                                 dns_class::internet, {address}, 3);
    const dns_record wrong_type_answer =
            make_unsigned_rrsig("www.example.com", "example.com", env.example_key, dns_record::AAAA, 3, {1});
    const auto answer =
            validator.validate(make_result({a, wrong_type_answer, answer_sig}), "www.example.com", dns_record::A);
    EXPECT_TRUE(answer.secure);
    EXPECT_FALSE(answer.bogus);

    const dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {nsec.rdata}, 3);
    const dns_record wrong_type_denial =
            make_unsigned_rrsig("host.example.com", "example.com", env.example_key, dns_record::A, 3, {1});
    const auto denial = validator.validate(make_denial_result({nsec, wrong_type_denial, nsec_sig}, false),
                                           "host.example.com", dns_record::A);
    EXPECT_TRUE(denial.secure);
    EXPECT_FALSE(denial.bogus);
}

TEST(DnssecChain, ValidatesWithMultipleZoneKeys) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.com_key.valid());
    ASSERT_TRUE(env.example_key.valid());
    const dns_record extra_key = make_dnskey_record("example.com", env.com_key);
    const dns_record example_key = make_dnskey_record("example.com", env.example_key);
    const dns_record example_sig = make_rrsig_at(
            "example.com", "example.com", env.example_key, env.example_key, dns_record::DNSKEY, dns_class::internet,
            {extra_key.rdata, example_key.rdata}, 2, fixture_expiration, fixture_inception);
    env.responses[response_key("example.com", dns_record::DNSKEY)] = make_result({extra_key, example_key, example_sig});
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const auto answer = validator.validate(make_answer(env, {}), "www.example.com", dns_record::A);
    EXPECT_TRUE(answer.secure);
    EXPECT_FALSE(answer.bogus);

    const dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {nsec.rdata}, 3);
    const auto denial =
            validator.validate(make_denial_result({nsec, nsec_sig}, false), "host.example.com", dns_record::A);
    EXPECT_TRUE(denial.secure);
    EXPECT_FALSE(denial.bogus);
}

TEST(DnssecDenial, RejectsBrokenAndInsecureDenialChains) {
    {
        chain_environment env;
        chain_options options;
        options.corrupt_example_ds = true;
        build_chain(env, options);
        ASSERT_TRUE(env.example_key.valid());
        dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
        const dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
        const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                   dns_class::internet, {nsec.rdata}, 3);
        const auto result =
                validator.validate(make_denial_result({nsec, nsec_sig}, false), "host.example.com", dns_record::A);
        EXPECT_FALSE(result.secure);
        EXPECT_TRUE(result.bogus);
    }
    {
        chain_environment env;
        chain_options options;
        options.omit_com_ds = true;
        build_chain(env, options);
        ASSERT_TRUE(env.example_key.valid());
        dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
        const dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
        const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                   dns_class::internet, {nsec.rdata}, 3);
        const auto result =
                validator.validate(make_denial_result({nsec, nsec_sig}, false), "host.example.com", dns_record::A);
        EXPECT_FALSE(result.secure);
        EXPECT_FALSE(result.bogus);
        EXPECT_EQ(result.reason, "insecure");
    }
}

TEST(DnssecTrustAnchorStore, DetectsContradictoryKeys) {
    const test_key anchor = load_key("anchor", 8);
    ASSERT_TRUE(anchor.valid());
    const byte_vector alternate = alternate_key_rdata(anchor.dnskey_rdata);
    ASSERT_NE(alternate, anchor.dnskey_rdata);
    const test_key fake = replace_key_rdata(anchor, alternate, 8);
    const vector<dns_record> contradictory = {make_dnskey_with_flags("", anchor, 257),
                                              make_dnskey_with_flags("", fake, 257)};

    dns_trust_anchor_store fresh(seconds{1000});
    EXPECT_TRUE(fresh.observe(contradictory, 100).empty());
    EXPECT_EQ(fresh.state_for(anchor.tag(), 8), dns_trust_anchor_store::anchor_state::removed);

    dns_trust_anchor_store anchored(seconds{1000}, {make_ds_record("", anchor)});
    const auto active = anchored.observe(contradictory, 100);
    ASSERT_EQ(active.size(), 1u);
    EXPECT_EQ(anchored.state_for(anchor.tag(), 8), dns_trust_anchor_store::anchor_state::valid);
}

TEST(DnssecTrustAnchorStore, RollsBackPendingKeysOnFlagChanges) {
    const test_key anchor = load_key("anchor", 8);
    const test_key candidate = load_key("candidate", 8);
    ASSERT_TRUE(anchor.valid());
    ASSERT_TRUE(candidate.valid());
    for (const uint16_t flags:
         {static_cast<uint16_t>(257 | 0x0080), static_cast<uint16_t>(256), static_cast<uint16_t>(1)}) {
        dns_trust_anchor_store store(seconds{1000}, {make_ds_record("", anchor)});
        const vector<dns_record> initial = {make_dnskey_with_flags("", anchor, 257),
                                            make_dnskey_with_flags("", candidate, 257)};
        store.observe(initial, 100);
        EXPECT_EQ(store.state_for(candidate.tag(), 8), dns_trust_anchor_store::anchor_state::add_pending);
        const vector<dns_record> changed = {make_dnskey_with_flags("", anchor, 257),
                                            make_dnskey_with_flags("", candidate, flags)};
        store.observe(changed, 200);
        EXPECT_EQ(store.state_for(candidate.tag(), 8), dns_trust_anchor_store::anchor_state::removed);
    }
}

TEST(DnssecTrustAnchorStore, IgnoresRemovedAndMalformedAnchors) {
    const test_key anchor = load_key("anchor", 8);
    ASSERT_TRUE(anchor.valid());
    dns_trust_anchor_store store(seconds{1000}, {make_ds_record("", anchor)});
    const vector<dns_record> revoked = {make_dnskey_with_flags("", anchor, 257 | 0x0080)};
    EXPECT_TRUE(store.observe(revoked, 1000).empty());
    EXPECT_TRUE(store.observe(revoked, 1999).empty());
    EXPECT_TRUE(store.observe(revoked, 2000).empty());
    EXPECT_EQ(store.state_for(anchor.tag(), 8), dns_trust_anchor_store::anchor_state::removed);
    EXPECT_TRUE(store.observe(revoked, 3000).empty());
    EXPECT_EQ(store.state_for(anchor.tag(), 8), dns_trust_anchor_store::anchor_state::removed);

    dns_record unrelated;
    unrelated.type = dns_record::A;
    unrelated.rdata = {192, 0, 2, 1};
    dns_trust_anchor_store ignored(seconds{60}, {unrelated});
    EXPECT_TRUE(ignored.anchors().empty());

    for (const uint16_t flags:
         {static_cast<uint16_t>(256), static_cast<uint16_t>(1), static_cast<uint16_t>(257 | 0x0080)}) {
        dns_trust_anchor_store filtered(seconds{1000});
        EXPECT_TRUE(filtered.observe({make_dnskey_with_flags("", anchor, flags)}, 100).empty()) << flags;
        EXPECT_EQ(filtered.state_for(anchor.tag(), 8), dns_trust_anchor_store::anchor_state::removed);
    }
}

TEST(DnssecRrsig, VerifiesTextPresentationRdata) {
    const test_key example = load_key("chain_example", 8);
    ASSERT_TRUE(example.valid());
    string error;
    dns_record text_key = make_dnskey_record("example.com", example);
    const byte_vector key_wire = text_key.rdata;
    text_key.rdata.clear();
    const dns_record key_sig = make_rrsig_for("example.com", "example.com", example, dns_record::DNSKEY,
                                              dns_class::internet, {key_wire}, 2);
    const vector<dns_record> key_rrset = {text_key};
    EXPECT_TRUE(dnssec_validator::verify_rrsig(key_rrset, key_sig, make_dnskey_record("example.com", example), test_now,
                                               &error));
    EXPECT_TRUE(error.empty());

    dns_record text_ds = make_ds_record("example.com", example);
    const byte_vector ds_wire = text_ds.rdata;
    text_ds.rdata.clear();
    const dns_record ds_sig =
            make_rrsig_for("example.com", "example.com", example, dns_record::DS, dns_class::internet, {ds_wire}, 2);
    const vector<dns_record> ds_rrset = {text_ds};
    EXPECT_TRUE(dnssec_validator::verify_rrsig(ds_rrset, ds_sig, make_dnskey_record("example.com", example), test_now,
                                               &error));
    EXPECT_TRUE(error.empty());
}

TEST(DnssecRrsig, RejectsNonAncestorSigners) {
    const test_key example = load_key("chain_example", 8);
    ASSERT_TRUE(example.valid());
    const byte_vector address = {192, 0, 2, 1};
    const dns_record dnskey = make_dnskey_record("example.com", example);
    string error;
    const vector<dns_record> shorter_owner = {make_record("example.com", dns_record::A, address)};
    const dns_record longer_signer =
            make_unsigned_rrsig("example.com", "www.example.com", example, dns_record::A, 2, {1});
    EXPECT_FALSE(dnssec_validator::verify_rrsig(shorter_owner, longer_signer, dnskey, test_now, &error));
    EXPECT_NE(error.find("signer is not an ancestor"), string::npos);

    const vector<dns_record> suffix_owner = {make_record("notexample.com", dns_record::A, address)};
    const dns_record suffix_signer =
            make_unsigned_rrsig("notexample.com", "example.com", example, dns_record::A, 2, {1});
    EXPECT_FALSE(dnssec_validator::verify_rrsig(suffix_owner, suffix_signer, dnskey, test_now, &error));
    EXPECT_NE(error.find("signer is not an ancestor"), string::npos);
}

TEST(DnssecChain, NormalizesMixedCaseAndTrailingDots) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector address = {192, 0, 2, 1};
    dns_record a = make_record("AZ.example.com", dns_record::A, address);
    dns_record sig = make_rrsig_for("az.example.com", "example.com", env.example_key, dns_record::A,
                                    dns_class::internet, {address}, 3);
    sig.name = "AZ.example.com";
    const auto mixed = validator.validate(make_result({a, sig}), "az.example.com", dns_record::A);
    EXPECT_TRUE(mixed.secure);
    EXPECT_FALSE(mixed.bogus);

    const auto trailing = validator.validate(make_answer(env, {}), "www.example.com.", dns_record::A);
    EXPECT_TRUE(trailing.secure);
    EXPECT_FALSE(trailing.bogus);
}

TEST(DnssecDenial, DeduplicatesOwnerNames) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    const dns_record nsig =
            make_rrsig_at("host.example.com", "example.com", env.example_key, env.example_key, dns_record::NSEC,
                          dns_class::internet, {nsec.rdata, nsec.rdata}, 3, fixture_expiration, fixture_inception);
    const auto nsec_result =
            validator.validate(make_denial_result({nsec, nsec, nsig}, false), "host.example.com", dns_record::A);
    EXPECT_TRUE(nsec_result.secure);
    EXPECT_FALSE(nsec_result.bogus);

    const byte_vector salt;
    const string owner = nsec3_owner_for(nsec3_hash_value("host.example.com", salt, 0));
    const dns_record nsec3 =
            make_nsec3_record(owner, 0, 0, salt, nsec3_hash_value("zzz.example.com", salt, 0), {28, 46, 50});
    const dns_record n3sig =
            make_rrsig_at(owner, "example.com", env.example_key, env.example_key, nsec3_type, dns_class::internet,
                          {nsec3.rdata, nsec3.rdata}, 3, fixture_expiration, fixture_inception);
    const auto nsec3_result =
            validator.validate(make_denial_result({nsec3, nsec3, n3sig}, false), "host.example.com", dns_record::A);
    EXPECT_TRUE(nsec3_result.secure);
    EXPECT_FALSE(nsec3_result.bogus);
}

TEST(DnssecDenial, HandlesNsec3OptOutAndRootEncloser) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    ASSERT_TRUE(env.root_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    auto opt_out_records = make_nsec3_nxdomain_records(env, 1);
    const auto opt_out = validator.validate(make_denial_result(_NEFORCE move(opt_out_records), false),
                                            "host.example.com", dns_record::A);
    EXPECT_FALSE(opt_out.secure);
    EXPECT_FALSE(opt_out.bogus);
    EXPECT_NE(opt_out.reason.find("opt-out"), string::npos);

    const byte_vector salt;
    const byte_vector root_hash = compute_nsec3_hash("", salt, 0);
    const string root_owner = nsec3_owner_for(root_hash);
    const dns_record root_nsec3 = make_nsec3_record(root_owner, 0, 0, salt, root_hash, {46, 50});
    const dns_record root_sig = make_rrsig_for(root_owner, "example.com", env.example_key, nsec3_type,
                                               dns_class::internet, {root_nsec3.rdata}, 3);
    const auto root_closest =
            validator.validate(make_denial_result({root_nsec3, root_sig}, true), "missing.example.com", dns_record::A);
    EXPECT_TRUE(root_closest.bogus);
    EXPECT_NE(root_closest.reason.find("no NSEC3 record covers the next closer name"), string::npos);

    const dns_record root_dot_owner =
            make_record("host", nsec3_type, raw_nsec3_rdata(1, 0, 0, salt, byte_vector(20, 0), {0, 1, 0x80}));
    const dns_record root_dot_sig =
            make_rrsig_for("host", "", env.root_key, nsec3_type, dns_class::internet, {root_dot_owner.rdata}, 1);
    const auto dotless =
            validator.validate(make_denial_result({root_dot_owner, root_dot_sig}, false), "host", dns_record::A);
    EXPECT_TRUE(dotless.bogus);
    EXPECT_NE(dotless.reason.find("invalid NSEC3 hash length"), string::npos);
}

TEST(DnssecDenial, HandlesNsec3WrappingHashRanges) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector salt;
    const byte_vector closest_hash = compute_nsec3_hash("example.com", salt, 0);
    const string closest_owner = nsec3_owner_for(closest_hash);
    const dns_record closest = make_nsec3_record(closest_owner, 0, 0, salt, closest_hash, {2, 6, 46, 50});
    const dns_record closest_sig = make_rrsig_for(closest_owner, "example.com", env.example_key, nsec3_type,
                                                  dns_class::internet, {closest.rdata}, 3);
    const byte_vector wrap_owner_hash = compute_nsec3_hash("zzz.example.com", salt, 0);
    const byte_vector wrap_next_hash = compute_nsec3_hash("com", salt, 0);
    const string wrap_owner = nsec3_owner_for(wrap_owner_hash);
    const dns_record wrap = make_nsec3_record(wrap_owner, 0, 0, salt, wrap_next_hash, {46, 50});
    const dns_record wrap_sig = make_rrsig_for(wrap_owner, "example.com", env.example_key, nsec3_type,
                                               dns_class::internet, {wrap.rdata}, 3);
    const auto wrapped = validator.validate(make_denial_result({closest, closest_sig, wrap, wrap_sig}, true),
                                            "missing.example.com", dns_record::A);
    EXPECT_TRUE(wrapped.secure);
    EXPECT_FALSE(wrapped.bogus);
}

TEST(DnssecDenial, RejectsNxdomainResponsesCarryingAnswers) {
    chain_environment env;
    build_chain(env, {});
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    dns_query_result response;
    response.response_code = dns_response::name_error;
    response.answers.push_back(make_record("www.example.com", dns_record::A, {192, 0, 2, 1}));
    const auto result = validator.validate(response, "missing.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_FALSE(result.bogus);
    EXPECT_EQ(result.reason, "insecure");
}

TEST(DnssecDenial, HandlesRootZoneNsecWithoutCommonSuffix) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.root_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector rdata = raw_nsec_rdata("org", make_type_bitmap({46, 47}));
    const dns_record record = make_record("com", dns_record::NSEC, rdata);
    const dns_record signature =
            make_rrsig_for("com", "", env.root_key, dns_record::NSEC, dns_class::internet, {rdata}, 1);
    const auto result = validator.validate(make_denial_result({record, signature}, true), "example.net", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
    EXPECT_NE(result.reason.find("no NSEC record covers the closest encloser wildcard"), string::npos);
}

TEST(DnssecDenial, SelectsMostSpecificZone) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.com_key.valid());
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector salt;
    const byte_vector bitmap = make_type_bitmap({46, 47});
    auto make_signed_nsec = [&](const string& owner, const string& signer, const test_key& key,
                                const byte_vector& rdata) {
        const dns_record record = make_record(owner, dns_record::NSEC, rdata);
        const dns_record signature =
                make_rrsig_for(owner, signer, key, dns_record::NSEC, dns_class::internet, {rdata}, 3);
        return pair<dns_record, dns_record>{record, signature};
    };
    const byte_vector com_rdata = raw_nsec_rdata("z.example.com", bitmap);
    const pair<dns_record, dns_record> com_a = make_signed_nsec("a.example.com", "com", env.com_key, com_rdata);
    const pair<dns_record, dns_record> com_b = make_signed_nsec("b.example.com", "com", env.com_key, com_rdata);
    const dns_record example_nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    const dns_record example_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                  dns_class::internet, {example_nsec.rdata}, 3);
    const byte_vector com_nsec3_rdata =
            raw_nsec3_rdata(1, 0, 0, salt, compute_nsec3_hash("example.com", salt, 0), bitmap);
    const string com_nsec3_owner = nsec3_owner_for(compute_nsec3_hash("example.com", salt, 0));
    const dns_record com_nsec3 = make_record(com_nsec3_owner, nsec3_type, com_nsec3_rdata);
    const dns_record com_nsec3_sig =
            make_rrsig_for(com_nsec3_owner, "com", env.com_key, nsec3_type, dns_class::internet, {com_nsec3_rdata}, 3);
    const string example_nsec3_owner = nsec3_owner_for(nsec3_hash_value("host.example.com", salt, 0));
    const dns_record example_nsec3 = make_nsec3_record(example_nsec3_owner, 0, 0, salt,
                                                       nsec3_hash_value("zzz.example.com", salt, 0), {28, 46, 50});
    const dns_record example_nsec3_sig = make_rrsig_for(example_nsec3_owner, "example.com", env.example_key, nsec3_type,
                                                        dns_class::internet, {example_nsec3.rdata}, 3);
    const auto selected = validator.validate(
            make_denial_result({com_a.first, com_a.second, com_b.first, com_b.second, example_nsec, example_sig,
                                com_nsec3, com_nsec3_sig, example_nsec3, example_nsec3_sig},
                               false),
            "host.example.com", dns_record::A);
    EXPECT_TRUE(selected.secure);
    EXPECT_FALSE(selected.bogus);

    const auto nsec3_selected =
            validator.validate(make_denial_result({com_a.first, com_a.second, example_nsec3, example_nsec3_sig}, false),
                               "host.example.com", dns_record::A);
    EXPECT_TRUE(nsec3_selected.secure);
    EXPECT_FALSE(nsec3_selected.bogus);
}

TEST(DnssecDenial, RejectsProofsFromUnrelatedZones) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector salt;
    const dns_record nsec = make_nsec_record("host.example.com", "zzz.example.com", {28, 46, 47});
    const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {nsec.rdata}, 3);
    const string owner = nsec3_owner_for(nsec3_hash_value("host.example.com", salt, 0));
    const dns_record nsec3 =
            make_nsec3_record(owner, 0, 0, salt, nsec3_hash_value("zzz.example.com", salt, 0), {28, 46, 50});
    const dns_record nsec3_sig =
            make_rrsig_for(owner, "example.com", env.example_key, nsec3_type, dns_class::internet, {nsec3.rdata}, 3);
    const auto result = validator.validate(make_denial_result({nsec, nsec_sig, nsec3, nsec3_sig}, true),
                                           "missing.other.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_FALSE(result.bogus);
    EXPECT_EQ(result.reason, "insecure");
}

TEST(DnssecDenial, RejectsCnameBitmapContradictions) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector nsec_rdata = raw_nsec_rdata("zzz.example.com", make_type_bitmap({5, 46, 47}));
    const dns_record nsec = make_record("host.example.com", dns_record::NSEC, nsec_rdata);
    const dns_record nsec_sig = make_rrsig_for("host.example.com", "example.com", env.example_key, dns_record::NSEC,
                                               dns_class::internet, {nsec_rdata}, 3);
    const auto nsec_result =
            validator.validate(make_denial_result({nsec, nsec_sig}, false), "host.example.com", dns_record::A);
    EXPECT_TRUE(nsec_result.bogus);
    EXPECT_NE(nsec_result.reason.find("NSEC type bitmap contradicts the NODATA answer"), string::npos);

    const byte_vector salt;
    const string owner = nsec3_owner_for(nsec3_hash_value("host.example.com", salt, 0));
    const byte_vector nsec3_rdata =
            raw_nsec3_rdata(1, 0, 0, salt, nsec3_hash_value("zzz.example.com", salt, 0), make_type_bitmap({5, 46, 50}));
    const dns_record nsec3 = make_record(owner, nsec3_type, nsec3_rdata);
    const dns_record nsec3_sig =
            make_rrsig_for(owner, "example.com", env.example_key, nsec3_type, dns_class::internet, {nsec3_rdata}, 3);
    const auto nsec3_result =
            validator.validate(make_denial_result({nsec3, nsec3_sig}, false), "host.example.com", dns_record::A);
    EXPECT_TRUE(nsec3_result.bogus);
    EXPECT_NE(nsec3_result.reason.find("NSEC3 type bitmap contradicts the NODATA answer"), string::npos)
            << nsec3_result.reason.view().data();
}

TEST(DnssecDenial, HandlesCanonicalLabelPrefixBoundary) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector rdata = raw_nsec_rdata("z.example.com", make_type_bitmap({46, 47}));
    const dns_record cover = make_record("a.example.com", dns_record::NSEC, rdata);
    const dns_record cover_sig = make_rrsig_for("a.example.com", "example.com", env.example_key, dns_record::NSEC,
                                                dns_class::internet, {rdata}, 3);
    const auto result =
            validator.validate(make_denial_result({cover, cover_sig}, true), "a-.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
    EXPECT_NE(result.reason.find("no NSEC record covers the closest encloser wildcard"), string::npos);
}

TEST(DnssecDenial, HandlesHashCoverageOwnerBoundary) {
    chain_environment env;
    build_chain(env, {});
    ASSERT_TRUE(env.example_key.valid());
    dnssec_validator validator(make_fetch(env), {make_ds_record("", env.root_key)});
    const byte_vector salt;
    const byte_vector target_hash = compute_nsec3_hash("missing.example.com", salt, 0);
    const byte_vector ones(20, 0xFF);
    const string target_owner = nsec3_owner_for(target_hash);
    const dns_record target = make_nsec3_record(target_owner, 0, 0, salt, ones, {46, 50});
    const dns_record target_sig = make_rrsig_for(target_owner, "example.com", env.example_key, nsec3_type,
                                                 dns_class::internet, {target.rdata}, 3);
    const byte_vector closest_hash = compute_nsec3_hash("example.com", salt, 0);
    const string closest_owner = nsec3_owner_for(closest_hash);
    const dns_record closest = make_nsec3_record(closest_owner, 0, 0, salt, closest_hash, {2, 6, 46, 50});
    const dns_record closest_sig = make_rrsig_for(closest_owner, "example.com", env.example_key, nsec3_type,
                                                  dns_class::internet, {closest.rdata}, 3);
    const auto result = validator.validate(make_denial_result({closest, closest_sig, target, target_sig}, true),
                                           "missing.example.com", dns_record::A);
    EXPECT_FALSE(result.secure);
    EXPECT_TRUE(result.bogus);
    EXPECT_NE(result.reason.find("no NSEC3 record covers the next closer name"), string::npos);
}
