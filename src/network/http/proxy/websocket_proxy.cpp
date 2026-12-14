#include <NeForce/network/http/proxy/websocket_proxy.hpp>
#include "reverse_proxy_internal.hpp"
#include <NeForce/core/file/path.hpp>
#include <NeForce/network/http/websocket/websocket_client.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr auto max_handshake_head_size = 64_KB;

    struct handshake_field {
        string name;
        string value;
    };

    struct parsed_handshake {
        int status{0};
        vector<handshake_field> fields;
    };

    NEFORCE_NODISCARD bool ascii_iequals(const string_view lhs, const string_view rhs) noexcept {
        return lhs.compare_ignore_case(rhs) == 0;
    }

    NEFORCE_NODISCARD bool is_token_char(const char c) noexcept {
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
            return true;
        }
        switch (c) {
            case '!':
            case '#':
            case '$':
            case '%':
            case '&':
            case '\'':
            case '*':
            case '+':
            case '-':
            case '.':
            case '^':
            case '_':
            case '`':
            case '|':
            case '~':
                return true;
            default:
                return false;
        }
    }

    NEFORCE_NODISCARD bool is_valid_header_name(const string_view name) noexcept {
        if (name.empty()) {
            return false;
        }
        for (const char c: name) {
            if (!is_token_char(c)) {
                return false;
            }
        }
        return true;
    }

    NEFORCE_NODISCARD bool contains_unsafe_value(const string_view value) noexcept {
        for (const char c: value) {
            const auto byte = static_cast<unsigned char>(c);
            if (byte == '\t') {
                continue;
            }
            if (byte < 0x20 || byte == 0x7F) {
                return true;
            }
        }
        return false;
    }

    NEFORCE_NODISCARD bool header_contains_token(const string_view value, const string_view token) noexcept {
        size_t pos = 0;
        while (pos <= value.size()) {
            const size_t comma = value.find(',', pos);
            const size_t end = comma == string_view::npos ? value.size() : comma;
            if (ascii_iequals(value.view(pos, end - pos).trim(), token)) {
                return true;
            }
            if (comma == string_view::npos) {
                break;
            }
            pos = comma + 1;
        }
        return false;
    }

    NEFORCE_NODISCARD string backend_authority(const websocket_proxy_backend& backend) {
        string host = backend.host;
        if (host.find(':') != string::npos && !host.starts_with("[")) {
            host = "[" + host + "]";
        }
        const bool default_port =
                (backend.scheme == "wss" && backend.port == 443) || (backend.scheme == "ws" && backend.port == 80);
        if (!default_port) {
            host += ":";
            host += to_string(backend.port.value());
        }
        return host;
    }

    NEFORCE_NODISCARD string backend_origin(const websocket_proxy_backend& backend) {
        return (backend.scheme == "wss" ? string("https://") : string("http://")) + backend_authority(backend);
    }

    void write_raw_error(tcp_socket& socket, const http_status status, const string_view message) {
        string response = "HTTP/1.1 ";
        response += to_string(static_cast<uint16_t>(status));
        response += " ";
        response += http_status_message(status);
        response += "\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: ";
        response += to_string(message.size());
        response += "\r\nConnection: close\r\n\r\n";
        response += message;
        try {
            socket.send_all(memory_view<const char>(response.data(), response.size()));
            socket.shutdown_send();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception&) {
            // ignore
        }
    }

    NEFORCE_NODISCARD bool write_all(tcp_socket& socket, const string_view data, const milliseconds timeout) {
        const auto deadline = steady_clock::now() + timeout;
        size_t offset = 0;
        while (offset < data.size()) {
            const auto now = steady_clock::now();
            if (now >= deadline) {
                return false;
            }
            ssize_t written = 0;
            try {
                const auto bytes = memory_view<const char>(data.data() + offset, data.size() - offset);
                if (socket.is_ssl()) {
                    written = socket.send(bytes);
                } else {
                    written = socket.send(bytes, time_cast<milliseconds>(deadline - now) + milliseconds(1));
                }
            } catch (...) {
                return false;
            }
            if (written <= 0) {
                return false;
            }
            offset += static_cast<size_t>(written);
        }
        return true;
    }

    // A readable socket after a zero-byte receive means the peer closed; a timeout
    // leaves the socket non-readable.
    NEFORCE_NODISCARD bool socket_readable(tcp_socket& socket) noexcept {
        const auto fd = socket.native_handle();
        ::fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(fd, &read_fds);
        ::timeval timeout{};
        timeout.tv_sec = 0;
        timeout.tv_usec = 0;
#ifdef NEFORCE_PLATFORM_WINDOWS
        return ::select(0, &read_fds, nullptr, nullptr, &timeout) > 0;
#else
        return ::select(fd + 1, &read_fds, nullptr, nullptr, &timeout) > 0;
#endif
    }

    NEFORCE_NODISCARD bool read_until_header_end(tcp_socket& socket, string& buffer, size_t& header_end,
                                                 const steady_clock::time_point deadline) {
        vector<char> temp(4096);
        for (;;) {
            header_end = buffer.find("\r\n\r\n");
            if (header_end != string::npos) {
                return true;
            }
            if (buffer.size() > max_handshake_head_size.bytes()) {
                return false;
            }
            ssize_t received = 0;
            try {
                const auto now = steady_clock::now();
                if (now >= deadline ||
                    (!socket.is_ssl() &&
                     !socket.set_receive_timeout(time_cast<milliseconds>(deadline - now) + milliseconds(1)))) {
                    return false;
                }
                received = socket.receive(memory_view<char>(temp.data(), temp.size()));
            } catch (...) {
                return false;
            }
            if (received <= 0) {
                return false;
            }
            buffer.append(temp.data(), static_cast<size_t>(received));
        }
    }

    NEFORCE_NODISCARD bool parse_handshake_head(const string_view head, parsed_handshake& parsed) {
        parsed = parsed_handshake{};
        const size_t status_end = head.find("\r\n");
        if (status_end == string_view::npos) {
            return false;
        }
        const string_view status_line = head.head(status_end);
        if (!status_line.starts_with("HTTP/")) {
            return false;
        }
        const size_t first_space = status_line.find(' ');
        if (first_space == string_view::npos || first_space + 4 > status_line.size()) {
            return false;
        }
        const string_view code_text = status_line.view(first_space + 1, 3);
        int status = 0;
        for (const char c: code_text) {
            if (c < '0' || c > '9') {
                return false;
            }
            status = status * 10 + (c - '0');
        }
        parsed.status = status;

        size_t pos = status_end + 2;
        while (pos < head.size()) {
            const size_t line_end = head.find("\r\n", pos);
            if (line_end == string_view::npos) {
                return false;
            }
            const string_view line = head.view(pos, line_end - pos);
            pos = line_end + 2;
            if (line.empty()) {
                continue;
            }
            const size_t colon = line.find(':');
            if (colon == string_view::npos) {
                return false;
            }
            const string_view name = line.head(colon).trim();
            if (!is_valid_header_name(name)) {
                return false;
            }
            parsed.fields.push_back(handshake_field{name, line.tail(colon + 1).trim()});
        }
        return true;
    }

    NEFORCE_NODISCARD const string* find_field(const parsed_handshake& parsed, const string_view name) {
        for (const auto& field: parsed.fields) {
            if (ascii_iequals(field.name.view(), name)) {
                return &field.value;
            }
        }
        return nullptr;
    }

    NEFORCE_NODISCARD bool is_skipped_handshake_header(const string_view name) noexcept {
        if (inner::is_hop_by_hop_header(name)) {
            return true;
        }
        return ascii_iequals(name, "host") || ascii_iequals(name, "content-length") || ascii_iequals(name, "expect") ||
               ascii_iequals(name, "sec-websocket-key") || ascii_iequals(name, "sec-websocket-version") ||
               ascii_iequals(name, "origin") || ascii_iequals(name, "x-forwarded-for") ||
               ascii_iequals(name, "x-forwarded-proto") || ascii_iequals(name, "x-forwarded-host");
    }

    NEFORCE_NODISCARD bool validate_upgrade_request(const http_request& request) {
        if (!request.method.is_get() || request.version != "HTTP/1.1") {
            return false;
        }
        if (request.header("Host").empty()) {
            return false;
        }
        if (!header_contains_token(request.header("Upgrade"), "websocket")) {
            return false;
        }
        if (!header_contains_token(request.header("Connection"), "upgrade")) {
            return false;
        }
        if (request.header("Sec-WebSocket-Key").empty()) {
            return false;
        }
        return request.header("Sec-WebSocket-Version") == "13";
    }

    NEFORCE_NODISCARD bool match_path_prefix(const string_view path, const string_view prefix, string_view& stripped) {
        if (prefix.empty()) {
            stripped = path;
            return true;
        }
        if (!path.starts_with(prefix)) {
            return false;
        }
        if (path.size() == prefix.size()) {
            stripped = "/";
            return true;
        }
        if (!prefix.ends_with("/") && path[prefix.size()] != '/') {
            return false;
        }
        stripped = path.tail(prefix.size());
        if (stripped.empty()) {
            stripped = "/";
        }
        return true;
    }

    NEFORCE_NODISCARD string build_backend_handshake(const http_request& request, const websocket_proxy_config& config,
                                                     const string& target, const string& key,
                                                     const bool client_secure) {
        const string_view inbound_host = request.header("Host");
        string head;
        head.reserve(512);
        head += "GET ";
        head += target;
        head += " HTTP/1.1\r\nHost: ";
        head += config.passthrough_host_header && !inbound_host.empty() ? string(inbound_host)
                                                                        : backend_authority(config.backend);
        head += "\r\n";

        for (const auto& header: request.headers) {
            if (is_skipped_handshake_header(header.first.view())) {
                continue;
            }
            if (!is_valid_header_name(header.first.view()) || contains_unsafe_value(header.second.view())) {
                continue;
            }
            head += header.first;
            head += ": ";
            head += header.second;
            head += "\r\n";
        }

        const string_view origin = request.header("Origin");
        if (!config.origin_override.empty()) {
            head += "Origin: ";
            head += config.origin_override;
            head += "\r\n";
        } else if (config.rewrite_origin) {
            head += "Origin: ";
            head += backend_origin(config.backend);
            head += "\r\n";
        } else if (!origin.empty()) {
            head += "Origin: ";
            head += origin;
            head += "\r\n";
        }

        if (config.append_forwarded_headers) {
            if (!request.remote_address.empty()) {
                head += "X-Forwarded-For: ";
                head += request.remote_address;
                head += "\r\n";
            }
            head += client_secure ? "X-Forwarded-Proto: https\r\n" : "X-Forwarded-Proto: http\r\n";
            if (!inbound_host.empty()) {
                head += "X-Forwarded-Host: ";
                head += inbound_host;
                head += "\r\n";
            }
        }

        head += "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ";
        head += key;
        head += "\r\nSec-WebSocket-Version: 13\r\n\r\n";
        return head;
    }

    NEFORCE_NODISCARD string build_client_upgrade_response(const parsed_handshake& parsed) {
        string response = "HTTP/1.1 101 Switching Protocols\r\n";
        for (const auto& field: parsed.fields) {
            const string_view name = field.name.view();
            if (ascii_iequals(name, "connection") || ascii_iequals(name, "upgrade") ||
                ascii_iequals(name, "content-length") || ascii_iequals(name, "transfer-encoding") ||
                ascii_iequals(name, "keep-alive") || ascii_iequals(name, "proxy-connection") ||
                ascii_iequals(name, "proxy-authenticate") || ascii_iequals(name, "proxy-authorization") ||
                ascii_iequals(name, "te") || ascii_iequals(name, "trailer")) {
                continue;
            }
            response += field.name;
            response += ": ";
            response += field.value;
            response += "\r\n";
        }
        response += "Upgrade: websocket\r\nConnection: Upgrade\r\n\r\n";
        return response;
    }

    constexpr auto default_buffer = 16_KB;

    struct ws_relay_state : enable_shared_from_this<ws_relay_state> {
        unique_ptr<tcp_socket> client;
        unique_ptr<tcp_socket> backend;
        byte_size buffer_size{default_buffer};
        milliseconds idle_timeout{60000};
        milliseconds send_timeout{30000};
        atomic<int> remaining{2};
        atomic<bool> aborted{false};
        mutex close_mutex;

        void abort() noexcept {
            if (aborted.exchange(true)) {
                return;
            }
            lock<mutex> lk(close_mutex);
            if (client) {
                client->shutdown_both();
            }
            if (backend) {
                backend->shutdown_both();
            }
        }

        void leave() noexcept {
            if (remaining.fetch_sub(1) != 1) {
                return;
            }
            lock<mutex> lk(close_mutex);
            client.reset();
            backend.reset();
        }
    };

    void relay_direction(const shared_ptr<ws_relay_state>& state, const bool client_to_backend, string initial) {
        tcp_socket* const source = client_to_backend ? state->client.get() : state->backend.get();
        tcp_socket* const sink = client_to_backend ? state->backend.get() : state->client.get();
        if (source == nullptr || sink == nullptr) {
            state->leave();
            return;
        }

        if (!initial.empty() && !write_all(*sink, initial.view(), state->send_timeout)) {
            state->abort();
            state->leave();
            return;
        }

        vector<char> buffer(state->buffer_size.is_zero() ? default_buffer.bytes() : state->buffer_size.bytes());
        while (!state->aborted.load(memory_order_relaxed)) {
            ssize_t received = 0;
            try {
                received = source->receive(memory_view<char>(buffer.data(), buffer.size()));
            } catch (...) {
                state->abort();
                break;
            }
            if (received > 0) {
                if (!write_all(*sink, string_view(buffer.data(), static_cast<size_t>(received)), state->send_timeout)) {
                    state->abort();
                    break;
                }
                continue;
            }
            if (received < 0) {
                state->abort();
                break;
            }
            if (!socket_readable(*source)) {
                // No bytes and no readability: the idle timeout expired.
                state->abort();
                break;
            }
            // Readable after a zero-byte receive: either EOF or data that raced in.
            try {
                received = source->receive(buffer.view());
            } catch (...) {
                state->abort();
                break;
            }
            if (received > 0) {
                if (!write_all(*sink, string_view(buffer.data(), static_cast<size_t>(received)), state->send_timeout)) {
                    state->abort();
                    break;
                }
                continue;
            }
            // Peer half-closed: propagate the half-close and let the other direction finish.
            try {
                sink->shutdown_send();
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // ignore
            }
            break;
        }
        state->leave();
    }

    void forward_backend_rejection(tcp_socket& backend, tcp_socket& client, const string& initial,
                                   const milliseconds timeout) {
        static_cast<void>(write_all(client, initial.view(), timeout));
        vector<char> buffer(4096);
        for (;;) {
            ssize_t received = 0;
            try {
                received = backend.receive(buffer.view());
            } catch (...) {
                break;
            }
            if (received <= 0) {
                break;
            }
            if (!write_all(client, string_view(buffer.data(), static_cast<size_t>(received)), timeout)) {
                break;
            }
        }
        try {
            client.shutdown_send();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
    }

    NEFORCE_NODISCARD unique_ptr<tcp_socket> connect_backend(const websocket_proxy_config& config,
                                                             const ip_address& endpoint,
                                                             steady_clock::time_point& deadline) {
        if (config.backend.scheme == "wss") {
            auto secure = make_unique<ssl_socket>();
            secure->open(endpoint.is_ipv6() ? ip_family::inet6 : ip_family::inet4);
            if (!secure->connect(endpoint, config.connect_timeout)) {
                return nullptr;
            }
            ssl_context context(ssl_method::tls_client);
            context.set_verify_mode(config.verify_backend_ssl ? ssl_verify::peer : ssl_verify::none);
            if (config.verify_backend_ssl && (!config.ca_file.empty() || !config.ca_path.empty())) {
                if (!context.load_verify_locations(config.ca_file, config.ca_path)) {
                    return nullptr;
                }
            }
            deadline = steady_clock::now() + config.handshake_timeout;
            secure->init_client_ssl(context, config.backend.host, nullptr, config.handshake_timeout);
            if (!secure->set_nonblocking(true)) {
                return nullptr;
            }
            secure->get_ssl_stream().set_io_deadline(deadline);
            return secure;
        }

        auto plain = make_unique<tcp_socket>();
        plain->open(endpoint.is_ipv6() ? ip_family::inet6 : ip_family::inet4);
        if (!plain->connect(endpoint, config.connect_timeout)) {
            return nullptr;
        }
        deadline = steady_clock::now() + config.handshake_timeout;
        return plain;
    }
} // namespace


websocket_proxy::websocket_proxy(websocket_proxy_config config) :
config_(move(config)) {}

const websocket_proxy_config& websocket_proxy::config() const noexcept { return config_; }

bool websocket_proxy::is_target_allowed(const string_view host_header) const {
    if (config_.allowed_targets.empty()) {
        return true;
    }
    if (host_header.empty()) {
        return false;
    }

    string_view host = host_header;
    if (host.starts_with("[")) {
        const size_t closing = host.find(']');
        if (closing != string_view::npos) {
            host = host.view(1, closing - 1);
        }
    } else {
        const size_t colon = host.rfind(':');
        if (colon != string_view::npos) {
            host = host.head(colon);
        }
    }

    for (const auto& target: config_.allowed_targets) {
        if (target.empty()) {
            continue;
        }
        if (host_header.compare_ignore_case(target.view()) == 0 || host.compare_ignore_case(target.view()) == 0) {
            return true;
        }
    }
    return false;
}

bool websocket_proxy::handle_upgrade(http_request& request, tcp_socket* client_socket) const {
    if (client_socket == nullptr) {
        return false;
    }

    string_view stripped_path;
    if (!match_path_prefix(request.path.view(), config_.path_prefix.view(), stripped_path)) {
        return false;
    }
    if (!validate_upgrade_request(request)) {
        return false;
    }

    unique_ptr<tcp_socket> client(client_socket);
    if (!is_target_allowed(request.header("Host"))) {
        write_raw_error(*client, http_status::forbidden, "WebSocket target is not allowed");
        return true;
    }

    const auto target = inner::build_origin_form_target(stripped_path, request.query.view());
    if (!target) {
        write_raw_error(*client, http_status::bad_request, "Invalid WebSocket request target");
        return true;
    }

    const auto endpoint = inner::resolve_backend_endpoint(config_.backend.host, config_.backend.port);
    if (!endpoint) {
        write_raw_error(*client, http_status::bad_gateway, "WebSocket backend resolution failed");
        return true;
    }

    unique_ptr<tcp_socket> backend;
    steady_clock::time_point deadline;
    try {
        backend = connect_backend(config_, *endpoint, deadline);
    } catch (...) {
        write_raw_error(*client, http_status::bad_gateway, "WebSocket backend connection failed");
        return true;
    }
    if (!backend) {
        write_raw_error(*client, http_status::bad_gateway, "WebSocket backend connection failed");
        return true;
    }

    const string key(request.header("Sec-WebSocket-Key"));
    const string handshake = build_backend_handshake(request, config_, *target, key, client->is_ssl());
    const auto write_budget = time_cast<milliseconds>(deadline - steady_clock::now());
    if (write_budget <= milliseconds(0) || !write_all(*backend, handshake.view(), write_budget)) {
        write_raw_error(*client, http_status::bad_gateway, "WebSocket handshake write failed");
        return true;
    }

    string backend_buffer;
    size_t header_end = 0;
    if (!read_until_header_end(*backend, backend_buffer, header_end, deadline)) {
        write_raw_error(*client, http_status::bad_gateway, "WebSocket handshake response failed");
        return true;
    }

    parsed_handshake parsed;
    if (!parse_handshake_head(backend_buffer.view(0, header_end + 4), parsed)) {
        write_raw_error(*client, http_status::bad_gateway, "WebSocket handshake response is malformed");
        return true;
    }

    if (parsed.status != 101) {
        forward_backend_rejection(*backend, *client, backend_buffer, config_.handshake_timeout);
        return true;
    }

    const string* accept = find_field(parsed, "sec-websocket-accept");
    const string* upgrade = find_field(parsed, "upgrade");
    const string* connection = find_field(parsed, "connection");
    if (accept == nullptr || *accept != compute_websocket_accept(key.view()) || upgrade == nullptr ||
        !header_contains_token(upgrade->view(), "websocket") || connection == nullptr ||
        !header_contains_token(connection->view(), "upgrade")) {
        write_raw_error(*client, http_status::bad_gateway, "WebSocket handshake validation failed");
        return true;
    }

    if (auto* secure = dynamic_cast<ssl_socket*>(backend.get())) {
        secure->get_ssl_stream().set_io_deadline(none);
        if (!secure->set_nonblocking(false)) {
            write_raw_error(*client, http_status::bad_gateway, "WebSocket backend socket setup failed");
            return true;
        }
    }

    const string response = build_client_upgrade_response(parsed);
    if (!write_all(*client, response.view(), config_.handshake_timeout)) {
        return true;
    }

    auto state = make_shared<ws_relay_state>();
    state->buffer_size = config_.relay_buffer_size;
    state->idle_timeout = config_.idle_timeout;
    state->send_timeout = config_.send_timeout;
    state->client = move(client);
    state->backend = move(backend);

    try {
        state->client->set_receive_timeout(config_.idle_timeout);
        state->client->set_send_timeout(config_.send_timeout);
        state->backend->set_receive_timeout(config_.idle_timeout);
        state->backend->set_send_timeout(config_.send_timeout);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }

    string initial_backend_bytes;
    if (backend_buffer.size() > header_end + 4) {
        initial_backend_bytes = string(backend_buffer.view(header_end + 4));
    }

    thread upstream([state]() { relay_direction(state, true, string{}); });
    thread downstream([state, initial_backend_bytes = move(initial_backend_bytes)]() mutable {
        relay_direction(state, false, move(initial_backend_bytes));
    });
    upstream.detach();
    downstream.detach();
    return true;
}

void websocket_proxy::install(http_server& server) const {
    server.set_upgrade_handler(
            "websocket", [this](http_request& request, tcp_socket* socket) { return handle_upgrade(request, socket); });
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
