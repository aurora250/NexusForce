#include <NeForce/network/http/grpc.hpp>
#include <NeForce/network/http/http2_connection.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/time/clocks.hpp>
#ifdef NEFORCE_SUPPORT_ZLIB
#    include <NeForce/compress/zlib_compress.hpp>
#endif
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

    bool parse_compression_name(const string_view value, grpc_compression& compression) noexcept {
        const string_view trimmed = http_trim_ows(value);
        if (trimmed.empty() || http_iequals(trimmed, "identity")) {
            compression = grpc_compression::identity;
            return true;
        }
        if (http_iequals(trimmed, "gzip")) {
            compression = grpc_compression::gzip;
            return true;
        }
        return false;
    }

    bool gzip_supported() noexcept {
#ifdef NEFORCE_SUPPORT_ZLIB
        return true;
#else
        return false;
#endif
    }

    constexpr string_view grpc_content_type = "application/grpc";
} // namespace


void grpc_interceptor_chain::add(interceptor value) { interceptors_.push_back(move(value)); }

void grpc_interceptor_chain::add_stream(stream_interceptor value) { stream_interceptors_.push_back(move(value)); }

grpc_status grpc_interceptor_chain::run(const grpc_message& request, grpc_message& response,
                                        function<grpc_status(const grpc_message&, grpc_message&)> terminal,
                                        string* error_message) const {
    try {
        function<grpc_status(size_t, const grpc_message&, grpc_message&)> invoke;
        invoke = [this, &invoke, &terminal](const size_t index, const grpc_message& req, grpc_message& res) {
            if (index >= interceptors_.size()) {
                return terminal ? terminal(req, res) : grpc_status::internal;
            }
            const next continuation = [&invoke, index](const grpc_message& next_req, grpc_message& next_res) {
                return invoke(index + 1, next_req, next_res);
            };
            return interceptors_[index](req, res, continuation);
        };
        return invoke(0, request, response);
    } catch (const grpc_exception& e) {
        if (error_message != nullptr) {
            *error_message = e.what();
        }
        return e.status;
    } catch (const exception& e) {
        if (error_message != nullptr) {
            *error_message = e.what();
        }
        return grpc_status::internal;
    } catch (...) {
        if (error_message != nullptr) {
            *error_message = "unknown exception in gRPC interceptor chain";
        }
        return grpc_status::unknown;
    }
}

grpc_status grpc_interceptor_chain::run_stream(const grpc_message& request,
                                               function<grpc_status(const grpc_message&)> terminal,
                                               string* error_message) const {
    try {
        function<grpc_status(size_t, const grpc_message&)> invoke;
        invoke = [this, &invoke, &terminal](const size_t index, const grpc_message& req) {
            if (index >= stream_interceptors_.size()) {
                return terminal ? terminal(req) : grpc_status::internal;
            }
            const stream_next continuation = [&invoke, index](const grpc_message& next_req) {
                return invoke(index + 1, next_req);
            };
            return stream_interceptors_[index](req, continuation);
        };
        return invoke(0, request);
    } catch (const grpc_exception& e) {
        if (error_message != nullptr) {
            *error_message = e.what();
        }
        return e.status;
    } catch (const exception& e) {
        if (error_message != nullptr) {
            *error_message = e.what();
        }
        return grpc_status::internal;
    } catch (...) {
        if (error_message != nullptr) {
            *error_message = "unknown exception in gRPC stream interceptor chain";
        }
        return grpc_status::unknown;
    }
}

bool grpc_interceptor_chain::empty() const noexcept { return interceptors_.empty() && stream_interceptors_.empty(); }

size_t grpc_interceptor_chain::size() const noexcept { return interceptors_.size(); }

size_t grpc_interceptor_chain::stream_size() const noexcept { return stream_interceptors_.size(); }

grpc_logging_interceptor::grpc_logging_interceptor(log_sink sink, string prefix) :
sink_(move(sink)),
prefix_(move(prefix)) {}

grpc_status grpc_logging_interceptor::operator()(const grpc_message& request, grpc_message& response,
                                                 const grpc_interceptor_chain::next& continuation) const {
    if (sink_) {
        const string message = prefix_ + " unary begin bytes=" + to_string(static_cast<int>(request.payload.size()));
        sink_("debug", message.view());
    }
    const grpc_status status = continuation ? continuation(request, response) : grpc_status::internal;
    if (sink_) {
        const string message = prefix_ + " unary end status=" + to_string(static_cast<int>(status));
        sink_("debug", message.view());
    }
    return status;
}

grpc_status grpc_logging_interceptor::operator()(const grpc_message& request,
                                                 const grpc_interceptor_chain::stream_next& continuation) const {
    if (sink_) {
        const string message = prefix_ + " stream begin bytes=" + to_string(static_cast<int>(request.payload.size()));
        sink_("debug", message.view());
    }
    const grpc_status status = continuation ? continuation(request) : grpc_status::internal;
    if (sink_) {
        const string message = prefix_ + " stream end status=" + to_string(static_cast<int>(status));
        sink_("debug", message.view());
    }
    return status;
}

grpc_auth_interceptor::grpc_auth_interceptor(const http_request& request, token_validator validator, string scheme) :
request_(&request),
validator_(move(validator)),
scheme_(move(scheme)) {}

grpc_status grpc_auth_interceptor::authorize() const {
    if (request_ == nullptr || !validator_) {
        return grpc_status::unauthenticated;
    }

    const string_view authorization = http_trim_ows(request_->header("authorization"));
    if (authorization.size() <= scheme_.size() || !http_iequals(authorization.head(scheme_.size()), scheme_.view()) ||
        authorization[scheme_.size()] != ' ') {
        return grpc_status::unauthenticated;
    }

    const string_view token = http_trim_ows(authorization.view(scheme_.size() + 1));
    if (token.empty() || !validator_(token)) {
        return grpc_status::unauthenticated;
    }
    return grpc_status::ok;
}

grpc_status grpc_auth_interceptor::operator()(const grpc_message& request, grpc_message& response,
                                              const grpc_interceptor_chain::next& continuation) const {
    const grpc_status status = authorize();
    if (status != grpc_status::ok) {
        return status;
    }
    return continuation ? continuation(request, response) : grpc_status::internal;
}

grpc_status grpc_auth_interceptor::operator()(const grpc_message& request,
                                              const grpc_interceptor_chain::stream_next& continuation) const {
    const grpc_status status = authorize();
    if (status != grpc_status::ok) {
        return status;
    }
    return continuation ? continuation(request) : grpc_status::internal;
}

grpc_metrics_interceptor::grpc_metrics_interceptor() :
state_(make_shared<metrics_state>()) {}

grpc_status grpc_metrics_interceptor::operator()(const grpc_message& request, grpc_message& response,
                                                 const grpc_interceptor_chain::next& continuation) const {
    const auto start = steady_clock::now();
    auto status = grpc_status::internal;
    try {
        status = continuation ? continuation(request, response) : grpc_status::internal;
    } catch (...) {
        record(true, microseconds{0});
        throw;
    }
    const microseconds elapsed = time_cast<microseconds>(steady_clock::now() - start);
    record(status != grpc_status::ok, max(elapsed, microseconds{0}));
    return status;
}

grpc_status grpc_metrics_interceptor::operator()(const grpc_message& request,
                                                 const grpc_interceptor_chain::stream_next& continuation) const {
    const auto start = steady_clock::now();
    auto status = grpc_status::internal;
    try {
        status = continuation ? continuation(request) : grpc_status::internal;
    } catch (...) {
        record(true, microseconds{0});
        throw;
    }
    const auto elapsed = time_cast<microseconds>(steady_clock::now() - start);
    record(status != grpc_status::ok, max(elapsed, microseconds{0}));
    return status;
}

grpc_metrics_interceptor::metrics_snapshot grpc_metrics_interceptor::snapshot() const noexcept {
    lock<mutex> lk(state_->mutex_);
    metrics_snapshot result;
    result.calls = state_->calls;
    result.failures = state_->failures;
    result.total_microseconds = state_->total_microseconds;
    return result;
}

void grpc_metrics_interceptor::record(const bool failed, const microseconds ms) const noexcept {
    lock<mutex> lk(state_->mutex_);
    ++state_->calls;
    if (failed) {
        ++state_->failures;
    }
    state_->total_microseconds += ms;
}

bool grpc_handler::compression_supported(const string_view encoding) noexcept {
    auto compression = grpc_compression::identity;
    if (!parse_compression_name(encoding, compression)) {
        return false;
    }
    return compression == grpc_compression::identity || gzip_supported();
}

string_view grpc_handler::compression_name(const grpc_compression compression) noexcept {
    return compression == grpc_compression::gzip ? string_view("gzip") : string_view("identity");
}

bool grpc_handler::accepts_encoding(const string_view accept_encoding, const grpc_compression compression) {
    if (compression == grpc_compression::identity) {
        // gRPC implementations always support identity regardless of grpc-accept-encoding.
        return true;
    }
    if (compression != grpc_compression::gzip || !gzip_supported()) {
        return false;
    }
    return header_list_contains(accept_encoding, "gzip");
}

grpc_message grpc_handler::compress_message(const grpc_message& message, const grpc_compression compression) {
    if (message.compressed) {
        NEFORCE_THROW_EXCEPTION(http_exception("cannot compress an already compressed gRPC message"));
    }
    if (compression == grpc_compression::identity) {
        grpc_message result = message;
        result.compressed = false;
        return result;
    }
    if (compression != grpc_compression::gzip || !gzip_supported()) {
        NEFORCE_THROW_EXCEPTION(http_exception("unsupported grpc compression algorithm"));
    }
#ifdef NEFORCE_SUPPORT_ZLIB
    grpc_message result;
    result.compressed = true;
    const string_view plain =
            message.payload.empty()
                    ? string_view{}
                    : string_view(reinterpret_cast<const char*>(message.payload.data()), message.payload.size());
    result.payload = zlib_compressor::compress(plain, compress_level::default_level,
                                               compress_strategy::default_strategy, compress_format::gzip);
    return result;
#else
    NEFORCE_THROW_EXCEPTION(http_exception("gzip compression requires zlib support"));
#endif
}

grpc_message grpc_handler::decompress_message(const grpc_message& message, const string_view encoding) {
    if (!message.compressed) {
        grpc_message result = message;
        result.compressed = false;
        return result;
    }

    auto compression = grpc_compression::identity;
    if (!parse_compression_name(encoding, compression)) {
        NEFORCE_THROW_EXCEPTION(http_exception("unsupported grpc-encoding"));
    }
    if (compression == grpc_compression::identity) {
        // A compressed flag with an identity/absent encoding is a protocol violation.
        NEFORCE_THROW_EXCEPTION(http_exception("compressed gRPC message requires a negotiated encoding"));
    }
    if (compression != grpc_compression::gzip || !gzip_supported()) {
        NEFORCE_THROW_EXCEPTION(http_exception("unsupported grpc compression algorithm"));
    }
    if (message.payload.empty()) {
        NEFORCE_THROW_EXCEPTION(http_exception("empty compressed gRPC message"));
    }
#ifdef NEFORCE_SUPPORT_ZLIB
    grpc_message result;
    byte_vector compressed = message.payload;
    result.payload = zlib_compressor::decompress(compressed.begin(), compressed.end(), 0, compress_format::gzip);
    result.compressed = false;
    return result;
#else
    NEFORCE_THROW_EXCEPTION(http_exception("gzip compression requires zlib support"));
#endif
}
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

    const string_view encoding = http_trim_ows(request.header("grpc-encoding"));
    if (encoding.empty() || http_iequals(encoding, "identity")) {
        // A compressed flag without a negotiated encoding must never be treated as plaintext.
        return grpc_status::internal;
    }

    auto compression = grpc_compression::identity;
    if (!parse_compression_name(encoding, compression) || !compression_supported(encoding)) {
        return grpc_status::unimplemented;
    }
    return grpc_status::ok;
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

grpc_handler::grpc_handler() = default;

grpc_handler::~grpc_handler() = default;

grpc_interceptor_chain& grpc_handler::interceptors() noexcept { return interceptors_; }

const grpc_interceptor_chain& grpc_handler::interceptors() const noexcept { return interceptors_; }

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
        grpc_message request_message = messages.front();
        if (request_message.compressed) {
            request_message = decompress_message(request_message, request.header("grpc-encoding"));
        }

        grpc_message result;
        string chain_error;
        const grpc_status chain_status = interceptors_.run(
                request_message, result,
                [&handler](const grpc_message& incoming, grpc_message& outgoing) {
                    outgoing = handler(incoming);
                    return outgoing.compressed ? grpc_status::internal : grpc_status::ok;
                },
                &chain_error);
        if (chain_status != grpc_status::ok) {
            send_error(response, chain_status,
                       chain_error.empty() ? "gRPC interceptor rejected the request" : chain_error);
            return;
        }
        if (result.compressed) {
            send_error(response, grpc_status::internal, "handler must return an uncompressed response");
            return;
        }

        grpc_compression response_encoding = response_compression;
        if (response_encoding != grpc_compression::identity &&
            !accepts_encoding(request.header("grpc-accept-encoding"), response_encoding)) {
            response_encoding = grpc_compression::identity;
        }
        if (response_encoding != grpc_compression::identity) {
            result = compress_message(result, response_encoding);
        }

        response.status = http_status::ok;
        response.status_message = "OK";
        response.set_content_type(grpc_content_type);
        if (response_encoding != grpc_compression::identity) {
            response.set_header("grpc-encoding", "gzip");
        }

        const auto encoded = framer_.encode(result);
        response.body.assign(reinterpret_cast<const char*>(encoded.data()), encoded.size());
        response.trailers["grpc-status"] = "0";
        response.trailers["grpc-message"] = "";
    } catch (const exception& e) {
        send_error(response, grpc_status::internal, e.what());
    }
}

grpc_stream_writer::grpc_stream_writer(http2_connection& connection, uint32_t stream_id,
                                       const grpc_compression compression) :
connection_(connection),
stream_id_(stream_id),
compression_(compression) {}

void grpc_stream_writer::set_compression(const grpc_compression compression) noexcept {
    if (started_ || finished_) {
        return;
    }
    compression_ = compression;
}

grpc_compression grpc_stream_writer::compression() const noexcept { return compression_; }

void grpc_stream_writer::start() {
    if (started_ || finished_) {
        return;
    }
    vector<hpack_header_field> headers;
    headers.push_back({":status", "200"});
    headers.push_back({"content-type", grpc_content_type});
    if (compression_ != grpc_compression::identity) {
        headers.push_back({"grpc-encoding", grpc_compression::gzip == compression_ ? "gzip" : "identity"});
    }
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

    grpc_message outgoing;
    if (message.compressed) {
        // A pre-compressed message is only coherent when the response declares a non-identity encoding.
        if (compression_ == grpc_compression::identity) {
            return false;
        }
        outgoing = message;
    } else if (compression_ != grpc_compression::identity) {
        try {
            outgoing = grpc_handler::compress_message(message, compression_);
        } catch (const exception&) {
            return false;
        }
    } else {
        outgoing = message;
    }

    const auto frame = grpc_framer::encode(outgoing);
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

bool grpc_stream_writer::started() const noexcept { return started_; }

bool grpc_stream_writer::finished() const noexcept { return finished_; }

void grpc_handler::process_server_stream(http2_connection& connection, const uint32_t stream_id, const byte_t* data,
                                         const size_t len, const stream_handler& handler) {
    process_server_stream(connection, stream_id, data, len, handler, grpc_stream_settings{});
}

void grpc_handler::process_server_stream(http2_connection& connection, const uint32_t stream_id, const byte_t* data,
                                         const size_t len, const stream_handler& handler,
                                         const grpc_stream_settings& settings) {
    grpc_compression writer_compression = settings.response_encoding;
    if (writer_compression != grpc_compression::identity &&
        !accepts_encoding(settings.grpc_accept_encoding, writer_compression)) {
        writer_compression = grpc_compression::identity;
    }

    grpc_stream_writer writer(connection, stream_id, writer_compression);
    vector<grpc_message> messages;
    grpc_framer framer;
    const int decoded = framer.decode(data, len, messages);
    if (decoded <= 0 || messages.empty()) {
        writer.start();
        writer.finish(grpc_status::invalid_argument, "Empty gRPC request");
        return;
    }

    grpc_message request_message = messages.front();
    if (request_message.compressed) {
        if (!compression_supported(settings.grpc_encoding)) {
            writer.start();
            writer.finish(grpc_status::unimplemented, "unsupported grpc-encoding");
            return;
        }
        try {
            request_message = decompress_message(request_message, settings.grpc_encoding);
        } catch (const exception& e) {
            writer.start();
            writer.finish(grpc_status::internal, e.what());
            return;
        }
    }

    const grpc_interceptor_chain local_chain;
    const grpc_interceptor_chain& chain = settings.interceptors != nullptr ? *settings.interceptors : local_chain;

    string error_message;
    const grpc_status status = chain.run_stream(
            request_message,
            [&handler, &writer](const grpc_message& incoming) {
                handler(incoming,
                        [&writer](const grpc_message& response) { static_cast<void>(writer.write(response)); });
                return grpc_status::ok;
            },
            &error_message);
    writer.finish(status, status == grpc_status::ok ? string{} : error_message);
}

grpc_bidi_session::grpc_bidi_session(http2_connection& connection, const uint32_t stream_id, string request_encoding,
                                     const grpc_compression response_encoding) :
connection_(connection),
stream_id_(stream_id),
encoding_(move(request_encoding)),
writer_(connection, stream_id, response_encoding) {}

void grpc_bidi_session::start() { writer_.start(); }

void grpc_bidi_session::set_message_handler(message_handler handler) { handler_ = move(handler); }

bool grpc_bidi_session::send(const grpc_message& message) {
    if (finished()) {
        return false;
    }
    if (!writer_.started()) {
        writer_.start();
    }
    const bool ok = writer_.write(message);
    writer_.flush();
    return ok;
}

void grpc_bidi_session::finish(const grpc_status status, const string& message) { writer_.finish(status, message); }

bool grpc_bidi_session::process(const byte_t* data, const size_t len, const bool end_stream) {
    return process(data, len, end_stream, handler_);
}

bool grpc_bidi_session::process(const byte_t* data, const size_t len, const bool end_stream,
                                const message_handler& handler) {
    if (len > 0) {
        if (data == nullptr) {
            return false;
        }
        pending_.insert(pending_.end(), data, data + len);
    }
    size_t offset = 0;
    while (pending_.size() - offset >= 5) {
        const byte_t* prefix = pending_.data() + offset;
        const uint32_t message_len = static_cast<uint32_t>(prefix[1]) << 24 | static_cast<uint32_t>(prefix[2]) << 16 |
                                     static_cast<uint32_t>(prefix[3]) << 8 | static_cast<uint32_t>(prefix[4]);
        const size_t frame_len = 5 + static_cast<size_t>(message_len);
        if (pending_.size() - offset < frame_len) {
            break;
        }

        vector<grpc_message> messages;
        grpc_framer decoder;
        if (decoder.decode(prefix, frame_len, messages) != 1) {
            return false;
        }
        grpc_message message = move(messages.front());
        if (message.compressed) {
            if (!grpc_handler::compression_supported(encoding_.view())) {
                return false;
            }
            try {
                message = grpc_handler::decompress_message(message, encoding_.view());
            } catch (const exception&) {
                return false;
            }
        }
        if (message.compressed) {
            return false;
        }
        offset += frame_len;
        const bool last = end_stream && offset == pending_.size();
        if (handler) {
            handler(*this, message, last);
        }
    }
    if (offset > 0) {
        pending_.erase(pending_.begin(), pending_.begin() + static_cast<ptrdiff_t>(offset));
    }
    return !end_stream || pending_.empty();
}

void grpc_bidi_session::attach(http2_connection& connection, grpc_bidi_session& session) {
    connection.set_data_handler(
            [&session](uint32_t stream_id, const byte_t* data, size_t len, bool end_stream) {
                if (stream_id == session.stream_id()) {
                    static_cast<void>(session.process(data, len, end_stream));
                }
            },
            true);
}

bool grpc_bidi_session::started() const noexcept { return writer_.started(); }

bool grpc_bidi_session::finished() const noexcept { return writer_.finished(); }

uint32_t grpc_bidi_session::stream_id() const noexcept { return stream_id_; }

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
