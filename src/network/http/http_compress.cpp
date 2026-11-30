#include <NeForce/network/http/http_compress.hpp>
#ifdef NEFORCE_SUPPORT_ZLIB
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

    encoding_choice select_encoding(const string_view accept_encoding) {
        encoding_choice choice;
        if (accept_encoding.empty()) {
            return choice;
        }

        double q_gzip = 0.0;
        double q_deflate = 0.0;
        double q_identity = 1.0;
        double q_star = -1.0;
        bool gzip_explicit = false;
        bool deflate_explicit = false;
        bool identity_explicit = false;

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
                if (http_iequals(coding, "gzip")) {
                    q_gzip = q;
                    gzip_explicit = true;
                } else if (http_iequals(coding, "deflate")) {
                    q_deflate = q;
                    deflate_explicit = true;
                } else if (http_iequals(coding, "identity")) {
                    q_identity = q;
                    identity_explicit = true;
                } else if (coding == "*") {
                    q_star = q;
                }
            }
            if (comma == accept_encoding.size()) {
                break;
            }
        }

        if (q_star >= 0.0) {
            if (!gzip_explicit) {
                q_gzip = q_star;
            }
            if (!deflate_explicit) {
                q_deflate = q_star;
            }
            if (!identity_explicit) {
                q_identity = q_star;
            }
        }

        // RFC 9110 §12.5.3: pick the most preferred acceptable coding.
        if (q_gzip > 0.0 && q_gzip >= q_deflate) {
            choice.coding = "gzip";
            return choice;
        }
        if (q_deflate > 0.0) {
            choice.coding = "deflate";
            return choice;
        }
        if (q_identity <= 0.0) {
            choice.acceptable = false;
        }
        return choice;
    }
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

    if (response.body.size() < min_size.bytes()) {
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
        return;
    }

    try {
        // RFC 9110 §8.4.1.2: the "deflate" coding is zlib-wrapped (RFC 1950).
        const auto format = (encoding.coding == "gzip") ? compress_format::gzip : compress_format::zlib;
        zlib_compressor::stream_compressor compressor(compress_level::default_level,
                                                      compress_strategy::default_strategy, format);
        const byte_vector compressed = compressor.compress(response.body.view(), true);
        response.body = string(reinterpret_cast<const char*>(compressed.data()), compressed.size());
        response.set_header(http_key::Content_Encoding(), encoding.coding);

        if (response.chunked_encoding) {
            for (auto it = response.headers.begin(); it != response.headers.end();) {
                if (http_iequals(it->first.view(), http_key::Content_Length().view())) {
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
