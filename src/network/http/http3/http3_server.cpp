#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/container/deque.hpp>
#include <NeForce/core/sync/condition_variable.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/network/http/http3/http3_server.hpp>
#include <NeForce/network/http/http3/quic_protocol.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/http/http_server_message.hpp>
#include "../request_normalization.hpp"
#include "../request_observation.hpp"
#include "../http3_callback.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

NEFORCE_BEGIN_INNER__

namespace {
    thread_local const http_server* callback_server = nullptr;
}


bool in_http3_request_callback() noexcept { return callback_server != nullptr; }
bool in_http3_request_callback(const http_server* server) noexcept { return callback_server == server; }

http3_request_callback_scope::http3_request_callback_scope(const http_server* server) noexcept :
previous_(callback_server) {
    callback_server = server;
}

http3_request_callback_scope::~http3_request_callback_scope() { callback_server = previous_; }

NEFORCE_END_INNER__


namespace {
    constexpr auto send_chunk_size = 16_KB;
    constexpr milliseconds send_wait_timeout{5000};

    bool is_forbidden_response_header(const string_view name) noexcept {
        return name == "connection" || name == "keep-alive" || name == "proxy-connection" ||
               name == "transfer-encoding" || name == "upgrade";
    }
} // namespace


struct http3_server::response_queue {
    struct job {
        uint64_t stream_id_ = 0;
        http3_request_head head_;
        string body_;
        size_t bytes_ = 0;
        shared_ptr<atomic<bool>> cancelled_;
    };

    atomic<bool> running_{false};
    mutex mutex_;
    condition_variable ready_;
    condition_variable drained_;
    deque<job> jobs_;
    flat_unordered_map<uint64_t, shared_ptr<atomic<bool>>> outstanding_;
    size_t queued_bytes_ = 0;
    vector<thread> workers_;
    http3_server_options options_;
    uint64_t cutoff_ = 0;
    bool quiescing_ = false;
    bool goaway_sent_ = false;
};

http3_server::http3_server(http3_transport& transport, http_router& router) :
http3_server(transport, router, http3_server_options{}) {}

http3_server::http3_server(http3_transport& transport, http_router& router, const http3_server_options& options) :
transport_(transport),
router_(router),
responses_(make_unique<response_queue>()) {
    if (options.response_workers == 0 || options.max_pending_requests == 0 || options.max_pending_bytes.is_zero()) {
        NEFORCE_THROW_EXCEPTION(value_exception("HTTP/3 response scheduling limits must be positive"));
    }
    responses_->options_ = options;
    session_.on_request = [this](const uint64_t stream_id, const http3_request_head& head, const string_view body) {
        size_t bytes = body.size() + head.method.size() + head.scheme.size() + head.authority.size() + head.path.size();
        for (const auto& field: head.fields) {
            bytes += field.name.size() + field.value.size();
        }
        for (const auto& field: head.trailers) {
            bytes += field.name.size() + field.value.size();
        }
        {
            lock<mutex> guard(responses_->mutex_);
            if (!started()) {
                return;
            }
            if (!responses_->quiescing_ &&
                responses_->outstanding_.size() < responses_->options_.max_pending_requests &&
                bytes <= responses_->options_.max_pending_bytes.bytes() - responses_->queued_bytes_) {
                auto cancelled = make_shared<atomic<bool>>(false);
                responses_->outstanding_.emplace(stream_id, cancelled);
                try {
                    responses_->jobs_.push_back({stream_id, head, body, bytes, move(cancelled)});
                } catch (...) {
                    responses_->outstanding_.erase(stream_id);
                    throw;
                }
                responses_->queued_bytes_ += bytes;
                responses_->cutoff_ =
                        max(responses_->cutoff_, min<uint64_t>(stream_id + 4, quic_varint_max & ~uint64_t{3}));
                responses_->ready_.notify_one();
                return;
            }
        }
        transport_.cancel_stream(stream_id, http3_error::request_rejected);
    };
}

void http3_server::set_error_handler(error_handler handler) { error_handler_ = move(handler); }

http3_server::~http3_server() { stop(); }

bool http3_server::started() const noexcept { return responses_->running_.load(); }

uint64_t http3_server::control_stream() const noexcept { return control_stream_; }

void http3_server::start() {
    if (started()) {
        return;
    }
    control_stream_ = transport_.open_unidirectional();
    if (control_stream_ == numeric_traits<uint64_t>::max()) {
        NEFORCE_THROW_EXCEPTION(http_exception("Failed to open HTTP/3 control stream"));
    }
    session_.register_local_critical_stream(control_stream_);
    const byte_vector control = session_.make_control_stream();
    if (transport_.send_stream(control_stream_, true, control.data(), control.size(), false) !=
        http3_send_result::accepted) {
        NEFORCE_THROW_EXCEPTION(http_exception("Failed to queue HTTP/3 control stream"));
    }
    responses_->running_ = true;
    try {
        responses_->workers_.reserve(responses_->options_.response_workers);
        for (size_t index = 0; index < responses_->options_.response_workers; ++index) {
            responses_->workers_.emplace_back([this] {
                auto& queue = *responses_;
                for (;;) {
                    response_queue::job job;
                    {
                        unique_lock<mutex> guard(queue.mutex_);
                        queue.ready_.wait(guard, [&] { return !started() || !queue.jobs_.empty(); });
                        if (!started()) {
                            return;
                        }
                        job = move(queue.jobs_.front());
                        queue.jobs_.pop_front();
                    }

                    inner::http3_request_callback_scope callback_scope(application_);
                    if (!job.cancelled_->load()) {
                        try {
                            handle_request(job.stream_id_, job.head_, job.body_.view(), *job.cancelled_);
                        } catch (...) {
                            transport_.close_connection(http3_error::internal_error);
                        }
                    }
                    lock<mutex> guard(queue.mutex_);
                    queue.outstanding_.erase(job.stream_id_);
                    queue.queued_bytes_ -= job.bytes_;
                    if (queue.outstanding_.empty()) {
                        queue.drained_.notify_all();
                    }
                }
            });
        }

        transport_.set_stream_error_handler([this](const uint64_t stream_id, uint64_t) {
            auto error = http3_error::no_error;
            if (!session_.reset_peer_stream(stream_id, error)) {
                transport_.close_connection(error);
                return;
            }
            lock<mutex> guard(responses_->mutex_);
            const auto it = responses_->outstanding_.find(stream_id);
            if (it != responses_->outstanding_.end()) {
                *it->second = true;
            }
        });
        transport_.set_receive_handler(
                [this](const uint64_t stream_id, const bool unidirectional, const byte_t* data, const size_t len,
                       const bool fin) { handle_stream(stream_id, unidirectional, data, len, fin); });
    } catch (...) {
        stop();
        throw;
    }
}

bool http3_server::start_graceful_shutdown() {
    uint64_t cutoff = 0;
    {
        lock<mutex> guard(responses_->mutex_);
        if (!started()) {
            return false;
        }
        if (responses_->goaway_sent_) {
            return true;
        }
        responses_->quiescing_ = true;
        cutoff = responses_->cutoff_;
    }
    const auto frame = http3_frame_codec::encode_goaway(cutoff);
    responses_->goaway_sent_ = transport_.send_stream(control_stream_, true, frame.data(), frame.size(), false) ==
                               http3_send_result::accepted;
    return responses_->goaway_sent_;
}

bool http3_server::drain(const milliseconds timeout) {
    unique_lock<mutex> guard(responses_->mutex_);
    return responses_->quiescing_ &&
           responses_->drained_.wait_for(guard, timeout, [this] { return responses_->outstanding_.empty(); });
}

void http3_server::stop() {
    {
        lock<mutex> guard(responses_->mutex_);
        if (!responses_->running_.exchange(false)) {
            return;
        }
        responses_->ready_.notify_all();
    }
    transport_.set_receive_handler({});
    transport_.set_stream_error_handler({});
    for (auto& worker: responses_->workers_) {
        worker.join();
    }
    responses_->workers_.clear();
    responses_->jobs_.clear();
    responses_->outstanding_.clear();
    responses_->queued_bytes_ = 0;
}

void http3_server::report_error(const string& message) const noexcept {
    if (error_handler_) {
        try {
            error_handler_(message);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // An observer must not abort the connection worker.
        }
    }
}

void http3_server::handle_stream(const uint64_t stream_id, const bool unidirectional, const byte_t* data,
                                 const size_t len, const bool fin) {
    if (!started()) {
        return;
    }
    auto error = http3_error::no_error;
    try {
        if (session_.feed_stream(stream_id, data, len, fin, unidirectional, error)) {
            return;
        }
        switch (error) {
            case http3_error::message_error:
            case http3_error::request_incomplete:
            case http3_error::excessive_load:
                if (!unidirectional) {
                    transport_.cancel_stream(stream_id, error);
                } else {
                    transport_.close_connection(error);
                }
                break;
            default:
                transport_.close_connection(error);
        }
        report_error("HTTP/3 stream error");
    } catch (...) {
        transport_.close_connection(http3_error::internal_error);
        report_error("HTTP/3 receive failed");
    }
}

void http3_server::handle_request(const uint64_t stream_id, const http3_request_head& head, const string_view body,
                                  const atomic<bool>& cancelled) {
    http3_message_codec codec;
    bool committed = false;
    const auto writable = [&] { return started() && !cancelled.load() && transport_.connected(); };
    const auto send = [&](const byte_vector& frame, const bool fin) {
        size_t offset = 0;
        do {
            const size_t remaining = frame.size() - offset;
            const size_t length = remaining < send_chunk_size.bytes() ? remaining : send_chunk_size.bytes();
            const auto deadline = steady_clock::now() + send_wait_timeout;
            for (;;) {
                if (!writable() || steady_clock::now() >= deadline) {
                    return false;
                }
                const auto result =
                        transport_.send_stream(stream_id, false, length == 0 ? nullptr : frame.data() + offset, length,
                                               fin && length == remaining);
                if (result == http3_send_result::accepted) {
                    committed = true;
                    break;
                }
                if (result != http3_send_result::would_block) {
                    return false;
                }
                // TODO: P2 replace this 2ms polling retry with condition-variable/event-driven send credit so slow
                // peers and many concurrent responses do not burn CPU or delay trailers.
                this_thread::sleep_for_ms(2);
            }
            offset += length;
        } while (offset < frame.size());
        return true;
    };
    const auto fail_write = [&] {
        if (writable()) {
            transport_.cancel_stream(stream_id, http3_error::internal_error);
            report_error("HTTP/3 response write failed");
        }
    };

    try {
        http_request request;
        request.method = http_method(head.method);
        request.path = head.path.empty() ? "/" : head.path;
        const size_t query_pos = request.path.find('?');
        if (query_pos != string::npos) {
            request.query = request.path.substr(query_pos + 1);
            request.path.erase(query_pos);
        }
        request.version = "HTTP/3";
        request.secure_transport = true;
        if (!head.authority.empty()) {
            request.set_header("host", head.authority);
        }
        for (const auto& field: head.fields) {
            if (!is_forbidden_response_header(field.name.view())) {
                request.set_header(field.name.view(), field.value);
            }
        }
        for (const auto& field: head.trailers) {
            if (!is_forbidden_response_header(field.name.view())) {
                request.trailers[field.name] = field.value;
            }
        }
        if (!body.empty()) {
            request.body.assign(body.data(), body.size());
        }
        normalize_request(request);

        http_response response;
        if (application_ != nullptr) {
            response = application_->handle_request_with_forward(request);
        } else {
            inner::request_observation observation(request);
            response = router_.handle_request(request);
            observation.finish(response);
        }
        if (!response.redirect_url.empty()) {
            const auto status = static_cast<uint16_t>(response.status);
            if (status < 300 || status >= 400) {
                response.status = http_status::found;
            }
            response.set_header("location", response.redirect_url);
        }
        vector<qpack_field> fields;
        const auto status = static_cast<uint16_t>(response.status);
        const bool sends_content = !request.method.is_head() && response.allows_body() && response.redirect_url.empty();
        const bool streaming = response.is_streaming();
        const bool allow_length = !response.suppress_content_length && !streaming && response.redirect_url.empty() &&
                                  status >= 200 && status != 204;
        for (const auto& header: response.headers) {
            const string name = header.first.lowercase();
            if (!is_forbidden_response_header(name.view()) &&
                (name != "content-length" ||
                 (allow_length && !sends_content && (request.method.is_head() || status == 304)))) {
                fields.push_back({name, header.second});
            }
        }
        if (allow_length && sends_content) {
            fields.push_back({"content-length", to_string(response.body_view().size())});
        }
        for (const auto& cookie: response.cookies) {
            fields.push_back({"set-cookie", cookie.to_string()});
        }
        byte_vector trailer_frame;
        if (sends_content && !response.trailers.empty()) {
            vector<qpack_field> trailers;
            for (const auto& header: response.trailers) {
                const string name = header.first.lowercase();
                if (!name.empty() && !name.starts_with(":") && name != "content-length" &&
                    !is_forbidden_response_header(name.view())) {
                    trailers.push_back({name, header.second});
                }
            }
            if (!trailers.empty()) {
                const auto section = codec.encoder().encode(trailers, stream_id);
                trailer_frame = http3_frame_codec::encode(
                        http3_frame_type::headers,
                        string_view(reinterpret_cast<const char*>(section.field_section.data()),
                                    section.field_section.size()));
            }
        }

        const auto encoded = codec.encode_response(stream_id, status, fields, {}, true);
        const auto buffered = sends_content && !streaming ? response.body_view() : string_view{};
        const bool has_body = sends_content && (streaming || !buffered.empty());
        if (!send(encoded.stream_data, !has_body && trailer_frame.empty())) {
            fail_write();
            return;
        }
        if (!has_body && trailer_frame.empty()) {
            return;
        }

        bool body_ok = true;
        const auto write_body = [&](string_view chunk) {
            if (!body_ok || !writable()) {
                body_ok = false;
                return false;
            }
            for (size_t offset = 0; offset < chunk.size();) {
                const size_t remaining = chunk.size() - offset;
                const size_t length = remaining < send_chunk_size.bytes() ? remaining : send_chunk_size.bytes();
                if (!send(http3_frame_codec::encode_data(chunk.substr(offset, length)), false)) {
                    body_ok = false;
                    return false;
                }
                offset += length;
            }
            return true;
        };

        if (sends_content && streaming && writable()) {
            response.stream_body(write_body);
        } else if (!buffered.empty()) {
            write_body(buffered);
        }
        if (!body_ok || !send(trailer_frame, true)) {
            fail_write();
        }
        return;
    } catch (const http_exception& e) {
        if (!committed) {
            const auto status = e.code().value() == 0 ? 400 : e.code().value();
            if (send(codec.encode_response(stream_id, static_cast<uint16_t>(status), {}, {}, true).stream_data, true)) {
                return;
            }
        }
    } catch (const exception& e) {
        report_error(e.what());
    } catch (...) {
        report_error("unknown HTTP/3 request error");
    }
    if (!committed && writable() && send(codec.encode_response(stream_id, 500, {}, {}, true).stream_data, true)) {
        return;
    }
    fail_write();
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
