#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/numeric/random.hpp>
#include <NeForce/core/string/format.hpp>
#include <NeForce/core/string/to_numerics.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <NeForce/network/dns/dnssec.hpp>
#include <NeForce/network/http/http2/http2_protocol.hpp>
#include <NeForce/core/async/io/stream.hpp>
#include <NeForce/core/async/coroutine/pool.hpp>
#include <NeForce/core/async/coroutine/timer.hpp>
#include <NeForce/core/async/coroutine/callback_awaiter.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/util/url.hpp>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <arpa/inet.h>
#    include <netinet/tcp.h>
#    include <cerrno>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

namespace {
    bool is_decimal_whitespace(const char c) noexcept { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

    optional<uint64_t> parse_decimal_u64(const string_view text) noexcept {
        size_t begin = 0;
        size_t end = text.size();
        while (begin < end && is_decimal_whitespace(text[begin])) {
            ++begin;
        }
        while (end > begin && is_decimal_whitespace(text[end - 1])) {
            --end;
        }
        if (begin == end) {
            return none;
        }
        constexpr uint64_t max_value = numeric_traits<uint64_t>::max();
        uint64_t value = 0;
        for (size_t i = begin; i < end; ++i) {
            const char c = text[i];
            if (!is_digit(c)) {
                return none;
            }
            const auto digit = static_cast<uint64_t>(c - '0');
            if (value > (max_value - digit) / 10) {
                return none;
            }
            value = value * 10 + digit;
        }
        return optional<uint64_t>{value};
    }

    // Windows / Linux
    template <typename T, typename U>
    enable_if_t<is_integral_v<T>, uint64_t> id_cast(const U id) noexcept {
        return static_cast<uint64_t>(id);
    }

    // FreeBSD
    template <typename T, typename U>
    enable_if_t<!is_integral_v<T>, uint64_t> id_cast(const U id) noexcept {
        return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(id));
    }

    bool sortlist_match(const ip_address& address, const ip_address& network, const ip_address& mask) {
        if (!address.is_valid() || address.is_ipv4() != network.is_ipv4() || network.is_ipv4() != mask.is_ipv4()) {
            return false;
        }
        if (address.is_ipv4()) {
            const auto* value = reinterpret_cast<const sockaddr_in*>(address.data());
            const auto* net = reinterpret_cast<const sockaddr_in*>(network.data());
            const auto* bits = reinterpret_cast<const sockaddr_in*>(mask.data());
            return (value->sin_addr.s_addr & bits->sin_addr.s_addr) == (net->sin_addr.s_addr & bits->sin_addr.s_addr);
        }
        const auto* value = reinterpret_cast<const sockaddr_in6*>(address.data());
        const auto* net = reinterpret_cast<const sockaddr_in6*>(network.data());
        const auto* bits = reinterpret_cast<const sockaddr_in6*>(mask.data());
        for (size_t i = 0; i < 16; ++i) {
            if ((value->sin6_addr.s6_addr[i] & bits->sin6_addr.s6_addr[i]) !=
                (net->sin6_addr.s6_addr[i] & bits->sin6_addr.s6_addr[i])) {
                return false;
            }
        }
        return true;
    }

    uint32_t sortlist_rank(const ip_address& address, const dns_system_config* config) {
        if (config == nullptr) {
            return numeric_traits<uint32_t>::max();
        }
        for (size_t i = 0; i < config->sortlist.size(); ++i) {
            if (sortlist_match(address, config->sortlist[i].first, config->sortlist[i].second)) {
                return static_cast<uint32_t>(i);
            }
        }
        return numeric_traits<uint32_t>::max();
    }

    void enable_tcp_fastopen(socket_base& socket) {
#if defined(NEFORCE_PLATFORM_POSIX) && defined(TCP_FASTOPEN_CONNECT)
        const int one = 1;
        static_cast<void>(::setsockopt(static_cast<int>(socket.native_handle()), IPPROTO_TCP, TCP_FASTOPEN_CONNECT,
                                       &one, sizeof(one)));
#else
        static_cast<void>(socket);
#endif
    }

    bool is_localhost_name(const string_view name) {
        string text(name);
        while (!text.empty() && text.back() == '.') {
            text.pop_back();
        }
        for (char& c: text) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
        return text == "localhost" || text.ends_with(".localhost");
    }

    pair<string, ports> parse_server_endpoint(const string& text, const ports default_port) {
        string address = text;
        ports port = default_port;
        auto parse_port = [&port](const string_view value) {
            if (value.empty()) {
                return false;
            }
            for (const char c: value) {
                if (c < '0' || c > '9') {
                    return false;
                }
            }
            try {
                const uint64_t parsed = uinteger64::parse(value).value();
                if (parsed == 0 || parsed > 65535) {
                    return false;
                }
                port = ports{static_cast<uint16_t>(parsed)};
                return true;
            } catch (...) {
                return false;
            }
        };

        if (!address.empty() && address.front() == '[') {
            const size_t close = address.find(']');
            if (close != string::npos) {
                const string host = address.substr(1, close - 1);
                if (close + 1 < address.size() && address[close + 1] == ':') {
                    if (parse_port(address.view().substr(close + 2))) {
                        address = host;
                    }
                } else if (close + 1 == address.size()) {
                    address = host;
                }
            }
        } else {
            size_t first = address.find(':');
            size_t last = address.rfind(':');
            if (first != string::npos && first == last) {
                if (parse_port(address.view().substr(first + 1))) {
                    address = address.substr(0, first);
                }
            }
        }
        return {move(address), port};
    }

    optional<ports> service_to_port(const string_view service) {
        if (service.empty()) {
            return ports{ports::undef};
        }
        optional<uint64_t> numeric;
        bool digits = !service.empty();
        for (const char c: service) {
            if (c < '0' || c > '9') {
                digits = false;
                break;
            }
        }
        if (digits) {
            try {
                numeric = uinteger64::parse(service).value();
            } catch (...) {
                numeric = none;
            }
        }
        if (numeric && numeric.value() <= 65535) {
            return ports{static_cast<uint16_t>(numeric.value())};
        }
        const string name = string(service).lowercase();
        if (name == "domain" || name == "dns") {
            return ports{ports::dns};
        }
        if (name == "http") {
            return ports{ports::http};
        }
        if (name == "https") {
            return ports{ports::https};
        }
        if (name == "ssh") {
            return ports{ports::ssh};
        }
        if (name == "smtp") {
            return ports{ports::smtp};
        }
        if (name == "ftp") {
            return ports{ports::ftp};
        }
        return none;
    }

    uint16_t generate_dns_resolver_id() {
        thread_local random_mt tls_random;
        thread_local bool seeded = false;
        if (!seeded) {
            const auto seed = static_cast<uint64_t>(steady_clock::now().since_epoch().count()) ^
                              id_cast<thread::id::native_id_type>(this_thread::id().native_handle());
            tls_random.set_seed(seed);
            seeded = true;
        }
        return tls_random.next_int(1, 65535);
    }

    // Generate a 0x20 randomized-case pattern of the query name.
    // Each ASCII letter is independently kept or flipped,
    // so a forged response cannot guess the expected case without seeing the query.
    string randomize_case_pattern(const string_view domain, const bool enable) {
        if (!enable) {
            return string(domain);
        }
        string pattern(domain);
        for (size_t i = 0; i < pattern.size(); ++i) {
            char& c = pattern[i];
            if (c >= 'a' && c <= 'z') {
                if (secret::next_int<uint32_t>(2) != 0) {
                    c = static_cast<char>(c - 'a' + 'A');
                }
            } else if (c >= 'A' && c <= 'Z') {
                if (secret::next_int<uint32_t>(2) != 0) {
                    c = static_cast<char>(c - 'A' + 'a');
                }
            }
        }
        return pattern;
    }

    // Source port rotation thresholds:
    // rotate the shared UDP socket after enough queries or enough wall time, shrinking the DNS poisoning window.
    constexpr uint32_t g_socket_rotate_queries = 128;
    constexpr seconds g_socket_rotate_interval{60};

    class doh_h2_exchange {
    public:
        explicit doh_h2_exchange(const uint32_t stream_id = 1, http::hpack_decoder* decoder = nullptr) :
        stream_id_(stream_id),
        decoder_(decoder) {}

        void feed(const byte_t* data, const size_t length) {
            framer_.decode_frames(data, length,
                                  [this](const http::http2_frame_type type, const http::http2_flag flags,
                                         const uint32_t stream_id, const byte_t* payload, const size_t payload_length) {
                                      on_frame(type, flags, stream_id, payload, payload_length);
                                  });
            if (framer_.has_error()) {
                failed_ = true;
                error_ = "HTTP/2 frame decoding failed";
            }
            if (done_ && !failed_ && has_content_length_ && body_.size() != content_length_) {
                failed_ = true;
                error_ = "HTTP/2 content-length mismatch";
            }
        }

        NEFORCE_NODISCARD bool complete() const noexcept { return done_; }
        NEFORCE_NODISCARD bool failed() const noexcept { return failed_; }
        NEFORCE_NODISCARD int status() const noexcept { return status_; }
        NEFORCE_NODISCARD const string& error() const noexcept { return error_; }
        NEFORCE_NODISCARD const byte_vector& body() const noexcept { return body_; }

        byte_vector take_pending() {
            byte_vector pending = move(pending_);
            pending_.clear();
            return pending;
        }

    private:
        void decode_header_block() {
            if (header_fragment_.empty()) {
                return;
            }
            auto error = http::hpack_error::none;
            vector<http::hpack_header_field> fields;
            http::hpack_decoder& decoder = decoder_ != nullptr ? *decoder_ : local_decoder_;
            if (!decoder.decode(header_fragment_.data(), header_fragment_.size(), fields, error)) {
                failed_ = true;
                error_ = "HTTP/2 HPACK decoding failed";
                return;
            }
            header_fragment_.clear();
            for (const auto& field: fields) {
                if (field.name == ":status") {
                    const auto parsed = parse_decimal_u64(field.value.view());
                    if (!parsed || parsed.value() < 100 || parsed.value() > 999) {
                        failed_ = true;
                        error_ = "Invalid HTTP/2 status";
                        return;
                    }
                    status_ = static_cast<int>(parsed.value());
                } else if (field.name == "content-length") {
                    const auto parsed = parse_decimal_u64(field.value.view());
                    if (!parsed) {
                        failed_ = true;
                        error_ = "Invalid HTTP/2 content-length";
                        return;
                    }
                    content_length_ = parsed.value();
                    has_content_length_ = true;
                }
            }
        }

        void on_frame(const http::http2_frame_type type, const http::http2_flag flags, const uint32_t stream_id,
                      const byte_t* payload, const size_t payload_length) {
            if (done_ || failed_) {
                return;
            }
            if (type != http::http2_frame_type::settings && type != http::http2_frame_type::ping &&
                type != http::http2_frame_type::push_promise && type != http::http2_frame_type::goaway &&
                stream_id != stream_id_) {
                return;
            }
            switch (type) {
                case http::http2_frame_type::settings: {
                    const bool ack = (static_cast<uint8_t>(flags) & static_cast<uint8_t>(http::http2_flag::ack)) != 0;
                    if (!ack) {
                        http::http2_settings_frame response;
                        response.ack = true;
                        const auto encoded = http::http2_framer::encode_settings_frame(response);
                        pending_.insert(pending_.end(), encoded.begin(), encoded.end());
                    }
                    break;
                }
                case http::http2_frame_type::ping: {
                    if (payload_length >= 8) {
                        http::http2_ping_frame response;
                        response.ack = true;
                        response.opaque_data = 0;
                        for (size_t i = 0; i < 8; ++i) {
                            response.opaque_data = (response.opaque_data << 8) | payload[i];
                        }
                        const auto encoded = http::http2_framer::encode_ping_frame(response);
                        pending_.insert(pending_.end(), encoded.begin(), encoded.end());
                    }
                    break;
                }
                case http::http2_frame_type::headers: {
                    http::http2_headers_payload parsed;
                    auto error = http::http2_error::no_error;
                    if (!http::http2_framer::parse_headers_payload(flags, payload, payload_length, parsed, error)) {
                        failed_ = true;
                        error_ = "Invalid HTTP/2 HEADERS payload";
                        return;
                    }
                    header_fragment_.insert(header_fragment_.end(), parsed.header_block.begin(),
                                            parsed.header_block.end());
                    if ((static_cast<uint8_t>(flags) & static_cast<uint8_t>(http::http2_flag::end_headers)) != 0) {
                        decode_header_block();
                    }
                    if ((static_cast<uint8_t>(flags) & static_cast<uint8_t>(http::http2_flag::end_stream)) != 0) {
                        done_ = true;
                    }
                    break;
                }
                case http::http2_frame_type::continuation: {
                    header_fragment_.insert(header_fragment_.end(), payload, payload + payload_length);
                    if ((static_cast<uint8_t>(flags) & static_cast<uint8_t>(http::http2_flag::end_headers)) != 0) {
                        decode_header_block();
                    }
                    break;
                }
                case http::http2_frame_type::data: {
                    byte_vector data;
                    uint8_t pad_length = 0;
                    auto error = http::http2_error::no_error;
                    if (!http::http2_framer::parse_data_payload(flags, payload, payload_length, data, pad_length,
                                                                error)) {
                        failed_ = true;
                        error_ = "Invalid HTTP/2 DATA payload";
                        return;
                    }
                    body_.insert(body_.end(), data.begin(), data.end());
                    if (payload_length > 0) {
                        http::http2_window_update_frame update;
                        update.stream_id = stream_id;
                        update.window_size_increment = byte_size(payload_length);
                        auto encoded = http::http2_framer::encode_window_update_frame(update);
                        pending_.insert(pending_.end(), encoded.begin(), encoded.end());
                        update.stream_id = 0;
                        encoded = http::http2_framer::encode_window_update_frame(update);
                        pending_.insert(pending_.end(), encoded.begin(), encoded.end());
                    }
                    if ((static_cast<uint8_t>(flags) & static_cast<uint8_t>(http::http2_flag::end_stream)) != 0) {
                        done_ = true;
                    }
                    break;
                }
                case http::http2_frame_type::push_promise: {
                    if (payload_length >= 4) {
                        const uint32_t promised = (static_cast<uint32_t>(payload[0] & 0x7F) << 24) |
                                                  (static_cast<uint32_t>(payload[1]) << 16) |
                                                  (static_cast<uint32_t>(payload[2]) << 8) |
                                                  static_cast<uint32_t>(payload[3]);
                        http::http2_rst_stream_frame reset;
                        reset.stream_id = promised;
                        reset.error_code = http::http2_error::cancel;
                        const auto encoded = http::http2_framer::encode_rst_stream_frame(reset);
                        pending_.insert(pending_.end(), encoded.begin(), encoded.end());
                    }
                    break;
                }
                case http::http2_frame_type::rst_stream: {
                    failed_ = true;
                    error_ = "HTTP/2 stream reset";
                    break;
                }
                case http::http2_frame_type::goaway: {
                    failed_ = true;
                    error_ = "HTTP/2 connection closed by peer";
                    break;
                }
                default:
                    break;
            }
        }

        http::http2_framer framer_;
        http::hpack_decoder local_decoder_;
        http::hpack_decoder* decoder_{nullptr};
        byte_vector header_fragment_;
        byte_vector pending_;
        byte_vector body_;
        string error_;
        int status_{0};
        uint64_t content_length_{0};
        bool has_content_length_{false};
        bool done_{false};
        bool failed_{false};
        uint32_t stream_id_{1};
    };

    byte_vector build_doh_h2_request(const string_view authority, const string_view path, const byte_vector& query,
                                     const uint32_t stream_id = 1, const bool include_preface = true,
                                     http::hpack_encoder* encoder = nullptr) {
        byte_vector request;
        if (include_preface) {
            request.insert(request.end(), http::http2_client_preface.begin(), http::http2_client_preface.end());

            http::http2_settings_frame settings;
            settings.entries.push_back({http::http2_settings_id::enable_push, 0});
            if (encoder == nullptr) {
                settings.entries.push_back({http::http2_settings_id::header_table_size, 0});
            }
            auto encoded_settings = http::http2_framer::encode_settings_frame(settings);
            request.insert(request.end(), encoded_settings.begin(), encoded_settings.end());
        }

        vector<http::hpack_header_field> headers;
        headers.push_back({":method", "POST"});
        headers.push_back({":scheme", "https"});
        headers.push_back({":authority", authority});
        headers.push_back({":path", path});
        headers.push_back({"content-type", "application/dns-message"});
        headers.push_back({"accept", "application/dns-message"});
        headers.push_back({"user-agent", "NeForce"});
        headers.push_back({"content-length", to_string(query.size())});

        http::hpack_encoder local_encoder(byte_size{});
        http::hpack_encoder& active_encoder = encoder != nullptr ? *encoder : local_encoder;
        http::http2_headers_frame headers_frame;
        headers_frame.stream_id = stream_id;
        headers_frame.header_block = active_encoder.encode(headers);
        headers_frame.end_headers = true;
        headers_frame.end_stream = query.empty();
        auto encoded = http::http2_framer::encode_headers_frame(headers_frame);
        request.insert(request.end(), encoded.begin(), encoded.end());

        if (!query.empty()) {
            http::http2_data_frame data_frame;
            data_frame.stream_id = stream_id;
            data_frame.data = query;
            data_frame.end_stream = true;
            encoded = http::http2_framer::encode_data_frame(data_frame);
            request.insert(request.end(), encoded.begin(), encoded.end());
        }
        return request;
    }

    optional<byte_vector> doh_h2_exchange_sync(ssl_socket& socket, const string& authority, const string& path,
                                               const byte_vector& query, const milliseconds timeout, string* error,
                                               const uint32_t stream_id = 1, const bool include_preface = true,
                                               http::hpack_encoder* encoder = nullptr,
                                               http::hpack_decoder* decoder = nullptr) {
        try {
            const auto request =
                    build_doh_h2_request(authority.view(), path.view(), query, stream_id, include_preface, encoder);
            socket.send_all(memory_view<const char>(reinterpret_cast<const char*>(request.data()), request.size()));
        } catch (...) {
            if (error != nullptr) {
                *error = "HTTP/2 request send failed";
            }
            return none;
        }

        doh_h2_exchange exchange(stream_id, decoder);
        byte_t buffer[8192];
        const auto deadline = steady_clock::now() + timeout;
        while (!exchange.complete() && !exchange.failed() && steady_clock::now() < deadline) {
            const ssize_t received = socket.receive(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
            if (received <= 0) {
                break;
            }
            exchange.feed(buffer, static_cast<size_t>(received));
            auto pending = exchange.take_pending();
            if (!pending.empty()) {
                try {
                    socket.send_all(
                            memory_view<const char>(reinterpret_cast<const char*>(pending.data()), pending.size()));
                } catch (...) {
                    // The response may already be complete when the peer closes the connection
                    // after replying; a failure to flush trailing control frames must not discard it.
                    if (!exchange.complete()) {
                        if (error != nullptr) {
                            *error = "HTTP/2 control frame send failed";
                        }
                        return none;
                    }
                    socket.close();
                }
            }
        }
        if (!exchange.complete() || exchange.failed() || exchange.status() != 200) {
            if (error != nullptr) {
                *error = exchange.error().empty() ? "HTTP/2 DoH response incomplete or non-200" : exchange.error();
            }
            return none;
        }
        return optional<byte_vector>{exchange.body()};
    }

    template <typename T>
    T read_network_be(const byte_vector& data, const size_t offset) {
        if (offset > data.size() || sizeof(T) > data.size() - offset) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("DNS field exceeds buffer"));
        }
        T value;
        memory_copy(&value, &data[offset], sizeof(T));
        return endian::network_to_host(value);
    }

    byte_vector encode_domain_name(string_view domain) {
        if (domain == ".") {
            return byte_vector{0};
        }
        while (!domain.empty() && domain.back() == '.') {
            domain.remove_suffix(1);
        }

        if (domain.empty() || domain.length() > 253) {
            NEFORCE_THROW_EXCEPTION(dns_exception("Invalid domain name length"));
        }

        byte_vector encoded;
        encoded.reserve(domain.length() + 2);

        size_t start = 0;
        size_t pos = 0;

        while ((pos = domain.find('.', start)) != string::npos) {
            const auto len = pos - start;
            if (len == 0 || len > 63) {
                NEFORCE_THROW_EXCEPTION(dns_exception("Invalid label length in domain name"));
            }
            encoded.push_back(static_cast<byte_t>(len));
            encoded.insert(encoded.end(), domain.begin() + start, domain.begin() + pos);
            start = pos + 1;
        }

        if (start < domain.length()) {
            const auto len = domain.length() - start;
            if (len == 0 || len > 63) {
                NEFORCE_THROW_EXCEPTION(dns_exception("Invalid label length in domain name"));
            }
            encoded.push_back(static_cast<byte_t>(len));
            encoded.insert(encoded.end(), domain.begin() + start, domain.end());
        }

        encoded.push_back(0);
        return encoded;
    }

    // RFC 4034 §6.2 canonical form:
    // names in RDATA are uncompressed and lowercased, so the bytes can be fed directly to a signature check.
    byte_vector encode_canonical_name(const string& name) {
        if (name.empty() || name == ".") {
            return byte_vector{0};
        }
        string lowered(name);
        for (char& c: lowered) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
        return encode_domain_name(lowered.view());
    }

    optional<dns_record> parse_ds_trust_anchor(const string& text) {
        const auto tokens = text.split(" \t");
        if (tokens.size() != 4) {
            return none;
        }

        const auto parse_number = [](const string& token, const uint32_t limit, uint32_t& value) {
            if (token.empty()) {
                return false;
            }
            uint64_t result = 0;
            for (const char c: token) {
                if (c < '0' || c > '9') {
                    return false;
                }
                result = result * 10 + static_cast<uint64_t>(c - '0');
                if (result > limit) {
                    return false;
                }
            }
            value = static_cast<uint32_t>(result);
            return true;
        };

        uint32_t key_tag = 0;
        uint32_t algorithm = 0;
        uint32_t digest_type = 0;
        if (!parse_number(tokens[0], 65535, key_tag) || !parse_number(tokens[1], 255, algorithm) ||
            !parse_number(tokens[2], 255, digest_type)) {
            return none;
        }

        const string& hex = tokens[3];
        if (hex.empty()) {
            return none;
        }
        auto digest = from_hex(hex.view());
        if (!digest) {
            return none;
        }
        byte_vector digest_bytes = move(*digest);

        byte_vector rdata;
        rdata.push_back(static_cast<byte_t>((key_tag >> 8) & 0xFF));
        rdata.push_back(static_cast<byte_t>(key_tag & 0xFF));
        rdata.push_back(static_cast<byte_t>(algorithm));
        rdata.push_back(static_cast<byte_t>(digest_type));
        rdata.insert(rdata.end(), digest_bytes.begin(), digest_bytes.end());

        dns_record record;
        record.name = "";
        record.type = dns_record::DS;
        record.class_type = dns_class::internet;
        record.ttl = seconds{0};
        record.data = text;
        record.rdata = move(rdata);
        return optional<dns_record>{move(record)};
    }

    byte_vector build_dns_query(const string_view domain, const dns_record::raw type, const dns_class qclass,
                                const bool rd, const bool edns_enable, const bool dnssec_ok,
                                const uint16_t edns_payload, const vector<dns_edns_option>& edns_options = {}) {
        byte_vector query;
        query.reserve(sizeof(dns_header) + domain.length() + 6 + (edns_enable ? 11 : 0));

        dns_header header{};
        header.id = endian::host_to_network<uint16_t>(generate_dns_resolver_id());
        uint16_t flags = 0x0000; // QR=0, OPCODE=0(QUERY)
        if (rd) {
            flags |= 0x0100; // RD=1
        }
        header.flags = endian::host_to_network<uint16_t>(flags);
        header.qdcount = endian::host_to_network<uint16_t>(1);
        header.arcount = endian::host_to_network<uint16_t>(edns_enable ? 1 : 0);

        query.resize(sizeof(dns_header));
        memory_copy(query.data(), &header, sizeof(dns_header));

        auto encoded_domain = encode_domain_name(domain);
        query.insert(query.end(), encoded_domain.begin(), encoded_domain.end());

        const uint16_t qtype = endian::host_to_network(static_cast<uint16_t>(type));
        const uint16_t qclass_val = endian::host_to_network(static_cast<uint16_t>(qclass));

        query.insert(query.end(), reinterpret_cast<const byte_t*>(&qtype),
                     reinterpret_cast<const byte_t*>(&qtype) + sizeof(qtype));
        query.insert(query.end(), reinterpret_cast<const byte_t*>(&qclass_val),
                     reinterpret_cast<const byte_t*>(&qclass_val) + sizeof(qclass_val));

        if (edns_enable) {
            uint16_t payload_size = edns_payload;
            if (payload_size < 512) {
                payload_size = 512;
            } else if (payload_size > edns::max_udp_payload) {
                payload_size = edns::max_udp_payload;
            }
            // OPT pseudo-RR: NAME = root (0x00)
            query.push_back(0x00);
            // TYPE = OPT (41)
            constexpr auto opt_type = endian::host_to_network<uint16_t>(edns::opt_type);
            query.insert(query.end(), reinterpret_cast<const byte_t*>(&opt_type),
                         reinterpret_cast<const byte_t*>(&opt_type) + sizeof(opt_type));
            // CLASS = UDP payload size
            const auto payload = endian::host_to_network<uint16_t>(payload_size);
            query.insert(query.end(), reinterpret_cast<const byte_t*>(&payload),
                         reinterpret_cast<const byte_t*>(&payload) + sizeof(payload));
            // TTL = extended RCODE(0) | version(0) << 16 | DO bit
            const auto opt_ttl = endian::host_to_network<uint32_t>(dnssec_ok ? edns::do_bit : 0);
            query.insert(query.end(), reinterpret_cast<const byte_t*>(&opt_ttl),
                         reinterpret_cast<const byte_t*>(&opt_ttl) + sizeof(opt_ttl));
            size_t option_bytes = 0;
            for (const auto& option: edns_options) {
                option_bytes += 4 + option.data.size();
            }
            if (option_bytes > 65535) {
                NEFORCE_THROW_EXCEPTION(dns_exception("EDNS options exceed 65535 bytes"));
            }
            const auto rdlength = endian::host_to_network<uint16_t>(static_cast<uint16_t>(option_bytes));
            query.insert(query.end(), reinterpret_cast<const byte_t*>(&rdlength),
                         reinterpret_cast<const byte_t*>(&rdlength) + sizeof(rdlength));
            for (const auto& option: edns_options) {
                const auto code = endian::host_to_network(option.code);
                const auto length = endian::host_to_network(static_cast<uint16_t>(option.data.size()));
                query.insert(query.end(), reinterpret_cast<const byte_t*>(&code),
                             reinterpret_cast<const byte_t*>(&code) + sizeof(code));
                query.insert(query.end(), reinterpret_cast<const byte_t*>(&length),
                             reinterpret_cast<const byte_t*>(&length) + sizeof(length));
                query.insert(query.end(), option.data.begin(), option.data.end());
            }
        }

        return query;
    }

    // Decode a possibly compressed name.
    // Compression pointers must point to a strictly earlier offset (RFC 1035 §4.1.4),
    // which makes cycles impossible without an arbitrary jump limit.
    // `limit` bounds the uncompressed portion of the name so RDATA parsing cannot run into the next resource record.
    string decode_domain_name(const byte_vector& data, size_t& offset,
                              const size_t limit = numeric_traits<size_t>::max()) {
        const size_t message_size = data.size();
        size_t pos = offset;
        size_t next_offset = pos;
        size_t wire_length = 0;
        bool jumped = false;
        bool terminated = false;
        string name;
        name.reserve(64);

        while (pos < message_size) {
            if (!jumped && pos >= limit) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Domain name exceeds buffer"));
            }
            const uint8_t length = data[pos];

            if ((length & 0xC0) == 0xC0) {
                if (pos + 1 >= message_size) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid pointer in domain name"));
                }
                if (!jumped && pos + 1 >= limit) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Domain name exceeds buffer"));
                }
                const size_t pointer = (static_cast<size_t>(length & 0x3F) << 8) | data[pos + 1];
                if (pointer >= message_size) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Pointer exceeds buffer"));
                }
                if (pointer >= pos) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Compression pointer must point backward"));
                }
                if (!jumped) {
                    next_offset = pos + 2;
                }
                jumped = true;
                pos = pointer;
                continue;
            }

            if ((length & 0xC0) != 0) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Reserved label type"));
            }

            if (length == 0) {
                terminated = true;
                ++pos;
                break;
            }

            const size_t label_end = pos + 1 + length;
            const size_t active_limit = jumped ? message_size : limit;
            if (label_end > message_size || label_end > active_limit) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Domain name exceeds buffer"));
            }

            wire_length += static_cast<size_t>(length) + 1;
            if (wire_length + 1 > 255) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Domain name too long"));
            }

            if (!name.empty()) {
                name += '.';
            }
            name.append(reinterpret_cast<const char*>(&data[pos + 1]), length);
            pos = label_end;
        }

        if (!terminated) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Domain name is not terminated"));
        }

        offset = jumped ? next_offset : pos;
        return name;
    }

    string parse_a_record(const byte_vector& rdata) {
        if (rdata.size() != 4) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid A record length"));
        }

        char ip[INET_ADDRSTRLEN];
        if (::inet_ntop(AF_INET, rdata.data(), ip, INET_ADDRSTRLEN) == nullptr) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Failed to parse A record"));
        }

        return {ip};
    }

    string parse_aaaa_record(const byte_vector& rdata) {
        if (rdata.size() != 16) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid AAAA record length"));
        }

        char ip[INET6_ADDRSTRLEN];
        if (::inet_ntop(AF_INET6, rdata.data(), ip, INET6_ADDRSTRLEN) == nullptr) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Failed to parse AAAA record"));
        }

        return {ip};
    }

    string parse_mx_record(const byte_vector& data, size_t offset, const uint16_t rdlength, const size_t rdata_end) {
        if (rdlength < 2) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid MX record length"));
        }
        if (offset + 2 > data.size()) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("MX record exceeds buffer"));
        }

        const auto preference = read_network_be<uint16_t>(data, offset);
        offset += 2;

        const string exchange = decode_domain_name(data, offset, rdata_end);
        return to_string(preference) + " " + exchange;
    }

    string parse_txt_record(const byte_vector& rdata) {
        string result;
        size_t offset = 0;

        while (offset < rdata.size()) {
            const byte_t len = rdata[offset++];

            if (offset + len > rdata.size()) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid TXT record"));
            }

            if (len > 0) {
                result.append(reinterpret_cast<const char*>(rdata.data() + offset), len);
            }
            offset += len;
        }

        return result;
    }

    dns_srv_record parse_srv_record(const byte_vector& data, size_t offset, const uint16_t rdlength,
                                    const size_t rdata_end) {
        if (rdlength < 6) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid SRV record length"));
        }
        if (offset + 6 > data.size()) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("SRV record exceeds buffer"));
        }

        dns_srv_record srv;
        srv.priority = read_network_be<uint16_t>(data, offset);
        offset += 2;
        srv.weight = read_network_be<uint16_t>(data, offset);
        offset += 2;
        srv.port = read_network_be<uint16_t>(data, offset);
        offset += 2;
        srv.target = decode_domain_name(data, offset, rdata_end);
        return srv;
    }

    dns_soa_record parse_soa_record(const byte_vector& data, size_t offset, const uint16_t /*rdlength*/,
                                    const size_t rdata_end) {
        dns_soa_record soa;
        soa.mname = decode_domain_name(data, offset, rdata_end);
        soa.rname = decode_domain_name(data, offset, rdata_end);

        if (rdata_end > data.size() || offset > rdata_end || rdata_end - offset < 20) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("SOA record exceeds buffer"));
        }

        soa.serial = read_network_be<uint32_t>(data, offset);
        offset += 4;
        soa.refresh = seconds{read_network_be<uint32_t>(data, offset)};
        offset += 4;
        soa.retry = seconds{read_network_be<uint32_t>(data, offset)};
        offset += 4;
        soa.expire = seconds{read_network_be<uint32_t>(data, offset)};
        offset += 4;
        soa.minimum = seconds{read_network_be<uint32_t>(data, offset)};
        return soa;
    }

    string bytes_to_hex(const byte_vector& data, const size_t begin = 0) {
        if (begin > data.size()) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Hexadecimal range exceeds buffer"));
        }
        if (begin == data.size()) {
            return {};
        }
        return to_hex(const_byte_view(data.data() + begin, data.size() - begin));
    }

    string parse_dnskey_record(const byte_vector& rdata) {
        if (rdata.size() < 4) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid DNSKEY record length"));
        }
        const auto flags = static_cast<uint16_t>((rdata[0] << 8) | rdata[1]);
        const uint8_t protocol = rdata[2];
        const uint8_t algorithm = rdata[3];
        const byte_vector key(rdata.begin() + 4, rdata.end());
        return to_string(flags) + " " + to_string(protocol) + " " + to_string(algorithm) + " " + base64_encode(key);
    }

    string parse_ds_record(const byte_vector& rdata) {
        if (rdata.size() < 4) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid DS record length"));
        }
        const auto key_tag = static_cast<uint16_t>((rdata[0] << 8) | rdata[1]);
        return to_string(key_tag) + " " + to_string(rdata[2]) + " " + to_string(rdata[3]) + " " +
               bytes_to_hex(rdata, 4);
    }

    string parse_char_string(const byte_vector& data, size_t& offset, const size_t end, const char* what) {
        if (offset >= end || offset >= data.size()) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error(what));
        }
        const size_t length = data[offset++];
        if (offset + length > end || offset + length > data.size()) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error(what));
        }
        string value;
        if (length > 0) {
            value.assign(reinterpret_cast<const char*>(data.data() + offset), length);
        }
        offset += length;
        return value;
    }

    string parse_rrsig_record(const byte_vector& data, size_t offset, const size_t rdata_end) {
        if (rdata_end > data.size() || offset > rdata_end || rdata_end - offset < 18) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid RRSIG record length"));
        }
        const auto type_covered = read_network_be<uint16_t>(data, offset);
        const auto algorithm = data[offset + 2];
        const auto labels = data[offset + 3];
        const auto original_ttl = read_network_be<uint32_t>(data, offset + 4);
        const auto expiration = read_network_be<uint32_t>(data, offset + 8);
        const auto inception = read_network_be<uint32_t>(data, offset + 12);
        const auto key_tag = read_network_be<uint16_t>(data, offset + 16);
        offset += 18;
        const string signer = decode_domain_name(data, offset, rdata_end);
        if (offset > rdata_end) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("RRSIG signer exceeds RDATA"));
        }
        const byte_vector signature(data.begin() + static_cast<ptrdiff_t>(offset),
                                    data.begin() + static_cast<ptrdiff_t>(rdata_end));
        return to_string(type_covered) + " " + to_string(algorithm) + " " + to_string(labels) + " " +
               to_string(original_ttl) + " " + to_string(expiration) + " " + to_string(inception) + " " +
               to_string(key_tag) + " " + signer + " " + base64_encode(signature);
    }

    string parse_nsec_record(const byte_vector& data, size_t offset, const size_t rdata_end) {
        const string next = decode_domain_name(data, offset, rdata_end);
        if (offset > rdata_end) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("NSEC next name exceeds RDATA"));
        }
        const byte_vector bitmap(data.begin() + static_cast<ptrdiff_t>(offset),
                                 data.begin() + static_cast<ptrdiff_t>(rdata_end));
        return next + " " + bytes_to_hex(bitmap);
    }

    string parse_caa_record(const byte_vector& rdata) {
        if (rdata.size() < 2) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid CAA record length"));
        }
        const size_t tag_length = rdata[1];
        if (tag_length == 0) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("CAA tag must not be empty"));
        }
        if (2 + tag_length > rdata.size()) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("CAA tag exceeds RDATA"));
        }
        for (size_t i = 0; i < tag_length; ++i) {
            const auto c = static_cast<char>(rdata[2 + i]);
            if (!is_alpha_or_digit(c)) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("CAA tag must be alphanumeric"));
            }
        }
        const string tag(reinterpret_cast<const char*>(&rdata[2]), tag_length);
        const string value(reinterpret_cast<const char*>(rdata.data() + 2 + tag_length), rdata.size() - 2 - tag_length);
        return to_string(rdata[0]) + " " + tag + " " + value;
    }

    string parse_naptr_record(const byte_vector& data, size_t offset, const size_t rdata_end) {
        if (rdata_end > data.size() || offset > rdata_end || rdata_end - offset < 4) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid NAPTR record length"));
        }
        const auto order = read_network_be<uint16_t>(data, offset);
        const auto preference = read_network_be<uint16_t>(data, offset + 2);
        offset += 4;
        const string flags = parse_char_string(data, offset, rdata_end, "NAPTR flags exceed RDATA");
        const string services = parse_char_string(data, offset, rdata_end, "NAPTR services exceed RDATA");
        const string regexp = parse_char_string(data, offset, rdata_end, "NAPTR regexp exceeds RDATA");
        string replacement = decode_domain_name(data, offset, rdata_end);
        if (replacement.empty()) {
            replacement = ".";
        }
        return to_string(order) + " " + to_string(preference) + " " + flags + " " + services + " " + regexp + " " +
               replacement;
    }

    string parse_tlsa_record(const byte_vector& rdata) {
        if (rdata.size() < 3) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid TLSA record length"));
        }
        return to_string(rdata[0]) + " " + to_string(rdata[1]) + " " + to_string(rdata[2]) + " " +
               bytes_to_hex(rdata, 3);
    }

    void validate_svcb_parameters(const byte_vector& data, const size_t begin, const size_t end) {
        size_t offset = begin;
        uint16_t previous_key = 0;
        bool first = true;
        while (offset < end) {
            if (end - offset < 4) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Truncated SVCB parameter header"));
            }
            const auto key = read_network_be<uint16_t>(data, offset);
            const auto length = read_network_be<uint16_t>(data, offset + 2);
            offset += 4;
            if (length > end - offset) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("SVCB parameter exceeds RDATA"));
            }
            if (!first && key <= previous_key) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("SVCB parameters must be strictly increasing"));
            }
            if (key == 0) {
                if (length < 2 || (length % 2) != 0) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid SVCB mandatory parameter"));
                }
                uint16_t last = 0;
                for (size_t i = 0; i < length; i += 2) {
                    const auto required = read_network_be<uint16_t>(data, offset + i);
                    if (required <= last || required == 0) {
                        NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid SVCB mandatory key list"));
                    }
                    last = required;
                }
            } else if (key == 1) {
                if (length == 0) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Empty SVCB alpn parameter"));
                }
            } else if (key == 2) {
                if (length != 0) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("SVCB no-default-alpn must be empty"));
                }
            } else if (key == 3) {
                if (length != 2) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("SVCB port must be two bytes"));
                }
            } else if (key == 4) {
                if (length == 0 || (length % 4) != 0) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid SVCB ipv4hint length"));
                }
            } else if (key == 6) {
                if (length == 0 || (length % 16) != 0) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid SVCB ipv6hint length"));
                }
            }
            previous_key = key;
            first = false;
            offset += length;
        }
    }

    string parse_svcb_record(const byte_vector& data, size_t offset, const size_t rdata_end) {
        if (rdata_end > data.size() || offset > rdata_end || rdata_end - offset < 2) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Invalid SVCB record length"));
        }
        const auto priority = read_network_be<uint16_t>(data, offset);
        offset += 2;
        string target = decode_domain_name(data, offset, rdata_end);
        if (target.empty()) {
            target = ".";
        }
        if (offset > rdata_end) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("SVCB target exceeds RDATA"));
        }
        validate_svcb_parameters(data, offset, rdata_end);
        const byte_vector params(data.begin() + static_cast<ptrdiff_t>(offset),
                                 data.begin() + static_cast<ptrdiff_t>(rdata_end));
        return to_string(priority) + " " + target + " " + bytes_to_hex(params);
    }

    void parse_opt_record(const byte_vector& data, size_t& offset, dns_query_result& result) {
        // NAME must be root (0x00) for OPT record
        if (offset >= data.size()) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Incomplete OPT record"));
        }
        if (data[offset] != 0x00) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("OPT record name must be root"));
        }
        offset++;

        if (offset + 10 > data.size()) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Incomplete OPT record"));
        }

        const auto opt_type = read_network_be<uint16_t>(data, offset);
        if (opt_type != edns::opt_type) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Expected OPT record type 41"));
        }
        offset += 2;

        result.udp_payload_size = read_network_be<uint16_t>(data, offset);
        offset += 2;

        const auto opt_ttl = read_network_be<uint32_t>(data, offset);
        offset += 4;

        result.extended_rcode = (opt_ttl >> edns::ext_rcode_shift) & 0xFF;
        result.edns_version = (opt_ttl >> edns::version_shift) & 0xFF;
        result.dnssec_ok = (opt_ttl & edns::do_bit) != 0;
        if (result.edns_version > edns::version && result.extended_rcode == 0) {
            // RFC 6891 §6.1.3: unsupported EDNS version is reported as BADVERS (16).
            result.extended_rcode = 1;
        }

        const auto rdlength = read_network_be<uint16_t>(data, offset);
        offset += 2;

        if (offset + rdlength > data.size()) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("OPT RDATA exceeds buffer"));
        }

        const size_t opt_end = offset + rdlength;
        while (offset < opt_end) {
            if (opt_end - offset < 4) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Truncated EDNS option header"));
            }
            dns_edns_option option;
            option.code = read_network_be<uint16_t>(data, offset);
            const auto option_length = read_network_be<uint16_t>(data, offset + 2);
            offset += 4;
            if (option_length > opt_end - offset) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("EDNS option exceeds RDATA"));
            }
            option.data.assign(data.begin() + static_cast<ptrdiff_t>(offset),
                               data.begin() + static_cast<ptrdiff_t>(offset + option_length));
            offset += option_length;
            result.edns_options.push_back(move(option));
        }
    }

    dns_record parse_resource_record(const byte_vector& data, size_t& offset) {
        dns_record record;
        record.name = decode_domain_name(data, offset);

        if (offset + 10 > data.size()) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Incomplete resource record"));
        }

        record.type = static_cast<dns_record::raw>(read_network_be<uint16_t>(data, offset));
        offset += 2;

        record.class_type = static_cast<dns_class>(read_network_be<uint16_t>(data, offset));
        offset += 2;

        const auto ttl_wire = read_network_be<uint32_t>(data, offset);
        record.ttl = seconds{ttl_wire > 0x7FFFFFFFU ? 0 : ttl_wire};
        offset += 4;

        const auto rdlength = read_network_be<uint16_t>(data, offset);
        offset += 2;

        if (offset + rdlength > data.size()) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("RDATA exceeds buffer"));
        }

        const size_t rdata_begin = offset;
        const size_t rdata_end = offset + rdlength;
        byte_vector rdata(data.begin() + offset, data.begin() + offset + rdlength);
        size_t rdata_offset = rdata_begin;
        record.rdata = rdata;

        try {
            switch (record.type) {
                case dns_record::A: {
                    record.data = parse_a_record(rdata);
                    break;
                }
                case dns_record::AAAA: {
                    record.data = parse_aaaa_record(rdata);
                    break;
                }
                case dns_record::CNAME:
                case dns_record::NS:
                case dns_record::PTR: {
                    record.data = decode_domain_name(data, rdata_offset, rdata_end);
                    record.rdata = encode_canonical_name(record.data);
                    break;
                }
                case dns_record::MX: {
                    record.data = parse_mx_record(data, rdata_offset, rdlength, rdata_end);
                    size_t exchange_offset = rdata_begin + 2;
                    const string exchange = decode_domain_name(data, exchange_offset, rdata_end);
                    record.rdata.assign(rdata.begin(), rdata.begin() + 2);
                    const auto encoded = encode_canonical_name(exchange);
                    record.rdata.insert(record.rdata.end(), encoded.begin(), encoded.end());
                    break;
                }
                case dns_record::TXT: {
                    record.data = parse_txt_record(rdata);
                    break;
                }
                case dns_record::SRV: {
                    const auto srv = parse_srv_record(data, rdata_offset, rdlength, rdata_end);
                    record.data = to_string(srv.priority) + " " + to_string(srv.weight) + " " + to_string(srv.port) +
                                  " " + srv.target;
                    record.rdata.assign(rdata.begin(), rdata.begin() + 6);
                    const auto encoded = encode_canonical_name(srv.target);
                    record.rdata.insert(record.rdata.end(), encoded.begin(), encoded.end());
                    break;
                }
                case dns_record::SOA: {
                    const auto soa = parse_soa_record(data, rdata_offset, rdlength, rdata_end);
                    record.data = soa.mname + " " + soa.rname + " " + to_string(soa.serial) + " " +
                                  to_string(soa.refresh.count()) + " " + to_string(soa.retry.count()) + " " +
                                  to_string(soa.expire.count()) + " " + to_string(soa.minimum.count());
                    const auto mname = encode_canonical_name(soa.mname);
                    const auto rname = encode_canonical_name(soa.rname);
                    record.rdata.clear();
                    record.rdata.insert(record.rdata.end(), mname.begin(), mname.end());
                    record.rdata.insert(record.rdata.end(), rname.begin(), rname.end());
                    record.rdata.insert(record.rdata.end(), rdata.end() - 20, rdata.end());
                    break;
                }
                case dns_record::HINFO: {
                    const auto value = records::parse_hinfo(record);
                    record.data = value.cpu + " " + value.os;
                    break;
                }
                case dns_record::SSHFP: {
                    const auto value = records::parse_sshfp(record);
                    record.data = to_string(static_cast<uint32_t>(value.algorithm)) + " " +
                                  to_string(static_cast<uint32_t>(value.fingerprint_type)) + " " + value.fingerprint;
                    break;
                }
                case dns_record::URI: {
                    const auto value = records::parse_uri(record);
                    record.data = to_string(static_cast<uint32_t>(value.priority)) + " " +
                                  to_string(static_cast<uint32_t>(value.weight)) + " " + value.target;
                    break;
                }
                case dns_record::NSEC3: {
                    const auto value = records::parse_nsec3(record);
                    record.data = to_string(static_cast<uint32_t>(value.hash_algorithm)) + " " +
                                  to_string(static_cast<uint32_t>(value.flags)) + " " +
                                  to_string(static_cast<uint32_t>(value.iterations)) + " " + value.salt + " " +
                                  value.next + " " + bytes_to_hex(value.bitmap);
                    break;
                }
                case dns_record::NSEC3PARAM: {
                    const auto value = records::parse_nsec3param(record);
                    record.data = to_string(static_cast<uint32_t>(value.hash_algorithm)) + " " +
                                  to_string(static_cast<uint32_t>(value.flags)) + " " +
                                  to_string(static_cast<uint32_t>(value.iterations)) + " " + value.salt;
                    break;
                }
                case dns_record::SIG: {
                    const auto value = records::parse_sig(record);
                    record.data = to_string(static_cast<uint32_t>(value.type_covered)) + " " +
                                  to_string(static_cast<uint32_t>(value.algorithm)) + " " +
                                  to_string(static_cast<uint32_t>(value.labels)) + " " + to_string(value.original_ttl) +
                                  " " + to_string(value.expiration) + " " + to_string(value.inception) + " " +
                                  to_string(static_cast<uint32_t>(value.key_tag)) + " " + value.signer + " " +
                                  base64_encode(value.signature);
                    break;
                }
                case dns_record::DNSKEY: {
                    record.data = parse_dnskey_record(rdata);
                    break;
                }
                case dns_record::DS: {
                    record.data = parse_ds_record(rdata);
                    break;
                }
                case dns_record::RRSIG: {
                    record.data = parse_rrsig_record(data, rdata_offset, rdata_end);
                    size_t signer_offset = rdata_begin + 18;
                    const string signer = decode_domain_name(data, signer_offset, rdata_end);
                    record.rdata.assign(rdata.begin(), rdata.begin() + 18);
                    const auto encoded = encode_canonical_name(signer);
                    record.rdata.insert(record.rdata.end(), encoded.begin(), encoded.end());
                    record.rdata.insert(record.rdata.end(), data.begin() + static_cast<ptrdiff_t>(signer_offset),
                                        data.begin() + static_cast<ptrdiff_t>(rdata_end));
                    break;
                }
                case dns_record::NSEC: {
                    record.data = parse_nsec_record(data, rdata_offset, rdata_end);
                    size_t next_offset = rdata_begin;
                    const string next = decode_domain_name(data, next_offset, rdata_end);
                    record.rdata = encode_canonical_name(next);
                    record.rdata.insert(record.rdata.end(), data.begin() + static_cast<ptrdiff_t>(next_offset),
                                        data.begin() + static_cast<ptrdiff_t>(rdata_end));
                    break;
                }
                case dns_record::CAA: {
                    record.data = parse_caa_record(rdata);
                    break;
                }
                case dns_record::NAPTR: {
                    record.data = parse_naptr_record(data, rdata_offset, rdata_end);
                    size_t probe = rdata_begin + 4;
                    parse_char_string(data, probe, rdata_end, "NAPTR flags exceed RDATA");
                    parse_char_string(data, probe, rdata_end, "NAPTR services exceed RDATA");
                    parse_char_string(data, probe, rdata_end, "NAPTR regexp exceeds RDATA");
                    const string replacement = decode_domain_name(data, probe, rdata_end);
                    record.rdata.assign(rdata.begin(), rdata.begin() + static_cast<ptrdiff_t>(probe - rdata_begin));
                    const auto encoded = encode_canonical_name(replacement);
                    record.rdata.insert(record.rdata.end(), encoded.begin(), encoded.end());
                    break;
                }
                case dns_record::TLSA: {
                    record.data = parse_tlsa_record(rdata);
                    break;
                }
                case dns_record::SVCB:
                case dns_record::HTTPS: {
                    record.data = parse_svcb_record(data, rdata_offset, rdata_end);
                    size_t target_offset = rdata_begin + 2;
                    const string target = decode_domain_name(data, target_offset, rdata_end);
                    record.rdata.assign(rdata.begin(), rdata.begin() + 2);
                    const auto encoded = encode_canonical_name(target);
                    record.rdata.insert(record.rdata.end(), encoded.begin(), encoded.end());
                    record.rdata.insert(record.rdata.end(), data.begin() + static_cast<ptrdiff_t>(target_offset),
                                        data.begin() + static_cast<ptrdiff_t>(rdata_end));
                    break;
                }
                default: {
                    record.data = to_hex(rdata);
                    break;
                }
            }
        } catch (...) {
            offset += rdlength;
            throw;
        }

        offset += rdlength;
        return record;
    }

    dns_query_result parse_dns_response(const byte_vector& response, const uint16_t expected_id,
                                        const string_view expected_question) {
        if (response.size() < sizeof(dns_header)) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Response too short"));
        }

        dns_query_result result;
        dns_header header;
        memory_copy(&header, response.data(), sizeof(dns_header));

        header.id = endian::network_to_host<uint16_t>(header.id);
        header.flags = endian::network_to_host<uint16_t>(header.flags);
        header.qdcount = endian::network_to_host<uint16_t>(header.qdcount);
        header.ancount = endian::network_to_host<uint16_t>(header.ancount);
        header.nscount = endian::network_to_host<uint16_t>(header.nscount);
        header.arcount = endian::network_to_host<uint16_t>(header.arcount);

        if ((header.flags & 0x8000) == 0) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("QR bit not set in DNS response"));
        }
        if (((header.flags >> 11) & 0x0F) != 0) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Unexpected DNS opcode in response"));
        }
        if ((header.flags & 0x0040) != 0) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Reserved Z bit set in DNS response"));
        }
        if (!expected_question.empty() && header.qdcount != 1) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("DNS response question count must be one"));
        }

        if (expected_id != 0 && header.id != expected_id) {
            NEFORCE_THROW_EXCEPTION(dns_exception::parse_error(
                    format("Response ID mismatch: expected {}, got {}", expected_id, header.id)));
        }

        result.response_code = static_cast<dns_response>(header.flags & 0x000F);
        result.authoritative = (header.flags & 0x0400) != 0;
        result.truncated = (header.flags & 0x0200) != 0;
        result.recursive_available = (header.flags & 0x0080) != 0;
        result.authenticated_data = (header.flags & 0x0020) != 0;
        result.checking_disabled = (header.flags & 0x0010) != 0;

        size_t offset = sizeof(dns_header);

        for (uint16_t i = 0; i < header.qdcount; ++i) {
            if (i == 0 && !expected_question.empty()) {
                // 0x20 validation:
                // the response must echo the exact randomized-case QNAME we sent (case-sensitive compare).
                const string decoded = decode_domain_name(response, offset);
                string expected(expected_question);
                while (!expected.empty() && expected.back() == '.') {
                    expected.pop_back();
                }
                if (decoded != expected) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("0x20 question case mismatch in DNS response"));
                }
            } else {
                decode_domain_name(response, offset);
            }
            if (offset + 4 > response.size()) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Question section exceeds buffer"));
            }
            offset += 4;
        }

        result.answers.reserve(header.ancount);
        for (uint16_t i = 0; i < header.ancount; ++i) {
            auto record = parse_resource_record(response, offset);
            if (record.effective_type() == edns::opt_type) {
                NEFORCE_THROW_EXCEPTION(
                        dns_exception::parse_error("OPT record is only allowed in the additional section"));
            }
            result.answers.push_back(move(record));
        }

        result.authorities.reserve(header.nscount);
        for (uint16_t i = 0; i < header.nscount; ++i) {
            auto record = parse_resource_record(response, offset);
            if (record.effective_type() == edns::opt_type) {
                NEFORCE_THROW_EXCEPTION(
                        dns_exception::parse_error("OPT record is only allowed in the additional section"));
            }
            result.authorities.push_back(move(record));
        }

        bool opt_seen = false;
        for (uint16_t i = 0; i < header.arcount; ++i) {
            const size_t name_start = offset;
            decode_domain_name(response, offset);

            if (offset + 2 > response.size()) {
                NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Additional section exceeds buffer"));
            }

            const uint16_t rtype = endian::read_be16(&response[offset]);

            if (rtype == edns::opt_type) {
                if (opt_seen) {
                    NEFORCE_THROW_EXCEPTION(dns_exception::parse_error("Multiple OPT records"));
                }
                opt_seen = true;
                offset = name_start;
                parse_opt_record(response, offset, result);
            } else {
                offset = name_start;
                result.additional.push_back(parse_resource_record(response, offset));
            }
        }

        return result;
    }

    string create_cache_key(const string_view domain, const dns_record::raw type, const dns_class qclass,
                            const vector<dns_edns_option>* options = nullptr) {
        string normalized(domain);
        while (!normalized.empty() && normalized.back() == '.') {
            normalized.pop_back();
        }
        for (char& c: normalized) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
        string key = normalized + "_" + to_string(static_cast<int>(type)) + "_" + to_string(static_cast<int>(qclass));
        if (options != nullptr) {
            for (const auto& option: *options) {
                if (option.code == edns::client_subnet) {
                    key += "_ecs_" + bytes_to_hex(option.data);
                }
            }
        }
        return key;
    }

#ifdef NEFORCE_STANDARD_20
    struct current_cancellation_slot {
        cancellation_slot slot_;

        NEFORCE_NODISCARD bool await_ready() const noexcept { return false; }

        template <typename Promise>
        bool await_suspend(coroutine_handle<Promise> handle) {
            slot_ = handle.promise().make_cancellation_slot();
            return false;
        }

        NEFORCE_NODISCARD cancellation_slot await_resume() { return move(slot_); }
    };
#endif

    string iterative_normalize(const string_view name) {
        string value(name);
        while (!value.empty() && value.back() == '.') {
            value.pop_back();
        }
        for (char& c: value) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
        return value;
    }

    string iterative_normalize(const string& name) { return iterative_normalize(name.view()); }

    bool iterative_name_equal(const string& left, const string& right) {
        const string a = iterative_normalize(left.view());
        const string b = iterative_normalize(right.view());
        return a == b;
    }

    bool iterative_is_subdomain(const string& name, const string& zone) {
        const string child = iterative_normalize(name.view());
        const string parent = iterative_normalize(zone.view());
        if (parent.empty()) {
            return true;
        }
        if (child.size() < parent.size()) {
            return false;
        }
        if (child.size() == parent.size()) {
            return child == parent;
        }
        if (child[child.size() - parent.size() - 1] != '.') {
            return false;
        }
        for (size_t i = 0; i < parent.size(); ++i) {
            if (child[child.size() - parent.size() + i] != parent[i]) {
                return false;
            }
        }
        return true;
    }

    size_t iterative_label_count(const string& name) {
        const string value = iterative_normalize(name.view());
        if (value.empty()) {
            return 0;
        }
        size_t count = 1;
        for (const char c: value) {
            if (c == '.') {
                ++count;
            }
        }
        return count;
    }

    string iterative_minimized_name(const string& current, const string& zone) {
        string name = iterative_normalize(current.view());
        const string known = iterative_normalize(zone.view());
        if (name.empty()) {
            return name;
        }
        vector<string> labels;
        size_t start = 0;
        while (start <= name.size()) {
            const size_t dot = name.find('.', start);
            const size_t end = dot == string::npos ? name.size() : dot;
            labels.push_back(name.substr(start, end - start));
            if (dot == string::npos) {
                break;
            }
            start = dot + 1;
        }
        if (known.empty()) {
            return labels.back() + ".";
        }
        const size_t known_labels = iterative_label_count(known);
        if (labels.size() <= known_labels) {
            return name;
        }
        const size_t first = labels.size() - known_labels - 1;
        if (first == 0) {
            return name;
        }
        string result;
        for (size_t i = first; i < labels.size(); ++i) {
            if (!result.empty()) {
                result.push_back('.');
            }
            result += labels[i];
        }
        return result + ".";
    }

    vector<string> default_root_server_addresses() {
        return {"198.41.0.4",   "199.9.14.201", "192.33.4.12",   "199.7.91.13",   "192.203.230.10",
                "192.5.5.241",  "192.112.36.4", "198.97.190.53", "192.36.148.17", "192.58.128.30",
                "193.0.14.129", "199.7.83.42",  "202.12.27.33"};
    }

    vector<ip_address> iterative_server_list(const vector<string>& names, const ports port) {
        vector<ip_address> servers;
        for (const auto& name: names) {
            if (const auto address = ip_address::parse(name, port)) {
                servers.push_back(*address);
            }
        }
        return servers;
    }

    optional<dns_query_result> iterative_tcp_query(const ip_address& server, const byte_vector& query,
                                                   const uint16_t query_id, const string_view case_pattern,
                                                   const milliseconds timeout) {
        tcp_socket socket;
        try {
            socket.open();
            if (!socket.connect(server, timeout)) {
                return none;
            }
            socket.set_receive_timeout(timeout);
            socket.set_send_timeout(timeout);

            byte_t length_prefix[2] = {static_cast<byte_t>((query.size() >> 8) & 0xFF),
                                       static_cast<byte_t>(query.size() & 0xFF)};
            socket.send_all(memory_view<const char>(reinterpret_cast<const char*>(length_prefix), 2));
            socket.send_all(memory_view<const char>(reinterpret_cast<const char*>(query.data()), query.size()));

            byte_t response_length[2] = {};
            size_t received = 0;
            while (received < 2) {
                const ssize_t n = socket.receive(
                        memory_view<char>(reinterpret_cast<char*>(response_length) + received, 2 - received));
                if (n <= 0) {
                    return none;
                }
                received += static_cast<size_t>(n);
            }
            const size_t body_size = (static_cast<size_t>(response_length[0]) << 8) | response_length[1];
            if (body_size < sizeof(dns_header)) {
                return none;
            }
            byte_vector response(body_size);
            received = 0;
            while (received < body_size) {
                const ssize_t n = socket.receive(
                        memory_view<char>(reinterpret_cast<char*>(response.data()) + received, body_size - received));
                if (n <= 0) {
                    return none;
                }
                received += static_cast<size_t>(n);
            }
            socket.close();
            return dns_resolver::parse_response(response, query_id, case_pattern);
        } catch (...) {
            return none;
        }
    }

    optional<dns_query_result> iterative_udp_query(const ip_address& server, const string_view domain,
                                                   const dns_record::raw type, const dns_class qclass,
                                                   const milliseconds timeout, const bool dnssec_ok,
                                                   const uint16_t payload, const vector<dns_edns_option>& options) {
        const string case_pattern = randomize_case_pattern(domain, true);
        const byte_vector query = dns_resolver::build_query(domain, type, qclass, false, true, dnssec_ok, payload,
                                                            case_pattern.view(), options);
        const uint16_t query_id = endian::read_be16(query.data());

        udp_socket socket;
        try {
            socket.open(server.is_ipv6() ? ip_family::inet6 : ip_family::inet4);
            socket.bind(ip_address::any(ports{}, socket.address_family()));
            socket.set_receive_timeout(timeout);
        } catch (...) {
            return none;
        }

        for (int attempt = 0; attempt < 2; ++attempt) {
            try {
                socket.send_to(memory_view<const char>(reinterpret_cast<const char*>(query.data()), query.size()),
                               server);
            } catch (...) {
                return none;
            }

            const auto deadline = steady_clock::now() + timeout;
            while (steady_clock::now() < deadline) {
                try {
                    byte_vector buffer(65535);
                    const auto received = socket.receive_from(
                            memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
                    if (received.first <= 0 || received.second != server) {
                        continue;
                    }
                    buffer.resize(static_cast<size_t>(received.first));
                    auto result = dns_resolver::parse_response(buffer, query_id, case_pattern.view());
                    if (result.truncated) {
                        return iterative_tcp_query(server, query, query_id, case_pattern.view(), timeout);
                    }
                    return optional<dns_query_result>{move(result)};
                } catch (...) {
                    break;
                }
            }
        }
        return none;
    }

    vector<ip_address> iterative_extract_addresses(const vector<dns_record>& records, const string& target,
                                                   const ports port) {
        vector<ip_address> addresses;
        for (const auto& record: records) {
            if ((record.type != dns_record::A && record.type != dns_record::AAAA) ||
                !iterative_name_equal(record.name, target)) {
                continue;
            }
            if (const auto address = ip_address::parse(record.data, port)) {
                bool duplicate = false;
                for (const auto& existing: addresses) {
                    if (existing == *address) {
                        duplicate = true;
                        break;
                    }
                }
                if (!duplicate) {
                    addresses.push_back(*address);
                }
            }
        }
        return addresses;
    }

#ifdef NEFORCE_STANDARD_20
    struct tcp_exchange_state {
        unique_ptr<tcp_socket> socket;
        byte_vector request;
        byte_t len_buf[2]{0, 0};
        byte_vector response;
        uint16_t response_len{0};
        uint16_t query_id{0};
        string expected_question;
        ip_address endpoint;

        ~tcp_exchange_state() {
            if (socket && socket->is_open()) {
                socket->close();
            }
        }
    };

    task<result<dns_query_result>> tcp_exchange(shared_ptr<tcp_exchange_state> state, cancellation_slot slot) {
        state->socket = make_unique<tcp_socket>();
        state->socket->open();
        if (!state->socket->is_open()) {
            co_return unexpected(make_error_code(errc::io_error));
        }

        const auto connected = co_await state->socket->async_connect(state->endpoint, slot);
        if (!connected) {
            co_return unexpected(connected.error());
        }

        const auto written = co_await async_write(
                *state->socket,
                memory_view<const char>(reinterpret_cast<const char*>(state->request.data()), state->request.size()),
                slot);
        if (!written) {
            co_return unexpected(written.error());
        }
        if (*written != state->request.size()) {
            co_return unexpected(make_error_code(errc::io_error));
        }

        const auto len_read = co_await async_read(
                *state->socket, memory_view<char>(reinterpret_cast<char*>(state->len_buf), sizeof(state->len_buf)),
                slot);
        if (!len_read) {
            co_return unexpected(len_read.error());
        }
        if (*len_read != sizeof(state->len_buf)) {
            co_return unexpected(make_error_code(errc::protocol_error));
        }

        state->response_len = endian::read_be16(state->len_buf);
        if (state->response_len == 0) {
            co_return unexpected(make_error_code(errc::protocol_error));
        }
        state->response.resize(state->response_len);

        const auto body_read = co_await async_read(
                *state->socket,
                memory_view<char>(reinterpret_cast<char*>(state->response.data()), state->response.size()), slot);
        if (!body_read) {
            co_return unexpected(body_read.error());
        }
        if (*body_read != state->response.size()) {
            co_return unexpected(make_error_code(errc::protocol_error));
        }

        try {
            co_return dns_resolver::parse_response(state->response, state->query_id, state->expected_question.view());
        } catch (const exception&) {
            co_return unexpected(make_error_code(errc::protocol_error));
        }
    }

    task<result<byte_vector>> async_read_dns_body(stream& socket, cancellation_slot slot) {
        byte_t length[2]{0, 0};
        auto length_read = co_await async_read(socket, memory_view<char>(reinterpret_cast<char*>(length), 2), slot);
        if (!length_read) {
            co_return unexpected(length_read.error());
        }
        if (*length_read != 2) {
            co_return unexpected(error_code{static_cast<int>(network_errc::parse_error), network_category()});
        }
        const size_t body_size = (static_cast<size_t>(length[0]) << 8) | length[1];
        if (body_size < sizeof(dns_header)) {
            co_return unexpected(error_code{static_cast<int>(network_errc::parse_error), network_category()});
        }
        byte_vector body(body_size);
        auto body_read =
                co_await async_read(socket, memory_view<char>(reinterpret_cast<char*>(body.data()), body.size()), slot);
        if (!body_read) {
            co_return unexpected(body_read.error());
        }
        if (*body_read != body.size()) {
            co_return unexpected(error_code{static_cast<int>(network_errc::parse_error), network_category()});
        }
        co_return body;
    }

    task<result<size_t>> async_write_all(stream& socket, const memory_view<const char> data, cancellation_slot slot) {
        size_t written = 0;
        while (written < data.size()) {
            auto result = co_await socket.async_write_some(
                    memory_view<const char>(data.data() + written, data.size() - written), slot);
            if (!result) {
                co_return unexpected(result.error());
            }
            if (*result == 0) {
                co_return unexpected(error_code{static_cast<int>(network_errc::network_error), network_category()});
            }
            written += *result;
        }
        co_return written;
    }
#endif

    optional<byte_vector> extract_doh_http1_body(const string_view response, string* error) {
        const size_t header_end = response.find("\r\n\r\n");
        if (header_end == string::npos) {
            if (error != nullptr) {
                *error = "DoH response has no HTTP header";
            }
            return none;
        }
        const string head = response.head(header_end + 4);
        const string lower = head.lowercase();
        if (!head.contains(" 200 ")) {
            if (error != nullptr) {
                *error = "DoH server returned a non-200 response";
            }
            return none;
        }

        byte_vector body;
        const size_t body_start = header_end + 4;
        if (lower.contains("transfer-encoding:") && lower.find("chunked") != string::npos) {
            size_t position = body_start;
            while (position < response.size()) {
                const size_t line_end = response.find("\r\n", position);
                if (line_end == string::npos) {
                    if (error != nullptr) {
                        *error = "DoH chunk header is truncated";
                    }
                    return none;
                }
                const string line = response.substr(position, line_end - position);
                const size_t semicolon = line.find(';');
                const string_view size_text = line.view(0, semicolon == string::npos ? line.size() : semicolon);
                uint64_t chunk_size = 0;
                for (const char c: size_text) {
                    const int digit = c >= '0' && c <= '9'   ? c - '0'
                                      : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                      : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                             : -1;
                    if (digit < 0) {
                        if (error != nullptr) {
                            *error = "Invalid DoH chunk size";
                        }
                        return none;
                    }
                    chunk_size = chunk_size * 16 + static_cast<uint64_t>(digit);
                }
                position = line_end + 2;
                if (chunk_size == 0) {
                    break;
                }
                if (chunk_size > response.size() - position) {
                    if (error != nullptr) {
                        *error = "DoH chunk exceeds body";
                    }
                    return none;
                }
                body.insert(body.end(), response.data() + position, response.data() + position + chunk_size);
                position += static_cast<size_t>(chunk_size);
                if (position + 2 > response.size() || response[position] != '\r' || response[position + 1] != '\n') {
                    if (error != nullptr) {
                        *error = "DoH chunk is not terminated";
                    }
                    return none;
                }
                position += 2;
            }
        } else {
            const size_t content_length = lower.find("content-length:");
            size_t length = response.size() - body_start;
            if (content_length != string::npos) {
                const size_t value_start = content_length + 15;
                const size_t value_end = lower.find("\r\n", value_start);
                const string_view value = value_end == string::npos ? lower.view(value_start)
                                                                    : lower.view(value_start, value_end - value_start);
                const auto parsed = parse_decimal_u64(value);
                if (!parsed) {
                    if (error != nullptr) {
                        *error = "Invalid DoH content-length";
                    }
                    return none;
                }
                if (parsed.value() > static_cast<uint64_t>(response.size() - body_start)) {
                    if (error != nullptr) {
                        *error = "DoH body is incomplete";
                    }
                    return none;
                }
                length = static_cast<size_t>(parsed.value());
            }
            body.assign(response.data() + body_start, response.data() + body_start + length);
        }

        if (body.empty()) {
            if (error != nullptr) {
                *error = "DoH response body is empty";
            }
            return none;
        }
        return optional<byte_vector>{move(body)};
    }
#ifdef NEFORCE_STANDARD_20
#endif
} // namespace


struct dns_resolver::async_doh_h2_connection {
    shared_ptr<ssl_socket> socket;
    unique_ptr<http::hpack_encoder> encoder;
    unique_ptr<http::hpack_decoder> decoder;
    uint32_t next_stream{1};
    bool preface_sent{false};
};

struct dns_resolver::dns_query_state : enable_shared_from_this<dns_query_state> {
    dns_resolver* client;
    string domain;
    dns_record::raw type;
    dns_class qclass;
    function<void(error_code, dns_query_result)> handler;
    cancellation_slot* cancel_slot{nullptr};
    atomic<bool> fired_{false};
    uint16_t query_id_{0};
    byte_vector query_data_;
    size_t timer_id_{0};
    steady_clock::time_point start_time_;

    string expected_question_;
    uint8_t udp_retries_{0};
    uint8_t max_udp_retries_{0};
    milliseconds timeout_{5000};
    steady_clock::time_point deadline_;

    size_t tcp_timer_id_{0};
    bool tcp_finished_{false};
    bool tcp_only_{false};
    cancellation_source tcp_cancel_;

    void start();
    void retry_udp();
    void register_pending();
    void on_response(error_code ec, dns_query_result result);
    void on_timeout();
    void do_cancel();
    void start_tcp_fallback();
    void finish_tcp(error_code ec, dns_query_result result);
#ifdef NEFORCE_STANDARD_20
    task<void> run_tcp(milliseconds budget);
#endif
};

void dns_resolver::dns_query_state::register_pending() {
    lock<mutex> guard(client->pending_mutex_);
    for (int attempt = 0; attempt < 128; ++attempt) {
        if (!client->pending_queries_.contains(query_id_)) {
            auto& entry = client->pending_queries_[query_id_];
            entry.op = weak_from_this();
            entry.query_data = query_data_;
            entry.created_at = steady_clock::now();
            return;
        }
        const uint16_t candidate = generate_dns_resolver_id();
        if (query_data_.size() >= sizeof(uint16_t)) {
            query_data_[0] = static_cast<byte_t>((candidate >> 8) & 0xFF);
            query_data_[1] = static_cast<byte_t>(candidate & 0xFF);
        }
        query_id_ = candidate;
    }
    NEFORCE_THROW_EXCEPTION(dns_exception("Unable to allocate a unique DNS query ID"));
}

void dns_resolver::dns_query_state::start() {
    if (cancel_slot != nullptr && cancel_slot->is_cancelled()) {
        handler(make_operation_aborted(), dns_query_result{});
        return;
    }

    start_time_ = steady_clock::now();
    timeout_ = client->config_.timeout;
    max_udp_retries_ = client->max_udp_retries_;
    const auto budget = static_cast<uint64_t>(timeout_.count()) * (static_cast<uint64_t>(max_udp_retries_) + 1);
    deadline_ = start_time_ + milliseconds(static_cast<int64_t>(budget));

    expected_question_ = randomize_case_pattern(domain.view(), client->case_randomize_);
    query_data_ = build_query(domain.view(), type, qclass, client->recursion_desired_, client->config_.use_edns,
                              client->dnssec_ok_, client->edns_udp_payload_, expected_question_.view(),
                              client->effective_edns_options(client->cookie_key()));
    query_id_ = endian::read_be16(query_data_.data());

    try {
        client->maybe_rotate_socket();
    } catch (...) {
        handler(make_error_code(errc::io_error), dns_query_result{});
        return;
    }

    try {
        register_pending();
    } catch (...) {
        handler(make_error_code(errc::io_error), dns_query_result{});
        return;
    }

    try {
        client->send_query(query_data_);
    } catch (...) {
        client->unregister_query(query_id_);
        handler(make_error_code(errc::io_error), dns_query_result{});
        return;
    }
    client->ensure_io_started();

    auto self = shared_from_this();
    timer_id_ = client->ctx_->schedule_timer(timeout_, [self]() { self->on_timeout(); });

    if (cancel_slot != nullptr) {
        auto op_weak = weak_from_this();
        cancel_slot->assign([op_weak]() mutable {
            if (const auto op = op_weak.lock()) {
                op->do_cancel();
            }
        });
    }
}

void dns_resolver::dns_query_state::retry_udp() {
    expected_question_ = randomize_case_pattern(domain.view(), client->case_randomize_);
    query_data_ = build_query(domain.view(), type, qclass, client->recursion_desired_, client->config_.use_edns,
                              client->dnssec_ok_, client->edns_udp_payload_, expected_question_.view(),
                              client->effective_edns_options(client->cookie_key()));
    query_id_ = endian::read_be16(query_data_.data());

    try {
        register_pending();
        client->send_query(query_data_);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }
}

void dns_resolver::dns_query_state::on_response(const error_code /*ec*/, dns_query_result result) {
    bool expected = false;
    if (!fired_.compare_exchange_strong(expected, true)) {
        return;
    }

    client->ctx_->cancel_timer(timer_id_);
    client->unregister_query(query_id_);
    client->update_cookie(client->cookie_key(), result);

    if (result.truncated) {
        start_tcp_fallback();
        return;
    }

    const auto end_time = steady_clock::now();
    result.query_time = time_cast<milliseconds>(end_time - start_time_);

    const auto cache_key = create_cache_key(domain.view(), type, qclass, &client->edns_options_);
    client->update_cache(cache_key, result);

    handler(error_code{}, move(result));
}

void dns_resolver::dns_query_state::on_timeout() {
    if (fired_.load()) {
        return;
    }

    const auto now = steady_clock::now();
    if (udp_retries_ < max_udp_retries_ && now < deadline_) {
        ++udp_retries_;
        client->unregister_query(query_id_);
        retry_udp();

        auto self = shared_from_this();
        const auto remaining = time_cast<milliseconds>(deadline_ - now);
        const auto next_timeout = max(milliseconds{1}, min(timeout_, remaining));
        timer_id_ = client->ctx_->schedule_timer(next_timeout, [self]() { self->on_timeout(); });
        return;
    }

    bool expected = false;
    if (!fired_.compare_exchange_strong(expected, true)) {
        return;
    }
    client->unregister_query(query_id_);
    handler(make_error_code(errc::timed_out), dns_query_result{});
}

void dns_resolver::dns_query_state::do_cancel() {
    bool expected = false;
    if (!fired_.compare_exchange_strong(expected, true)) {
        return;
    }
    client->ctx_->cancel_timer(timer_id_);
    client->unregister_query(query_id_);
    tcp_cancel_.cancel(make_operation_aborted());
    handler(make_operation_aborted(), dns_query_result{});
}

void dns_resolver::dns_query_state::start_tcp_fallback() {
    // Entry points:
    // (1) TC-flagged UDP reply from on_response(), where fired_ is already set;
    // (2) forced-TCP mode from async_query(), where no query has been built yet and fired_ is still clear.
    if (query_data_.empty()) {
        start_time_ = steady_clock::now();
        timeout_ = client->config_.timeout;
        max_udp_retries_ = client->max_udp_retries_;
        deadline_ = start_time_ + milliseconds(timeout_.count());

        expected_question_ = randomize_case_pattern(domain.view(), client->case_randomize_);
        query_data_ = build_query(domain.view(), type, qclass, client->recursion_desired_, client->config_.use_edns,
                                  client->dnssec_ok_, client->edns_udp_payload_, expected_question_.view(),
                                  client->effective_edns_options(client->cookie_key()));
        query_id_ = endian::read_be16(query_data_.data());

        if (tcp_only_) {
            try {
                register_pending();
            } catch (...) {
                finish_tcp(make_error_code(errc::io_error), dns_query_result{});
                return;
            }
        }
    }

    const auto now = steady_clock::now();
    if (now >= deadline_) {
        finish_tcp(make_error_code(errc::timed_out), dns_query_result{});
        return;
    }

    const auto endpoint = ip_address::parse(client->config_.server,
                                            client->config_.use_tls ? client->config_.dot_port : client->config_.port);
    if (!endpoint) {
        finish_tcp(make_error_code(errc::invalid_argument), dns_query_result{});
        return;
    }

    tcp_cancel_ = cancellation_source{};
    const auto remaining = time_cast<milliseconds>(deadline_ - now);
    const auto budget = max(milliseconds{1}, remaining);

#ifdef NEFORCE_STANDARD_20
    auto self = shared_from_this();
    detach(spawn(any_executor(client->ctx_->get_executor()), self->run_tcp(budget)));
#else
    finish_tcp(make_error_code(errc::operation_not_permitted), dns_query_result{});
#endif
}

#ifdef NEFORCE_STANDARD_20
task<void> dns_resolver::dns_query_state::run_tcp(const milliseconds budget) {
    auto self = shared_from_this();

    const auto endpoint = ip_address::parse(client->config_.server,
                                            client->config_.use_tls ? client->config_.dot_port : client->config_.port);
    if (!endpoint) {
        finish_tcp(make_error_code(errc::invalid_argument), dns_query_result{});
        co_return;
    }

    auto state = make_shared<tcp_exchange_state>();
    state->endpoint = *endpoint;
    state->query_id = query_id_;
    state->expected_question = expected_question_;
    state->request.resize(query_data_.size() + 2);
    const auto length = endian::host_to_network<uint16_t>(static_cast<uint16_t>(query_data_.size()));
    memory_copy(state->request.data(), &length, 2);
    memory_copy(state->request.data() + 2, query_data_.data(), query_data_.size());

    const auto slot = tcp_cancel_.signal().slot();
    tcp_timer_id_ = client->ctx_->schedule_timer(
            budget, [self]() mutable { self->tcp_cancel_.cancel(make_error_code(errc::timed_out)); });

    auto outcome = co_await tcp_exchange(move(state), slot);

    if (tcp_timer_id_ != 0) {
        client->ctx_->cancel_timer(tcp_timer_id_);
        tcp_timer_id_ = 0;
    }

    if (!outcome) {
        const auto reason = tcp_cancel_.is_cancelled() ? tcp_cancel_.reason() : outcome.error();
        finish_tcp(reason, dns_query_result{});
        co_return;
    }
    finish_tcp(error_code{}, move(*outcome));
}
#endif

void dns_resolver::dns_query_state::finish_tcp(const error_code ec, dns_query_result result) {
    if (tcp_finished_) {
        return;
    }
    tcp_finished_ = true;

    if (tcp_timer_id_ != 0) {
        client->ctx_->cancel_timer(tcp_timer_id_);
        tcp_timer_id_ = 0;
    }
    client->unregister_query(query_id_);

    if (!ec) {
        const auto end_time = steady_clock::now();
        result.query_time = time_cast<milliseconds>(end_time - start_time_);
        client->update_cookie(client->cookie_key(), result);
        const auto cache_key = create_cache_key(domain.view(), type, qclass, &client->edns_options_);
        client->update_cache(cache_key, result);
    }
    handler(ec, move(result));
}

void dns_resolver::start_io() {
    if (io_running_) {
        return;
    }

    shared_socket_.open();
    if (!shared_socket_.is_open()) {
        NEFORCE_THROW_EXCEPTION(dns_exception::network_error("Failed to create shared UDP socket"));
    }

    shared_socket_.bind(ip_address::any());
    shared_socket_.set_nonblocking(true);
    shared_socket_.set_receive_buffer_size(1 << 20);
    shared_socket_.set_send_buffer_size(1 << 20);

    io_running_ = true;
    if (ctx_ == nullptr) {
        NEFORCE_THROW_EXCEPTION(dns_exception("dns_resolver: reactor is required for async I/O"));
    }
    register_shared_receive();
    socket_created_at_ = steady_clock::now();
    query_count_ = 0;
}

void dns_resolver::stop_io() {
    bool expected = true;
    if (!io_running_.compare_exchange_strong(expected, false)) {
        return;
    }

    if (shared_socket_.is_open()) {
        ctx_->remove_fd(shared_socket_.native_handle());
    }

    {
        vector<shared_ptr<dns_query_state>> tcp_ops;
        pending_mutex_.lock();
        for (auto& pending_query: pending_queries_) {
            if (auto const op = pending_query.second.op.lock()) {
                if (op->tcp_only_) {
                    tcp_ops.push_back(op);
                    continue;
                }
                bool fired_expected = false;
                if (op->fired_.compare_exchange_strong(fired_expected, true)) {
                    op->handler(make_operation_aborted(), dns_query_result{});
                }
            }
        }
        pending_queries_.clear();
        pending_mutex_.unlock();

        for (auto const& op: tcp_ops) {
            op->tcp_cancel_.cancel(make_error_code(errc::timed_out));
        }
    }

    shared_socket_.close();
}

void dns_resolver::register_shared_receive() {
    auto* self = this;
    ctx_->add_fd(shared_socket_.native_handle(), epoll_event::in,
                 [self](native_socket_type /*fd*/, epoll_event /*events*/, const error_code ec) {
                     self->on_udp_readable(ec);
                 });
}

void dns_resolver::on_udp_readable(const error_code ec) {
    if (ec || !io_running_) {
        return;
    }
    process_udp_receive();
}

void dns_resolver::process_udp_receive() {
    while (true) {
        byte_vector buffer(65535);
        ssize_t recv_size = 0;
        try {
            const auto received = shared_socket_.receive_from(
                    memory_view<char>{reinterpret_cast<char*>(buffer.data()), buffer.size()});
            recv_size = received.first;
        } catch (...) {
            break;
        }
        if (recv_size <= 0) {
            break;
        }
        buffer.resize(static_cast<size_t>(recv_size));
        if (buffer.size() < sizeof(uint16_t)) {
            continue;
        }
        const uint16_t response_id = endian::read_be16(buffer.data());
        dispatch_to_op(response_id, move(buffer));
    }
}

void dns_resolver::dispatch_to_op(const uint16_t txid, byte_vector response) {
    pending_mutex_.lock();
    const auto it = pending_queries_.find(txid);
    if (it == pending_queries_.end()) {
        pending_mutex_.unlock();
        return;
    }

    const auto shared_op = it->second.op.lock();
    if (shared_op != nullptr && shared_op->tcp_only_) {
        pending_mutex_.unlock();
        return;
    }

    const weak_ptr<dns_query_state> weak_op = move(it->second.op);
    pending_queries_.erase(it);
    pending_mutex_.unlock();

    const auto op = weak_op.lock();
    if (!op) {
        return;
    }

    try {
        auto result = parse_dns_response(response, op->query_id_, op->expected_question_.view());
        op->on_response(error_code{}, move(result));
    } catch (...) {
        bool expected = false;
        if (op->fired_.compare_exchange_strong(expected, true)) {
            ctx_->cancel_timer(op->timer_id_);
            op->handler(make_error_code(errc::protocol_error), dns_query_result{});
        }
    }
}

void dns_resolver::unregister_query(const uint16_t txid) {
    lock<mutex> lock(pending_mutex_);
    pending_queries_.erase(txid);
}

void dns_resolver::send_query(const byte_vector& query) {
    const auto endpoint = ip_address::parse(config_.server, config_.port);
    if (!endpoint) {
        NEFORCE_THROW_EXCEPTION(dns_exception::network_error("Invalid DNS server address"));
    }

    lock<mutex> lock(send_mutex_);
    const ssize_t sent = shared_socket_.send_to(
            memory_view<const char>{reinterpret_cast<const char*>(query.data()), query.size()}, *endpoint);

    if (sent < 0 || static_cast<size_t>(sent) != query.size()) {
        NEFORCE_THROW_EXCEPTION(dns_exception::network_error("Failed to send UDP query"));
    }
}

void dns_resolver::maybe_rotate_socket() {
    lock<mutex> lock(pending_mutex_);
    if (!io_running_ || !shared_socket_.is_open()) {
        return;
    }
    ++query_count_;
    const auto elapsed = time_cast<seconds>(steady_clock::now() - socket_created_at_);
    if (query_count_ < g_socket_rotate_queries && elapsed < g_socket_rotate_interval) {
        return;
    }
    if (!pending_queries_.empty()) {
        return;
    }
    rotate_socket();
}

void dns_resolver::rotate_socket() {
    lock<mutex> lock(send_mutex_);
    if (shared_socket_.is_open()) {
        ctx_->remove_fd(shared_socket_.native_handle());
        shared_socket_.close();
    }

    shared_socket_.open();
    if (!shared_socket_.is_open()) {
        NEFORCE_THROW_EXCEPTION(dns_exception::network_error("Failed to recreate shared UDP socket"));
    }
    shared_socket_.bind(ip_address::any());
    shared_socket_.set_nonblocking(true);
    shared_socket_.set_receive_buffer_size(1 << 20);
    shared_socket_.set_send_buffer_size(1 << 20);
    register_shared_receive();

    socket_created_at_ = steady_clock::now();
    query_count_ = 0;
}

dns_resolver::dns_resolver() {
    rebuild_cache();
    rebuild_server_pool();
}

dns_resolver::dns_resolver(config cfg, reactor& ctx, const bool use_tcp) :
config_(move(cfg)),
use_tcp_(use_tcp),
ctx_(&ctx) {
    if (config_.server.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNS server address cannot be empty"));
    }
    if (config_.timeout <= milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Timeout must be positive"));
    }
    rebuild_cache();
    if (config_.use_system_config) {
        static_cast<void>(load_system_config());
    }
    rebuild_server_pool();
}

void dns_resolver::set_config(config cfg) {
    config_ = move(cfg);
    reset_dnssec_validator();
    rebuild_cache();
    if (config_.use_system_config) {
        static_cast<void>(load_system_config());
    }
    rebuild_server_pool();
}

dns_resolver::~dns_resolver() {
    try {
        stop_io();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }
    {
        lock<mutex> lk(tls_session_mutex_);
        tls_sessions_.clear();
    }
}

shared_ptr<tls_session> dns_resolver::find_tls_session(const string& key) {
    lock<mutex> lk(tls_session_mutex_);
    const auto entry = tls_sessions_.find(key);
    return entry == tls_sessions_.end() ? shared_ptr<tls_session>() : entry->second;
}

void dns_resolver::store_tls_session(const string& key, ssl_socket& socket) {
    try {
        socket.drain_session_tickets();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }
    shared_ptr<tls_session> session = socket.get_ssl_stream().session();
    if (!session) {
        return;
    }
    lock<mutex> lk(tls_session_mutex_);
    tls_sessions_[key] = move(session);
}

void dns_resolver::ensure_io_started() {
    if (!io_running_) {
        start_io();
    }
}

shared_ptr<dns_resolver::dns_query_state>
dns_resolver::start_query(const string_view domain, const dns_record::raw type, const dns_class qclass,
                          cancellation_slot* slot, function<void(error_code, dns_query_result)> handler) {
    const auto op = make_shared<dns_query_state>();
    op->client = this;
    op->domain = domain;
    op->type = type;
    op->qclass = qclass;
    op->handler = move(handler);
    op->cancel_slot = slot;
    op->tcp_only_ = use_tcp_;

    if (use_tcp_) {
        op->start_tcp_fallback();
    } else {
        op->start();
    }
    return op;
}

#ifdef NEFORCE_STANDARD_20
task<result<dns_query_result>> dns_resolver::async_tls_query(const string domain, const dns_record::raw type,
                                                             const dns_class qclass, cancellation_slot slot) {
    const auto endpoint = ip_address::parse(config_.server, config_.dot_port);
    if (!endpoint) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    const string case_pattern = randomize_case_pattern(domain.view(), case_randomize_);
    const byte_vector query = build_query(domain.view(), type, qclass, recursion_desired_, config_.use_edns,
                                          dnssec_ok_ || require_dnssec_, edns_udp_payload_, case_pattern.view(),
                                          effective_edns_options(cookie_key()));
    const uint16_t query_id = endian::read_be16(query.data());

    unique_ptr<ssl_socket> socket;
    bool reused = false;
    {
        lock<mutex> lk(async_tls_pool_mutex_);
        while (!async_tls_idle_.empty()) {
            auto candidate = move(async_tls_idle_.back());
            async_tls_idle_.pop_back();
            if (candidate && candidate->is_open()) {
                socket = move(candidate);
                reused = true;
                break;
            }
        }
    }
    if (!socket) {
        socket = make_unique<ssl_socket>();
    }

    if (!reused) {
        socket->open();
        if (config_.tcp_fastopen) {
            enable_tcp_fastopen(*socket);
        }
        auto connected = co_await socket->async_connect(*endpoint, slot);
        if (!connected) {
            socket->close();
            co_return unexpected(connected.error());
        }

        ssl_context context(ssl_method::tls_client);
        context.set_verify_mode(config_.verify_tls ? ssl_verify::peer : ssl_verify::none);
        context.enable_session_reuse(true);
        const string session_key = cookie_key();
        shared_ptr<tls_session> session = find_tls_session(session_key);
        try {
            socket->prepare_client_ssl(context,
                                       config_.tls_server_name.empty() ? config_.server : config_.tls_server_name);
            if (session) {
                socket->get_ssl_stream().set_session(move(session));
            }
        } catch (...) {
            socket->close();
            co_return unexpected(error_code{static_cast<int>(network_errc::network_error), network_category()});
        }
        auto handshake = co_await socket->async_handshake(slot);
        if (!handshake) {
            socket->close();
            co_return unexpected(handshake.error());
        }
        store_tls_session(session_key, *socket);
    }

    const auto release = [&]() {
        if (!socket || !socket->is_open()) {
            return;
        }
        lock<mutex> lk(async_tls_pool_mutex_);
        if (async_tls_idle_.size() < 2) {
            async_tls_idle_.push_back(move(socket));
        } else {
            socket->close();
        }
    };

    byte_vector framed(query.size() + 2);
    framed[0] = static_cast<byte_t>((query.size() >> 8) & 0xFF);
    framed[1] = static_cast<byte_t>(query.size() & 0xFF);
    memory_copy(framed.data() + 2, query.data(), query.size());
    auto written = co_await async_write_all(
            *socket, memory_view<const char>(reinterpret_cast<const char*>(framed.data()), framed.size()), slot);
    if (!written) {
        socket->close();
        co_return unexpected(written.error());
    }

    auto body = co_await async_read_dns_body(*socket, slot);
    if (!body) {
        socket->close();
        co_return unexpected(body.error());
    }

    try {
        auto result = parse_response(*body, query_id, case_pattern.view());
        if (require_dnssec_ && !result.authenticated_data) {
            release();
            co_return unexpected(make_error_code(errc::permission_denied));
        }
        update_cookie(cookie_key(), result);
        update_cache(create_cache_key(domain.view(), type, qclass, &edns_options_), result);
        release();
        co_return result;
    } catch (...) {
        release();
        co_return unexpected(error_code{static_cast<int>(network_errc::parse_error), network_category()});
    }
}

task<result<dns_query_result>> dns_resolver::async_doh_query(const string domain, const dns_record::raw type,
                                                             const dns_class qclass, cancellation_slot slot) {
    const url endpoint = url::parse(config_.doh_url.view());
    if (endpoint.scheme != "https") {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    const string connect_host = config_.doh_server.empty() ? endpoint.host : config_.doh_server;
    const auto address = ip_address::parse(connect_host, endpoint.port);
    if (!address) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }

    const string case_pattern = randomize_case_pattern(domain.view(), case_randomize_);
    const byte_vector query = build_query(domain.view(), type, qclass, recursion_desired_, config_.use_edns,
                                          dnssec_ok_ || require_dnssec_, edns_udp_payload_, case_pattern.view(),
                                          effective_edns_options(cookie_key()));
    const uint16_t query_id = endian::read_be16(query.data());
    const string host_header =
            endpoint.port == ports::https ? endpoint.host : endpoint.host + ":" + to_string(endpoint.port.value());
    const string path = endpoint.path.empty() ? "/" : endpoint.path;

    unique_ptr<async_doh_h2_connection> pooled;
    if (config_.doh_http2) {
        lock<mutex> lk(async_doh_h2_mutex_);
        if (!async_doh_h2_idle_.empty()) {
            pooled = move(async_doh_h2_idle_.back());
            async_doh_h2_idle_.pop_back();
        }
    }
    if (pooled) {
        const uint32_t stream_id = pooled->next_stream;
        pooled->next_stream += 2;
        auto exchanged =
                co_await async_doh_h2_exchange(*pooled->socket, host_header, path, query, stream_id,
                                               !pooled->preface_sent, *pooled->encoder, *pooled->decoder, slot);
        if (exchanged) {
            pooled->preface_sent = true;
            try {
                auto result = parse_response(*exchanged, query_id, case_pattern.view());
                if (require_dnssec_ && !result.authenticated_data) {
                    pooled->socket->close();
                    co_return unexpected(make_error_code(errc::permission_denied));
                }
                update_cookie(cookie_key(), result);
                update_cache(create_cache_key(domain.view(), type, qclass, &edns_options_), result);
                {
                    lock<mutex> lk(async_doh_h2_mutex_);
                    if (pooled->socket->is_open() && async_doh_h2_idle_.size() < 2) {
                        async_doh_h2_idle_.push_back(move(pooled));
                    } else {
                        pooled->socket->close();
                    }
                }
                co_return result;
            } catch (...) {
                pooled->socket->close();
                co_return unexpected(error_code{static_cast<int>(network_errc::parse_error), network_category()});
            }
        }
        // The idle HTTP/2 connection was closed or reset by the peer (common for pooled DoH connections).
        // Drop it and reconnect once instead of failing the query.
        pooled->socket->close();
        pooled.reset();
    }

    auto socket_owner = make_shared<ssl_socket>();
    ssl_socket& socket = *socket_owner;
    socket.open();
    if (config_.tcp_fastopen) {
        enable_tcp_fastopen(socket);
    }
    auto connected = co_await socket.async_connect(*address, slot);
    if (!connected) {
        co_return unexpected(connected.error());
    }

    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(config_.doh_verify ? ssl_verify::peer : ssl_verify::none);
    if (config_.doh_http2) {
        context.set_alpn_protos({"h2", "http/1.1"});
    }
    try {
        socket.prepare_client_ssl(context, config_.doh_tls_name.empty() ? endpoint.host : config_.doh_tls_name);
    } catch (...) {
        co_return unexpected(error_code{static_cast<int>(network_errc::network_error), network_category()});
    }
    auto handshake = co_await socket.async_handshake(slot);
    if (!handshake) {
        co_return unexpected(handshake.error());
    }

    optional<byte_vector> body;
    if (config_.doh_http2 && socket.get_alpn_negotiated() == "h2") {
        unique_ptr<async_doh_h2_connection> connection;
        {
            lock<mutex> lk(async_doh_h2_mutex_);
            if (!async_doh_h2_idle_.empty()) {
                connection = move(async_doh_h2_idle_.back());
                async_doh_h2_idle_.pop_back();
            }
        }
        if (!connection) {
            connection = make_unique<async_doh_h2_connection>();
            connection->socket = move(socket_owner);
            connection->encoder = make_unique<http::hpack_encoder>();
            connection->decoder = make_unique<http::hpack_decoder>();
        } else {
            socket.close();
        }

        const uint32_t stream_id = connection->next_stream;
        connection->next_stream += 2;
        auto exchanged = co_await async_doh_h2_exchange(*connection->socket, host_header, path, query, stream_id,
                                                        !connection->preface_sent, *connection->encoder,
                                                        *connection->decoder, slot);
        if (!exchanged) {
            connection->socket->close();
            co_return unexpected(exchanged.error());
        }
        connection->preface_sent = true;
        body = move(*exchanged);
        {
            lock<mutex> lk(async_doh_h2_mutex_);
            if (connection->socket->is_open() && async_doh_h2_idle_.size() < 2) {
                async_doh_h2_idle_.push_back(move(connection));
            } else {
                connection->socket->close();
            }
        }
    } else {
        string request = "POST " + path + " HTTP/1.1\r\nHost: " + host_header +
                         "\r\nContent-Type: application/dns-message\r\nAccept: application/dns-message\r\nConnection: "
                         "close\r\nContent-Length: " +
                         to_string(query.size()) + "\r\n\r\n";
        request.append(reinterpret_cast<const char*>(query.data()), query.size());
        auto written = co_await async_write_all(socket, memory_view<const char>(request.data(), request.size()), slot);
        if (!written) {
            co_return unexpected(written.error());
        }

        string response;
        char buffer[4096];
        while (true) {
            auto received = co_await socket.async_read_some(memory_view<char>(buffer, sizeof(buffer)), slot);
            if (!received) {
                if (response.empty() || slot.is_cancelled()) {
                    co_return unexpected(received.error());
                }
                break;
            }
            if (*received == 0) {
                break;
            }
            response.append(buffer, *received);
            const size_t header_end = response.find("\r\n\r\n");
            if (header_end != string::npos) {
                const string head = response.head(header_end + 4);
                const size_t length_pos = head.lowercase().find("content-length:");
                if (length_pos != string::npos) {
                    const size_t value_start = length_pos + 15;
                    const size_t value_end = head.find("\r\n", value_start);
                    const string_view value = value_end == string::npos
                                                      ? head.view(value_start)
                                                      : head.view(value_start, value_end - value_start);
                    const auto length = parse_decimal_u64(value);
                    if (!length) {
                        break;
                    }
                    if (length.value() <= static_cast<uint64_t>(response.size() - (header_end + 4))) {
                        break;
                    }
                }
            }
        }
        string error;
        body = extract_doh_http1_body(response.view(), &error);
        if (!body) {
            co_return unexpected(error_code{static_cast<int>(network_errc::parse_error), network_category()});
        }
    }

    try {
        auto result = parse_response(*body, query_id, case_pattern.view());
        if (require_dnssec_ && !result.authenticated_data) {
            co_return unexpected(make_error_code(errc::permission_denied));
        }
        update_cookie(cookie_key(), result);
        update_cache(create_cache_key(domain.view(), type, qclass, &edns_options_), result);
        co_return result;
    } catch (...) {
        co_return unexpected(error_code{static_cast<int>(network_errc::parse_error), network_category()});
    }
}

task<result<byte_vector>> dns_resolver::async_doh_h2_exchange(ssl_socket& socket, const string& authority,
                                                              const string& path, const byte_vector& query,
                                                              const uint32_t stream_id, const bool send_preface,
                                                              http::hpack_encoder& encoder,
                                                              http::hpack_decoder& decoder, cancellation_slot slot) {
    const auto request = build_doh_h2_request(authority.view(), path.view(), query, stream_id, send_preface, &encoder);
    auto written = co_await async_write_all(
            socket, memory_view<const char>(reinterpret_cast<const char*>(request.data()), request.size()), slot);
    if (!written) {
        co_return unexpected(written.error());
    }

    doh_h2_exchange exchange(stream_id, &decoder);
    byte_t buffer[8192];
    while (!exchange.complete() && !exchange.failed()) {
        auto received = co_await socket.async_read_some(
                memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)), slot);
        if (!received) {
            co_return unexpected(received.error());
        }
        if (*received == 0) {
            break;
        }
        exchange.feed(buffer, *received);
        auto pending = exchange.take_pending();
        if (!pending.empty()) {
            auto sent = co_await async_write_all(
                    socket, memory_view<const char>(reinterpret_cast<const char*>(pending.data()), pending.size()),
                    slot);
            if (!sent && !exchange.complete()) {
                co_return unexpected(sent.error());
            }
            if (!sent) {
                // The response is already complete but the peer closed the connection before the
                // trailing SETTINGS/WINDOW_UPDATE frames could be flushed;
                // keep the body and make sure this socket is not returned to the idle pool as usable.
                socket.close();
            }
        }
    }
    if (!exchange.complete() || exchange.failed() || exchange.status() != 200) {
        co_return unexpected(error_code{static_cast<int>(network_errc::parse_error), network_category()});
    }
    co_return exchange.body();
}

task<result<dns_query_result>> dns_resolver::async_transport(const string domain, const dns_record::raw type,
                                                             const dns_class qclass, cancellation_slot slot) {
    if (config_.iterative) {
        thread_pool* pool = background_pool();
        if (pool == nullptr) {
            co_return unexpected(error_code{static_cast<int>(network_errc::network_error), network_category()});
        }
        // NOLINTNEXTLINE(bugprone-exception-escape)
        auto submission = pool->submit_task([this, domain, type, qclass]() -> result<dns_query_result> {
            try {
                return query_iterative_sync(domain.view(), type, qclass);
            } catch (...) {
                return unexpected(error_code{static_cast<int>(network_errc::network_error), network_category()});
            }
        });
        co_return co_await neforce::move(submission.future);
    }
    if (!config_.doh_url.empty()) {
        co_return co_await async_doh_query(domain, type, qclass, slot);
    }
    if (use_tcp_ || config_.use_tls) {
        if (config_.use_tls) {
            co_return co_await async_tls_query(domain, type, qclass, slot);
        }
        try {
            ensure_io_started();
        } catch (const system_exception& e) {
            co_return unexpected(e.code());
        }
        inner::callback_awaiter<dns_query_result> wait;
        ignore = start_query(domain.view(), type, qclass, &slot, wait.handler());
        auto outcome = co_await wait;
        if (!outcome) {
            co_return unexpected(outcome.error());
        }
        co_return move(*outcome);
    }

    try {
        ensure_io_started();
    } catch (const system_exception& e) {
        co_return unexpected(e.code());
    }
    inner::callback_awaiter<dns_query_result> wait;
    ignore = start_query(domain.view(), type, qclass, &slot, wait.handler());
    auto outcome = co_await wait;
    if (!outcome) {
        co_return unexpected(outcome.error());
    }
    co_return move(*outcome);
}

task<result<dns_query_result>> dns_resolver::async_query(const string domain, const dns_record::raw type,
                                                         const dns_class qclass, cancellation_slot slot) {
    if (domain.empty()) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    if (ctx_ == nullptr && !config_.iterative) {
        co_return unexpected(make_error_code(async_error::no_running_executor));
    }
    if (is_localhost_name(domain.view()) && (type == dns_record::A || type == dns_record::AAAA)) {
        dns_query_result local;
        local.response_code = dns_response::non_error;
        local.authoritative = true;
        local.answers.emplace_back(domain, type, dns_class::internet, 0, type == dns_record::A ? "127.0.0.1" : "::1");
        co_return local;
    }

    optional<dns_query_result> value;
    const auto cache_key = create_cache_key(domain.view(), type, qclass, &edns_options_);
    if (auto cached = check_cache(cache_key)) {
        value = move(*cached);
    }

    if (!slot.has_slot()) {
        slot = co_await current_cancellation_slot{};
    }

    if (config_.validate_dnssec) {
        dnssec_ok_ = true;
    }

    error_code error{};
    for (int attempt = 0; !value && attempt < 2; ++attempt) {
        auto outcome = co_await async_transport(domain, type, qclass, slot);
        if (!outcome) {
            error = outcome.error();
            break;
        }
        value = move(*outcome);
        if (!config_.use_cookies || value->full_rcode() != 23) {
            break;
        }
        bool has_server_cookie = false;
        for (const auto& option: value->edns_options) {
            if (option.code == edns::cookie && option.data.size() >= 16) {
                has_server_cookie = true;
                break;
            }
        }
        if (!has_server_cookie) {
            reset_server_cookie(cookie_key());
        }
        value.reset();
    }

    if (error) {
        co_return unexpected(error);
    }
    if (!value) {
        co_return unexpected(error_code{static_cast<int>(network_errc::network_error), network_category()});
    }
    if (config_.use_cookies && value->full_rcode() == 23) {
        co_return unexpected(error_code{static_cast<int>(network_errc::server_failure), network_category()});
    }

    if (config_.validate_dnssec) {
        vector<dns_record> anchors;
        for (const auto& text: config_.dnssec_trust_anchors) {
            if (auto anchor = parse_ds_trust_anchor(text)) {
                anchors.push_back(move(*anchor));
            }
        }

        thread_pool* pool = background_pool();
        if (pool == nullptr) {
            co_return unexpected(error_code{static_cast<int>(network_errc::network_error), network_category()});
        }

        auto submission = pool->submit_task([cfg = config_, qname = string(domain), type, result = *value,
                                             anchors = move(anchors), cookies = cookies_]() mutable {
            reactor local_reactor;
            dns_resolver local(cfg, local_reactor);
            local.cookies_ = cookies;
            local.set_dnssec_ok(true);
            const dnssec_validator validator(
                    dnssec_fetch([&local, cfg](const string_view name, const dns_record::raw record_type) {
                        if (cfg.iterative) {
                            return local.query_iterative_sync(name, record_type, dns_class::internet);
                        }
                        return local.query_single(name, record_type, dns_class::internet);
                    }),
                    move(anchors));
            return validator.validate(result, qname.view(), type);
        });
        dnssec_validation validation = co_await neforce::move(submission.future);
        if (validation.bogus) {
            co_return unexpected(error_code{static_cast<int>(network_errc::server_failure), network_category()});
        }
        value->authenticated_data = validation.secure;
        update_cache(cache_key, *value);
    }

    if (require_dnssec_ && !value->authenticated_data) {
        co_return unexpected(make_error_code(errc::permission_denied));
    }
    co_return move(*value);
}
#endif


vector<string> dns_resolver::search_candidates(const string_view domain) const {
    string base(domain);
    const bool absolute = !base.empty() && base.back() == '.';
    while (!base.empty() && base.back() == '.') {
        base.pop_back();
    }
    if (base.empty()) {
        return {};
    }

    size_t dots = 0;
    for (const char c: base) {
        if (c == '.') {
            ++dots;
        }
    }

    vector<string> candidates;
    const auto append_unique = [&candidates](const string& value) {
        for (const auto& candidate: candidates) {
            if (candidate == value) {
                return;
            }
        }
        candidates.push_back(value);
    };

    const bool prefer_absolute = absolute || dots >= config_.ndots;
    if (prefer_absolute) {
        append_unique(base);
    }
    if (!absolute) {
        for (const auto& suffix: config_.search_domains) {
            string clean(suffix);
            while (!clean.empty() && clean.back() == '.') {
                clean.pop_back();
            }
            if (!clean.empty()) {
                append_unique(base + "." + clean);
            }
        }
    }
    if (!prefer_absolute) {
        append_unique(base);
    }
    return candidates;
}

optional<dns_query_result> dns_resolver::lookup_hosts(const string_view domain, const dns_record::raw type) const {
    if (!config_.use_hosts || (type != dns_record::A && type != dns_record::AAAA)) {
        return none;
    }

    static const auto hosts_path =
#ifdef NEFORCE_PLATFORM_WINDOWS
            path{"C:/Windows/System32/drivers/etc/hosts"};
#else
            path{"/etc/hosts"};
#endif

    auto path = config_.hosts_file.empty() ? hosts_path : config_.hosts_file;
    file hosts;
    if (!hosts.open(move(path), false, file_access::read)) {
        return none;
    }

    string target(domain);
    while (!target.empty() && target.back() == '.') {
        target.pop_back();
    }
    for (char& c: target) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }

    vector<string> addresses;
    for (const auto& line: hosts.read_lines()) {
        const auto tokens = line.split(" \t");
        if (tokens.empty() || tokens[0].empty() || tokens[0][0] == '#') {
            continue;
        }
        const string& address = tokens[0];
        uint8_t bytes[16] = {};
        const int family = address.contains(':') ? AF_INET6 : AF_INET;
        if (::inet_pton(family, address.data(), bytes) != 1) {
            continue;
        }
        for (size_t i = 1; i < tokens.size(); ++i) {
            string name = tokens[i];
            if (name.empty() || name[0] == '#') {
                break;
            }
            for (char& c: name) {
                if (c >= 'A' && c <= 'Z') {
                    c = static_cast<char>(c - 'A' + 'a');
                }
            }
            if (name != target) {
                continue;
            }
            if ((family == AF_INET6 && type != dns_record::AAAA) || (family == AF_INET && type != dns_record::A)) {
                continue;
            }
            bool duplicate = false;
            for (const auto& existing: addresses) {
                if (existing == address) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                addresses.push_back(address);
            }
        }
    }
    if (!addresses.empty()) {
        dns_query_result result;
        result.response_code = dns_response::non_error;
        for (const auto& address: addresses) {
            result.answers.emplace_back(domain, type, dns_class::internet, 0, address);
        }
        return optional<dns_query_result>{move(result)};
    }
    return none;
}

dns_query_result dns_resolver::query(const string_view domain, const dns_record::raw type, const dns_class qclass) {
    if (domain.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Domain name cannot be empty"));
    }
    if (is_localhost_name(domain) && (type == dns_record::A || type == dns_record::AAAA)) {
        dns_query_result local;
        local.response_code = dns_response::non_error;
        local.authoritative = true;
        local.answers.emplace_back(domain, type, dns_class::internet, 0, type == dns_record::A ? "127.0.0.1" : "::1");
        return local;
    }
    if (ctx_ == nullptr && !config_.iterative && !config_.servers.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNS client is not bound to a reactor"));
    }
    if (config_.validate_dnssec) {
        dnssec_ok_ = true;
    }
    if (auto hosts = lookup_hosts(domain, type)) {
        return move(*hosts);
    }

    const auto candidates = search_candidates(domain);
    exception_ptr last_error;
    optional<dns_query_result> last_result;
    const auto query_candidate = [&](const string& candidate) -> dns_query_result {
        if (config_.iterative) {
            return query_iterative_sync(candidate.view(), type, qclass);
        }
        if (auto cached = check_cache(create_cache_key(candidate.view(), type, qclass, &edns_options_))) {
            if (cache_ && cache_->needs_prefetch(create_cache_key(candidate.view(), type, qclass, &edns_options_))) {
                schedule_prefetch(candidate, type, qclass);
            }
            return move(*cached);
        }
        return query_with_pool(candidate, type, qclass);
    };

    for (const auto& candidate: candidates) {
        if (auto hosts = lookup_hosts(candidate.view(), type)) {
            return move(*hosts);
        }
        try {
            auto result = query_candidate(candidate);
            if (config_.use_cookies && result.full_rcode() == 23) {
                bool has_server_cookie = false;
                for (const auto& option: result.edns_options) {
                    if (option.code == edns::cookie && option.data.size() >= 16) {
                        has_server_cookie = true;
                        break;
                    }
                }
                if (!has_server_cookie) {
                    reset_server_cookie(cookie_key());
                }
                result = query_candidate(candidate);
            }
            if (config_.use_cookies && result.full_rcode() == 23) {
                NEFORCE_THROW_EXCEPTION(dns_exception("DNS Cookie negotiation failed"));
            }
            if (config_.validate_dnssec) {
                dnssec_validation validation;
                {
                    lock<mutex> lk(dnssec_mutex_);
                    validation = dnssec().validate(result, candidate.view(), type);
                }
                if (validation.bogus) {
                    NEFORCE_THROW_EXCEPTION(dns_exception("DNSSEC validation failed: " + validation.reason));
                }
                result.authenticated_data = validation.secure;
                update_cache(create_cache_key(candidate.view(), type, qclass, &edns_options_), result);
            }
            if (result.response_code == dns_response::name_error) {
                last_result = move(result);
                continue;
            }
            return result;
        } catch (...) {
            if (auto stale = check_stale_cache(create_cache_key(candidate.view(), type, qclass, &edns_options_))) {
                return move(*stale);
            }
            last_error = current_exception();
        }
    }
    if (last_result) {
        return move(*last_result);
    }
    if (last_error) {
        rethrow_exception(last_error);
    }
    NEFORCE_THROW_EXCEPTION(dns_exception("No DNS candidate name to query"));
}

dns_query_result dns_resolver::query_with_pool(const string& candidate, const dns_record::raw type,
                                               const dns_class qclass) {
    if (!server_pool_ || server_pool_->empty()) {
        return query_single(candidate.view(), type, qclass);
    }

    auto servers = server_pool_->candidates();
    if (servers.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNS server pool has no available server"));
    }
    const auto server_key = [](const dns_server& server) {
        return server.address + ":" + to_string(server.port.value());
    };
    const auto run_server = [&](const dns_server& server, const bool use_edns) -> dns_query_result {
        dns_resolver::config server_config = config_;
        server_config.server = server.address;
        server_config.port = server.port;
        server_config.servers.clear();
        server_config.use_system_config = false;
        server_config.use_edns = use_edns;
        const milliseconds dynamic_timeout = server_pool_->timeout_for(server.address);
        if (dynamic_timeout.count() > 0) {
            server_config.timeout = dynamic_timeout;
        }

        reactor server_reactor;
        dns_resolver server_resolver(server_config, server_reactor, use_tcp_);
        server_resolver.set_max_udp_retries(max_udp_retries_);
        server_resolver.set_randomize_case(case_randomize_);
        server_resolver.set_dnssec_ok(dnssec_ok_);
        server_resolver.set_require_dnssec(require_dnssec_);
        server_resolver.set_edns_udp_payload(edns_udp_payload_);
        server_resolver.set_edns_options(edns_options_);
        server_resolver.cookies_ = cookies_;
        return server_resolver.query_single(candidate.view(), type, qclass);
    };
    const auto is_edns_error = [](const dns_query_result& result) {
        return result.response_code == dns_response::format_error ||
               result.response_code == dns_response::not_implemented;
    };

    if (servers.size() == 1) {
        const auto& server = servers.front();
        const string key = server_key(server);
        const bool use_edns = config_.use_edns && edns_available(key);
        const auto outer_endpoint = ip_address::parse(config_.server, config_.port);
        const bool use_outer = use_edns && outer_endpoint.has_value() && server.address == config_.server &&
                               outer_endpoint->port() == server.port;
        const auto start = steady_clock::now();
        try {
            auto result = use_outer ? query_single(candidate.view(), type, qclass) : run_server(server, use_edns);
            bool result_used_edns = use_edns;
            if (use_edns && config_.edns_fallback && is_edns_error(result)) {
                mark_edns_unsupported(key);
                result = run_server(server, false);
                result_used_edns = false;
            }
            if (result_used_edns && !is_edns_error(result)) {
                mark_edns_supported(key);
            }
            if (!use_outer) {
                update_cache(create_cache_key(candidate.view(), type, qclass, &edns_options_), result);
            }
            server_pool_->record_success(server.address, time_cast<milliseconds>(steady_clock::now() - start));
            return result;
        } catch (...) {
            server_pool_->record_failure(server.address);
            throw;
        }
    }

    exception_ptr failure;
    optional<dns_query_result> last_result;
    const auto should_try_next = [](const dns_query_result& result) {
        if (result.full_rcode() != 0) {
            return true;
        }
        if (!result.answers.empty()) {
            return false;
        }
        return result.authorities.empty();
    };
    for (const auto& server: servers) {
        const string key = server_key(server);
        const bool use_edns = config_.use_edns && edns_available(key);
        const auto start = steady_clock::now();
        try {
            auto result = run_server(server, use_edns);
            bool result_used_edns = use_edns;
            if (use_edns && config_.edns_fallback && is_edns_error(result)) {
                mark_edns_unsupported(key);
                result = run_server(server, false);
                result_used_edns = false;
            }
            if (result_used_edns && !is_edns_error(result)) {
                mark_edns_supported(key);
            }
            const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);
            if (should_try_next(result)) {
                if (result.full_rcode() != 3) {
                    server_pool_->record_failure(server.address);
                }
                last_result = move(result);
                continue;
            }
            server_pool_->record_success(server.address, elapsed);
            update_cache(create_cache_key(candidate.view(), type, qclass, &edns_options_), result);
            return result;
        } catch (...) {
            server_pool_->record_failure(server.address);
            failure = current_exception();
        }
    }

    if (last_result) {
        return move(*last_result);
    }
    if (failure) {
        rethrow_exception(failure);
    }
    NEFORCE_THROW_EXCEPTION(dns_exception("DNS query failed on all upstream servers"));
}

void dns_resolver::set_timeout(const milliseconds timeout) noexcept { config_.timeout = timeout; }

milliseconds dns_resolver::timeout() const noexcept { return config_.timeout; }

void dns_resolver::set_use_tcp(const bool use_tcp) noexcept { use_tcp_ = use_tcp; }

void dns_resolver::set_cache_ttl(const seconds ttl) noexcept { cache_ttl_ = ttl; }

void dns_resolver::set_recursion_desired(const bool rd) { recursion_desired_ = rd; }

void dns_resolver::set_iterative(const bool enable) noexcept { config_.iterative = enable; }

bool dns_resolver::iterative() const noexcept { return config_.iterative; }

void dns_resolver::set_edns_udp_payload(const uint16_t payload_size) noexcept {
    edns_udp_payload_ =
            payload_size < 512 ? 512 : (payload_size > edns::max_udp_payload ? edns::max_udp_payload : payload_size);
}

void dns_resolver::set_edns_options(vector<dns_edns_option> options) noexcept { edns_options_ = move(options); }

const vector<dns_edns_option>& dns_resolver::edns_options() const noexcept { return edns_options_; }

void dns_resolver::set_cookies(const bool enable) noexcept { config_.use_cookies = enable; }

bool dns_resolver::cookies() const noexcept { return config_.use_cookies; }

void dns_resolver::set_dnssec_ok(const bool ok) noexcept { dnssec_ok_ = ok; }

void dns_resolver::set_require_dnssec(const bool require) noexcept {
    require_dnssec_ = require;
    if (require) {
        dnssec_ok_ = true;
    }
}

bool dns_resolver::require_dnssec() const noexcept { return require_dnssec_; }

void dns_resolver::set_validate_dnssec(const bool enable) {
    config_.validate_dnssec = enable;
    if (enable) {
        dnssec_ok_ = true;
    }
    reset_dnssec_validator();
}

string dns_resolver::cookie_key() const {
    if (!config_.doh_url.empty()) {
        return "doh:" + config_.doh_url;
    }
    const ports endpoint_port = config_.use_tls ? config_.dot_port : config_.port;
    return "dns:" + config_.server + ":" + to_string(endpoint_port.value());
}

string dns_resolver::cookie_key_for(const ip_address& server) const { return "dns:" + server.to_string(); }

vector<dns_edns_option> dns_resolver::effective_edns_options(const string& key) {
    vector<dns_edns_option> options = edns_options_;
    if (!config_.use_cookies) {
        return options;
    }
    for (const auto& option: options) {
        if (option.code == edns::cookie) {
            return options;
        }
    }

    const auto store = cookies_;
    lock<mutex> lk(store->mtx);
    auto& state = store->entries[key];
    const auto now = steady_clock::now();
    if (state.client_cookie.size() != 8 || state.created.since_epoch().count() == 0 ||
        time_cast<seconds>(now - state.created) >= seconds(3600)) {
        state.client_cookie.clear();
        state.client_cookie.reserve(8);
        const auto high = secret::next_int<uint32_t>(0xFFFFFFFFU);
        const auto low = secret::next_int<uint32_t>(0xFFFFFFFFU);
        for (int shift = 24; shift >= 0; shift -= 8) {
            state.client_cookie.push_back(static_cast<byte_t>((high >> shift) & 0xFF));
        }
        for (int shift = 24; shift >= 0; shift -= 8) {
            state.client_cookie.push_back(static_cast<byte_t>((low >> shift) & 0xFF));
        }
        state.server_cookie.clear();
        state.created = now;
    }
    options.push_back(edns::make_cookie(state.client_cookie, state.server_cookie));
    return options;
}

void dns_resolver::reset_server_cookie(const string& key) {
    if (!config_.use_cookies) {
        return;
    }
    const auto store = cookies_;
    lock<mutex> lk(store->mtx);
    const auto entry = store->entries.find(key);
    if (entry != store->entries.end()) {
        entry->second.server_cookie.clear();
    }
}

bool dns_resolver::edns_available(const string& server_key) const {
    lock<mutex> lk(edns_state_mutex_);
    const auto entry = edns_unsupported_.find(server_key);
    if (entry == edns_unsupported_.end()) {
        return true;
    }
    if (steady_clock::now() >= entry->second) {
        edns_unsupported_.erase(entry);
        return true;
    }
    return false;
}

void dns_resolver::mark_edns_unsupported(const string& server_key) {
    lock<mutex> lk(edns_state_mutex_);
    edns_unsupported_[server_key] = steady_clock::now() + seconds(3600);
}

void dns_resolver::mark_edns_supported(const string& server_key) {
    lock<mutex> lk(edns_state_mutex_);
    edns_unsupported_.erase(server_key);
}

void dns_resolver::update_cookie(const string& key, const dns_query_result& result) {
    if (!config_.use_cookies) {
        return;
    }
    const auto store = cookies_;
    lock<mutex> lk(store->mtx);
    const auto entry = store->entries.find(key);
    if (entry == store->entries.end() || entry->second.client_cookie.size() != 8) {
        return;
    }
    for (const auto& option: result.edns_options) {
        if (option.code != edns::cookie || option.data.size() < 16 || option.data.size() > 40) {
            continue;
        }
        bool matches = true;
        for (size_t i = 0; i < 8; ++i) {
            if (option.data[i] != entry->second.client_cookie[i]) {
                matches = false;
                break;
            }
        }
        if (!matches) {
            continue;
        }
        entry->second.server_cookie.assign(option.data.begin() + 8, option.data.end());
        return;
    }
}

void dns_resolver::reset_dnssec_validator() noexcept {
    lock<mutex> lk(dnssec_mutex_);
    dnssec_validator_.reset();
}

thread_pool* dns_resolver::background_pool() {
    lock<mutex> lk(dnssec_pool_mutex_);
    if (!dnssec_pool_) {
        auto created = make_unique<thread_pool>();
        if (created->start(1)) {
            dnssec_pool_ = move(created);
        }
    }
    return dnssec_pool_.get();
}

dns_query_result dns_resolver::fetch_dnssec_record(const string_view name, const dns_record::raw type) {
    const string_view query_name = name.empty() ? string_view(".") : name;
    if (config_.iterative) {
        return query_iterative_sync(query_name, type, dns_class::internet);
    }
    return query_single(query_name, type, dns_class::internet);
}

dnssec_validator& dns_resolver::dnssec() {
    if (!dnssec_validator_) {
        vector<dns_record> anchors;
        for (const auto& text: config_.dnssec_trust_anchors) {
            if (auto anchor = parse_ds_trust_anchor(text)) {
                anchors.push_back(move(*anchor));
            }
        }
        dnssec_validator_ =
                make_unique<dnssec_validator>(dnssec_fetch([this](const string_view name, const dns_record::raw type) {
                                                  return fetch_dnssec_record(name, type);
                                              }),
                                              move(anchors));
    }
    return *dnssec_validator_;
}

dns_query_result dns_resolver::query_tcp_sync(const string_view domain, const dns_record::raw type,
                                              const dns_class qclass) {
    lock<mutex> lk(tcp_pool_mutex_);

    const auto endpoint = ip_address::parse(config_.server, config_.use_tls ? config_.dot_port : config_.port);
    if (!endpoint) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Invalid DNS server address"));
    }

    const auto exchange_once = [&](const byte_vector& query, byte_vector& response) -> bool {
        if (!tcp_pool_ || !tcp_pool_->is_open()) {
            if (config_.use_tls) {
                auto secure = make_unique<ssl_socket>();
                secure->open();
                if (config_.tcp_fastopen) {
                    enable_tcp_fastopen(*secure);
                }
                if (!secure->connect(*endpoint, config_.timeout)) {
                    return false;
                }
                try {
                    ssl_context context(ssl_method::tls_client);
                    context.set_verify_mode(config_.verify_tls ? ssl_verify::peer : ssl_verify::none);
                    context.enable_session_reuse(true);
                    const string& server_name =
                            config_.tls_server_name.empty() ? config_.server : config_.tls_server_name;
                    const string session_key = cookie_key();
                    secure->init_client_ssl(context, server_name, find_tls_session(session_key));
                    store_tls_session(session_key, *secure);
                    tcp_pool_ = move(secure);
                } catch (...) {
                    return false;
                }
            } else {
                tcp_pool_ = make_unique<tcp_socket>();
                tcp_pool_->open();
                if (config_.tcp_fastopen) {
                    enable_tcp_fastopen(*tcp_pool_);
                }
                if (!tcp_pool_->connect(*endpoint, config_.timeout)) {
                    tcp_pool_.reset();
                    return false;
                }
            }
            tcp_pool_->set_receive_timeout(config_.timeout);
            tcp_pool_->set_send_timeout(config_.timeout);
        }

        byte_t length_bytes[2] = {static_cast<byte_t>((query.size() >> 8) & 0xFF),
                                  static_cast<byte_t>(query.size() & 0xFF)};
        try {
            tcp_pool_->send_all(memory_view<const char>(reinterpret_cast<const char*>(length_bytes), 2));
            tcp_pool_->send_all(memory_view<const char>(reinterpret_cast<const char*>(query.data()), query.size()));
        } catch (...) {
            tcp_pool_->close();
            tcp_pool_.reset();
            return false;
        }

        byte_t response_length[2] = {};
        size_t received = 0;
        while (received < 2) {
            const ssize_t n = tcp_pool_->receive(
                    memory_view<char>(reinterpret_cast<char*>(response_length) + received, 2 - received));
            if (n <= 0) {
                tcp_pool_->close();
                tcp_pool_.reset();
                return false;
            }
            received += static_cast<size_t>(n);
        }
        const size_t body_size = (static_cast<size_t>(response_length[0]) << 8) | response_length[1];
        if (body_size < sizeof(dns_header)) {
            tcp_pool_->close();
            tcp_pool_.reset();
            return false;
        }
        response.assign(body_size, 0);
        received = 0;
        while (received < body_size) {
            const ssize_t n = tcp_pool_->receive(
                    memory_view<char>(reinterpret_cast<char*>(response.data()) + received, body_size - received));
            if (n <= 0) {
                tcp_pool_->close();
                tcp_pool_.reset();
                return false;
            }
            received += static_cast<size_t>(n);
        }
        return true;
    };

    const string case_pattern = randomize_case_pattern(domain, case_randomize_);
    byte_vector query =
            build_query(domain, type, qclass, recursion_desired_, config_.use_edns, dnssec_ok_ || require_dnssec_,
                        edns_udp_payload_, case_pattern.view(), effective_edns_options(cookie_key()));
    const uint16_t query_id = endian::read_be16(query.data());

    const auto start = steady_clock::now();
    byte_vector response;
    bool exchanged = false;
    for (int attempt = 0; attempt < 2 && !exchanged; ++attempt) {
        exchanged = exchange_once(query, response);
    }
    if (!exchanged) {
        NEFORCE_THROW_EXCEPTION(dns_exception::network_error("DNS TCP query failed"));
    }

    auto result = parse_response(response, query_id, case_pattern.view());
    if (require_dnssec_ && !result.authenticated_data) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNSSEC validation failed: upstream response has AD=0"));
    }
    result.query_time = time_cast<milliseconds>(steady_clock::now() - start);
    tcp_pool_last_used_ = steady_clock::now();
    update_cookie(cookie_key(), result);
    update_cache(create_cache_key(domain, type, qclass, &edns_options_), result);
    return result;
}

dns_query_result dns_resolver::query_doh_sync(const string_view domain, const dns_record::raw type,
                                              const dns_class qclass) {
    const url endpoint = url::parse(config_.doh_url.view());
    if (endpoint.scheme != "https") {
        NEFORCE_THROW_EXCEPTION(dns_exception("DoH URL must use https"));
    }
    const string connect_host = config_.doh_server.empty() ? endpoint.host : config_.doh_server;
    const auto address = ip_address::parse(connect_host, endpoint.port);
    if (!address) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DoH requires an IP literal or config.doh_server"));
    }

    const string case_pattern = randomize_case_pattern(domain, case_randomize_);
    const byte_vector query =
            build_query(domain, type, qclass, recursion_desired_, config_.use_edns, dnssec_ok_ || require_dnssec_,
                        edns_udp_payload_, case_pattern.view(), effective_edns_options(cookie_key()));
    const uint16_t query_id = endian::read_be16(query.data());
    const string host_header =
            endpoint.port == ports::https ? endpoint.host : endpoint.host + ":" + to_string(endpoint.port.value());

    ssl_socket socket;
    bool socket_ready = false;
    if (config_.doh_http2) {
        lock<mutex> h2_lock(doh_h2_mutex_);
        bool first_request = false;
        if (!doh_h2_socket_ || !doh_h2_socket_->is_open()) {
            auto candidate = make_unique<ssl_socket>();
            candidate->open();
            if (config_.tcp_fastopen) {
                enable_tcp_fastopen(*candidate);
            }
            if (!candidate->connect(*address, config_.timeout)) {
                NEFORCE_THROW_EXCEPTION(socket_exception("DoH HTTP/2 connection failed"));
            }
            candidate->set_receive_timeout(config_.timeout);
            candidate->set_send_timeout(config_.timeout);
            ssl_context h2_context(ssl_method::tls_client);
            try {
                h2_context.set_verify_mode(config_.doh_verify ? ssl_verify::peer : ssl_verify::none);
                h2_context.set_alpn_protos({"h2", "http/1.1"});
                const string& server_name = config_.doh_tls_name.empty() ? endpoint.host : config_.doh_tls_name;
                candidate->init_client_ssl(h2_context, server_name);
            } catch (...) {
                candidate->close();
                candidate.reset();
            }
            if (candidate && candidate->get_alpn_negotiated() == "h2") {
                doh_h2_socket_ = move(candidate);
                doh_h2_encoder_ = make_unique<http::hpack_encoder>();
                doh_h2_decoder_ = make_unique<http::hpack_decoder>();
                doh_h2_next_stream_ = 1;
                first_request = true;
            } else if (candidate) {
                // Reuse the established TLS connection for the HTTP/1.1 fallback.
                // Opening a second TLS connection can race with servers that limit concurrent handshakes.
                socket = move(*candidate);
                socket_ready = true;
            }
        }

        if (doh_h2_socket_ && doh_h2_socket_->is_open() && doh_h2_socket_->get_alpn_negotiated() == "h2") {
            if (!doh_h2_encoder_ || !doh_h2_decoder_) {
                doh_h2_encoder_ = make_unique<http::hpack_encoder>();
                doh_h2_decoder_ = make_unique<http::hpack_decoder>();
            }
            const uint32_t stream_id = doh_h2_next_stream_;
            doh_h2_next_stream_ += 2;
            string error;
            auto body = doh_h2_exchange_sync(*doh_h2_socket_, host_header, endpoint.path.empty() ? "/" : endpoint.path,
                                             query, config_.timeout, &error, stream_id, first_request,
                                             doh_h2_encoder_.get(), doh_h2_decoder_.get());
            if (!body) {
                doh_h2_socket_->close();
                doh_h2_socket_.reset();
                doh_h2_encoder_.reset();
                doh_h2_decoder_.reset();
                throw dns_exception::network_error(error.empty() ? "DoH HTTP/2 exchange failed" : error);
            }
            auto result = parse_response(*body, query_id, case_pattern.view());
            if (require_dnssec_ && !result.authenticated_data) {
                throw dns_exception("DNSSEC validation failed: upstream response has AD=0");
            }
            update_cookie(cookie_key(), result);
            update_cache(create_cache_key(domain, type, qclass, &edns_options_), result);
            return result;
        }
    }

    if (!socket_ready) {
        try {
            socket.open();
            if (config_.tcp_fastopen) {
                enable_tcp_fastopen(socket);
            }
            if (!socket.connect(*address, config_.timeout)) {
                NEFORCE_THROW_EXCEPTION(dns_exception::network_error("DoH connection failed"));
            }
            socket.set_receive_timeout(config_.timeout);
            socket.set_send_timeout(config_.timeout);
        } catch (const dns_exception&) {
            throw;
        } catch (const exception&) {
            NEFORCE_THROW_EXCEPTION(dns_exception::network_error("DoH connection failed"));
        }
        ssl_context context(ssl_method::tls_client);
        try {
            context.set_verify_mode(config_.doh_verify ? ssl_verify::peer : ssl_verify::none);
            if (config_.doh_http2) {
                context.set_alpn_protos({"h2", "http/1.1"});
            }
            const string& server_name = config_.doh_tls_name.empty() ? endpoint.host : config_.doh_tls_name;
            socket.init_client_ssl(context, server_name);
        } catch (const exception&) {
            NEFORCE_THROW_EXCEPTION(dns_exception::network_error("DoH TLS handshake failed"));
        }
    }

    string request = "POST " + (endpoint.path.empty() ? "/" : endpoint.path) + " HTTP/1.1\r\nHost: " + host_header +
                     "\r\nContent-Type: application/dns-message\r\nAccept: application/dns-message\r\nConnection: "
                     "close\r\nContent-Length: " +
                     to_string(query.size()) + "\r\n\r\n";
    request.append(reinterpret_cast<const char*>(query.data()), query.size());
    try {
        socket.send_all(memory_view<const char>(request.data(), request.size()));
    } catch (const exception&) {
        throw dns_exception::network_error("DoH request send failed");
    }

    string response;
    char buffer[4096];
    const auto deadline = steady_clock::now() + config_.timeout;
    while (steady_clock::now() < deadline) {
        const ssize_t n = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
        if (n <= 0) {
            break;
        }
        response.append(buffer, static_cast<size_t>(n));
        const size_t header_end = response.find("\r\n\r\n");
        if (header_end != string::npos) {
            const string head = response.head(header_end + 4);
            if (!head.contains(" 200 ")) {
                throw dns_exception::network_error("DoH server returned a non-200 response");
            }
            const size_t cl = head.lowercase().find("content-length:");
            if (cl != string::npos) {
                const size_t value_start = cl + 15;
                const size_t value_end = head.find("\r\n", value_start);
                const string_view value = value_end == string::npos ? head.view(value_start)
                                                                    : head.view(value_start, value_end - value_start);
                const auto length = parse_decimal_u64(value);
                if (!length) {
                    break;
                }
                if (length.value() <= static_cast<uint64_t>(response.size() - (header_end + 4))) {
                    break;
                }
            }
        }
    }
    socket.close();

    const size_t header_end = response.find("\r\n\r\n");
    if (header_end == string::npos || !response.head(header_end).contains(" 200 ")) {
        NEFORCE_THROW_EXCEPTION(dns_exception::network_error("DoH response is incomplete"));
    }
    string body_error;
    const auto body = extract_doh_http1_body(response.view(), &body_error);
    if (!body) {
        NEFORCE_THROW_EXCEPTION(dns_exception::network_error(body_error.empty() ? "DoH body is invalid" : body_error));
    }
    auto result = parse_response(*body, query_id, case_pattern.view());
    if (require_dnssec_ && !result.authenticated_data) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNSSEC validation failed: upstream response has AD=0"));
    }
    update_cookie(cookie_key(), result);
    update_cache(create_cache_key(domain, type, qclass, &edns_options_), result);
    return result;
}

dns_query_result dns_resolver::query_single(const string_view domain, const dns_record::raw type,
                                            const dns_class qclass) {
    if (domain.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Domain name cannot be empty"));
    }
    if (ctx_ == nullptr) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNS client is not bound to a reactor"));
    }
    ensure_io_started();

    const auto cache_key = create_cache_key(domain, type, qclass, &edns_options_);
    if (auto cached = check_cache(cache_key)) {
        return move(*cached);
    }
    if (!config_.doh_url.empty()) {
        return query_doh_sync(domain, type, qclass);
    }
    if (use_tcp_ || config_.use_tls) {
        return query_tcp_sync(domain, type, qclass);
    }

    bool done = false;
    error_code error{};
    optional<dns_query_result> result;
    const auto op = start_query(domain, type, qclass, nullptr,
                                [&done, &error, &result](error_code ec, dns_query_result value) mutable {
                                    done = true;
                                    error = ec;
                                    result = move(value);
                                });

    const auto total_budget =
            static_cast<uint64_t>(config_.timeout.count()) * (static_cast<uint64_t>(max_udp_retries_) + 2);
    const auto deadline = steady_clock::now() + milliseconds(static_cast<int64_t>(total_budget));
    while (!done) {
        const auto now = steady_clock::now();
        if (now >= deadline) {
            op->do_cancel();
            NEFORCE_THROW_EXCEPTION(dns_exception::network_error("DNS query timed out"));
        }
        const auto remaining = time_cast<milliseconds>(deadline - now);
        const milliseconds poll = max(milliseconds{0}, min(remaining, milliseconds{100}));
        ctx_->run_one(poll);
    }

    if (error) {
        NEFORCE_THROW_EXCEPTION(system_exception(error));
    }
    if (!result) {
        NEFORCE_THROW_EXCEPTION(dns_exception::network_error("DNS query produced no result"));
    }
    if (require_dnssec_ && !result->authenticated_data) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNSSEC validation failed: upstream response has AD=0"));
    }
    return move(*result);
}

dns_query_result dns_resolver::query_iterative_sync(const string_view domain, const dns_record::raw type,
                                                    const dns_class qclass) {
    if (domain.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Domain name cannot be empty"));
    }

    const auto roots = iterative_server_list(
            config_.root_servers.empty() ? default_root_server_addresses() : config_.root_servers, config_.port);
    if (roots.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("No usable DNS root server address"));
    }

    function<dns_query_result(string_view, dns_record::raw, uint8_t)> resolve;
    resolve = [&](const string_view query_name, const dns_record::raw query_type,
                  const uint8_t depth) -> dns_query_result {
        if (depth > config_.max_iterative_depth) {
            NEFORCE_THROW_EXCEPTION(dns_exception("Iterative resolution exceeds maximum depth"));
        }

        string current = iterative_normalize(query_name);
        vector<ip_address> servers = roots;
        string zone;
        vector<string> visited_zones;
        uint8_t cname_hops = 0;
        vector<dns_record> chain_answers;
        const auto finish = [&chain_answers](dns_query_result result) {
            if (!chain_answers.empty()) {
                vector<dns_record> merged = move(chain_answers);
                merged.insert(merged.end(), result.answers.begin(), result.answers.end());
                result.answers = move(merged);
            }
            return result;
        };
        const uint64_t step_limit = 64 + static_cast<uint64_t>(config_.max_iterative_depth) * 4;

        for (uint64_t step = 0; step < step_limit; ++step) {
            const auto ask = [&](const string_view name,
                                 const dns_record::raw question_type) -> optional<dns_query_result> {
                optional<dns_query_result> response;
                exception_ptr last_error;
                for (const auto& server: servers) {
                    try {
                        const string server_cookie_key = cookie_key_for(server);
                        auto result = iterative_udp_query(server, name.empty() ? string_view(".") : name, question_type,
                                                          qclass, config_.timeout, dnssec_ok_ || require_dnssec_,
                                                          edns_udp_payload_, effective_edns_options(server_cookie_key));
                        if (!result) {
                            continue;
                        }
                        update_cookie(server_cookie_key, *result);
                        if (result->is_success() || result->response_code == dns_response::name_error) {
                            response = move(*result);
                            break;
                        }
                    } catch (...) {
                        last_error = current_exception();
                    }
                }
                if (last_error) {
                    rethrow_exception(last_error);
                }
                return response;
            };

            const string minimized = config_.qname_minimization ? iterative_minimized_name(current, zone) : current;
            const bool is_minimized = minimized != current;
            auto response =
                    ask(is_minimized ? minimized.view() : current.view(), is_minimized ? dns_record::NS : query_type);
            if (!response) {
                NEFORCE_THROW_EXCEPTION(dns_exception::network_error("Iterative DNS query failed"));
            }
            if (is_minimized &&
                (response->response_code == dns_response::name_error ||
                 (response->is_success() && response->answers.empty() && response->authorities.empty()))) {
                auto full = ask(current.view(), query_type);
                if (full) {
                    response = move(full);
                }
            }

            auto& result = *response;
            if (result.response_code == dns_response::name_error) {
                return finish(move(result));
            }

            bool has_answer = false;
            for (const auto& record: result.answers) {
                if (record.type == query_type) {
                    has_answer = true;
                    break;
                }
            }
            if (has_answer && !is_minimized) {
                return finish(move(result));
            }

            string cname_target;
            for (const auto& record: result.answers) {
                if (record.type == dns_record::CNAME && iterative_name_equal(record.name, current)) {
                    cname_target = iterative_normalize(record.data);
                    break;
                }
            }
            if (!cname_target.empty()) {
                if (++cname_hops > 8) {
                    NEFORCE_THROW_EXCEPTION(dns_exception("CNAME chain exceeds limit"));
                }
                chain_answers.insert(chain_answers.end(), result.answers.begin(), result.answers.end());
                current = move(cname_target);
                servers = roots;
                zone.clear();
                visited_zones.clear();
                continue;
            }

            if (is_minimized && result.authoritative) {
                vector<dns_record> referrals;
                for (const auto& record: result.answers) {
                    if (record.type == dns_record::NS && iterative_name_equal(record.name, minimized)) {
                        referrals.push_back(record);
                    }
                }
                if (!referrals.empty()) {
                    result.authorities = move(referrals);
                    result.authoritative = false;
                }
            }

            if (result.authoritative) {
                return finish(move(result));
            }

            string next_zone;
            for (const auto& record: result.authorities) {
                if (record.type != dns_record::NS) {
                    continue;
                }
                const string owner = iterative_normalize(record.name);
                if (!iterative_is_subdomain(current, owner)) {
                    continue;
                }
                if (!zone.empty() && !iterative_is_subdomain(owner, zone)) {
                    continue;
                }
                if (iterative_label_count(owner) <= iterative_label_count(zone)) {
                    continue;
                }
                if (next_zone.empty() || iterative_label_count(owner) > iterative_label_count(next_zone)) {
                    next_zone = owner;
                }
            }
            if (next_zone.empty()) {
                return finish(move(result));
            }

            for (const auto& visited: visited_zones) {
                if (visited == next_zone) {
                    NEFORCE_THROW_EXCEPTION(dns_exception("Iterative referral loop detected"));
                }
            }
            visited_zones.push_back(next_zone);

            vector<ip_address> next_servers;
            for (const auto& record: result.authorities) {
                if (record.type != dns_record::NS || iterative_normalize(record.name) != next_zone) {
                    continue;
                }
                const string target = iterative_normalize(record.data);
                if (target.empty()) {
                    continue;
                }

                auto addresses = iterative_extract_addresses(result.additional, target, config_.port);
                if (addresses.empty()) {
                    addresses = iterative_extract_addresses(result.answers, target, config_.port);
                }
                if (addresses.empty()) {
                    for (const auto ns_type: {dns_record::A, dns_record::AAAA}) {
                        try {
                            auto ns_result = resolve(target.view(), ns_type, static_cast<uint8_t>(depth + 1));
                            auto resolved = iterative_extract_addresses(ns_result.answers, target, config_.port);
                            addresses.insert(addresses.end(), resolved.begin(), resolved.end());
                            // NOLINTNEXTLINE(bugprone-empty-catch)
                        } catch (...) {
                            // ignore
                        }
                        if (!addresses.empty()) {
                            break;
                        }
                    }
                }
                for (const auto& address: addresses) {
                    bool duplicate = false;
                    for (const auto& existing: next_servers) {
                        if (existing == address) {
                            duplicate = true;
                            break;
                        }
                    }
                    if (!duplicate) {
                        next_servers.push_back(address);
                    }
                }
            }

            if (next_servers.empty()) {
                NEFORCE_THROW_EXCEPTION(dns_exception::network_error("No usable nameserver for referral"));
            }
            servers = move(next_servers);
            zone = move(next_zone);
        }

        NEFORCE_THROW_EXCEPTION(dns_exception("Iterative resolution step limit exceeded"));
    };

    const auto start = steady_clock::now();
    auto result = resolve(domain, type, 0);
    if (require_dnssec_ && !result.authenticated_data) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNSSEC validation failed: iterative response has AD=0"));
    }
    result.query_time = time_cast<milliseconds>(steady_clock::now() - start);
    update_cache(create_cache_key(domain, type, qclass, &edns_options_), result);
    return result;
}

vector<string> dns_resolver::resolve_a(const string_view domain) {
    string current_domain = domain;
    int cname_hops = 0;

    while (cname_hops < 5) {
        const auto result = query(current_domain.view(), dns_record::A);
        vector<string> ips;

        for (const auto& record: result.answers) {
            if (record.type == dns_record::A) {
                ips.push_back(record.data);
            }
        }

        if (!ips.empty()) {
            return ips;
        }

        bool found_cname = false;
        for (const auto& record: result.answers) {
            if (record.type == dns_record::CNAME) {
                current_domain = record.data;
                found_cname = true;
                break;
            }
        }

        if (!found_cname) {
            return ips;
        }
        ++cname_hops;
    }

    return {};
}

vector<string> dns_resolver::resolve_aaaa(const string_view domain) {
    string current_domain = domain;
    int cname_hops = 0;

    while (cname_hops < 5) {
        const auto result = query(current_domain.view(), dns_record::AAAA);
        vector<string> ips;

        for (const auto& record: result.answers) {
            if (record.type == dns_record::AAAA) {
                ips.push_back(record.data);
            }
        }

        if (!ips.empty()) {
            return ips;
        }

        bool found_cname = false;
        for (const auto& record: result.answers) {
            if (record.type == dns_record::CNAME) {
                current_domain = record.data;
                found_cname = true;
                break;
            }
        }

        if (!found_cname) {
            return ips;
        }
        ++cname_hops;
    }

    return {};
}

vector<string> dns_resolver::resolve_cname(const string_view domain) {
    const auto result = query(domain, dns_record::CNAME);
    vector<string> cnames;
    cnames.reserve(result.answers.size());

    for (const auto& record: result.answers) {
        if (record.type == dns_record::CNAME) {
            cnames.push_back(record.data);
        }
    }

    return cnames;
}

vector<string> dns_resolver::resolve_mx(const string_view domain) {
    const auto result = query(domain, dns_record::MX);
    vector<string> mx_records;
    mx_records.reserve(result.answers.size());

    for (const auto& record: result.answers) {
        if (record.type == dns_record::MX) {
            mx_records.push_back(record.data);
        }
    }

    return mx_records;
}

vector<string> dns_resolver::resolve_txt(const string_view domain) {
    const auto result = query(domain, dns_record::TXT);
    vector<string> txt_records;
    txt_records.reserve(result.answers.size());

    for (const auto& record: result.answers) {
        if (record.type == dns_record::TXT) {
            txt_records.push_back(record.data);
        }
    }
    return txt_records;
}

vector<dns_srv_record> dns_resolver::resolve_srv(const string_view domain) {
    const auto result = query(domain, dns_record::SRV);
    vector<dns_srv_record> srv_records;
    srv_records.reserve(result.answers.size());

    for (const auto& record: result.answers) {
        if (record.type == dns_record::SRV) {
            dns_srv_record srv;
            const auto parts = record.data.split(" ");
            if (parts.size() >= 4) {
                srv.priority = to_uint16(parts[0].view());
                srv.weight = to_uint16(parts[1].view());
                srv.port = to_uint16(parts[2].view());
                srv.target = parts[3];
                srv_records.push_back(srv);
            }
        }
    }
    return srv_records;
}

vector<dns_srv_record> dns_resolver::order_srv_records(vector<dns_srv_record> records) {
    sort(records.begin(), records.end(),
         [](const dns_srv_record& left, const dns_srv_record& right) { return left.priority < right.priority; });

    vector<dns_srv_record> ordered;
    ordered.reserve(records.size());
    size_t begin = 0;
    while (begin < records.size()) {
        size_t end = begin + 1;
        while (end < records.size() && records[end].priority == records[begin].priority) {
            ++end;
        }
        vector<dns_srv_record> remaining(records.begin() + static_cast<ptrdiff_t>(begin),
                                         records.begin() + static_cast<ptrdiff_t>(end));
        while (!remaining.empty()) {
            uint64_t total = 0;
            for (const auto& record: remaining) {
                total += record.weight;
            }
            size_t chosen = 0;
            if (total > 0) {
                const auto ticket = secret::next_int<uint64_t>(total);
                uint64_t cumulative = 0;
                for (size_t i = 0; i < remaining.size(); ++i) {
                    cumulative += remaining[i].weight;
                    if (ticket < cumulative) {
                        chosen = i;
                        break;
                    }
                }
            }
            ordered.push_back(remaining[chosen]);
            remaining.erase(remaining.begin() + static_cast<ptrdiff_t>(chosen));
        }
        begin = end;
    }
    return ordered;
}

vector<dns_srv_record> dns_resolver::resolve_srv_ordered(const string_view domain) {
    return order_srv_records(resolve_srv(domain));
}

optional<dns_srv_record> dns_resolver::select_srv(const string_view domain) {
    auto records = resolve_srv_ordered(domain);
    if (records.empty()) {
        return none;
    }
    return optional<dns_srv_record>{move(records.front())};
}

optional<dns_soa_record> dns_resolver::resolve_soa(const string_view domain) {
    const auto result = query(domain, dns_record::SOA);

    for (const auto& record: result.answers) {
        if (record.type == dns_record::SOA) {
            dns_soa_record soa;
            const auto parts = record.data.split(" ");
            if (parts.size() >= 7) {
                soa.mname = parts[0];
                soa.rname = parts[1];
                soa.serial = to_uint32(parts[2].view());
                soa.refresh = seconds{to_uint32(parts[3].view())};
                soa.retry = seconds{to_uint32(parts[4].view())};
                soa.expire = seconds{to_uint32(parts[5].view())};
                soa.minimum = seconds{to_uint32(parts[6].view())};
                return optional<dns_soa_record>{soa};
            }
        }
    }
    return none;
}

vector<ip_address> dns_resolver::resolve_host(const string_view host, const ports port, const bool prefer_ipv6) {
    vector<ip_address> ipv4;
    vector<ip_address> ipv6;
    try {
        for (const auto& address: resolve_aaaa(host)) {
            if (const auto parsed = ip_address::parse(address, port)) {
                ipv6.push_back(*parsed);
            }
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }
    try {
        for (const auto& address: resolve_a(host)) {
            if (const auto parsed = ip_address::parse(address, port)) {
                ipv4.push_back(*parsed);
            }
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }

    const auto rank = [this](const ip_address& address) {
        return sortlist_rank(address, system_config_ ? &*system_config_ : nullptr);
    };
    sort(ipv4.begin(), ipv4.end(),
         [&rank](const ip_address& lhs, const ip_address& rhs) { return rank(lhs) < rank(rhs); });
    sort(ipv6.begin(), ipv6.end(),
         [&rank](const ip_address& lhs, const ip_address& rhs) { return rank(lhs) < rank(rhs); });

    vector<ip_address> result;
    size_t v4_index = 0;
    size_t v6_index = 0;
    bool take_v6 = prefer_ipv6 ? true : !ipv6.empty();
    while (v4_index < ipv4.size() || v6_index < ipv6.size()) {
        if (take_v6 && v6_index < ipv6.size()) {
            result.push_back(ipv6[v6_index++]);
        } else if (!take_v6 && v4_index < ipv4.size()) {
            result.push_back(ipv4[v4_index++]);
        } else if (v6_index < ipv6.size()) {
            result.push_back(ipv6[v6_index++]);
        } else {
            result.push_back(ipv4[v4_index++]);
        }
        take_v6 = !take_v6;
    }
    return result;
}


vector<dns_endpoint> dns_resolver::resolve_endpoints(const string_view host, const string_view service,
                                                     const bool prefer_ipv6) {
    const auto port = service_to_port(service);
    if (!port) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Unknown service name or invalid port"));
    }
    vector<dns_endpoint> endpoints;
    for (const auto& address: resolve_host(host, *port, prefer_ipv6)) {
        endpoints.push_back(dns_endpoint{address, *port});
    }
    return endpoints;
}

unique_ptr<tcp_socket> dns_resolver::connect_endpoints(const vector<ip_address>& endpoints, const milliseconds timeout,
                                                       const milliseconds attempt_delay) {
    struct attempt {
        unique_ptr<tcp_socket> socket;
    };

    vector<attempt> attempts;
    size_t next_index = 0;
    auto next_start = steady_clock::now();
    const auto deadline = steady_clock::now() + timeout;
    auto start_one = [&]() -> unique_ptr<tcp_socket> {
        while (next_index < endpoints.size()) {
            const auto& endpoint = endpoints[next_index++];
            if (!endpoint.is_valid()) {
                continue;
            }
            auto socket = make_unique<tcp_socket>();
            try {
                socket->open(endpoint.is_ipv4() ? ip_family::inet4 : ip_family::inet6);
                socket->set_nonblocking(true);
            } catch (...) {
                continue;
            }
            const int result = ::connect(socket->native_handle(), endpoint.data(), endpoint.size());
            if (result == 0) {
                socket->set_nonblocking(false);
                return socket;
            }
            const int error = network_exception::last_error().value();
#ifdef NEFORCE_PLATFORM_WINDOWS
            const bool in_progress = error == WSAEWOULDBLOCK || error == WSAEINPROGRESS;
#else
            const bool in_progress = error == EINPROGRESS;
#endif
            if (in_progress) {
                attempts.push_back(attempt{move(socket)});
            }
        }
        return nullptr;
    };

    while (steady_clock::now() < deadline) {
        while (next_index < endpoints.size() && steady_clock::now() >= next_start) {
            if (auto connected = start_one()) {
                return connected;
            }
            next_start = steady_clock::now() + attempt_delay;
        }

        if (attempts.empty()) {
            if (next_index >= endpoints.size()) {
                break;
            }
            continue;
        }

        ::fd_set write_set;
        FD_ZERO(&write_set);
        native_socket_type max_fd = 0;
        for (const auto& entry: attempts) {
            const auto fd = entry.socket->native_handle();
            FD_SET(fd, &write_set);
#ifdef NEFORCE_PLATFORM_WINDOWS
            static_cast<void>(max_fd);
#else
            if (fd > max_fd) {
                max_fd = static_cast<int>(fd);
            }
#endif
        }

        ::timeval wait_time{};
        wait_time.tv_sec = 0;
        wait_time.tv_usec = 50L * 1000L;
#ifdef NEFORCE_PLATFORM_WINDOWS
        const int selected = ::select(0, nullptr, &write_set, nullptr, &wait_time);
#else
        const int selected = ::select(max_fd + 1, nullptr, &write_set, nullptr, &wait_time);
#endif
        if (selected <= 0) {
            continue;
        }

        for (size_t i = 0; i < attempts.size();) {
            const auto fd = attempts[i].socket->native_handle();
            if (FD_ISSET(fd, &write_set)) {
                int socket_error = 0;
                ::socklen_t length = sizeof(socket_error);
                if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&socket_error), &length) == 0 &&
                    socket_error == 0) {
                    auto connected = move(attempts[i].socket);
                    attempts.erase(attempts.begin() + static_cast<ptrdiff_t>(i));
                    for (auto& entry: attempts) {
                        entry.socket->close();
                    }
                    connected->set_nonblocking(false);
                    return connected;
                }
                attempts[i].socket->close();
                attempts.erase(attempts.begin() + static_cast<ptrdiff_t>(i));
                continue;
            }
            ++i;
        }
    }

    for (auto& entry: attempts) {
        entry.socket->close();
    }
    return nullptr;
}

unique_ptr<tcp_socket> dns_resolver::connect_host(const string_view host, const string_view service,
                                                  const milliseconds timeout, const bool prefer_ipv6) {
    const auto endpoints = resolve_endpoints(host, service, prefer_ipv6);
    vector<ip_address> addresses;
    addresses.reserve(endpoints.size());
    for (const auto& endpoint: endpoints) {
        addresses.push_back(endpoint.address);
    }
    return connect_endpoints(addresses, timeout);
}

string dns_resolver::reverse_name(const string_view ip) {
    if (ip.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("IP address cannot be empty"));
    }

    const string text(ip);
    if (ip.contains(':')) {
        byte_t address[16] = {};
        if (::inet_pton(AF_INET6, text.data(), address) != 1) {
            NEFORCE_THROW_EXCEPTION(dns_exception("Invalid IPv6 address"));
        }
        string reverse_domain;
        reverse_domain.reserve(4 * 32 + 9);
        for (int i = 15; i >= 0; --i) {
            reverse_domain += hex_char(static_cast<uint8_t>(address[i] & 0x0F));
            reverse_domain += '.';
            reverse_domain += hex_char(static_cast<uint8_t>((address[i] >> 4) & 0x0F));
            reverse_domain += '.';
        }
        reverse_domain += "ip6.arpa";
        return reverse_domain;
    }

    byte_t address[4] = {};
    if (::inet_pton(AF_INET, text.data(), address) != 1) {
        NEFORCE_THROW_EXCEPTION(dns_exception("Invalid IPv4 address"));
    }
    return to_string(address[3]) + "." + to_string(address[2]) + "." + to_string(address[1]) + "." +
           to_string(address[0]) + ".in-addr.arpa";
}

string dns_resolver::reverse_query(const string_view ip) {
    const string reverse_domain = reverse_name(ip);
    const auto result = query(reverse_domain.view(), dns_record::PTR);
    if (!result.answers.empty() && result.answers[0].type == dns_record::PTR) {
        return result.answers[0].data;
    }
    return "";
}

vector<dns_query_result> dns_resolver::batch_query(const vector<string>& domains, const dns_record::raw type) {
    if (domains.empty()) {
        return {};
    }
    if (ctx_ == nullptr) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNS client is not bound to a reactor"));
    }
    ensure_io_started();

    struct batch_state {
        size_t pending{0};
        vector<error_code> errors;
        vector<dns_query_result> results;

        explicit batch_state(const size_t count) :
        pending(count),
        errors(count),
        results(count) {}
    };

    const auto state = make_shared<batch_state>(domains.size());
    vector<shared_ptr<dns_query_state>> ops;
    ops.reserve(domains.size());
    for (size_t i = 0; i < domains.size(); ++i) {
        ops.push_back(start_query(domains[i].view(), type, dns_class::internet, nullptr,
                                  [state, i](error_code ec, dns_query_result result) mutable {
                                      state->errors[i] = ec;
                                      state->results[i] = move(result);
                                      if (state->pending > 0) {
                                          --state->pending;
                                      }
                                  }));
    }

    const auto total_budget =
            static_cast<uint64_t>(config_.timeout.count()) * (static_cast<uint64_t>(max_udp_retries_) + 2);
    const auto deadline = steady_clock::now() + milliseconds(total_budget);
    while (state->pending > 0) {
        const auto now = steady_clock::now();
        if (now >= deadline) {
            for (const auto& op: ops) {
                op->do_cancel();
            }
            break;
        }
        const auto remaining = time_cast<milliseconds>(deadline - now);
        const milliseconds poll = max(milliseconds{0}, min(remaining, milliseconds{100}));
        ctx_->run_one(poll);
    }

    vector<dns_query_result> results;
    results.reserve(domains.size());
    for (size_t i = 0; i < domains.size(); ++i) {
        if (state->errors[i]) {
            dns_query_result failed_result;
            failed_result.response_code = dns_response::server_failure;
            results.push_back(move(failed_result));
        } else {
            results.push_back(move(state->results[i]));
        }
    }
    return results;
}

optional<dns_query_result> dns_resolver::check_cache(const string& key) {
    if (!cache_ || !cache_->enabled()) {
        return none;
    }
    return cache_->get(key, false, nullptr);
}

optional<dns_query_result> dns_resolver::check_stale_cache(const string& key) {
    if (!cache_ || !cache_->enabled() || config_.cache.serve_stale.count() <= 0) {
        return none;
    }
    bool stale = false;
    auto result = cache_->get(key, true, &stale);
    if (result && stale) {
        result->stale = true;
        return result;
    }
    return none;
}

void dns_resolver::clear_cache() noexcept {
    if (cache_) {
        cache_->clear();
    }
}

void dns_resolver::update_cache(const string& key, const dns_query_result& result) {
    if (!cache_ || !cache_->enabled()) {
        return;
    }
    const bool key_has_ecs = key.contains("_ecs_");
    for (const auto& option: result.edns_options) {
        if (option.code != edns::client_subnet || option.data.size() < 4) {
            continue;
        }
        // A response scoped to a client subnet must never be stored under a scope-independent key,
        // otherwise another client could receive it.
        if (!key_has_ecs && option.data[3] > 0) {
            return;
        }
    }
    const seconds ttl = effective_cache_ttl(result, cache_ttl_);
    if (ttl.count() <= 0) {
        return;
    }
    cache_->put(key, result, ttl, ecs_scope_from_result(result));
}

string dns_resolver::ecs_scope_from_result(const dns_query_result& result) const {
    for (const auto& option: result.edns_options) {
        if (option.code != edns::client_subnet || option.data.size() < 4) {
            continue;
        }
        const auto family = static_cast<uint16_t>((option.data[0] << 8) | option.data[1]);
        const auto scope = static_cast<uint32_t>(option.data[3]);
        return to_string(family) + "/" + to_string(scope);
    }
    return {};
}

void dns_resolver::rebuild_cache() { cache_ = make_unique<dns_cache>(config_.cache); }

void dns_resolver::rebuild_server_pool() {
    server_pool_ = make_unique<dns_server_pool>(config_.health);
    if (!config_.server.empty()) {
        auto endpoint = parse_server_endpoint(config_.server, config_.port);
        server_pool_->add_server(endpoint.first, endpoint.second);
    }
    for (const auto& server: config_.servers) {
        if (!server.empty()) {
            auto endpoint = parse_server_endpoint(server, config_.port);
            server_pool_->add_server(endpoint.first, endpoint.second);
        }
    }
}

void dns_resolver::set_cache_capacity(const byte_size capacity) {
    config_.cache.capacity = capacity;
    rebuild_cache();
}

void dns_resolver::set_serve_stale(const seconds window) {
    config_.cache.serve_stale = window;
    rebuild_cache();
}

void dns_resolver::set_prefetch_threshold(const seconds threshold) {
    config_.cache.prefetch_threshold = threshold;
    rebuild_cache();
}

dns_cache_stats dns_resolver::cache_stats() const { return cache_ ? cache_->stats() : dns_cache_stats{}; }

void dns_resolver::set_context(reactor& ctx) noexcept { ctx_ = &ctx; }

reactor* dns_resolver::context() const noexcept { return ctx_; }

void dns_resolver::poll(milliseconds timeout) {
    if (ctx_ != nullptr) {
        ctx_->run_one(timeout);
    }
}

void dns_resolver::post(function<void()> handler) {
    if (ctx_ != nullptr) {
        ctx_->post(move(handler));
    }
}

vector<string> dns_resolver::prefetch_keys() const {
    return cache_ ? cache_->keys_needing_prefetch() : vector<string>{};
}

void dns_resolver::schedule_prefetch(const string& candidate, const dns_record::raw type, const dns_class qclass) {
    thread_pool* pool = background_pool();
    if (pool == nullptr) {
        return;
    }
    const auto cfg = config_;
    const string cache_key = create_cache_key(candidate.view(), type, qclass, &edns_options_);
    // NOLINTNEXTLINE(bugprone-exception-escape)
    pool->post_task([this, cfg, candidate, type, qclass, cache_key]() {
        try {
            reactor local_reactor;
            dns_resolver local(cfg, local_reactor);
            local.cookies_ = cookies_;
            const auto result = local.query_single(candidate.view(), type, qclass);
            update_cache(cache_key, result);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
    });
}

void dns_resolver::prefetch(const string_view domain, const dns_record::raw type, const dns_class qclass) {
    schedule_prefetch(domain, type, qclass);
}

bool dns_resolver::load_system_config() {
    auto loaded = dns_system_config::load_platform();
    if (!loaded) {
        return false;
    }
    set_system_config(move(*loaded));
    return true;
}

void dns_resolver::set_system_config(dns_system_config system_config) {
    system_config_ = move(system_config);
    apply_system_config(*system_config_);
}

bool dns_resolver::reload_system_config() {
    if (!system_config_ || !system_config_->reload_if_changed()) {
        return false;
    }
    apply_system_config(*system_config_);
    return true;
}

void dns_resolver::apply_system_config(const dns_system_config& system_config) {
    if (!system_config.nameservers.empty()) {
        config_.server = system_config.nameservers.front();
        config_.servers.assign(system_config.nameservers.begin() + 1, system_config.nameservers.end());
    }
    if (!system_config.search_domains.empty()) {
        config_.search_domains = system_config.search_domains;
    }
    config_.ndots = system_config.ndots;
    if (system_config.timeout.count() > 0) {
        config_.timeout = system_config.timeout;
    }
    config_.health.rotate = system_config.rotate;
    rebuild_server_pool();
}

vector<dns_server> dns_resolver::server_health() const {
    return server_pool_ ? server_pool_->snapshot() : vector<dns_server>{};
}

void dns_resolver::reset_server_health() {
    if (server_pool_) {
        server_pool_->reset();
    }
}

bool dns_resolver::validate_dnssec() const noexcept { return config_.validate_dnssec; }

void dns_resolver::set_max_udp_retries(const uint8_t retries) noexcept { max_udp_retries_ = retries; }

uint8_t dns_resolver::max_udp_retries() const noexcept { return max_udp_retries_; }

void dns_resolver::set_randomize_case(const bool enable) noexcept { case_randomize_ = enable; }

seconds dns_resolver::effective_cache_ttl(const dns_query_result& result, const seconds cap) {
    const bool nxdomain = result.full_rcode() == 3;
    bool nodata = false;
    if (result.is_success() && result.answers.empty()) {
        for (const auto& record: result.authorities) {
            if (record.type == dns_record::SOA) {
                nodata = true;
                break;
            }
        }
    }

    if (!result.is_success() && !nxdomain) {
        // RFC 2308 §5: only NXDOMAIN/NODATA are negatively cached;
        // SERVFAIL, REFUSED and other transient failures must not be cached.
        return seconds{0};
    }
    if (nxdomain || nodata) {
        for (const auto& record: result.authorities) {
            if (record.type != dns_record::SOA) {
                continue;
            }
            const size_t last_space = record.data.rfind(' ');
            seconds minimum = record.ttl;
            if (last_space != string::npos) {
                try {
                    minimum = seconds(uinteger64::parse(record.data.view(last_space + 1)).value());
                } catch (...) {
                    minimum = record.ttl;
                }
            }
            const int64_t negative =
                    min<int64_t>(record.ttl.count(), min<uint32_t>(minimum.count(), record.ttl.count()));
            const int64_t capped = min<int64_t>(negative, cap.count());
            return seconds(max<int64_t>(0, capped));
        }
        if (!nxdomain) {
            // NODATA without SOA has no RFC 2308 negative TTL.
            return seconds{0};
        }
        const int64_t capped = min<int64_t>(edns::negative_cache_ttl.count(), cap.count());
        return seconds(max<int64_t>(0, capped));
    }

    seconds min_record_ttl{numeric_traits<uint32_t>::max()};
    bool found = false;
    for (const auto& record: result.answers) {
        min_record_ttl = seconds{min(record.ttl.count(), min_record_ttl.count())};
        found = true;
    }
    if (!found) {
        // Do not cache an empty NOERROR response without a negative SOA.
        return seconds{0};
    }

    const int64_t effective = min<int64_t>(min_record_ttl.count(), cap.count());
    return seconds(max<int64_t>(0, effective));
}

byte_vector dns_resolver::build_query(const string_view domain, const dns_record::raw type, const dns_class qclass,
                                      const bool rd, const bool edns_enable, const bool dnssec_ok,
                                      const uint16_t edns_payload, const string_view case_pattern,
                                      const vector<dns_edns_option>& edns_options) {
    const string_view qname = case_pattern.empty() ? domain : case_pattern;
    return build_dns_query(qname, type, qclass, rd, edns_enable, dnssec_ok, edns_payload, edns_options);
}

dns_query_result dns_resolver::parse_response(const byte_vector& response, const uint16_t expected_id,
                                              const string_view expected_question) {
    return parse_dns_response(response, expected_id, expected_question);
}

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
