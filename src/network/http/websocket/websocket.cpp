#include <NeForce/core/utility/byte_size.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/network/http/websocket/websocket.hpp>
#include "websocket_internal.hpp"
#ifdef NEFORCE_PLATFORM_POSIX
#    include <sys/socket.h>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr auto max_ctrl_queue_size = 256_B;
    constexpr auto max_read_chunk_size = 64_KB;
    constexpr milliseconds heartbeat_interval{30'000};
    constexpr milliseconds heartbeat_timeout{10'000};
    constexpr milliseconds heartbeat_tick{500};
    constexpr milliseconds close_handshake_timeout{2'000};
    constexpr uint64_t max_frame_length_msb = 0x8000'0000'0000'0000ULL;

    milliseconds now_ms() noexcept { return steady_clock::now().since_epoch().to_milli(); }

    bool last_error_would_block() noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return ::WSAGetLastError() == WSAEWOULDBLOCK;
#else
        return errno == EAGAIN || errno == EWOULDBLOCK;
#endif
    }

    bool peer_has_closed(const tcp_socket& socket) noexcept {
        if (!socket.is_open() || socket.is_ssl()) {
            return false;
        }
        char probe = 0;
#ifdef NEFORCE_PLATFORM_WINDOWS
        const auto received = ::recv(socket.native_handle(), &probe, 1, MSG_PEEK);
#else
        const auto received = ::recv(socket.native_handle(), &probe, 1, MSG_PEEK | MSG_DONTWAIT);
#endif
        return received == 0;
    }

    websocket_status error_to_status(const inner::ws_frame_error error) noexcept {
        switch (error) {
            case inner::ws_frame_error::invalid_utf8:
            case inner::ws_frame_error::invalid_payload:
                return websocket_status::invalid_frame_payload_data;
            case inner::ws_frame_error::message_too_big:
                return websocket_status::message_too_big;
            case inner::ws_frame_error::protocol_error:
            case inner::ws_frame_error::need_more_data:
            case inner::ws_frame_error::none:
            default:
                return websocket_status::protocol_error;
        }
    }

    const char* error_message(const inner::ws_frame_error error) noexcept {
        switch (error) {
            case inner::ws_frame_error::invalid_utf8:
                return "Invalid UTF-8 text message";
            case inner::ws_frame_error::invalid_payload:
                return "Invalid compressed payload";
            case inner::ws_frame_error::message_too_big:
                return "Message exceeds size limit";
            case inner::ws_frame_error::protocol_error:
            case inner::ws_frame_error::need_more_data:
            case inner::ws_frame_error::none:
            default:
                return "WebSocket protocol error";
        }
    }

    void join_if_not_self(thread& target) {
        try {
            if (target.joinable() && target.get_id() != this_thread::id()) {
                target.join();
            } else if (target.joinable()) {
                target.detach();
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception&) {
        }
    }
} // namespace


NEFORCE_BEGIN_INNER__

byte_vector encode_frame(const websocket_opcode opcode, const string_view payload, const bool fin, const bool rsv1) {
    const size_t length = payload.size();
    byte_vector frame;
    frame.reserve(length + 10);
    byte_writer writer(frame);

    auto first = static_cast<byte_t>(static_cast<uint8_t>(opcode) & 0x0F);
    if (rsv1) {
        first = static_cast<byte_t>(first | 0x40);
    }
    if (fin) {
        first = static_cast<byte_t>(first | 0x80);
    }
    writer.write_u8(first);

    if (length < 126) {
        writer.write_u8(static_cast<uint8_t>(length));
    } else if (length <= 0xFFFF) {
        writer.write_u8(126);
        writer.write_be16(static_cast<uint16_t>(length));
    } else {
        writer.write_u8(127);
        writer.write_be64(static_cast<uint64_t>(length));
    }
    writer.write_bytes(reinterpret_cast<const byte_t*>(payload.data()), length);
    return frame;
}

bool is_valid_utf8(const string_view data) noexcept {
    const auto* bytes = reinterpret_cast<const byte_t*>(data.data());
    const size_t size = data.size();
    size_t index = 0;
    while (index < size) {
        const byte_t lead = bytes[index];
        if (lead < 0x80) {
            ++index;
            continue;
        }
        size_t continuation = 0;
        uint32_t code_point = 0;
        if ((lead & 0xE0) == 0xC0) {
            continuation = 1;
            code_point = lead & 0x1F;
            if (code_point < 2) {
                return false;
            }
        } else if ((lead & 0xF0) == 0xE0) {
            continuation = 2;
            code_point = lead & 0x0F;
        } else if ((lead & 0xF8) == 0xF0) {
            continuation = 3;
            code_point = lead & 0x07;
            if (code_point > 4) {
                return false;
            }
        } else {
            return false;
        }
        if (index + continuation >= size) {
            return false;
        }
        for (size_t i = 1; i <= continuation; ++i) {
            const byte_t next = bytes[index + i];
            if ((next & 0xC0) != 0x80) {
                return false;
            }
            code_point = (code_point << 6) | (next & 0x3F);
        }
        if (continuation == 2 && code_point < 0x800) {
            return false;
        }
        if (continuation == 3 && code_point < 0x10000) {
            return false;
        }
        if (code_point > 0x10FFFF) {
            return false;
        }
        if (code_point >= 0xD800 && code_point <= 0xDFFF) {
            return false;
        }
        index += continuation + 1;
    }
    return true;
}

bool is_valid_close_status(const uint16_t code) noexcept {
    if (code >= 3000 && code <= 4999) {
        return true;
    }
    switch (code) {
        case 1000:
        case 1001:
        case 1002:
        case 1003:
        case 1007:
        case 1008:
        case 1009:
        case 1010:
        case 1011:
        case 1012:
        case 1013:
        case 1014:
            return true;
        default:
            return false;
    }
}

bool is_sendable_close_status(const uint16_t code) noexcept { return is_valid_close_status(code); }

ws_frame_error parse_frame_header(const byte_t* data, const size_t size, const bool expect_masked,
                                  const bool permessage_deflate, const byte_size max_message_size,
                                  ws_frame_header_info& header) {
    header = ws_frame_header_info{};
    if (data == nullptr || size < 2) {
        return ws_frame_error::need_more_data;
    }

    const uint8_t first = data[0];
    const uint8_t second = data[1];
    const uint8_t raw_opcode = first & 0x0F;
    const bool fin = (first & 0x80) != 0;
    const bool rsv1 = (first & 0x40) != 0;
    const bool rsv2 = (first & 0x20) != 0;
    const bool rsv3 = (first & 0x10) != 0;
    const bool masked = (second & 0x80) != 0;

    if (rsv2 || rsv3) {
        return ws_frame_error::protocol_error;
    }
    switch (raw_opcode) {
        case 0x0:
        case 0x1:
        case 0x2:
        case 0x8:
        case 0x9:
        case 0xA:
            break;
        default:
            return ws_frame_error::protocol_error;
    }

    const bool is_control = raw_opcode >= 0x8;
    if (is_control && !fin) {
        return ws_frame_error::protocol_error;
    }
    if (rsv1) {
        // RFC 7692 §6.1: RSV1 is only valid on the first frame of a
        // compressed data message, and control frames never use it.
        if (is_control || raw_opcode == 0x0 || !permessage_deflate) {
            return ws_frame_error::protocol_error;
        }
    }
    if (masked != expect_masked) {
        return ws_frame_error::protocol_error;
    }

    const uint8_t length_code = second & 0x7F;
    if (is_control && length_code >= 126) {
        return ws_frame_error::protocol_error;
    }

    uint64_t payload_length = length_code;
    size_t header_length = 2;
    if (length_code == 126) {
        if (size < 4) {
            return ws_frame_error::need_more_data;
        }
        payload_length = (static_cast<uint64_t>(data[2]) << 8) | static_cast<uint64_t>(data[3]);
        header_length = 4;
        if (payload_length < 126) {
            return ws_frame_error::protocol_error;
        }
    } else if (length_code == 127) {
        if (size < 10) {
            return ws_frame_error::need_more_data;
        }
        uint64_t extended = 0;
        for (size_t i = 0; i < 8; ++i) {
            extended = (extended << 8) | static_cast<uint64_t>(data[2 + i]);
        }
        if ((extended & max_frame_length_msb) != 0) {
            // RFC 6455 §5.2: the most significant bit MUST be 0.
            return ws_frame_error::protocol_error;
        }
        payload_length = extended;
        header_length = 10;
        if (payload_length <= 0xFFFF) {
            return ws_frame_error::protocol_error;
        }
    }

    if (is_control && payload_length > 125) {
        return ws_frame_error::protocol_error;
    }
    if (!is_control) {
        byte_size payload_limit = max_message_size;
        if (permessage_deflate) {
            const byte_size extra = max_message_size / 1024U + 1024U;
            if (max_message_size <= byte_size(-1) - extra) {
                payload_limit = max_message_size + extra;
            }
        }
        if (payload_length > payload_limit.bytes()) {
            return ws_frame_error::message_too_big;
        }
    }

    if (masked) {
        header_length += 4;
    }
    if (size < header_length) {
        return ws_frame_error::need_more_data;
    }

    header.fin = fin;
    header.rsv1 = rsv1;
    header.masked = masked;
    header.opcode = static_cast<websocket_opcode>(raw_opcode);
    header.payload_length = payload_length;
    header.header_length = header_length;
    return ws_frame_error::none;
}

ws_close_info parse_close_payload(const string_view payload) {
    ws_close_info info;
    if (payload.empty()) {
        return info;
    }
    if (payload.size() == 1) {
        info.error = ws_frame_error::protocol_error;
        return info;
    }
    const uint16_t code = (static_cast<uint16_t>(static_cast<uint8_t>(payload[0])) << 8) |
                          static_cast<uint16_t>(static_cast<uint8_t>(payload[1]));
    if (!is_valid_close_status(code)) {
        info.error = ws_frame_error::protocol_error;
        return info;
    }
    info.has_status = true;
    info.status = static_cast<websocket_status>(code);
    if (payload.size() > 2) {
        info.reason.assign(payload.data() + 2, payload.size() - 2);
        if (!is_valid_utf8(info.reason.view())) {
            info.error = ws_frame_error::invalid_utf8;
        }
    }
    return info;
}

string encode_close_payload(const websocket_status status, const string_view reason) {
    const auto code = static_cast<uint16_t>(status);
    string payload;
    payload.reserve(2 + reason.size());
    payload.push_back(static_cast<char>((code >> 8) & 0xFF));
    payload.push_back(static_cast<char>(code & 0xFF));
    if (!reason.empty()) {
        payload.append(reason.data(), reason.size());
    }
    return payload;
}

void apply_mask(byte_t* data, const size_t size, const byte_t key[4]) noexcept {
    for (size_t i = 0; i < size; ++i) {
        data[i] = static_cast<byte_t>(data[i] ^ key[i % 4]);
    }
}

message_assembler::message_assembler(const byte_size max_message_size) :
max_message_size_(max_message_size.is_zero() ? 16_MB : max_message_size) {}

void message_assembler::set_max_message_size(const byte_size max_message_size) noexcept {
    if (!max_message_size.is_zero()) {
        max_message_size_ = max_message_size;
    }
}

void message_assembler::set_decompressor(websocket_deflate* decompressor) noexcept { decompressor_ = decompressor; }

byte_size message_assembler::accumulation_limit() const {
    if (!compressed_) {
        return max_message_size_;
    }
    const byte_size extra = (max_message_size_ / 1_KB) + 1_KB;
    constexpr byte_size limit(-1);
    if (max_message_size_ > limit - extra) {
        return limit;
    }
    return max_message_size_ + extra;
}

message_assembler::result message_assembler::finalize(const websocket_opcode opcode, const bool compressed,
                                                      string data) {
    result outcome;
    outcome.opcode = opcode;
    string message;
    if (compressed) {
        if (decompressor_ == nullptr) {
            outcome.error = ws_frame_error::protocol_error;
            return outcome;
        }
        const auto status = decompressor_->process(data.view(), true, max_message_size_, message);
        if (status == websocket_deflate::result::output_too_large) {
            outcome.error = ws_frame_error::message_too_big;
            return outcome;
        }
        if (status == websocket_deflate::result::invalid_input) {
            outcome.error = ws_frame_error::invalid_payload;
            return outcome;
        }
    } else {
        if (data.size() > max_message_size_.bytes()) {
            outcome.error = ws_frame_error::message_too_big;
            return outcome;
        }
        message = move(data);
    }
    if (opcode == websocket_opcode::text && !is_valid_utf8(message.view())) {
        outcome.error = ws_frame_error::invalid_utf8;
        return outcome;
    }
    outcome.complete = true;
    outcome.data = move(message);
    return outcome;
}

message_assembler::result message_assembler::push(const ws_frame_header_info& header, string payload) {
    result outcome;
    switch (header.opcode) {
        case websocket_opcode::text:
        case websocket_opcode::binary: {
            if (in_fragment_) {
                reset();
                outcome.error = ws_frame_error::protocol_error;
                return outcome;
            }
            if (header.fin) {
                return finalize(header.opcode, header.rsv1, move(payload));
            }
            fragment_opcode_ = header.opcode;
            compressed_ = header.rsv1;
            fragment_buffer_ = move(payload);
            in_fragment_ = true;
            if (fragment_buffer_.size() > accumulation_limit().bytes()) {
                reset();
                outcome.error = ws_frame_error::message_too_big;
            }
            return outcome;
        }
        case websocket_opcode::continuation: {
            if (!in_fragment_) {
                outcome.error = ws_frame_error::protocol_error;
                return outcome;
            }
            if (header.rsv1) {
                reset();
                outcome.error = ws_frame_error::protocol_error;
                return outcome;
            }
            if (!payload.empty()) {
                fragment_buffer_.append(payload.data(), payload.size());
            }
            if (fragment_buffer_.size() > accumulation_limit().bytes()) {
                reset();
                outcome.error = ws_frame_error::message_too_big;
                return outcome;
            }
            if (!header.fin) {
                return outcome;
            }
            const websocket_opcode opcode = fragment_opcode_;
            const bool compressed = compressed_;
            string data = move(fragment_buffer_);
            reset();
            return finalize(opcode, compressed, move(data));
        }
        default:
            outcome.error = ws_frame_error::protocol_error;
            return outcome;
    }
}

void message_assembler::reset() noexcept {
    fragment_buffer_.clear();
    in_fragment_ = false;
    compressed_ = false;
    fragment_opcode_ = websocket_opcode::text;
}

NEFORCE_END_INNER__


void websocket_server::set_reactor(reactor& ctx) noexcept { ctx_ = &ctx; }

void websocket_server::route(const string& path, session_handler handler) { route_handlers_[path] = move(handler); }

bool websocket_server::can_upgrade(const string& path) const {
    lock<mutex> lk(sessions_mutex_);
    return route_handlers_.find(path) != route_handlers_.end();
}

void websocket_server::set_subprotocol_selector(subprotocol_selector selector) {
    subprotocol_selector_ = move(selector);
}

string websocket_server::select_subprotocol(const http_request& request) {
    if (!subprotocol_selector_) {
        return {};
    }
    vector<string> protocols;
    const string_view header = request.header("Sec-WebSocket-Protocol");
    size_t start = 0;
    while (start <= header.size()) {
        size_t end = header.find(',', start);
        if (end == string_view::npos) {
            end = header.size();
        }
        string_view token = header.view(start, end - start);
        while (!token.empty() && (token.front() == ' ' || token.front() == '\t')) {
            token.remove_prefix(1);
        }
        while (!token.empty() && (token.back() == ' ' || token.back() == '\t')) {
            token = token.substr(0, token.size() - 1);
        }
        if (!token.empty()) {
            protocols.push_back(string(token));
        }
        if (end == header.size()) {
            break;
        }
        start = end + 1;
    }
    if (protocols.empty()) {
        return {};
    }
    return subprotocol_selector_(protocols);
}

bool websocket_server::handle_upgrade(const http_request& request, unique_ptr<tcp_socket> sock) {
    sweep_sessions();

    {
        lock<mutex> lk(sessions_mutex_);
        if (route_handlers_.find(request.path) == route_handlers_.end()) {
            // The caller must invoke can_upgrade() before sending 101.
            // When it did not, the socket is simply closed here.
            return false;
        }
    }

    const auto session = make_shared<websocket_session>(move(sock), this);
    if (ctx_ != nullptr) {
        session->set_reactor(*ctx_);
    }

#ifdef NEFORCE_SUPPORT_ZLIB
    const string_view extensions = request.header("Sec-WebSocket-Extensions");
    if (!extensions.empty()) {
        const auto deflate_cfg = websocket_deflate::config::negotiate(extensions);
        if (deflate_cfg.active) {
            session->set_deflate_config(deflate_cfg);
        }
    }
#endif

    const string protocol = select_subprotocol(request);
    if (!protocol.empty()) {
        session->set_subprotocol(protocol);
    }

    session_handler handler;
    {
        lock<mutex> lk(sessions_mutex_);
        const auto it = route_handlers_.find(request.path);
        if (it == route_handlers_.end()) {
            return false;
        }
        handler = it->second;
        sessions_.push_back(session);
    }

    if (handler) {
        handler(session);
    }
    session->start();
    return true;
}

void websocket_server::retire_session(const session_ptr& session) {
    if (!session) {
        return;
    }
    lock<mutex> lk(sessions_mutex_);
    retired_.push_back(weak_ptr<websocket_session>(session));
}

void websocket_server::remove_session(const session_ptr& session) { retire_session(session); }

void websocket_server::sweep_sessions() {
    vector<session_ptr> doomed;
    {
        lock<mutex> lk(sessions_mutex_);
        auto it = retired_.begin();
        while (it != retired_.end()) {
            const auto session = it->lock();
            if (session) {
                const auto pos = find(sessions_.begin(), sessions_.end(), session);
                if (pos != sessions_.end()) {
                    doomed.push_back(*pos);
                    sessions_.erase(pos);
                }
            }
            it = retired_.erase(it);
        }
    }
    // Sessions are released here, outside the lock and on the caller's thread,
    // so no session is destroyed from inside its own I/O callback.
}

websocket_server::websocket_server() = default;

websocket_server::~websocket_server() {
    try {
        stop();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }
}

void websocket_server::stop() {
    vector<session_ptr> sessions_copy;
    {
        lock<mutex> lk(sessions_mutex_);
        sessions_copy.swap(sessions_);
        retired_.clear();
    }
    for (const auto& session: sessions_copy) {
        {
            // Detach even if a worker has already started closing the session.
            lock<mutex> lk(session->close_mutex_);
            session->server_ = nullptr;
        }
        session->stop();
    }
}

void websocket_server::broadcast(const string& data, const websocket_opcode opcode) {
    sweep_sessions();
    vector<session_ptr> targets;
    {
        lock<mutex> lk(sessions_mutex_);
        for (const auto& session: sessions_) {
            if (session->is_open()) {
                targets.push_back(session);
            }
        }
    }
    // Send outside the lock: a failing send may synchronously trigger teardown,
    // which re-enters the server to retire the session.
    for (const auto& session: targets) {
        session->send(data, opcode);
    }
}

size_t websocket_server::session_count() const noexcept {
    lock<mutex> lk(sessions_mutex_);
    return sessions_.size();
}

bool websocket_session::queue_frame(byte_vector frame, const bool is_control) {
    if (!is_control && (closing_ || closed_once_.test())) {
        return false;
    }
    const byte_size frame_size{frame.size()};
    {
        lock<mutex> lk(write_mutex_);
        if (is_control) {
            size_t queued_bytes = 0;
            for (const auto& queued: ctrl_queue_) {
                queued_bytes += queued.size();
            }
            if (queued_bytes + frame.size() > max_ctrl_queue_size) {
                return false;
            }
            ctrl_queue_.push(move(frame));
        } else {
            if (!max_pending_bytes_.is_zero() &&
                (frame_size > max_pending_bytes_ || pending_bytes_ > max_pending_bytes_ - frame_size)) {
                return false;
            }
            pending_bytes_ += frame_size;
            write_queue_.push(move(frame));
        }
    }
    if (event_driven_ && ctx_ != nullptr) {
        schedule_flush();
    } else {
        write_cv_.notify_one();
    }
    return true;
}

void websocket_session::queue_close_frame(byte_vector frame) {
    {
        lock<mutex> lk(write_mutex_);
        pending_close_frame_ = move(frame);
    }
    if (event_driven_ && ctx_ != nullptr) {
        schedule_flush();
    } else {
        write_cv_.notify_one();
    }
}

void websocket_session::schedule_flush() {
    if (ctx_ == nullptr || flush_posted_.exchange(true)) {
        return;
    }
    shared_ptr<websocket_session> self;
    try {
        self = shared_from_this();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        flush_posted_ = false;
        return;
    }
    ctx_->post([self]() { self->flush_event_writes(); });
}

bool websocket_session::acquire_next_frame() {
    if (!current_frame_.empty()) {
        return true;
    }
    lock<mutex> lk(write_mutex_);
    if (!ctrl_queue_.empty()) {
        current_frame_ = move(ctrl_queue_.front());
        ctrl_queue_.pop();
        current_is_ctrl_ = true;
    } else {
        if (!write_queue_.empty()) {
            if (aborting_.load()) {
                while (!write_queue_.empty()) {
                    write_queue_.pop();
                }
                pending_bytes_ = byte_size{};
            } else {
                current_frame_ = move(write_queue_.front());
                write_queue_.pop();
                current_is_ctrl_ = false;
                current_offset_ = 0;
                return true;
            }
        }
        if (!pending_close_frame_.empty()) {
            current_frame_ = move(pending_close_frame_);
            current_is_ctrl_ = true;
        } else {
            return false;
        }
    }
    current_offset_ = 0;
    return true;
}

void websocket_session::finish_current_frame() {
    if (!current_is_ctrl_) {
        lock<mutex> lk(write_mutex_);
        const byte_size frame_size{current_frame_.size()};
        if (pending_bytes_ >= frame_size) {
            pending_bytes_ -= frame_size;
        } else {
            pending_bytes_ = byte_size{};
        }
    }
    current_frame_.clear();
    current_offset_ = 0;
    current_is_ctrl_ = false;
}

bool websocket_session::writes_drained() {
    if (!current_frame_.empty()) {
        return false;
    }
    lock<mutex> lk(write_mutex_);
    return ctrl_queue_.empty() && write_queue_.empty() && pending_close_frame_.empty();
}

void websocket_session::update_write_interest(const bool want_write) {
    if (!event_driven_ || ctx_ == nullptr || !socket_ || !socket_->is_open()) {
        return;
    }
    if (write_interest_ == want_write) {
        return;
    }
    write_interest_ = want_write;
    const auto fd = socket_->native_handle();
    ctx_->mod_fd(fd, want_write ? (epoll_event::in | epoll_event::out) : epoll_event::in);
}

void websocket_session::flush_event_writes() {
    if (!event_driven_ || !socket_ || !socket_->is_open()) {
        return;
    }
    flush_posted_ = false;

    bool failed = false;
    {
        lock<mutex> lk(send_mutex_);
        while (true) {
            if (!acquire_next_frame()) {
                break;
            }
            const size_t remaining = current_frame_.size() - current_offset_;
            const auto* data = reinterpret_cast<const char*>(current_frame_.data()) + current_offset_;
            ssize_t written = 0;
            try {
                written = socket_->send(memory_view<const char>(data, remaining));
            } catch (const exception& e) {
                if (last_error_would_block()) {
                    update_write_interest(true);
                    return;
                }
                NEFORCE_REPORT_EXCEPTION(e);
                failed = true;
                break;
            }
            if (written > 0) {
                current_offset_ += static_cast<size_t>(written);
                if (current_offset_ >= current_frame_.size()) {
                    finish_current_frame();
                }
            } else if (written == 0) {
                // Non-blocking SSL write or a full kernel buffer:
                // retry on EPOLLOUT without losing the current offset.
                update_write_interest(true);
                return;
            } else {
                failed = true;
                break;
            }
        }
        update_write_interest(false);
    }

    if (failed) {
        do_stop(websocket_status::abnormal_closure, "Send failed");
        return;
    }
    if (close_when_drained_.load() && writes_drained()) {
        auto status = websocket_status::normal_closure;
        string reason;
        {
            lock<mutex> lk(close_mutex_);
            status = close_status_;
            reason = close_reason_;
        }
        do_stop(status, reason);
    }
}

void websocket_session::write_loop() {
    shared_ptr<websocket_session> self;
    try {
        self = shared_from_this();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
    }
    static_cast<void>(self);
    try {
        while (true) {
            byte_vector frame;
            bool is_control = false;
            {
                unique_lock<mutex> lk(write_mutex_);
                write_cv_.wait(lk, [this] {
                    return !running_ || !ctrl_queue_.empty() || !write_queue_.empty() || !pending_close_frame_.empty();
                });
                if (!ctrl_queue_.empty()) {
                    frame = move(ctrl_queue_.front());
                    ctrl_queue_.pop();
                    is_control = true;
                } else {
                    if (!write_queue_.empty()) {
                        if (aborting_.load()) {
                            while (!write_queue_.empty()) {
                                write_queue_.pop();
                            }
                            pending_bytes_ = byte_size{};
                        } else {
                            frame = move(write_queue_.front());
                            write_queue_.pop();
                        }
                    }
                    if (frame.empty() && !pending_close_frame_.empty()) {
                        frame = move(pending_close_frame_);
                        is_control = true;
                    }
                    if (frame.empty()) {
                        break;
                    }
                }
            }

            socket_->send_all(memory_view<const char>(reinterpret_cast<const char*>(frame.data()), frame.size()));

            if (!is_control) {
                lock<mutex> lk(write_mutex_);
                const byte_size frame_size{frame.size()};
                if (pending_bytes_ >= frame_size) {
                    pending_bytes_ -= frame_size;
                } else {
                    pending_bytes_ = byte_size{};
                }
            }
        }
    } catch (const exception& e) {
        if (on_error_) {
            try {
                on_error_(e);
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception& re) {
                NEFORCE_REPORT_EXCEPTION(re);
            }
        }
        aborting_ = true;
        do_stop(websocket_status::abnormal_closure, "Send failed");
    }
}

void websocket_session::read_loop() {
    shared_ptr<websocket_session> self;
    try {
        self = shared_from_this();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
    }
    static_cast<void>(self);
    try {
        byte_t buffer[max_read_chunk_size.bytes()];
        while (running_) {
            const ssize_t received =
                    socket_->receive(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
            if (received <= 0) {
                break;
            }
            read_buffer_.insert(read_buffer_.end(), buffer, buffer + received);
            if (!process_read_buffer()) {
                break;
            }
        }
    } catch (const exception& e) {
        if (on_error_) {
            try {
                on_error_(e);
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception& re) {
                NEFORCE_REPORT_EXCEPTION(re);
            }
        }
    }
    do_stop(websocket_status::abnormal_closure, "Connection lost");
}

bool websocket_session::process_read_buffer() {
    while (running_ && !aborting_) {
        if (read_buffer_.size() < 2) {
            return true;
        }
        inner::ws_frame_header_info header;
        const auto error = inner::parse_frame_header(read_buffer_.data(), read_buffer_.size(), true,
                                                     deflate_config_.active, max_message_size_, header);
        if (error == inner::ws_frame_error::need_more_data) {
            return true;
        }
        if (error != inner::ws_frame_error::none) {
            fail_connection(error_to_status(error), error_message(error));
            return false;
        }

        const size_t total = header.header_length + static_cast<size_t>(header.payload_length);
        if (read_buffer_.size() < total) {
            return true;
        }

        string payload;
        const auto payload_length = static_cast<size_t>(header.payload_length);
        if (payload_length > 0) {
            payload.assign(reinterpret_cast<const char*>(read_buffer_.data() + header.header_length), payload_length);
            if (header.masked) {
                inner::apply_mask(reinterpret_cast<byte_t*>(payload.data()), payload_length,
                                  read_buffer_.data() + header.header_length - 4);
            }
        }
        read_buffer_.erase(read_buffer_.begin(), read_buffer_.begin() + static_cast<ptrdiff_t>(total));

        if (!dispatch(header, move(payload))) {
            return false;
        }
    }
    return false;
}

bool websocket_session::dispatch(const inner::ws_frame_header_info& header, string payload) {
    switch (header.opcode) {
        case websocket_opcode::ping: {
            if (!queue_frame(inner::encode_frame(websocket_opcode::pong, payload.view()), true)) {
                fail_connection(websocket_status::message_too_big, "Control queue overflow");
                return false;
            }
            return true;
        }
        case websocket_opcode::pong: {
            const int64_t now = now_ms().count();
            if (ping_pending_.load()) {
                if (now - ping_sent_ms_.load() <= heartbeat_timeout.count()) {
                    ping_pending_ = false;
                    last_pong_ms_ = now;
                }
            } else {
                last_pong_ms_ = now;
            }
            return true;
        }
        case websocket_opcode::close: {
            handle_close_frame(move(payload));
            return false;
        }
        case websocket_opcode::text:
        case websocket_opcode::binary:
        case websocket_opcode::continuation: {
            const auto outcome = assembler_->push(header, move(payload));
            if (outcome.error != inner::ws_frame_error::none) {
                fail_connection(error_to_status(outcome.error), error_message(outcome.error));
                return false;
            }
            if (outcome.complete) {
                deliver_message(outcome.data, outcome.opcode);
            }
            return true;
        }
        default:
            fail_connection(websocket_status::protocol_error, "Unknown opcode");
            return false;
    }
}

void websocket_session::deliver_message(const string& data, websocket_opcode opcode) {
    if (on_message_) {
        try {
            on_message_(data, opcode);
        } catch (const exception& e) {
            if (on_error_) {
                try {
                    on_error_(e);
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (const exception& re) {
                    NEFORCE_REPORT_EXCEPTION(re);
                }
            }
        }
    }
}

bool websocket_session::begin_close(websocket_status status, const string& reason) {
    if (closed_once_.test()) {
        return false;
    }
    bool expected = false;
    if (!closing_.compare_exchange_strong(expected, true)) {
        return false;
    }
    if (!inner::is_sendable_close_status(static_cast<uint16_t>(status))) {
        status = websocket_status::normal_closure;
    }
    string safe_reason = reason;
    if (safe_reason.size() > 123) {
        safe_reason = safe_reason.substr(0, 123);
    }
    if (!inner::is_valid_utf8(safe_reason.view())) {
        safe_reason.clear();
    }
    {
        lock<mutex> lk(close_mutex_);
        close_status_ = status;
        close_reason_ = safe_reason;
    }
    close_deadline_ms_ = milliseconds{now_ms() + close_handshake_timeout}.count();
    queue_close_frame(inner::encode_frame(websocket_opcode::close,
                                          inner::encode_close_payload(status, safe_reason.view()).view()));
    return true;
}

void websocket_session::send_raw_close(string payload) {
    queue_close_frame(inner::encode_frame(websocket_opcode::close, payload.view()));
}

void websocket_session::handle_close_frame(string payload) {
    const auto info = inner::parse_close_payload(payload.view());
    if (info.error == inner::ws_frame_error::protocol_error) {
        fail_connection(websocket_status::protocol_error, "Invalid close frame");
        return;
    }
    if (info.error == inner::ws_frame_error::invalid_utf8) {
        fail_connection(websocket_status::invalid_frame_payload_data, "Invalid close reason");
        return;
    }

    peer_close_received_ = true;
    assembler_->reset();
    const websocket_status status = info.has_status ? info.status : websocket_status::no_status_rcvd;
    const string reason = info.reason;

    bool expected = false;
    if (closing_.compare_exchange_strong(expected, true)) {
        {
            lock<mutex> lk(close_mutex_);
            close_status_ = status;
            close_reason_ = reason;
        }
        close_deadline_ms_ = milliseconds{now_ms() + close_handshake_timeout}.count();
        if (info.has_status) {
            send_raw_close(inner::encode_close_payload(info.status, string_view{}));
        } else {
            // RFC 6455 §5.5.1: echo an empty Close frame instead of fabricating a 1000 status code.
            send_raw_close(string{});
        }
    }

    close_when_drained_ = true;
    if (event_driven_) {
        schedule_flush();
    } else {
        do_stop(status, reason);
    }
}

void websocket_session::fail_connection(const websocket_status status, const string& reason) {
    aborting_ = true;
    assembler_->reset();
    begin_close(status, reason);
    close_when_drained_ = true;
    if (event_driven_) {
        schedule_flush();
    } else {
        do_stop(status, reason);
    }
}

void websocket_session::heartbeat_loop() {
    shared_ptr<websocket_session> self;
    try {
        self = shared_from_this();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }
    static_cast<void>(self);
    try {
        while (running_) {
            for (int i = 0; i < 10 && running_; ++i) {
                this_thread::sleep_for(milliseconds(heartbeat_tick / 10));
            }
            if (!running_) {
                break;
            }
            on_tick();
        }
    } catch (const exception& e1) {
        if (on_error_) {
            try {
                on_error_(e1);
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception& e2) {
                NEFORCE_REPORT_EXCEPTION(e2);
            }
        }
    }
}

void websocket_session::on_tick() {
    if (!running_ || closed_once_.test()) {
        return;
    }
    const int64_t now = now_ms().count();

    if (closing_) {
        if (now >= close_deadline_ms_.load()) {
            auto status = websocket_status::going_away;
            string reason = "Close handshake timeout";
            {
                lock<mutex> lk(close_mutex_);
                status = close_status_;
                reason = close_reason_;
            }
            do_stop(status, reason);
        }
        return;
    }

    if (ping_pending_.load()) {
        if (now - ping_sent_ms_.load() > heartbeat_timeout.count()) {
            begin_close(websocket_status::going_away, "Heartbeat timeout");
            close_when_drained_ = true;
            if (event_driven_) {
                schedule_flush();
            } else {
                do_stop(websocket_status::going_away, "Heartbeat timeout");
            }
        }
        return;
    }

    if (now - last_pong_ms_.load() >= heartbeat_interval.count()) {
        ping_pending_ = true;
        ping_sent_ms_ = now;
        if (!queue_frame(inner::encode_frame(websocket_opcode::ping, {}), true)) {
            begin_close(websocket_status::internal_error, "Control queue overflow");
        }
    }
}

void websocket_session::do_stop(websocket_status status, const string& reason, const bool notify_server) {
    if (closed_once_.test_and_set()) {
        return;
    }
    shared_ptr<websocket_session> self;
    try {
        self = shared_from_this();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
    }

    running_ = false;
    write_cv_.notify_all();

    if (event_driven_ && ctx_ != nullptr) {
        if (heartbeat_timer_id_ != 0) {
            ctx_->cancel_timer(heartbeat_timer_id_);
            heartbeat_timer_id_ = 0;
        }
        // Best-effort non-blocking flush of the queued Close frame.
        flush_event_writes();
        ctx_->remove_fd(socket_->native_handle());
    } else {
        try {
            static_cast<void>(socket_->set_send_timeout(milliseconds(2000)));
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception&) {
        }
        join_if_not_self(write_thread_);
    }

    if (socket_) {
#ifdef NEFORCE_PLATFORM_POSIX
        if (socket_->is_open()) {
            ::shutdown(socket_->native_handle(), SHUT_RDWR);
        }
#endif
        socket_->close();
    }

    if (!event_driven_) {
        join_if_not_self(read_thread_);
        join_if_not_self(heartbeat_thread_);
    }

    if (on_close_) {
        try {
            on_close_(status, reason);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
        }
    }

    if (notify_server && self) {
        lock<mutex> lk(close_mutex_);
        if (server_ != nullptr) {
            server_->retire_session(self);
        }
    }
}

websocket_session::websocket_session(unique_ptr<tcp_socket> sock, websocket_server* server) :
socket_(move(sock)),
server_(server),
assembler_(make_unique<inner::message_assembler>(max_message_size_)) {}

websocket_session::~websocket_session() {
    running_ = false;
    write_cv_.notify_all();
    if (ctx_ != nullptr && event_driven_ && socket_ && socket_->is_open()) {
        ctx_->remove_fd(socket_->native_handle());
    }
    if (socket_) {
        socket_->close();
    }
    join_if_not_self(read_thread_);
    join_if_not_self(write_thread_);
    join_if_not_self(heartbeat_thread_);
}

void websocket_session::start() {
    if (closed_once_.test()) {
        return;
    }
    if (running_.exchange(true)) {
        return;
    }
    last_pong_ms_ = now_ms().count();
    ping_sent_ms_ = 0;
    try {
        socket_->set_tcp_nodelay(true);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }
    assembler_->set_max_message_size(max_message_size_);

    if (event_driven_ && ctx_ != nullptr) {
        try {
            start_event_driven();
        } catch (const exception& e1) {
            if (on_error_) {
                try {
                    on_error_(e1);
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (const exception& e2) {
                    NEFORCE_REPORT_EXCEPTION(e2);
                }
            }
            do_stop(websocket_status::internal_error, "Failed to start session");
        }
    } else {
        try {
            socket_->set_nonblocking(false);
            // Start the writer before the reader:
            // the reader may immediately detect a protocol error and stop the session,
            // which must not race with writer startup.
            write_thread_.start(&websocket_session::write_loop, this);
            heartbeat_thread_.start(&websocket_session::heartbeat_loop, this);
            read_thread_.start(&websocket_session::read_loop, this);
        } catch (const exception& e1) {
            if (on_error_) {
                try {
                    on_error_(e1);
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (const exception& e2) {
                    NEFORCE_REPORT_EXCEPTION(e2);
                }
            }
            do_stop(websocket_status::internal_error, "Failed to start session");
        }
    }
}

void websocket_session::close(const websocket_status status, const string& reason) {
    if (!running_ || closed_once_.test()) {
        return;
    }
    if (!begin_close(status, reason)) {
        return;
    }
    if (event_driven_ || is_io_thread()) {
        // The reactor / read thread keeps processing the peer Close;
        // the heartbeat tick enforces the handshake deadline.
        return;
    }

    const milliseconds deadline = now_ms() + close_handshake_timeout;
    while (!closed_once_.test() && running_ && now_ms() < deadline) {
        this_thread::sleep_for(milliseconds(10));
    }
    if (!closed_once_.test()) {
        do_stop(status, reason);
    }
}

void websocket_session::stop() {
    if (closed_once_.test()) {
        return;
    }
    begin_close(websocket_status::going_away, "Session stopped");
    close_when_drained_ = true;
    // Synchronous teardown: do_stop() performs a best-effort non-blocking flush of the queued Close frame.
    // Required for a safe websocket_server shutdown,
    // after which no session may still reference the server.
    do_stop(websocket_status::going_away, "Session stopped");
}

void websocket_session::set_max_message_size(const byte_size bytes) {
    if (bytes.is_zero()) {
        return;
    }
    max_message_size_ = bytes;
    assembler_->set_max_message_size(bytes);
}

byte_size websocket_session::max_message_size() const noexcept { return max_message_size_; }

void websocket_session::set_max_pending_bytes(const byte_size bytes) noexcept { max_pending_bytes_ = bytes; }

bool websocket_session::send(const string& data, const websocket_opcode opcode) {
    if (!running_ || closing_ || closed_once_.test()) {
        return false;
    }
    if (opcode != websocket_opcode::text && opcode != websocket_opcode::binary) {
        return false;
    }

#ifdef NEFORCE_SUPPORT_ZLIB
    if (deflate_compressor_) {
        string compressed;
        if (deflate_compressor_->process(data.view(), true, byte_size{}, compressed) == websocket_deflate::result::ok) {
            if (!queue_frame(inner::encode_frame(opcode, compressed.view(), true, true))) {
                if (!closing_ && !closed_once_.test()) {
                    fail_connection(websocket_status::message_too_big, "Send queue limit exceeded");
                }
                return false;
            }
            return true;
        }
        // Fall back to an uncompressed frame (RSV1=0 is always valid).
        deflate_compressor_->reset_context();
    }
#endif

    if (!queue_frame(inner::encode_frame(opcode, data.view()))) {
        if (!closing_ && !closed_once_.test()) {
            fail_connection(websocket_status::message_too_big, "Send queue limit exceeded");
        }
        return false;
    }
    return true;
}

bool websocket_session::send_binary(const string& data) { return send(data, websocket_opcode::binary); }

bool websocket_session::is_open() const noexcept { return running_ && !closing_ && socket_->is_open(); }

bool websocket_session::is_closing() const noexcept { return closing_; }

void websocket_session::set_message_handler(message_handler handler) { on_message_ = move(handler); }

void websocket_session::set_close_handler(close_handler handler) { on_close_ = move(handler); }

void websocket_session::set_error_handler(error_handler handler) { on_error_ = move(handler); }

byte_size websocket_session::max_pending_bytes() const noexcept { return max_pending_bytes_; }

void websocket_session::set_deflate_config(const websocket_deflate::config& cfg) {
    deflate_config_ = cfg;
#ifdef NEFORCE_SUPPORT_ZLIB
    if (cfg.active) {
        deflate_compressor_ =
                make_unique<websocket_deflate>(true, cfg.server_max_window_bits, cfg.server_no_context_takeover);
        deflate_decompressor_ =
                make_unique<websocket_deflate>(false, cfg.client_max_window_bits, cfg.client_no_context_takeover);
        assembler_->set_decompressor(deflate_decompressor_.get());
    }
#else
    static_cast<void>(cfg);
#endif
}

const websocket_deflate::config& websocket_session::deflate_config() const noexcept { return deflate_config_; }

bool websocket_session::has_deflate_config() const noexcept { return deflate_config_.active; }

void websocket_session::set_subprotocol(string protocol) { subprotocol_ = move(protocol); }

const string& websocket_session::subprotocol() const noexcept { return subprotocol_; }

void websocket_session::set_reactor(reactor& ctx) noexcept {
    ctx_ = &ctx;
    event_driven_ = true;
}

tcp_socket& websocket_session::socket() noexcept { return *socket_; }

const tcp_socket& websocket_session::socket() const noexcept { return *socket_; }

ssl_socket* websocket_session::ssl_socket_ptr() noexcept { return dynamic_cast<ssl_socket*>(socket_.get()); }

const ssl_socket* websocket_session::ssl_socket_ptr() const noexcept {
    return dynamic_cast<const ssl_socket*>(socket_.get());
}

void websocket_session::start_event_driven() {
    socket_->set_nonblocking(true);
#ifdef SO_NOSIGPIPE
    {
        const int enabled = 1;
        static_cast<void>(::setsockopt(socket_->native_handle(), SOL_SOCKET, SO_NOSIGPIPE, &enabled,
                                       static_cast<int>(sizeof(enabled))));
    }
#endif
    const auto fd = socket_->native_handle();

    auto self = shared_from_this();
    ctx_->add_fd(fd, epoll_event::in, [self](native_socket_type f, epoll_event ev, error_code ec) {
        if ((ev & epoll_event::in) != epoll_event::none) {
            self->on_readable(f, ev, ec);
        }
        if ((ev & epoll_event::out) != epoll_event::none) {
            self->on_writable(f, ev, ec);
        }
    });

    if (!write_queue_.empty() || !ctrl_queue_.empty() || !pending_close_frame_.empty()) {
        schedule_flush();
    }

    heartbeat_timer_id_ = ctx_->schedule_timer(heartbeat_tick.count(), [self]() { self->on_heartbeat_timer(); });
}

void websocket_session::on_readable(native_socket_type /*fd*/, epoll_event /*events*/, error_code /*ec*/) {
    lock<mutex> lk(event_mutex_);
    if (!running_ || aborting_) {
        return;
    }

    byte_t buffer[max_read_chunk_size.bytes()];
    while (running_ && !aborting_) {
        ssize_t received = 0;
        try {
            received = socket_->receive(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            do_stop(websocket_status::abnormal_closure, "Receive failed");
            return;
        }
        if (received > 0) {
            read_buffer_.insert(read_buffer_.end(), buffer, buffer + received);
            continue;
        }
        if (received == 0 && peer_has_closed(*socket_)) {
            do_stop(websocket_status::abnormal_closure, "Connection lost");
            return;
        }
        break;
    }

    static_cast<void>(process_read_buffer());
}

void websocket_session::on_writable(native_socket_type /*fd*/, epoll_event /*events*/, error_code /*ec*/) {
    flush_event_writes();
}

void websocket_session::on_heartbeat_timer() {
    heartbeat_timer_id_ = 0;
    if (!running_) {
        return;
    }
    on_tick();
    if (!running_ || closed_once_.test()) {
        return;
    }
    auto self = shared_from_this();
    heartbeat_timer_id_ = ctx_->schedule_timer(heartbeat_tick.count(), [self]() { self->on_heartbeat_timer(); });
}

bool websocket_session::is_io_thread() const {
    const auto current = this_thread::id();
    if (read_thread_.joinable() && read_thread_.get_id() == current) {
        return true;
    }
    if (write_thread_.joinable() && write_thread_.get_id() == current) {
        return true;
    }
    return heartbeat_thread_.joinable() && heartbeat_thread_.get_id() == current;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
