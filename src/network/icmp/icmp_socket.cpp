#include <NeForce/core/async/coroutine/pool.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/network/icmp/icmp_socket.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <winsock2.h>
#    include <iphlpapi.h>
#    include <icmpapi.h>
#else
#    include <sys/select.h>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_ICMP__

namespace {
    constexpr size_t max_icmp_payload = 65507;
    constexpr size_t max_receive_buffer = 65536;
    constexpr size_t async_packet_batch = 32;
    constexpr milliseconds async_sleep_slice{10};

    NEFORCE_NODISCARD uint32_t next_probe_token() noexcept {
        static atomic<uint32_t> counter{1};
        return counter.fetch_add(1, memory_order_relaxed);
    }

    NEFORCE_NODISCARD bool same_ipv4(const ip_address& lhs, const ip_address& rhs) noexcept {
        if (!lhs.is_valid() || !rhs.is_valid() || !lhs.is_ipv4() || !rhs.is_ipv4()) {
            return false;
        }
        const auto* left = reinterpret_cast<const ::sockaddr_in*>(lhs.data());
        const auto* right = reinterpret_cast<const ::sockaddr_in*>(rhs.data());
        return left->sin_addr.s_addr == right->sin_addr.s_addr;
    }

    NEFORCE_NODISCARD bool ipv4_bytes_equal(const byte_t* bytes, const ip_address& address) noexcept {
        if (!address.is_valid() || !address.is_ipv4()) {
            return false;
        }
        const auto* expected = reinterpret_cast<const ::sockaddr_in*>(address.data());
        return memory_compare(bytes, &expected->sin_addr, 4) == 0;
    }

    NEFORCE_NODISCARD bool embedded_echo_matches(const memory_view<const byte_t> original, const ip_address& target,
                                                 const uint16_t identifier, const uint16_t sequence) noexcept {
        if (original.size() < 20 + 8) {
            return false;
        }
        const uint8_t version_ihl = original[0];
        if ((version_ihl >> 4U) != 4) {
            return false;
        }
        const size_t header_length = static_cast<size_t>(version_ihl & 0x0FU) * 4;
        if (header_length < 20 || header_length + 8 > original.size()) {
            return false;
        }
        const uint16_t total_length = endian::read_be16(original.data() + 2);
        if (total_length < header_length + 8) {
            return false;
        }
        const uint16_t flags_fragment = endian::read_be16(original.data() + 6);
        if ((flags_fragment & 0x1FFFU) != 0 || (flags_fragment & 0x2000U) != 0) {
            return false;
        }
        if (original[9] != 1 || !ipv4_bytes_equal(original.data() + 16, target)) {
            return false;
        }
        const byte_t* inner = original.data() + header_length;
        if (inner[0] != static_cast<byte_t>(icmp_type::echo_request) || inner[1] != 0) {
            return false;
        }
        return endian::read_be16(inner + 4) == identifier && endian::read_be16(inner + 6) == sequence;
    }

    NEFORCE_NODISCARD bool matches_response(const icmp_packet& packet, const ip_address& target,
                                            const uint16_t identifier, const uint16_t sequence,
                                            const bool allow_errors) noexcept {
        if (!packet.valid_ip_checksum || !packet.message.is_valid()) {
            return false;
        }
        const auto type = packet.message.type();
        if (type == icmp_type::echo_reply) {
            const auto echo = packet.message.echo();
            return echo.has_value() && same_ipv4(packet.source, target) && echo->identifier == identifier &&
                   echo->sequence == sequence;
        }
        if (!allow_errors) {
            return false;
        }
        if (type != icmp_type::time_exceeded && type != icmp_type::destination_unreachable &&
            type != icmp_type::parameter_problem) {
            return false;
        }
        return embedded_echo_matches(packet.message.original_datagram(), target, identifier, sequence);
    }

    NEFORCE_NODISCARD byte_vector make_payload(const ping_options& options) {
        if (options.payload.size() > max_icmp_payload) {
            NEFORCE_THROW_EXCEPTION(value_exception("ICMP payload is too large"));
        }
        if (!options.payload.empty()) {
            return options.payload;
        }
        if (options.payload_size > max_icmp_payload) {
            NEFORCE_THROW_EXCEPTION(value_exception("ICMP payload is too large"));
        }
        byte_vector payload(options.payload_size);
        for (size_t index = 0; index < payload.size(); ++index) {
            payload[index] = static_cast<byte_t>(index & 0xFFU);
        }
        return payload;
    }

    NEFORCE_NODISCARD byte_vector make_payload(const traceroute_options& options) {
        if (options.payload.size() > max_icmp_payload) {
            NEFORCE_THROW_EXCEPTION(value_exception("ICMP payload is too large"));
        }
        if (!options.payload.empty()) {
            return options.payload;
        }
        if (options.payload_size > max_icmp_payload) {
            NEFORCE_THROW_EXCEPTION(value_exception("ICMP payload is too large"));
        }
        byte_vector payload(options.payload_size);
        for (size_t index = 0; index < payload.size(); ++index) {
            payload[index] = static_cast<byte_t>(index & 0xFFU);
        }
        return payload;
    }

    void fill_error(icmp_error& error, const icmp_packet& packet) {
        error.type = packet.message.type();
        error.code = packet.message.code();
        error.sender = packet.source;
        switch (error.type) {
            case icmp_type::destination_unreachable:
                error.message = "destination unreachable";
                break;
            case icmp_type::time_exceeded:
                error.message = error.code == static_cast<uint8_t>(time_exceeded_code::reassembly_timeout)
                                        ? "fragment reassembly time exceeded"
                                        : "time to live exceeded";
                break;
            case icmp_type::parameter_problem:
                error.message = "parameter problem";
                break;
            default:
                error.message = "ICMP error";
                break;
        }
    }

    NEFORCE_NODISCARD ping_result timeout_result(const ip_address& destination, const uint16_t sequence,
                                                 const milliseconds timeout) {
        ping_result result;
        result.destination = destination;
        result.sequence = sequence;
        result.rtt = timeout;
        result.status = icmp_status::timeout;
        return result;
    }

    NEFORCE_NODISCARD ping_result make_ping_result(const ip_address& destination, const uint16_t sequence,
                                                   const icmp_packet& packet, const milliseconds rtt) {
        ping_result result;
        result.destination = destination;
        result.responder = packet.source;
        result.rtt = rtt;
        result.reply_ttl = packet.ttl;
        result.sequence = sequence;
        switch (packet.message.type()) {
            case icmp_type::echo_reply: {
                const auto echo = packet.message.echo();
                result.success = true;
                result.status = icmp_status::success;
                result.reply_size = echo.has_value() ? echo->data.size() : 0;
                break;
            }
            case icmp_type::destination_unreachable:
                result.status = icmp_status::unreachable;
                break;
            case icmp_type::time_exceeded:
                result.status = packet.message.code() == static_cast<uint8_t>(time_exceeded_code::ttl_exceeded)
                                        ? icmp_status::ttl_exceeded
                                        : icmp_status::error;
                break;
            case icmp_type::parameter_problem:
                result.status = icmp_status::parameter_problem;
                break;
            default:
                result.status = icmp_status::invalid_reply;
                break;
        }
        if (!result.success) {
            icmp_error error;
            fill_error(error, packet);
            result.error = move(error);
        }
        return result;
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    struct windows_echo_reply {
        bool responded{false};
        bool reached{false};
        bool unreachable{false};
        ip_address sender;
        milliseconds rtt{0};
    };

    NEFORCE_NODISCARD windows_echo_reply windows_send_echo(const ip_address& destination, const uint8_t ttl,
                                                           const uint8_t tos, const byte_vector& payload,
                                                           const milliseconds timeout) {
        const auto* address = reinterpret_cast<const ::sockaddr_in*>(destination.data());
        const ::HANDLE handle = ::IcmpCreateFile();
        if (handle == INVALID_HANDLE_VALUE) {
            NEFORCE_THROW_EXCEPTION(socket_exception("IcmpCreateFile failed"));
        }
        struct handle_guard {
            ::HANDLE value;
            explicit handle_guard(::HANDLE handle) noexcept :
            value(handle) {}
            ~handle_guard() { ::IcmpCloseHandle(value); }
            handle_guard(const handle_guard&) = delete;
            handle_guard& operator=(const handle_guard&) = delete;
        } guard{handle};

        ::IP_OPTION_INFORMATION options{};
        options.Ttl = ttl;
        options.Tos = tos;
        const size_t reply_size = sizeof(::ICMP_ECHO_REPLY) + payload.size() + 8;
        byte_vector reply_buffer(reply_size);
        constexpr byte_t dummy = 0;
        const auto* request = payload.empty() ? &dummy : payload.data();
        const ::DWORD replies = ::IcmpSendEcho(handle, address->sin_addr.s_addr, const_cast<byte_t*>(request),
                                               static_cast<::WORD>(payload.size()), &options, reply_buffer.data(),
                                               static_cast<::DWORD>(reply_size), static_cast<::DWORD>(timeout.count()));
        if (replies == 0) {
            const ::DWORD error = ::GetLastError();
            if (error == IP_REQ_TIMED_OUT || error == ERROR_TIMEOUT) {
                return {};
            }
            NEFORCE_THROW_EXCEPTION(socket_exception("IcmpSendEcho failed",
                                                     error_code(static_cast<int>(error), error_category::system())));
        }
        const auto* reply = reinterpret_cast<const ::ICMP_ECHO_REPLY*>(reply_buffer.data());
        windows_echo_reply result;
        result.responded = true;
        result.rtt = milliseconds(static_cast<int64_t>(reply->RoundTripTime));
        ::sockaddr_in sender{};
        sender.sin_family = AF_INET;
        sender.sin_addr.s_addr = reply->Address;
        result.sender = ip_address(sender);
        if (reply->Status == IP_SUCCESS) {
            result.reached = true;
        } else if (reply->Status == IP_TTL_EXPIRED_TRANSIT || reply->Status == IP_TTL_EXPIRED_REASSEM) {
            result.responded = true;
        } else if (reply->Status == IP_DEST_NET_UNREACHABLE || reply->Status == IP_DEST_HOST_UNREACHABLE ||
                   reply->Status == IP_DEST_PROT_UNREACHABLE || reply->Status == IP_DEST_PORT_UNREACHABLE ||
                   reply->Status == IP_DEST_NO_ROUTE || reply->Status == IP_DEST_ADDR_UNREACHABLE ||
                   reply->Status == IP_DEST_PROHIBITED || reply->Status == IP_DEST_UNREACHABLE) {
            result.unreachable = true;
        } else if (reply->Status == IP_REQ_TIMED_OUT) {
            return {};
        }
        return result;
    }
#endif

    NEFORCE_NODISCARD bool wait_readable(const native_socket_type fd, const steady_clock::time_point& deadline) {
#ifdef NEFORCE_PLATFORM_POSIX
        if (fd < 0 || fd >= FD_SETSIZE) {
            NEFORCE_THROW_EXCEPTION(value_exception("ICMP socket descriptor exceeds FD_SETSIZE"));
        }
#endif
        while (true) {
            const auto now = steady_clock::now();
            if (now >= deadline) {
                return false;
            }
            const auto remaining = time_cast<milliseconds>(deadline - now);
            ::timeval timeout{};
            timeout.tv_sec = static_cast<long>(remaining.count() / 1000);
            timeout.tv_usec = static_cast<long>((remaining.count() % 1000) * 1000);
#ifdef NEFORCE_PLATFORM_WINDOWS
            ::fd_set read_set;
            FD_ZERO(&read_set);
            FD_SET(fd, &read_set);
            const int selected = ::select(0, &read_set, nullptr, nullptr, &timeout);
#else
            ::fd_set read_set;
            FD_ZERO(&read_set);
            FD_SET(fd, &read_set);
            const int selected = ::select(fd + 1, &read_set, nullptr, nullptr, &timeout);
#endif
            if (selected > 0) {
                return true;
            }
            if (selected == 0) {
                return false;
            }
            const int error = network_exception::last_error().value();
            if (error == static_cast<int>(errc::interrupted)) {
                continue;
            }
            NEFORCE_THROW_EXCEPTION(
                    socket_exception("ICMP select failed", error_code(error, error_category::system())));
        }
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    thread_pool* icmp_worker_pool() {
        // The blocking IP Helper calls run on one lazily started worker.
        // The pool is intentionally never destroyed:
        // stopping it from a static destructor can block forever while the process exits,
        // and the system reclaims the worker thread with the process anyway.
        static thread_pool* pool = []() -> thread_pool* {
            auto* created = new thread_pool();
            if (!created->start(1)) {
                delete created;
                return nullptr;
            }
            return created;
        }();
        return pool;
    }
#endif
} // namespace


bool icmp_socket::accepts_response(const icmp_packet& packet, const ip_address& target, const uint16_t identifier,
                                   const uint16_t sequence, const bool allow_errors) noexcept {
    return matches_response(packet, target, identifier, sequence, allow_errors);
}

icmp_socket::icmp_socket() { set_default_ttl(default_ttl_); }

icmp_socket::icmp_socket(const native_socket_type fd) noexcept :
ip_socket(fd) {}

icmp_socket::~icmp_socket() = default;

icmp_socket::icmp_socket(icmp_socket&&) noexcept = default;

icmp_socket& icmp_socket::operator=(icmp_socket&&) noexcept = default;

void icmp_socket::open() { open(ip_family::inet4); }

void icmp_socket::open(const ip_family family) {
    if (family != ip_family::inet4) {
        NEFORCE_THROW_EXCEPTION(value_exception("ICMP only supports IPv4"));
    }
    open_ip(ip_family::inet4, type::raw, protocol::icmp);
    if (source_.has_value()) {
        bind(*source_);
    }
}

void icmp_socket::set_default_ttl(const uint8_t ttl) {
    if (ttl == 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("ICMP TTL must be between 1 and 255"));
    }
    default_ttl_ = ttl;
}

void icmp_socket::set_default_tos(const uint8_t tos) noexcept { default_tos_ = tos; }

uint8_t icmp_socket::default_ttl() const noexcept { return default_ttl_; }

uint8_t icmp_socket::default_tos() const noexcept { return default_tos_; }

void icmp_socket::bind_source(const ip_address& source) {
    if (!source.is_valid() || !source.is_ipv4()) {
        NEFORCE_THROW_EXCEPTION(value_exception("ICMP source must be a valid IPv4 address"));
    }
    if (is_open() && source_.has_value() && same_ipv4(*source_, source)) {
        return;
    }
    source_ = source;
    if (is_open()) {
        bind(source);
    }
}

void icmp_socket::clear_source() noexcept { source_.reset(); }

void icmp_socket::apply_socket_options(const uint8_t ttl, const uint8_t tos) {
    if (ttl == 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("ICMP TTL must be between 1 and 255"));
    }
    const int ttl_value = ttl;
    if (!set_option(static_cast<level>(IPPROTO_IP), IP_TTL, &ttl_value, static_cast<int>(sizeof(ttl_value)))) {
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to set ICMP IP_TTL"));
    }
    const int tos_value = tos;
    if (!set_option(static_cast<level>(IPPROTO_IP), IP_TOS, &tos_value, static_cast<int>(sizeof(tos_value)))) {
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to set ICMP IP_TOS"));
    }
}

void icmp_socket::send(const icmp_message& message, const ip_address& destination, const uint8_t ttl,
                       const uint8_t tos) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("ICMP socket is not open"));
    }
    if (!destination.is_valid() || !destination.is_ipv4()) {
        NEFORCE_THROW_EXCEPTION(value_exception("ICMP destination must be a valid IPv4 address"));
    }
    if (!message.is_valid()) {
        NEFORCE_THROW_EXCEPTION(value_exception("ICMP message is not valid"));
    }
    const auto bytes = message.serialize();
    if (bytes.size() > 65515) {
        NEFORCE_THROW_EXCEPTION(value_exception("ICMP message is too large"));
    }
    apply_socket_options(ttl, tos);
    const ssize_t sent = ::sendto(fd_, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0,
                                  destination.data(), destination.size());
    if (sent < 0) {
        NEFORCE_THROW_EXCEPTION(socket_exception("Failed to send ICMP message"));
    }
    if (static_cast<size_t>(sent) != bytes.size()) {
        NEFORCE_THROW_EXCEPTION(socket_exception("ICMP send was truncated"));
    }
}

void icmp_socket::send(const icmp_message& message, const ip_address& destination) {
    send(message, destination, default_ttl_, default_tos_);
}

optional<icmp_packet> icmp_socket::receive(const ip_address& target, const uint16_t identifier, const uint16_t sequence,
                                           const milliseconds timeout, const bool allow_errors) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("ICMP socket is not open"));
    }
    if (timeout <= milliseconds(0)) {
        return {};
    }
    const auto deadline = steady_clock::now() + timeout;
    byte_vector buffer(max_receive_buffer);
    while (steady_clock::now() < deadline) {
        if (!wait_readable(fd_, deadline)) {
            return {};
        }
        ::sockaddr_storage peer{};
        ::socklen_t peer_length = sizeof(peer);
        const ssize_t received =
                ::recvfrom(fd_, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0,
                           reinterpret_cast<::sockaddr*>(&peer), &peer_length);
        if (received < 0) {
            const int error = network_exception::last_error().value();
            if (error == static_cast<int>(errc::interrupted)) {
                continue;
            }
            if (socket_exception::is_would_block(error)) {
                continue;
            }
            NEFORCE_THROW_EXCEPTION(
                    socket_exception("Failed to receive ICMP message", error_code(error, error_category::system())));
        }
        if (peer.ss_family != AF_INET) {
            continue;
        }
        try {
            auto packet = icmp_packet::parse(memory_view<const byte_t>(buffer.data(), static_cast<size_t>(received)));
            if (matches_response(packet, target, identifier, sequence, allow_errors)) {
                return move(packet);
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const icmp_exception&) {
            // Malformed datagrams are discarded; the deadline still applies.
        }
    }
    return {};
}

ping_result icmp_socket::ping_impl(const ip_address& dest, const ping_options& options) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("ICMP socket is not open"));
    }
    if (!dest.is_valid() || !dest.is_ipv4()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Ping target must be a valid IPv4 address"));
    }
    if (options.timeout <= milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Ping timeout must be greater than zero"));
    }
    if (options.ttl == 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("Ping TTL must be between 1 and 255"));
    }
    if (options.source.has_value()) {
        bind_source(*options.source);
    }
    const auto payload = make_payload(options);
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (!options.source.has_value()) {
        // Raw ICMP sockets are not allowed to receive echo replies on Windows;
        // the IP Helper API is the supported path for loopback and remote targets.
        const auto reply = windows_send_echo(dest, options.ttl, options.tos, payload, options.timeout);
        ping_result result;
        result.destination = dest;
        result.sequence = options.sequence.value_or(0);
        if (!reply.responded) {
            result.status = icmp_status::timeout;
            result.rtt = options.timeout;
            return result;
        }
        result.responder = reply.sender;
        result.rtt = reply.rtt;
        result.reply_size = payload.size();
        if (reply.reached) {
            result.success = true;
            result.status = icmp_status::success;
        } else if (reply.unreachable) {
            result.status = icmp_status::unreachable;
        } else {
            result.status = icmp_status::error;
        }
        return result;
    }
#endif
    const auto token = next_probe_token();
    const auto identifier = static_cast<uint16_t>(token == 0 ? 1 : (token & 0xFFFFU));
    const auto actual_sequence =
            options.sequence.has_value() ? *options.sequence : static_cast<uint16_t>((token >> 16U) & 0xFFFFU);
    const auto message = icmp_message::make_echo_request(identifier, actual_sequence, payload.view());

    const auto started = steady_clock::now();
    send(message, dest, options.ttl, options.tos);
    const auto packet = receive(dest, identifier, actual_sequence, options.timeout, true);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - started);
    if (!packet.has_value()) {
        return timeout_result(dest, actual_sequence, options.timeout);
    }
    return make_ping_result(dest, actual_sequence, *packet, elapsed);
}

ping_result icmp_socket::ping(const ip_address& dest, const milliseconds timeout, const uint16_t sequence,
                              const void* data, const size_t data_len) {
    if (data == nullptr && data_len != 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("Ping data is null but data_len is non-zero"));
    }
    if (data_len > max_icmp_payload) {
        NEFORCE_THROW_EXCEPTION(value_exception("Ping payload is too large"));
    }
    ping_options options;
    options.timeout = timeout;
    options.payload_size = 0;
    if (data_len != 0) {
        options.payload.resize(data_len);
        memory_copy(options.payload.data(), data, data_len);
    }
    if (sequence != 0) {
        options.sequence = sequence;
    }
    return ping(dest, options);
}

ping_result icmp_socket::ping(const ip_address& dest, const ping_options& options) { return ping_impl(dest, options); }

vector<traceroute_hop> icmp_socket::traceroute(const ip_address& dest, const int max_hops,
                                               const milliseconds probe_timeout, const int probes_per_hop) {
    traceroute_options options;
    options.max_hops = max_hops;
    options.probe_timeout = probe_timeout;
    options.probes_per_hop = probes_per_hop;
    return traceroute(dest, options);
}

vector<traceroute_hop> icmp_socket::traceroute(const ip_address& dest, const traceroute_options& options) {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("ICMP socket is not open"));
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (!dest.is_valid() || !dest.is_ipv4()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Traceroute target must be a valid IPv4 address"));
    }
    if (options.max_hops < 1 || options.max_hops > 255) {
        NEFORCE_THROW_EXCEPTION(value_exception("Traceroute max_hops must be between 1 and 255"));
    }
    if (options.probes_per_hop < 1 || options.probes_per_hop > 256) {
        NEFORCE_THROW_EXCEPTION(value_exception("Traceroute probes_per_hop must be between 1 and 256"));
    }
    if (options.probe_timeout <= milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Traceroute probe_timeout must be greater than zero"));
    }
    if (options.interval < milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Traceroute interval must not be negative"));
    }
    if (options.source.has_value()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Windows IcmpSendEcho traceroute does not support source binding"));
    }
    const auto api_payload = make_payload(options);
    vector<traceroute_hop> api_hops;
    bool api_stop = false;
    for (int ttl = 1; ttl <= options.max_hops && !api_stop; ++ttl) {
        traceroute_hop hop;
        hop.rtt.reserve(static_cast<size_t>(options.probes_per_hop));
        for (int probe = 0; probe < options.probes_per_hop; ++probe) {
            const auto reply =
                    windows_send_echo(dest, static_cast<uint8_t>(ttl), options.tos, api_payload, options.probe_timeout);
            if (!reply.responded) {
                hop.rtt.push_back(milliseconds(-1));
            } else if (reply.reached) {
                hop.address = reply.sender;
                hop.reached = true;
                hop.rtt.push_back(reply.rtt);
                api_stop = true;
                break;
            } else if (reply.unreachable) {
                hop.address = reply.sender;
                hop.unreachable = true;
                hop.rtt.push_back(reply.rtt);
                icmp_error error;
                error.type = icmp_type::destination_unreachable;
                error.code = 0;
                error.sender = reply.sender;
                error.message = "destination unreachable";
                hop.error = move(error);
                api_stop = true;
                break;
            } else {
                hop.address = reply.sender;
                hop.rtt.push_back(reply.rtt);
            }
            if (probe + 1 < options.probes_per_hop && options.interval > milliseconds(0)) {
                this_thread::sleep_for(options.interval);
            }
        }
        api_hops.push_back(move(hop));
        if (api_hops.back().reached || api_hops.back().unreachable || api_hops.back().error.has_value()) {
            break;
        }
    }
    return api_hops;
#else
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(value_exception("ICMP socket is not open"));
    }
    if (!dest.is_valid() || !dest.is_ipv4()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Traceroute target must be a valid IPv4 address"));
    }
    if (options.max_hops < 1 || options.max_hops > 255) {
        NEFORCE_THROW_EXCEPTION(value_exception("Traceroute max_hops must be between 1 and 255"));
    }
    if (options.probes_per_hop < 1 || options.probes_per_hop > 256) {
        NEFORCE_THROW_EXCEPTION(value_exception("Traceroute probes_per_hop must be between 1 and 256"));
    }
    if (options.probe_timeout <= milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Traceroute probe_timeout must be greater than zero"));
    }
    if (options.interval < milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Traceroute interval must not be negative"));
    }
    if (options.source.has_value()) {
        bind_source(*options.source);
    }
    const auto payload = make_payload(options);
    const auto token = next_probe_token();
    const auto identifier = static_cast<uint16_t>(token == 0 ? 1 : (token & 0xFFFFU));
    vector<traceroute_hop> hops;
    bool stop = false;
    for (int ttl = 1; ttl <= options.max_hops && !stop; ++ttl) {
        traceroute_hop hop;
        hop.rtt.reserve(static_cast<size_t>(options.probes_per_hop));
        for (int probe = 0; probe < options.probes_per_hop; ++probe) {
            const auto sequence = static_cast<uint16_t>((ttl << 8) | probe);
            const auto message = icmp_message::make_echo_request(
                    identifier, sequence, memory_view<const byte_t>(payload.data(), payload.size()));
            const auto started = steady_clock::now();
            send(message, dest, static_cast<uint8_t>(ttl), options.tos);
            const auto packet = receive(dest, identifier, sequence, options.probe_timeout, true);
            const auto elapsed = time_cast<milliseconds>(steady_clock::now() - started);
            if (!packet.has_value()) {
                hop.rtt.push_back(milliseconds(-1));
            } else if (packet->message.type() == icmp_type::echo_reply) {
                hop.address = packet->source;
                hop.reached = true;
                hop.rtt.push_back(elapsed);
                stop = true;
                break;
            } else if (packet->message.type() == icmp_type::time_exceeded) {
                if (packet->message.code() == static_cast<uint8_t>(time_exceeded_code::ttl_exceeded)) {
                    if (!hop.address.is_valid()) {
                        hop.address = packet->source;
                    }
                    hop.rtt.push_back(elapsed);
                } else {
                    icmp_error error;
                    fill_error(error, *packet);
                    hop.error = move(error);
                    hop.rtt.push_back(elapsed);
                    stop = true;
                    break;
                }
            } else if (packet->message.type() == icmp_type::destination_unreachable ||
                       packet->message.type() == icmp_type::parameter_problem) {
                hop.address = packet->source;
                hop.unreachable = packet->message.type() == icmp_type::destination_unreachable;
                icmp_error error;
                fill_error(error, *packet);
                hop.error = move(error);
                hop.rtt.push_back(elapsed);
                stop = true;
                break;
            } else {
                hop.rtt.push_back(milliseconds(-1));
            }
            if (probe + 1 < options.probes_per_hop && options.interval > milliseconds(0)) {
                this_thread::sleep_for(options.interval);
            }
        }
        hops.push_back(move(hop));
        if (hops.back().reached || hops.back().unreachable || hops.back().error.has_value()) {
            break;
        }
    }
    return hops;
#endif
}

#ifdef NEFORCE_STANDARD_20
task<result<icmp_packet>> icmp_socket::async_receive_impl(ip_address target, const uint16_t identifier,
                                                          const uint16_t sequence, const bool allow_errors,
                                                          const milliseconds timeout, cancellation_slot slot) {
    if (!is_open()) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    if (timeout <= milliseconds(0)) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    if (!ensure_nonblocking()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    const reactor* ctx = co_await inner::current_reactor{};
    if (ctx == nullptr) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }

    const auto deadline = steady_clock::now() + timeout;
    byte_vector buffer(max_receive_buffer);
    while (steady_clock::now() < deadline) {
        if (slot.is_cancelled()) {
            co_return unexpected(make_error_code(errc::operation_canceled));
        }
        for (size_t batch = 0; batch < async_packet_batch; ++batch) {
            ::sockaddr_storage peer{};
            ::socklen_t peer_length = sizeof(peer);
            const ssize_t received =
                    ::recvfrom(fd_, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0,
                               reinterpret_cast<::sockaddr*>(&peer), &peer_length);
            if (received < 0) {
                const int error = network_exception::last_error().value();
                if (error == static_cast<int>(errc::interrupted)) {
                    continue;
                }
                if (socket_exception::is_would_block(error)) {
                    break;
                }
                co_return unexpected(error_code(error, error_category::system()));
            }
            if (peer.ss_family != AF_INET) {
                continue;
            }
            try {
                const auto packet =
                        icmp_packet::parse(memory_view<const byte_t>(buffer.data(), static_cast<size_t>(received)));
                if (matches_response(packet, target, identifier, sequence, allow_errors)) {
                    co_return packet;
                }
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const icmp_exception&) {
                // Discard malformed datagrams; the deadline still applies.
            }
        }
        const auto now = steady_clock::now();
        if (now >= deadline) {
            break;
        }
        const auto remaining = time_cast<milliseconds>(deadline - now);
        const auto slice = remaining < async_sleep_slice ? remaining : async_sleep_slice;
        co_await sleep_for(slice);
    }
    co_return unexpected(make_error_code(errc::timed_out));
}

task<result<ping_result>> icmp_socket::async_ping(ip_address dest, const milliseconds timeout, const uint16_t sequence,
                                                  const void* data, const size_t data_len, cancellation_slot slot) {
    if (data == nullptr && data_len != 0) {
        return []() -> task<result<ping_result>> { co_return unexpected(make_error_code(errc::invalid_argument)); }();
    }
    if (data_len > max_icmp_payload) {
        return []() -> task<result<ping_result>> { co_return unexpected(make_error_code(errc::invalid_argument)); }();
    }
    ping_options options;
    options.timeout = timeout;
    options.payload_size = 0;
    if (data_len != 0) {
        options.payload.resize(data_len);
        memory_copy(options.payload.data(), data, data_len);
    }
    if (sequence != 0) {
        options.sequence = sequence;
    }
    return async_ping(move(dest), move(options), move(slot));
}

task<result<ping_result>> icmp_socket::async_ping(ip_address dest, ping_options options, cancellation_slot slot) {
    if (!is_open()) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    if (!dest.is_valid() || !dest.is_ipv4() || options.timeout <= milliseconds(0) || options.ttl == 0) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
#    ifdef NEFORCE_PLATFORM_WINDOWS
    // The blocking IP Helper call runs on the shared ICMP worker.
    thread_pool* api_pool = icmp_worker_pool();
    if (api_pool == nullptr) {
        co_return unexpected(make_error_code(errc::resource_unavailable_try_again));
    }
    co_return co_await on_pool(*api_pool, [this, dest, options]() mutable { return ping_impl(dest, options); });
#    else
    if (options.source.has_value()) {
        try {
            bind_source(*options.source);
        } catch (const system_exception& exception) {
            co_return unexpected(exception.code());
        } catch (const exception&) {
            co_return unexpected(make_error_code(errc::invalid_argument));
        }
    }
    byte_vector payload;
    try {
        payload = make_payload(options);
    } catch (const exception&) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    const uint32_t token = next_probe_token();
    const auto identifier = static_cast<uint16_t>(token == 0 ? 1 : (token & 0xFFFFU));
    const uint16_t actual_sequence =
            options.sequence.has_value() ? *options.sequence : static_cast<uint16_t>((token >> 16U) & 0xFFFFU);
    const auto message = icmp_message::make_echo_request(identifier, actual_sequence,
                                                         memory_view<const byte_t>(payload.data(), payload.size()));
    const bool was_nonblocking = is_nonblocking();
    const auto started = steady_clock::now();
    try {
        send(message, dest, options.ttl, options.tos);
    } catch (const system_exception& exception) {
        co_return unexpected(exception.code());
    }
    const auto outcome = co_await async_receive_impl(dest, identifier, actual_sequence, true, options.timeout, slot);
    if (!was_nonblocking) {
        set_nonblocking(false);
    }
    if (!outcome) {
        if (outcome.error() == errc::timed_out) {
            co_return timeout_result(dest, actual_sequence, options.timeout);
        }
        co_return unexpected(outcome.error());
    }
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - started);
    co_return make_ping_result(dest, actual_sequence, *outcome, elapsed);
#    endif
}

task<result<vector<traceroute_hop>>> icmp_socket::async_traceroute(ip_address dest, traceroute_options options,
                                                                   cancellation_slot slot) {
    if (!is_open()) {
        co_return unexpected(make_error_code(errc::bad_file_descriptor));
    }
    if (!dest.is_valid() || !dest.is_ipv4() || options.max_hops < 1 || options.max_hops > 255 ||
        options.probes_per_hop < 1 || options.probes_per_hop > 256 || options.probe_timeout <= milliseconds(0) ||
        options.interval < milliseconds(0)) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
#    ifdef NEFORCE_PLATFORM_WINDOWS
    thread_pool* api_pool = icmp_worker_pool();
    if (api_pool == nullptr) {
        co_return unexpected(make_error_code(errc::resource_unavailable_try_again));
    }
    co_return co_await on_pool(*api_pool, [this, dest, options]() mutable { return traceroute(dest, options); });
#    else
    if (options.source.has_value()) {
        try {
            bind_source(*options.source);
        } catch (const system_exception& exception) {
            co_return unexpected(exception.code());
        } catch (const exception&) {
            co_return unexpected(make_error_code(errc::invalid_argument));
        }
    }
    byte_vector payload;
    try {
        payload = make_payload(options);
    } catch (const exception&) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    const uint32_t token = next_probe_token();
    const auto identifier = static_cast<uint16_t>(token == 0 ? 1 : (token & 0xFFFFU));
    vector<traceroute_hop> hops;
    bool stop = false;
    for (int ttl = 1; ttl <= options.max_hops && !stop; ++ttl) {
        traceroute_hop hop;
        hop.rtt.reserve(static_cast<size_t>(options.probes_per_hop));
        for (int probe = 0; probe < options.probes_per_hop; ++probe) {
            const auto sequence = static_cast<uint16_t>((ttl << 8) | probe);
            const auto message = icmp_message::make_echo_request(
                    identifier, sequence, memory_view<const byte_t>(payload.data(), payload.size()));
            const auto started = steady_clock::now();
            try {
                send(message, dest, static_cast<uint8_t>(ttl), options.tos);
            } catch (const system_exception& exception) {
                co_return unexpected(exception.code());
            }
            const auto outcome =
                    co_await async_receive_impl(dest, identifier, sequence, true, options.probe_timeout, slot);
            if (!outcome) {
                if (outcome.error() == errc::operation_canceled) {
                    co_return unexpected(outcome.error());
                }
                if (outcome.error() != errc::timed_out) {
                    co_return unexpected(outcome.error());
                }
                hop.rtt.push_back(milliseconds(-1));
            } else if (outcome->message.type() == icmp_type::echo_reply) {
                hop.address = outcome->source;
                hop.reached = true;
                hop.rtt.push_back(time_cast<milliseconds>(steady_clock::now() - started));
                stop = true;
                break;
            } else if (outcome->message.type() == icmp_type::time_exceeded) {
                if (outcome->message.code() == static_cast<uint8_t>(time_exceeded_code::ttl_exceeded)) {
                    if (!hop.address.is_valid()) {
                        hop.address = outcome->source;
                    }
                    hop.rtt.push_back(time_cast<milliseconds>(steady_clock::now() - started));
                } else {
                    icmp_error error;
                    fill_error(error, *outcome);
                    hop.error = move(error);
                    hop.rtt.push_back(time_cast<milliseconds>(steady_clock::now() - started));
                    stop = true;
                    break;
                }
            } else if (outcome->message.type() == icmp_type::destination_unreachable ||
                       outcome->message.type() == icmp_type::parameter_problem) {
                hop.address = outcome->source;
                hop.unreachable = outcome->message.type() == icmp_type::destination_unreachable;
                icmp_error error;
                fill_error(error, *outcome);
                hop.error = move(error);
                hop.rtt.push_back(time_cast<milliseconds>(steady_clock::now() - started));
                stop = true;
                break;
            } else {
                hop.rtt.push_back(milliseconds(-1));
            }
            if (probe + 1 < options.probes_per_hop && options.interval > milliseconds(0)) {
                co_await sleep_for(options.interval);
            }
        }
        hops.push_back(move(hop));
        if (hops.back().reached || hops.back().unreachable || hops.back().error.has_value()) {
            break;
        }
    }
    co_return hops;
#    endif
}
#endif

NEFORCE_END_ICMP__
NEFORCE_END_NAMESPACE__
