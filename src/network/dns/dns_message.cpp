#include <NeForce/network/dns/dns_message.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/string/format.hpp>
#include <NeForce/core/utility/packages.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <WS2tcpip.h>
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <arpa/inet.h>
#    include <cerrno>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

namespace {
    NEFORCE_NORETURN NEFORCE_ALWAYS_INLINE_INLINE void fail_dns(const string& what) {
        NEFORCE_THROW_EXCEPTION(dns_exception(what));
    }

    NEFORCE_NORETURN NEFORCE_ALWAYS_INLINE_INLINE void fail_parse(const string& what) {
        NEFORCE_THROW_EXCEPTION(dns_exception::parse_error(what));
    }

    byte_vector encode_domain_name(string_view domain) {
        if (domain == ".") {
            return byte_vector{0};
        }
        while (!domain.empty() && domain.back() == '.') {
            domain.remove_suffix(1);
        }
        if (domain.empty()) {
            return byte_vector{0};
        }
        if (domain.length() > 253) {
            fail_dns("Invalid domain name length");
        }

        byte_vector encoded;
        encoded.reserve(domain.length() + 2);
        size_t start = 0;
        size_t wire_length = 1;
        while (true) {
            const size_t dot = domain.find('.', start);
            const size_t end = dot == string_view::npos ? domain.length() : dot;
            const size_t label_length = end - start;
            if (label_length == 0 || label_length > 63) {
                fail_dns("Invalid label length in domain name");
            }
            wire_length += label_length + 1;
            if (wire_length > 255) {
                fail_dns("Domain name exceeds 255 octets");
            }
            encoded.push_back(static_cast<byte_t>(label_length));
            encoded.insert(encoded.end(), domain.begin() + static_cast<ptrdiff_t>(start),
                           domain.begin() + static_cast<ptrdiff_t>(end));
            if (dot == string_view::npos) {
                break;
            }
            start = dot + 1;
        }
        encoded.push_back(0);
        return encoded;
    }

    byte_vector encode_canonical_name(const string& name) {
        if (name.empty()) {
            return byte_vector{0};
        }
        string lowered(name);
        for (char& c: lowered) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
        return encode_domain_name(lowered.view());
    }

    string display_name(const string& name) { return name.empty() ? string(".") : name; }

    // Decode a possibly compressed name.
    // Pointers must point strictly backwards, which makes cycles impossible.
    // The `limit` bounds the uncompressed portion so RDATA parsing cannot cross the record boundary.
    string decode_domain_name(const byte_t* data, const size_t size, size_t& offset, const size_t limit,
                              const bool allow_compression = true) {
        size_t pos = offset;
        size_t next_offset = pos;
        size_t wire_length = 0;
        bool jumped = false;
        bool terminated = false;
        string name;
        name.reserve(64);

        while (pos < size) {
            const uint8_t length = data[pos];

            if ((length & 0xC0) == 0xC0) {
                if (!allow_compression) {
                    fail_parse("Compressed name is not allowed in canonical RDATA");
                }
                if (pos + 1 >= size) {
                    fail_parse("Invalid pointer in domain name");
                }
                if (!jumped && pos + 2 > limit) {
                    fail_parse("Compression pointer crosses RDATA boundary");
                }
                const size_t pointer = (static_cast<size_t>(length & 0x3F) << 8) | data[pos + 1];
                if (pointer >= size) {
                    fail_parse("Pointer exceeds buffer");
                }
                if (pointer >= pos) {
                    fail_parse("Compression pointer must point backward");
                }
                if (!jumped) {
                    next_offset = pos + 2;
                }
                jumped = true;
                pos = pointer;
                continue;
            }

            if ((length & 0xC0) != 0) {
                fail_parse("Reserved label type");
            }

            if (length == 0) {
                terminated = true;
                ++pos;
                break;
            }

            const size_t label_end = pos + 1 + length;
            const size_t active_limit = jumped ? size : limit;
            if (label_end > size || label_end > active_limit) {
                fail_parse("Domain name exceeds buffer");
            }

            wire_length += static_cast<size_t>(length) + 1;
            if (wire_length + 1 > 255) {
                fail_parse("Domain name too long");
            }

            if (!name.empty()) {
                name += '.';
            }
            name.append(reinterpret_cast<const char*>(data + pos + 1), length);
            pos = label_end;
        }

        if (!terminated) {
            fail_parse("Domain name is not terminated");
        }
        offset = jumped ? next_offset : pos;
        return name;
    }

    uint8_t read_u8(const byte_t* data, const size_t size, size_t& offset, const char* what) {
        if (offset >= size) {
            fail_parse(what);
        }
        return data[offset++];
    }

    uint16_t read_u16(const byte_t* data, const size_t size, size_t& offset, const char* what) {
        if (offset + 2 > size) {
            fail_parse(what);
        }
        const uint16_t value = endian::read_be16(data + offset);
        offset += 2;
        return value;
    }

    uint32_t read_u32(const byte_t* data, const size_t size, size_t& offset, const char* what) {
        if (offset + 4 > size) {
            fail_parse(what);
        }
        const uint32_t value = endian::read_be32(data + offset);
        offset += 4;
        return value;
    }

    void append_u16(byte_vector& out, const uint16_t value) {
        byte_t buffer[2];
        endian::write_be16(buffer, value);
        out.insert(out.end(), buffer, buffer + 2);
    }

    void append_u32(byte_vector& out, const uint32_t value) {
        byte_t buffer[4];
        endian::write_be32(buffer, value);
        out.insert(out.end(), buffer, buffer + 4);
    }

    constexpr string_view hex_digits = "0123456789abcdef";

    string to_hex(const byte_t* data, const size_t size) {
        string result;
        result.reserve(size * 2);
        for (size_t i = 0; i < size; ++i) {
            result += hex_digits[(data[i] >> 4) & 0x0F];
            result += hex_digits[data[i] & 0x0F];
        }
        return result;
    }

    string to_hex(const byte_vector& data, const size_t begin = 0) {
        if (begin > data.size()) {
            fail_dns("Hexadecimal range exceeds buffer");
        }
        if (begin == data.size()) {
            return {};
        }
        return to_hex(data.data() + begin, data.size() - begin);
    }

    int hex_value(const char c) noexcept {
        if (c >= '0' && c <= '9') {
            return c - '0';
        }
        if (c >= 'a' && c <= 'f') {
            return c - 'a' + 10;
        }
        if (c >= 'A' && c <= 'F') {
            return c - 'A' + 10;
        }
        return -1;
    }

    byte_vector decode_hex(const string& text, const char* what) {
        if (text.size() % 2 != 0) {
            fail_dns(what);
        }
        byte_vector result;
        result.reserve(text.size() / 2);
        for (size_t i = 0; i < text.size(); i += 2) {
            const int high = hex_value(text[i]);
            const int low = hex_value(text[i + 1]);
            if (high < 0 || low < 0) {
                fail_dns(what);
            }
            result.push_back(static_cast<byte_t>((high << 4) | low));
        }
        return result;
    }

    byte_vector decode_hex_or_empty(const string& text, const char* what) {
        return text == "-" ? byte_vector{} : decode_hex(text, what);
    }

    string read_char_string(const byte_t* data, const size_t end, size_t& offset, const char* what) {
        if (offset >= end) {
            fail_parse(what);
        }
        const size_t length = data[offset++];
        if (length > end - offset) {
            fail_parse(what);
        }
        string value(reinterpret_cast<const char*>(data + offset), length);
        offset += length;
        return value;
    }

    string read_char_string(const byte_vector& data, size_t& offset, const char* what) {
        return read_char_string(data.data(), data.size(), offset, what);
    }

    vector<string> split_tokens(const string_view text) {
        vector<string> tokens;
        size_t offset = 0;
        while (offset < text.size()) {
            while (offset < text.size() &&
                   (text[offset] == ' ' || text[offset] == '\t' || text[offset] == '\r' || text[offset] == '\n')) {
                ++offset;
            }
            if (offset >= text.size()) {
                break;
            }
            const size_t begin = offset;
            while (offset < text.size() && text[offset] != ' ' && text[offset] != '\t' && text[offset] != '\r' &&
                   text[offset] != '\n') {
                ++offset;
            }
            tokens.push_back(string(text.substr(begin, offset - begin)));
        }
        return tokens;
    }

    uint32_t parse_uint_token(const string& token, const uint32_t limit, const char* what) {
        if (token.empty()) {
            fail_dns(what);
        }
        uint64_t value = 0;
        for (const char c: token) {
            if (c < '0' || c > '9') {
                fail_dns(what);
            }
            value = value * 10 + static_cast<uint64_t>(c - '0');
            if (value > limit) {
                fail_dns(what);
            }
        }
        return static_cast<uint32_t>(value);
    }

    byte_vector decode_base64(const string& token, const char* what) {
        try {
            return base64::decode(token.view());
        } catch (...) {
            fail_dns(what);
        }
    }

    void require_token_count(const vector<string>& tokens, const size_t count, const char* what) {
        if (tokens.size() != count) {
            fail_dns(what);
        }
    }

    void append_char_string(byte_vector& out, const string_view text) {
        if (text.size() > 255) {
            fail_dns("Character string exceeds 255 bytes");
        }
        out.push_back(static_cast<byte_t>(text.size()));
        out.insert(out.end(), text.begin(), text.end());
    }

    void validate_svcb_parameters(const byte_t* data, const size_t begin, const size_t end) {
        size_t offset = begin;
        uint16_t previous_key = 0;
        bool first = true;
        while (offset < end) {
            if (end - offset < 4) {
                fail_parse("Truncated SVCB parameter header");
            }
            const uint16_t key = endian::read_be16(data + offset);
            const uint16_t length = endian::read_be16(data + offset + 2);
            offset += 4;
            if (length > end - offset) {
                fail_parse("SVCB parameter exceeds RDATA");
            }
            if (!first && key <= previous_key) {
                fail_parse("SVCB parameters must be strictly increasing");
            }
            if (key == 0) {
                if (length < 2 || (length % 2) != 0) {
                    fail_parse("Invalid SVCB mandatory parameter");
                }
                uint16_t last = 0;
                for (size_t i = 0; i < length; i += 2) {
                    const uint16_t required = endian::read_be16(data + offset + i);
                    if (required <= last || required == 0) {
                        fail_parse("Invalid SVCB mandatory key list");
                    }
                    last = required;
                }
            } else if (key == 1) {
                if (length == 0) {
                    fail_parse("Empty SVCB alpn parameter");
                }
            } else if (key == 2) {
                if (length != 0) {
                    fail_parse("SVCB no-default-alpn must be empty");
                }
            } else if (key == 3) {
                if (length != 2) {
                    fail_parse("SVCB port must be two bytes");
                }
            } else if (key == 4) {
                if (length == 0 || (length % 4) != 0) {
                    fail_parse("Invalid SVCB ipv4hint length");
                }
            } else if (key == 6) {
                if (length == 0 || (length % 16) != 0) {
                    fail_parse("Invalid SVCB ipv6hint length");
                }
            }
            previous_key = key;
            first = false;
            offset += length;
        }
    }

    void fill_record_data(const byte_t* data, const size_t size, const size_t begin, const size_t end,
                          const bool allow_compression, dns_record& record) {
        const byte_vector raw(record.rdata);

        switch (record.type) {
            case dns_record::A: {
                if (end - begin != 4) {
                    fail_parse("Invalid A record length");
                }
                char text[INET_ADDRSTRLEN] = {};
                if (::inet_ntop(AF_INET, data + begin, text, sizeof(text)) == nullptr) {
                    fail_parse("Failed to format A record");
                }
                record.data = text;
                return;
            }
            case dns_record::AAAA: {
                if (end - begin != 16) {
                    fail_parse("Invalid AAAA record length");
                }
                char text[INET6_ADDRSTRLEN] = {};
                if (::inet_ntop(AF_INET6, data + begin, text, sizeof(text)) == nullptr) {
                    fail_parse("Failed to format AAAA record");
                }
                record.data = text;
                return;
            }
            case dns_record::NS:
            case dns_record::CNAME:
            case dns_record::PTR: {
                size_t offset = begin;
                const string name = decode_domain_name(data, size, offset, end, allow_compression);
                if (offset != end) {
                    fail_parse("Trailing bytes in domain name record");
                }
                record.data = display_name(name);
                record.rdata = encode_canonical_name(name);
                return;
            }
            case dns_record::HINFO: {
                const auto value = records::parse_hinfo(record);
                record.data = value.cpu + " " + value.os;
                return;
            }
            case dns_record::MX: {
                if (end - begin < 3) {
                    fail_parse("Invalid MX record length");
                }
                const uint16_t preference = endian::read_be16(data + begin);
                size_t offset = begin + 2;
                const string exchange = decode_domain_name(data, size, offset, end, allow_compression);
                if (offset != end) {
                    fail_parse("Trailing bytes in MX record");
                }
                record.data = to_string(preference) + " " + display_name(exchange);
                record.rdata.clear();
                record.rdata.insert(record.rdata.end(), raw.begin(), raw.begin() + 2);
                const auto encoded = encode_canonical_name(exchange);
                record.rdata.insert(record.rdata.end(), encoded.begin(), encoded.end());
                return;
            }
            case dns_record::TXT: {
                size_t offset = begin;
                string text;
                while (offset < end) {
                    const string part = read_char_string(data, end, offset, "Invalid TXT character string");
                    text += part;
                }
                record.data = move(text);
                return;
            }
            case dns_record::SRV: {
                if (end - begin < 7) {
                    fail_parse("Invalid SRV record length");
                }
                const uint16_t priority = endian::read_be16(data + begin);
                const uint16_t weight = endian::read_be16(data + begin + 2);
                const uint16_t port = endian::read_be16(data + begin + 4);
                size_t offset = begin + 6;
                const string target = decode_domain_name(data, size, offset, end, allow_compression);
                if (offset != end) {
                    fail_parse("Trailing bytes in SRV record");
                }
                record.data = to_string(priority) + " " + to_string(weight) + " " + to_string(port) + " " +
                              display_name(target);
                record.rdata.clear();
                record.rdata.insert(record.rdata.end(), raw.begin(), raw.begin() + 6);
                const auto encoded = encode_canonical_name(target);
                record.rdata.insert(record.rdata.end(), encoded.begin(), encoded.end());
                return;
            }
            case dns_record::SOA: {
                size_t offset = begin;
                const string mname = decode_domain_name(data, size, offset, end, allow_compression);
                const string rname = decode_domain_name(data, size, offset, end, allow_compression);
                if (offset > end || end - offset != 20) {
                    fail_parse("Invalid SOA record length");
                }
                const uint32_t serial = endian::read_be32(data + offset);
                const uint32_t refresh = endian::read_be32(data + offset + 4);
                const uint32_t retry = endian::read_be32(data + offset + 8);
                const uint32_t expire = endian::read_be32(data + offset + 12);
                const uint32_t minimum = endian::read_be32(data + offset + 16);
                record.data = display_name(mname) + " " + display_name(rname) + " " + to_string(serial) + " " +
                              to_string(refresh) + " " + to_string(retry) + " " + to_string(expire) + " " +
                              to_string(minimum);
                record.rdata.clear();
                const auto encoded_mname = encode_canonical_name(mname);
                const auto encoded_rname = encode_canonical_name(rname);
                record.rdata.insert(record.rdata.end(), encoded_mname.begin(), encoded_mname.end());
                record.rdata.insert(record.rdata.end(), encoded_rname.begin(), encoded_rname.end());
                record.rdata.insert(record.rdata.end(), raw.begin() + static_cast<ptrdiff_t>(offset - begin),
                                    raw.end());
                return;
            }
            case dns_record::DNSKEY: {
                if (end - begin < 4) {
                    fail_parse("Invalid DNSKEY record length");
                }
                const uint16_t flags = endian::read_be16(data + begin);
                const byte_vector key(raw.begin() + 4, raw.end());
                record.data = to_string(flags) + " " + to_string(static_cast<uint32_t>(data[begin + 2])) + " " +
                              to_string(static_cast<uint32_t>(data[begin + 3])) + " " + base64_encode(key);
                return;
            }
            case dns_record::DS: {
                if (end - begin < 4) {
                    fail_parse("Invalid DS record length");
                }
                const uint16_t key_tag = endian::read_be16(data + begin);
                record.data = to_string(key_tag) + " " + to_string(static_cast<uint32_t>(data[begin + 2])) + " " +
                              to_string(static_cast<uint32_t>(data[begin + 3])) + " " + to_hex(raw, 4);
                return;
            }
            case dns_record::SIG:
            case dns_record::RRSIG: {
                if (end - begin < 18) {
                    fail_parse("Invalid SIG record length");
                }
                const uint16_t type_covered = endian::read_be16(data + begin);
                const uint8_t algorithm = data[begin + 2];
                const uint8_t labels = data[begin + 3];
                const uint32_t original_ttl = endian::read_be32(data + begin + 4);
                const uint32_t expiration = endian::read_be32(data + begin + 8);
                const uint32_t inception = endian::read_be32(data + begin + 12);
                const uint16_t key_tag = endian::read_be16(data + begin + 16);
                size_t signer_offset = begin + 18;
                const string signer = decode_domain_name(data, size, signer_offset, end, allow_compression);
                const byte_vector signature(data + signer_offset, data + end);
                record.data = to_string(type_covered) + " " + to_string(static_cast<uint32_t>(algorithm)) + " " +
                              to_string(static_cast<uint32_t>(labels)) + " " + to_string(original_ttl) + " " +
                              to_string(expiration) + " " + to_string(inception) + " " + to_string(key_tag) + " " +
                              display_name(signer) + " " + base64_encode(signature);
                const auto encoded_signer = encode_canonical_name(signer);
                record.rdata.clear();
                record.rdata.insert(record.rdata.end(), raw.begin(), raw.begin() + 18);
                record.rdata.insert(record.rdata.end(), encoded_signer.begin(), encoded_signer.end());
                record.rdata.insert(record.rdata.end(), raw.begin() + static_cast<ptrdiff_t>(signer_offset - begin),
                                    raw.end());
                return;
            }
            case dns_record::NSEC: {
                size_t offset = begin;
                const string next = decode_domain_name(data, size, offset, end, allow_compression);
                if (offset > end) {
                    fail_parse("NSEC next name exceeds RDATA");
                }
                record.data = display_name(next) + " " + to_hex(data + offset, end - offset);
                record.rdata = encode_canonical_name(next);
                record.rdata.insert(record.rdata.end(), raw.begin() + static_cast<ptrdiff_t>(offset - begin),
                                    raw.end());
                return;
            }
            case dns_record::CAA: {
                if (end - begin < 2) {
                    fail_parse("Invalid CAA record length");
                }
                const size_t tag_length = data[begin + 1];
                if (tag_length == 0 || begin + 2 + tag_length > end) {
                    fail_parse("CAA tag length is invalid");
                }
                for (size_t i = 0; i < tag_length; ++i) {
                    const auto c = static_cast<unsigned char>(data[begin + 2 + i]);
                    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
                        fail_parse("CAA tag contains a non-alphanumeric character");
                    }
                }
                const string tag(reinterpret_cast<const char*>(data + begin + 2), tag_length);
                const string value_text(reinterpret_cast<const char*>(data + begin + 2 + tag_length),
                                        end - begin - 2 - tag_length);
                record.data = to_string(static_cast<uint32_t>(data[begin])) + " " + tag + " " + value_text;
                return;
            }
            case dns_record::NAPTR: {
                if (end - begin < 4) {
                    fail_parse("Invalid NAPTR record length");
                }
                const uint16_t order = endian::read_be16(data + begin);
                const uint16_t preference = endian::read_be16(data + begin + 2);
                size_t offset = begin + 4;
                const string flags = read_char_string(data, end, offset, "NAPTR flags exceed RDATA");
                const string services = read_char_string(data, end, offset, "NAPTR services exceed RDATA");
                const string regexp = read_char_string(data, end, offset, "NAPTR regexp exceeds RDATA");
                const size_t replacement_begin = offset;
                const string replacement = decode_domain_name(data, size, offset, end, allow_compression);
                if (offset != end) {
                    fail_parse("Trailing bytes in NAPTR record");
                }
                record.data = to_string(order) + " " + to_string(preference) + " " + flags + " " + services + " " +
                              regexp + " " + display_name(replacement);
                record.rdata.clear();
                record.rdata.insert(record.rdata.end(), raw.begin(),
                                    raw.begin() + static_cast<ptrdiff_t>(replacement_begin - begin));
                const auto encoded = encode_canonical_name(replacement);
                record.rdata.insert(record.rdata.end(), encoded.begin(), encoded.end());
                return;
            }
            case dns_record::TLSA: {
                if (end - begin < 3) {
                    fail_parse("Invalid TLSA record length");
                }
                record.data = to_string(static_cast<uint32_t>(data[begin])) + " " +
                              to_string(static_cast<uint32_t>(data[begin + 1])) + " " +
                              to_string(static_cast<uint32_t>(data[begin + 2])) + " " + to_hex(raw, 3);
                return;
            }
            case dns_record::SVCB:
            case dns_record::HTTPS: {
                if (end - begin < 3) {
                    fail_parse("Invalid SVCB record length");
                }
                const uint16_t priority = endian::read_be16(data + begin);
                size_t offset = begin + 2;
                const string target = decode_domain_name(data, size, offset, end, allow_compression);
                const size_t params_begin = offset;
                validate_svcb_parameters(data, params_begin, end);
                record.data = to_string(priority) + " " + display_name(target) + " " +
                              to_hex(data + params_begin, end - params_begin);
                record.rdata.clear();
                record.rdata.insert(record.rdata.end(), raw.begin(), raw.begin() + 2);
                const auto encoded = encode_canonical_name(target);
                record.rdata.insert(record.rdata.end(), encoded.begin(), encoded.end());
                record.rdata.insert(record.rdata.end(), raw.begin() + static_cast<ptrdiff_t>(params_begin - begin),
                                    raw.end());
                return;
            }
            case dns_record::SSHFP: {
                const auto value = records::parse_sshfp(record);
                record.data = to_string(static_cast<uint32_t>(value.algorithm)) + " " +
                              to_string(static_cast<uint32_t>(value.fingerprint_type)) + " " + value.fingerprint;
                return;
            }
            case dns_record::URI: {
                const auto value = records::parse_uri(record);
                record.data = to_string(value.priority) + " " + to_string(value.weight) + " " + value.target;
                return;
            }
            case dns_record::NSEC3: {
                const auto value = records::parse_nsec3(record);
                record.data = to_string(static_cast<uint32_t>(value.hash_algorithm)) + " " +
                              to_string(static_cast<uint64_t>(value.flags)) + " " + to_string(value.iterations) + " " +
                              (value.salt.empty() ? string("-") : value.salt) + " " + value.next + " " +
                              (value.bitmap.empty() ? string("-") : to_hex(value.bitmap));
                return;
            }
            case dns_record::NSEC3PARAM: {
                const auto value = records::parse_nsec3param(record);
                record.data = to_string(static_cast<uint32_t>(value.hash_algorithm)) + " " +
                              to_string(static_cast<uint64_t>(value.flags)) + " " + to_string(value.iterations) + " " +
                              (value.salt.empty() ? string("-") : value.salt);
                return;
            }
            default: {
                record.data = to_hex(raw);
                return;
            }
        }
    }

    dns_record parse_resource_record(const byte_t* data, const size_t size, size_t& offset) {
        dns_record record;
        record.name = decode_domain_name(data, size, offset, size);
        record.wire_type = read_u16(data, size, offset, "Incomplete resource record");
        record.type = static_cast<dns_record::raw>(record.wire_type);
        record.class_type = static_cast<dns_class>(read_u16(data, size, offset, "Incomplete resource record"));
        const uint32_t ttl_wire = read_u32(data, size, offset, "Incomplete resource record");
        record.ttl = seconds{ttl_wire > 0x7FFFFFFFU ? 0 : ttl_wire};
        const uint16_t rdlength = read_u16(data, size, offset, "Incomplete resource record");
        if (rdlength > size - offset) {
            fail_parse("RDATA exceeds buffer");
        }
        const size_t rdata_begin = offset;
        const size_t rdata_end = offset + rdlength;
        record.rdata.assign(data + rdata_begin, data + rdata_end);
        fill_record_data(data, size, rdata_begin, rdata_end, true, record);
        offset = rdata_end;
        return record;
    }

    void parse_opt_record(const byte_t* data, const size_t size, size_t& offset, dns_message& message) {
        const string name = decode_domain_name(data, size, offset, size);
        if (!name.empty()) {
            fail_parse("OPT record name must be root");
        }
        const uint16_t type = read_u16(data, size, offset, "Incomplete OPT record");
        if (type != edns::opt_type) {
            fail_parse("Expected OPT record type 41");
        }
        message.edns_udp_payload = read_u16(data, size, offset, "Incomplete OPT record");
        const uint32_t ttl = read_u32(data, size, offset, "Incomplete OPT record");
        message.extended_rcode = static_cast<uint8_t>((ttl >> edns::ext_rcode_shift) & 0xFF);
        message.edns_version = static_cast<uint8_t>((ttl >> edns::version_shift) & 0xFF);
        message.edns_do = (ttl & edns::do_bit) != 0;

        const uint16_t rdlength = read_u16(data, size, offset, "Incomplete OPT record");
        if (rdlength > size - offset) {
            fail_parse("OPT RDATA exceeds buffer");
        }
        const size_t opt_end = offset + rdlength;
        while (offset < opt_end) {
            if (opt_end - offset < 4) {
                fail_parse("Truncated EDNS option header");
            }
            dns_edns_option option;
            option.code = endian::read_be16(data + offset);
            const uint16_t option_length = endian::read_be16(data + offset + 2);
            offset += 4;
            if (option_length > opt_end - offset) {
                fail_parse("EDNS option exceeds RDATA");
            }
            option.data.assign(data + offset, data + offset + option_length);
            offset += option_length;
            message.edns_options.push_back(move(option));
        }
        if (offset != opt_end) {
            fail_parse("OPT RDATA length mismatch");
        }
        message.edns_present = true;
    }

    byte_vector encode_text_rdata(const dns_record& record) {
        const vector<string> tokens = split_tokens(record.data.view());
        switch (static_cast<uint16_t>(record.type)) {
            case dns_record::A: {
                byte_t address[4] = {};
                if (tokens.size() != 1 || ::inet_pton(AF_INET, tokens[0].data(), address) != 1) {
                    fail_dns("Invalid IPv4 address in A record");
                }
                return byte_vector(address, address + 4);
            }
            case dns_record::AAAA: {
                byte_t address[16] = {};
                if (tokens.size() != 1 || ::inet_pton(AF_INET6, tokens[0].data(), address) != 1) {
                    fail_dns("Invalid IPv6 address in AAAA record");
                }
                return byte_vector(address, address + 16);
            }
            case dns_record::NS:
            case dns_record::CNAME:
            case dns_record::PTR: {
                if (tokens.size() != 1) {
                    fail_dns("Invalid domain name in record data");
                }
                return encode_domain_name(tokens[0].view());
            }
            case dns_record::HINFO: {
                if (tokens.size() != 2) {
                    fail_dns("HINFO data must contain CPU and OS");
                }
                byte_vector rdata;
                append_char_string(rdata, tokens[0].view());
                append_char_string(rdata, tokens[1].view());
                return rdata;
            }
            case dns_record::MX: {
                require_token_count(tokens, 2, "MX data must contain preference and exchange");
                byte_vector rdata;
                append_u16(rdata, static_cast<uint16_t>(parse_uint_token(tokens[0], 65535, "Invalid MX preference")));
                const auto exchange = encode_domain_name(tokens[1].view());
                rdata.insert(rdata.end(), exchange.begin(), exchange.end());
                return rdata;
            }
            case dns_record::TXT: {
                byte_vector rdata;
                const string_view text = record.data.view();
                if (text.empty()) {
                    return rdata;
                }
                size_t offset = 0;
                while (offset < text.size()) {
                    const size_t chunk = text.size() - offset > 255 ? 255 : text.size() - offset;
                    rdata.push_back(static_cast<byte_t>(chunk));
                    rdata.insert(rdata.end(), text.begin() + static_cast<ptrdiff_t>(offset),
                                 text.begin() + static_cast<ptrdiff_t>(offset + chunk));
                    offset += chunk;
                }
                return rdata;
            }
            case dns_record::SRV: {
                require_token_count(tokens, 4, "SRV data must contain priority, weight, port and target");
                byte_vector rdata;
                append_u16(rdata, static_cast<uint16_t>(parse_uint_token(tokens[0], 65535, "Invalid SRV priority")));
                append_u16(rdata, static_cast<uint16_t>(parse_uint_token(tokens[1], 65535, "Invalid SRV weight")));
                append_u16(rdata, static_cast<uint16_t>(parse_uint_token(tokens[2], 65535, "Invalid SRV port")));
                const auto target = encode_domain_name(tokens[3].view());
                rdata.insert(rdata.end(), target.begin(), target.end());
                return rdata;
            }
            case dns_record::SOA: {
                require_token_count(tokens, 7, "SOA data must contain seven fields");
                byte_vector rdata;
                const auto mname = encode_domain_name(tokens[0].view());
                const auto rname = encode_domain_name(tokens[1].view());
                rdata.insert(rdata.end(), mname.begin(), mname.end());
                rdata.insert(rdata.end(), rname.begin(), rname.end());
                for (size_t i = 2; i < 7; ++i) {
                    append_u32(rdata, parse_uint_token(tokens[i], 0xFFFFFFFF, "Invalid SOA numeric field"));
                }
                return rdata;
            }
            case dns_record::DNSKEY: {
                require_token_count(tokens, 4, "DNSKEY data must contain four fields");
                byte_vector rdata;
                append_u16(rdata, static_cast<uint16_t>(parse_uint_token(tokens[0], 65535, "Invalid DNSKEY flags")));
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[1], 255, "Invalid DNSKEY protocol")));
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[2], 255, "Invalid DNSKEY algorithm")));
                const auto key = decode_base64(tokens[3], "Invalid DNSKEY public key");
                rdata.insert(rdata.end(), key.begin(), key.end());
                return rdata;
            }
            case dns_record::DS: {
                require_token_count(tokens, 4, "DS data must contain four fields");
                byte_vector rdata;
                append_u16(rdata, static_cast<uint16_t>(parse_uint_token(tokens[0], 65535, "Invalid DS key tag")));
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[1], 255, "Invalid DS algorithm")));
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[2], 255, "Invalid DS digest type")));
                const auto digest = decode_hex(tokens[3], "Invalid DS digest");
                rdata.insert(rdata.end(), digest.begin(), digest.end());
                return rdata;
            }
            case dns_record::SIG:
            case dns_record::RRSIG: {
                require_token_count(tokens, 9, "SIG data must contain nine fields");
                byte_vector rdata;
                append_u16(rdata,
                           static_cast<uint16_t>(parse_uint_token(tokens[0], 65535, "Invalid SIG type covered")));
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[1], 255, "Invalid SIG algorithm")));
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[2], 255, "Invalid SIG labels")));
                append_u32(rdata, parse_uint_token(tokens[3], 0xFFFFFFFF, "Invalid SIG original TTL"));
                append_u32(rdata, parse_uint_token(tokens[4], 0xFFFFFFFF, "Invalid SIG expiration"));
                append_u32(rdata, parse_uint_token(tokens[5], 0xFFFFFFFF, "Invalid SIG inception"));
                append_u16(rdata, static_cast<uint16_t>(parse_uint_token(tokens[6], 65535, "Invalid SIG key tag")));
                const auto signer = encode_domain_name(tokens[7].view());
                rdata.insert(rdata.end(), signer.begin(), signer.end());
                const auto signature = decode_base64(tokens[8], "Invalid SIG signature");
                rdata.insert(rdata.end(), signature.begin(), signature.end());
                return rdata;
            }
            case dns_record::NSEC: {
                require_token_count(tokens, 2, "NSEC data must contain next name and bitmap");
                byte_vector rdata = encode_domain_name(tokens[0].view());
                const auto bitmap = decode_hex_or_empty(tokens[1], "Invalid NSEC type bitmap");
                rdata.insert(rdata.end(), bitmap.begin(), bitmap.end());
                return rdata;
            }
            case dns_record::CAA: {
                require_token_count(tokens, 3, "CAA data must contain flags, tag and value");
                byte_vector rdata;
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[0], 255, "Invalid CAA flags")));
                if (tokens[1].size() > 255) {
                    fail_dns("CAA tag exceeds 255 bytes");
                }
                if (tokens[1].empty()) {
                    fail_dns("CAA tag must not be empty");
                }
                for (const char c: tokens[1]) {
                    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
                        fail_dns("CAA tag must be alphanumeric");
                    }
                }
                rdata.push_back(static_cast<byte_t>(tokens[1].size()));
                rdata.insert(rdata.end(), tokens[1].begin(), tokens[1].end());
                rdata.insert(rdata.end(), tokens[2].begin(), tokens[2].end());
                return rdata;
            }
            case dns_record::NAPTR: {
                require_token_count(tokens, 6, "NAPTR data must contain six fields");
                byte_vector rdata;
                append_u16(rdata, static_cast<uint16_t>(parse_uint_token(tokens[0], 65535, "Invalid NAPTR order")));
                append_u16(rdata,
                           static_cast<uint16_t>(parse_uint_token(tokens[1], 65535, "Invalid NAPTR preference")));
                append_char_string(rdata, tokens[2].view());
                append_char_string(rdata, tokens[3].view());
                append_char_string(rdata, tokens[4].view());
                const auto replacement = encode_domain_name(tokens[5].view());
                rdata.insert(rdata.end(), replacement.begin(), replacement.end());
                return rdata;
            }
            case dns_record::TLSA: {
                require_token_count(tokens, 4, "TLSA data must contain four fields");
                byte_vector rdata;
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[0], 255, "Invalid TLSA usage")));
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[1], 255, "Invalid TLSA selector")));
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[2], 255, "Invalid TLSA matching type")));
                const auto association = decode_hex(tokens[3], "Invalid TLSA certificate association");
                rdata.insert(rdata.end(), association.begin(), association.end());
                return rdata;
            }
            case dns_record::SVCB:
            case dns_record::HTTPS: {
                if (tokens.size() != 3) {
                    fail_dns("SVCB data must contain priority, target and parameters");
                }
                byte_vector rdata;
                append_u16(rdata, static_cast<uint16_t>(parse_uint_token(tokens[0], 65535, "Invalid SVCB priority")));
                const auto target = encode_domain_name(tokens[1].view());
                rdata.insert(rdata.end(), target.begin(), target.end());
                const auto params = decode_hex_or_empty(tokens[2], "Invalid SVCB parameters");
                rdata.insert(rdata.end(), params.begin(), params.end());
                return rdata;
            }
            case dns_record::SSHFP: {
                require_token_count(tokens, 3, "SSHFP data must contain three fields");
                byte_vector rdata;
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[0], 255, "Invalid SSHFP algorithm")));
                rdata.push_back(
                        static_cast<byte_t>(parse_uint_token(tokens[1], 255, "Invalid SSHFP fingerprint type")));
                const auto fingerprint = decode_hex(tokens[2], "Invalid SSHFP fingerprint");
                rdata.insert(rdata.end(), fingerprint.begin(), fingerprint.end());
                return rdata;
            }
            case dns_record::URI: {
                require_token_count(tokens, 3, "URI data must contain priority, weight and target");
                byte_vector rdata;
                append_u16(rdata, static_cast<uint16_t>(parse_uint_token(tokens[0], 65535, "Invalid URI priority")));
                append_u16(rdata, static_cast<uint16_t>(parse_uint_token(tokens[1], 65535, "Invalid URI weight")));
                rdata.insert(rdata.end(), tokens[2].begin(), tokens[2].end());
                return rdata;
            }
            case dns_record::NSEC3: {
                require_token_count(tokens, 6, "NSEC3 data must contain six fields");
                byte_vector rdata;
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[0], 255, "Invalid NSEC3 hash algorithm")));
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[1], 255, "Invalid NSEC3 flags")));
                append_u16(rdata,
                           static_cast<uint16_t>(parse_uint_token(tokens[2], 65535, "Invalid NSEC3 iterations")));
                const auto salt = decode_hex_or_empty(tokens[3], "Invalid NSEC3 salt");
                if (salt.size() > 255) {
                    fail_dns("NSEC3 salt exceeds 255 bytes");
                }
                rdata.push_back(static_cast<byte_t>(salt.size()));
                rdata.insert(rdata.end(), salt.begin(), salt.end());
                const auto next = decode_hex_or_empty(tokens[4], "Invalid NSEC3 next hash");
                if (next.size() > 255) {
                    fail_dns("NSEC3 next hash exceeds 255 bytes");
                }
                rdata.push_back(static_cast<byte_t>(next.size()));
                rdata.insert(rdata.end(), next.begin(), next.end());
                const auto bitmap = decode_hex_or_empty(tokens[5], "Invalid NSEC3 type bitmap");
                rdata.insert(rdata.end(), bitmap.begin(), bitmap.end());
                return rdata;
            }
            case dns_record::NSEC3PARAM: {
                require_token_count(tokens, 4, "NSEC3PARAM data must contain four fields");
                byte_vector rdata;
                rdata.push_back(
                        static_cast<byte_t>(parse_uint_token(tokens[0], 255, "Invalid NSEC3PARAM hash algorithm")));
                rdata.push_back(static_cast<byte_t>(parse_uint_token(tokens[1], 255, "Invalid NSEC3PARAM flags")));
                append_u16(rdata,
                           static_cast<uint16_t>(parse_uint_token(tokens[2], 65535, "Invalid NSEC3PARAM iterations")));
                const auto salt = decode_hex_or_empty(tokens[3], "Invalid NSEC3PARAM salt");
                if (salt.size() > 255) {
                    fail_dns("NSEC3PARAM salt exceeds 255 bytes");
                }
                rdata.push_back(static_cast<byte_t>(salt.size()));
                rdata.insert(rdata.end(), salt.begin(), salt.end());
                return rdata;
            }
            default:
                return {};
        }
    }
} // namespace


dns_record::dns_record() = default;

dns_record::dns_record(string n, const raw t, const dns_class c, const uint32_t ttl_val, string d) :
name(move(n)),
data(move(d)),
ttl(ttl_val),
type(t),
class_type(c) {}

uint16_t dns_record::effective_type() const noexcept {
    return wire_type != 0 ? wire_type : static_cast<uint16_t>(type);
}

dns_srv_record::dns_srv_record() = default;

dns_srv_record::dns_srv_record(const uint16_t prio, const uint16_t w, const uint16_t p, string t) :
priority(prio),
weight(w),
port(p),
target(move(t)) {}

dns_soa_record::dns_soa_record() = default;

dns_edns_option edns::make_client_subnet(const string_view address, const uint8_t source_prefix) {
    const string text(address);
    uint16_t family = 0;
    byte_t bytes[16] = {};
    if (address.contains(':')) {
        family = 2;
        if (source_prefix > 128 || ::inet_pton(AF_INET6, text.data(), bytes) != 1) {
            NEFORCE_THROW_EXCEPTION(dns_exception("Invalid IPv6 ECS address or prefix"));
        }
    } else {
        family = 1;
        if (source_prefix > 32 || ::inet_pton(AF_INET, text.data(), bytes) != 1) {
            NEFORCE_THROW_EXCEPTION(dns_exception("Invalid IPv4 ECS address or prefix"));
        }
    }

    const size_t prefix_bytes = (static_cast<size_t>(source_prefix) + 7) / 8;
    dns_edns_option option;
    option.code = edns::client_subnet;
    option.data.reserve(4 + prefix_bytes);
    option.data.push_back(static_cast<byte_t>((family >> 8) & 0xFF));
    option.data.push_back(static_cast<byte_t>(family & 0xFF));
    option.data.push_back(source_prefix);
    option.data.push_back(0);
    option.data.insert(option.data.end(), bytes, bytes + prefix_bytes);
    if (prefix_bytes > 0 && (source_prefix % 8) != 0) {
        const auto mask = static_cast<uint8_t>(0xFF << (8 - (source_prefix % 8)));
        option.data.back() = static_cast<byte_t>(option.data.back() & mask);
    }
    return option;
}

dns_edns_option edns::make_cookie(const byte_vector& client_cookie, const byte_vector& server_cookie) {
    if (client_cookie.size() != 8) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNS client cookie must be exactly 8 bytes"));
    }
    if (!server_cookie.empty() && (server_cookie.size() < 8 || server_cookie.size() > 32)) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNS server cookie must be 8-32 bytes"));
    }
    dns_edns_option option;
    option.code = edns::cookie;
    option.data = client_cookie;
    option.data.insert(option.data.end(), server_cookie.begin(), server_cookie.end());
    return option;
}

dns_edns_option edns::make_padding(const size_t size) {
    dns_edns_option option;
    option.code = edns::padding;
    option.data.assign(size, 0);
    return option;
}

records::hinfo records::parse_hinfo(const dns_record& record) {
    size_t offset = 0;
    hinfo value;
    value.cpu = read_char_string(record.rdata, offset, "HINFO CPU string exceeds RDATA");
    value.os = read_char_string(record.rdata, offset, "HINFO OS string exceeds RDATA");
    if (offset != record.rdata.size()) {
        fail_parse("Trailing bytes in HINFO RDATA");
    }
    return value;
}

records::sshfp records::parse_sshfp(const dns_record& record) {
    if (record.rdata.size() < 2) {
        fail_parse("Invalid SSHFP record length");
    }
    sshfp value;
    value.algorithm = record.rdata[0];
    value.fingerprint_type = record.rdata[1];
    value.fingerprint = to_hex(record.rdata, 2);
    return value;
}

records::uri records::parse_uri(const dns_record& record) {
    if (record.rdata.size() < 4) {
        fail_parse("Invalid URI record length");
    }
    uri value;
    value.priority = endian::read_be16(record.rdata.data());
    value.weight = endian::read_be16(record.rdata.data() + 2);
    value.target.assign(reinterpret_cast<const char*>(record.rdata.data() + 4), record.rdata.size() - 4);
    return value;
}

records::nsec3 records::parse_nsec3(const dns_record& record) {
    const byte_vector& rdata = record.rdata;
    if (rdata.size() < 5) {
        fail_parse("Invalid NSEC3 record length");
    }
    nsec3 value;
    value.hash_algorithm = rdata[0];
    value.flags = rdata[1];
    value.iterations = endian::read_be16(rdata.data() + 2);
    size_t offset = 4;
    const size_t salt_length = rdata[offset++];
    if (salt_length > rdata.size() - offset) {
        fail_parse("NSEC3 salt exceeds RDATA");
    }
    value.salt = to_hex(rdata.data() + offset, salt_length);
    offset += salt_length;
    if (offset >= rdata.size()) {
        fail_parse("NSEC3 next hash length missing");
    }
    const size_t next_length = rdata[offset++];
    if (next_length > rdata.size() - offset) {
        fail_parse("NSEC3 next hash exceeds RDATA");
    }
    value.next = to_hex(rdata.data() + offset, next_length);
    offset += next_length;
    value.bitmap.assign(rdata.begin() + static_cast<ptrdiff_t>(offset), rdata.end());
    return value;
}

records::nsec3param records::parse_nsec3param(const dns_record& record) {
    const byte_vector& rdata = record.rdata;
    if (rdata.size() < 5) {
        fail_parse("Invalid NSEC3PARAM record length");
    }
    nsec3param value;
    value.hash_algorithm = rdata[0];
    value.flags = rdata[1];
    value.iterations = endian::read_be16(rdata.data() + 2);
    size_t offset = 4;
    const size_t salt_length = rdata[offset++];
    if (salt_length > rdata.size() - offset) {
        fail_parse("NSEC3PARAM salt exceeds RDATA");
    }
    if (salt_length != rdata.size() - offset) {
        fail_parse("Trailing bytes in NSEC3PARAM RDATA");
    }
    value.salt = to_hex(rdata.data() + offset, salt_length);
    return value;
}

records::sig records::parse_sig(const dns_record& record) {
    const byte_vector& rdata = record.rdata;
    if (rdata.size() < 18) {
        fail_parse("Invalid SIG record length");
    }
    sig value;
    value.type_covered = endian::read_be16(rdata.data());
    value.algorithm = rdata[2];
    value.labels = rdata[3];
    value.original_ttl = endian::read_be32(rdata.data() + 4);
    value.expiration = endian::read_be32(rdata.data() + 8);
    value.inception = endian::read_be32(rdata.data() + 12);
    value.key_tag = endian::read_be16(rdata.data() + 16);
    size_t offset = 18;
    value.signer = decode_domain_name(rdata.data(), rdata.size(), offset, rdata.size(), false);
    value.signature.assign(rdata.begin() + static_cast<ptrdiff_t>(offset), rdata.end());
    return value;
}

dns_record dns_record::raw_record(string n, const uint16_t type, const dns_class c, const seconds ttl_val,
                                  byte_vector rdata) {
    dns_record record;
    record.name = move(n);
    record.type = static_cast<raw>(type);
    record.wire_type = type;
    record.class_type = c;
    record.ttl = ttl_val;
    record.rdata = move(rdata);
    if (record.rdata.empty()) {
        record.data = "";
        return record;
    }
    try {
        // Describe a copy so the caller-provided RDATA stays byte-for-byte intact.
        dns_record probe(record);
        fill_record_data(probe.rdata.data(), probe.rdata.size(), 0, probe.rdata.size(), false, probe);
        record.data = move(probe.data);
    } catch (...) {
        record.data = to_hex(record.rdata);
    }
    return record;
}

byte_vector dns_record::serialize_record(const dns_record& record) {
    const byte_vector name = encode_domain_name(record.name.view());
    byte_vector rdata;
    if (!record.rdata.empty()) {
        rdata = record.rdata;
    } else {
        rdata = encode_text_rdata(record);
    }
    if (rdata.size() > 65535) {
        fail_dns("RDATA exceeds 65535 bytes");
    }

    byte_vector out;
    out.reserve(name.size() + 10 + rdata.size());
    out.insert(out.end(), name.begin(), name.end());
    append_u16(out, record.effective_type());
    append_u16(out, static_cast<uint16_t>(record.class_type));
    const int64_t ttl_value = record.ttl.count();
    if (ttl_value < 0 || ttl_value > 0xFFFFFFFFLL) {
        fail_dns("Record TTL is out of range");
    }
    append_u32(out, static_cast<uint32_t>(ttl_value));
    append_u16(out, static_cast<uint16_t>(rdata.size()));
    out.insert(out.end(), rdata.begin(), rdata.end());
    return out;
}

uint16_t dns_message::full_rcode() const noexcept {
    return static_cast<uint16_t>(extended_rcode) << 4 | static_cast<uint16_t>(rcode);
}

bool dns_message::is_response() const noexcept { return qr; }

void dns_message::add_question(string name, const dns_record::raw type, const dns_class qclass) {
    dns_question question;
    question.name = move(name);
    question.type = type;
    question.qclass = qclass;
    questions.push_back(move(question));
}

void dns_message::add_question(dns_question question) { questions.push_back(move(question)); }

void dns_message::add_record(const dns_section section, dns_record record) {
    switch (section) {
        case dns_section::question: {
            dns_question question;
            question.name = move(record.name);
            question.type = record.type;
            question.qclass = record.class_type;
            questions.push_back(move(question));
            return;
        }
        case dns_section::answer:
            answers.push_back(move(record));
            return;
        case dns_section::authority:
            authorities.push_back(move(record));
            return;
        case dns_section::additional:
            additionals.push_back(move(record));
            return;
        default:
            fail_dns("Unknown DNS section");
    }
}

void dns_message::set_edns(const uint16_t udp_payload, const uint8_t version, const bool dnssec_ok,
                           vector<dns_edns_option> options) {
    edns_present = true;
    edns_udp_payload = udp_payload;
    edns_version = version;
    edns_do = dnssec_ok;
    edns_options = move(options);
}

optional<dns_record> dns_message::find_opt() const {
    if (!edns_present) {
        return none;
    }
    dns_record record;
    record.name = "";
    record.type = dns_record::RAW_RR;
    record.wire_type = edns::opt_type;
    record.class_type = static_cast<dns_class>(edns_udp_payload == 0 ? edns::default_udp_payload : edns_udp_payload);
    const uint32_t ttl = static_cast<uint32_t>(extended_rcode) << edns::ext_rcode_shift |
                         static_cast<uint32_t>(edns_version) << edns::version_shift | (edns_do ? edns::do_bit : 0);
    record.ttl = seconds{ttl};
    for (const auto& option: edns_options) {
        append_u16(record.rdata, option.code);
        append_u16(record.rdata, static_cast<uint16_t>(option.data.size()));
        record.rdata.insert(record.rdata.end(), option.data.begin(), option.data.end());
    }
    record.data = to_hex(record.rdata);
    return optional<dns_record>{move(record)};
}

dns_message dns_message::parse(const string_view data, const dns_parse_options& options) {
    const auto* bytes = reinterpret_cast<const byte_t*>(data.data());
    const size_t size = data.size();
    if (size < sizeof(dns_header)) {
        fail_parse("DNS message too short");
    }

    dns_message message;
    size_t offset = 0;
    message.id = read_u16(bytes, size, offset, "Incomplete DNS header");
    const uint16_t flags = read_u16(bytes, size, offset, "Incomplete DNS header");
    const uint16_t qdcount = read_u16(bytes, size, offset, "Incomplete DNS header");
    const uint16_t ancount = read_u16(bytes, size, offset, "Incomplete DNS header");
    const uint16_t nscount = read_u16(bytes, size, offset, "Incomplete DNS header");
    const uint16_t arcount = read_u16(bytes, size, offset, "Incomplete DNS header");

    message.qr = (flags & 0x8000) != 0;
    message.opcode = static_cast<dns_opcode>((flags >> 11) & 0x0F);
    message.aa = (flags & 0x0400) != 0;
    message.tc = (flags & 0x0200) != 0;
    message.rd = (flags & 0x0100) != 0;
    message.ra = (flags & 0x0080) != 0;
    message.ad = (flags & 0x0020) != 0;
    message.cd = (flags & 0x0010) != 0;
    message.rcode = static_cast<dns_response>(flags & 0x000F);

    if (options.check_id && message.id != *options.check_id) {
        fail_parse(format("DNS message ID mismatch: expected {}, got {}", *options.check_id, message.id));
    }
    if (options.expected_question && qdcount != 1) {
        fail_parse("DNS message question count must be one when a question is expected");
    }

    const auto reserve_hint = [&](const uint16_t count, const size_t minimum) {
        const size_t available = size > offset ? (size - offset) / minimum : 0;
        return static_cast<size_t>(count) < available ? static_cast<size_t>(count) : available;
    };

    message.questions.reserve(reserve_hint(qdcount, 5));
    for (uint16_t i = 0; i < qdcount; ++i) {
        dns_question question;
        question.name = decode_domain_name(bytes, size, offset, size);
        question.type = static_cast<dns_record::raw>(read_u16(bytes, size, offset, "Question section exceeds buffer"));
        question.qclass = static_cast<dns_class>(read_u16(bytes, size, offset, "Question section exceeds buffer"));
        message.questions.push_back(move(question));
    }

    if (options.expected_question) {
        string expected(*options.expected_question);
        while (!expected.empty() && expected.back() == '.') {
            expected.pop_back();
        }
        if (message.questions.front().name != expected) {
            fail_parse("DNS question name mismatch");
        }
    }

    message.answers.reserve(reserve_hint(ancount, 11));
    for (uint16_t i = 0; i < ancount; ++i) {
        auto record = parse_resource_record(bytes, size, offset);
        if (record.effective_type() == edns::opt_type) {
            fail_parse("OPT record is only allowed in the additional section");
        }
        message.answers.push_back(move(record));
    }

    message.authorities.reserve(reserve_hint(nscount, 11));
    for (uint16_t i = 0; i < nscount; ++i) {
        auto record = parse_resource_record(bytes, size, offset);
        if (record.effective_type() == edns::opt_type) {
            fail_parse("OPT record is only allowed in the additional section");
        }
        message.authorities.push_back(move(record));
    }

    message.additionals.reserve(reserve_hint(arcount, 11));
    bool opt_seen = false;
    for (uint16_t i = 0; i < arcount; ++i) {
        const size_t record_begin = offset;
        const string name = decode_domain_name(bytes, size, offset, size);
        if (offset + 2 > size) {
            fail_parse("Additional section exceeds buffer");
        }
        const uint16_t type = endian::read_be16(bytes + offset);
        if (type != edns::opt_type) {
            offset = record_begin;
            message.additionals.push_back(parse_resource_record(bytes, size, offset));
            continue;
        }
        if (opt_seen) {
            fail_parse("Multiple OPT records");
        }
        opt_seen = true;
        if (!name.empty()) {
            fail_parse("OPT record name must be root");
        }
        offset = record_begin;
        parse_opt_record(bytes, size, offset, message);
    }

    return message;
}

dns_message dns_message::parse(const byte_vector& data, const dns_parse_options& options) {
    if (data.empty()) {
        return parse(string_view{}, options);
    }
    return parse(string_view{reinterpret_cast<const char*>(data.data()), data.size()}, options);
}

byte_vector dns_message::serialize() const {
    size_t additional_count = 0;
    for (const auto& record: additionals) {
        if (edns_present && record.effective_type() == edns::opt_type) {
            continue;
        }
        ++additional_count;
    }
    const size_t arcount = additional_count + (edns_present ? 1 : 0);
    if (questions.size() > 65535 || answers.size() > 65535 || authorities.size() > 65535 || arcount > 65535) {
        fail_dns("DNS section count exceeds 65535");
    }
    if (extended_rcode != 0 && !edns_present) {
        fail_dns("Extended RCODE requires an EDNS OPT record");
    }
    if (static_cast<uint8_t>(rcode) > 0x0F) {
        fail_dns("DNS RCODE exceeds 4 bits");
    }
    if (static_cast<uint8_t>(opcode) > 0x0F) {
        fail_dns("DNS opcode exceeds 4 bits");
    }

    uint16_t flags = 0;
    if (qr) {
        flags |= 0x8000;
    }
    flags |= static_cast<uint16_t>(static_cast<uint16_t>(opcode) & 0x0F) << 11;
    if (aa) {
        flags |= 0x0400;
    }
    if (tc) {
        flags |= 0x0200;
    }
    if (rd) {
        flags |= 0x0100;
    }
    if (ra) {
        flags |= 0x0080;
    }
    if (ad) {
        flags |= 0x0020;
    }
    if (cd) {
        flags |= 0x0010;
    }
    flags |= static_cast<uint16_t>(rcode) & 0x0F;

    byte_vector out;
    out.resize(sizeof(dns_header));
    endian::write_be16(out.data(), id);
    endian::write_be16(out.data() + 2, flags);
    endian::write_be16(out.data() + 4, static_cast<uint16_t>(questions.size()));
    endian::write_be16(out.data() + 6, static_cast<uint16_t>(answers.size()));
    endian::write_be16(out.data() + 8, static_cast<uint16_t>(authorities.size()));
    endian::write_be16(out.data() + 10, static_cast<uint16_t>(arcount));

    for (const auto& question: questions) {
        const auto encoded = encode_domain_name(question.name.view());
        out.insert(out.end(), encoded.begin(), encoded.end());
        append_u16(out, static_cast<uint16_t>(question.type));
        append_u16(out, static_cast<uint16_t>(question.qclass));
    }

    const auto append_section = [&out](const vector<dns_record>& section) {
        for (const auto& record: section) {
            const auto encoded = dns_record::serialize_record(record);
            out.insert(out.end(), encoded.begin(), encoded.end());
        }
    };
    append_section(answers);
    append_section(authorities);
    for (const auto& record: additionals) {
        if (edns_present && record.effective_type() == edns::opt_type) {
            continue;
        }
        const auto encoded = dns_record::serialize_record(record);
        out.insert(out.end(), encoded.begin(), encoded.end());
    }

    if (edns_present) {
        size_t option_bytes = 0;
        for (const auto& option: edns_options) {
            option_bytes += 4 + option.data.size();
        }
        if (option_bytes > 65535) {
            fail_dns("EDNS options exceed 65535 bytes");
        }
        uint16_t payload = edns_udp_payload == 0 ? edns::default_udp_payload : edns_udp_payload;
        if (payload < 512) {
            payload = 512;
        } else if (payload > edns::max_udp_payload) {
            payload = edns::max_udp_payload;
        }
        out.push_back(0);
        append_u16(out, edns::opt_type);
        append_u16(out, payload);
        const uint32_t ttl = static_cast<uint32_t>(extended_rcode) << edns::ext_rcode_shift |
                             static_cast<uint32_t>(edns_version) << edns::version_shift | (edns_do ? edns::do_bit : 0);
        append_u32(out, ttl);
        append_u16(out, static_cast<uint16_t>(option_bytes));
        for (const auto& option: edns_options) {
            append_u16(out, option.code);
            append_u16(out, static_cast<uint16_t>(option.data.size()));
            out.insert(out.end(), option.data.begin(), option.data.end());
        }
    }
    return out;
}

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
