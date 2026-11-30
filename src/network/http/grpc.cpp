#include <NeForce/network/http/grpc.hpp>
#include <NeForce/network/http/http2_connection.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/memory/endian.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    int hex_value(const char c) {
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

    bool header_list_contains(string_view value, string_view token) {
        string lowered(value.data(), value.size());
        lowered.lowercase();

        size_t start = 0;
        while (start <= lowered.size()) {
            const size_t comma = lowered.find(',', start);
            const size_t end = (comma == string::npos) ? lowered.size() : comma;
            size_t begin = start;
            size_t last = end;
            while (begin < last && (lowered[begin] == ' ' || lowered[begin] == '\t')) {
                ++begin;
            }
            while (last > begin && (lowered[last - 1] == ' ' || lowered[last - 1] == '\t')) {
                --last;
            }
            if (last > begin && string_view(lowered.data() + begin, last - begin) == token) {
                return true;
            }
            if (comma == string::npos) {
                break;
            }
            start = comma + 1;
        }
        return false;
    }
} // namespace


byte_vector grpc_framer::encode(const grpc_message& msg) {
    byte_vector frame;
    frame.push_back(msg.compressed ? 1 : 0);

    const auto len = static_cast<uint32_t>(msg.payload.size());
    frame.push_back(static_cast<byte_t>((len >> 24) & 0xFF));
    frame.push_back(static_cast<byte_t>((len >> 16) & 0xFF));
    frame.push_back(static_cast<byte_t>((len >> 8) & 0xFF));
    frame.push_back(static_cast<byte_t>(len & 0xFF));

    frame.insert(frame.end(), msg.payload.begin(), msg.payload.end());
    return frame;
}

byte_vector grpc_framer::encode_messages(const vector<grpc_message>& messages) {
    byte_vector result;
    for (const auto& msg: messages) {
        auto frame = encode(msg);
        result.insert(result.end(), frame.begin(), frame.end());
    }
    return result;
}

int grpc_framer::decode(const byte_t* data, size_t len, vector<grpc_message>& out) {
    size_t offset = 0;
    int count = 0;

    while (offset < len) {
        if (len - offset < 5) {
            // A trailing partial prefix is a framing error, never silently dropped.
            return -1;
        }

        const byte_t compressed_flag = data[offset];
        if (compressed_flag > 1) {
            return -1;
        }
        offset++;

        const uint32_t msg_len = endian::read_be32(data + offset);
        offset += 4;

        if (msg_len > max_receive_size.bytes()) {
            return -1;
        }
        if (msg_len > len - offset) {
            // Truncated message payload.
            return -1;
        }

        grpc_message msg;
        msg.compressed = compressed_flag != 0;
        msg.payload.assign(data + offset, data + offset + msg_len);
        out.push_back(move(msg));

        offset += msg_len;
        count++;
    }

    return count;
}

grpc_status grpc_handler::validate_request(const http_request& request, bool require_te_trailers, bool& te_warning) {
    te_warning = false;

    const string_view content_type = request.content_type();
    if (!content_type.starts_with(grpc_content_type)) {
        return grpc_status::invalid_argument;
    }

    if (!header_list_contains(request.header("TE"), "trailers")) {
        te_warning = true;
        if (require_te_trailers) {
            return grpc_status::invalid_argument;
        }
    }

    return grpc_status::ok;
}

grpc_status grpc_handler::validate_message_encoding(const http_request& request, const grpc_message& message) {
    if (!message.compressed) {
        return grpc_status::ok;
    }

    const string_view encoding = request.header("grpc-encoding");
    if (encoding.empty() || encoding == "identity") {
        // A compressed flag without a negotiated encoding must never be treated as plaintext.
        return grpc_status::internal;
    }
    // Compression codecs are not implemented; negotiate-only requests are rejected explicitly.
    return grpc_status::unimplemented;
}

bool grpc_handler::parse_timeout(string_view value, uint64_t& timeout_milliseconds) {
    timeout_milliseconds = 0;
    // 1-8 digits followed by a single unit character.
    if (value.size() < 2 || value.size() > 9) {
        return false;
    }

    uint64_t digits = 0;
    const size_t digit_count = value.size() - 1;
    for (size_t i = 0; i < digit_count; ++i) {
        const char c = value[i];
        if (c < '0' || c > '9') {
            return false;
        }
        digits = digits * 10 + static_cast<uint64_t>(c - '0');
    }

    switch (value[value.size() - 1]) {
        case 'H':
            timeout_milliseconds = digits * 3600000ULL;
            break;
        case 'M':
            timeout_milliseconds = digits * 60000ULL;
            break;
        case 'S':
            timeout_milliseconds = digits * 1000ULL;
            break;
        case 'm':
            timeout_milliseconds = digits;
            break;
        case 'u':
            timeout_milliseconds = digits / 1000ULL;
            break;
        case 'n':
            timeout_milliseconds = digits / 1000000ULL;
            break;
        default:
            return false;
    }
    return true;
}

string grpc_handler::encode_message(const string& message) {
    static constexpr char hex[] = "0123456789ABCDEF";
    string result;
    result.reserve(message.size());

    for (const char raw: message) {
        const auto value = static_cast<unsigned char>(raw);
        if (value >= 0x20 && value <= 0x7E && value != '%') {
            result.push_back(raw);
        } else {
            result.push_back('%');
            result.push_back(hex[(value >> 4) & 0x0F]);
            result.push_back(hex[value & 0x0F]);
        }
    }
    return result;
}

string grpc_handler::decode_message(string_view value) {
    string result;
    result.reserve(value.size());

    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '%' && i + 2 < value.size()) {
            const int high = hex_value(value[i + 1]);
            const int low = hex_value(value[i + 2]);
            if (high >= 0 && low >= 0) {
                result.push_back(static_cast<char>((high << 4) | low));
                i += 2;
                continue;
            }
        }
        result.push_back(value[i]);
    }
    return result;
}

void grpc_handler::process_unary(http_request& request, http_response& response, unary_handler handler) {
    bool te_warning = false;
    const grpc_status request_status = validate_request(request, require_te_trailers, te_warning);
    static_cast<void>(te_warning);
    if (request_status != grpc_status::ok) {
        send_error(response, request_status, "invalid gRPC request");
        return;
    }

    vector<grpc_message> messages;
    const auto* data = reinterpret_cast<const byte_t*>(request.body.data());
    const int decoded = framer_.decode(data, request.body.size(), messages);

    if (decoded < 0) {
        send_error(response, grpc_status::invalid_argument, "malformed gRPC frame");
        return;
    }
    if (decoded != 1) {
        send_error(response, grpc_status::invalid_argument, "unary request must contain exactly one message");
        return;
    }

    const grpc_status encoding_status = validate_message_encoding(request, messages.front());
    if (encoding_status != grpc_status::ok) {
        send_error(response, encoding_status, "unsupported grpc-encoding");
        return;
    }

    try {
        const auto result = handler(messages.front());
        if (result.compressed) {
            send_error(response, grpc_status::internal, "response compression is not supported");
            return;
        }

        response.status = http_status::ok;
        response.status_message = "OK";
        response.set_content_type(grpc_content_type);

        const auto encoded = framer_.encode(result);
        response.body.assign(reinterpret_cast<const char*>(encoded.data()), encoded.size());
        response.trailers["grpc-status"] = "0";
        response.trailers["grpc-message"] = "";
    } catch (const exception& e) {
        send_error(response, grpc_status::internal, e.what());
    }
}

grpc_stream_writer::grpc_stream_writer(http2_connection& connection, uint32_t stream_id) :
connection_(connection),
stream_id_(stream_id) {}

void grpc_stream_writer::start() {
    if (started_ || finished_) {
        return;
    }
    vector<hpack_header_field> headers;
    headers.push_back({":status", "200"});
    headers.push_back({"content-type", grpc_content_type});
    connection_.send_headers(stream_id_, headers, false);
    started_ = true;
}

bool grpc_stream_writer::write(const grpc_message& message) {
    static constexpr size_t flush_threshold = static_cast<size_t>(16UL) * 1024UL; ///< DATA threshold

    if (finished_) {
        return false;
    }
    if (!started_) {
        start();
    }
    const auto frame = grpc_framer::encode(message);
    pending_.insert(pending_.end(), frame.begin(), frame.end());
    if (pending_.size() >= flush_threshold) {
        flush();
    }
    return true;
}

void grpc_stream_writer::flush() {
    if (pending_.empty()) {
        return;
    }
    connection_.send_data(stream_id_, string_view(reinterpret_cast<const char*>(pending_.data()), pending_.size()),
                          false);
    pending_.clear();
}

void grpc_stream_writer::finish(const grpc_status status, const string& message) {
    if (finished_) {
        return;
    }
    if (!started_) {
        start();
    }
    flush();

    vector<hpack_header_field> trailers;
    trailers.push_back({"grpc-status", to_string(static_cast<int>(status))});
    trailers.push_back({"grpc-message", grpc_handler::encode_message(message)});
    connection_.send_trailers(stream_id_, trailers);
    finished_ = true;
}

void grpc_handler::process_server_stream(http2_connection& connection, const uint32_t stream_id, const byte_t* data,
                                         const size_t len, const stream_handler& handler) {
    grpc_stream_writer writer(connection, stream_id);
    vector<grpc_message> messages;
    grpc_framer framer;
    const int decoded = framer.decode(data, len, messages);
    if (decoded <= 0 || messages.empty()) {
        writer.start();
        writer.finish(grpc_status::invalid_argument, "Empty gRPC request");
        return;
    }
    writer.start();
    try {
        handler(messages.front(),
                [&writer](const grpc_message& response) { static_cast<void>(writer.write(response)); });
        writer.finish(grpc_status::ok);
    } catch (const exception& e) {
        writer.finish(grpc_status::internal, e.what());
    }
}

void grpc_handler::send_error(http_response& response, grpc_status status, const string& message) {
    // gRPC over HTTP/2 uses HTTP 200 and carries the failure in grpc-status/grpc-message trailers.
    response.status = http_status::ok;
    response.status_message = "OK";
    response.set_content_type(grpc_content_type);
    response.body.clear();
    response.trailers["grpc-status"] = to_string(static_cast<int>(status));
    response.trailers["grpc-message"] = encode_message(message);
}

http_status grpc_handler::grpc_to_http_status(grpc_status status) noexcept {
    switch (status) {
        case grpc_status::ok:
            return http_status::ok;
        case grpc_status::invalid_argument:
            return http_status::bad_request;
        case grpc_status::not_found:
            return http_status::not_found;
        case grpc_status::permission_denied:
            return http_status::forbidden;
        case grpc_status::unauthenticated:
            return http_status::unauthorized;
        case grpc_status::unimplemented:
            return http_status::not_implemented;
        case grpc_status::unavailable:
            return http_status::service_unavailable;
        case grpc_status::deadline_exceeded:
            return http_status::request_timeout;
        case grpc_status::resource_exhausted:
            return http_status::too_many_requests;
        case grpc_status::aborted:
            return http_status::conflict;
        case grpc_status::out_of_range:
            return http_status::bad_request;
        case grpc_status::internal:
        default:
            return http_status::internal_server_error;
    }
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
