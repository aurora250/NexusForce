#include <NeForce/core/file/json/json_parser.hpp>
#include <NeForce/core/string/regex.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/http/filter/request_validator.hpp>
#include <NeForce/network/util/url.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    string field_path(const request_field_source source, const string& name) {
        switch (source) {
            case request_field_source::header:
                return "header." + name;
            case request_field_source::body:
                return "body." + name;
            case request_field_source::query:
            default:
                return "query." + name;
        }
    }

    void add_error(request_validation_result& result, const string& field, string_view code, string reason) {
        result.valid = false;
        result.errors.push_back(request_validation_error{field, code, move(reason)});
    }

    bool has_unsafe_quantifier(const string_view pattern) {
        struct frame {
            bool has_quantifier{false};
            bool has_alternation{false};
        };
        vector<frame> stack;
        bool escaped = false;
        bool in_class = false;
        for (size_t i = 0; i < pattern.size(); ++i) {
            const char c = pattern[i];
            if (escaped) {
                escaped = false;
                continue;
            }
            if (c == '\\') {
                escaped = true;
                continue;
            }
            if (in_class) {
                if (c == ']') {
                    in_class = false;
                }
                continue;
            }
            if (c == '[') {
                in_class = true;
                continue;
            }
            if (c == '(') {
                stack.push_back(frame{});
                continue;
            }
            if (c == '|') {
                if (!stack.empty()) {
                    stack.back().has_alternation = true;
                }
                continue;
            }
            if (c == ')') {
                if (stack.empty()) {
                    continue;
                }
                const frame current = stack.back();
                stack.pop_back();
                const bool quantified = i + 1 < pattern.size() && (pattern[i + 1] == '*' || pattern[i + 1] == '+' ||
                                                                   pattern[i + 1] == '?' || pattern[i + 1] == '{');
                if (quantified && (current.has_quantifier || current.has_alternation)) {
                    return true;
                }
                if (!stack.empty()) {
                    stack.back().has_quantifier = stack.back().has_quantifier || current.has_quantifier || quantified;
                    stack.back().has_alternation = stack.back().has_alternation || current.has_alternation;
                }
                continue;
            }
            const bool is_quantifier = c == '*' || c == '+' || c == '?' || c == '{';
            if (is_quantifier && !stack.empty()) {
                stack.back().has_quantifier = true;
            }
        }
        return false;
    }

    void check_field_definition(const request_field_schema& field) {
        if (field.name.empty()) {
            NEFORCE_THROW_EXCEPTION(http_exception("request_validator: field name must not be empty"));
        }
        if (!field.pattern.empty()) {
            if (has_unsafe_quantifier(field.pattern.view())) {
                NEFORCE_THROW_EXCEPTION(http_exception(
                        "request_validator: unsafe nested-quantifier/quantified-alternation pattern for field " +
                        field.name));
            }
            try {
                const regex expression(field.pattern);
                static_cast<void>(expression);
            } catch (...) {
                NEFORCE_THROW_EXCEPTION(http_exception("request_validator: invalid pattern for field " + field.name));
            }
        }
    }

    optional<regex> compile_field_pattern(const request_field_schema& field) {
        if (field.pattern.empty()) {
            return none;
        }
        try {
            return regex(field.pattern);
        } catch (...) {
            NEFORCE_THROW_EXCEPTION(http_exception("request_validator: invalid pattern for field " + field.name));
        }
    }

    bool parse_integer_text(const string_view text, string& canonical, float64_t& numeric) {
        // The underlying strto* helpers accept trailing garbage; a validator must consume the whole value.
        // Unsigned parsing wraps negative input, so only use it for non-negative text.
        if (!text.trim_left().starts_with("-")) {
            size_t consumed = 0;
            try {
                const auto raw = to_uint64(text, &consumed);
                if (consumed == text.size()) {
                    canonical = uinteger64::to_string(raw);
                    numeric = static_cast<float64_t>(raw);
                    return true;
                }
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // ignore
            }
        }
        size_t consumed = 0;
        try {
            const auto raw = to_int64(text, &consumed);
            if (consumed == text.size()) {
                canonical = integer64::to_string(raw);
                numeric = static_cast<float64_t>(raw);
                return true;
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        return false;
    }

    bool parse_number_text(const string_view text, string& canonical, float64_t& numeric) {
        size_t consumed = 0;
        try {
            const auto raw = to_float64(text, &consumed);
            if (consumed != text.size() || !is_finite(raw)) {
                return false;
            }
            numeric = raw;
            canonical = _NEFORCE inner::float_to_string_shortest(raw);
            return true;
        } catch (...) {
            return false;
        }
    }

    bool json_number_value(const json_value& value, const bool integer_only, string& canonical, float64_t& numeric) {
        const auto number = value.as_number();
        switch (value.kind()) {
            case json_kind::integer:
                numeric = static_cast<float64_t>(number.as_integer());
                canonical = integer64::to_string(number.as_integer());
                return true;
            case json_kind::uinteger:
                numeric = static_cast<float64_t>(number.as_uinteger());
                canonical = uinteger64::to_string(number.as_uinteger());
                return true;
            case json_kind::real: {
                const auto real = number.as_real();
                if (!is_finite(real)) {
                    return false;
                }
                if (!integer_only) {
                    numeric = real;
                    canonical = _NEFORCE inner::float_to_string_shortest(real);
                    return true;
                }
                if (real < -9.2e18 || real > 9.2e18) {
                    return false;
                }
                const auto whole = static_cast<int64_t>(real);
                if (static_cast<float64_t>(whole) != real) {
                    return false;
                }
                numeric = real;
                canonical = integer64::to_string(whole);
                return true;
            }
            default:
                return false;
        }
    }

    bool parse_boolean_text(const string_view text, string& canonical) {
        if (http_iequals(text, "true")) {
            canonical = "true";
            return true;
        }
        if (http_iequals(text, "false")) {
            canonical = "false";
            return true;
        }
        return false;
    }

    void apply_default(http_request& request, const request_field_schema& field, const string& value) {
        switch (field.source) {
            case request_field_source::query:
                // Never overwrite a route path parameter that happens to share the field name.
                if (!request.has_parameter(field.name.view())) {
                    request.parameters[field.name] = value;
                }
                break;
            case request_field_source::header:
                request.set_header(field.name.view(), value);
                break;
            case request_field_source::body:
                // Body defaults are exposed through the validation result only.
                break;
        }
    }
} // namespace


request_field_schema::request_field_schema() = default;

request_field_schema::request_field_schema(string field_name, const request_field_source field_source,
                                           const request_field_type field_type) :
name(move(field_name)),
source(field_source),
type(field_type) {}

request_validator::request_validator() = default;

request_validator::request_validator(vector<request_field_schema> schema) { set_schema(move(schema)); }

void request_validator::add_field(request_field_schema field) {
    check_field_definition(field);
    auto compiled = compile_field_pattern(field);
    schema_.push_back(move(field));
    patterns_.push_back(move(compiled));
}

void request_validator::set_schema(vector<request_field_schema> schema) {
    for (const auto& field: schema) {
        check_field_definition(field);
    }
    vector<optional<regex>> compiled;
    compiled.reserve(schema.size());
    for (const auto& field: schema) {
        compiled.push_back(compile_field_pattern(field));
    }
    schema_ = move(schema);
    patterns_ = move(compiled);
}

const vector<request_field_schema>& request_validator::schema() const noexcept { return schema_; }

request_validation_result request_validator::validate(http_request& request) const {
    request_validation_result result;

    bool query_parsed = false;
    flat_unordered_map<string, string> query_values;
    const auto ensure_query_params = [&]() {
        if (query_parsed) {
            return;
        }
        query_parsed = true;
        if (!request.query.empty()) {
            url::parse_query(request.query.view(), query_values);
            if (request.parameters.empty()) {
                // Preserve the legacy convenience for callers that did not parse query parameters beforehand.
                request.parameters = query_values;
            }
        }
    };

    optional<json_document> body_document;
    const json_value* body_root = nullptr;
    bool body_loaded = false;
    bool body_invalid = false;
    const auto load_body = [&]() {
        if (body_loaded) {
            return;
        }
        body_loaded = true;
        if (request.body.empty()) {
            return;
        }
        json_parser parser(request.body.view());
        body_document = parser.try_parse();
        if (!body_document.has_value()) {
            body_invalid = true;
            add_error(result, "body", "invalid_json", "request body is not valid JSON");
            return;
        }
        body_root = &body_document.value().root();
        if (!body_root->is_object()) {
            body_invalid = true;
            body_root = nullptr;
            add_error(result, "body", "type", "request body must be a JSON object");
        }
    };

    for (size_t index = 0; index < schema_.size(); ++index) {
        const auto& field = schema_[index];
        bool present = false;
        const json_value* member = nullptr;
        string_view raw;

        switch (field.source) {
            case request_field_source::query:
                ensure_query_params();
                if (query_values.find(field.name) != query_values.end()) {
                    present = true;
                    raw = query_values.find(field.name)->second.view();
                } else if (!request.query.empty() && request.has_parameter(field.name.view())) {
                    // Server-side query parsing populates request.parameters; accept those values too.
                    present = true;
                    raw = request.parameter(field.name.view());
                }
                break;
            case request_field_source::header:
                if (request.has_header(field.name.view())) {
                    present = true;
                    raw = request.header_ci(field.name.view());
                }
                break;
            case request_field_source::body:
                load_body();
                if (body_invalid) {
                    continue;
                }
                if (body_root != nullptr) {
                    member = body_root->as_object().get_member(field.name);
                    if (member != nullptr && member->is_null()) {
                        member = nullptr;
                    }
                }
                present = member != nullptr;
                break;
        }

        if (!present) {
            if (field.default_value.has_value()) {
                apply_default(request, field, field.default_value.value());
                result.values[field.name] = field.default_value.value();
            } else if (field.required) {
                add_error(result, field_path(field.source, field.name), "required", "field is required");
            }
            continue;
        }

        string canonical;
        float64_t numeric = 0.0;
        bool numeric_value = false;
        bool failed = false;
        const auto fail = [&](const char* code, string reason) {
            add_error(result, field_path(field.source, field.name), code, move(reason));
            failed = true;
        };

        switch (field.type) {
            case request_field_type::string: {
                if (member != nullptr) {
                    if (!member->is_string()) {
                        fail("type", "must be a string");
                        break;
                    }
                    canonical = member->as_string().get_value();
                } else {
                    canonical = raw;
                }
                if (field.min_length.has_value() && canonical.size() < field.min_length.value()) {
                    fail("min_length", string("length must be at least ") + to_string(field.min_length.value()));
                }
                if (field.max_length.has_value() && canonical.size() > field.max_length.value()) {
                    fail("max_length", string("length must be at most ") + to_string(field.max_length.value()));
                }
                if (!field.pattern.empty()) {
                    if (canonical.size() > max_pattern_input) {
                        fail("max_length", "value exceeds the maximum length allowed for pattern matching");
                    } else if (index >= patterns_.size() || !patterns_[index] || !patterns_[index]->match(canonical)) {
                        // TODO: P2 add bounded regex execution (step/time budget or RE2) in addition to unsafe-pattern
                        // rejection and max_pattern_input; complex non-nested patterns can still backtrack.
                        fail("pattern", "value does not match the required pattern");
                    }
                }
                break;
            }
            case request_field_type::integer: {
                if (member != nullptr) {
                    if (!json_number_value(*member, true, canonical, numeric)) {
                        fail("type", "must be an integer");
                        break;
                    }
                } else if (!parse_integer_text(raw, canonical, numeric)) {
                    fail("type", "must be an integer");
                    break;
                }
                numeric_value = true;
                break;
            }
            case request_field_type::number: {
                if (member != nullptr) {
                    if (!json_number_value(*member, false, canonical, numeric)) {
                        fail("type", "must be a number");
                        break;
                    }
                } else if (!parse_number_text(raw, canonical, numeric)) {
                    fail("type", "must be a number");
                    break;
                }
                numeric_value = true;
                break;
            }
            case request_field_type::boolean: {
                if (member != nullptr) {
                    if (!member->is_bool()) {
                        fail("type", "must be a boolean");
                        break;
                    }
                    canonical = member->as_bool().get_value() ? "true" : "false";
                } else if (!parse_boolean_text(raw, canonical)) {
                    fail("type", "must be a boolean");
                    break;
                }
                break;
            }
        }

        if (!failed && numeric_value) {
            if (field.minimum.has_value() && numeric < field.minimum.value()) {
                fail("minimum", string("must be >= ") + float64::to_string(field.minimum.value()));
            }
            if (field.maximum.has_value() && numeric > field.maximum.value()) {
                fail("maximum", string("must be <= ") + float64::to_string(field.maximum.value()));
            }
        }

        if (!failed && !field.enum_values.empty()) {
            bool allowed = false;
            for (const auto& candidate: field.enum_values) {
                if (canonical == candidate) {
                    allowed = true;
                    break;
                }
            }
            if (!allowed) {
                fail("enum", "value is not one of the allowed values");
            }
        }

        if (!failed) {
            result.values[field.name] = move(canonical);
        }
    }

    return result;
}

bool request_validator::pre_filter(http_request& request, http_response& response) {
    const request_validation_result result = validate(request);
    if (result.valid) {
        return true;
    }

    vector<http_problem_field_error> errors;
    errors.reserve(result.errors.size());
    for (const auto& error: result.errors) {
        errors.push_back(http_problem_field_error{error.field, error.reason, error.code});
    }

    const string title = problem_title.empty() ? http_status_message(http_status::bad_request) : problem_title;
    response.set_problem_detail(problem_type, title, problem_detail, request.path, http_status::bad_request, errors,
                                extensions);
    return false;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
