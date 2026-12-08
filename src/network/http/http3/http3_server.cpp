#include <NeForce/network/http/http3/http3_server.hpp>
#include <NeForce/network/http/http_server_message.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    bool is_forbidden_response_header(const string_view name) noexcept {
        return name == "connection" || name == "keep-alive" || name == "proxy-connection" ||
               name == "transfer-encoding" || name == "upgrade";
    }
} // namespace


http3_server::http3_server(http3_transport& transport, http_router& router) :
transport_(transport),
router_(router) {
    session_.on_request = [this](const uint64_t stream_id, const http3_request_head& head, const string_view body) {
        handle_request(stream_id, head, body);
    };
}

void http3_server::set_error_handler(error_handler handler) { error_handler_ = move(handler); }

bool http3_server::started() const noexcept { return started_; }

uint64_t http3_server::control_stream() const noexcept { return control_stream_; }

void http3_server::start() {
    if (started_) {
        return;
    }
    started_ = true;
    transport_.set_receive_handler(
            [this](const uint64_t stream_id, const bool unidirectional, const byte_t* data, const size_t len,
                   const bool fin) { handle_stream(stream_id, unidirectional, data, len, fin); });

    control_stream_ = transport_.open_unidirectional();
    const byte_vector control = session_.make_control_stream();
    transport_.send_stream(control_stream_, true, control.data(), control.size(), true);
}

void http3_server::stop() {
    if (!started_) {
        return;
    }
    started_ = false;
    transport_.set_receive_handler({});
}

void http3_server::handle_stream(const uint64_t stream_id, const bool unidirectional, const byte_t* data,
                                 const size_t len, const bool fin) {
    if (!started_) {
        return;
    }
    auto error = http3_error::no_error;
    if (!session_.feed_stream(stream_id, data, len, fin, unidirectional, error)) {
        if (error_handler_) {
            error_handler_("HTTP/3 stream error");
        }
    }
}

void http3_server::handle_request(const uint64_t stream_id, const http3_request_head& head, const string_view body) {
    try {
        http_request request;
        request.method = http_method(head.method);
        request.path = head.path.empty() ? "/" : head.path;
        request.version = "HTTP/3";
        if (!head.authority.empty()) {
            request.set_header("host", head.authority);
        }
        for (const auto& field: head.fields) {
            if (!is_forbidden_response_header(field.name.view())) {
                request.set_header(field.name, field.value);
            }
        }
        if (!body.empty()) {
            request.body.assign(body.data(), body.size());
        }

        http_response response = router_.handle_request(request);
        vector<qpack_field> fields;
        for (const auto& header: response.headers) {
            if (!is_forbidden_response_header(header.first.view())) {
                string name = header.first;
                name.lowercase();
                fields.push_back({name, header.second});
            }
        }
        const auto encoded = codec_.encode_response(stream_id, static_cast<uint16_t>(response.status), fields,
                                                    response.body_view(), true);
        transport_.send_stream(stream_id, false, encoded.stream_data.data(), encoded.stream_data.size(), true);
    } catch (const exception& e) {
        if (error_handler_) {
            error_handler_(e.what());
        }
        const auto encoded = codec_.encode_response(stream_id, 500, {}, "Internal Server Error", true);
        transport_.send_stream(stream_id, false, encoded.stream_data.data(), encoded.stream_data.size(), true);
    } catch (...) {
        if (error_handler_) {
            error_handler_("unknown HTTP/3 request error");
        }
    }
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
