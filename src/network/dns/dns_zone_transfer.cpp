#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <NeForce/network/dns/dns_zone_transfer.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <openssl/evp.h>
#include <openssl/hmac.h>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

namespace {
    // Hard limits so a misbehaving server cannot keep the client reading forever.
    constexpr size_t max_zone_messages = 65536;
    constexpr size_t max_zone_records = 10000000;
    constexpr size_t max_ixfr_deltas = 1u << 20;

    constexpr uint16_t axfr_query_type = 252;
    constexpr uint16_t ixfr_query_type = 251;

    constexpr uint16_t tsig_record_type = 250;
    constexpr uint16_t tsig_class_any = 255;
    constexpr uint16_t tsig_error_badsig = 16;
    constexpr uint16_t tsig_error_badkey = 17;
    constexpr uint16_t tsig_error_badtime = 18;
    constexpr uint16_t tsig_error_badtrunc = 22;
    // RFC 8945 §5.3.1: up to 99 unsigned messages may follow the last signed one.
    constexpr size_t max_unsigned_tsig_messages = 99;

    uint16_t read_u16(const byte_vector& data, const size_t offset) noexcept {
        return endian::read_be16(data.data() + offset);
    }

    void append_u16(byte_vector& data, const uint16_t value) {
        const size_t offset = data.size();
        data.resize(offset + 2);
        endian::write_be16(data.data() + offset, value);
    }

    void append_u32(byte_vector& data, const uint32_t value) {
        const size_t offset = data.size();
        data.resize(offset + 4);
        endian::write_be32(data.data() + offset, value);
    }

    void append_u48(byte_vector& data, const uint64_t value) {
        append_u16(data, static_cast<uint16_t>((value >> 32) & 0xFFFFU));
        append_u32(data, static_cast<uint32_t>(value & 0xFFFFFFFFU));
    }

    void append_bytes(byte_vector& data, const byte_vector& source) {
        data.insert(data.end(), source.begin(), source.end());
    }

    byte_vector encode_name(const string_view name) {
        if (name == ".") {
            return byte_vector{0};
        }

        string value(name);
        while (!value.empty() && value.back() == '.') {
            value.pop_back();
        }
        if (value.empty() || value.length() > 253) {
            NEFORCE_THROW_EXCEPTION(dns_exception("Invalid zone name length"));
        }

        byte_vector encoded;
        encoded.reserve(value.length() + 2);
        size_t start = 0;
        size_t position = 0;
        while ((position = value.find('.', start)) != string::npos) {
            const auto length = position - start;
            if (length == 0 || length > 63) {
                NEFORCE_THROW_EXCEPTION(dns_exception("Invalid label length in zone name"));
            }
            encoded.push_back(static_cast<byte_t>(length));
            encoded.insert(encoded.end(), value.begin() + start, value.begin() + position);
            start = position + 1;
        }
        if (start < value.length()) {
            const auto length = value.length() - start;
            if (length > 63) {
                NEFORCE_THROW_EXCEPTION(dns_exception("Invalid label length in zone name"));
            }
            encoded.push_back(static_cast<byte_t>(length));
            encoded.insert(encoded.end(), value.begin() + start, value.end());
        }
        encoded.push_back(0);
        return encoded;
    }

    // RFC 4034 §6.2 canonical form: names are uncompressed and lowercased.
    byte_vector encode_canonical_name(const string_view name) {
        string value(name);
        for (char& chr: value) {
            chr = to_lowercase(chr);
        }
        return encode_name(value.view());
    }

    // Decode a possibly compressed name from a full message; `offset` is advanced past it.
    string decode_name(const byte_vector& data, size_t& offset) {
        const size_t size = data.size();
        size_t position = offset;
        size_t next_offset = position;
        size_t wire_length = 0;
        bool jumped = false;
        bool terminated = false;
        string name;

        while (position < size) {
            const byte_t length = data[position];
            if ((length & 0xC0) == 0xC0) {
                if (position + 1 >= size) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Truncated compression pointer"));
                }
                const size_t pointer = (static_cast<size_t>(length & 0x3F) << 8) | data[position + 1];
                if (pointer >= position) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Compression pointer must point backwards"));
                }
                if (!jumped) {
                    next_offset = position + 2;
                }
                jumped = true;
                position = pointer;
                continue;
            }
            if ((length & 0xC0) != 0) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Reserved label type"));
            }
            if (length == 0) {
                ++position;
                terminated = true;
                break;
            }
            if (position + 1 + length > size) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Domain name exceeds the buffer"));
            }
            wire_length += static_cast<size_t>(length) + 1;
            if (wire_length + 1 > 255) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Domain name is too long"));
            }
            if (!name.empty()) {
                name += '.';
            }
            name.append(reinterpret_cast<const char*>(&data[position + 1]), length);
            position += 1 + length;
        }

        if (!terminated) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Domain name is not terminated"));
        }
        offset = jumped ? next_offset : position;
        return name;
    }

    // TSIG names must not be compressed (RFC 8945 §4.2), so decoding is bounded by the RDATA.
    string decode_uncompressed_name(const byte_vector& data, size_t& offset, const size_t limit) {
        string name;
        while (offset < limit) {
            const byte_t length = data[offset++];
            if (length == 0) {
                return name;
            }
            if ((length & 0xC0) != 0) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Compressed name in TSIG RDATA"));
            }
            if (offset + length > limit) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("TSIG name exceeds the RDATA"));
            }
            if (!name.empty()) {
                name += '.';
            }
            name.append(reinterpret_cast<const char*>(&data[offset]), length);
            offset += length;
        }
        NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("TSIG name is not terminated"));
    }

    // DNS names compare case-insensitively and ignore a trailing root dot.
    bool name_equal(const string_view left, const string_view right) noexcept {
        size_t left_size = left.size();
        while (left_size > 0 && left[left_size - 1] == '.') {
            --left_size;
        }
        size_t right_size = right.size();
        while (right_size > 0 && right[right_size - 1] == '.') {
            --right_size;
        }
        if (left_size != right_size) {
            return false;
        }
        for (size_t index = 0; index < left_size; ++index) {
            if (to_lowercase(left[index]) != to_lowercase(right[index])) {
                return false;
            }
        }
        return true;
    }

    // RFC 1982 serial number arithmetic: is lhs strictly newer than rhs?
    bool serial_is_greater(const uint32_t lhs, const uint32_t rhs) noexcept {
        return lhs != rhs && (lhs - rhs) < 0x80000000U;
    }

    // Shared deadline covering the connection setup and every response message.
    class transfer_deadline {
    public:
        explicit transfer_deadline(const milliseconds total) noexcept :
        enabled_(total > milliseconds(0)),
        expires_at_(steady_clock::now() + total) {}

        NEFORCE_NODISCARD bool enabled() const noexcept { return enabled_; }

        // Effective timeout for the next I/O: the smaller of `cap` and the remaining budget.
        NEFORCE_NODISCARD milliseconds budget(const milliseconds cap) const {
            if (!enabled_) {
                return cap;
            }
            const auto now = steady_clock::now();
            if (now >= expires_at_) {
                NEFORCE_THROW_EXCEPTION(dns_exception::timeout());
            }
            auto left = time_cast<milliseconds>(expires_at_ - now);
            if (left < milliseconds(1)) {
                left = milliseconds(1);
            }
            return left < cap ? left : cap;
        }

        void check() const {
            if (enabled_ && steady_clock::now() >= expires_at_) {
                NEFORCE_THROW_EXCEPTION(dns_exception::timeout());
            }
        }

    private:
        bool enabled_;
        steady_clock::time_point expires_at_;
    };

    struct tsig_algorithm_spec {
        const char* name;
        const char* wire_name;
        const EVP_MD* (*digest)();
    };

    const tsig_algorithm_spec tsig_algorithms[] = {
            {"hmac-md5", "hmac-md5.sig-alg.reg.int", EVP_md5},
            {"hmac-md5.sig-alg.reg.int", "hmac-md5.sig-alg.reg.int", EVP_md5},
            {"hmac-sha1", "hmac-sha1", EVP_sha1},
            {"hmac-sha256", "hmac-sha256", EVP_sha256},
            {"hmac-sha512", "hmac-sha512", EVP_sha512},
    };

    string normalize_algorithm_name(const string_view name) {
        string value(name);
        while (!value.empty() && value.back() == '.') {
            value.pop_back();
        }
        for (char& chr: value) {
            chr = to_lowercase(chr);
        }
        return value;
    }

    uint64_t tsig_time_now() noexcept {
        const auto seconds_since_epoch = system_clock::to_seconds(system_clock::now()).count();
        return seconds_since_epoch > 0 ? static_cast<uint64_t>(seconds_since_epoch) : 0;
    }

    byte_vector hmac_compute(const EVP_MD* digest, const byte_vector& secret, const byte_vector& data) {
        if (digest == nullptr) {
            NEFORCE_THROW_EXCEPTION(dns_exception("TSIG digest is not configured"));
        }
        if (secret.size() > 0x7FFFFFFFU) {
            NEFORCE_THROW_EXCEPTION(dns_exception("TSIG secret is too long"));
        }
        byte_vector output(EVP_MAX_MD_SIZE);
        unsigned int length = 0;
        constexpr byte_t empty = 0;
        const byte_t* content = data.empty() ? &empty : data.data();
        if (::HMAC(digest, secret.data(), static_cast<int>(secret.size()), content, data.size(), output.data(),
                   &length) == nullptr) {
            NEFORCE_THROW_EXCEPTION(dns_exception("Failed to compute the TSIG MAC"));
        }
        output.resize(length);
        return output;
    }

    // Constant-time comparison to avoid leaking how many MAC bytes matched.
    bool mac_equal(const byte_vector& expected, const byte_vector& actual) noexcept {
        if (actual.empty() || actual.size() > expected.size()) {
            return false;
        }
        uint32_t difference = 0;
        for (size_t index = 0; index < actual.size(); ++index) {
            difference |= static_cast<uint32_t>(expected[index] ^ actual[index]);
        }
        return difference == 0;
    }

    struct tsig_config {
        bool enabled{false};
        string key_name;
        string algorithm_name;
        const EVP_MD* digest{nullptr};
        byte_vector secret;
        uint16_t fudge{300};
        size_t mac_length{0};
    };

    tsig_config make_tsig_config(const dns_zone_transfer::config& source) {
        tsig_config result;
        if (source.tsig_key_name.empty() && source.tsig_secret.empty()) {
            return result;
        }
        if (source.tsig_key_name.empty() || source.tsig_secret.empty()) {
            NEFORCE_THROW_EXCEPTION(dns_exception("TSIG key name and shared secret must be configured together"));
        }
        if (source.tsig_fudge < seconds(0) || source.tsig_fudge.count() > 65535) {
            NEFORCE_THROW_EXCEPTION(dns_exception("TSIG fudge must be between 0 and 65535 seconds"));
        }

        const string requested = normalize_algorithm_name(source.tsig_algorithm.empty() ? string_view("hmac-sha256")
                                                                                        : source.tsig_algorithm.view());
        for (const auto& spec: tsig_algorithms) {
            if (requested == spec.name) {
                result.digest = spec.digest();
                result.algorithm_name = spec.wire_name;
                break;
            }
        }
        if (result.digest == nullptr) {
            NEFORCE_THROW_EXCEPTION(dns_exception("Unsupported TSIG algorithm: " + source.tsig_algorithm));
        }

        result.enabled = true;
        result.key_name = source.tsig_key_name;
        result.secret = source.tsig_secret;
        result.fudge = static_cast<uint16_t>(source.tsig_fudge.count());
        result.mac_length = static_cast<size_t>(EVP_MD_size(result.digest));
        if (result.mac_length == 0) {
            NEFORCE_THROW_EXCEPTION(dns_exception("Unsupported TSIG algorithm: " + source.tsig_algorithm));
        }
        return result;
    }

    // TSIG variables (RFC 8945 §4.3.3) with canonical names and network byte order fields.
    byte_vector tsig_variables(const string_view key_name, const string_view algorithm_name, const uint64_t time_signed,
                               const uint16_t fudge, const uint16_t error, const byte_vector& other) {
        byte_vector data = encode_canonical_name(key_name);
        append_u16(data, tsig_class_any);
        append_u32(data, 0); // TTL
        append_bytes(data, encode_canonical_name(algorithm_name));
        append_u48(data, time_signed);
        append_u16(data, fudge);
        append_u16(data, error);
        append_u16(data, static_cast<uint16_t>(other.size()));
        append_bytes(data, other);
        return data;
    }

    struct tsig_record {
        string key_name;
        string algorithm_name;
        uint64_t time_signed{0};
        uint16_t fudge{0};
        byte_vector mac;
        uint16_t original_id{0};
        uint16_t error{0};
        byte_vector other;
        size_t offset{0}; ///< Offset of the TSIG RR inside the message
    };

    void append_tsig_record(byte_vector& message, const string_view key_name, const string_view algorithm_name,
                            const uint64_t time_signed, const uint16_t fudge, const byte_vector& mac,
                            const uint16_t original_id, const uint16_t error, const byte_vector& other) {
        append_bytes(message, encode_name(key_name));
        append_u16(message, tsig_record_type);
        append_u16(message, tsig_class_any);
        append_u32(message, 0); // TTL must be zero

        const size_t rdlength_offset = message.size();
        append_u16(message, 0);
        const size_t rdata_begin = message.size();
        append_bytes(message, encode_name(algorithm_name));
        append_u48(message, time_signed);
        append_u16(message, fudge);
        append_u16(message, static_cast<uint16_t>(mac.size()));
        append_bytes(message, mac);
        append_u16(message, original_id);
        append_u16(message, error);
        append_u16(message, static_cast<uint16_t>(other.size()));
        append_bytes(message, other);
        endian::write_be16(message.data() + rdlength_offset, static_cast<uint16_t>(message.size() - rdata_begin));

        const uint16_t arcount = read_u16(message, 10);
        endian::write_be16(message.data() + 10, static_cast<uint16_t>(arcount + 1));
    }

    // Walks the message and parses the TSIG RR when it is the last additional record.
    // Returns false when no TSIG is present and throws when a TSIG is malformed or misplaced.
    bool parse_message_tsig(const byte_vector& message, tsig_record& record) {
        if (message.size() < sizeof(dns_header)) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Response is shorter than a DNS header"));
        }
        const uint16_t qdcount = read_u16(message, 4);
        const uint16_t ancount = read_u16(message, 6);
        const uint16_t nscount = read_u16(message, 8);
        const uint16_t arcount = read_u16(message, 10);
        size_t offset = sizeof(dns_header);

        for (uint16_t index = 0; index < qdcount; ++index) {
            decode_name(message, offset);
            offset += 4;
            if (offset > message.size()) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Question section exceeds the buffer"));
            }
        }

        const auto skip_records = [&message, &offset](const uint16_t count) {
            for (uint16_t index = 0; index < count; ++index) {
                decode_name(message, offset);
                if (offset + 10 > message.size()) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Resource record exceeds the buffer"));
                }
                offset += 10 + read_u16(message, offset + 8);
                if (offset > message.size()) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Resource record data exceeds the buffer"));
                }
            }
        };
        skip_records(ancount);
        skip_records(nscount);

        for (uint16_t index = 0; index < arcount; ++index) {
            const size_t start = offset;
            const string owner = decode_name(message, offset);
            if (offset + 10 > message.size()) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Additional record exceeds the buffer"));
            }
            const uint16_t type = read_u16(message, offset);
            const uint16_t class_type = read_u16(message, offset + 2);
            const uint16_t rdlength = read_u16(message, offset + 8);
            offset += 10;
            if (offset + rdlength > message.size()) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Additional record data exceeds the buffer"));
            }
            if (type != tsig_record_type) {
                offset += rdlength;
                continue;
            }
            if (class_type != tsig_class_any) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("TSIG class must be ANY"));
            }
            if (index + 1 != arcount) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("TSIG must be the last additional record"));
            }

            const size_t rdata_end = offset + rdlength;
            record.key_name = owner;
            record.algorithm_name = decode_uncompressed_name(message, offset, rdata_end);
            if (offset + 10 > rdata_end) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("TSIG RDATA is truncated"));
            }
            const uint16_t time_high = read_u16(message, offset);
            const uint32_t time_low = endian::read_be32(message.data() + offset + 2);
            record.time_signed = (static_cast<uint64_t>(time_high) << 32) | time_low;
            record.fudge = read_u16(message, offset + 6);
            const uint16_t mac_size = read_u16(message, offset + 8);
            offset += 10;
            if (offset + mac_size + 6 > rdata_end) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("TSIG MAC exceeds the RDATA"));
            }
            record.mac.assign(message.begin() + static_cast<ptrdiff_t>(offset),
                              message.begin() + static_cast<ptrdiff_t>(offset + mac_size));
            offset += mac_size;
            record.original_id = read_u16(message, offset);
            record.error = read_u16(message, offset + 2);
            const uint16_t other_length = read_u16(message, offset + 4);
            offset += 6;
            if (offset + other_length != rdata_end) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("TSIG other data length mismatch"));
            }
            record.other.assign(message.begin() + static_cast<ptrdiff_t>(offset),
                                message.begin() + static_cast<ptrdiff_t>(offset + other_length));
            record.offset = start;
            return true;
        }
        return false;
    }

    // The digest covers the message without the TSIG RR, with ARCOUNT decremented and
    // the header ID replaced by the TSIG original ID (RFC 8945 §4.3.2).
    byte_vector tsig_message_payload(const byte_vector& message, const tsig_record& record) {
        if (record.offset > message.size() || record.offset < sizeof(dns_header)) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid TSIG record offset"));
        }
        const uint16_t arcount = read_u16(message, 10);
        if (arcount == 0) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("TSIG present but ARCOUNT is zero"));
        }
        byte_vector payload(message.begin(), message.begin() + static_cast<ptrdiff_t>(record.offset));
        endian::write_be16(payload.data() + 10, static_cast<uint16_t>(arcount - 1));
        endian::write_be16(payload.data(), record.original_id);
        return payload;
    }

    string tsig_error_text(const uint16_t error, const string& fallback) {
        switch (error) {
            case tsig_error_badsig:
                return "TSIG BADSIG: the response MAC is invalid";
            case tsig_error_badkey:
                return "TSIG BADKEY: the server does not know the key or algorithm";
            case tsig_error_badtime:
                return "TSIG BADTIME: the server rejected the signature time";
            case tsig_error_badtrunc:
                return "TSIG BADTRUNC: the truncated MAC is not acceptable";
            default:
                break;
        }
        if (error != 0) {
            return fallback + " (TSIG error " + to_string(error) + ")";
        }
        return fallback;
    }

    // Signs the outgoing request and verifies every response message against it.
    class tsig_session {
    public:
        explicit tsig_session(tsig_config tsig) :
        tsig_(move(tsig)) {}

        NEFORCE_NODISCARD bool enabled() const noexcept { return tsig_.enabled; }

        void sign_request(byte_vector& message) {
            if (!tsig_.enabled) {
                return;
            }
            request_id_ = read_u16(message, 0);
            const uint64_t now = tsig_time_now();
            byte_vector data = message;
            append_bytes(data,
                         tsig_variables(tsig_.key_name.view(), tsig_.algorithm_name.view(), now, tsig_.fudge, 0, {}));
            request_mac_ = hmac_compute(tsig_.digest, tsig_.secret, data);
            append_tsig_record(message, tsig_.key_name.view(), tsig_.algorithm_name.view(), now, tsig_.fudge,
                               request_mac_, request_id_, 0, {});
        }

        // Verifies one response message and produces the TSIG-free payload for parsing.
        void verify_response(const byte_vector& message, byte_vector& payload) {
            tsig_record record;
            if (!parse_message_tsig(message, record)) {
                if (first_message_) {
                    NEFORCE_THROW_EXCEPTION(dns_exception("TSIG is required but the response is unsigned"));
                }
                if (++unsigned_since_ > max_unsigned_tsig_messages) {
                    NEFORCE_THROW_EXCEPTION(dns_exception("Too many consecutive response messages without a TSIG"));
                }
                pending_.insert(pending_.end(), message.begin(), message.end());
                last_signed_ = false;
                payload.assign(message.begin(), message.end());
                first_message_ = false;
                return;
            }

            if (!name_equal(record.key_name.view(), tsig_.key_name.view())) {
                NEFORCE_THROW_EXCEPTION(dns_exception("TSIG key name does not match the configured key"));
            }
            if (!name_equal(record.algorithm_name.view(), tsig_.algorithm_name.view())) {
                NEFORCE_THROW_EXCEPTION(dns_exception("TSIG algorithm does not match the configured algorithm"));
            }
            if (record.original_id != request_id_) {
                NEFORCE_THROW_EXCEPTION(dns_exception("TSIG original ID does not match the request ID"));
            }
            if (record.mac.size() > tsig_.mac_length) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("TSIG MAC is longer than the digest output"));
            }
            if (record.mac.empty()) {
                // RFC 8945 §5.3.2: unsigned error responses only carry a TSIG error code.
                NEFORCE_THROW_EXCEPTION(dns_exception(tsig_error_text(record.error, "TSIG response is unsigned")));
            }
            const size_t minimum_mac = tsig_.mac_length / 2 > 10 ? tsig_.mac_length / 2 : 10;
            if (record.error == 0 && record.mac.size() < minimum_mac) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("TSIG MAC is truncated below the RFC 8945 minimum"));
            }

            const uint64_t now = tsig_time_now();
            const uint64_t skew = now > record.time_signed ? now - record.time_signed : record.time_signed - now;
            if (skew > record.fudge) {
                NEFORCE_THROW_EXCEPTION(dns_exception("TSIG signature time is outside the allowed window"));
            }

            byte_vector stripped = tsig_message_payload(message, record);
            byte_vector data;
            const byte_vector& previous = first_message_ ? request_mac_ : prior_mac_;
            append_u16(data, static_cast<uint16_t>(previous.size()));
            append_bytes(data, previous);
            if (!first_message_) {
                append_bytes(data, pending_);
            }
            append_bytes(data, stripped);
            if (first_message_) {
                append_bytes(data, tsig_variables(record.key_name.view(), record.algorithm_name.view(),
                                                  record.time_signed, record.fudge, record.error, record.other));
            } else {
                // RFC 8945 §5.3.1: later messages digest only the TSIG timers.
                append_u48(data, record.time_signed);
                append_u16(data, record.fudge);
            }

            const auto expected = hmac_compute(tsig_.digest, tsig_.secret, data);
            if (!mac_equal(expected, record.mac)) {
                NEFORCE_THROW_EXCEPTION(dns_exception("TSIG MAC verification failed"));
            }
            if (record.error != 0) {
                NEFORCE_THROW_EXCEPTION(dns_exception(tsig_error_text(record.error, "TSIG error response")));
            }

            prior_mac_ = record.mac;
            pending_.clear();
            unsigned_since_ = 0;
            last_signed_ = true;
            first_message_ = false;
            payload = move(stripped);
        }

        void ensure_complete() const {
            if (tsig_.enabled && !last_signed_) {
                NEFORCE_THROW_EXCEPTION(dns_exception("TSIG is missing on the final zone transfer message"));
            }
        }

    private:
        tsig_config tsig_;
        byte_vector request_mac_;
        byte_vector prior_mac_;
        byte_vector pending_;
        uint16_t request_id_{0};
        size_t unsigned_since_{0};
        bool first_message_{true};
        bool last_signed_{false};
    };

    // Single TCP/DoT connection carrying one zone transfer, framed by 2-byte lengths.
    class transfer_connection {
    public:
        transfer_connection(const dns_zone_transfer::config& cfg, const ip_address& endpoint,
                            const transfer_deadline& deadline);
        ~transfer_connection();

        transfer_connection(const transfer_connection&) = delete;
        transfer_connection& operator=(const transfer_connection&) = delete;
        transfer_connection(transfer_connection&&) = delete;
        transfer_connection& operator=(transfer_connection&&) = delete;

        void send_query(const byte_vector& query);

        // Reads one length-prefixed DNS message.
        // Returns false when the peer closed the connection cleanly at a message boundary.
        bool read_message(byte_vector& body);

    private:
        milliseconds io_timeout_;
        const transfer_deadline* deadline_;
        unique_ptr<tcp_socket> socket_;
    };

    transfer_connection::transfer_connection(const dns_zone_transfer::config& cfg, const ip_address& endpoint,
                                             const transfer_deadline& deadline) :
    io_timeout_(cfg.timeout),
    deadline_(&deadline) {
        const auto family = endpoint.is_ipv6() ? ip_family::inet6 : ip_family::inet4;
        try {
            if (cfg.use_tls) {
                auto secure = make_unique<ssl_socket>();
                secure->open(family);
                const auto connect_timeout = deadline.budget(cfg.timeout);
                if (!secure->connect(endpoint, connect_timeout)) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::network_error("DoT connection timed out"));
                }
                secure->set_receive_timeout(deadline.budget(cfg.timeout));
                secure->set_send_timeout(deadline.budget(cfg.timeout));
                try {
                    ssl_context context(ssl_method::tls_client);
                    context.set_verify_mode(cfg.verify_tls ? ssl_verify::peer : ssl_verify::none);
                    const string& server_name = cfg.tls_server_name.empty() ? cfg.server : cfg.tls_server_name;
                    secure->init_client_ssl(context, server_name);
                } catch (const exception& e) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::network_error(e.what()));
                }
                socket_ = move(secure);
                return;
            }

            auto plain = make_unique<tcp_socket>();
            plain->open(family);
            const auto connect_timeout = deadline.budget(cfg.timeout);
            if (!plain->connect(endpoint, connect_timeout)) {
                NEFORCE_THROW_EXCEPTION(dns_exception::network_error("Zone transfer connection timed out"));
            }
            plain->set_receive_timeout(deadline.budget(cfg.timeout));
            plain->set_send_timeout(deadline.budget(cfg.timeout));
            socket_ = move(plain);
        } catch (const dns_exception&) {
            throw;
        } catch (const exception& e) {
            deadline.check();
            NEFORCE_THROW_EXCEPTION(dns_exception::network_error(e.what()));
        }
    }

    transfer_connection::~transfer_connection() {
        if (socket_ && socket_->is_open()) {
            socket_->close();
        }
    }

    void transfer_connection::send_query(const byte_vector& query) {
        try {
            socket_->set_send_timeout(deadline_->budget(io_timeout_));
            byte_vector framed;
            framed.reserve(query.size() + 2);
            append_u16(framed, static_cast<uint16_t>(query.size()));
            framed.insert(framed.end(), query.begin(), query.end());
            socket_->send_all(memory_view<const char>(reinterpret_cast<const char*>(framed.data()), framed.size()));
        } catch (const dns_exception&) {
            throw;
        } catch (const exception& e) {
            deadline_->check();
            NEFORCE_THROW_EXCEPTION(dns_exception::network_error(e.what()));
        }
    }

    bool transfer_connection::read_message(byte_vector& body) {
        try {
            socket_->set_receive_timeout(deadline_->budget(io_timeout_));
            const auto prefix = socket_->receive_all(2);
            if (prefix.empty()) {
                return false;
            }
            if (prefix.size() != 2) {
                NEFORCE_THROW_EXCEPTION(
                        dns_exception::network_error("Zone transfer connection closed inside a length prefix"));
            }
            const size_t length =
                    (static_cast<size_t>(static_cast<byte_t>(prefix[0])) << 8) | static_cast<byte_t>(prefix[1]);
            if (length < sizeof(dns_header)) {
                NEFORCE_THROW_EXCEPTION(
                        dns_exception::parse_error("Zone transfer message is shorter than a DNS header"));
            }
            socket_->set_receive_timeout(deadline_->budget(io_timeout_));
            const auto raw = socket_->receive_all(length);
            if (raw.size() != length) {
                NEFORCE_THROW_EXCEPTION(
                        dns_exception::network_error("Zone transfer connection closed inside a DNS message"));
            }
            body.assign(raw.begin(), raw.end());
            return true;
        } catch (const dns_exception&) {
            throw;
        } catch (const exception& e) {
            deadline_->check();
            NEFORCE_THROW_EXCEPTION(dns_exception::network_error(e.what()));
        }
    }

    ip_address resolve_endpoint(const dns_zone_transfer::config& cfg) {
        const auto endpoint = ip_address::parse(cfg.server, cfg.use_tls ? cfg.dot_port : cfg.port);
        if (!endpoint) {
            NEFORCE_THROW_EXCEPTION(dns_exception("Invalid zone transfer server address"));
        }
        return *endpoint;
    }

    // The parser stores SOA RDATA canonically as "mname rname serial refresh retry expire minimum"
    // with both names uncompressed, so the serial is the 4 bytes that follow them.
    bool soa_serial_from_rdata(const dns_record& record, uint32_t& serial) noexcept {
        const auto& rdata = record.rdata;
        size_t offset = 0;
        for (int name_index = 0; name_index < 2; ++name_index) {
            bool terminated = false;
            while (offset < rdata.size()) {
                const byte_t length = rdata[offset++];
                if (length == 0) {
                    terminated = true;
                    break;
                }
                if ((length & 0xC0) != 0 || offset + length > rdata.size()) {
                    return false;
                }
                offset += length;
            }
            if (!terminated) {
                return false;
            }
        }
        if (rdata.size() - offset < 4) {
            return false;
        }
        serial = endian::read_be32(rdata.data() + offset);
        return true;
    }

    uint32_t soa_serial(const dns_record& record) {
        uint32_t serial = 0;
        if (soa_serial_from_rdata(record, serial)) {
            return serial;
        }
        // Fall back to the textual form ("mname rname serial refresh retry expire minimum").
        const auto tokens = record.data.split(" ");
        if (tokens.size() >= 3) {
            uint64_t value = 0;
            bool valid = !tokens[2].empty();
            for (const char chr: tokens[2]) {
                if (!is_digit(chr)) {
                    valid = false;
                    break;
                }
                value = value * 10 + static_cast<uint64_t>(chr - '0');
                if (value > 0xFFFFFFFFU) {
                    valid = false;
                    break;
                }
            }
            if (valid) {
                return static_cast<uint32_t>(value);
            }
        }
        NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("SOA record does not carry a serial number"));
    }

    // RFC 5936 §2.2: the response must echo the question of the request.
    void validate_question(const byte_vector& body, const string_view zone) {
        if (read_u16(body, 4) != 1) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Zone transfer response question count must be one"));
        }
        size_t offset = sizeof(dns_header);
        const string qname = decode_name(body, offset);
        if (offset + 4 > body.size()) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Zone transfer question exceeds the buffer"));
        }
        if (!name_equal(qname.view(), zone)) {
            NEFORCE_THROW_EXCEPTION(
                    dns_exception::parse_error("Zone transfer response QNAME does not match the requested zone"));
        }
    }

    struct collected_zone {
        vector<dns_record> answers; ///< Every answer read so far, including the closing SOA when present
        bool closing_soa{false};    ///< The answer list was terminated by the repeated SOA
        bool up_to_date{false};     ///< IXFR answered with the single "client is current" SOA
    };

    // Reads DNS messages until the transfer is complete.
    // RFC 5936 §2.2 closes an AXFR with a second copy of the initial SOA,
    // which is also how an IXFR delta stream ends.
    collected_zone collect_zone_answers(transfer_connection& connection, const uint16_t expected_id,
                                        const string_view zone, const bool allow_single_soa, tsig_session& tsig,
                                        const function<void(const dns_record&)>& on_record) {
        collected_zone collected;
        bool first_message = true;
        bool have_first_serial = false;
        uint32_t first_serial = 0;
        uint32_t last_soa_serial = 0;
        size_t soa_count = 0;
        byte_vector body;
        byte_vector unauthenticated;

        for (size_t message_count = 0;; ++message_count) {
            if (message_count >= max_zone_messages) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Zone transfer exceeds the maximum message count"));
            }
            if (!connection.read_message(body)) {
                if (message_count == 0) {
                    NEFORCE_THROW_EXCEPTION(
                            dns_exception::network_error("Zone transfer connection closed before any response"));
                }
                NEFORCE_THROW_EXCEPTION(
                        dns_exception::parse_error("Zone transfer ended before the closing SOA record"));
            }

            const byte_vector* message = &body;
            if (tsig.enabled()) {
                tsig.verify_response(body, unauthenticated);
                message = &unauthenticated;
            }
            if (read_u16(*message, 0) != expected_id) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Zone transfer response ID mismatch"));
            }
            if (first_message) {
                validate_question(*message, zone);
            }

            auto parsed = dns_resolver::parse_response(*message, 0, {});
            if (parsed.truncated) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Zone transfer response is truncated"));
            }
            if (parsed.full_rcode() != 0) {
                NEFORCE_THROW_EXCEPTION(
                        dns_exception("Zone transfer failed with RCODE " + to_string(parsed.full_rcode()),
                                      network_errc::server_failure));
            }
            if (parsed.answers.empty() && collected.answers.empty()) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Zone transfer response contains no records"));
            }

            for (auto& record: parsed.answers) {
                if (collected.answers.size() >= max_zone_records) {
                    NEFORCE_THROW_EXCEPTION(
                            dns_exception::parse_error("Zone transfer exceeds the maximum record count"));
                }
                if (record.type == dns_record::SOA) {
                    ++soa_count;
                    last_soa_serial = soa_serial(record);
                }
                if (on_record) {
                    on_record(record);
                }
                collected.answers.push_back(move(record));
            }
            first_message = false;

            if (collected.answers.empty()) {
                continue;
            }
            if (collected.answers.front().type != dns_record::SOA) {
                NEFORCE_THROW_EXCEPTION(
                        dns_exception::parse_error("Zone transfer response does not start with an SOA record"));
            }
            if (!have_first_serial) {
                first_serial = soa_serial(collected.answers.front());
                have_first_serial = true;
            }
            // RFC 1995 §2: a single SOA means the client's version is already current.
            if (allow_single_soa && soa_count == 1 && collected.answers.size() == 1) {
                tsig.ensure_complete();
                collected.up_to_date = true;
                return collected;
            }
            if (soa_count >= 2 && collected.answers.back().type == dns_record::SOA && last_soa_serial == first_serial) {
                tsig.ensure_complete();
                collected.closing_soa = true;
                return collected;
            }
        }
    }

    byte_vector build_axfr_query(const string_view zone) {
        return dns_resolver::build_query(zone, static_cast<dns_record::raw>(axfr_query_type), dns_class::internet,
                                         false, false);
    }

    // RFC 1995 §3: the IXFR question is followed by the client's own SOA in the authority section.
    byte_vector build_ixfr_query(const string_view zone, const uint32_t serial) {
        byte_vector query = dns_resolver::build_query(zone, static_cast<dns_record::raw>(ixfr_query_type),
                                                      dns_class::internet, false, false);
        if (query.size() < sizeof(dns_header)) {
            NEFORCE_THROW_EXCEPTION(dns_exception("Failed to build the IXFR query"));
        }
        endian::write_be16(query.data() + 8, 1);

        const auto encoded = encode_name(zone);
        append_bytes(query, encoded);
        append_u16(query, static_cast<uint16_t>(dns_record::SOA));
        append_u16(query, static_cast<uint16_t>(dns_class::internet));
        append_u32(query, 0); // ttl

        const size_t rdlength_offset = query.size();
        append_u16(query, 0); // rdlength placeholder
        const size_t rdata_begin = query.size();
        append_bytes(query, encoded); // mname
        append_bytes(query, encoded); // rname
        append_u32(query, serial);
        append_u32(query, 0); // refresh
        append_u32(query, 0); // retry
        append_u32(query, 0); // expire
        append_u32(query, 0); // minimum

        endian::write_be16(query.data() + rdlength_offset, static_cast<uint16_t>(query.size() - rdata_begin));
        return query;
    }

    dns_zone_transfer::result interpret_ixfr_response(vector<dns_record> answers, const bool up_to_date,
                                                      const uint32_t client_serial) {
        if (answers.empty()) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("IXFR response contains no records"));
        }
        if (answers.front().type != dns_record::SOA) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("IXFR response does not start with an SOA record"));
        }

        dns_zone_transfer::result outcome;
        outcome.current_serial = soa_serial(answers.front());
        if (up_to_date) {
            // Nothing to apply: the served version equals the client's version.
            outcome.incremental = true;
            outcome.previous_serial = outcome.current_serial;
            return outcome;
        }
        if (answers.size() < 2) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("IXFR response is too short"));
        }

        // RFC 1995 §4: a full transfer starts with the SOA and continues with zone data,
        // while an incremental one starts with two different SOA serials.
        if (answers[1].type != dns_record::SOA || soa_serial(answers[1]) == outcome.current_serial) {
            answers.pop_back(); // drop the closing SOA
            outcome.incremental = false;
            outcome.records = move(answers);
            return outcome;
        }

        if (answers.back().type != dns_record::SOA || soa_serial(answers.back()) != outcome.current_serial) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("IXFR response does not end with the current SOA"));
        }

        outcome.incremental = true;
        outcome.previous_serial = soa_serial(answers[1]);

        const size_t total = answers.size();
        uint32_t expected_base = client_serial;
        size_t index = 1;
        size_t delta_count = 0;
        while (index < total - 1) {
            if (++delta_count > max_ixfr_deltas) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("IXFR response exceeds the maximum delta count"));
            }
            // Each difference sequence is SOA(old), deletions, SOA(new), additions.
            if (answers[index].type != dns_record::SOA) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("IXFR delta does not start with an SOA record"));
            }
            const uint32_t old_serial = soa_serial(answers[index]);
            if (old_serial != expected_base) {
                NEFORCE_THROW_EXCEPTION(
                        dns_exception::parse_error("IXFR delta base serial does not match the previous delta"));
            }
            ++index;
            while (index < total - 1 && answers[index].type != dns_record::SOA) {
                outcome.deleted.push_back(answers[index++]);
            }
            if (index >= total - 1) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("IXFR delta is missing its new SOA record"));
            }
            const uint32_t new_serial = soa_serial(answers[index]);
            if (!serial_is_greater(new_serial, old_serial)) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("IXFR delta serial does not advance (RFC 1982)"));
            }
            ++index;
            while (index < total - 1 && answers[index].type != dns_record::SOA) {
                outcome.added.push_back(answers[index++]);
            }
            expected_base = new_serial;
        }
        if (index != total - 1) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("IXFR delta stream is malformed"));
        }
        if (expected_base != outcome.current_serial) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("IXFR final delta does not reach the current serial"));
        }
        return outcome;
    }

    dns_zone_transfer::result run_axfr(const dns_zone_transfer::config& cfg, const transfer_deadline& deadline,
                                       const string_view zone, const function<void(const dns_record&)>& on_record) {
        const auto endpoint = resolve_endpoint(cfg);
        tsig_session tsig(make_tsig_config(cfg));
        byte_vector query = build_axfr_query(zone);
        tsig.sign_request(query);
        const uint16_t query_id = read_u16(query, 0);

        transfer_connection connection(cfg, endpoint, deadline);
        connection.send_query(query);
        collected_zone collected = collect_zone_answers(connection, query_id, zone, false, tsig, on_record);
        if (!collected.closing_soa) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("AXFR response is incomplete"));
        }

        dns_zone_transfer::result outcome;
        outcome.incremental = false;
        if (!collected.answers.empty()) {
            outcome.current_serial = soa_serial(collected.answers.front());
        }
        outcome.records = move(collected.answers);
        outcome.records.pop_back(); // the closing SOA duplicates the first record
        return outcome;
    }

    dns_zone_transfer::result run_ixfr(const dns_zone_transfer::config& cfg, const transfer_deadline& deadline,
                                       const string_view zone, const uint32_t serial,
                                       const function<void(const dns_record&)>& on_record) {
        const auto endpoint = resolve_endpoint(cfg);
        tsig_session tsig(make_tsig_config(cfg));
        byte_vector query = build_ixfr_query(zone, serial);
        tsig.sign_request(query);
        const uint16_t query_id = read_u16(query, 0);

        transfer_connection connection(cfg, endpoint, deadline);
        connection.send_query(query);
        collected_zone collected = collect_zone_answers(connection, query_id, zone, true, tsig, on_record);
        return interpret_ixfr_response(move(collected.answers), collected.up_to_date, serial);
    }

    bool is_ixfr_retryable(const dns_exception& error) noexcept {
        const error_code& code = error.code();
        if (&code.category() != &network_category()) {
            return false;
        }
        const int value = code.value();
        return value == static_cast<int>(network_errc::server_failure) ||
               value == static_cast<int>(network_errc::parse_error);
    }
} // namespace


dns_zone_transfer::dns_zone_transfer(config cfg) :
config_(move(cfg)) {
    if (config_.server.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Zone transfer server address cannot be empty"));
    }
    if (config_.timeout <= milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Zone transfer timeout must be positive"));
    }
    if (config_.total_timeout < milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Zone transfer total timeout must not be negative"));
    }
    static_cast<void>(make_tsig_config(config_));
}

dns_zone_transfer::result dns_zone_transfer::axfr(const string_view zone, function<void(const dns_record&)> on_record) {
    if (zone.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Zone name cannot be empty"));
    }
    const transfer_deadline deadline(config_.total_timeout);
    return run_axfr(config_, deadline, zone, on_record);
}

dns_zone_transfer::result dns_zone_transfer::ixfr(const string_view zone, const uint32_t serial,
                                                  function<void(const dns_record&)> on_record) {
    if (zone.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Zone name cannot be empty"));
    }
    const transfer_deadline deadline(config_.total_timeout);
    try {
        return run_ixfr(config_, deadline, zone, serial, on_record);
    } catch (const dns_exception& error) {
        // Keep the original failure unless the server refused IXFR or its answer was unusable.
        if (!config_.ixfr_fallback_to_axfr || !is_ixfr_retryable(error)) {
            throw;
        }
    }
    return run_axfr(config_, deadline, zone, on_record);
}

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
