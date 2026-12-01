#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <NeForce/network/dns/dns_zone_transfer.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

namespace {
    // Hard limits so a misbehaving server cannot keep the client reading forever.
    constexpr size_t max_zone_messages = 65536;
    constexpr size_t max_zone_records = 10000000;
    constexpr size_t max_ixfr_deltas = 1u << 20;

    constexpr uint16_t axfr_query_type = 252;
    constexpr uint16_t ixfr_query_type = 251;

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

    char lowercase(const char chr) noexcept {
        return (chr >= 'A' && chr <= 'Z') ? static_cast<char>(chr - 'A' + 'a') : chr;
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
            if (lowercase(left[index]) != lowercase(right[index])) {
                return false;
            }
        }
        return true;
    }

    // RFC 1982 serial number arithmetic: is lhs strictly newer than rhs?
    bool serial_is_greater(const uint32_t lhs, const uint32_t rhs) noexcept {
        return lhs != rhs && (lhs - rhs) < 0x80000000U;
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
                if (chr < '0' || chr > '9') {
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

    // Single TCP/DoT connection carrying one zone transfer, framed by 2-byte lengths.
    class transfer_connection {
    public:
        transfer_connection(const dns_zone_transfer::config& cfg, const ip_address& endpoint);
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
        unique_ptr<tcp_socket> socket_;
    };

    transfer_connection::transfer_connection(const dns_zone_transfer::config& cfg, const ip_address& endpoint) {
        const auto family = endpoint.is_ipv6() ? ip_family::inet6 : ip_family::inet4;
        try {
            if (cfg.use_tls) {
                auto secure = make_unique<ssl_socket>();
                secure->open(family);
                if (!secure->connect(endpoint, cfg.timeout)) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::network_error("DoT connection timed out"));
                }
                secure->set_receive_timeout(cfg.timeout);
                secure->set_send_timeout(cfg.timeout);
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
            if (!plain->connect(endpoint, cfg.timeout)) {
                NEFORCE_THROW_EXCEPTION(dns_exception::network_error("Zone transfer connection timed out"));
            }
            plain->set_receive_timeout(cfg.timeout);
            plain->set_send_timeout(cfg.timeout);
            socket_ = move(plain);
        } catch (const dns_exception&) {
            throw;
        } catch (const exception& e) {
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
            byte_vector framed;
            framed.reserve(query.size() + 2);
            append_u16(framed, static_cast<uint16_t>(query.size()));
            framed.insert(framed.end(), query.begin(), query.end());
            socket_->send_all(memory_view<const char>(reinterpret_cast<const char*>(framed.data()), framed.size()));
        } catch (const dns_exception&) {
            throw;
        } catch (const exception& e) {
            NEFORCE_THROW_EXCEPTION(dns_exception::network_error(e.what()));
        }
    }

    bool transfer_connection::read_message(byte_vector& body) {
        try {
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
                                        const string_view zone, const bool allow_single_soa) {
        collected_zone collected;
        bool first_message = true;
        bool have_first_serial = false;
        uint32_t first_serial = 0;
        uint32_t last_soa_serial = 0;
        size_t soa_count = 0;
        byte_vector body;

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
            if (read_u16(body, 0) != expected_id) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Zone transfer response ID mismatch"));
            }
            if (first_message) {
                validate_question(body, zone);
            }

            auto parsed = dns_resolver::parse_response(body, 0, {});
            if (parsed.truncated) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Zone transfer response is truncated"));
            }
            if (parsed.full_rcode() != 0) {
                NEFORCE_THROW_EXCEPTION(
                        dns_exception("Zone transfer failed with RCODE " + to_string(parsed.full_rcode())));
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
                collected.up_to_date = true;
                return collected;
            }
            if (soa_count >= 2 && collected.answers.back().type == dns_record::SOA && last_soa_serial == first_serial) {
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
        query.insert(query.end(), encoded.begin(), encoded.end());
        append_u16(query, static_cast<uint16_t>(dns_record::SOA));
        append_u16(query, static_cast<uint16_t>(dns_class::internet));
        append_u32(query, 0); // ttl

        const size_t rdlength_offset = query.size();
        append_u16(query, 0); // rdlength placeholder
        const size_t rdata_begin = query.size();
        query.insert(query.end(), encoded.begin(), encoded.end()); // mname
        query.insert(query.end(), encoded.begin(), encoded.end()); // rname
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
} // namespace


dns_zone_transfer::dns_zone_transfer(config cfg) :
config_(move(cfg)) {
    if (config_.server.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Zone transfer server address cannot be empty"));
    }
    if (config_.timeout <= milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Zone transfer timeout must be positive"));
    }
}

dns_zone_transfer::result dns_zone_transfer::axfr(const string_view zone) {
    if (zone.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Zone name cannot be empty"));
    }

    const auto endpoint = resolve_endpoint(config_);
    const byte_vector query = build_axfr_query(zone);
    const uint16_t query_id = read_u16(query, 0);

    transfer_connection connection(config_, endpoint);
    connection.send_query(query);
    collected_zone collected = collect_zone_answers(connection, query_id, zone, false);
    if (!collected.closing_soa) {
        NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("AXFR response is incomplete"));
    }

    result outcome;
    outcome.incremental = false;
    if (!collected.answers.empty()) {
        outcome.current_serial = soa_serial(collected.answers.front());
    }
    outcome.records = move(collected.answers);
    outcome.records.pop_back(); // the closing SOA duplicates the first record
    return outcome;
}

dns_zone_transfer::result dns_zone_transfer::ixfr(const string_view zone, const uint32_t serial) {
    if (zone.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Zone name cannot be empty"));
    }

    const auto endpoint = resolve_endpoint(config_);
    const byte_vector query = build_ixfr_query(zone, serial);
    const uint16_t query_id = read_u16(query, 0);

    transfer_connection connection(config_, endpoint);
    connection.send_query(query);
    collected_zone collected = collect_zone_answers(connection, query_id, zone, true);
    return interpret_ixfr_response(move(collected.answers), collected.up_to_date, serial);
}

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
