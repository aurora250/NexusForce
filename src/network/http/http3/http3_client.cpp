#include <NeForce/network/http/http3/http3_client.hpp>
#include <NeForce/network/util/url.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    bool is_forbidden_request_header(const string_view name) noexcept {
        return name == "connection" || name == "keep-alive" || name == "proxy-connection" ||
               name == "transfer-encoding" || name == "upgrade" || name == "host" || name == "http2-settings";
    }
} // namespace


struct http3_client::exchange_state {
    http3_stream_assembler assembler;
    http3_client_response response;
    bool done = false;
    bool failed = false;
    string error;
};

string_view http3_client_response::header(const string& name) const {
    const auto it = headers.find(name);
    return it == headers.end() || it->second.empty() ? string_view{} : string_view(it->second.front().view());
}

const vector<string>& http3_client_response::headers_all(const string& name) const {
    static const vector<string> empty_values;
    const auto it = headers.find(name);
    return it == headers.end() ? empty_values : it->second;
}

string_view http3_client_response::trailer(const string& name) const {
    const auto it = trailers.find(name);
    return it == trailers.end() || it->second.empty() ? string_view{} : string_view(it->second.front().view());
}

http3_client::http3_client(http3_transport& transport) :
transport_(transport) {}

http3_client::~http3_client() = default;

void http3_client::start() {
    if (started_) {
        return;
    }
    started_ = true;
    transport_.set_receive_handler(
            [this](const uint64_t stream_id, const bool unidirectional, const byte_t* data, const size_t len,
                   const bool fin) { handle_stream(stream_id, unidirectional, data, len, fin); });

    control_stream_ = transport_.open_unidirectional();
    byte_vector control;
    quic_varint_encode(control, static_cast<uint64_t>(http3_stream_type::control));
    const byte_vector settings_frame = http3_frame_codec::encode_settings(settings_);
    control.insert(control.end(), settings_frame.begin(), settings_frame.end());
    transport_.send_stream(control_stream_, true, control.data(), control.size(), true);
}

void http3_client::ensure_qpack_encoder_stream() { qpack_encoder_started_ = true; }

void http3_client::handle_stream(const uint64_t stream_id, const bool unidirectional, const byte_t* data,
                                 const size_t len, const bool fin) {
    if (unidirectional) {
        return;
    }
    shared_ptr<exchange_state> state;
    {
        lock<mutex> lk(mutex_);
        const auto it = exchanges_.find(stream_id);
        if (it == exchanges_.end()) {
            return;
        }
        state = it->second;
    }

    state->assembler.feed(data, len);
    http3_frame frame;
    http3_error error = http3_error::no_error;
    while (state->assembler.next(frame, error)) {
        if (frame.type == http3_frame_type::headers) {
            const auto section = string_view(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size());
            if (state->response.status == 0) {
                http3_request_head head;
                if (!codec_.decode_response_head(stream_id, section, head, error)) {
                    state->failed = true;
                    state->error = "invalid HTTP/3 response headers";
                    break;
                }
                state->response.status = head.status;
                for (const auto& field: head.fields) {
                    state->response.headers[field.name].push_back(field.value);
                }
            } else {
                vector<qpack_field> trailers;
                qpack_error qpack_error_value = qpack_error::none;
                if (!codec_.decoder().decode_field_section(stream_id, reinterpret_cast<const byte_t*>(section.data()),
                                                           section.size(), trailers, qpack_error_value)) {
                    state->failed = true;
                    state->error = "invalid HTTP/3 trailers";
                    break;
                }
                for (const auto& field: trailers) {
                    state->response.trailers[field.name].push_back(field.value);
                }
            }
        } else if (frame.type == http3_frame_type::data) {
            state->response.body.append(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size());
        } else {
            state->failed = true;
            state->error = "unexpected HTTP/3 response frame";
            break;
        }
    }
    if (error != http3_error::no_error) {
        state->failed = true;
        state->error = "HTTP/3 response frame error";
    }
    if (fin || state->failed) {
        lock<mutex> lk(mutex_);
        state->done = true;
        completed_.notify_all();
    }
}

http3_client_response http3_client::request(const http_client_request& request, const milliseconds timeout) {
    start();

    http3_request_head head;
    head.method = request.method.method();
    head.scheme = request.scheme;
    head.path = request.path.empty() ? "/" : request.path;
    head.authority = request.host;
    for (const auto& field: request.headers) {
        if (!is_forbidden_request_header(field.first.view())) {
            string name = field.first;
            name.lowercase();
            head.fields.push_back({name, field.second});
        }
    }

    const uint64_t stream_id = transport_.open_bidirectional();
    const auto state = make_shared<exchange_state>();
    {
        lock<mutex> lk(mutex_);
        exchanges_[stream_id] = state;
    }

    const http3_encoded_request encoded = codec_.encode_request(stream_id, head, request.body.view(), true);
    if (!encoded.encoder_stream.empty()) {
        ensure_qpack_encoder_stream();
    }
    transport_.send_stream(stream_id, false, encoded.stream_data.data(), encoded.stream_data.size(), true);

    {
        unique_lock<mutex> lk(mutex_);
        if (!completed_.wait_for(lk, timeout, [&state] { return state->done; })) {
            exchanges_.erase(stream_id);
            NEFORCE_THROW_EXCEPTION(http_exception("HTTP/3 request timed out"));
        }
    }

    {
        lock<mutex> lk(mutex_);
        exchanges_.erase(stream_id);
    }
    if (state->failed) {
        NEFORCE_THROW_EXCEPTION(http_exception(state->error.empty() ? "HTTP/3 request failed" : state->error));
    }
    return state->response;
}

http3_client_response http3_client::get(const string& url_string, const flat_unordered_map<string, string>& headers,
                                        const milliseconds timeout) {
    const _NEFORCE url parsed(url::parse(url_string.view()));
    http_client_request req;
    req.host = parsed.host;
    req.scheme = parsed.scheme;
    req.method = http_method::GET();
    req.path = parsed.path.empty() ? "/" : parsed.path;
    if (!parsed.query.empty()) {
        req.path += "?" + parsed.query;
    }
    req.headers = headers;
    return this->request(req, timeout);
}

http3_client_response http3_client::post(const string& url_string, const string& body, const string& content_type,
                                         const milliseconds timeout) {
    const _NEFORCE url parsed(url::parse(url_string.view()));
    http_client_request req;
    req.host = parsed.host;
    req.scheme = parsed.scheme;
    req.method = http_method::POST();
    req.path = parsed.path.empty() ? "/" : parsed.path;
    if (!parsed.query.empty()) {
        req.path += "?" + parsed.query;
    }
    req.set_header("content-type", content_type);
    req.body = body;
    return this->request(req, timeout);
}

bool http3_client::started() const noexcept { return started_; }

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
