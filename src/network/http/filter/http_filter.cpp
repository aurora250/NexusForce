#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/numeric/random.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/network/http/async_filter.hpp>
#include <NeForce/network/http/filter/http_filter.hpp>
#include <NeForce/network/http/http_range.hpp>
#include <NeForce/network/util/url.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    void set_internal_error(http_response& response) {
        response.status = http_status::internal_server_error;
        response.status_message = "Internal Server Error";
        response.set_content_type(http_content::PLAIN_TEXT());
        response.body = "Internal Server Error";
    }

    void clear_cors_headers(http_response& response) {
        for (auto it = response.headers.begin(); it != response.headers.end();) {
            if (it->first.starts_with("Access-Control-") || it->first.starts_with("access-control-")) {
                it = response.headers.erase(it);
            } else {
                ++it;
            }
        }
    }

    void append_vary(http_response& response, const string_view token) {
        const auto vary = response.header(http_key::Vary());
        if (vary.empty()) {
            response.set_header(http_key::Vary(), string(token));
        } else if (!http_header_list_contains(vary, token)) {
            response.set_header(http_key::Vary(), string(vary) + ", " + string(token));
        }
    }

    double parse_accept_quality(const string_view params) noexcept {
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
                    return (q < 0.0 || q > 1.0) ? 0.0 : q;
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

    struct precompressed_preferences {
        double br{0.0};
        double gzip{0.0};
        double star{-1.0};
        bool br_explicit{false};
        bool gzip_explicit{false};
    };

    precompressed_preferences parse_precompressed_preferences(const string_view accept_encoding) {
        precompressed_preferences prefs;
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
                const double q = semi == string_view::npos ? 1.0 : parse_accept_quality(item.tail(semi + 1));
                if (http_iequals(coding, "br")) {
                    prefs.br = q;
                    prefs.br_explicit = true;
                } else if (http_iequals(coding, "gzip")) {
                    prefs.gzip = q;
                    prefs.gzip_explicit = true;
                } else if (coding == "*") {
                    prefs.star = q;
                }
            }
            if (comma == accept_encoding.size()) {
                break;
            }
        }
        return prefs;
    }

    struct precompressed_variant {
        string suffix;
        string coding;
    };

    optional<precompressed_variant> choose_precompressed_variant(const string_view accept_encoding) {
        if (accept_encoding.empty()) {
            return none;
        }
        precompressed_preferences prefs = parse_precompressed_preferences(accept_encoding);
        if (prefs.star >= 0.0) {
            if (!prefs.br_explicit) {
                prefs.br = prefs.star;
            }
            if (!prefs.gzip_explicit) {
                prefs.gzip = prefs.star;
            }
        }
        if (prefs.br > 0.0 && prefs.br >= prefs.gzip) {
            return optional<precompressed_variant>{precompressed_variant{".br", "br"}};
        }
        if (prefs.gzip > 0.0) {
            return optional<precompressed_variant>{precompressed_variant{".gz", "gzip"}};
        }
        return none;
    }
} // namespace


void http_filter_chain::add_filter(unique_ptr<http_filter> filter) {
    if (filter) {
        filters_.push_back({move(filter), true});
    }
}

void http_filter_chain::add_filter_ref(http_filter* filter) {
    if (filter != nullptr) {
        filters_.push_back({unique_ptr<http_filter>(filter), false});
    }
}

void http_filter_chain::clear() noexcept {
    for (auto& entry: filters_) {
        if (!entry.owned) {
            static_cast<void>(entry.filter.release());
        }
    }
    filters_.clear();
}

void http_filter_chain::handle_exception(http_request& request, http_response& response, const exception& e) {
    if (exception_handler_) {
        exception_handler_(request, response, e);
        return;
    }
    set_internal_error(response);
}

void http_filter_chain::handle_unknown_exception(http_request& request, http_response& response) {
    if (exception_handler_) {
        try {
            exception_handler_(request, response, value_exception("Filter raised an unknown exception."));
            return;
        } catch (...) {
            set_internal_error(response);
            return;
        }
    }
    set_internal_error(response);
}

bool http_filter_chain::execute_pre_filters(http_request& request, http_response& response) {
    for (const auto& entry: filters_) {
        if (!entry.filter) {
            continue;
        }

        try {
            if (!entry.filter->pre_filter(request, response)) {
                return false;
            }
        } catch (const exception& e) {
            handle_exception(request, response, e);
            return false;
        } catch (...) {
            handle_unknown_exception(request, response);
            return false;
        }
    }
    return true;
}

void http_filter_chain::execute_post_filters(http_request& request, http_response& response) {
    // Reverse registration order so the first installed filter observes the final response (security headers, logging, ...).
    for (auto it = filters_.rbegin(); it != filters_.rend(); ++it) {
        if (!it->filter) {
            continue;
        }

        try {
            it->filter->post_filter(request, response);
        } catch (const exception& e) {
            handle_exception(request, response, e);
        } catch (...) {
            handle_unknown_exception(request, response);
        }
    }
}

void http_filter_chain::execute_filters(http_request& request, http_response& response) {
    for (const auto& entry: filters_) {
        if (!entry.filter) {
            continue;
        }

        try {
            entry.filter->do_filter(request, response);
        } catch (const exception& e) {
            handle_exception(request, response, e);
        } catch (...) {
            handle_unknown_exception(request, response);
        }
    }
}

void http_filter_chain::execute_pre_filters_async(http_request& request, http_response& response, http_context& ctx,
                                                  function<void(bool)> next) {
    const auto* filters = &filters_;

    struct chain_state : enable_shared_from_this<chain_state> {
        http_filter_chain* owner = nullptr;
        const vector<filter_entry>* filters;
        size_t index = 0;
        http_request* request_raw = nullptr;
        http_response* response_raw = nullptr;
        http_context* ctx_raw = nullptr;
        shared_ptr<http_request> request_own;
        shared_ptr<http_response> response_own;
        shared_ptr<http_context> ctx_own;
        function<void(bool)> next;
        bool migrated = false;
        atomic<bool> finished{false};

        http_request& req() { return migrated ? *request_own : *request_raw; }
        http_response& res() { return migrated ? *response_own : *response_raw; }
        http_context& c() { return migrated ? *ctx_own : *ctx_raw; }

        void ensure_ownership() {
            if (migrated) {
                return;
            }
            request_own = make_shared<http_request>(*request_raw);
            response_own = make_shared<http_response>(*response_raw);
            ctx_own = make_shared<http_context>(*ctx_raw);
            migrated = true;
        }

        void finish(const bool ok) {
            if (finished.exchange(true)) {
                return;
            }
            if (migrated) {
                *request_raw = move(*request_own);
                *response_raw = move(*response_own);
                *ctx_raw = move(*ctx_own);
            }
            next(ok);
        }

        void run_next() {
            if (finished) {
                return;
            }
            if (index >= filters->size()) {
                finish(true);
                return;
            }
            const auto& entry = (*filters)[index++];
            if (!entry.filter) {
                run_next();
                return;
            }
            auto* af = dynamic_cast<async_filter*>(entry.filter.get());
            if (af != nullptr) {
                ensure_ownership();
                auto self = shared_from_this();
                // One-shot guard: a filter that invokes next more than once must not advance the chain twice.
                auto answered = make_shared<atomic<bool>>(false);
                try {
                    af->pre_filter_async(req(), res(), c(), [self, answered](bool ok) {
                        if (answered->exchange(true)) {
                            return;
                        }
                        if (self->finished) {
                            return;
                        }
                        if (ok) {
                            self->run_next();
                        } else {
                            self->finish(false);
                        }
                    });
                } catch (const exception& e) {
                    owner->handle_exception(req(), res(), e);
                    finish(false);
                } catch (...) {
                    owner->handle_unknown_exception(req(), res());
                    finish(false);
                }
            } else {
                try {
                    if (!entry.filter->pre_filter(req(), res())) {
                        finish(false);
                        return;
                    }
                } catch (const exception& e) {
                    owner->handle_exception(req(), res(), e);
                    finish(false);
                    return;
                } catch (...) {
                    owner->handle_unknown_exception(req(), res());
                    finish(false);
                    return;
                }
                run_next();
            }
        }
    };

    const auto state = make_shared<chain_state>();
    state->owner = this;
    state->filters = filters;
    state->request_raw = &request;
    state->response_raw = &response;
    state->ctx_raw = &ctx;
    state->next = move(next);
    state->run_next();
}

void http_filter_chain::execute_post_filters_async(http_request& request, http_response& response, http_context& ctx,
                                                   function<void()> next) {
    const auto* filters = &filters_;

    struct chain_state : enable_shared_from_this<chain_state> {
        http_filter_chain* owner = nullptr;
        const vector<filter_entry>* filters;
        size_t index = 0;
        http_request* request_raw = nullptr;
        http_response* response_raw = nullptr;
        http_context* ctx_raw = nullptr;
        shared_ptr<http_request> request_own;
        shared_ptr<http_response> response_own;
        shared_ptr<http_context> ctx_own;
        function<void()> next;
        bool migrated = false;
        atomic<bool> finished{false};

        http_request& req() { return migrated ? *request_own : *request_raw; }
        http_response& res() { return migrated ? *response_own : *response_raw; }
        http_context& c() { return migrated ? *ctx_own : *ctx_raw; }

        void ensure_ownership() {
            if (migrated) {
                return;
            }
            request_own = make_shared<http_request>(*request_raw);
            response_own = make_shared<http_response>(*response_raw);
            ctx_own = make_shared<http_context>(*ctx_raw);
            migrated = true;
        }

        void finish() {
            if (finished.exchange(true)) {
                return;
            }
            if (migrated) {
                *request_raw = move(*request_own);
                *response_raw = move(*response_own);
                *ctx_raw = move(*ctx_own);
            }
            next();
        }

        void run_next() {
            if (finished) {
                return;
            }
            if (index == 0) {
                finish();
                return;
            }
            // Reverse order, matching the synchronous post filter path.
            const auto& entry = (*filters)[--index];
            if (!entry.filter) {
                run_next();
                return;
            }
            auto* af = dynamic_cast<async_filter*>(entry.filter.get());
            if (af != nullptr) {
                ensure_ownership();
                auto self = shared_from_this();
                auto answered = make_shared<atomic<bool>>(false);
                try {
                    af->post_filter_async(req(), res(), c(), [self, answered](bool /*ok*/) {
                        if (answered->exchange(true)) {
                            return;
                        }
                        if (!self->finished) {
                            self->run_next();
                        }
                    });
                } catch (const exception& e) {
                    owner->handle_exception(req(), res(), e);
                    run_next();
                } catch (...) {
                    owner->handle_unknown_exception(req(), res());
                    run_next();
                }
            } else {
                try {
                    entry.filter->post_filter(req(), res());
                } catch (const exception& e) {
                    owner->handle_exception(req(), res(), e);
                } catch (...) {
                    owner->handle_unknown_exception(req(), res());
                }
                run_next();
            }
        }
    };

    const auto state = make_shared<chain_state>();
    state->owner = this;
    state->filters = filters;
    state->index = filters->size();
    state->request_raw = &request;
    state->response_raw = &response;
    state->ctx_raw = &ctx;
    state->next = move(next);
    state->run_next();
}

bool cors_filter::pre_filter(http_request& request, http_response& response) {
    if (allowed_origins.empty()) {
        return true;
    }

    const auto origin = request.header(http_key::Origin());
    if (origin.empty()) {
        return true;
    }

    const bool wildcard = allowed_origins == "*";
    const bool origin_allowed = wildcard || http_header_list_contains(allowed_origins.view(), origin);
    if (!origin_allowed) {
        // Not a CORS request we serve: leave the response without CORS headers.
        return true;
    }

    const string_view requested_method = request.header(http_key::Access_Control_Request_Method());
    const bool is_preflight = request.method.is_options() && !requested_method.empty();

    if (is_preflight) {
        const string allowed_method_list = allowed_methods.to_string();
        if (!http_header_list_contains(allowed_method_list.view(), requested_method)) {
            clear_cors_headers(response);
            response.status = http_status::forbidden;
            response.status_message = "Forbidden";
            response.body = "CORS preflight rejected";
            return false;
        }

        const bool any_header_allowed = allowed_headers == "*";
        const string_view requested_headers = request.header(http_key::Access_Control_Request_Headers());
        size_t pos = 0;
        while (!requested_headers.empty() && pos <= requested_headers.size()) {
            size_t comma = requested_headers.find(',', pos);
            if (comma == string_view::npos) {
                comma = requested_headers.size();
            }
            const string_view header_name = http_trim_ows(requested_headers.view(pos, comma - pos));
            if (!header_name.empty() && !any_header_allowed &&
                !http_header_list_contains(allowed_headers.view(), header_name)) {
                clear_cors_headers(response);
                response.status = http_status::forbidden;
                response.status_message = "Forbidden";
                response.body = "CORS preflight rejected";
                return false;
            }
            if (comma == requested_headers.size()) {
                break;
            }
            pos = comma + 1;
        }
    }

    // Credentialed requests must echo the exact origin;
    // ACAO:* is illegal with Access-Control-Allow-Credentials:true (WHATWG Fetch CORS protocol).
    if (wildcard && !allow_credentials) {
        response.set_header(http_key::Access_Control_Allow_Origin(), "*");
    } else {
        response.set_header(http_key::Access_Control_Allow_Origin(), string(origin));
        append_vary(response, "Origin");
    }
    if (allow_credentials) {
        response.set_header(http_key::Access_Control_Allow_Credentials(), "true");
    }

    if (is_preflight) {
        response.set_header(http_key::Access_Control_Allow_Methods(), allowed_methods.to_string());
        response.set_header(http_key::Access_Control_Allow_Headers(), allowed_headers);
        response.set_header(http_key::Access_Control_Max_Age(), to_string(max_age.count()));
        response.status = http_status::no_content;
        response.status_message = "No Content";
        return false;
    }

    if (!expose_headers.empty()) {
        response.set_header(http_key::Access_Control_Expose_Headers(), expose_headers);
    }

    return true;
}

bool logging_filter::pre_filter(http_request& request, http_response& /*response*/) {
    string log_msg =
            format("[{}] Request: {} {}", datetime::now().to_string(), request.method.to_string(), request.path);

    if (!request.query.empty()) {
        log_msg += "?" + request.query;
    }

    if (log_headers && !request.headers.empty()) {
        log_msg += "\n  Headers:";
        for (const auto& pair: request.headers) {
            const string key = pair.first;
            const string value = pair.second;
            log_msg += "\n" + move(key) + ": " + move(value);
        }
    }

    if (log_body && !request.body.empty()) {
        const size_t body_size = request.body.size();
        const size_t max_size = max_body_log_size.bytes();
        const size_t log_size = (body_size > max_size) ? max_size : body_size;
        log_msg += "\nBody (" + to_string(body_size) + " bytes): " + request.body.view(0, log_size);
        if (body_size > max_size) {
            log_msg += "...";
        }
    }

    println(log_msg);

    return true;
}

void logging_filter::post_filter(http_request& /*request*/, http_response& response) {
    using UT = underlying_type_t<http_status>;

    string log_msg = "[" + datetime::now().to_string() + "] Response: " + to_string(static_cast<UT>(response.status));

    if (!response.status_message.empty()) {
        log_msg += " " + response.status_message;
    }

    if (log_headers && !response.headers.empty()) {
        log_msg += "\nHeaders:";
        for (const auto& pair: response.headers) {
            const string key = pair.first;
            const string value = pair.second;
            log_msg += "\n" + key + ": " + value;
        }
    }

    if (log_body && !response.body.empty()) {
        const size_t body_size = response.body.size();
        const size_t max_size = max_body_log_size.bytes();
        const size_t log_size = (body_size > max_size) ? max_size : body_size;
        log_msg += "\nBody (" + to_string(body_size) + " bytes): " + response.body.view(0, log_size);
        if (body_size > max_size) {
            log_msg += "...";
        }
    }

    println(log_msg);
}

static_file_filter::static_file_filter(string root_path) :
root_path_(move(root_path)) {
    if (!root_path_.empty() && !root_path_.ends_with("/")) {
        root_path_ += "/";
    }

    mime_types_[".css"] = http_content::CSS_TEXT();
    mime_types_[".js"] = "application/javascript";
    mime_types_[".svg"] = "image/svg+xml";
    mime_types_[".ico"] = "image/x-icon";
    mime_types_[".jpg"] = http_content::JPEG_IMG();
    mime_types_[".jpeg"] = http_content::JPEG_IMG();
    mime_types_[".png"] = http_content::PNG_IMG();
    mime_types_[".bmp"] = http_content::BMP_IMG();
    mime_types_[".webp"] = http_content::WEBP_IMG();
    mime_types_[".gif"] = "image/gif";
    mime_types_[".html"] = http_content::HTML_TEXT();
    mime_types_[".htm"] = http_content::HTML_TEXT();
    mime_types_[".json"] = http_content::JSON_APP();
    mime_types_[".txt"] = http_content::PLAIN_TEXT();
    mime_types_[".xml"] = http_content::XML_TEXT();
    mime_types_[".woff2"] = "font/woff2";
    mime_types_[".ttf"] = "font/ttf";
    mime_types_[".pdf"] = "application/pdf";
    mime_types_[".mp4"] = "video/mp4";
    mime_types_[".mjs"] = "application/javascript"; ///< ES module (Vite/Rollup/Node.js)
}

optional<http_content> static_file_filter::get_mime_type(const string& path) const {
    for (const auto& mime: mime_types_) {
        const auto& ext = mime.first;
        auto type = mime.second;
        if (path.ends_with(ext.view())) {
            return optional<http_content>{move(type)};
        }
    }
    return none;
}

bool static_file_filter::is_safe_path(const string& path) {
    if (path.empty()) {
        return false;
    }
    if (path.contains("..")) {
        return false;
    }
    if (path.contains("//")) {
        return false;
    }
    if (path.contains('%')) {
        auto decoded = url::decode(path.view());
        if (decoded && (decoded->contains("..") || decoded->contains("//"))) {
            return false;
        }
    }
    return true;
}

bool static_file_filter::pre_filter(http_request& request, http_response& response) {
    if (!request.method.is_get() && !request.method.is_head()) {
        return true;
    }

    const string& req_path = request.path;

    if (!is_safe_path(req_path)) {
        response.status = http_status::forbidden;
        response.status_message = "Forbidden";
        response.set_content_type(http_content::PLAIN_TEXT());
        response.body = "Access denied";
        return false;
    }

    // Serves a file, preferring a precompressed sidecar when the request accepts it.
    auto try_serve_file = [&](const string& rel_path, const http_content& mime_type) -> bool {
        const path original_path(root_path_ + rel_path);
        if (!original_path.exists()) {
            return false;
        }

        const bool range_requested = !request.header("Range").empty();
        bool variants_exist = false;
        if (enable_precompressed_) {
            variants_exist = path::exists(root_path_ + rel_path + ".br") || path::exists(root_path_ + rel_path + ".gz");
        }

        path selected_path = original_path;
        string content_encoding;
        bool precompressed = false;
        if (enable_precompressed_ && !range_requested) {
            const auto variant = choose_precompressed_variant(request.header("Accept-Encoding"));
            if (variant) {
                const path candidate(root_path_ + rel_path + variant->suffix);
                if (candidate.exists() && filesystem::size(candidate) <= max_file_size_) {
                    selected_path = candidate;
                    content_encoding = variant->coding;
                    precompressed = true;
                }
            }
        }

        const auto file_size = filesystem::size(selected_path);
        if (file_size > max_file_size_) {
            response.status = http_status::payload_too_large;
            response.status_message = "Payload Too Large";
            response.set_content_type(http_content::PLAIN_TEXT());
            response.body = "File too large";
            return true;
        }

        const bool is_binary =
                mime_type.is_jpeg_img() || mime_type.is_png_img() || mime_type.is_bmp_img() || mime_type.is_webp_img();

        if (precompressed || is_binary) {
            response.body = file(selected_path).read_binary();
        } else {
            response.body = file(selected_path).read();
        }

        response.set_content_type(mime_type);
        if (variants_exist) {
            // The selected representation depends on Accept-Encoding,
            // including when the identity file is served as a fallback.
            append_vary(response, "Accept-Encoding");
        }

        if (precompressed) {
            // Ranges are only meaningful for the identity representation;
            // range requests never reach this branch, so no Accept-Ranges advertisement is needed here.
            response.status = http_status::ok;
            response.status_message = "OK";
            response.set_header(http_key::Content_Encoding(), content_encoding);
            response.set_header(http_key::Content_Length(), to_string(file_size.bytes()));
            if (enable_cache_) {
                response.set_header("Cache-Control", "public, max-age=3600");
            }
            return true;
        }

        if (enable_range_) {
            response.set_header("Accept-Ranges", "bytes");
        }

        if (enable_range_ && !response.body.empty()) {
            const auto range_header = request.header("Range");
            const bool if_range_mismatch = !request.header("If-Range").empty();
            if (!range_header.empty() && !if_range_mismatch) {
                const string full_content = move(response.body);
                vector<byte_range> ranges;
                const range_parse_result range_result = parse_ranges_ex(range_header, full_content.size(), ranges);

                if (range_result == range_parse_result::ignore) {
                    // RFC 9110 §14.2: malformed/unknown ranges are ignored.
                    response.body = full_content;
                    response.status = http_status::ok;
                    response.status_message = "OK";
                } else if (range_result == range_parse_result::unsatisfiable) {
                    response.status = http_status::range_not_satisfiable;
                    response.status_message = "Range Not Satisfiable";
                    response.set_header("Content-Range", string("bytes */") + to_string(full_content.size()));
                    response.body.clear();
                    return true;
                } else if (ranges.size() == 1) {
                    const auto& r = ranges[0];
                    const uint64_t length = r.end - r.start + 1;
                    response.body = full_content.substr(r.start, static_cast<size_t>(length));

                    response.status = http_status::partial_content;
                    response.status_message = "Partial Content";
                    response.set_header("Content-Range", build_content_range(r, full_content.size()));
                } else {
                    string boundary = "NEXUSFORCE_";
                    for (int i = 0; i < 16; ++i) {
                        boundary += format("{:x}", secret::next_int<uint32_t>(16));
                    }
                    response.body = build_multipart_ranges(
                            ranges, mime_type.to_string().view(), boundary.view(),
                            [&full_content](const byte_range& rng) -> string {
                                const uint64_t length = rng.end - rng.start + 1;
                                return full_content.substr(rng.start, static_cast<size_t>(length));
                            },
                            full_content.size());

                    response.status = http_status::partial_content;
                    response.status_message = "Partial Content";
                    response.set_content_type("multipart/byteranges; boundary="_s + boundary);
                }
            } else {
                response.status = http_status::ok;
                response.status_message = "OK";
            }
        } else {
            response.status = http_status::ok;
            response.status_message = "OK";
        }

        if (enable_cache_) {
            response.set_header("Cache-Control", "public, max-age=3600");
        }

        return true;
    };

    // Check if the request path should be excluded from SPA fallback
    auto is_spa_excluded = [this](const string& path) -> bool {
        for (const auto& prefix: spa_exclude_paths_) {
            if (path == prefix || path.starts_with(prefix)) {
                return true;
            }
        }
        return false;
    };

    // Try to serve the requested path as a static file
    const auto mime_type = get_mime_type(req_path);
    if (mime_type) {
        try {
            if (try_serve_file(req_path, *mime_type)) {
                return false;
            }
        } catch (const exception& e) {
            println("[ERROR] Static file filter failed for '", req_path, "': ", e.what());
        }
    }

    // SPA fallback: if enabled and path is not excluded, serve the fallback file
    if (spa_fallback_enabled_ && !spa_fallback_path_.empty() && !is_spa_excluded(req_path)) {
        // Only fallback if the request path itself does not match a known static extension
        // OR the file for a known extension doesn't exist (we already tried above)
        const auto fallback_mime = get_mime_type(spa_fallback_path_);
        if (fallback_mime) {
            try {
                if (try_serve_file(spa_fallback_path_, *fallback_mime)) {
                    return false;
                }
            } catch (const exception& e) {
                println("[ERROR] SPA fallback failed for '", spa_fallback_path_, "': ", e.what());
            }
        }
    }

    return true;
}

void static_file_filter::add_mime_type(const string& extension, http_content content_type) {
    if (!extension.empty()) {
        mime_types_[extension] = move(content_type);
    }
}

void static_file_filter::set_spa_fallback(string index_file) {
    if (index_file.empty()) {
        spa_fallback_path_.clear();
        spa_fallback_enabled_ = false;
    } else {
        spa_fallback_path_ = move(index_file);
        spa_fallback_enabled_ = true;
    }
}

void static_file_filter::add_spa_exclude_path(string path_prefix) {
    if (!path_prefix.empty()) {
        spa_exclude_paths_.push_back(move(path_prefix));
    }
}

void static_file_filter::set_enable_range(const bool enable) { enable_range_ = enable; }

void static_file_filter::set_enable_cache(const bool enable) { enable_cache_ = enable; }

void static_file_filter::set_max_file_size(byte_size size) { max_file_size_ = size; }

void static_file_filter::set_enable_precompressed(const bool enable) { enable_precompressed_ = enable; }

bool static_file_filter::is_precompressed_enabled() const noexcept { return enable_precompressed_; }

bool authentication_filter::is_path_excluded(const string& path) const {
    for (const auto& excluded: excluded_paths_) {
        if (path == excluded || path.starts_with(excluded)) {
            return true;
        }
    }
    return false;
}

bool authentication_filter::is_path_protected(const string& path) const {
    if (included_paths_.empty()) {
        return !is_path_excluded(path);
    }
    for (const auto& included: included_paths_) {
        if (path == included || path.starts_with(included)) {
            return true;
        }
    }
    return false;
}

authentication_filter::authentication_filter(function<bool(const http_request&)> validator) :
auth_validator_(move(validator)) {}

void authentication_filter::set_auth_validator(function<bool(const http_request&)> validator) {
    auth_validator_ = move(validator);
}

void authentication_filter::add_excluded_path(string path) { excluded_paths_.push_back(move(path)); }

void authentication_filter::add_included_path(string path) { included_paths_.push_back(move(path)); }

void authentication_filter::clear_excluded_paths() { excluded_paths_.clear(); }

void authentication_filter::clear_included_paths() { included_paths_.clear(); }

bool authentication_filter::pre_filter(http_request& request, http_response& response) {
    if (!is_path_protected(request.path)) {
        return true;
    }
    if (!auth_validator_) {
        return true;
    }

    if (!auth_validator_(request)) {
        response.status = http_status::unauthorized;
        response.status_message = "Unauthorized";
        response.set_content_type(http_content::PLAIN_TEXT());
        response.body = "Authentication required";
        response.set_header("WWW-Authenticate", "Bearer realm=\"Restricted Access\"");
        return false;
    }

    return true;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
