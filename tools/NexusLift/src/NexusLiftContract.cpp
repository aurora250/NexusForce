#include "NexusLiftContract.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

namespace {
    bool check_object_keys(const json_value& node, const vector<string>& allowed, string& error, const string& where) {
        if (!node.is_object()) {
            error = where + " must be a JSON object.";
            return false;
        }
        const json_object object = node.as_object();
        for (const json_member* member = object.begin(); member != object.end(); ++member) {
            const string key(member->key());
            bool found = false;
            for (const string& candidate: allowed) {
                if (candidate == key) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                error = where + " has an unexpected field '" + key + "'.";
                return false;
            }
        }
        return true;
    }

    const json_value* require_member(const json_value& node, const char* key, string& error, const string& where) {
        const json_value* value = nl_member(node, key);
        if (value == nullptr) {
            error = where + " is missing field '" + key + "'.";
            return nullptr;
        }
        return value;
    }

    bool read_required_string(const json_value& node, const char* key, string& out, string& error,
                              const string& where) {
        const json_value* value = require_member(node, key, error, where);
        if (value == nullptr) {
            return false;
        }
        if (!nl_read_string(value, out) || out.empty()) {
            error = where + " field '" + key + "' must be a non-empty string.";
            return false;
        }
        return true;
    }

    bool read_required_bool(const json_value& node, const char* key, bool& out, string& error, const string& where) {
        const json_value* value = require_member(node, key, error, where);
        if (value == nullptr) {
            return false;
        }
        if (!nl_read_bool(value, out)) {
            error = where + " field '" + key + "' must be a boolean.";
            return false;
        }
        return true;
    }

    bool read_required_u64(const json_value& node, const char* key, uint64_t& out, string& error, const string& where) {
        const json_value* value = require_member(node, key, error, where);
        if (value == nullptr) {
            return false;
        }
        if (!nl_read_u64(value, out)) {
            error = where + " field '" + key + "' must be a non-negative integer.";
            return false;
        }
        return true;
    }

    bool is_repo_path(const string& text) {
        if (text.empty() || text[0] == '/') {
            return false;
        }
        for (size_t index = 0; index < text.size(); ++index) {
            const char c = text[index];
            const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                                 c == '.' || c == '_' || c == '+' || c == '@' || c == '=' || c == '/' || c == '-';
            if (!allowed) {
                return false;
            }
        }
        return true;
    }

    bool is_hex_sha256(const string& text) {
        if (text.size() != 64) {
            return false;
        }
        for (size_t index = 0; index < text.size(); ++index) {
            const char c = text[index];
            if ((c < '0' || c > '9') && (c < 'a' || c > 'f')) {
                return false;
            }
        }
        return true;
    }

    bool is_qualified_name(const string& text) {
        size_t index = 0;
        if (text.size() >= 2 && text[0] == ':' && text[1] == ':') {
            index = 2;
        }
        if (index >= text.size()) {
            return false;
        }
        bool segment_start = true;
        for (; index < text.size(); ++index) {
            const char c = text[index];
            if (c == ':') {
                if (index + 1 >= text.size() || text[index + 1] != ':' || segment_start) {
                    return false;
                }
                ++index;
                segment_start = true;
                continue;
            }
            if (segment_start) {
                if ((c < 'a' || c > 'z') && (c < 'A' || c > 'Z') && c != '_') {
                    return false;
                }
                segment_start = false;
            } else if ((c < 'a' || c > 'z') && (c < 'A' || c > 'Z') && (c < '0' || c > '9') && c != '_') {
                return false;
            }
        }
        return !segment_start;
    }

    bool is_loop_id(const string& text) {
        if (text.size() < 6 || text.substr(0, 5) != "loop-" || text[5] < '1' || text[5] > '9') {
            return false;
        }
        for (size_t index = 6; index < text.size(); ++index) {
            if (text[index] < '0' || text[index] > '9') {
                return false;
            }
        }
        return true;
    }

    bool validate_source_span(const json_value& node, nl_source_span& out, string& error, int depth) {
        if (depth > 16) {
            error = "contract source span nesting is too deep.";
            return false;
        }
        if (!check_object_keys(node, {"file", "begin_line", "begin_column", "end_line", "end_column"}, error,
                               "source_span")) {
            return false;
        }
        string file;
        if (!read_required_string(node, "file", file, error, "source_span") || !is_repo_path(file)) {
            error = "source_span field 'file' must be a repository-relative POSIX path.";
            return false;
        }
        uint64_t begin_line = 0;
        uint64_t begin_column = 0;
        uint64_t end_line = 0;
        uint64_t end_column = 0;
        if (!read_required_u64(node, "begin_line", begin_line, error, "source_span") ||
            !read_required_u64(node, "begin_column", begin_column, error, "source_span") ||
            !read_required_u64(node, "end_line", end_line, error, "source_span") ||
            !read_required_u64(node, "end_column", end_column, error, "source_span") || begin_line == 0 ||
            begin_column == 0 || end_line == 0 || end_column == 0) {
            error = "source_span line and column values must be positive integers.";
            return false;
        }
        out = nl_source_span();
        out.file_ = file;
        out.begin_line_ = begin_line;
        out.begin_column_ = begin_column;
        out.end_line_ = end_line;
        out.end_column_ = end_column;
        out.valid_ = true;
        return true;
    }

    bool validate_measure(const json_value& node, nl_contract_measure& out, string& error, int depth) {
        if (depth > 32) {
            error = "contract measure nesting is too deep.";
            return false;
        }
        if (!node.is_object()) {
            error = "contract measure must be a JSON object.";
            return false;
        }
        string kind;
        if (!read_required_string(node, "kind", kind, error, "measure")) {
            return false;
        }
        if (kind == "literal") {
            if (!check_object_keys(node, {"kind", "value"}, error, "measure literal")) {
                return false;
            }
            uint64_t value = 0;
            if (!read_required_u64(node, "value", value, error, "measure literal")) {
                return false;
            }
            out = nl_contract_measure();
            out.kind_ = nl_contract_measure_kind::literal;
            out.value_ = value;
            return true;
        }
        if (kind == "parameter" || kind == "local") {
            if (!check_object_keys(node, {"kind", "name"}, error, "measure name")) {
                return false;
            }
            string name;
            if (!read_required_string(node, "name", name, error, "measure name")) {
                return false;
            }
            out = nl_contract_measure();
            out.kind_ = kind == "parameter" ? nl_contract_measure_kind::parameter : nl_contract_measure_kind::local;
            out.name_ = name;
            return true;
        }
        if (kind == "add" || kind == "sub") {
            if (!check_object_keys(node, {"kind", "left", "right"}, error, "measure binary")) {
                return false;
            }
            const json_value* left_value = require_member(node, "left", error, "measure binary");
            const json_value* right_value = require_member(node, "right", error, "measure binary");
            if (left_value == nullptr || right_value == nullptr) {
                return false;
            }
            unique_ptr<nl_contract_measure> left = make_unique<nl_contract_measure>();
            unique_ptr<nl_contract_measure> right = make_unique<nl_contract_measure>();
            if (!validate_measure(*left_value, *left, error, depth + 1) ||
                !validate_measure(*right_value, *right, error, depth + 1)) {
                return false;
            }
            out = nl_contract_measure();
            out.kind_ = kind == "add" ? nl_contract_measure_kind::add : nl_contract_measure_kind::sub;
            out.left_ = move(left);
            out.right_ = move(right);
            return true;
        }
        error = "contract measure has an unknown kind '" + kind + "'.";
        return false;
    }

    bool validate_profile_ref(const json_value& node, nl_contract_info& parsed, string& error) {
        if (!check_object_keys(node, {"id", "version", "sha256"}, error, "profile")) {
            return false;
        }
        if (!read_required_string(node, "id", parsed.profile_id_, error, "profile") ||
            !read_required_string(node, "version", parsed.profile_version_, error, "profile") ||
            !read_required_string(node, "sha256", parsed.profile_sha256_, error, "profile")) {
            return false;
        }
        if (!is_hex_sha256(parsed.profile_sha256_)) {
            error = "profile field 'sha256' must be a lowercase hexadecimal SHA-256 digest.";
            return false;
        }
        return true;
    }

    bool validate_function_ref(const json_value& node, nl_contract_info& parsed, string& error) {
        if (!check_object_keys(node, {"qualified_name", "source_file", "source_sha256"}, error, "function")) {
            return false;
        }
        if (!read_required_string(node, "qualified_name", parsed.function_qualified_name_, error, "function") ||
            !read_required_string(node, "source_file", parsed.source_file_, error, "function") ||
            !read_required_string(node, "source_sha256", parsed.source_sha256_, error, "function")) {
            return false;
        }
        if (!is_qualified_name(parsed.function_qualified_name_)) {
            error = "function field 'qualified_name' is not a qualified C++ name.";
            return false;
        }
        if (!is_repo_path(parsed.source_file_)) {
            error = "function field 'source_file' must be a repository-relative POSIX path.";
            return false;
        }
        if (!is_hex_sha256(parsed.source_sha256_)) {
            error = "function field 'source_sha256' must be a lowercase hexadecimal SHA-256 digest.";
            return false;
        }
        return true;
    }

    bool validate_length(const json_value& node, nl_contract_region& region, string& error) {
        if (!node.is_object()) {
            error = "region length must be a JSON object.";
            return false;
        }
        string kind;
        if (!read_required_string(node, "kind", kind, error, "region length")) {
            return false;
        }
        if (kind == "parameter") {
            if (!check_object_keys(node, {"kind", "name"}, error, "region length parameter")) {
                return false;
            }
            string name;
            if (!read_required_string(node, "name", name, error, "region length parameter")) {
                return false;
            }
            region.length_is_parameter_ = true;
            region.length_parameter_ = name;
            return true;
        }
        if (kind == "constant") {
            if (!check_object_keys(node, {"kind", "value"}, error, "region length constant")) {
                return false;
            }
            uint64_t value = 0;
            if (!read_required_u64(node, "value", value, error, "region length constant")) {
                return false;
            }
            region.length_is_parameter_ = false;
            region.length_constant_ = value;
            return true;
        }
        error = "region length has an unknown kind '" + kind + "'.";
        return false;
    }

    bool validate_region(const json_value& node, nl_contract_region& region, string& error) {
        if (!check_object_keys(
                    node,
                    {"pointer_parameter", "element_type", "access", "length", "null_when_length_zero", "alignment"},
                    error, "region")) {
            return false;
        }
        if (!read_required_string(node, "pointer_parameter", region.pointer_parameter_, error, "region") ||
            !read_required_string(node, "element_type", region.element_type_, error, "region") ||
            !read_required_string(node, "access", region.access_, error, "region") ||
            !read_required_string(node, "alignment", region.alignment_, error, "region")) {
            return false;
        }
        if (region.element_type_ != "uint8" && region.element_type_ != "uint16" && region.element_type_ != "uint32" &&
            region.element_type_ != "uint64") {
            error = "region field 'element_type' is not an allowed unsigned scalar.";
            return false;
        }
        if (region.access_ != "read" && region.access_ != "write" && region.access_ != "read_write") {
            error = "region field 'access' must be read, write, or read_write.";
            return false;
        }
        if (region.alignment_ != "natural") {
            error = "region field 'alignment' must be natural.";
            return false;
        }
        if (!read_required_bool(node, "null_when_length_zero", region.null_when_length_zero_, error, "region")) {
            return false;
        }
        const json_value* length = require_member(node, "length", error, "region");
        return length != nullptr && validate_length(*length, region, error);
    }

    bool validate_alias(const json_value& node, nl_contract_alias& alias, string& error) {
        if (!check_object_keys(node, {"left", "right", "relation"}, error, "aliasing")) {
            return false;
        }
        if (!read_required_string(node, "left", alias.left_, error, "aliasing") ||
            !read_required_string(node, "right", alias.right_, error, "aliasing") ||
            !read_required_string(node, "relation", alias.relation_, error, "aliasing")) {
            return false;
        }
        if (alias.relation_ != "disjoint" && alias.relation_ != "may_alias") {
            error = "aliasing field 'relation' must be disjoint or may_alias.";
            return false;
        }
        return true;
    }

    bool validate_loop(const json_value& node, nl_contract_loop& loop, string& error) {
        if (!check_object_keys(node, {"loop_id", "source_span", "measure"}, error, "loop")) {
            return false;
        }
        if (!read_required_string(node, "loop_id", loop.loop_id_, error, "loop")) {
            return false;
        }
        if (!is_loop_id(loop.loop_id_)) {
            error = "loop field 'loop_id' must match loop-[1-9][0-9]*.";
            return false;
        }
        const json_value* span = require_member(node, "source_span", error, "loop");
        const json_value* measure = require_member(node, "measure", error, "loop");
        return span != nullptr && measure != nullptr && validate_source_span(*span, loop.span_, error, 0) &&
               validate_measure(*measure, loop.measure_, error, 0);
    }

    void add_contract_error(vector<nl_diagnostic>& diagnostics, const char* code, const string& message,
                            const string& function, const string& rule, const nl_source_span* span = nullptr,
                            const string& loop_id = string()) {
        nl_add_diagnostic(diagnostics, code, "error", message, function, rule, span, loop_id);
    }

    int find_parameter_index(const nl_function& function, const string& name) {
        for (size_t index = 0; index < function.parameters_.size(); ++index) {
            if (function.parameters_[index].name_ == name) {
                return static_cast<int>(index);
            }
        }
        return -1;
    }

    int find_pointer_index(const vector<string>& pointer_names, const string& name) {
        for (size_t index = 0; index < pointer_names.size(); ++index) {
            if (pointer_names[index] == name) {
                return static_cast<int>(index);
            }
        }
        return -1;
    }

    bool is_unsigned_scalar_measure_type(const nl_type& type) {
        return type.kind_ == nl_type_kind::scalar && type.scalar_ != "bool" && !type.signed_ && !type.floating_ &&
               !type.character_ && !type.unsupported_;
    }

    void validate_measure_semantics(const nl_contract_measure& measure, const nl_function& function,
                                    const nl_loop_fact& loop, vector<nl_diagnostic>& diagnostics,
                                    const nl_source_span& span, const string& rule) {
        switch (measure.kind_) {
            case nl_contract_measure_kind::literal:
                return;
            case nl_contract_measure_kind::parameter: {
                const int index = find_parameter_index(function, measure.name_);
                if (index < 0) {
                    add_contract_error(diagnostics, "NL-LOOP-CONTRACT",
                                       "loop measure references an unknown parameter '" + measure.name_ + "'.",
                                       function.qualified_name_, rule, &span, loop.loop_id_);
                    return;
                }
                if (!is_unsigned_scalar_measure_type(function.parameters_[static_cast<size_t>(index)].type_)) {
                    add_contract_error(diagnostics, "NL-LOOP-CONTRACT",
                                       "loop measure parameter '" + measure.name_ +
                                               "' must have an allowed unsigned scalar type.",
                                       function.qualified_name_, rule, &span, loop.loop_id_);
                }
                return;
            }
            case nl_contract_measure_kind::local: {
                bool visible = false;
                for (const string& name: loop.visible_locals_) {
                    if (name == measure.name_) {
                        visible = true;
                        break;
                    }
                }
                if (!visible) {
                    add_contract_error(diagnostics, "NL-LOOP-CONTRACT",
                                       "loop measure local '" + measure.name_ + "' is not visible at the loop.",
                                       function.qualified_name_, rule, &span, loop.loop_id_);
                    return;
                }
                bool found = false;
                for (const nl_local_fact& local: function.locals_) {
                    if (local.name_ == measure.name_) {
                        found = true;
                        if (!is_unsigned_scalar_measure_type(local.type_)) {
                            add_contract_error(diagnostics, "NL-LOOP-CONTRACT",
                                               "loop measure local '" + measure.name_ +
                                                       "' must have an allowed unsigned scalar type.",
                                               function.qualified_name_, rule, &span, loop.loop_id_);
                        }
                        break;
                    }
                }
                if (!found) {
                    add_contract_error(diagnostics, "NL-LOOP-CONTRACT",
                                       "loop measure local '" + measure.name_ + "' cannot be resolved.",
                                       function.qualified_name_, rule, &span, loop.loop_id_);
                }
                return;
            }
            case nl_contract_measure_kind::add:
            case nl_contract_measure_kind::sub:
                if (measure.left_ != nullptr) {
                    validate_measure_semantics(*measure.left_, function, loop, diagnostics, span, rule);
                }
                if (measure.right_ != nullptr) {
                    validate_measure_semantics(*measure.right_, function, loop, diagnostics, span, rule);
                }
        }
    }
} // namespace


bool nl_load_contract_file(const path& file, nl_contract_info& info, string& error) {
    string content;
    if (!nl_read_file(file, content)) {
        error = "contract file cannot be read.";
        return false;
    }
    json_document document;
    try {
        json_parser parser(content);
        document = parser.parse();
    } catch (...) {
        error = "contract file is not valid JSON.";
        return false;
    }
    const json_value& root = document.root();
    if (!check_object_keys(root, {"schema_version", "profile", "function", "regions", "aliasing", "loops", "notes"},
                           error, "contract")) {
        return false;
    }
    nl_contract_info parsed;
    if (!read_required_string(root, "schema_version", parsed.schema_version_, error, "contract")) {
        return false;
    }
    if (parsed.schema_version_ != "1.0.0") {
        error = "contract schema_version must be 1.0.0.";
        return false;
    }
    const json_value* profile_node = require_member(root, "profile", error, "contract");
    const json_value* function_node = require_member(root, "function", error, "contract");
    const json_value* regions_node = require_member(root, "regions", error, "contract");
    const json_value* aliasing_node = require_member(root, "aliasing", error, "contract");
    const json_value* loops_node = require_member(root, "loops", error, "contract");
    if (profile_node == nullptr || function_node == nullptr || regions_node == nullptr || aliasing_node == nullptr ||
        loops_node == nullptr) {
        return false;
    }
    if (!validate_profile_ref(*profile_node, parsed, error) || !validate_function_ref(*function_node, parsed, error)) {
        return false;
    }
    if (!regions_node->is_array() || !aliasing_node->is_array() || !loops_node->is_array()) {
        error = "contract regions, aliasing, and loops must be JSON arrays.";
        return false;
    }
    const json_array regions = regions_node->as_array();
    for (const json_value* element = regions.begin(); element != regions.end(); ++element) {
        nl_contract_region region;
        if (!validate_region(*element, region, error)) {
            return false;
        }
        parsed.regions_.push_back(move(region));
    }
    const json_array aliasing = aliasing_node->as_array();
    for (const json_value* element = aliasing.begin(); element != aliasing.end(); ++element) {
        nl_contract_alias alias;
        if (!validate_alias(*element, alias, error)) {
            return false;
        }
        parsed.aliasing_.push_back(move(alias));
    }
    const json_array loops = loops_node->as_array();
    for (const json_value* element = loops.begin(); element != loops.end(); ++element) {
        nl_contract_loop loop;
        if (!validate_loop(*element, loop, error)) {
            return false;
        }
        parsed.loops_.push_back(move(loop));
    }
    const json_value* notes = nl_member(root, "notes");
    if (notes != nullptr) {
        if (!nl_read_string(notes, parsed.notes_)) {
            error = "contract field 'notes' must be a string.";
            return false;
        }
    }
    parsed.sha256_ = nl_sha256_hex(content);
    parsed.loaded_ = true;
    info = move(parsed);
    return true;
}

void nl_validate_contract(const nl_contract_info& contract, const nl_profile_info& profile,
                          const nl_frontend_output& frontend, vector<nl_diagnostic>& diagnostics) {
    const nl_function* entry = nl_frontend_entry(frontend);
    if (entry == nullptr) {
        add_contract_error(diagnostics, "NL-CONTRACT", "entry function model is unavailable for contract validation.",
                           frontend.entry_function_, "contract");
        return;
    }
    if (contract.profile_id_ != profile.id_ || contract.profile_version_ != profile.version_ ||
        contract.profile_sha256_ != profile.sha256_) {
        add_contract_error(diagnostics, "NL-CONTRACT", "contract profile binding does not match the loaded P1 profile.",
                           entry->qualified_name_, "contract.profile");
    }
    bool function_binding_ok = true;
    if (contract.function_qualified_name_ != entry->qualified_name_) {
        add_contract_error(diagnostics, "NL-CONTRACT",
                           "contract function.qualified_name does not match the selected entry function.",
                           entry->qualified_name_, "contract.function");
        function_binding_ok = false;
    }
    if (contract.source_file_ != entry->source_file_) {
        add_contract_error(diagnostics, "NL-CONTRACT",
                           "contract function.source_file does not match the entry function source file.",
                           entry->qualified_name_, "contract.function");
        function_binding_ok = false;
    }
    if (contract.source_sha256_ != frontend.entry_source_sha256_) {
        add_contract_error(diagnostics, "NL-CONTRACT",
                           "contract function.source_sha256 does not match the entry source file SHA-256.",
                           entry->qualified_name_, "contract.function");
        function_binding_ok = false;
    }
    if (!function_binding_ok) {
        return;
    }

    vector<size_t> pointer_parameter_indices;
    vector<string> pointer_names;
    for (size_t index = 0; index < entry->parameters_.size(); ++index) {
        if (entry->parameters_[index].type_.kind_ == nl_type_kind::pointer) {
            pointer_parameter_indices.push_back(index);
            pointer_names.push_back(entry->parameters_[index].name_);
        }
    }
    vector<const nl_contract_region*> region_for_pointer(pointer_names.size(), nullptr);
    vector<string> seen_regions;
    for (const nl_contract_region& region: contract.regions_) {
        const int parameter_index = find_parameter_index(*entry, region.pointer_parameter_);
        if (parameter_index < 0) {
            add_contract_error(diagnostics, "NL-REGION",
                               "region references an unknown pointer parameter '" + region.pointer_parameter_ + "'.",
                               entry->qualified_name_, "contract.regions");
            continue;
        }
        const nl_parameter& parameter = entry->parameters_[static_cast<size_t>(parameter_index)];
        if (parameter.type_.kind_ != nl_type_kind::pointer) {
            add_contract_error(diagnostics, "NL-REGION",
                               "region references non-pointer parameter '" + region.pointer_parameter_ + "'.",
                               entry->qualified_name_, "contract.regions");
            continue;
        }
        const int pointer_index = find_pointer_index(pointer_names, region.pointer_parameter_);
        if (pointer_index < 0) {
            add_contract_error(diagnostics, "NL-REGION",
                               "region references a parameter that is not a pointer parameter.", entry->qualified_name_,
                               "contract.regions");
            continue;
        }
        bool duplicate = false;
        for (const string& seen: seen_regions) {
            if (seen == region.pointer_parameter_) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            add_contract_error(diagnostics, "NL-REGION",
                               "duplicate region for pointer parameter '" + region.pointer_parameter_ + "'.",
                               entry->qualified_name_, "contract.regions");
            continue;
        }
        seen_regions.push_back(region.pointer_parameter_);
        region_for_pointer[static_cast<size_t>(pointer_index)] = &region;
        if (region.element_type_ != parameter.type_.pointee_) {
            add_contract_error(diagnostics, "NL-REGION",
                               "region element_type does not match the pointer pointee type for '" +
                                       region.pointer_parameter_ + "'.",
                               entry->qualified_name_, "contract.regions");
        }
        if (parameter.type_.pointee_const_ && region.access_ != "read") {
            add_contract_error(diagnostics, "NL-REGION",
                               "region for const pointer parameter '" + region.pointer_parameter_ +
                                       "' must have access read.",
                               entry->qualified_name_, "contract.regions");
        }
        if (region.length_is_parameter_) {
            const int length_index = find_parameter_index(*entry, region.length_parameter_);
            if (length_index < 0) {
                add_contract_error(diagnostics, "NL-REGION",
                                   "region length references unknown parameter '" + region.length_parameter_ + "'.",
                                   entry->qualified_name_, "contract.regions");
            } else {
                const nl_type& length_type = entry->parameters_[static_cast<size_t>(length_index)].type_;
                if (length_type.kind_ != nl_type_kind::scalar || length_type.scalar_ != "uint64" ||
                    length_type.signed_ || length_type.floating_ || length_type.character_ ||
                    length_type.unsupported_) {
                    add_contract_error(diagnostics, "NL-REGION",
                                       "region length parameter '" + region.length_parameter_ +
                                               "' must have canonical type uint64.",
                                       entry->qualified_name_, "contract.regions");
                }
            }
        }
    }
    for (size_t index = 0; index < pointer_names.size(); ++index) {
        if (region_for_pointer[index] == nullptr) {
            add_contract_error(diagnostics, "NL-REGION",
                               "missing region for pointer parameter '" + pointer_names[index] + "'.",
                               entry->qualified_name_, "contract.regions");
        }
    }
    for (size_t index = 0; index < pointer_names.size(); ++index) {
        const nl_contract_region* region = region_for_pointer[index];
        if (region == nullptr) {
            continue;
        }
        bool actual_read = false;
        bool actual_write = false;
        for (const nl_pointer_access& access: entry->pointer_accesses_) {
            if (access.name_ == pointer_names[index]) {
                actual_read = access.read_;
                actual_write = access.write_;
                break;
            }
        }
        if (region->access_ == "read" && actual_write) {
            add_contract_error(diagnostics, "NL-REGION",
                               "contract access read for pointer parameter '" + pointer_names[index] +
                                       "' does not allow the observed write access.",
                               entry->qualified_name_, "contract.regions");
        }
        if (region->access_ == "write" && actual_read) {
            add_contract_error(diagnostics, "NL-REGION",
                               "contract access write for pointer parameter '" + pointer_names[index] +
                                       "' does not allow the observed read access.",
                               entry->qualified_name_, "contract.regions");
        }
    }

    vector<string> seen_alias_pairs;
    for (const nl_contract_alias& alias: contract.aliasing_) {
        const int left_index = find_pointer_index(pointer_names, alias.left_);
        const int right_index = find_pointer_index(pointer_names, alias.right_);
        if (left_index < 0 || right_index < 0) {
            add_contract_error(diagnostics, "NL-ALIAS", "aliasing entry references an unknown pointer parameter.",
                               entry->qualified_name_, "contract.aliasing");
            continue;
        }
        if (left_index == right_index) {
            add_contract_error(diagnostics, "NL-ALIAS", "aliasing entry must relate two distinct pointer parameters.",
                               entry->qualified_name_, "contract.aliasing");
            continue;
        }
        const int low = left_index < right_index ? left_index : right_index;
        const int high = left_index < right_index ? right_index : left_index;
        const string key = to_string(static_cast<uint64_t>(low)) + ":" + to_string(static_cast<uint64_t>(high));
        bool duplicate = false;
        for (const string& seen: seen_alias_pairs) {
            if (seen == key) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            add_contract_error(diagnostics, "NL-ALIAS", "duplicate aliasing entry for the same pointer parameter pair.",
                               entry->qualified_name_, "contract.aliasing");
            continue;
        }
        seen_alias_pairs.push_back(key);
        if (alias.relation_ == "may_alias") {
            const nl_contract_region* left_region = region_for_pointer[static_cast<size_t>(left_index)];
            const nl_contract_region* right_region = region_for_pointer[static_cast<size_t>(right_index)];
            if (left_region == nullptr || right_region == nullptr) {
                add_contract_error(diagnostics, "NL-ALIAS",
                                   "may_alias requires declared regions for both pointer parameters.",
                                   entry->qualified_name_, "contract.aliasing");
            } else if (left_region->access_ != "read" || right_region->access_ != "read") {
                add_contract_error(diagnostics, "NL-ALIAS", "may_alias is only allowed between two read-only regions.",
                                   entry->qualified_name_, "contract.aliasing");
            }
        }
    }
    for (size_t left = 0; left < pointer_names.size(); ++left) {
        for (size_t right = left + 1; right < pointer_names.size(); ++right) {
            const string key = to_string(static_cast<uint64_t>(left)) + ":" + to_string(static_cast<uint64_t>(right));
            bool found = false;
            for (const string& seen: seen_alias_pairs) {
                if (seen == key) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                add_contract_error(diagnostics, "NL-ALIAS",
                                   "missing aliasing relation for pointer parameter pair '" + pointer_names[left] +
                                           "' and '" + pointer_names[right] + "'.",
                                   entry->qualified_name_, "contract.aliasing");
            }
        }
    }

    vector<string> seen_loop_ids;
    for (const nl_contract_loop& contract_loop: contract.loops_) {
        const nl_loop_fact* loop = nullptr;
        for (const nl_loop_fact& candidate: entry->loops_) {
            if (candidate.loop_id_ == contract_loop.loop_id_) {
                loop = &candidate;
                break;
            }
        }
        if (loop == nullptr) {
            add_contract_error(diagnostics, "NL-LOOP-CONTRACT",
                               "contract references unknown loop '" + contract_loop.loop_id_ + "'.",
                               entry->qualified_name_, "contract.loops", &contract_loop.span_, contract_loop.loop_id_);
            continue;
        }
        bool duplicate = false;
        for (const string& seen: seen_loop_ids) {
            if (seen == contract_loop.loop_id_) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            add_contract_error(diagnostics, "NL-LOOP-CONTRACT",
                               "duplicate contract entry for loop '" + contract_loop.loop_id_ + "'.",
                               entry->qualified_name_, "contract.loops", &contract_loop.span_, contract_loop.loop_id_);
            continue;
        }
        seen_loop_ids.push_back(contract_loop.loop_id_);
        if (contract_loop.span_.file_ != loop->span_.file_ ||
            contract_loop.span_.begin_line_ != loop->span_.begin_line_ ||
            contract_loop.span_.begin_column_ != loop->span_.begin_column_ ||
            contract_loop.span_.end_line_ != loop->span_.end_line_ ||
            contract_loop.span_.end_column_ != loop->span_.end_column_) {
            add_contract_error(diagnostics, "NL-LOOP-CONTRACT",
                               "contract loop source_span does not match the canonical loop span.",
                               entry->qualified_name_, "contract.loops", &contract_loop.span_, contract_loop.loop_id_);
        }
        validate_measure_semantics(contract_loop.measure_, *entry, *loop, diagnostics, contract_loop.span_,
                                   "contract.loops");
    }
    for (const nl_loop_fact& loop: entry->loops_) {
        bool found = false;
        for (const string& seen: seen_loop_ids) {
            if (seen == loop.loop_id_) {
                found = true;
                break;
            }
        }
        if (!found) {
            add_contract_error(diagnostics, "NL-LOOP-CONTRACT",
                               "missing contract entry for loop '" + loop.loop_id_ + "'.", entry->qualified_name_,
                               "contract.loops", &loop.span_, loop.loop_id_);
        }
    }
}

void nl_report_contract_facts(const nl_frontend_output& frontend, vector<nl_diagnostic>& diagnostics) {
    const nl_function* entry = nl_frontend_entry(frontend);
    if (entry == nullptr) {
        return;
    }
    vector<string> pointer_names;
    for (const nl_parameter& parameter: entry->parameters_) {
        if (parameter.type_.kind_ == nl_type_kind::pointer) {
            pointer_names.push_back(parameter.name_);
            nl_add_diagnostic(diagnostics, "NL-CONTRACT", "note",
                              "pointer parameter '" + parameter.name_ + "' requires a region entry.",
                              entry->qualified_name_, "contract.regions");
        }
    }
    for (size_t left = 0; left < pointer_names.size(); ++left) {
        for (size_t right = left + 1; right < pointer_names.size(); ++right) {
            nl_add_diagnostic(diagnostics, "NL-CONTRACT", "note",
                              "pointer parameter pair '" + pointer_names[left] + "' and '" + pointer_names[right] +
                                      "' requires an aliasing relation.",
                              entry->qualified_name_, "contract.aliasing");
        }
    }
    for (const nl_loop_fact& loop: entry->loops_) {
        nl_add_diagnostic(diagnostics, "NL-LOOP-CONTRACT", "note",
                          "loop '" + loop.loop_id_ + "' requires a loop contract with a decreasing measure.",
                          entry->qualified_name_, "contract.loops", &loop.span_, loop.loop_id_);
    }
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
