#include "NexusLiftCommon.hpp"
#include <NeForce/core/exception/exception.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

#ifndef NEXUSLIFT_VERSION
#    define NEXUSLIFT_VERSION "0.1.0-stage2"
#endif
#ifndef NEXUSLIFT_SOURCE_COMMIT
#    define NEXUSLIFT_SOURCE_COMMIT "unknown"
#endif

namespace {
    constexpr string_view nl_expected_profile_id = "p1";
    constexpr string_view nl_expected_profile_version = "1.0.0";
    constexpr string_view nl_expected_profile_schema_version = "1.0.0";
    constexpr string_view nl_expected_profile_sha256 =
            "257ca71f33ede32637da2149fbebca73bfe91a6ce1c72505e32c3be860ae94f7";

    int severity_rank(const string& severity) {
        if (severity == "error") {
            return 0;
        }
        if (severity == "warning") {
            return 1;
        }
        return 2;
    }

    uint32_t decode_utf8(const string_view& text, size_t& index) {
        const auto first = static_cast<unsigned char>(text[index]);
        if (first < 0x80) {
            ++index;
            return first;
        }
        uint32_t code = 0;
        size_t extra = 0;
        if ((first & 0xE0U) == 0xC0U) {
            code = first & 0x1FU;
            extra = 1;
        } else if ((first & 0xF0U) == 0xE0U) {
            code = first & 0x0FU;
            extra = 2;
        } else if ((first & 0xF8U) == 0xF0U) {
            code = first & 0x07U;
            extra = 3;
        } else {
            ++index;
            return first;
        }
        ++index;
        for (size_t i = 0; i < extra && index < text.size(); ++i) {
            const auto next = static_cast<unsigned char>(text[index++]);
            code = (code << 6) | static_cast<uint32_t>(next & 0x3FU);
        }
        return code;
    }

    bool utf8_to_utf16(const string_view& text, vector<uint16_t>& units) {
        size_t index = 0;
        while (index < text.size()) {
            const uint32_t code = decode_utf8(text, index);
            if (code <= 0xFFFFU) {
                units.push_back(static_cast<uint16_t>(code));
            } else if (code <= 0x10FFFFU) {
                const uint32_t value = code - 0x10000U;
                units.push_back(static_cast<uint16_t>(0xD800U + (value >> 10)));
                units.push_back(static_cast<uint16_t>(0xDC00U + (value & 0x3FFU)));
            } else {
                return false;
            }
        }
        return true;
    }

    bool key_less(const string_view& left, const string_view& right) {
        vector<uint16_t> left_units;
        vector<uint16_t> right_units;
        utf8_to_utf16(left, left_units);
        utf8_to_utf16(right, right_units);
        const size_t common = left_units.size() < right_units.size() ? left_units.size() : right_units.size();
        for (size_t i = 0; i < common; ++i) {
            if (left_units[i] != right_units[i]) {
                return left_units[i] < right_units[i];
            }
        }
        return left_units.size() < right_units.size();
    }

    void append_escaped(string& builder, const string_view& text) {
        builder.append('"');
        for (size_t i = 0; i < text.size(); ++i) {
            const auto ch = static_cast<unsigned char>(text[i]);
            switch (ch) {
                case '"':
                    builder.append("\\\"");
                    break;
                case '\\':
                    builder.append("\\\\");
                    break;
                case '\b':
                    builder.append("\\b");
                    break;
                case '\f':
                    builder.append("\\f");
                    break;
                case '\n':
                    builder.append("\\n");
                    break;
                case '\r':
                    builder.append("\\r");
                    break;
                case '\t':
                    builder.append("\\t");
                    break;
                default:
                    if (ch < 0x20U) {
                        static constexpr char hex[] = "0123456789abcdef";
                        builder.append("\\u00");
                        builder.append(hex[(ch >> 4) & 0x0FU]);
                        builder.append(hex[ch & 0x0FU]);
                    } else {
                        builder.append(static_cast<char>(ch));
                    }
                    break;
            }
        }
        builder.append('"');
    }

    bool jcs_value(string& builder, const json_value& value, bool top, bool skip_top_integrity) {
        switch (value.kind()) {
            case json_kind::null_:
                builder.append("null");
                return true;
            case json_kind::boolean:
                builder.append(value.as_bool().get_value() ? "true" : "false");
                return true;
            case json_kind::integer: {
                const string text = to_string(value.as_number().as_integer());
                builder.append(text);
                return true;
            }
            case json_kind::uinteger: {
                const string text = to_string(value.as_number().as_uinteger());
                builder.append(text);
                return true;
            }
            case json_kind::real:
                return false;
            case json_kind::string: {
                const json_string text = value.as_string();
                append_escaped(builder, text.get_value());
                return true;
            }
            case json_kind::array: {
                const json_array array = value.as_array();
                builder.append('[');
                size_t index = 0;
                for (const json_value* element = array.begin(); element != array.end(); ++element) {
                    if (index++ != 0) {
                        builder.append(',');
                    }
                    if (!jcs_value(builder, *element, false, false)) {
                        return false;
                    }
                }
                builder.append(']');
                return true;
            }
            case json_kind::object: {
                const json_object object = value.as_object();
                vector<const json_member*> members;
                members.reserve(object.size());
                for (const json_member* member = object.begin(); member != object.end(); ++member) {
                    if (top && skip_top_integrity && member->key() == "integrity") {
                        continue;
                    }
                    members.push_back(member);
                }
                sort(members.begin(), members.end(), [](const json_member* left, const json_member* right) {
                    return key_less(left->key(), right->key());
                });
                builder.append('{');
                size_t index = 0;
                for (const json_member* member: members) {
                    if (index++ != 0) {
                        builder.append(',');
                    }
                    append_escaped(builder, member->key());
                    builder.append(':');
                    if (!jcs_value(builder, member->value, false, false)) {
                        return false;
                    }
                }
                builder.append('}');
                return true;
            }
        }
        return false;
    }

    bool read_schema_file(const path& root, const path& base, const json_value& reference_files, const char* key,
                          vector<nl_diagnostic>& diagnostics) {
        const json_value* value = nl_member(reference_files, key);
        string relative;
        if (!nl_read_string(value, relative) || relative.empty()) {
            nl_add_diagnostic(diagnostics, "NL-PROFILE", "error", string("profile reference_files is missing ") + key);
            return false;
        }
        path resolved = (base / path(relative)).lexically_normal();
        string repo_relative;
        if (!nl_to_repo_relative(root, resolved, repo_relative)) {
            nl_add_diagnostic(diagnostics, "NL-PROFILE", "error",
                              string("profile reference file escapes the repository: ") + relative);
            return false;
        }
        string content;
        if (!nl_read_file(resolved, content)) {
            nl_add_diagnostic(diagnostics, "NL-PROFILE", "error",
                              string("profile reference file cannot be read: ") + repo_relative);
            return false;
        }
        json_document document;
        try {
            json_parser parser((string(content)));
            document = parser.parse();
        } catch (const exception&) {
            nl_add_diagnostic(diagnostics, "NL-PROFILE", "error",
                              string("profile reference file is not valid JSON: ") + repo_relative);
            return false;
        }
        if (!document.root().is_object()) {
            nl_add_diagnostic(diagnostics, "NL-PROFILE", "error",
                              string("profile reference file is not a JSON object: ") + repo_relative);
            return false;
        }
        string id;
        if (!nl_read_string(nl_member(document.root(), "$id"), id) ||
            !nl_starts_with(id, "urn:nexusforce:nexuslift:") || !nl_ends_with(id, ":1.0.0")) {
            nl_add_diagnostic(diagnostics, "NL-PROFILE", "error",
                              string("profile reference schema has an unexpected version: ") + repo_relative);
            return false;
        }
        return true;
    }
} // namespace


string_view nl_tool_name() noexcept { return "NexusLift"; }

string_view nl_tool_version() noexcept { return NEXUSLIFT_VERSION; }

string_view nl_source_commit() noexcept { return NEXUSLIFT_SOURCE_COMMIT; }

bool nl_starts_with(const string& text, string_view prefix) { return text.starts_with(prefix); }

bool nl_ends_with(const string& text, string_view suffix) { return text.ends_with(suffix); }

string nl_trim(const string& text) {
    string result = text;
    result.trim();
    return result;
}

bool nl_read_file(const path& p, string& out) {
    try {
        file handle;
        if (!handle.open(p, false, file_access::read, file_shared::share_read, file_creation::open_exist)) {
            return false;
        }
        out = handle.read_binary();
        return true;
    } catch (const exception&) {
        return false;
    }
}

string nl_sha256_hex(const string& text) {
    return SHA256::hash_hex(const_byte_view(reinterpret_cast<const byte_t*>(text.data()), text.size()));
}

bool nl_jcs_serialize(const json_value& value, const bool skip_top_integrity, string& out) {
    out.clear();
    if (!jcs_value(out, value, true, skip_top_integrity)) {
        out.clear();
        return false;
    }
    return true;
}

string nl_jcs_sha256_without_integrity(const json_value& root) {
    string serialized;
    if (!nl_jcs_serialize(root, true, serialized)) {
        return string();
    }
    return nl_sha256_hex(serialized);
}

void nl_add_diagnostic(vector<nl_diagnostic>& diagnostics, const char* code, const char* severity,
                       const string& message, const string& function, const string& rule, const nl_source_span* span,
                       const string& loop_id) {
    nl_diagnostic diagnostic;
    diagnostic.code_ = code;
    diagnostic.severity_ = severity;
    diagnostic.message_ = message;
    diagnostic.function_ = function;
    diagnostic.rule_ = rule;
    diagnostic.loop_id_ = loop_id;
    if (span != nullptr && span->valid_) {
        diagnostic.span_ = *span;
        diagnostic.has_span_ = true;
    }
    diagnostics.push_back(diagnostic);
}

void nl_sort_diagnostics(vector<nl_diagnostic>& diagnostics) {
    sort(diagnostics.begin(), diagnostics.end(), [](const nl_diagnostic& left, const nl_diagnostic& right) {
        const int left_rank = severity_rank(left.severity_);
        const int right_rank = severity_rank(right.severity_);
        if (left_rank != right_rank) {
            return left_rank < right_rank;
        }
        if (left.code_ != right.code_) {
            return left.code_ < right.code_;
        }
        if (left.span_.file_ != right.span_.file_) {
            return left.span_.file_ < right.span_.file_;
        }
        if (left.span_.begin_line_ != right.span_.begin_line_) {
            return left.span_.begin_line_ < right.span_.begin_line_;
        }
        if (left.span_.begin_column_ != right.span_.begin_column_) {
            return left.span_.begin_column_ < right.span_.begin_column_;
        }
        if (left.function_ != right.function_) {
            return left.function_ < right.function_;
        }
        if (left.rule_ != right.rule_) {
            return left.rule_ < right.rule_;
        }
        if (left.loop_id_ != right.loop_id_) {
            return left.loop_id_ < right.loop_id_;
        }
        return left.message_ < right.message_;
    });
}

void nl_write_profile_ref(json_builder& builder, const nl_profile_info& profile) {
    builder.begin_object()
            .key("id")
            .value(profile.id_)
            .key("version")
            .value(profile.version_)
            .key("sha256")
            .value(profile.sha256_)
            .end_object();
}

void nl_build_diagnostics_document(const string& tool_name_value, const string& tool_version_value,
                                   const string& source_commit, const nl_profile_info* profile, const bool has_profile,
                                   const string& function, const string& source_file, const string& source_sha256,
                                   const string& stage, const vector<nl_diagnostic>& diagnostics,
                                   json_document& document) {
    uint64_t errors = 0;
    uint64_t warnings = 0;
    uint64_t notes = 0;
    for (const nl_diagnostic& diagnostic: diagnostics) {
        if (diagnostic.severity_ == "error") {
            ++errors;
        } else if (diagnostic.severity_ == "warning") {
            ++warnings;
        } else {
            ++notes;
        }
    }
    json_builder builder;
    builder.begin_object()
            .key("schema_version")
            .value("1.0.0")
            .key("tool")
            .begin_object()
            .key("name")
            .value(tool_name_value)
            .key("version")
            .value(tool_version_value)
            .key("source_commit")
            .value(source_commit)
            .end_object();
    if (has_profile && profile != nullptr) {
        builder.key("profile");
        nl_write_profile_ref(builder, *profile);
    }
    if (!function.empty() || !source_file.empty() || !source_sha256.empty() || !stage.empty()) {
        builder.key("subject").begin_object();
        if (!function.empty()) {
            builder.key("function").value(function);
        }
        if (!source_file.empty()) {
            builder.key("source_file").value(source_file);
        }
        if (!source_sha256.empty()) {
            builder.key("source_sha256").value(source_sha256);
        }
        if (!stage.empty()) {
            builder.key("stage").value(stage);
        }
        builder.end_object();
    }
    builder.key("diagnostics").begin_array();
    for (const nl_diagnostic& diagnostic: diagnostics) {
        builder.begin_object()
                .key("code")
                .value(diagnostic.code_)
                .key("severity")
                .value(diagnostic.severity_)
                .key("message")
                .value(diagnostic.message_);
        if (diagnostic.has_span_ && diagnostic.span_.valid_) {
            builder.key("span")
                    .begin_object()
                    .key("file")
                    .value(diagnostic.span_.file_)
                    .key("begin_line")
                    .value(static_cast<uint64_t>(diagnostic.span_.begin_line_))
                    .key("begin_column")
                    .value(static_cast<uint64_t>(diagnostic.span_.begin_column_))
                    .key("end_line")
                    .value(static_cast<uint64_t>(diagnostic.span_.end_line_))
                    .key("end_column")
                    .value(static_cast<uint64_t>(diagnostic.span_.end_column_))
                    .end_object();
        }
        if (!diagnostic.function_.empty()) {
            builder.key("function").value(diagnostic.function_);
        }
        if (!diagnostic.rule_.empty()) {
            builder.key("rule").value(diagnostic.rule_);
        }
        if (!diagnostic.loop_id_.empty()) {
            builder.key("loop_id").value(diagnostic.loop_id_);
        }
        builder.end_object();
    }
    builder.end_array();
    builder.key("summary")
            .begin_object()
            .key("errors")
            .value(static_cast<uint64_t>(errors))
            .key("warnings")
            .value(static_cast<uint64_t>(warnings))
            .key("notes")
            .value(static_cast<uint64_t>(notes))
            .end_object()
            .end_object();
    document = builder.build();
}

bool nl_document_to_jcs(const json_document& document, string& out) {
    return nl_jcs_serialize(document.root(), false, out);
}

const json_value* nl_member(const json_value& object, const char* key) {
    if (!object.is_object()) {
        return nullptr;
    }
    return object.as_object().get_member(key);
}

const json_value* nl_member(const json_value& object, const string& key) {
    if (!object.is_object()) {
        return nullptr;
    }
    return object.as_object().get_member(key.view());
}

bool nl_read_string(const json_value* value, string& out) {
    if (value == nullptr || !value->is_string()) {
        return false;
    }
    const string_view text = value->as_string().get_value();
    out.assign(text.data(), text.size());
    return true;
}

bool nl_read_bool(const json_value* value, bool& out) {
    if (value == nullptr || !value->is_bool()) {
        return false;
    }
    out = value->as_bool().get_value();
    return true;
}

bool nl_read_u64(const json_value* value, uint64_t& out) {
    if (value == nullptr) {
        return false;
    }
    if (value->kind() == json_kind::uinteger) {
        out = value->as_number().as_uinteger();
        return true;
    }
    if (value->kind() == json_kind::integer) {
        const int64_t signed_value = value->as_number().as_integer();
        if (signed_value < 0) {
            return false;
        }
        out = static_cast<uint64_t>(signed_value);
        return true;
    }
    return false;
}

bool nl_read_i64(const json_value* value, int64_t& out) {
    if (value == nullptr) {
        return false;
    }
    if (value->kind() == json_kind::integer) {
        out = value->as_number().as_integer();
        return true;
    }
    if (value->kind() == json_kind::uinteger) {
        const uint64_t unsigned_value = value->as_number().as_uinteger();
        out = static_cast<int64_t>(unsigned_value);
        return true;
    }
    return false;
}

bool nl_to_repo_relative(const path& root, const path& absolute, string& relative_out) {
    const path normalized_root = root.lexically_normal();
    const path normalized = absolute.lexically_normal();
    if (!normalized.is_within(normalized_root)) {
        return false;
    }
    string text = normalized.relative(normalized_root).str();
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\') {
            text[i] = '/';
        }
    }
    relative_out = text;
    return !relative_out.empty();
}

bool nl_resolve_root_path(const path& root, const string& input, path& absolute_out) {
    if (input.empty()) {
        return false;
    }
    path candidate(input);
    if (!candidate.is_absolute()) {
        candidate = root / candidate;
    }
    candidate = candidate.lexically_normal();
    string relative;
    if (!nl_to_repo_relative(root, candidate, relative)) {
        return false;
    }
    absolute_out = candidate;
    return true;
}

bool nl_load_profile(const path& root, const string& profile_path, nl_profile_info& profile,
                     vector<nl_diagnostic>& diagnostics, int& fatal_exit) {
    fatal_exit = 0;
    path absolute_profile;
    if (!nl_resolve_root_path(root, profile_path, absolute_profile)) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "profile path must be inside the repository root.");
        fatal_exit = 2;
        return false;
    }
    string profile_content;
    if (!nl_read_file(absolute_profile, profile_content)) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "profile file cannot be read.");
        fatal_exit = 2;
        return false;
    }
    json_document document;
    try {
        json_parser parser((string(profile_content)));
        document = parser.parse();
    } catch (const exception&) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "profile file is not valid JSON.");
        fatal_exit = 2;
        return false;
    }
    const json_value& root_value = document.root();
    if (!root_value.is_object()) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "profile root must be a JSON object.");
        fatal_exit = 2;
        return false;
    }
    string profile_id;
    string profile_version;
    string profile_schema_version;
    if (!nl_read_string(nl_member(root_value, "profile_id"), profile_id) ||
        !nl_read_string(nl_member(root_value, "profile_version"), profile_version) ||
        !nl_read_string(nl_member(root_value, "profile_schema_version"), profile_schema_version)) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "profile identity fields are missing or malformed.");
        fatal_exit = 2;
        return false;
    }
    static constexpr string_view required_top_level[] = {"profile_name",
                                                         "status",
                                                         "authorization",
                                                         "reference_files",
                                                         "scope",
                                                         "target",
                                                         "type_system",
                                                         "struct_policy",
                                                         "array_policy",
                                                         "constant_policy",
                                                         "initialization_policy",
                                                         "function_policy",
                                                         "object_lifetime_and_storage",
                                                         "statement_policy",
                                                         "expression_policy",
                                                         "call_policy",
                                                         "pointer_policy",
                                                         "memory_contract",
                                                         "loop_policy",
                                                         "attribute_policy",
                                                         "macro_policy",
                                                         "spec_sidecar",
                                                         "tool_acceptance",
                                                         "hard_rejections",
                                                         "integrity"};
    for (string_view key: required_top_level) {
        if (nl_member(root_value, key) == nullptr) {
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error", string("profile is missing required member: ") + key);
            fatal_exit = 2;
            return false;
        }
    }
    const json_value* integrity = nl_member(root_value, "integrity");
    string algorithm;
    string canonicalization;
    string stored_sha256;
    if (integrity == nullptr || !integrity->is_object() ||
        !nl_read_string(nl_member(*integrity, "algorithm"), algorithm) ||
        !nl_read_string(nl_member(*integrity, "canonicalization"), canonicalization) ||
        !nl_read_string(nl_member(*integrity, "sha256"), stored_sha256)) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "profile integrity object is missing or malformed.");
        fatal_exit = 2;
        return false;
    }
    if (algorithm != "sha256" || canonicalization != "RFC8785-JCS") {
        nl_add_diagnostic(diagnostics, "NL-PROFILE", "error", "profile integrity algorithm/canonicalization mismatch.");
        fatal_exit = 1;
        return false;
    }
    const string computed_sha256 = nl_jcs_sha256_without_integrity(root_value);
    if (computed_sha256.empty()) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "profile contains an unsupported JSON number.");
        fatal_exit = 2;
        return false;
    }
    if (computed_sha256 != stored_sha256 || computed_sha256 != nl_expected_profile_sha256) {
        nl_add_diagnostic(diagnostics, "NL-PROFILE", "error", "profile integrity sha256 mismatch.");
        fatal_exit = 1;
        return false;
    }
    if (profile_id != nl_expected_profile_id || profile_version != nl_expected_profile_version ||
        profile_schema_version != nl_expected_profile_schema_version) {
        nl_add_diagnostic(diagnostics, "NL-PROFILE", "error",
                          "profile id/version does not match NexusLift P1 expectations.");
        fatal_exit = 1;
        return false;
    }
    const json_value* reference_files = nl_member(root_value, "reference_files");
    if (reference_files == nullptr || !reference_files->is_object()) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "profile reference_files is malformed.");
        fatal_exit = 2;
        return false;
    }
    const json_value* target = nl_member(root_value, "target");
    if (target == nullptr || !target->is_object()) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "profile target is malformed.");
        fatal_exit = 2;
        return false;
    }
    string clang_version;
    string target_triple;
    string cxx_standard;
    if (!nl_read_string(nl_member(*target, "clang_version"), clang_version) ||
        !nl_read_string(nl_member(*target, "target_triple"), target_triple) ||
        !nl_read_string(nl_member(*target, "cxx_standard"), cxx_standard)) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "profile target identity fields are malformed.");
        fatal_exit = 2;
        return false;
    }
    vector<string> required_args;
    vector<string> forbidden_args;
    vector<string> forbidden_prefixes;
    const json_value* required_value = nl_member(*target, "required_clang_arguments");
    const json_value* forbidden_value = nl_member(*target, "forbidden_clang_arguments");
    const json_value* forbidden_prefix_value = nl_member(*target, "forbidden_clang_argument_prefixes");
    if (required_value == nullptr || !required_value->is_array() || forbidden_value == nullptr ||
        !forbidden_value->is_array() || forbidden_prefix_value == nullptr || !forbidden_prefix_value->is_array()) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "profile clang argument policy is malformed.");
        fatal_exit = 2;
        return false;
    }
    const json_array required_array = required_value->as_array();
    for (const json_value* item = required_array.begin(); item != required_array.end(); ++item) {
        string text;
        if (!nl_read_string(item, text)) {
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error",
                              "profile required_clang_arguments contains a non-string.");
            fatal_exit = 2;
            return false;
        }
        required_args.push_back(text);
    }
    const json_array forbidden_array = forbidden_value->as_array();
    for (const json_value* item = forbidden_array.begin(); item != forbidden_array.end(); ++item) {
        string text;
        if (!nl_read_string(item, text)) {
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error",
                              "profile forbidden_clang_arguments contains a non-string.");
            fatal_exit = 2;
            return false;
        }
        forbidden_args.push_back(text);
    }
    const json_array forbidden_prefix_array = forbidden_prefix_value->as_array();
    for (const json_value* item = forbidden_prefix_array.begin(); item != forbidden_prefix_array.end(); ++item) {
        string text;
        if (!nl_read_string(item, text)) {
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error",
                              "profile forbidden_clang_argument_prefixes contains a non-string.");
            fatal_exit = 2;
            return false;
        }
        forbidden_prefixes.push_back(text);
    }
    const path profile_base = absolute_profile.parent_path();
    const char* schema_keys[] = {"canonical_ast_schema", "contract_schema", "manifest_schema", "diagnostics_schema"};
    for (const char* key: schema_keys) {
        if (!read_schema_file(root, profile_base, *reference_files, key, diagnostics)) {
            fatal_exit = 2;
            return false;
        }
    }
    profile.loaded_ = true;
    profile.id_ = profile_id;
    profile.version_ = profile_version;
    profile.schema_version_ = profile_schema_version;
    profile.sha256_ = stored_sha256;
    string relative_profile;
    if (!nl_to_repo_relative(root, absolute_profile, relative_profile)) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "profile path is not repository-relative.");
        fatal_exit = 2;
        return false;
    }
    profile.path_ = relative_profile;
    profile.document_ = move(document);
    profile.clang_version_ = clang_version;
    profile.target_triple_ = target_triple;
    profile.cxx_standard_ = cxx_standard;
    profile.required_args_ = move(required_args);
    profile.forbidden_args_ = move(forbidden_args);
    profile.forbidden_prefixes_ = move(forbidden_prefixes);
    return true;
}

bool nl_load_compile_args(const path& root, const string& args_path, vector<string>& args,
                          vector<nl_diagnostic>& diagnostics, int& fatal_exit) {
    fatal_exit = 0;
    if (args_path.empty()) {
        return true;
    }
    path absolute_args;
    if (!nl_resolve_root_path(root, args_path, absolute_args)) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "compile-args path must be inside the repository root.");
        fatal_exit = 2;
        return false;
    }
    string content;
    if (!nl_read_file(absolute_args, content)) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "compile-args file cannot be read.");
        fatal_exit = 2;
        return false;
    }
    json_document document;
    try {
        json_parser parser(content);
        document = parser.parse();
    } catch (const exception&) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "compile-args file is not valid JSON.");
        fatal_exit = 2;
        return false;
    }
    if (!document.root().is_array()) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "compile-args JSON must be an array of strings.");
        fatal_exit = 2;
        return false;
    }
    const json_array array = document.root().as_array();
    for (const json_value* item = array.begin(); item != array.end(); ++item) {
        string text;
        if (!nl_read_string(item, text)) {
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "compile-args JSON must be an array of strings.");
            fatal_exit = 2;
            return false;
        }
        args.push_back(text);
    }
    return true;
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
