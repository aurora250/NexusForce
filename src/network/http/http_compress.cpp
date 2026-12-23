#include <NeForce/network/http/http_compress.hpp>
#ifdef NEFORCE_SUPPORT_ZLIB
#    ifdef NEFORCE_SUPPORT_BROTLI
#        include <brotli/encode.h>
#    endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr string_view skip_prefixes[] = {
            "image/",
            "video/",
            "audio/",
            "application/zip",
            "application/gzip",
            "application/x-gzip",
            "application/x-compress",
            "application/x-compressed",
            "application/x-7z-compressed",
            "application/x-rar-compressed",
            "application/x-tar",
            "application/x-bzip2",
            "application/x-zstd",
            "application/zstd",
            "application/br",
            "application/x-brotli",
            "font/woff2",
            "application/octet-stream",
    };

    bool is_compressible(const string_view content_type) {
        if (content_type.empty()) {
            return true;
        }

        for (const auto& prefix: skip_prefixes) {
            if (content_type.starts_with(prefix)) {
                return false;
            }
        }
        return true;
    }

    struct encoding_choice {
        string coding;
        bool acceptable{true};
    };

    double parse_quality(const string_view params) noexcept {
        size_t pos = 0;
        while (pos < params.size()) {
            size_t semi = params.find(';', pos);
            if (semi == string_view::npos) {
                semi = params.size();
            }
            const string_view item = http_trim_ows(params.view(pos, semi - pos));
            pos = semi + 1;
            if (item.size() > 2 && http_iequals(item.head(2), "q=")) {
                try {
                    const double q = float64::parse(item.tail(2)).value();
                    if (q < 0.0 || q > 1.0) {
                        return 0.0;
                    }
                    return q;
                } catch (...) {
                    return 0.0;
                }
            }
            if (semi == params.size()) {
                break;
            }
        }
        return 1.0;
    }

    struct encoding_qualities {
        double br{0.0};
        double gzip{0.0};
        double deflate{0.0};
        double identity{1.0};
        double star{-1.0};
        bool br_explicit{false};
        bool gzip_explicit{false};
        bool deflate_explicit{false};
        bool identity_explicit{false};
    };

    encoding_qualities parse_accept_encoding(const string_view accept_encoding) {
        encoding_qualities qualities;
        size_t pos = 0;
        while (pos <= accept_encoding.size()) {
            size_t comma = accept_encoding.find(',', pos);
            if (comma == string_view::npos) {
                comma = accept_encoding.size();
            }
            const string_view item = http_trim_ows(accept_encoding.view(pos, comma - pos));
            pos = comma + 1;
            if (!item.empty()) {
                const size_t semi = item.find(';');
                const string_view coding = http_trim_ows(semi == string_view::npos ? item : item.head(semi));
                const double q = semi == string_view::npos ? 1.0 : parse_quality(item.tail(semi + 1));
                if (http_iequals(coding, "br")) {
                    qualities.br = q;
                    qualities.br_explicit = true;
                } else if (http_iequals(coding, "gzip")) {
                    qualities.gzip = q;
                    qualities.gzip_explicit = true;
                } else if (http_iequals(coding, "deflate")) {
                    qualities.deflate = q;
                    qualities.deflate_explicit = true;
                } else if (http_iequals(coding, "identity")) {
                    qualities.identity = q;
                    qualities.identity_explicit = true;
                } else if (coding == "*") {
                    qualities.star = q;
                }
            }
            if (comma == accept_encoding.size()) {
                break;
            }
        }
        return qualities;
    }

    encoding_choice select_encoding(const string_view accept_encoding) {
        encoding_choice choice;
        if (accept_encoding.empty()) {
            return choice;
        }

        encoding_qualities qualities = parse_accept_encoding(accept_encoding);
        if (qualities.star >= 0.0) {
            if (!qualities.br_explicit) {
                qualities.br = qualities.star;
            }
            if (!qualities.gzip_explicit) {
                qualities.gzip = qualities.star;
            }
            if (!qualities.deflate_explicit) {
                qualities.deflate = qualities.star;
            }
            if (!qualities.identity_explicit) {
                qualities.identity = qualities.star;
            }
        }

        // Supported codings only. When Brotli is not compiled in,
        // "br" is ignored and negotiation falls back to gzip / deflate / identity.
        double best_q = 0.0;
        const char* best = nullptr;
#    ifdef NEFORCE_SUPPORT_BROTLI
        if (qualities.br > best_q) {
            best_q = qualities.br;
            best = "br";
        }
#    endif
        if (qualities.gzip > best_q) {
            best_q = qualities.gzip;
            best = "gzip";
        }
        if (qualities.deflate > best_q) {
            best_q = qualities.deflate;
            best = "deflate";
        }

        // RFC 9110 §12.5.3: equal q values prefer br > gzip > deflate;
        // strictly greater q values always win.
        if (best != nullptr) {
            choice.coding = best;
            return choice;
        }
        if (qualities.identity <= 0.0) {
            choice.acceptable = false;
        }
        return choice;
    }

#    ifdef NEFORCE_SUPPORT_BROTLI
    bool brotli_compress(const string_view input, const int quality, byte_vector& output) {
        const size_t bound = ::BrotliEncoderMaxCompressedSize(input.size());
        if (bound == 0) {
            return false;
        }
        output.resize(bound);
        size_t encoded_size = bound;
        const int clamped_quality = quality < BROTLI_MIN_QUALITY
                                            ? BROTLI_MIN_QUALITY
                                            : (quality > BROTLI_MAX_QUALITY ? BROTLI_MAX_QUALITY : quality);
        if (::BrotliEncoderCompress(clamped_quality, BROTLI_DEFAULT_WINDOW, ::BROTLI_MODE_GENERIC, input.size(),
                                    reinterpret_cast<const uint8_t*>(input.data()), &encoded_size,
                                    output.data()) == BROTLI_FALSE) {
            output.clear();
            return false;
        }
        output.resize(encoded_size);
        return true;
    }
#    endif
} // namespace


void compress_filter::post_filter(http_request& request, http_response& response) {
    if (!enabled) {
        return;
    }

    if (request.method.is_head()) {
        return;
    }

    // Only complete 200 responses may be transformed.
    // 206 carries byte-range semantics that compression would invalidate (RFC 9110 §14.4).
    if (response.status != http_status::ok) {
        return;
    }

    if (!response.header(http_key::Content_Encoding()).empty()) {
        return;
    }

    if (response.body.size() < min_size.bytes() || response.body.empty()) {
        return;
    }

    const auto content_type = response.header(http_key::Content_Type());
    if (!is_compressible(content_type)) {
        return;
    }

    const auto accept_encoding = request.header("Accept-Encoding");
    const encoding_choice encoding = select_encoding(accept_encoding);
    if (!encoding.acceptable) {
        // Every available coding, including identity, was refused.
        response.status = http_status::not_acceptable;
        response.status_message = "Not Acceptable";
        response.body.clear();
        response.set_header(http_key::Vary(), "Accept-Encoding");
        return;
    }
    if (encoding.coding.empty()) {
        const auto vary = response.header(http_key::Vary());
        if (vary.empty()) {
            response.set_header(http_key::Vary(), "Accept-Encoding");
        } else if (!http_header_list_contains(vary, "Accept-Encoding")) {
            response.set_header(http_key::Vary(), string(vary) + ", Accept-Encoding");
        }
        return;
    }

    try {
        if (encoding.coding == "br") {
#    ifdef NEFORCE_SUPPORT_BROTLI
            byte_vector compressed;
            if (!brotli_compress(response.body.view(), brotli_quality, compressed)) {
                return;
            }
            response.body = string(reinterpret_cast<const char*>(compressed.data()), compressed.size());
#    else
            return;
#    endif
        } else {
            // RFC 9110 §8.4.1.2: the "deflate" coding is zlib-wrapped (RFC 1950).
            const auto format = (encoding.coding == "gzip") ? compress_format::gzip : compress_format::zlib;
            zlib_compressor::stream_compressor compressor(compress_level::default_level,
                                                          compress_strategy::default_strategy, format);
            const byte_vector compressed = compressor.compress(response.body.view(), true);
            response.body = string(reinterpret_cast<const char*>(compressed.data()), compressed.size());
        }
        response.set_header(http_key::Content_Encoding(), encoding.coding);

        if (response.chunked_encoding) {
            for (auto it = response.headers.begin(); it != response.headers.end();) {
                if (http_iequals(it->first.view(), http_key::Content_Length())) {
                    it = response.headers.erase(it);
                } else {
                    ++it;
                }
            }
        } else {
            response.set_header(http_key::Content_Length(), to_string(response.body.size()));
        }

        // A strong validator must not survive a representation change.
        const auto etag = response.header(http_key::ETag());
        if (!etag.empty() && !etag.starts_with("W/")) {
            response.set_header(http_key::ETag(), "W/" + string(etag));
        }

        const auto vary = response.header(http_key::Vary());
        if (vary.empty()) {
            response.set_header(http_key::Vary(), "Accept-Encoding");
        } else if (!http_header_list_contains(vary, "Accept-Encoding")) {
            response.set_header(http_key::Vary(), string(vary) + ", Accept-Encoding");
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
