#include <NeForce/network/http/http3/http3_protocol.hpp>
#include <NeForce/network/http/http_constants.hpp>
#include "http3_peer_control.hpp"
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
        return http_is_token(name);
    }

    bool is_valid_field_value(const string_view value) noexcept {
        if (http_trim_ows(value).size() != value.size()) {
            return false;
        }
        for (const unsigned char c: value) {
            if ((c < 0x20 && c != '\t') || c == 0x7f) {
                return false;
            }
        }
        return true;
    }

    bool parse_content_length(string_view value, optional<uint64_t>& length) noexcept {
        for (;;) {
            const auto comma = value.find(',');
            const auto item = http_trim_ows(value.substr(0, comma));
            uint64_t parsed = 0;
            if (item.empty()) {
                return false;
            }
            for (const char c: item) {
                if (c < '0' || c > '9' || parsed > (uint64_t(-1) - static_cast<unsigned>(c - '0')) / 10) {
                    return false;
                }
                parsed = parsed * 10 + static_cast<unsigned>(c - '0');
            }
            if (length && *length != parsed) {
                return false;
            }
            length = parsed;
            if (comma == string_view::npos) {
                return true;
            }
            value = value.substr(comma + 1);
        }
    }

    string_view frame_payload(const http3_frame& frame) noexcept {
        return frame.payload.empty()
                       ? string_view{}
                       : string_view(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size());
    }

    bool is_reserved_frame(const uint64_t type) noexcept {
        return type == 0x02 || type == 0x06 || type == 0x08 || type == 0x09;
    }

    bool fail(http3_error& error, const http3_error code) noexcept {
        error = code;
        return false;
    }

    http3_error qpack_to_http3_error(const qpack_error error) noexcept {
        switch (error) {
            case qpack_error::none:
                return http3_error::no_error;
            case qpack_error::invalid_encoder_instruction:
            case qpack_error::invalid_insert_count_increment:
            case qpack_error::encoder_stream_overflow:
                return http3_error::qpack_encoder_stream_error;
            case qpack_error::invalid_decoder_instruction:
                return http3_error::qpack_decoder_stream_error;
            case qpack_error::field_list_too_large:
                return http3_error::excessive_load;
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

bool http3_frame_codec::decode(byte_reader& cursor, http3_frame& frame, http3_error& error) {
    error = http3_error::no_error;
    const auto type = quic_varint_decode(cursor);
    if (!type) {
        return false;
    }
    const auto length = quic_varint_decode(cursor);
    if (!length) {
        return false;
    }
    if (is_reserved_frame(*type)) {
        return fail(error, http3_error::frame_unexpected);
    }
    if (*length > cursor.remaining()) {
        return false;
    }
    if (*length > 0xFFFFFFFFU) {
        error = http3_error::frame_error;
        return false;
    }
    const uint64_t raw_type = *type;
    frame.type = static_cast<http3_frame_type>(raw_type);
    frame.payload.assign(cursor.data() + cursor.position(),
                         cursor.data() + cursor.position() + static_cast<size_t>(*length));
    cursor.skip(static_cast<size_t>(*length));
    return true;
}

byte_vector http3_frame_codec::encode_settings(const http3_settings& settings) {
    byte_vector payload;
    const auto append = [&payload](const uint64_t id, const uint64_t value) {
        quic_varint_encode(payload, id);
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
    byte_reader cursor(reinterpret_cast<const byte_t*>(payload.data()), payload.size());
    flat_unordered_map<uint64_t, bool> seen;
    while (!cursor.exhausted()) {
        const auto id = quic_varint_decode(cursor);
        if (!id) {
            error = http3_error::frame_error;
            return false;
        }
        const auto value = quic_varint_decode(cursor);
        if (!value) {
            error = http3_error::frame_error;
            return false;
        }
        if (*id == 0 || (*id >= 0x02 && *id <= 0x05) || seen.contains(*id)) {
            error = http3_error::settings_error;
            return false;
        }
        seen[*id] = true;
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
decoder_(0_B, 0, 256_KB, 64_KB) {}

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
    return decode_head(stream_id, field_section, true, head, error);
}

bool http3_message_codec::decode_request_head(const uint64_t stream_id, const string_view field_section,
                                              http3_request_head& head, http3_error& error) {
    return decode_head(stream_id, field_section, false, head, error);
}

bool http3_message_codec::decode_head(const uint64_t stream_id, const string_view field_section, const bool response,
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
        if (field.name.empty() || !is_valid_field_value(field.value.view())) {
            error = http3_error::message_error;
            return false;
        }
        if (field.name.starts_with(":")) {
            if (regular_seen || (response != (field.name == ":status"))) {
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
                if (head.status != 0 || field.value.size() != 3) {
                    return fail(error, http3_error::message_error);
                }
                uint32_t status = 0;
                for (const char c: field.value) {
                    if (c < '0' || c > '9') {
                        error = http3_error::message_error;
                        return false;
                    }
                    status = status * 10 + static_cast<uint32_t>(c - '0');
                }
                if (status < 100 || status > 599 || status == 101) {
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
        if ((field.name == "te" &&
             (response || !http_header_list_contains(field.value.view(), "trailers") || field.value.size() != 8)) ||
            (field.name == "content-length" && !parse_content_length(field.value.view(), head.content_length))) {
            return fail(error, http3_error::message_error);
        }
        head.fields.push_back(field);
    }

    if (response) {
        if (head.status == 0 || (head.content_length && (head.status < 200 || head.status == 204))) {
            return fail(error, http3_error::message_error);
        }
    } else if (!method_seen || !http_is_token(head.method.view()) ||
               (head.method == "CONNECT" ? (!authority_seen || head.authority.empty() || scheme_seen || path_seen)
                                         : (!authority_seen || head.authority.empty() || !scheme_seen ||
                                            head.scheme.empty() || !path_seen || head.path.empty()))) {
        return fail(error, http3_error::message_error);
    }
    error = http3_error::no_error;
    return true;
}

bool http3_message_codec::decode_trailers(const uint64_t stream_id, const string_view field_section,
                                          vector<qpack_field>& trailers, http3_error& error) {
    vector<qpack_field> fields;
    auto decode_error = qpack_error::none;
    if (!decoder_.decode_field_section(stream_id, reinterpret_cast<const byte_t*>(field_section.data()),
                                       field_section.size(), fields, decode_error)) {
        return fail(error, qpack_to_http3_error(decode_error));
    }
    for (const auto& field: fields) {
        const auto name = field.name.view();
        if (!is_lowercase_name(name) || !is_valid_field_value(field.value.view()) ||
            is_forbidden_connection_header(name) || name == "content-length" || name == "host" || name == "te") {
            return fail(error, http3_error::message_error);
        }
    }
    trailers = move(fields);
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
    byte_reader cursor(buffer_.data(), buffer_.size());
    if (!http3_frame_codec::decode(cursor, frame, error)) {
        return false;
    }
    buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<ptrdiff_t>(cursor.position()));
    return true;
}

size_t http3_stream_assembler::buffered_bytes() const noexcept { return buffer_.size(); }

optional<uint64_t> http3_stream_assembler::pending_frame_length() const noexcept {
    if (buffer_.empty()) {
        return none;
    }
    byte_reader cursor(buffer_.data(), buffer_.size());
    const auto type = quic_varint_decode(cursor);
    if (!type) {
        return none;
    }
    auto length = quic_varint_decode(cursor);
    if (!length) {
        return none;
    }
    return length;
}

void http3_stream_assembler::clear() noexcept { buffer_.clear(); }


NEFORCE_BEGIN_INNER__

http3_peer_control::http3_peer_control(const bool local_is_server) :
local_is_server_(local_is_server) {}

bool http3_peer_control::parse_control_frame(const http3_frame& frame, http3_error& error) {
    if (frame.type == http3_frame_type::settings) {
        if (settings_received_) {
            return fail(error, http3_error::frame_unexpected);
        }
        if (!http3_frame_codec::decode_settings(frame_payload(frame), peer_settings_, error)) {
            return false;
        }
        settings_received_ = true;
        return true;
    }
    if (!settings_received_) {
        return fail(error, http3_error::missing_settings);
    }
    switch (frame.type) {
        case http3_frame_type::data:
        case http3_frame_type::headers:
        case http3_frame_type::push_promise:
            return fail(error, http3_error::frame_unexpected);
        case http3_frame_type::goaway:
        case http3_frame_type::cancel_push:
        case http3_frame_type::max_push_id:
            break;
        default:
            return true;
    }
    if (!local_is_server_ && frame.type == http3_frame_type::max_push_id) {
        return fail(error, http3_error::frame_unexpected);
    }
    byte_reader cursor(frame.payload.data(), frame.payload.size());
    const auto id = quic_varint_decode(cursor);
    if (!id || !cursor.exhausted()) {
        return fail(error, http3_error::frame_error);
    }
    if (frame.type == http3_frame_type::goaway) {
        if ((!local_is_server_ && (*id & 3U) != 0) || (goaway_id_ && *id > *goaway_id_)) {
            return fail(error, http3_error::id_error);
        }
        goaway_id_ = *id;
    } else if (frame.type == http3_frame_type::max_push_id) {
        if (max_push_id_ && *id < *max_push_id_) {
            return fail(error, http3_error::id_error);
        }
        max_push_id_ = *id;
    } else if (!local_is_server_ || !max_push_id_ || *id > *max_push_id_) {
        return fail(error, http3_error::id_error);
    }
    return true;
}

bool http3_peer_control::feed(const uint64_t stream_id, const byte_t* data, size_t len, const bool fin,
                              http3_error& error, const http3_session::control_handler* on_control) {
    error = http3_error::no_error;
    if (ignored_.contains(stream_id)) {
        if (fin) {
            ignored_.erase(stream_id);
        }
        return true;
    }
    if ((!control_id_ || *control_id_ != stream_id) && (!encoder_id_ || *encoder_id_ != stream_id) &&
        (!decoder_id_ || *decoder_id_ != stream_id)) {
        if (len == 0) {
            if (fin) {
                prefixes_.erase(stream_id);
            }
            return true;
        }
        constexpr size_t max_pending_uni = 1024;
        if (!prefixes_.contains(stream_id) && prefixes_.size() + ignored_.size() >= max_pending_uni) {
            return fail(error, http3_error::excessive_load);
        }
        auto& prefix = prefixes_[stream_id];
        if (prefix.size_ == 0) {
            prefix.bytes_[prefix.size_++] = *data++;
            --len;
        }
        const size_t width = size_t{1} << (prefix.bytes_[0] >> 6);
        while (prefix.size_ < width && len > 0) {
            prefix.bytes_[prefix.size_++] = *data++;
            --len;
        }
        if (prefix.size_ != width) {
            if (fin) {
                prefixes_.erase(stream_id);
            }
            return true;
        }
        byte_reader cursor(prefix.bytes_, prefix.size_);
        const auto type = static_cast<http3_stream_type>(*quic_varint_decode(cursor));
        prefixes_.erase(stream_id);
        optional<uint64_t>* id = nullptr;
        switch (type) {
            case http3_stream_type::control:
                id = &control_id_;
                break;
            case http3_stream_type::qpack_encoder:
                id = &encoder_id_;
                break;
            case http3_stream_type::qpack_decoder:
                id = &decoder_id_;
                break;
            case http3_stream_type::push:
                return fail(error, local_is_server_ ? http3_error::stream_creation_error : http3_error::id_error);
            default:
                if (!fin) {
                    ignored_[stream_id] = true;
                }
                return true;
        }
        if (*id) {
            return fail(error, http3_error::stream_creation_error);
        }
        *id = stream_id;
    }
    if (control_id_ && *control_id_ == stream_id) {
        constexpr auto max_control_buffer = 64_KB;
        if (len > max_control_buffer - control_.buffered_bytes()) {
            return fail(error, http3_error::excessive_load);
        }
        control_.feed(data, len);
        const auto pending = control_.pending_frame_length();
        if (pending && *pending > max_control_buffer) {
            return fail(error, http3_error::excessive_load);
        }
        http3_frame frame;
        while (control_.next(frame, error)) {
            if (!parse_control_frame(frame, error)) {
                return false;
            }
            if (on_control != nullptr && *on_control) {
                (*on_control)(frame.type, frame_payload(frame));
            }
        }
        if (error != http3_error::no_error) {
            return false;
        }
    } else if (encoder_id_ && *encoder_id_ == stream_id) {
        // With advertised capacity zero only Set Dynamic Table Capacity(0) is valid.
        constexpr size_t max_encoder_instruction = 16;
        if (len > max_encoder_instruction - encoder_pending_.size()) {
            return fail(error, http3_error::qpack_encoder_stream_error);
        }
        encoder_pending_.insert(encoder_pending_.end(), data, data + len);
        while (!encoder_pending_.empty()) {
            const auto first = encoder_pending_.front();
            if (first == 0x20) {
                encoder_pending_.erase(encoder_pending_.begin());
                continue;
            }
            if (first < 0x21 || first > 0x3f) {
                return fail(error, http3_error::qpack_encoder_stream_error);
            }
            auto value = static_cast<size_t>(first & 0x1fU);
            size_t consumed = 1;
            bool complete = value < 0x1fU;
            while (!complete) {
                if (consumed >= encoder_pending_.size()) {
                    break;
                }
                const auto byte = static_cast<uint8_t>(encoder_pending_[consumed++]);
                value += static_cast<size_t>(byte & 0x7fU) << (7 * (consumed - 2));
                if ((byte & 0x80U) == 0) {
                    complete = true;
                }
            }
            if (!complete) {
                if (fin) {
                    return fail(error, http3_error::closed_critical_stream);
                }
                break;
            }
            if (value != 0) {
                return fail(error, http3_error::qpack_encoder_stream_error);
            }
            encoder_pending_.erase(encoder_pending_.begin(),
                                   encoder_pending_.begin() + static_cast<ptrdiff_t>(consumed));
        }
    } else {
        auto instruction_error = qpack_error::none;
        for (size_t i = 0; i < len; ++i) {
            if (!static_encoder_.feed_decoder_stream(data + i, 1, instruction_error)) {
                return fail(error, http3_error::qpack_decoder_stream_error);
            }
        }
    }
    return !fin || fail(error, http3_error::closed_critical_stream);
}

bool http3_peer_control::reset_stream(const uint64_t stream_id, http3_error& error) {
    error = http3_error::no_error;
    if ((control_id_ && *control_id_ == stream_id) || (encoder_id_ && *encoder_id_ == stream_id) ||
        (decoder_id_ && *decoder_id_ == stream_id)) {
        return fail(error, http3_error::closed_critical_stream);
    }
    prefixes_.erase(stream_id);
    ignored_.erase(stream_id);
    return true;
}

NEFORCE_END_INNER__


http3_session::http3_session(http3_settings settings) :
settings_(settings),
peer_control_(make_unique<inner::http3_peer_control>(true)) {
    settings_.qpack_max_table_capacity = 0;
    settings_.qpack_blocked_streams = 0;
}

http3_session::~http3_session() = default;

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
    if (unidirectional && find(local_critical_streams_.begin(), local_critical_streams_.end(), stream_id) !=
                                  local_critical_streams_.end()) {
        error = http3_error::closed_critical_stream;
        return false;
    }
    if (unidirectional) {
        return peer_control_->feed(stream_id, data, len, fin, error, &on_control);
    }

    constexpr auto max_request_body = 10_MB;
    constexpr auto max_field_section = 64_KB;
    constexpr auto max_request_wire = max_request_body + 3 * max_field_section;
    constexpr auto max_pending_requests = 16_MB;

    auto& request = requests_[stream_id];
    const auto reject = [&](const http3_error code) {
        error = code;
        request_bytes_ -= request.wire_bytes_;
        if (fin) {
            requests_.erase(stream_id);
        } else {
            request = pending_request{};
            request.rejected_ = true;
        }
        return false;
    };
    if (request.rejected_) {
        if (fin) {
            requests_.erase(stream_id);
        }
        return true;
    }
    if (len > max_request_wire.bytes() - request.wire_bytes_ || len > max_pending_requests.bytes() - request_bytes_) {
        return reject(http3_error::excessive_load);
    }
    request.wire_bytes_ += len;
    request_bytes_ += len;
    request.assembler_.feed(data, len);
    http3_frame frame;
    while (request.assembler_.next(frame, error)) {
        if (frame.type == http3_frame_type::headers) {
            if (frame.payload.size() > max_field_section.bytes()) {
                return reject(http3_error::excessive_load);
            }
            if (request.has_trailers_) {
                return reject(http3_error::frame_unexpected);
            }
            if (!request.has_headers_) {
                if (!message_codec_.decode_request_head(
                            stream_id,
                            string_view(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size()),
                            request.head_, error)) {
                    return reject(error);
                }
                request.has_headers_ = true;
            } else {
                if (!message_codec_.decode_trailers(stream_id, frame_payload(frame), request.head_.trailers, error)) {
                    return reject(error);
                }
                request.has_trailers_ = true;
            }
        } else if (frame.type == http3_frame_type::data) {
            if (!request.has_headers_ || request.has_trailers_) {
                return reject(http3_error::frame_unexpected);
            }
            if (frame.payload.size() > max_request_body.bytes() - request.body_.size()) {
                return reject(http3_error::excessive_load);
            }
            if (request.head_.content_length &&
                request.body_.size() + frame.payload.size() > *request.head_.content_length) {
                return reject(http3_error::message_error);
            }
            if (!frame.payload.empty()) {
                request.body_.append(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size());
            }
        } else if (frame.type == http3_frame_type::settings || frame.type == http3_frame_type::goaway ||
                   frame.type == http3_frame_type::max_push_id || frame.type == http3_frame_type::cancel_push ||
                   frame.type == http3_frame_type::push_promise) {
            return reject(http3_error::frame_unexpected);
        }
    }
    if (error != http3_error::no_error) {
        return reject(error);
    }
    if (fin) {
        if (!request.has_headers_ || request.assembler_.buffered_bytes() != 0) {
            return reject(http3_error::request_incomplete);
        }
        if (request.head_.content_length && request.body_.size() != *request.head_.content_length) {
            return reject(http3_error::message_error);
        }
        request_bytes_ -= request.wire_bytes_;
        auto complete = move(request);
        requests_.erase(stream_id);
        if (on_request) {
            on_request(stream_id, complete.head_, complete.body_.view());
        }
    }
    return true;
}

void http3_session::register_local_critical_stream(const uint64_t stream_id) {
    local_critical_streams_.push_back(stream_id);
}

bool http3_session::reset_peer_stream(const uint64_t stream_id, http3_error& error) {
    if (find(local_critical_streams_.begin(), local_critical_streams_.end(), stream_id) !=
        local_critical_streams_.end()) {
        error = http3_error::closed_critical_stream;
        return false;
    }
    if ((stream_id & 2U) != 0) {
        return peer_control_->reset_stream(stream_id, error);
    }
    const auto iter = requests_.find(stream_id);
    if (iter != requests_.end()) {
        request_bytes_ -= iter->second.wire_bytes_;
        requests_.erase(stream_id);
    }
    error = http3_error::no_error;
    return true;
}

bool http3_session::settings_received() const noexcept { return peer_control_->settings_received(); }

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
