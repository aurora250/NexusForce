#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/network/http/http_router.hpp>
#include "radix_router.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    string html_escape(const string_view input) {
        string escaped;
        escaped.reserve(input.size());
        for (const char c: input) {
            switch (c) {
                case '&':
                    escaped += "&amp;";
                    break;
                case '<':
                    escaped += "&lt;";
                    break;
                case '>':
                    escaped += "&gt;";
                    break;
                case '"':
                    escaped += "&quot;";
                    break;
                case '\'':
                    escaped += "&#39;";
                    break;
                default:
                    escaped += c;
                    break;
            }
        }
        return escaped;
    }

    // A pattern is an explicit regex only when it uses regex-only syntax.
    bool is_explicit_regex(const string& pattern) { return pattern.contains('(') || pattern.contains('['); }

    // Only patterns that use regex-only syntax stay on the regex fallback list.
    // Every other pattern (static, :param, trailing * wildcard) is trie-backed.
    bool is_trie_compatible(const string& pattern) {
        return !pattern.empty() && pattern.front() == '/' && !is_explicit_regex(pattern);
    }

    optional<regex> compile_pattern(const string& pattern, vector<string>& param_names) {
        if (is_explicit_regex(pattern)) {
            try {
                return regex("^" + pattern + "$");
            } catch (...) {
                return none;
            }
        }

        string regex_pattern = "^";
        size_t pos = 0;

        while (pos < pattern.length()) {
            if (pattern[pos] == ':') {
                size_t end = pos + 1;
                while (end < pattern.length() &&
                       (is_alpha(pattern[end]) || is_digit(pattern[end]) || pattern[end] == '_')) {
                    ++end;
                }

                string param_name = pattern.substr(pos + 1, end - pos - 1);
                param_names.push_back(move(param_name));
                regex_pattern += "([^/]+)";
                pos = end;
            } else if (pattern[pos] == '*') {
                regex_pattern += "(.*)";
                ++pos;
            } else if (pattern[pos] == '/' || pattern[pos] == '.' || pattern[pos] == '?' || pattern[pos] == '+' ||
                       pattern[pos] == '^' || pattern[pos] == '$' || pattern[pos] == '|' || pattern[pos] == '\\' ||
                       pattern[pos] == '(' || pattern[pos] == ')' || pattern[pos] == '{' || pattern[pos] == '}') {
                regex_pattern += '\\';
                regex_pattern += pattern[pos];
                ++pos;
            } else {
                regex_pattern += pattern[pos];
                ++pos;
            }
        }

        regex_pattern += "$";

        try {
            return regex(move(regex_pattern));
        } catch (...) {
            return none;
        }
    }

    vector<string> split_methods(const string& method_str) {
        vector<string> result;
        size_t start = 0;
        size_t pos = method_str.find(',');

        while (pos != string::npos) {
            auto method = method_str.substr(start, pos - start);
            method.trim();
            if (!method.empty()) {
                result.push_back(move(method));
            }
            start = pos + 1;
            pos = method_str.find(',', start);
        }
        result.push_back(method_str.tail(start));

        return result;
    }
} // namespace


http_router::http_router() {
    setup_default_handlers();
    middleware_chain_.set_exception_handler([this](http_request& request, http_response& response, const exception& e) {
        handle_exception(request, response, e);
    });
}

void http_router::get(const string& path, http_handler_t handler) { route(http_method::GET(), path, move(handler)); }

void http_router::post(const string& path, http_handler_t handler) { route(http_method::POST(), path, move(handler)); }

void http_router::put(const string& path, http_handler_t handler) { route(http_method::PUT(), path, move(handler)); }

void http_router::del(const string& path, http_handler_t handler) { route(http_method::DELETE(), path, move(handler)); }

void http_router::head(const string& path, http_handler_t handler) { route(http_method::HEAD(), path, move(handler)); }

void http_router::options(const string& path, http_handler_t handler) {
    route(http_method::OPTIONS(), path, move(handler));
}

void http_router::trace(const string& path, http_handler_t handler) {
    route(http_method::TRACE(), path, move(handler));
}

void http_router::connect(const string& path, http_handler_t handler) {
    route(http_method::CONNECT(), path, move(handler));
}

void http_router::patch(const string& path, http_handler_t handler) {
    route(http_method::PATCH(), path, move(handler));
}

void http_router::get_post(const string& path, http_handler_t handler) {
    route(http_method::GET(), path, handler);
    route(http_method::POST(), path, move(handler));
}

void http_router::post_delete(const string& path, http_handler_t handler) {
    route(http_method::POST(), path, handler);
    route(http_method::DELETE(), path, move(handler));
}

void http_router::all(const string& path, http_handler_t handler) {
    route(http_method::GET(), path, handler);
    route(http_method::POST(), path, handler);
    route(http_method::PUT(), path, handler);
    route(http_method::DELETE(), path, handler);
    route(http_method::HEAD(), path, handler);
    route(http_method::OPTIONS(), path, handler);
    route(http_method::TRACE(), path, handler);
    route(http_method::CONNECT(), path, handler);
    route(http_method::PATCH(), path, move(handler));
}

void http_router::route(const http_method& method, const string& path, const http_handler_t& handler) {
    if (path.empty() || !handler) {
        return;
    }

    const string& method_str = method.method();
    vector<string> methods;

    if (method_str.contains(',')) {
        methods = split_methods(method_str);
    } else {
        methods.push_back(method_str);
    }

    for (auto& m: methods) {
        m.trim();
        if (m.empty()) {
            continue;
        }

        route_entry entry;
        entry.pattern = path;
        entry.handler = handler;

        if (is_trie_compatible(path)) {
            entry.is_regex = false;
            routes_[m].push_back(move(entry));
            auto& trie = tries_[m];
            if (!trie) {
                trie = make_shared<route_trie>();
            }
            trie->insert(normalize_path(path), handler);
            continue;
        }

        auto regex_opt = compile_pattern(path, entry.param_names);
        if (!regex_opt) {
            continue;
        }
        entry.regex_pattern = move(*regex_opt);
        entry.is_regex = true;
        routes_[m].push_back(move(entry));
    }
}

void http_router::use(unique_ptr<http_filter> middleware) { middleware_chain_.add_filter(move(middleware)); }

http_filter_chain& http_router::middleware_chain() noexcept { return middleware_chain_; }

void http_router::set_not_found_handler(http_handler_t handler) { not_found_handler_ = move(handler); }

void http_router::set_method_not_allowed_handler(http_handler_t handler) {
    method_not_allowed_handler_ = move(handler);
}

void http_router::set_exception_handler(exception_handler_t handler) { exception_handler_ = move(handler); }

string http_router::normalize_path(const string& path) const {
    if (!strict_routing && path.length() > 1 && path.ends_with("/")) {
        return path.head(path.length() - 1);
    }
    return path;
}

http_router::http_handler_t http_router::find_handler(const http_method& method, const string& path,
                                                      http_request& request) {
    // The request parser has already rejected encoded path separators (%2F)
    // and keeps the path raw for routing; the router must not percent-decode again.
    const string search_path = normalize_path(path);

    // O(k) path: static, :param and wildcard routes live in the segment trie.
    const auto trie_it = tries_.find(method.method());
    if (trie_it != tries_.end()) {
        vector<pair<string, string>> params;
        auto handler = trie_it->second->match(search_path, case_sensitive, params);
        if (handler) {
            for (auto& p: params) {
                request.set_parameter(p.first, move(p.second));
            }
            return handler;
        }
    }

    // Regex routes are a fallback only, tried in registration order.
    const auto method_it = routes_.find(method.method());
    if (method_it != routes_.end()) {
        for (auto& entry: method_it->second) {
            if (!entry.is_regex || !entry.regex_pattern.has_value()) {
                continue;
            }

            const match_result matches = entry.regex_pattern->search(search_path);
            if (matches.matched()) {
                for (size_t i = 0; i < entry.param_names.size() && i + 1 < matches.size(); ++i) {
                    request.set_parameter(entry.param_names[i], matches[i + 1]);
                }
                for (size_t i = entry.param_names.size(); i + 1 < matches.size(); ++i) {
                    request.set_parameter(to_string(i + 1), matches[i + 1]);
                }
                return entry.handler;
            }
        }
    }

    // RFC 9110 §9.3.2: HEAD is GET without the response body.
    // If no explicit HEAD route exists, reuse the GET handler;
    // the send layer suppresses the payload via http_response::allows_body()/include_body.
    if (method.is_head()) {
        return find_handler(http_method::GET(), path, request);
    }
    return {};
}

string http_router::allowed_methods(const string& path) const {
    const string search_path = normalize_path(path);

    string result;
    for (const auto& route: routes_) {
        const string& method = route.first;
        bool matched = false;

        const auto trie_it = tries_.find(method);
        if (trie_it != tries_.end() && trie_it->second->contains_path(search_path, case_sensitive)) {
            matched = true;
        }

        if (!matched) {
            for (const auto& entry: route.second) {
                if (entry.is_regex && entry.regex_pattern.has_value() && entry.regex_pattern->match(search_path)) {
                    matched = true;
                    break;
                }
            }
        }

        if (matched) {
            if (!result.empty()) {
                result += ", ";
            }
            result += method;
        }
    }

    // A GET resource implicitly supports HEAD (RFC 9110 §9.3.2); advertise it.
    if (http_header_list_contains(result.view(), "GET") && !http_header_list_contains(result.view(), "HEAD")) {
        if (!result.empty()) {
            result += ", ";
        }
        result += "HEAD";
    }
    return result;
}

bool http_router::path_exists(const string& path) const {
    const string search_path = normalize_path(path);

    for (const auto& trie_pair: tries_) {
        if (trie_pair.second->contains_path(search_path, case_sensitive)) {
            return true;
        }
    }
    for (const auto& route: routes_) {
        for (const auto& entry: route.second) {
            if (entry.is_regex && entry.regex_pattern.has_value() && entry.regex_pattern->match(search_path)) {
                return true;
            }
        }
    }
    return false;
}

void http_router::setup_default_handlers() {
    not_found_handler_ = [](http_request& request, http_response& response) {
        response.status = http_status::not_found;
        response.status_message = "Not Found";
        response.set_content_type(http_content::HTML_TEXT());
        response.body = "<!DOCTYPE html>"
                        "<html><head><title>404 Not Found</title></head>"
                        "<body><h1>404 - Not Found</h1>"
                        "<p>The requested resource was not found: " +
                        html_escape(request.path.view()) +
                        "</p>"
                        "</body></html>";
    };

    method_not_allowed_handler_ = [this](http_request& request, http_response& response) {
        response.status = http_status::method_not_allowed;
        response.status_message = "Method Not Allowed";
        const string allow = allowed_methods(request.path);
        if (!allow.empty()) {
            response.set_header("Allow", allow);
        }
        response.set_content_type(http_content::HTML_TEXT());
        response.body = "<!DOCTYPE html>"
                        "<html><head><title>405 Method Not Allowed</title></head>"
                        "<body><h1>405 - Method Not Allowed</h1>"
                        "<p>The method " +
                        html_escape(request.method.to_string().view()) +
                        " is not allowed for this resource.</p>"
                        "</body></html>";
    };

    exception_handler_ = [](http_request& /*request*/, http_response& response, const exception& /*e*/) {
        response.status = http_status::internal_server_error;
        response.status_message = "Internal Server Error";
        response.set_content_type(http_content::HTML_TEXT());
        response.body = "<!DOCTYPE html>"
                        "<html><head><title>500 Internal Server Error</title></head>"
                        "<body><h1>500 - Internal Server Error</h1>"
                        "<p>An error occurred while processing your request.</p>"
                        "</body></html>";
    };
}

void http_router::handle_exception(http_request& request, http_response& response, const exception& e) {
    if (exception_handler_) {
        exception_handler_(request, response, e);
        return;
    }
    response.status = http_status::internal_server_error;
    response.status_message = "Internal Server Error";
    response.set_content_type(http_content::PLAIN_TEXT());
    response.body = "Internal Server Error";
}

void http_router::resolve_handler(http_request& request, http_response& response) {
    const auto handler = find_handler(request.method, request.path, request);

    if (handler) {
        response.status = http_status::ok;
        handler(request, response);
        return;
    }

    if (path_exists(request.path)) {
        method_not_allowed_handler_(request, response);
    } else {
        not_found_handler_(request, response);
    }
}

http_response http_router::handle_request(http_request& request) {
    http_response response;
    if (!request.version.empty()) {
        response.version = request.version;
    }
    response.push_callback = request.push_callback;

    try {
        if (!middleware_chain_.execute_pre_filters(request, response)) {
            // A short-circuited request (CSRF/rate-limit/cache hit) still gets
            // the reverse-order post chain so security and logging headers land.
            middleware_chain_.execute_post_filters(request, response);
            return response;
        }

        middleware_chain_.execute_filters(request, response);

        try {
            resolve_handler(request, response);
        } catch (const exception& e) {
            handle_exception(request, response, e);
            return response;
        }

        middleware_chain_.execute_post_filters(request, response);
    } catch (const exception& e) {
        handle_exception(request, response, e);
    }

    return response;
}

void http_router::handle_request_async(http_request request, function<void(http_response)> cb) {
    handle_request_async_with_request(
            move(request),
            [cb = move(cb)](http_request& /*request*/, http_response response) mutable { cb(move(response)); });
}

void http_router::handle_request_async_with_request(http_request request,
                                                    function<void(http_request&, http_response)> cb) {
    auto req = make_shared<http_request>(move(request));
    auto response = make_shared<http_response>();
    if (!req->version.empty()) {
        response->version = req->version;
    }
    response->push_callback = req->push_callback;

    middleware_chain_.execute_pre_filters_async(
            *req, *response, req->context, [this, req, response, cb = move(cb)](bool ok) mutable {
                if (!ok) {
                    // Short-circuit: still run post filters in reverse order.
                    middleware_chain_.execute_post_filters_async(
                            *req, *response, req->context,
                            [req, response, cb = move(cb)]() mutable { cb(*req, move(*response)); });
                    return;
                }

                try {
                    middleware_chain_.execute_filters(*req, *response);
                    resolve_handler(*req, *response);
                } catch (const exception& e) {
                    handle_exception(*req, *response, e);
                    cb(*req, move(*response));
                    return;
                }

                middleware_chain_.execute_post_filters_async(
                        *req, *response, req->context,
                        [req, response, cb = move(cb)]() mutable { cb(*req, move(*response)); });
            });
}

size_t http_router::route_count() const noexcept {
    size_t count = 0;
    for (const auto& route: routes_) {
        const auto& entries = route.second;
        count += entries.size();
    }
    return count;
}

void http_router::clear_routes() noexcept {
    routes_.clear();
    tries_.clear();
}

bool http_router::has_route(const http_method& method, const string& path) const {
    const auto method_it = routes_.find(method.method());
    if (method_it == routes_.end()) {
        return false;
    }
    // NOLINTNEXTLINE(readability-use-anyofallof)
    for (const auto& entry: method_it->second) {
        if (entry.pattern == path) {
            return true;
        }
    }

    const auto trie_it = tries_.find(method.method());
    if (trie_it != tries_.end() && trie_it->second->contains_path(normalize_path(path), case_sensitive)) {
        return true;
    }

    for (const auto& entry: method_it->second) {
        if (entry.is_regex && entry.regex_pattern.has_value() && entry.regex_pattern->match(path)) {
            return true;
        }
    }

    return false;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
