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

    struct media_range {
        string type;
        string subtype;
    };

    string normalize_media_text(const string_view text) {
        string value(text);
        value.trim();
        const auto separator = value.find(';');
        if (separator != string::npos) {
            value = value.head(separator);
        }
        value.trim();
        return value.lowercase();
    }

    bool split_media_type(const string& value, media_range& out) {
        const auto slash = value.find('/');
        if (slash == string::npos) {
            return false;
        }
        string type = value.head(slash);
        string subtype = value.tail(slash + 1);
        type.trim();
        subtype.trim();
        if (type.empty() || subtype.empty()) {
            return false;
        }
        out.type = move(type);
        out.subtype = move(subtype);
        return true;
    }

    int media_specificity(const media_range& value) noexcept {
        if (value.type == "*") {
            return 1;
        }
        if (value.subtype == "*") {
            return 2;
        }
        return 3;
    }

    bool media_ranges_match(const media_range& declared, const media_range& actual) {
        if (declared.type != "*" && actual.type != "*" && declared.type != actual.type) {
            return false;
        }
        if (declared.subtype != "*" && actual.subtype != "*" && declared.subtype != actual.subtype) {
            return false;
        }
        return true;
    }

    int parse_quality(const string_view text) {
        string value(text);
        value.trim();
        if (value.empty()) {
            return 1000;
        }
        size_t pos = 0;
        int whole = 0;
        bool has_digits = false;
        while (pos < value.size() && is_digit(value[pos])) {
            whole = whole * 10 + (value[pos] - '0');
            if (whole > 1) {
                return 1000;
            }
            ++pos;
            has_digits = true;
        }
        int fraction = 0;
        int fraction_digits = 0;
        if (pos < value.size() && value[pos] == '.') {
            ++pos;
            while (pos < value.size() && is_digit(value[pos])) {
                if (fraction_digits < 3) {
                    fraction = fraction * 10 + (value[pos] - '0');
                    ++fraction_digits;
                }
                ++pos;
            }
        }
        if (pos != value.size() || (!has_digits && fraction_digits == 0)) {
            return 1000;
        }
        int scale = 1000;
        for (int i = 0; i < fraction_digits; ++i) {
            scale /= 10;
        }
        const int result = whole * 1000 + fraction * scale;
        return result < 0 ? 0 : (result > 1000 ? 1000 : result);
    }

    void append_accept_ranges(const string_view header, vector<media_range>& ranges, vector<int>& qualities) {
        if (header.empty()) {
            return;
        }
        const string text(header);
        size_t start = 0;
        while (start < text.size()) {
            size_t end = text.find(',', start);
            if (end == string::npos) {
                end = text.size();
            }
            string item = text.substr(start, end - start);
            item.trim();
            if (!item.empty()) {
                int quality = 1000;
                string media = item;
                const auto separator = media.find(';');
                if (separator != string::npos) {
                    string params = media.tail(separator + 1);
                    media = media.head(separator);
                    size_t param_start = 0;
                    while (param_start < params.size()) {
                        size_t param_end = params.find(';', param_start);
                        if (param_end == string::npos) {
                            param_end = params.size();
                        }
                        string param = params.substr(param_start, param_end - param_start);
                        param.trim();
                        if (param.lowercase().starts_with("q=")) {
                            const string quality_text = param.tail(2);
                            quality = parse_quality(quality_text.view());
                        }
                        param_start = param_end + 1;
                    }
                }
                media.trim();
                media_range parsed;
                if (split_media_type(media.lowercase(), parsed)) {
                    ranges.push_back(move(parsed));
                    qualities.push_back(quality);
                }
            }
            start = end + 1;
        }
    }

    int accept_quality_for(const media_range& produced, const vector<media_range>& ranges,
                           const vector<int>& qualities) {
        if (ranges.empty()) {
            return 1000;
        }
        // RFC 9110 §12.5.1: the media range with the highest precedence (most specific) determines q.
        int best_specificity = -1;
        int best_quality = 0;
        for (size_t i = 0; i < ranges.size() && i < qualities.size(); ++i) {
            if (!media_ranges_match(ranges[i], produced)) {
                continue;
            }
            const int specificity = media_specificity(ranges[i]);
            if (specificity > best_specificity || (specificity == best_specificity && qualities[i] > best_quality)) {
                best_specificity = specificity;
                best_quality = qualities[i];
            }
        }
        return best_specificity < 0 ? 0 : best_quality;
    }

    vector<string> normalize_media_list(const vector<string>& input) {
        vector<string> result;
        result.reserve(input.size());
        for (const auto& raw: input) {
            const string value = normalize_media_text(raw.view());
            media_range parsed;
            if (value.empty() || !split_media_type(value, parsed)) {
                continue;
            }
            result.push_back(parsed.type + "/" + parsed.subtype);
        }
        return result;
    }

    int pattern_specificity(const string& pattern) {
        if (is_explicit_regex(pattern) || pattern.contains('*')) {
            return 1;
        }
        if (pattern.contains(':')) {
            return 2;
        }
        return 3;
    }

    string normalize_group_prefix(const string& prefix) {
        string result = prefix;
        result.trim();
        if (result.empty()) {
            return result;
        }
        if (!result.starts_with("/")) {
            result = "/" + result;
        }
        while (result.size() > 1 && result.ends_with("/")) {
            result = result.head(result.size() - 1);
        }
        return result;
    }

    string join_group_path(const string& prefix, const string& path) {
        string relative = path;
        relative.trim();
        if (relative.empty()) {
            return prefix.empty() ? string("/") : prefix;
        }
        if (!relative.starts_with("/")) {
            relative = "/" + relative;
        }
        if (prefix.empty() || prefix == "/") {
            return relative;
        }
        if (relative == "/") {
            return prefix;
        }
        return prefix + relative;
    }

    void append_vary_header(http_response& response, const string_view value) {
        const string current(response.header(http_key::Vary()));
        if (current.empty()) {
            response.set_header(http_key::Vary(), string(value));
            return;
        }
        if (http_header_list_contains(current.view(), "*") || http_header_list_contains(current.view(), value)) {
            return;
        }
        response.set_header(http_key::Vary(), current + ", " + string(value));
    }
} // namespace


http_router::http_router() {
    setup_default_handlers();
    middleware_chain_.set_exception_handler([this](http_request& request, http_response& response, const exception& e) {
        handle_exception(request, response, e);
    });
}

http_route_builder http_router::get(const string& path, http_handler_t handler) {
    return route(http_method::GET(), path, handler);
}

http_route_builder http_router::post(const string& path, http_handler_t handler) {
    return route(http_method::POST(), path, handler);
}

http_route_builder http_router::put(const string& path, http_handler_t handler) {
    return route(http_method::PUT(), path, handler);
}

http_route_builder http_router::del(const string& path, http_handler_t handler) {
    return route(http_method::DELETE(), path, handler);
}

http_route_builder http_router::head(const string& path, http_handler_t handler) {
    return route(http_method::HEAD(), path, handler);
}

http_route_builder http_router::options(const string& path, http_handler_t handler) {
    return route(http_method::OPTIONS(), path, handler);
}

http_route_builder http_router::trace(const string& path, http_handler_t handler) {
    return route(http_method::TRACE(), path, handler);
}

http_route_builder http_router::connect(const string& path, http_handler_t handler) {
    return route(http_method::CONNECT(), path, handler);
}

http_route_builder http_router::patch(const string& path, http_handler_t handler) {
    return route(http_method::PATCH(), path, handler);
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

http_route_builder http_router::route(const http_method& method, const string& path, const http_handler_t& handler) {
    return http_route_builder(*this, method.method(), path, handler);
}

http_route_builder http_router::route(const string& method, const string& path, http_handler_t handler) {
    return route(http_method(method), path, handler);
}

http_route_group http_router::group(const string& prefix) {
    auto group_state = make_shared<http_route_group::state>();
    group_state->prefix = normalize_group_prefix(prefix);
    group_state->chains.push_back(make_shared<http_filter_chain>());
    return http_route_group(*this, move(group_state));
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

void http_router::add_legacy_route(const string& method, const string& path, const http_handler_t& handler) {
    route_entry entry;
    entry.pattern = path;
    entry.handler = handler;
    entry.sequence = next_sequence_++;

    if (is_trie_compatible(path)) {
        entry.is_regex = false;
        routes_[method].push_back(move(entry));
        auto& trie = tries_[method];
        if (!trie) {
            trie = make_shared<route_trie>();
        }
        trie->insert(normalize_path(path), handler);
        return;
    }

    auto regex_opt = compile_pattern(path, entry.param_names);
    if (!regex_opt) {
        return;
    }
    entry.regex_pattern = move(*regex_opt);
    entry.is_regex = true;
    routes_[method].push_back(move(entry));
}

void http_router::register_route(const string& method_text, const string& path, http_handler_t handler,
                                 vector<string> produces, vector<string> consumes, int priority) {
    if (path.empty() || !handler) {
        return;
    }

    vector<string> methods;
    if (method_text.contains(',')) {
        methods = split_methods(method_text);
    } else {
        methods.push_back(method_text);
    }

    const vector<string> normalized_produces = normalize_media_list(produces);
    const vector<string> normalized_consumes = normalize_media_list(consumes);
    const bool negotiated = !normalized_produces.empty() || !normalized_consumes.empty() || priority != 0;

    for (auto& method: methods) {
        method.trim();
        if (method.empty()) {
            continue;
        }

        if (!negotiated) {
            add_legacy_route(method, path, handler);
            continue;
        }

        route_entry entry;
        entry.pattern = path;
        entry.handler = handler;
        entry.priority = priority;
        entry.sequence = next_sequence_++;
        entry.path_specificity = pattern_specificity(path);
        entry.produces = normalized_produces;
        entry.consumes = normalized_consumes;
        entry.is_regex = is_explicit_regex(path);

        auto regex_opt = compile_pattern(path, entry.param_names);
        if (!regex_opt) {
            continue;
        }
        entry.regex_pattern = move(*regex_opt);
        if (!entry.is_regex && path.contains('*')) {
            entry.param_names.push_back(string("*"));
        }
        negotiated_routes_[method].push_back(move(entry));
    }
}

bool http_router::has_negotiated_routes(const http_method& method) const {
    const auto it = negotiated_routes_.find(method.method());
    return it != negotiated_routes_.end() && !it->second.empty();
}

http_router::http_handler_t http_router::find_handler(const http_method& method, const string& path,
                                                      http_request& request) {
    if (auto handler = find_legacy_handler(method, path, request)) {
        return handler;
    }
    // RFC 9110 §9.3.2: HEAD is GET without the response body.
    // If no explicit HEAD route exists, reuse the GET handler;
    // the send layer suppresses the payload via http_response::allows_body()/include_body.
    if (method.is_head()) {
        return find_legacy_handler(http_method::GET(), path, request);
    }
    return {};
}

http_router::http_handler_t http_router::find_legacy_handler(const http_method& method, const string& path,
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

    return {};
}

http_router::route_match http_router::match_route(const http_method& method, const string& path, http_request& request,
                                                  const size_t depth) {
    const bool needs_selection =
            has_negotiated_routes(method) || (method.is_head() && has_negotiated_routes(http_method::GET()));
    if (!needs_selection) {
        route_match result;
        auto handler = find_handler(method, path, request);
        if (handler) {
            result.state = route_match::status::found;
            result.handler = move(handler);
        }
        return result;
    }

    struct candidate_entry {
        http_handler_t handler;
        vector<pair<string, string>> params;
        const route_entry* entry = nullptr;
        int priority = 0;
        int path_specificity = 3;
        size_t sequence = 0;
        bool consumes_ok = true;
        bool produces_ok = true;
        int accept_quality = 1000;
        int media_specificity = 0;
    };

    const auto bind_params = [](const route_entry& route, const match_result& matches,
                                vector<pair<string, string>>& bound) {
        for (size_t i = 0; i < route.param_names.size() && i + 1 < matches.size(); ++i) {
            bound.emplace_back(route.param_names[i], matches[i + 1]);
        }
        for (size_t i = route.param_names.size(); i + 1 < matches.size(); ++i) {
            bound.emplace_back(to_string(i + 1), matches[i + 1]);
        }
    };

    const auto accepts_consumes = [](const route_entry* route, const bool has_type, const media_range& request_type,
                                     const bool carries_body) {
        if (route == nullptr || route->consumes.empty()) {
            return true;
        }
        if (!has_type) {
            return !carries_body;
        }
        for (const auto& declared: route->consumes) {
            media_range expected;
            if (!split_media_type(declared, expected)) {
                continue;
            }
            if (media_ranges_match(expected, request_type)) {
                return true;
            }
        }
        return false;
    };

    const auto evaluate_produces = [](const route_entry* route, const vector<media_range>& accepted_ranges,
                                      const vector<int>& accepted_qualities, int& out_quality, int& out_specificity) {
        out_quality = 1000;
        out_specificity = 0;
        if (route == nullptr || route->produces.empty()) {
            return true;
        }
        out_quality = -1;
        for (const auto& declared: route->produces) {
            media_range produced;
            if (!split_media_type(declared, produced)) {
                continue;
            }
            const int candidate_quality = accept_quality_for(produced, accepted_ranges, accepted_qualities);
            if (candidate_quality <= 0) {
                continue;
            }
            const int candidate_specificity = media_specificity(produced);
            if (candidate_quality > out_quality ||
                (candidate_quality == out_quality && candidate_specificity > out_specificity)) {
                out_quality = candidate_quality;
                out_specificity = candidate_specificity;
            }
        }
        return out_quality > 0;
    };

    const auto precedes = [](const candidate_entry& lhs, const candidate_entry& rhs) {
        if (lhs.priority != rhs.priority) {
            return lhs.priority > rhs.priority;
        }
        if (lhs.path_specificity != rhs.path_specificity) {
            return lhs.path_specificity > rhs.path_specificity;
        }
        if (lhs.accept_quality != rhs.accept_quality) {
            return lhs.accept_quality > rhs.accept_quality;
        }
        if (lhs.media_specificity != rhs.media_specificity) {
            return lhs.media_specificity > rhs.media_specificity;
        }
        return lhs.sequence < rhs.sequence;
    };

    const string search_path = normalize_path(path);
    vector<candidate_entry> candidates;

    const auto negotiated_it = negotiated_routes_.find(method.method());
    bool content_type_dependent = false;
    if (negotiated_it != negotiated_routes_.end()) {
        for (const auto& entry: negotiated_it->second) {
            if (!entry.regex_pattern.has_value()) {
                continue;
            }
            const auto matches = entry.regex_pattern->search(search_path);
            if (!matches.matched()) {
                continue;
            }
            if (!entry.consumes.empty()) {
                content_type_dependent = true;
            }
            candidate_entry candidate;
            candidate.handler = entry.handler;
            candidate.entry = &entry;
            candidate.priority = entry.priority;
            candidate.path_specificity = entry.path_specificity;
            candidate.sequence = entry.sequence;
            bind_params(entry, matches, candidate.params);
            candidates.push_back(move(candidate));
        }
    }

    if (candidates.empty()) {
        if (method.is_head()) {
            route_match head_result;
            if (auto head_handler = find_legacy_handler(method, path, request)) {
                head_result.state = route_match::status::found;
                head_result.handler = move(head_handler);
                return head_result;
            }
            if (depth == 0) {
                return match_route(http_method::GET(), path, request, depth + 1);
            }
        }
        // No negotiated route matches this path: legacy trie/regex routes remain available, including HEAD->GET.
        route_match result;
        auto handler = find_legacy_handler(method, path, request);
        if (handler) {
            result.state = route_match::status::found;
            result.handler = move(handler);
        }
        return result;
    }

    media_range content_type;
    bool has_content_type = false;
    const auto raw_content_type = request.header_ci("Content-Type");
    if (!raw_content_type.empty()) {
        has_content_type = split_media_type(normalize_media_text(raw_content_type), content_type);
    }
    const bool has_body = !request.body.empty();

    vector<media_range> accept_ranges;
    vector<int> accept_qualities;
    append_accept_ranges(request.header_ci("Accept"), accept_ranges, accept_qualities);

    const candidate_entry* best = nullptr;
    bool any_consumes_ok = false;
    for (auto& candidate: candidates) {
        candidate.consumes_ok = accepts_consumes(candidate.entry, has_content_type, content_type, has_body);
        candidate.produces_ok = evaluate_produces(candidate.entry, accept_ranges, accept_qualities,
                                                  candidate.accept_quality, candidate.media_specificity);
        if (!candidate.consumes_ok) {
            continue;
        }
        any_consumes_ok = true;
        if (!candidate.produces_ok) {
            continue;
        }
        if (best == nullptr || precedes(candidate, *best)) {
            best = &candidate;
        }
    }

    route_match result;
    if (best != nullptr) {
        result.state = route_match::status::found;
        result.handler = best->handler;
        result.negotiated = true;
        result.content_type_dependent = content_type_dependent;
        for (auto param: best->params) {
            request.set_parameter(param.first, move(param.second));
        }
        return result;
    }
    // No negotiated representation matches: fall back to an unconstrained legacy route before returning 406/415.
    if (auto handler = find_handler(method, path, request)) {
        result.state = route_match::status::found;
        result.handler = move(handler);
        result.negotiated = true;
        result.content_type_dependent = content_type_dependent;
        return result;
    }
    result.state = any_consumes_ok ? route_match::status::not_acceptable : route_match::status::unsupported_media;
    return result;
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

    for (const auto& route: negotiated_routes_) {
        const string& method = route.first;
        bool matched = false;
        for (const auto& entry: route.second) {
            if (entry.regex_pattern.has_value() && entry.regex_pattern->search(search_path).matched()) {
                matched = true;
                break;
            }
        }
        if (matched && !http_header_list_contains(result.view(), method.view())) {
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
    for (const auto& route: negotiated_routes_) {
        for (const auto& entry: route.second) {
            if (entry.regex_pattern.has_value() && entry.regex_pattern->search(search_path).matched()) {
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
    const route_match match = match_route(request.method, request.path, request, 0);

    switch (match.state) {
        case route_match::status::found:
            if (match.negotiated) {
                append_vary_header(response, "Accept");
                if (match.content_type_dependent) {
                    append_vary_header(response, "Content-Type");
                }
            }
            response.status = http_status::ok;
            match.handler(request, response);
            return;
        case route_match::status::not_acceptable:
            response.set_problem_detail("about:blank", "",
                                        "No route produces a media type acceptable to the Accept header", request.path,
                                        http_status::not_acceptable);
            return;
        case route_match::status::unsupported_media:
            response.set_problem_detail("about:blank", "", "No route accepts the request Content-Type", request.path,
                                        http_status::unsupported_media_type);
            return;
        case route_match::status::not_found:
        default:
            break;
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
    dispatch_async(make_shared<http_request>(move(request)), move(cb));
}

void http_router::dispatch_async(shared_ptr<http_request> req, function<void(http_request&, http_response)> cb) {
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
        count += route.second.size();
    }
    for (const auto& route: negotiated_routes_) {
        count += route.second.size();
    }
    return count;
}

void http_router::clear_routes() noexcept {
    routes_.clear();
    negotiated_routes_.clear();
    tries_.clear();
}

bool http_router::has_route(const http_method& method, const string& path) const {
    const auto method_it = routes_.find(method.method());
    if (method_it != routes_.end()) {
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
    }

    const auto negotiated_it = negotiated_routes_.find(method.method());
    if (negotiated_it != negotiated_routes_.end()) {
        for (const auto& entry: negotiated_it->second) {
            if (entry.pattern == path) {
                return true;
            }
            if (entry.regex_pattern.has_value() && entry.regex_pattern->search(normalize_path(path)).matched()) {
                return true;
            }
        }
    }

    return false;
}

http_route_builder::http_route_builder() noexcept = default;

http_route_builder::http_route_builder(http_router& owner, string method, string path,
                                       http_router::http_handler_t handler) :
owner_(&owner),
method_(move(method)),
path_(move(path)),
handler_(move(handler)) {}

http_route_builder::http_route_builder(http_route_builder&& other) noexcept :
owner_(other.owner_),
method_(move(other.method_)),
path_(move(other.path_)),
handler_(move(other.handler_)),
produces_(move(other.produces_)),
consumes_(move(other.consumes_)),
priority_(other.priority_),
committed_(other.committed_) {
    other.owner_ = nullptr;
    other.committed_ = true;
}

http_route_builder& http_route_builder::operator=(http_route_builder&& other) noexcept {
    if (this != &other) {
        commit_if_pending();
        owner_ = other.owner_;
        method_ = move(other.method_);
        path_ = move(other.path_);
        handler_ = move(other.handler_);
        produces_ = move(other.produces_);
        consumes_ = move(other.consumes_);
        priority_ = other.priority_;
        committed_ = other.committed_;
        other.owner_ = nullptr;
        other.committed_ = true;
    }
    return *this;
}

http_route_builder::~http_route_builder() { commit_if_pending(); }

http_route_builder& http_route_builder::produces(const string& media_type) {
    add_media_type(produces_, media_type);
    return *this;
}

http_route_builder& http_route_builder::produces(const vector<string>& media_types) {
    for (const auto& media_type: media_types) {
        add_media_type(produces_, media_type);
    }
    return *this;
}

http_route_builder& http_route_builder::produces(const std::initializer_list<string> media_types) {
    for (const auto& media_type: media_types) {
        add_media_type(produces_, media_type);
    }
    return *this;
}

http_route_builder& http_route_builder::consumes(const string& media_type) {
    add_media_type(consumes_, media_type);
    return *this;
}

http_route_builder& http_route_builder::consumes(const vector<string>& media_types) {
    for (const auto& media_type: media_types) {
        add_media_type(consumes_, media_type);
    }
    return *this;
}

http_route_builder& http_route_builder::consumes(const std::initializer_list<string> media_types) {
    for (const auto& media_type: media_types) {
        add_media_type(consumes_, media_type);
    }
    return *this;
}

http_route_builder& http_route_builder::priority(int value) {
    priority_ = value;
    return *this;
}

bool http_route_builder::valid() const noexcept {
    return owner_ != nullptr && !committed_ && !method_.empty() && !path_.empty() && static_cast<bool>(handler_);
}

void http_route_builder::commit() {
    if (committed_ || owner_ == nullptr) {
        committed_ = true;
        owner_ = nullptr;
        return;
    }
    http_router* target = owner_;
    committed_ = true;
    owner_ = nullptr;
    target->register_route(method_, path_, move(handler_), move(produces_), move(consumes_), priority_);
}

void http_route_builder::commit_if_pending() noexcept {
    if (committed_ || owner_ == nullptr) {
        return;
    }
    try {
        commit();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // Route registration is best-effort once the builder leaves scope.
    }
}

void http_route_builder::add_media_type(vector<string>& target, string media_type) {
    if (media_type.empty()) {
        return;
    }
    target.push_back(move(media_type));
}


http_route_group::http_route_group(http_router& owner, shared_ptr<state> group_state) noexcept :
router_(&owner),
state_(move(group_state)) {}

http_route_group::http_route_group(http_route_group&& other) noexcept :
router_(other.router_),
state_(move(other.state_)) {
    other.router_ = nullptr;
}

http_route_group& http_route_group::operator=(http_route_group&& other) noexcept {
    if (this != &other) {
        router_ = other.router_;
        state_ = move(other.state_);
        other.router_ = nullptr;
    }
    return *this;
}

bool http_route_group::valid() const noexcept { return router_ != nullptr && state_ != nullptr; }

const string& http_route_group::prefix() const noexcept {
    static const string empty_prefix;
    return state_ != nullptr ? state_->prefix : empty_prefix;
}

void http_route_group::use(unique_ptr<http_filter> middleware) {
    if (!valid() || !middleware || state_->chains.empty()) {
        return;
    }
    state_->chains.back()->add_filter(move(middleware));
}

http_route_group http_route_group::group(const string& prefix) {
    if (!valid()) {
        return http_route_group();
    }
    auto child = make_shared<state>();
    child->prefix = join_group_path(state_->prefix, normalize_group_prefix(prefix));
    child->chains = state_->chains;
    child->chains.push_back(make_shared<http_filter_chain>());
    return http_route_group(*router_, move(child));
}

http_router::http_handler_t http_route_group::wrap_handler(const shared_ptr<state>& group_state,
                                                           http_router::http_handler_t handler) {
    if (!handler) {
        return handler;
    }
    auto shared_group = group_state;
    return [shared_group, handler = move(handler)](http_request& request, http_response& response) mutable {
        const auto& chains = shared_group->chains;
        size_t executed = 0;
        bool proceed = true;
        for (; executed < chains.size(); ++executed) {
            if (!chains[executed]->execute_pre_filters(request, response)) {
                proceed = false;
                break;
            }
            chains[executed]->execute_filters(request, response);
        }
        if (proceed) {
            handler(request, response);
        }
        const size_t post_count = proceed ? chains.size() : executed + 1;
        for (size_t index = post_count; index > 0; --index) {
            chains[index - 1]->execute_post_filters(request, response);
        }
    };
}

http_route_builder http_route_group::get(const string& path, http_router::http_handler_t handler) {
    return route(http_method::GET(), path, move(handler));
}

http_route_builder http_route_group::post(const string& path, http_router::http_handler_t handler) {
    return route(http_method::POST(), path, move(handler));
}

http_route_builder http_route_group::put(const string& path, http_router::http_handler_t handler) {
    return route(http_method::PUT(), path, move(handler));
}

http_route_builder http_route_group::del(const string& path, http_router::http_handler_t handler) {
    return route(http_method::DELETE(), path, move(handler));
}

http_route_builder http_route_group::patch(const string& path, http_router::http_handler_t handler) {
    return route(http_method::PATCH(), path, move(handler));
}

http_route_builder http_route_group::head(const string& path, http_router::http_handler_t handler) {
    return route(http_method::HEAD(), path, move(handler));
}

http_route_builder http_route_group::options(const string& path, http_router::http_handler_t handler) {
    return route(http_method::OPTIONS(), path, move(handler));
}

http_route_builder http_route_group::route(const http_method& method, const string& path,
                                           http_router::http_handler_t handler) {
    if (!valid() || !handler || path.empty()) {
        return http_route_builder();
    }
    const string full_path = join_group_path(state_->prefix, path);
    return http_route_builder(*router_, method.method(), full_path, wrap_handler(state_, move(handler)));
}

http_route_builder http_route_group::route(const string& method, const string& path,
                                           http_router::http_handler_t handler) {
    return route(http_method(method), path, move(handler));
}

void http_route_group::get_post(const string& path, http_router::http_handler_t handler) {
    route(http_method::GET(), path, handler);
    route(http_method::POST(), path, move(handler));
}

void http_route_group::post_delete(const string& path, http_router::http_handler_t handler) {
    route(http_method::POST(), path, handler);
    route(http_method::DELETE(), path, move(handler));
}

void http_route_group::all(const string& path, http_router::http_handler_t handler) {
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

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
