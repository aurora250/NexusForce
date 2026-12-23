#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/container/deque.hpp>
#include <NeForce/core/utility/scope.hpp>
#include <NeForce/network/http/http3/http3_client.hpp>
#include <NeForce/network/util/url.hpp>
#include "http3_peer_control.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr auto response_frame_overhead = 64_KB;

    bool is_forbidden_request_header(const string_view name) noexcept {
        return name == "connection" || name == "keep-alive" || name == "proxy-connection" ||
               name == "transfer-encoding" || name == "upgrade" || name == "host" || name == "http2-settings";
    }
} // namespace


struct http3_client::exchange_state {
    size_t max_body_;
    byte_vector pending_;
    optional<uint64_t> frame_type_;
    uint64_t frame_remaining_ = 0;
    uint64_t received_body_ = 0;
    size_t queued_bytes_ = 0;
    deque<string> chunks_;
    bool streaming_;
    http3_client_response response_;
    bool trailers_received_{false};
    bool done_{false};
    bool no_body_{false};
    optional<uint64_t> declared_length_;
    http3_error error_code_{http3_error::message_error};
    string error_;

    exchange_state(size_t max_body, bool streaming) :
    max_body_(max_body),
    streaming_(streaming) {}
};

struct http3_client::peer_state {
    inner::http3_peer_control control_{false};
    bool failed_{false};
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
transport_(transport),
peer_(make_unique<peer_state>()) {}

http3_client::~http3_client() {
    if (started_) {
        transport_.set_receive_handler({});
        transport_.set_stream_error_handler({});
    }
}

void http3_client::start() {
    lock<mutex> start_guard(start_mutex_);
    if (started_) {
        return;
    }
    control_stream_ = transport_.open_unidirectional();
    if (control_stream_ == numeric_traits<uint64_t>::max()) {
        NEFORCE_THROW_EXCEPTION(http_exception("Failed to open HTTP/3 control stream"));
    }
    byte_vector control;
    quic_varint_encode(control, static_cast<uint64_t>(http3_stream_type::control));
    const byte_vector settings_frame = http3_frame_codec::encode_settings(settings_);
    control.insert(control.end(), settings_frame.begin(), settings_frame.end());
    if (transport_.send_stream(control_stream_, true, control.data(), control.size(), false) !=
        http3_send_result::accepted) {
        NEFORCE_THROW_EXCEPTION(http_exception("Failed to queue HTTP/3 control stream"));
    }
    transport_.set_manual_receive_credit(true);
    transport_.set_stream_error_handler([this](uint64_t id, uint64_t error) { handle_stream_error(id, error); });
    transport_.set_receive_handler(
            [this](const uint64_t stream_id, const bool unidirectional, const byte_t* data, const size_t len,
                   const bool fin) { handle_stream(stream_id, unidirectional, data, len, fin); });
    started_ = true;
}

void http3_client::handle_stream_error(const uint64_t stream_id, const uint64_t error_code) {
    if ((stream_id & 3) == 3) {
        auto error = http3_error::no_error;
        {
            lock<mutex> lk(mutex_);
            peer_->failed_ = !peer_->control_.reset_stream(stream_id, error) || peer_->failed_;
        }
        if (error != http3_error::no_error) {
            transport_.close_connection(error);
            completed_.notify_all();
        }
        return;
    }
    lock<mutex> lk(mutex_);
    const auto it = exchanges_.find(stream_id);
    if (it != exchanges_.end() && !it->second->done_) {
        it->second->error_ = "HTTP/3 peer cancelled the request stream";
        if (error_code == static_cast<uint64_t>(http3_error::request_rejected)) {
            it->second->error_code_ = http3_error::request_rejected;
        }
        it->second->done_ = true;
        completed_.notify_all();
    }
}

void http3_client::handle_stream(const uint64_t stream_id, const bool unidirectional, const byte_t* data,
                                 const size_t len, const bool fin) {
    size_t credit = len;
    const auto consume = [&] { transport_.consume_stream_data(stream_id, credit); };
    const scope_exit<decltype(consume)> consumed(consume);
    auto connection_error = http3_error::no_error;
    const auto close = [&] {
        if (connection_error != http3_error::no_error) {
            transport_.close_connection(connection_error);
            completed_.notify_all();
        }
    };
    const scope_exit<decltype(close)> close_on_error(close);
    lock<mutex> lk(mutex_);
    const auto fail_connection = [&](const http3_error error) {
        peer_->failed_ = true;
        connection_error = error;
    };
    if (peer_->failed_) {
        return;
    }
    if (unidirectional) {
        if (!peer_->control_.feed(stream_id, data, len, fin, connection_error)) {
            peer_->failed_ = true;
        } else if (const auto limit = peer_->control_.goaway_id()) {
            for (auto& item: exchanges_) {
                auto& exchange = *item.second;
                if (item.first >= *limit && !exchange.done_) {
                    exchange.error_ = "HTTP/3 peer did not process the request before GOAWAY";
                    exchange.error_code_ = http3_error::request_rejected;
                    exchange.done_ = true;
                }
            }
            completed_.notify_all();
        }
        return;
    }
    if ((stream_id & 3) != 0) {
        fail_connection(http3_error::stream_creation_error);
        return;
    }
    const auto it = exchanges_.find(stream_id);
    if (it == exchanges_.end() || it->second->done_) {
        return;
    }
    auto& state = *it->second;
    const auto fail = [&](const char* message) {
        state.error_ = message;
        state.done_ = true;
        state.pending_.clear();
        completed_.notify_all();
    };
    if (len != 0) {
        state.pending_.insert(state.pending_.end(), data, data + len);
    }
    size_t offset = 0;
    auto error = http3_error::no_error;
    while (offset < state.pending_.size()) {
        if (!state.frame_type_) {
            size_t next = offset;
            const auto type = quic_varint_decode(state.pending_.view(), next);
            const auto length = type ? quic_varint_decode(state.pending_.view(), next) : optional<uint64_t>{};
            if (!length) {
                break;
            }
            offset = next;
            state.frame_type_ = *type;
            state.frame_remaining_ = *length;
            if (*type == 0 && (state.response_.status == 0 || state.trailers_received_ || state.no_body_ ||
                               *length > state.max_body_ - state.received_body_ ||
                               (state.declared_length_ && *length > *state.declared_length_ - state.received_body_))) {
                fail("unexpected or oversized HTTP/3 response DATA");
                return;
            }
            if (*type == 1 && *length > response_frame_overhead.bytes()) {
                fail("HTTP/3 response field section exceeds the configured limit");
                return;
            }
            if (*type == 5 || *type == 14) {
                fail_connection(http3_error::id_error);
                return;
            }
            if (*type == 2 || *type == 3 || *type == 4 || *type == 6 || *type == 7 || *type == 8 || *type == 9 ||
                *type == 13) {
                fail_connection(http3_error::frame_unexpected);
                return;
            }
        }
        const auto available =
                static_cast<size_t>(min<uint64_t>(state.frame_remaining_, state.pending_.size() - offset));
        const auto* bytes = reinterpret_cast<const char*>(state.pending_.data() + offset);
        if (*state.frame_type_ == 1) {
            if (available < state.frame_remaining_) {
                break;
            }
            const auto section = string_view(bytes, available);
            if (section.size() > response_frame_overhead || state.trailers_received_) {
                fail("invalid HTTP/3 response field section");
                return;
            }
            if (state.response_.status == 0) {
                http3_request_head head;
                if (!codec_.decode_response_head(stream_id, section, head, error) || head.status < 100 ||
                    head.status == 101) {
                    if (error == http3_error::qpack_decompression_failed) {
                        fail_connection(error);
                        return;
                    }
                    fail("invalid HTTP/3 response headers");
                    return;
                }
                if (head.status >= 200) {
                    state.no_body_ = state.no_body_ || head.status == 204 || head.status == 304;
                    state.declared_length_ = head.content_length;
                    state.response_.status = head.status;
                    for (const auto& field: head.fields) {
                        state.response_.headers[field.name].push_back(field.value);
                    }
                }
            } else {
                vector<qpack_field> trailers;
                if (!codec_.decode_trailers(stream_id, section, trailers, error)) {
                    if (error == http3_error::qpack_decompression_failed) {
                        fail_connection(error);
                        return;
                    }
                    fail("invalid HTTP/3 trailers");
                    return;
                }
                for (const auto& field: trailers) {
                    state.response_.trailers[field.name].push_back(field.value);
                }
                state.trailers_received_ = true;
            }
        } else if (*state.frame_type_ == 0 && available != 0) {
            state.received_body_ += available;
            if (state.streaming_) {
                // Transport credit is only returned when the caller consumes chunks (consume_stream_data),
                // so the QUIC stream window bounds this queue; the limit below is a defensive guard.
                if (available > max_stream_queue_bytes_ - state.queued_bytes_) {
                    // TODO: P2 turn this hard failure into credit-based backpressure: stop granting QUIC stream
                    // credit until the consumer drains chunks instead of cancelling the request.
                    fail("HTTP/3 response consumer queue is full");
                    return;
                }
                state.chunks_.emplace_back(bytes, available);
                state.queued_bytes_ += available;
                credit -= min(credit, available);
            } else {
                state.response_.body.append(bytes, available);
            }
        }
        offset += available;
        state.frame_remaining_ -= available;
        if (state.frame_remaining_ == 0) {
            state.frame_type_.reset();
        }
    }
    if (offset != 0) {
        state.pending_.erase(state.pending_.begin(), state.pending_.begin() + static_cast<ptrdiff_t>(offset));
    }
    if (fin) {
        if (state.response_.status == 0 || !state.pending_.empty() || state.frame_type_ ||
            (!state.no_body_ && state.declared_length_ && state.received_body_ != *state.declared_length_)) {
            fail("incomplete HTTP/3 response");
            return;
        }
        state.done_ = true;
    }
    completed_.notify_all();
}

http3_client_response http3_client::request(const http_client_request& request, const milliseconds timeout) {
    return this->request(request, timeout, 10_MB);
}

http3_client_response http3_client::request(const http_client_request& request, const milliseconds timeout,
                                            const byte_size max_response_size) {
    return exchange(request, timeout, timeout, max_response_size, nullptr);
}

http3_client_response http3_client::request_stream(const http_client_request& request,
                                                   const milliseconds headers_timeout, const milliseconds idle_timeout,
                                                   const byte_size max_response_size, const response_sink& sink) {
    return exchange(request, headers_timeout, idle_timeout, max_response_size, &sink);
}

http3_client_response http3_client::exchange(const http_client_request& request, const milliseconds headers_timeout,
                                             const milliseconds idle_timeout, const byte_size max_response_size,
                                             const response_sink* sink) {
    start();
    if (!accepting_requests()) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/3 connection does not accept requests"));
    }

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
    if (stream_id == numeric_traits<uint64_t>::max()) {
        NEFORCE_THROW_EXCEPTION(http_exception("Failed to open HTTP/3 request stream"));
    }
    const auto max_body = static_cast<size_t>(min<uint64_t>(max_response_size.bytes(), numeric_traits<size_t>::max()));
    const auto state = make_shared<exchange_state>(max_body, sink != nullptr);
    state->no_body_ = request.method.is_head();
    bool rejected = false;
    {
        lock<mutex> lk(mutex_);
        rejected = peer_->failed_ || !!peer_->control_.goaway_id();
        if (rejected) {
            state->error_code_ = http3_error::request_rejected;
        }
        exchanges_[stream_id] = state;
    }
    bool success = false;
    auto erase_exchange = [&] {
        {
            lock<mutex> lk(mutex_);
            exchanges_.erase(stream_id);
        }
        if (!success) {
            transport_.cancel_stream(stream_id, state->error_code_);
            transport_.consume_stream_data(stream_id, state->queued_bytes_);
        }
    };
    const scope_exit<decltype(erase_exchange)> cleanup(erase_exchange);

    auto status = http_stream_completion::failed;
    auto cancel = [&] { return sink && sink->cancelled && sink->cancelled(); };
    auto fail = [&](const string& error) -> http3_client_response {
        lock<mutex> lk(mutex_);
        if (status == http_stream_completion::cancelled || status == http_stream_completion::timed_out) {
            state->error_code_ = http3_error::request_cancelled;
        }
        if (!sink) {
            NEFORCE_THROW_EXCEPTION(http_exception(error));
        }
        state->done_ = true;
        auto failed = move(state->response_);
        failed.stream_completion = status;
        failed.stream_error = error;
        failed.request_unprocessed = failed.status == 0 && state->error_code_ == http3_error::request_rejected;
        return failed;
    };
    if (rejected) {
        return fail("HTTP/3 connection does not accept new requests");
    }
    const auto send = [&](const byte_vector& bytes, const bool fin) {
        const auto deadline = steady_clock::now() + idle_timeout;
        for (;;) {
            if (cancel()) {
                status = http_stream_completion::cancelled;
                return false;
            }
            const auto sent = transport_.send_stream(stream_id, false, bytes.data(), bytes.size(), fin);
            if (sent != http3_send_result::would_block) {
                return sent == http3_send_result::accepted;
            }
            if (steady_clock::now() >= deadline) {
                status = http_stream_completion::timed_out;
                return false;
            }
            // Wait for stream/transport progress instead of spinning;
            // completed_ is notified whenever a stream frame,
            // a reset or a connection close is observed.
            {
                unique_lock<mutex> wait_lock(mutex_);
                completed_.wait_until(wait_lock, min(deadline, steady_clock::now() + milliseconds(5)));
            }
        }
    };
    if (request.stream_body && !request.body.empty()) {
        return fail("HTTP/3 request body and producer are mutually exclusive");
    }
    http3_encoded_request encoded;
    {
        lock<mutex> lk(mutex_);
        encoded = codec_.encode_request(stream_id, head, {}, true);
    }
    const bool has_body = request.stream_body || !request.body.empty();
    if (!send(encoded.stream_data, !has_body)) {
        return fail("HTTP/3 request headers were not sent");
    }
    if (has_body) {
        bool write_ok = true;
        const auto write = [&](string_view bytes) {
            while (write_ok && !bytes.empty()) {
                constexpr auto chunk_rh = 16_KB;
                const auto chunk = bytes.head(min<size_t>(bytes.size(), chunk_rh.bytes()));
                write_ok = send(http3_frame_codec::encode_data(chunk), false);
                bytes = bytes.substr(chunk.size());
            }
            return write_ok;
        };
        if (request.stream_body) {
            try {
                request.stream_body(write);
            } catch (...) {
                return fail("HTTP/3 request body producer failed");
            }
        } else {
            write(request.body.view());
        }
        if (!write_ok || !send({}, true)) {
            return fail("HTTP/3 request body was not sent");
        }
    }

    auto deadline = steady_clock::now() + headers_timeout;
    bool delivered_headers = false;
    for (;;) {
        if (cancel()) {
            status = http_stream_completion::cancelled;
            return fail("Aborted");
        }
        optional<http3_client_response> response_head;
        optional<string> chunk;
        {
            unique_lock<mutex> lk(mutex_);
            if (sink != nullptr && !delivered_headers && state->response_.status != 0) {
                response_head.emplace();
                response_head->status = state->response_.status;
                response_head->headers = state->response_.headers;
                delivered_headers = true;
            } else if (sink != nullptr && !state->chunks_.empty()) {
                chunk = move(state->chunks_.front());
                state->chunks_.pop_front();
                state->queued_bytes_ -= chunk->size();
            } else if (!state->error_.empty()) {
                const string error = state->error_;
                lk.unlock_quiet();
                return fail(error);
            } else if (state->done_) {
                success = true;
                if (sink != nullptr) {
                    state->response_.stream_completion = http_stream_completion::complete;
                }
                return move(state->response_);
            } else {
                if (peer_->failed_ || !transport_.connected()) {
                    lk.unlock_quiet();
                    return fail("HTTP/3 transport closed before response completed");
                }
                const auto now = steady_clock::now();
                if (now >= deadline) {
                    status = http_stream_completion::timed_out;
                    lk.unlock_quiet();
                    return fail("HTTP/3 request timed out");
                }
                completed_.wait_until(lk, min(deadline, now + milliseconds(50)));
                continue;
            }
        }
        const auto consumed_size = chunk ? chunk->size() : 0;
        const auto release = [&] { transport_.consume_stream_data(stream_id, consumed_size); };
        const scope_exit<decltype(release)> release_credit(release);
        if ((response_head && sink->on_headers && !sink->on_headers(*response_head)) ||
            (chunk && sink->on_data && !sink->on_data(chunk->view()))) {
            status = http_stream_completion::cancelled;
            return fail("Aborted");
        }
        deadline = steady_clock::now() + idle_timeout;
    }
}

http3_client_response http3_client::get(const string& url_string, const flat_unordered_map<string, string>& headers,
                                        const milliseconds timeout) {
    const auto parsed = url::parse(url_string.view());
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
    const auto parsed = url::parse(url_string.view());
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

bool http3_client::accepting_requests() const noexcept {
    lock<mutex> guard(mutex_);
    return !peer_->failed_ && !peer_->control_.goaway_id() && transport_.connected();
}

void http3_client::set_max_stream_queue_bytes(const byte_size limit) noexcept {
    max_stream_queue_bytes_ = limit.is_zero() ? 1_MB : limit;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
