#include <NeForce/network/http/http3/http3_protocol.hpp>
#include <NeForce/core/string/to_string.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    bool is_forbidden_connection_header(const string_view name) noexcept {
        return name == "connection" || name == "keep-alive" || name == "proxy-connection" ||
               name == "transfer-encoding" || name == "upgrade";
    }

    bool is_lowercase_name(const string_view name) noexcept {
        for (const char c: name) {
            if (c >= 'A' && c <= 'Z') {
                return false;
            }
        }
        return !name.empty();
    }

    http3_error qpack_to_http3_error(const qpack_error error) noexcept {
        switch (error) {
            case qpack_error::none:
                return http3_error::no_error;
            case qpack_error::invalid_encoder_instruction:
            case qpack_error::invalid_insert_count_increment:
                return http3_error::qpack_encoder_stream_error;
            case qpack_error::invalid_decoder_instruction:
                return http3_error::qpack_decoder_stream_error;
            default:
                return http3_error::qpack_decompression_failed;
        }
    }
} // namespace

byte_vector http3_frame_codec::encode(const http3_frame_type type, const string_view payload) {
    byte_vector output;
    quic_varint_encode(output, static_cast<uint64_t>(type));
    quic_varint_encode(output, payload.size());
    output.insert(output.end(), payload.begin(), payload.end());
    return output;
}

bool http3_frame_codec::decode(byte_cursor& cursor, http3_frame& frame, http3_error& error) {
    error = http3_error::no_error;
    const auto type = quic_varint_decode(cursor);
    if (!type) {
        return false;
    }
    const auto length = quic_varint_decode(cursor);
    if (!length) {
        error = http3_error::frame_error;
        return false;
    }
    if (*length > cursor.remaining()) {
        return false;
    }
    if (*length > 0xFFFFFFFFU) {
        error = http3_error::frame_error;
        return false;
    }
    const uint64_t raw_type = *type;
    if (raw_type == 0x02 || raw_type == 0x06 || raw_type == 0x08 || raw_type == 0x09) {
        // RFC 9114 §7.2.8: reserved frame types are a connection error.
        error = http3_error::frame_unexpected;
        return false;
    }
    frame.type = static_cast<http3_frame_type>(raw_type);
    frame.payload.assign(cursor.data() + cursor.consumed_bytes(),
                         cursor.data() + cursor.consumed_bytes() + static_cast<size_t>(*length));
    for (size_t i = 0; i < static_cast<size_t>(*length); ++i) {
        static_cast<void>(cursor.try_read_byte());
    }
    return true;
}

byte_vector http3_frame_codec::encode_settings(const http3_settings& settings) {
    byte_vector payload;
    const auto append = [&payload](const uint64_t id, const uint64_t value) {
        quic_varint_encode(payload, id);
        quic_varint_encode(payload, quic_varint_encoded_size(value));
        quic_varint_encode(payload, value);
    };
    append(http3_settings_qpack_max_table_capacity, settings.qpack_max_table_capacity);
    append(http3_settings_max_field_section_size, settings.max_field_section_size);
    append(http3_settings_qpack_blocked_streams, settings.qpack_blocked_streams);
    if (settings.enable_connect_protocol) {
        append(http3_settings_enable_connect_protocol, 1);
    }
    if (settings.h3_datagram) {
        append(http3_settings_h3_datagram, 1);
    }
    return encode(http3_frame_type::settings,
                  string_view(reinterpret_cast<const char*>(payload.data()), payload.size()));
}

bool http3_frame_codec::decode_settings(const string_view payload, http3_settings& settings, http3_error& error) {
    error = http3_error::no_error;
    settings = http3_settings{};
    byte_cursor cursor(reinterpret_cast<const byte_t*>(payload.data()), payload.size());
    flat_unordered_map<uint64_t, bool> seen;
    while (!cursor.exhausted()) {
        const auto id = quic_varint_decode(cursor);
        const auto length = quic_varint_decode(cursor);
        if (!id || !length || *length > cursor.remaining()) {
            error = http3_error::settings_error;
            return false;
        }
        if (seen.contains(*id)) {
            error = http3_error::settings_error;
            return false;
        }
        seen[*id] = true;
        const auto value = quic_varint_decode(cursor);
        if (!value || (*length != quic_varint_encoded_size(*value))) {
            error = http3_error::settings_error;
            return false;
        }
        switch (*id) {
            case http3_settings_qpack_max_table_capacity:
                settings.qpack_max_table_capacity = *value;
                break;
            case http3_settings_max_field_section_size:
                settings.max_field_section_size = *value;
                break;
            case http3_settings_qpack_blocked_streams:
                settings.qpack_blocked_streams = *value;
                break;
            case http3_settings_enable_connect_protocol:
                if (*value > 1) {
                    error = http3_error::settings_error;
                    return false;
                }
                settings.enable_connect_protocol = *value != 0;
                break;
            case http3_settings_h3_datagram:
                if (*value > 1) {
                    error = http3_error::settings_error;
                    return false;
                }
                settings.h3_datagram = *value != 0;
                break;
            default:
                break;
        }
    }
    return true;
}

byte_vector http3_frame_codec::encode_data(const string_view data) { return encode(http3_frame_type::data, data); }

byte_vector http3_frame_codec::encode_goaway(const uint64_t stream_id) {
    byte_vector payload;
    quic_varint_encode(payload, stream_id);
    return encode(http3_frame_type::goaway, string_view(reinterpret_cast<const char*>(payload.data()), payload.size()));
}

byte_vector http3_frame_codec::encode_max_push_id(const uint64_t push_id) {
    byte_vector payload;
    quic_varint_encode(payload, push_id);
    return encode(http3_frame_type::max_push_id,
                  string_view(reinterpret_cast<const char*>(payload.data()), payload.size()));
}

http3_message_codec::http3_message_codec() :
encoder_(0_B, 0),
decoder_(0_B, 0) {}

http3_encoded_request http3_message_codec::encode_request(const uint64_t stream_id, const http3_request_head& head,
                                                          const string_view body, const bool last) {
    vector<qpack_field> fields;
    fields.push_back({":method", head.method});
    if (!head.scheme.empty()) {
        fields.push_back({":scheme", head.scheme});
    }
    if (!head.path.empty()) {
        fields.push_back({":path", head.path});
    }
    if (!head.authority.empty()) {
        fields.push_back({":authority", head.authority});
    }
    for (const auto& field: head.fields) {
        if (!field.name.starts_with(":")) {
            fields.push_back(field);
        }
    }

    const qpack_encoded_section encoded = encoder_.encode(fields, stream_id);
    http3_encoded_request result;
    result.encoder_stream = encoded.encoder_stream;
    result.stream_data = http3_frame_codec::encode(
            http3_frame_type::headers,
            string_view(reinterpret_cast<const char*>(encoded.field_section.data()), encoded.field_section.size()));
    if (!body.empty() || (!last && !result.stream_data.empty())) {
        const byte_vector data_frame = http3_frame_codec::encode_data(body);
        result.stream_data.insert(result.stream_data.end(), data_frame.begin(), data_frame.end());
    }
    return result;
}

http3_encoded_request http3_message_codec::encode_response(const uint64_t stream_id, const uint16_t status,
                                                           const vector<qpack_field>& fields, const string_view body,
                                                           const bool last) {
    vector<qpack_field> qpack_fields;
    const char status_text[4] = {static_cast<char>('0' + status / 100), static_cast<char>('0' + (status / 10) % 10),
                                 static_cast<char>('0' + status % 10), '\0'};
    qpack_fields.push_back({":status", string(status_text, 3)});
    for (const auto& field: fields) {
        if (!field.name.starts_with(":")) {
            qpack_fields.push_back(field);
        }
    }
    const qpack_encoded_section encoded = encoder_.encode(qpack_fields, stream_id);
    http3_encoded_request result;
    result.encoder_stream = encoded.encoder_stream;
    result.stream_data = http3_frame_codec::encode(
            http3_frame_type::headers,
            string_view(reinterpret_cast<const char*>(encoded.field_section.data()), encoded.field_section.size()));
    if (!body.empty() || !last) {
        const byte_vector data = http3_frame_codec::encode_data(body);
        result.stream_data.insert(result.stream_data.end(), data.begin(), data.end());
    }
    return result;
}

bool http3_message_codec::decode_response_head(const uint64_t stream_id, const string_view field_section,
                                               http3_request_head& head, http3_error& error) {
    if (!decode_request_head(stream_id, field_section, head, error)) {
        return false;
    }
    if (head.status == 0) {
        error = http3_error::message_error;
        return false;
    }
    return true;
}

bool http3_message_codec::decode_request_head(const uint64_t stream_id, const string_view field_section,
                                              http3_request_head& head, http3_error& error) {
    vector<qpack_field> fields;
    auto decode_error = qpack_error::none;
    if (!decoder_.decode_field_section(stream_id, reinterpret_cast<const byte_t*>(field_section.data()),
                                       field_section.size(), fields, decode_error)) {
        error = qpack_to_http3_error(decode_error);
        return false;
    }

    head = http3_request_head{};
    bool regular_seen = false;
    bool method_seen = false;
    bool scheme_seen = false;
    bool path_seen = false;
    bool authority_seen = false;

    for (const auto& field: fields) {
        if (field.name.empty()) {
            error = http3_error::message_error;
            return false;
        }
        if (field.name.starts_with(":")) {
            if (regular_seen) {
                error = http3_error::message_error;
                return false;
            }
            if (field.name == ":method") {
                if (method_seen) {
                    error = http3_error::message_error;
                    return false;
                }
                method_seen = true;
                head.method = field.value;
            } else if (field.name == ":scheme") {
                if (scheme_seen) {
                    error = http3_error::message_error;
                    return false;
                }
                scheme_seen = true;
                head.scheme = field.value;
            } else if (field.name == ":path") {
                if (path_seen) {
                    error = http3_error::message_error;
                    return false;
                }
                path_seen = true;
                head.path = field.value;
            } else if (field.name == ":authority") {
                if (authority_seen) {
                    error = http3_error::message_error;
                    return false;
                }
                authority_seen = true;
                head.authority = field.value;
            } else if (field.name == ":status") {
                uint32_t status = 0;
                for (const char c: field.value) {
                    if (c < '0' || c > '9' || status > 999) {
                        error = http3_error::message_error;
                        return false;
                    }
                    status = status * 10 + static_cast<uint32_t>(c - '0');
                }
                if (status < 100 || status > 599) {
                    error = http3_error::message_error;
                    return false;
                }
                head.status = static_cast<uint16_t>(status);
            } else {
                error = http3_error::message_error;
                return false;
            }
            continue;
        }
        regular_seen = true;
        if (!is_lowercase_name(field.name.view()) || is_forbidden_connection_header(field.name.view())) {
            error = http3_error::message_error;
            return false;
        }
        head.fields.push_back(field);
    }

    if (head.status != 0) {
        error = http3_error::no_error;
        return true;
    }
    if (!method_seen) {
        error = http3_error::message_error;
        return false;
    }
    if (head.method != "CONNECT" && (!scheme_seen || !path_seen)) {
        error = http3_error::message_error;
        return false;
    }
    if (head.method == "CONNECT" && !authority_seen) {
        error = http3_error::message_error;
        return false;
    }
    error = http3_error::no_error;
    return true;
}

bool http3_message_codec::feed_encoder_stream(const byte_t* data, const size_t len, http3_error& error) {
    auto qpack_error_value = qpack_error::none;
    if (!decoder_.feed_encoder_stream(data, len, qpack_error_value)) {
        error = qpack_to_http3_error(qpack_error_value);
        return false;
    }
    error = http3_error::no_error;
    return true;
}

byte_vector http3_message_codec::take_decoder_stream() { return decoder_.take_decoder_output(); }

qpack_encoder& http3_message_codec::encoder() noexcept { return encoder_; }

qpack_decoder& http3_message_codec::decoder() noexcept { return decoder_; }

void http3_stream_assembler::feed(const byte_t* data, const size_t len) {
    if (data != nullptr && len > 0) {
        buffer_.insert(buffer_.end(), data, data + len);
    }
}

bool http3_stream_assembler::next(http3_frame& frame, http3_error& error) {
    error = http3_error::no_error;
    byte_cursor cursor(buffer_.data(), buffer_.size());
    if (!http3_frame_codec::decode(cursor, frame, error)) {
        return false;
    }
    buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<ptrdiff_t>(cursor.consumed_bytes()));
    return true;
}

size_t http3_stream_assembler::buffered_bytes() const noexcept { return buffer_.size(); }

void http3_stream_assembler::clear() noexcept { buffer_.clear(); }

http3_session::http3_session(http3_settings settings) :
settings_(settings) {}

const http3_settings& http3_session::settings() const noexcept { return settings_; }

byte_vector http3_session::make_control_stream() const {
    byte_vector output;
    quic_varint_encode(output, static_cast<uint64_t>(http3_stream_type::control));
    const byte_vector settings = http3_frame_codec::encode_settings(settings_);
    output.insert(output.end(), settings.begin(), settings.end());
    return output;
}

http3_encoded_request http3_session::encode_request(const uint64_t stream_id, const http3_request_head& head,
                                                    const string_view body) {
    return message_codec_.encode_request(stream_id, head, body, true);
}

bool http3_session::feed_stream(const uint64_t stream_id, const byte_t* data, const size_t len, const bool fin,
                                const bool unidirectional, http3_error& error) {
    error = http3_error::no_error;
    if (unidirectional) {
        byte_cursor cursor(data, len);
        const auto type = quic_varint_decode(cursor);
        if (!type) {
            return true;
        }
        const auto stream_type = static_cast<http3_stream_type>(*type);
        const byte_t* payload = data + cursor.consumed_bytes();
        const size_t payload_len = len - cursor.consumed_bytes();
        if (stream_type == http3_stream_type::qpack_encoder) {
            return message_codec_.feed_encoder_stream(payload, payload_len, error);
        }
        if (stream_type == http3_stream_type::qpack_decoder) {
            return true;
        }
        if (stream_type == http3_stream_type::control) {
            http3_stream_assembler& assembler = streams_[stream_id];
            assembler.feed(payload, payload_len);
            http3_frame frame;
            while (assembler.next(frame, error)) {
                if (frame.type == http3_frame_type::settings) {
                    if (settings_received_) {
                        error = http3_error::settings_error;
                        return false;
                    }
                    http3_settings remote;
                    if (!http3_frame_codec::decode_settings(
                                string_view(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size()),
                                remote, error)) {
                        return false;
                    }
                    settings_received_ = true;
                } else {
                    if (!settings_received_) {
                        error = http3_error::missing_settings;
                        return false;
                    }
                    if (frame.type == http3_frame_type::data || frame.type == http3_frame_type::headers) {
                        error = http3_error::frame_unexpected;
                        return false;
                    }
                }
                if (on_control) {
                    on_control(frame.type,
                               string_view(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size()));
                }
            }
            if (fin && !settings_received_) {
                error = http3_error::missing_settings;
                return false;
            }
            return error == http3_error::no_error;
        }
        return true;
    }

    http3_stream_assembler& assembler = streams_[stream_id];
    assembler.feed(data, len);
    http3_frame frame;
    while (assembler.next(frame, error)) {
        if (frame.type == http3_frame_type::headers) {
            http3_request_head head;
            if (!message_codec_.decode_request_head(
                        stream_id,
                        string_view(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size()), head,
                        error)) {
                return false;
            }
            request_heads_[stream_id] = head;
        } else if (frame.type == http3_frame_type::data) {
            string& body = request_bodies_[stream_id];
            body.append(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size());
        } else {
            error = http3_error::frame_unexpected;
            return false;
        }
    }
    if (error != http3_error::no_error) {
        return false;
    }
    if (fin) {
        const auto head = request_heads_.find(stream_id);
        if (head != request_heads_.end() && on_request) {
            const auto body = request_bodies_.find(stream_id);
            on_request(stream_id, head->second,
                       body == request_bodies_.end() ? string_view{}
                                                     : string_view(body->second.data(), body->second.size()));
        }
        request_heads_.erase(stream_id);
        request_bodies_.erase(stream_id);
        streams_.erase(stream_id);
    }
    return true;
}

bool http3_session::settings_received() const noexcept { return settings_received_; }

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
