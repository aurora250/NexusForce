#include <NeForce/network/http/websocket/websocket_deflate.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/utility/byte_size.hpp>
#ifdef NEFORCE_SUPPORT_ZLIB
#    include <NeForce/compress/zlib_compress.hpp>
#    include <zlib.h>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr auto deflate_chunk_size = 16_KB;

    int clamp_window_bits(const int bits) noexcept { return bits < 8 ? 8 : (bits > 15 ? 15 : bits); }

    struct extension_param {
        string name;
        bool has_value;
        string value;
    };

    constexpr bool is_ows(const char c) noexcept { return c == ' ' || c == '\t'; }

    constexpr char ascii_lower(const char c) noexcept {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    }

    string ascii_lower_copy(const string_view text) {
        string result;
        result.reserve(text.size());
        for (size_t i = 0; i < text.size(); ++i) {
            result.push_back(ascii_lower(text[i]));
        }
        return result;
    }

    string_view trim_ows(string_view text) noexcept {
        while (!text.empty() && is_ows(text.front())) {
            text.remove_prefix(1);
        }
        while (!text.empty() && is_ows(text.back())) {
            text = text.substr(0, text.size() - 1);
        }
        return text;
    }

    bool parse_window_bits(const string_view text, int& bits) noexcept {
        if (text.empty() || text.size() > 2) {
            return false;
        }
        int parsed = 0;
        for (size_t i = 0; i < text.size(); ++i) {
            const char c = text[i];
            if (c < '0' || c > '9') {
                return false;
            }
            parsed = parsed * 10 + (c - '0');
        }
        if (parsed < 8 || parsed > 15) {
            return false;
        }
        bits = parsed;
        return true;
    }

    string window_bits_text(const int bits) {
        string text;
        if (bits >= 10) {
            text.push_back('1');
        }
        text.push_back(static_cast<char>('0' + (bits % 10)));
        return text;
    }

    void split_unquoted(const string_view text, const char delimiter, vector<string_view>& out) {
        bool quoted = false;
        bool escaped = false;
        size_t start = 0;
        for (size_t i = 0; i < text.size(); ++i) {
            const char c = text[i];
            if (escaped) {
                escaped = false;
                continue;
            }
            if (quoted && c == '\\') {
                escaped = true;
                continue;
            }
            if (c == '"') {
                quoted = !quoted;
                continue;
            }
            if (c == delimiter && !quoted) {
                out.push_back(text.substr(start, i - start));
                start = i + 1;
            }
        }
        out.push_back(text.substr(start));
    }

    bool parse_extension_param(const string_view raw, extension_param& param) {
        const string_view token = trim_ows(raw);
        if (token.empty()) {
            return false;
        }
        const size_t equals = token.find('=');
        if (equals == string_view::npos) {
            param.name = ascii_lower_copy(trim_ows(token));
            param.has_value = false;
            param.value.clear();
            return !param.name.empty();
        }
        param.name = ascii_lower_copy(trim_ows(token.substr(0, equals)));
        if (param.name.empty()) {
            return false;
        }
        string_view value = trim_ows(token.substr(equals + 1));
        param.has_value = true;
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
            value = value.substr(1, value.size() - 2);
            string unescaped;
            for (size_t i = 0; i < value.size(); ++i) {
                if (value[i] == '\\' && i + 1 < value.size()) {
                    unescaped.push_back(value[++i]);
                } else {
                    unescaped.push_back(value[i]);
                }
            }
            param.value = move(unescaped);
        } else {
            param.value = string(value);
        }
        return true;
    }
} // namespace


websocket_deflate::config websocket_deflate::config::negotiate(const string_view request_extensions) {
    static constexpr config rejected;

    if (request_extensions.empty()) {
        return rejected;
    }

    vector<string_view> offers;
    split_unquoted(request_extensions, ',', offers);

    for (const string_view raw_offer: offers) {
        const string_view offer = trim_ows(raw_offer);
        if (offer.empty()) {
            continue;
        }
        vector<string_view> parts;
        split_unquoted(offer, ';', parts);
        if (parts.empty()) {
            continue;
        }
        if (ascii_lower_copy(trim_ows(parts.front())) != "permessage-deflate") {
            continue;
        }

        config candidate;
        candidate.active = true;
        bool acceptable = true;
        bool seen_client_bits = false;
        bool seen_server_bits = false;
        bool seen_client_no_takeover = false;
        bool seen_server_no_takeover = false;

        for (size_t i = 1; i < parts.size() && acceptable; ++i) {
            extension_param param{};
            if (!parse_extension_param(parts[i], param)) {
                acceptable = false;
                break;
            }
            if (param.name == "client_max_window_bits") {
                if (seen_client_bits) {
                    acceptable = false;
                    break;
                }
                seen_client_bits = true;
                candidate.client_max_window_bits_set = true;
                if (param.has_value) {
                    int bits = 0;
                    if (!parse_window_bits(param.value.view(), bits)) {
                        acceptable = false;
                        break;
                    }
                    candidate.client_max_window_bits = bits;
                }
            } else if (param.name == "server_max_window_bits") {
                if (seen_server_bits || !param.has_value) {
                    acceptable = false;
                    break;
                }
                seen_server_bits = true;
                candidate.server_max_window_bits_set = true;
                int bits = 0;
                if (!parse_window_bits(param.value.view(), bits)) {
                    acceptable = false;
                    break;
                }
                // zlib cannot create a raw DEFLATE stream with an 8-bit window,
                // so an offer that constrains the server compressor to 8 bits
                // cannot be honored and must be declined (RFC 7692 §7).
                if (bits == 8) {
                    acceptable = false;
                    break;
                }
                candidate.server_max_window_bits = bits;
            } else if (param.name == "client_no_context_takeover") {
                if (seen_client_no_takeover || param.has_value) {
                    acceptable = false;
                    break;
                }
                seen_client_no_takeover = true;
                candidate.client_no_context_takeover = true;
            } else if (param.name == "server_no_context_takeover") {
                if (seen_server_no_takeover || param.has_value) {
                    acceptable = false;
                    break;
                }
                seen_server_no_takeover = true;
                candidate.server_no_context_takeover = true;
            } else {
                // RFC 7692 §7.1: an offer with an unknown parameter must be declined,
                // not partially accepted.
                acceptable = false;
            }
        }

        if (acceptable) {
            return candidate;
        }
    }

    return rejected;
}

string websocket_deflate::config::to_response_header() const {
    if (!active) {
        return {};
    }
    string result = "permessage-deflate";
    if (client_max_window_bits_set) {
        result += "; client_max_window_bits=" + window_bits_text(client_max_window_bits);
    }
    if (server_max_window_bits_set) {
        result += "; server_max_window_bits=" + window_bits_text(server_max_window_bits);
    }
    if (client_no_context_takeover) {
        result += "; client_no_context_takeover";
    }
    if (server_no_context_takeover) {
        result += "; server_no_context_takeover";
    }
    return result;
}

struct websocket_deflate::impl {
#ifdef NEFORCE_SUPPORT_ZLIB
    ::z_stream stream{};
    bool initialized = false;
#endif
    bool compress = false;
    int window_bits = 15;
    bool no_context_takeover = false;
};

websocket_deflate::websocket_deflate(const bool compress, const int window_bits, const bool no_context_takeover) :
impl_(make_unique<impl>()) {
    impl_->compress = compress;
    impl_->window_bits = clamp_window_bits(window_bits);
    impl_->no_context_takeover = no_context_takeover;
}

websocket_deflate::~websocket_deflate() {
#ifdef NEFORCE_SUPPORT_ZLIB
    if (impl_ != nullptr && impl_->initialized) {
        if (impl_->compress) {
            ignore = ::deflateEnd(&impl_->stream);
        } else {
            ignore = ::inflateEnd(&impl_->stream);
        }
    }
    impl_.reset();
#endif
}

websocket_deflate::websocket_deflate(websocket_deflate&& other) noexcept :
impl_(move(other.impl_)) {}

websocket_deflate& websocket_deflate::operator=(websocket_deflate&& other) noexcept {
    if (this != &other) {
#ifdef NEFORCE_SUPPORT_ZLIB
        if (impl_ != nullptr && impl_->initialized) {
            if (impl_->compress) {
                ignore = ::deflateEnd(&impl_->stream);
            } else {
                ignore = ::inflateEnd(&impl_->stream);
            }
        }
        impl_ = move(other.impl_);
#endif
        impl_->compress = other.impl_->compress;
        impl_->window_bits = other.impl_->window_bits;
        impl_->no_context_takeover = other.impl_->no_context_takeover;
        other.impl_->compress = false;
        other.impl_->window_bits = 15;
        other.impl_->no_context_takeover = true;
    }
    return *this;
}

bool websocket_deflate::ensure_initialized() {
#ifdef NEFORCE_SUPPORT_ZLIB
    if (impl_ == nullptr) {
        return false;
    }
    if (impl_->initialized) {
        return true;
    }
    int result = Z_OK;
    if (impl_->compress) {
        // Raw DEFLATE stream using the negotiated window size (negative windowBits).
        result = ::deflateInit2(&impl_->stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -impl_->window_bits, MAX_MEM_LEVEL,
                                Z_DEFAULT_STRATEGY);
    } else {
        result = ::inflateInit2(&impl_->stream, -impl_->window_bits);
        if (result != Z_OK && impl_->window_bits == 8) {
            // zlib cannot initialize a raw inflate stream with an 8-bit window (windowBits=8 is unsupported).
            // Inflating with a larger window is always safe for data produced by an 8-bit compressor,
            // so fall back to the smallest supported window instead of failing the connection.
            result = ::inflateInit2(&impl_->stream, -9);
        }
    }
    if (result != Z_OK) {
        return false;
    }
    impl_->initialized = true;
    return true;
#else
    return false;
#endif
}

void websocket_deflate::reset_context() {
#ifdef NEFORCE_SUPPORT_ZLIB
    if (impl_ == nullptr || !impl_->initialized) {
        return;
    }
    if (impl_->compress) {
        ignore = ::deflateReset(&impl_->stream);
    } else {
        ignore = ::inflateReset(&impl_->stream);
    }
#endif
}

string websocket_deflate::process(const string_view data, const bool is_final) {
    string output;
    const result result = process(data, is_final, byte_size{}, output);
#ifdef NEFORCE_SUPPORT_ZLIB
    if (result == result::output_too_large) {
        NEFORCE_THROW_EXCEPTION(zlib_exception("WebSocket deflate output exceeds limit"));
    }
    if (result == result::invalid_input) {
        NEFORCE_THROW_EXCEPTION(zlib_exception("WebSocket deflate stream error"));
    }
#else
    ignore = result;
#endif
    return output;
}

websocket_deflate::result websocket_deflate::process(const string_view data, const bool is_final,
                                                     const byte_size max_output_size, string& out) {
#ifdef NEFORCE_SUPPORT_ZLIB
    out.clear();
    if (!ensure_initialized()) {
        reset_context();
        return result::invalid_input;
    }

    // The receiver is expected to append the DEFLATE empty-block marker before inflating (RFC 7692 §7.2.3.1).
    string input;
    if (!impl_->compress && is_final) {
        input.reserve(data.size() + 4);
        if (!data.empty()) {
            input.append(data.data(), data.size());
        }
        input.push_back('\x00');
        input.push_back('\x00');
        input.push_back('\xFF');
        input.push_back('\xFF');
    }

    ::z_stream& stream = impl_->stream;
    if (impl_->compress) {
        stream.next_in = reinterpret_cast<::Bytef*>(const_cast<char*>(data.data()));
        stream.avail_in = static_cast<::uInt>(data.size());
    } else if (is_final) {
        stream.next_in = reinterpret_cast<::Bytef*>(input.data());
        stream.avail_in = static_cast<::uInt>(input.size());
    } else {
        stream.next_in = reinterpret_cast<::Bytef*>(const_cast<char*>(data.data()));
        stream.avail_in = static_cast<::uInt>(data.size());
    }

    byte_t buffer[deflate_chunk_size.bytes()];
    bool stream_ended = false;
    while (true) {
        stream.next_out = buffer;
        stream.avail_out = static_cast<::uInt>(sizeof(buffer));

        const int flush = (is_final && impl_->compress) ? Z_SYNC_FLUSH : (impl_->compress ? Z_NO_FLUSH : Z_SYNC_FLUSH);
        const int code = impl_->compress ? ::deflate(&stream, flush) : ::inflate(&stream, flush);
        if (code != Z_OK && code != Z_BUF_ERROR && code != Z_STREAM_END) {
            reset_context();
            return result::invalid_input;
        }

        const size_t produced = sizeof(buffer) - stream.avail_out;
        if (produced > 0) {
            if (!max_output_size.is_zero() && out.size() + produced > max_output_size.bytes()) {
                reset_context();
                return result::output_too_large;
            }
            out.append(reinterpret_cast<const char*>(buffer), produced);
        }

        if (code == Z_STREAM_END) {
            stream_ended = true;
            break;
        }
        if (stream.avail_out != 0 && stream.avail_in == 0) {
            break;
        }
        if (produced == 0 && stream.avail_out != 0) {
            // No progress with spare output space while input remains:
            // the compressed stream is truncated or corrupt.
            reset_context();
            return result::invalid_input;
        }
    }

    if (impl_->compress && is_final) {
        // RFC 7692 §7.2.3.1: strip the trailing 0x00 0x00 0xFF 0xFF marker.
        if (out.size() < 4 || static_cast<byte_t>(out[out.size() - 4]) != 0x00 ||
            static_cast<byte_t>(out[out.size() - 3]) != 0x00 || static_cast<byte_t>(out[out.size() - 2]) != 0xFF ||
            static_cast<byte_t>(out[out.size() - 1]) != 0xFF) {
            reset_context();
            return result::invalid_input;
        }
        out.resize(out.size() - 4);
    }

    if (!impl_->compress && stream_ended) {
        // A peer may end a DEFLATE stream with BFINAL=1 even when context takeover was negotiated;
        // the next message starts a fresh stream.
        reset_context();
    } else if (is_final && impl_->no_context_takeover) {
        reset_context();
    }
#else
    ignore = is_final;
    ignore = max_output_size;
    out = data;
#endif
    return result::ok;
}

int websocket_deflate::window_bits() const noexcept { return impl_->window_bits; }

bool websocket_deflate::is_compress() const noexcept { return impl_->compress; }

bool websocket_deflate::no_context_takeover() const noexcept { return impl_->no_context_takeover; }

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
