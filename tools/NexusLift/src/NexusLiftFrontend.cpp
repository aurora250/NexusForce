#include "NexusLiftFrontendInternal.hpp"
#include <NeForce/core/exception/exception.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

namespace {
    bool is_ascii_identifier_start(const char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
    }

    bool is_ascii_identifier_part(const char ch) { return is_ascii_identifier_start(ch) || (ch >= '0' && ch <= '9'); }

    bool is_valid_identifier(const string& text) {
        if (text.empty() || !is_ascii_identifier_start(text[0])) {
            return false;
        }
        for (size_t i = 1; i < text.size(); ++i) {
            if (!is_ascii_identifier_part(text[i])) {
                return false;
            }
        }
        return true;
    }

    string join_qualified(const vector<string>& namespaces, const string& name) {
        string result;
        for (const string& part: namespaces) {
            if (!result.empty()) {
                result += "::";
            }
            result += part;
        }
        if (!name.empty()) {
            if (!result.empty()) {
                result += "::";
            }
            result += name;
        }
        return result;
    }

    void build_line_starts(nl_file_entry& entry) {
        entry.lines_.clear();
        entry.lines_.push_back(0);
        for (size_t i = 0; i < entry.content_.size(); ++i) {
            if (entry.content_[i] == '\n' && i + 1 < entry.content_.size()) {
                entry.lines_.push_back(i + 1);
            }
        }
    }

    bool offset_to_position(const nl_file_entry& entry, const uint64_t offset, uint64_t& line, uint64_t& column) {
        if (offset > entry.content_.size()) {
            return false;
        }
        size_t low = 0;
        size_t high = entry.lines_.size();
        while (low + 1 < high) {
            const size_t middle = (low + high) / 2;
            if (entry.lines_[middle] <= static_cast<size_t>(offset)) {
                low = middle;
            } else {
                high = middle;
            }
        }
        line = static_cast<uint64_t>(low + 1);
        column = offset - static_cast<uint64_t>(entry.lines_[low]) + 1;
        return true;
    }

    bool read_location_offset_inner(const json_value& location, uint64_t& offset) {
        if (!location.is_object()) {
            return false;
        }
        if (nl_read_u64(nl_member(location, "offset"), offset)) {
            return true;
        }
        const json_value* expansion = nl_member(location, "expansionLoc");
        if (expansion != nullptr && read_location_offset_inner(*expansion, offset)) {
            return true;
        }
        const json_value* spelling = nl_member(location, "spellingLoc");
        return spelling != nullptr && read_location_offset_inner(*spelling, offset);
    }

    bool read_range_offset(const json_value* location, uint64_t& offset) {
        if (location == nullptr) {
            return false;
        }
        return read_location_offset_inner(*location, offset);
    }

    bool location_has_macro(const json_value& location) {
        if (!location.is_object()) {
            return false;
        }
        if (nl_member(location, "spellingLoc") != nullptr || nl_member(location, "expansionLoc") != nullptr) {
            return true;
        }
        return false;
    }

    bool node_has_macro_location(const json_value& node) {
        if (!node.is_object()) {
            return false;
        }
        const json_value* loc = nl_member(node, "loc");
        if (loc != nullptr && location_has_macro(*loc)) {
            return true;
        }
        const json_value* range = nl_member(node, "range");
        if (range != nullptr && range->is_object()) {
            const json_value* begin = nl_member(*range, "begin");
            const json_value* end = nl_member(*range, "end");
            if ((begin != nullptr && location_has_macro(*begin)) || (end != nullptr && location_has_macro(*end))) {
                return true;
            }
        }
        const json_value* inner = nl_member(node, "inner");
        if (inner != nullptr && inner->is_array()) {
            const json_array array = inner->as_array();
            for (const json_value* child = array.begin(); child != array.end(); ++child) {
                if (node_has_macro_location(*child)) {
                    return true;
                }
            }
        }
        return false;
    }

    bool is_expression_kind(const string& kind) {
        return kind == "IntegerLiteral" || kind == "CXXBoolLiteralExpr" || kind == "CharacterLiteral" ||
               kind == "StringLiteral" || kind == "FloatingLiteral" || kind == "CXXNullPtrLiteralExpr" ||
               kind == "DeclRefExpr" || kind == "MemberExpr" || kind == "ArraySubscriptExpr" ||
               kind == "UnaryOperator" || kind == "BinaryOperator" || kind == "CompoundAssignOperator" ||
               kind == "CallExpr" || kind == "CXXMemberCallExpr" || kind == "CXXOperatorCallExpr" ||
               kind == "CXXStaticCastExpr" || kind == "CStyleCastExpr" || kind == "CXXReinterpretCastExpr" ||
               kind == "CXXConstCastExpr" || kind == "CXXDynamicCastExpr" || kind == "ConditionalOperator" ||
               kind == "ImplicitCastExpr" || kind == "ParenExpr" || kind == "ExprWithCleanups" ||
               kind == "ConstantExpr" || kind == "MaterializeTemporaryExpr" || kind == "CXXBindTemporaryExpr" ||
               kind == "CXXConstructExpr" || kind == "InitListExpr" || kind == "CXXDefaultInitExpr" ||
               kind == "CXXDefaultArgExpr" || kind == "ImplicitValueInitExpr" || kind == "UnaryExprOrTypeTraitExpr" ||
               kind == "CXXNewExpr" || kind == "CXXDeleteExpr" || kind == "CXXThrowExpr" || kind == "CXXThisExpr" ||
               kind == "SubstNonTypeTemplateParmExpr" || kind == "ArrayInitLoopExpr" ||
               kind == "CXXInheritedCtorInitExpr" || kind == "CXXTemporaryObjectExpr" ||
               kind == "CXXFunctionalCastExpr" || kind == "AddrLabelExpr" || kind == "UnaryPlus" ||
               kind == "PredefinedExpr" || kind == "GenericSelectionExpr" || kind == "RequiresExpr";
    }

    bool is_attr_kind(const string& kind) { return kind.size() > 4 && kind.substr(kind.size() - 4) == "Attr"; }

    string attr_name(const string& kind) {
        if (kind == "WarnUnusedResultAttr") {
            return "nodiscard";
        }
        if (kind == "UnusedAttr") {
            return "maybe_unused";
        }
        return string();
    }

    struct nl_function_children {
        vector<const json_value*> parameters_;
        vector<const json_value*> attrs_;
        const json_value* body_ = nullptr;
    };

    nl_function_children collect_function_children(const json_value& function) {
        nl_function_children children;
        const json_value* inner = nl_member(function, "inner");
        if (inner == nullptr || !inner->is_array()) {
            return children;
        }
        const json_array array = inner->as_array();
        for (const json_value* child = array.begin(); child != array.end(); ++child) {
            const json_value* kind_value = nl_member(*child, "kind");
            string kind;
            if (!nl_read_string(kind_value, kind)) {
                continue;
            }
            if (kind == "ParmVarDecl") {
                children.parameters_.push_back(child);
            } else if (is_attr_kind(kind)) {
                children.attrs_.push_back(child);
            } else if (kind == "CompoundStmt" || kind == "CXXTryStmt") {
                children.body_ = child;
            }
        }
        return children;
    }

    bool function_has_default_argument(const json_value& parameter) {
        const json_value* inner = nl_member(parameter, "inner");
        if (inner == nullptr || !inner->is_array()) {
            return false;
        }
        const json_array array = inner->as_array();
        for (const json_value* child = array.begin(); child != array.end(); ++child) {
            string kind;
            if (nl_read_string(nl_member(*child, "kind"), kind) && !is_attr_kind(kind)) {
                return true;
            }
        }
        string init_style;
        return nl_read_string(nl_member(parameter, "init"), init_style);
    }

    bool is_template_decl_kind(const string& kind) { return kind.ends_with("TemplateDecl"); }

    struct nl_scanner {
        nl_frontend_work& work_;
        string current_file_;
        vector<string> namespaces_;
        vector<string> records_;
        uint32_t anonymous_depth_ = 0;
        uint32_t function_depth_ = 0;
        uint32_t record_depth_ = 0;
        uint32_t template_depth_ = 0;

        explicit nl_scanner(nl_frontend_work& work) :
        work_(work) {}

        void set_file_from_text(const string& raw) {
            current_file_.clear();
            path absolute;
            if (!nl_resolve_root_path(work_.root_, raw, absolute)) {
                return;
            }
            string relative;
            if (!nl_to_repo_relative(work_.root_, absolute, relative)) {
                return;
            }
            if (work_.ensure_file(relative) != nullptr) {
                current_file_ = relative;
            }
        }

        void process_location(const json_value& location) {
            if (!location.is_object()) {
                return;
            }
            string file;
            if (nl_read_string(nl_member(location, "file"), file)) {
                set_file_from_text(file);
            }
            const json_value* spelling = nl_member(location, "spellingLoc");
            if (spelling != nullptr) {
                process_location(*spelling);
            }
            const json_value* expansion = nl_member(location, "expansionLoc");
            if (expansion != nullptr) {
                process_location(*expansion);
            }
        }

        void process_range(const json_value& range) {
            if (!range.is_object()) {
                return;
            }
            const json_value* begin = nl_member(range, "begin");
            if (begin != nullptr) {
                process_location(*begin);
            }
            const json_value* end = nl_member(range, "end");
            if (end != nullptr) {
                process_location(*end);
            }
        }

        void push_child_context(const string& kind, const string& name, const bool is_anonymous) {
            if (kind == "NamespaceDecl") {
                if (is_anonymous || name.empty()) {
                    ++anonymous_depth_;
                } else {
                    namespaces_.push_back(name);
                }
            } else if (kind == "FunctionDecl") {
                ++function_depth_;
                if (is_template_decl_kind(kind)) {
                    ++template_depth_;
                }
            } else if (kind == "CXXRecordDecl" || kind == "RecordDecl") {
                ++record_depth_;
                if (!name.empty()) {
                    records_.push_back(name);
                }
            }
            if (is_template_decl_kind(kind) && kind != "FunctionDecl") {
                ++template_depth_;
            }
        }

        void pop_child_context(const string& kind, const string& name, const bool is_anonymous) {
            if (kind == "NamespaceDecl") {
                if (is_anonymous || name.empty()) {
                    if (anonymous_depth_ > 0) {
                        --anonymous_depth_;
                    }
                } else if (!namespaces_.empty()) {
                    namespaces_.pop_back();
                }
            } else if (kind == "FunctionDecl") {
                if (function_depth_ > 0) {
                    --function_depth_;
                }
            } else if (kind == "CXXRecordDecl" || kind == "RecordDecl") {
                if (record_depth_ > 0) {
                    --record_depth_;
                }
                if (!name.empty() && !records_.empty()) {
                    records_.pop_back();
                }
            }
            if (is_template_decl_kind(kind) && kind != "FunctionDecl") {
                if (template_depth_ > 0) {
                    --template_depth_;
                }
            }
        }

        void record_function(const json_value& node, const string& kind, const string& name, const string& node_file,
                             const vector<string>& node_namespaces) {
            if (kind != "FunctionDecl" || anonymous_depth_ > 0 || function_depth_ > 0 || record_depth_ > 0) {
                return;
            }
            if (node_file.empty() || !is_valid_identifier(name)) {
                return;
            }
            bool implicit = false;
            (void) nl_read_bool(nl_member(node, "isImplicit"), implicit);
            if (implicit) {
                return;
            }
            nl_function_index_entry entry;
            (void) nl_read_string(nl_member(node, "id"), entry.id_);
            entry.name_ = name;
            entry.namespace_ = node_namespaces;
            entry.qualified_name_ = join_qualified(node_namespaces, name);
            (void) nl_read_string(nl_member(node, "mangledName"), entry.mangled_name_);
            const json_value* type = nl_member(node, "type");
            if (type != nullptr) {
                (void) nl_read_string(nl_member(*type, "qualType"), entry.type_text_);
            }
            entry.file_ = node_file;
            entry.node_ = &node;
            const nl_function_children children = collect_function_children(node);
            entry.has_body_ = children.body_ != nullptr;
            entry.is_implicit_ = implicit;
            entry.is_template_ = template_depth_ > 0;
            entry.is_extern_c_ = !entry.mangled_name_.empty() && entry.mangled_name_ == entry.name_;
            work_.functions_.push_back(entry);
        }

        void record_struct(const json_value& node, const string& kind, const string& name, const string& node_file,
                           const vector<string>& node_namespaces, const vector<string>& node_records) {
            if ((kind != "CXXRecordDecl" && kind != "RecordDecl") || node_file.empty() || name.empty() ||
                function_depth_ > 0 || anonymous_depth_ > 0) {
                return;
            }
            bool implicit = false;
            (void) nl_read_bool(nl_member(node, "isImplicit"), implicit);
            if (implicit) {
                return;
            }
            nl_struct_index_entry entry;
            (void) nl_read_string(nl_member(node, "id"), entry.id_);
            entry.name_ = name;
            entry.namespace_ = node_namespaces;
            vector<string> full_namespace = node_namespaces;
            for (const string& record: node_records) {
                full_namespace.push_back(record);
            }
            entry.qualified_name_ = join_qualified(full_namespace, name);
            entry.file_ = node_file;
            entry.node_ = &node;
            string tag_used;
            (void) nl_read_string(nl_member(node, "tagUsed"), tag_used);
            entry.is_struct_ = tag_used == "struct";
            bool complete = false;
            (void) nl_read_bool(nl_member(node, "completeDefinition"), complete);
            entry.is_complete_ = complete;
            entry.is_nested_ = !node_records.empty();
            entry.is_template_ = template_depth_ > 0;
            entry.is_implicit_ = implicit;
            work_.structs_.push_back(entry);
        }

        void record_alias(const json_value& node, const string& kind, const string& name, const string& node_file,
                          const vector<string>& node_namespaces) {
            if ((kind != "TypeAliasDecl" && kind != "TypedefDecl") || anonymous_depth_ > 0 || function_depth_ > 0 ||
                record_depth_ > 0 || template_depth_ > 0 || node_file.empty() || !is_valid_identifier(name)) {
                return;
            }
            bool implicit = false;
            (void) nl_read_bool(nl_member(node, "isImplicit"), implicit);
            if (implicit) {
                return;
            }
            const json_value* type = nl_member(node, "type");
            if (type == nullptr) {
                return;
            }
            string target;
            if (!nl_read_string(nl_member(*type, "qualType"), target) || target.empty()) {
                return;
            }
            nl_alias_index_entry entry;
            entry.name_ = name;
            entry.namespace_ = node_namespaces;
            entry.qualified_name_ = join_qualified(node_namespaces, name);
            entry.target_type_ = target;
            work_.aliases_.push_back(entry);
        }

        void record_var(const json_value& node, const string& kind, const string& name, const string& node_file,
                        const vector<string>& node_namespaces) {
            if (kind != "VarDecl" || anonymous_depth_ > 0 || function_depth_ > 0 || record_depth_ > 0 ||
                template_depth_ > 0 || node_file.empty() || !is_valid_identifier(name)) {
                return;
            }
            bool implicit = false;
            (void) nl_read_bool(nl_member(node, "isImplicit"), implicit);
            if (implicit) {
                return;
            }
            nl_var_index_entry entry;
            (void) nl_read_string(nl_member(node, "id"), entry.id_);
            entry.name_ = name;
            entry.namespace_ = node_namespaces;
            entry.qualified_name_ = join_qualified(node_namespaces, name);
            entry.file_ = node_file;
            entry.node_ = &node;
            bool is_constexpr = false;
            (void) nl_read_bool(nl_member(node, "constexpr"), is_constexpr);
            entry.is_constexpr_ = is_constexpr;
            entry.is_implicit_ = implicit;
            work_.vars_.push_back(entry);
        }

        void scan_node(const json_value& node) {
            if (!node.is_object()) {
                return;
            }
            string kind;
            (void) nl_read_string(nl_member(node, "kind"), kind);
            string name;
            (void) nl_read_string(nl_member(node, "name"), name);
            bool is_anonymous = false;
            if (nl_read_bool(nl_member(node, "isAnonymous"), is_anonymous)) {
                // Keep the explicit flag.
            }
            if (kind == "NamespaceDecl" && name.empty()) {
                is_anonymous = true;
            }
            const vector<string> node_namespaces = namespaces_;
            const vector<string> node_records = records_;
            string node_file;
            bool has_loc = false;

            const json_object object = node.as_object();
            for (const json_member* member = object.begin(); member != object.end(); ++member) {
                if (member->key() == "loc") {
                    process_location(member->value);
                    node_file = current_file_;
                    has_loc = true;
                } else if (member->key() == "range") {
                    process_range(member->value);
                    if (!has_loc) {
                        node_file = current_file_;
                    }
                } else if (member->key() == "inner") {
                    if (member->value.is_array()) {
                        push_child_context(kind, name, is_anonymous);
                        const json_array array = member->value.as_array();
                        for (const json_value* child = array.begin(); child != array.end(); ++child) {
                            scan_node(*child);
                        }
                        pop_child_context(kind, name, is_anonymous);
                    }
                }
            }
            record_function(node, kind, name, node_file, node_namespaces);
            record_struct(node, kind, name, node_file, node_namespaces, node_records);
            record_alias(node, kind, name, node_file, node_namespaces);
            record_var(node, kind, name, node_file, node_namespaces);
        }

        void run(const json_value& root) { scan_node(root); }
    };
} // namespace

const nl_file_entry* nl_frontend_work::find_file(const string& file_path) const {
    for (const nl_file_entry& entry: files_) {
        if (entry.path_ == file_path) {
            return &entry;
        }
    }
    return nullptr;
}

nl_file_entry* nl_frontend_work::ensure_file(const string& file_path) {
    for (nl_file_entry& entry: files_) {
        if (entry.path_ == file_path) {
            return &entry;
        }
    }
    path absolute;
    if (!nl_resolve_root_path(root_, file_path, absolute)) {
        return nullptr;
    }
    string content;
    if (!nl_read_file(absolute, content)) {
        return nullptr;
    }
    nl_file_entry entry;
    entry.path_ = file_path;
    entry.content_ = content;
    entry.sha256_ = nl_sha256_hex(content);
    build_line_starts(entry);
    files_.push_back(entry);
    return &files_[files_.size() - 1];
}

bool nl_frontend_work::span_from_node(const json_value& node, const string& file, nl_source_span& out) {
    const nl_file_entry* entry = find_file(file);
    if (entry == nullptr) {
        return false;
    }
    const json_value* range = nl_member(node, "range");
    if (range == nullptr || !range->is_object()) {
        return false;
    }
    uint64_t begin = 0;
    uint64_t end = 0;
    if (!read_range_offset(nl_member(*range, "begin"), begin) || !read_range_offset(nl_member(*range, "end"), end)) {
        return false;
    }
    uint64_t begin_line = 0;
    uint64_t begin_column = 0;
    uint64_t end_line = 0;
    uint64_t end_column = 0;
    if (!offset_to_position(*entry, begin, begin_line, begin_column) ||
        !offset_to_position(*entry, end, end_line, end_column)) {
        return false;
    }
    out.file_ = file;
    out.begin_line_ = begin_line;
    out.begin_column_ = begin_column;
    out.end_line_ = end_line;
    out.end_column_ = end_column;
    out.valid_ = true;
    return true;
}


namespace {
    vector<string> tokenize_spaces(const string& text) {
        vector<string> tokens;
        size_t index = 0;
        while (index < text.size()) {
            while (index < text.size() &&
                   (text[index] == ' ' || text[index] == '\t' || text[index] == '\n' || text[index] == '\r')) {
                ++index;
            }
            const size_t begin = index;
            while (index < text.size() && text[index] != ' ' && text[index] != '\t' && text[index] != '\n' &&
                   text[index] != '\r') {
                ++index;
            }
            if (index > begin) {
                tokens.push_back(text.substr(begin, index - begin));
            }
        }
        return tokens;
    }

    bool has_token(const string& text, const char* token) {
        const vector<string> tokens = tokenize_spaces(text);
        for (const string& current: tokens) {
            if (current == token) {
                return true;
            }
        }
        return false;
    }

    void trim_in_place(string& text) { text.trim(); }

    bool strip_const_tokens(string& text, bool& is_const, string& code, string& message) {
        trim_in_place(text);
        if (has_token(text, "volatile")) {
            code = "NL-P1-VOLATILE";
            message = "volatile qualification is not supported by P1.";
            return false;
        }
        for (;;) {
            trim_in_place(text);
            if (text.starts_with("const") && (text.size() == 5 || text[5] == ' ' || text[5] == '\t')) {
                is_const = true;
                text = text.substr(5);
                continue;
            }
            if (text.size() >= 6 && text.ends_with("const") &&
                (text[text.size() - 6] == ' ' || text[text.size() - 6] == '\t')) {
                is_const = true;
                text = text.substr(0, text.size() - 6);
                continue;
            }
            break;
        }
        trim_in_place(text);
        return true;
    }

    bool classify_raw_type(const string& text, nl_type& out, bool& builtin) {
        builtin = false;
        const vector<string> tokens = tokenize_spaces(text);
        if (tokens.empty()) {
            return false;
        }
        bool has_bool = false;
        bool has_void = false;
        bool has_float = false;
        bool has_double = false;
        bool has_char = false;
        bool has_signed = false;
        bool has_unsigned = false;
        bool has_short = false;
        bool has_int = false;
        bool has_int128 = false;
        uint32_t long_count = 0;
        for (const string& token: tokens) {
            if (token == "bool") {
                has_bool = true;
            } else if (token == "void") {
                has_void = true;
            } else if (token == "float") {
                has_float = true;
            } else if (token == "double") {
                has_double = true;
            } else if (token == "char" || token == "wchar_t" || token == "char8_t" || token == "char16_t" ||
                       token == "char32_t") {
                has_char = true;
            } else if (token == "signed") {
                has_signed = true;
            } else if (token == "unsigned") {
                has_unsigned = true;
            } else if (token == "short") {
                has_short = true;
            } else if (token == "long") {
                ++long_count;
            } else if (token == "int") {
                has_int = true;
            } else if (token == "__int128" || token == "__int128_t" || token == "__uint128_t") {
                has_int128 = true;
            } else if (token == "const" || token == "volatile") {
                // Qualifiers are handled by the caller.
            } else {
                return false;
            }
        }
        const bool any = has_bool || has_void || has_float || has_double || has_char || has_signed || has_unsigned ||
                         has_short || has_int || long_count != 0 || has_int128;
        if (!any) {
            return false;
        }
        builtin = true;
        out = nl_type();
        out.raw_builtin_ = true;
        if (has_int128) {
            out.unsupported_ = true;
            return true;
        }
        if (has_float || has_double) {
            out.kind_ = nl_type_kind::scalar;
            out.floating_ = true;
            return true;
        }
        if (has_char) {
            out.kind_ = nl_type_kind::scalar;
            out.character_ = true;
            out.signed_ = !has_unsigned;
            uint32_t width = 8;
            if (has_token(text, "wchar_t") || has_token(text, "char32_t")) {
                width = 32;
            } else if (has_token(text, "char16_t")) {
                width = 16;
            }
            out.width_ = static_cast<uint16_t>(width);
            out.scalar_ = width == 8 ? "uint8" : (width == 16 ? "uint16" : "uint32");
            return true;
        }
        if (has_bool && !has_signed && !has_unsigned && !has_short && !has_int && long_count == 0 && !has_void) {
            out.kind_ = nl_type_kind::scalar;
            out.scalar_ = "bool";
            out.width_ = 1;
            return true;
        }
        if (has_void && !has_signed && !has_unsigned && !has_short && !has_int && long_count == 0) {
            out.kind_ = nl_type_kind::void_;
            return true;
        }
        if (has_signed || has_unsigned || has_short || has_int || long_count != 0) {
            uint32_t width = 32;
            if (has_short) {
                width = 16;
            } else if (long_count != 0) {
                width = 64;
            }
            out.kind_ = nl_type_kind::scalar;
            out.signed_ = !has_unsigned;
            out.width_ = static_cast<uint16_t>(width);
            out.scalar_ = width == 16 ? "uint16" : (width == 32 ? "uint32" : "uint64");
            return true;
        }
        builtin = false;
        return false;
    }

    bool known_alias_target(const string& name, string& scalar_name) {
        string text = name;
        if (text.starts_with("::")) {
            text = text.substr(2);
        }
        const size_t pos = text.rfind("::");
        const string unqualified = pos == string::npos ? text : text.substr(pos + 2);
        if (unqualified == "uint8_t") {
            scalar_name = "uint8";
            return true;
        }
        if (unqualified == "uint16_t") {
            scalar_name = "uint16";
            return true;
        }
        if (unqualified == "uint32_t") {
            scalar_name = "uint32";
            return true;
        }
        if (unqualified == "uint64_t") {
            scalar_name = "uint64";
            return true;
        }
        if (unqualified == "size_t") {
            scalar_name = "uint64";
            return true;
        }
        if (unqualified == "byte_t") {
            scalar_name = "uint8";
            return true;
        }
        return false;
    }

    uint16_t scalar_width(const string& scalar_name) {
        if (scalar_name == "uint8" || scalar_name == "bool") {
            return 8;
        }
        if (scalar_name == "uint16") {
            return 16;
        }
        if (scalar_name == "uint32") {
            return 32;
        }
        if (scalar_name == "uint64") {
            return 64;
        }
        return 0;
    }

    const nl_alias_index_entry* find_alias_exact(const nl_frontend_work& work, const string& qualified) {
        for (const nl_alias_index_entry& entry: work.aliases_) {
            if (entry.qualified_name_ == qualified) {
                return &entry;
            }
        }
        return nullptr;
    }

    const nl_struct_index_entry* find_struct_exact(const nl_frontend_work& work, const string& qualified) {
        for (const nl_struct_index_entry& entry: work.structs_) {
            if (entry.qualified_name_ == qualified) {
                return &entry;
            }
        }
        return nullptr;
    }

    string search_qualified_name(const string& name, const vector<string>& namespaces, const size_t prefix_length) {
        string qualified;
        for (size_t i = 0; i < prefix_length; ++i) {
            if (!qualified.empty()) {
                qualified += "::";
            }
            qualified += namespaces[i];
        }
        if (!qualified.empty()) {
            qualified += "::";
        }
        qualified += name;
        return qualified;
    }

    const nl_alias_index_entry* find_alias_scoped(const nl_frontend_work& work, const string& name,
                                                  const vector<string>& namespaces) {
        string normalized = name;
        if (normalized.starts_with("::")) {
            normalized = normalized.substr(2);
        }
        if (normalized.find("::") != string::npos) {
            return find_alias_exact(work, normalized);
        }
        for (size_t count = namespaces.size() + 1; count > 0; --count) {
            const size_t prefix = count - 1;
            const nl_alias_index_entry* entry =
                    find_alias_exact(work, search_qualified_name(normalized, namespaces, prefix));
            if (entry != nullptr) {
                return entry;
            }
        }
        return nullptr;
    }

    const nl_struct_index_entry* find_struct_scoped(const nl_frontend_work& work, const string& name,
                                                    const vector<string>& namespaces) {
        string normalized = name;
        if (normalized.starts_with("::")) {
            normalized = normalized.substr(2);
        }
        if (normalized.find("::") != string::npos) {
            return find_struct_exact(work, normalized);
        }
        for (size_t count = namespaces.size() + 1; count > 0; --count) {
            const size_t prefix = count - 1;
            const nl_struct_index_entry* entry =
                    find_struct_exact(work, search_qualified_name(normalized, namespaces, prefix));
            if (entry != nullptr) {
                return entry;
            }
        }
        return nullptr;
    }

    bool type_error_for_context(const nl_type_context context, const char* declaration_code, string& code) {
        if (context == nl_type_context::declaration) {
            code = declaration_code;
        } else if (context == nl_type_context::cast_target) {
            code = "NL-P1-CAST";
        } else {
            code = "NL-P1-EXPR";
        }
        return false;
    }

    bool parse_type_impl(nl_frontend_work& work, const string& input, const vector<string>& namespaces,
                         nl_type_context context, int depth, nl_type& out, string& code, string& message);

    bool parse_base_impl(nl_frontend_work& work, const string& input, const vector<string>& namespaces,
                         nl_type_context context, int depth, nl_type& out, string& code, string& message) {
        string text = input;
        bool is_const = false;
        if (!strip_const_tokens(text, is_const, code, message)) {
            return false;
        }
        if (text.empty()) {
            code = "NL-P1-TYPE";
            message = "empty type spelling.";
            return false;
        }
        if (text.find('&') != string::npos) {
            type_error_for_context(context, "NL-P1-TYPE", code);
            message = "references are not supported by P1.";
            return false;
        }
        if (text.find('(') != string::npos || text.find(')') != string::npos || text.find('<') != string::npos ||
            text.find('>') != string::npos) {
            type_error_for_context(context, "NL-P1-TYPE", code);
            message = "unsupported type expression in type spelling.";
            return false;
        }
        if (text.starts_with("class ") || text.starts_with("union ")) {
            code = "NL-P1-STRUCT";
            message = "class and union types are not supported by P1.";
            return false;
        }
        if (text.starts_with("struct ")) {
            text = text.substr(7);
            trim_in_place(text);
        }
        const nl_alias_index_entry* alias = find_alias_scoped(work, text, namespaces);
        if (alias != nullptr) {
            if (depth > 32) {
                code = "NL-P1-TYPE";
                message = "type alias recursion limit exceeded.";
                return false;
            }
            nl_type target;
            string target_code;
            string target_message;
            if (!parse_type_impl(work, alias->target_type_, alias->namespace_, nl_type_context::expression, depth + 1,
                                 target, target_code, target_message)) {
                code = target_code;
                message = target_message;
                return false;
            }
            if (target.kind_ == nl_type_kind::pointer || target.kind_ == nl_type_kind::array ||
                target.kind_ == nl_type_kind::void_) {
                type_error_for_context(context, "NL-P1-TYPE", code);
                message = "type aliases resolving to pointer, array, or void are not supported by P1.";
                return false;
            }
            if (target.character_ && !target.signed_ && target.scalar_ == "uint8") {
                target.character_ = false;
                target.signed_ = false;
                target.width_ = 8;
                target.scalar_ = "uint8";
            }
            if (context == nl_type_context::declaration &&
                (target.signed_ || target.floating_ || target.character_ || target.unsupported_)) {
                code = "NL-P1-TYPE";
                message = "type alias resolves to a signed, character, or floating type.";
                return false;
            }
            out = target;
            out.spelling_ = text;
            out.is_const_ = target.is_const_ || is_const;
            out.raw_builtin_ = false;
            return true;
        }
        const nl_struct_index_entry* record = find_struct_scoped(work, text, namespaces);
        if (record != nullptr) {
            if (!work.ensure_struct(record->qualified_name_, code, message)) {
                return false;
            }
            out = nl_type();
            out.kind_ = nl_type_kind::struct_;
            out.struct_name_ = record->name_;
            out.struct_qualified_ = record->qualified_name_;
            out.spelling_ = text;
            out.is_const_ = is_const;
            return true;
        }
        string known_scalar;
        if (known_alias_target(text, known_scalar)) {
            out = nl_type();
            out.kind_ = nl_type_kind::scalar;
            out.scalar_ = known_scalar;
            out.width_ = scalar_width(known_scalar);
            out.spelling_ = text;
            out.is_const_ = is_const;
            return true;
        }
        nl_type raw_type;
        bool builtin = false;
        if (classify_raw_type(text, raw_type, builtin) && builtin) {
            if (context == nl_type_context::declaration) {
                const bool is_bool = raw_type.kind_ == nl_type_kind::scalar && raw_type.scalar_ == "bool";
                const bool is_void = raw_type.kind_ == nl_type_kind::void_;
                if (!is_bool && !is_void) {
                    code = "NL-P1-TYPE";
                    message = "raw builtin integer, character, or floating type spellings are not supported in P1 "
                              "declarations.";
                    return false;
                }
            }
            out = raw_type;
            out.spelling_ = text;
            out.is_const_ = is_const;
            return true;
        }
        if (context == nl_type_context::cast_target) {
            code = "NL-P1-CAST";
        } else if (context == nl_type_context::expression) {
            code = "NL-P1-EXPR";
        } else {
            code = "NL-P1-TYPE";
        }
        message = "unsupported type spelling: " + text;
        return false;
    }

    bool parse_type_impl(nl_frontend_work& work, const string& input, const vector<string>& namespaces,
                         nl_type_context context, int depth, nl_type& out, string& code, string& message) {
        string text = input;
        trim_in_place(text);
        if (text.empty()) {
            code = "NL-P1-TYPE";
            message = "empty type spelling.";
            return false;
        }
        if (has_token(text, "volatile")) {
            code = "NL-P1-VOLATILE";
            message = "volatile qualification is not supported by P1.";
            return false;
        }
        if (text.find('&') != string::npos) {
            type_error_for_context(context, "NL-P1-TYPE", code);
            message = "references are not supported by P1.";
            return false;
        }
        const bool has_pointer = text.find('*') != string::npos;
        const bool has_array = text.find('[') != string::npos;
        if (has_pointer && has_array) {
            code = "NL-P1-ARRAY";
            message = "pointer/array combination is not supported by P1.";
            return false;
        }
        if (has_pointer) {
            const size_t star = text.find('*');
            if (text.find('*', star + 1) != string::npos) {
                code = "NL-P1-POINTER";
                message = "pointer-to-pointer types are not supported by P1.";
                return false;
            }
            string prefix = text.substr(0, star);
            string tail = text.substr(star + 1);
            bool pointee_const = false;
            if (!strip_const_tokens(prefix, pointee_const, code, message)) {
                return false;
            }
            trim_in_place(tail);
            bool top_const = false;
            if (!tail.empty()) {
                if (tail == "const") {
                    top_const = true;
                } else {
                    code = "NL-P1-POINTER";
                    message = "unsupported pointer qualifier.";
                    return false;
                }
            }
            nl_type pointee;
            string pointee_code;
            string pointee_message;
            if (!parse_type_impl(work, prefix, namespaces, context, depth + 1, pointee, pointee_code,
                                 pointee_message)) {
                code = pointee_code;
                message = pointee_message;
                return false;
            }
            if (pointee.kind_ != nl_type_kind::scalar || pointee.scalar_ == "bool" || pointee.signed_ ||
                pointee.floating_ || pointee.character_ || pointee.unsupported_) {
                code = "NL-P1-POINTER";
                message = "pointers may only point to allowed unsigned scalar types.";
                return false;
            }
            out = nl_type();
            out.kind_ = nl_type_kind::pointer;
            out.pointee_ = pointee.scalar_;
            out.pointee_spelling_ = pointee.spelling_;
            out.pointee_const_ = pointee_const || pointee.is_const_;
            out.is_const_ = top_const;
            out.spelling_ = text;
            return true;
        }
        if (has_array) {
            const size_t bracket = text.find('[');
            string base = text.substr(0, bracket);
            string rest = text.substr(bracket);
            bool array_const = false;
            if (!strip_const_tokens(base, array_const, code, message)) {
                return false;
            }
            trim_in_place(rest);
            if (rest.empty() || rest[0] != '[') {
                code = "NL-P1-ARRAY";
                message = "malformed array type.";
                return false;
            }
            const size_t close = rest.find(']');
            if (close == string::npos || rest.find('[', close + 1) != string::npos) {
                code = "NL-P1-ARRAY";
                message = "multidimensional arrays are not supported by P1.";
                return false;
            }
            string after = rest.substr(close + 1);
            trim_in_place(after);
            if (!after.empty()) {
                code = "NL-P1-ARRAY";
                message = "unsupported array qualifier.";
                return false;
            }
            string length_text = rest.substr(1, close - 1);
            trim_in_place(length_text);
            if (length_text.empty()) {
                code = "NL-P1-ARRAY";
                message = "variable-length or unbounded arrays are not supported by P1.";
                return false;
            }
            uint64_t length = 0;
            for (size_t i = 0; i < length_text.size(); ++i) {
                const char ch = length_text[i];
                if (ch < '0' || ch > '9') {
                    code = "NL-P1-ARRAY";
                    message = "variable-length arrays are not supported by P1.";
                    return false;
                }
                const auto digit = static_cast<uint64_t>(ch - '0');
                if (length > (0xFFFFFFFFFFFFFFFFULL - digit) / 10ULL) {
                    code = "NL-P1-ARRAY";
                    message = "array length is too large.";
                    return false;
                }
                length = length * 10ULL + digit;
            }
            if (length == 0) {
                code = "NL-P1-ARRAY";
                message = "array length must be positive.";
                return false;
            }
            nl_type element;
            string element_code;
            string element_message;
            if (!parse_type_impl(work, base, namespaces, context, depth + 1, element, element_code, element_message)) {
                code = element_code;
                message = element_message;
                return false;
            }
            if (element.kind_ != nl_type_kind::scalar || element.scalar_ == "bool" || element.signed_ ||
                element.floating_ || element.character_ || element.unsupported_ || element.is_const_) {
                code = "NL-P1-ARRAY";
                message = "arrays may only contain non-const allowed unsigned scalar elements.";
                return false;
            }
            out = nl_type();
            out.kind_ = nl_type_kind::array;
            out.element_ = element.scalar_;
            out.element_spelling_ = element.spelling_;
            out.length_ = length;
            out.is_const_ = array_const;
            out.spelling_ = text;
            return true;
        }
        return parse_base_impl(work, text, namespaces, context, depth, out, code, message);
    }
} // namespace


bool nl_frontend_work::parse_type_object(const json_value* type_object, const vector<string>& context_namespace,
                                         const nl_type_context context, nl_type& out, string& code, string& message) {
    if (type_object == nullptr || !type_object->is_object()) {
        code = "NL-P1-TYPE";
        message = "type information is missing.";
        return false;
    }
    string text;
    if (!nl_read_string(nl_member(*type_object, "qualType"), text) || text.empty()) {
        code = "NL-P1-TYPE";
        message = "type spelling is missing.";
        return false;
    }
    return parse_type_impl(*this, text, context_namespace, context, 0, out, code, message);
}

bool nl_frontend_work::parse_type_text(const string& text, const vector<string>& context_namespace,
                                       const nl_type_context context, nl_type& out, string& code, string& message) {
    return parse_type_impl(*this, text, context_namespace, context, 0, out, code, message);
}


namespace {
    const json_value* first_non_attr_child(const json_value& node) {
        const json_value* inner = nl_member(node, "inner");
        if (inner == nullptr || !inner->is_array()) {
            return nullptr;
        }
        const json_array array = inner->as_array();
        for (const json_value* child = array.begin(); child != array.end(); ++child) {
            string kind;
            if (nl_read_string(nl_member(*child, "kind"), kind) && !is_attr_kind(kind)) {
                return child;
            }
        }
        return nullptr;
    }

    bool read_u64_digits(const string& text, uint64_t& value) {
        if (text.empty()) {
            return false;
        }
        uint64_t result = 0;
        for (size_t i = 0; i < text.size(); ++i) {
            const char ch = text[i];
            if (ch < '0' || ch > '9') {
                return false;
            }
            const auto digit = static_cast<uint64_t>(ch - '0');
            if (result > (0xFFFFFFFFFFFFFFFFULL - digit) / 10ULL) {
                return false;
            }
            result = result * 10ULL + digit;
        }
        value = result;
        return true;
    }

    uint64_t max_scalar_value(const string& scalar_name) {
        if (scalar_name == "uint8") {
            return 0xFFULL;
        }
        if (scalar_name == "uint16") {
            return 0xFFFFULL;
        }
        if (scalar_name == "uint32") {
            return 0xFFFFFFFFULL;
        }
        return 0xFFFFFFFFFFFFFFFFULL;
    }

    bool extract_scalar_constant(const json_value& expression, const nl_type& target, string& value, string& code,
                                 string& message) {
        const json_value* current = &expression;
        for (int depth = 0; depth < 16; ++depth) {
            string kind;
            if (!nl_read_string(nl_member(*current, "kind"), kind)) {
                break;
            }
            if (kind == "ImplicitCastExpr" || kind == "ParenExpr" || kind == "ConstantExpr") {
                const json_value* child = first_non_attr_child(*current);
                if (child == nullptr) {
                    break;
                }
                current = child;
                continue;
            }
            break;
        }
        string kind;
        if (!nl_read_string(nl_member(*current, "kind"), kind)) {
            code = "NL-P1-STRUCT";
            message = "default initializer is not a supported compile-time constant.";
            return false;
        }
        if (target.kind_ != nl_type_kind::scalar || target.signed_ || target.floating_ || target.character_ ||
            target.unsupported_) {
            code = "NL-P1-STRUCT";
            message = "default initializer target is not an allowed scalar type.";
            return false;
        }
        if (kind == "CXXBoolLiteralExpr") {
            if (target.scalar_ != "bool") {
                code = "NL-P1-STRUCT";
                message = "bool literal initializer requires a bool field/constant.";
                return false;
            }
            bool state = false;
            if (!nl_read_bool(nl_member(*current, "value"), state)) {
                code = "NL-P1-STRUCT";
                message = "bool literal initializer is malformed.";
                return false;
            }
            value = state ? "true" : "false";
            return true;
        }
        if (kind == "IntegerLiteral") {
            if (target.scalar_ == "bool") {
                code = "NL-P1-STRUCT";
                message = "integer literal initializer requires an integer field/constant.";
                return false;
            }
            string text;
            if (!nl_read_string(nl_member(*current, "value"), text)) {
                code = "NL-P1-STRUCT";
                message = "integer literal initializer is malformed.";
                return false;
            }
            uint64_t numeric = 0;
            if (!read_u64_digits(text, numeric)) {
                code = "NL-P1-STRUCT";
                message = "integer literal initializer is out of range.";
                return false;
            }
            if (numeric > max_scalar_value(target.scalar_)) {
                code = "NL-P1-STRUCT";
                message = "integer literal initializer does not fit the declared scalar type.";
                return false;
            }
            value = to_string(numeric);
            return true;
        }
        code = "NL-P1-STRUCT";
        message = "default initializer is not a supported compile-time constant.";
        return false;
    }

    bool is_empty_init_list(const json_value& node) {
        string kind;
        if (!nl_read_string(nl_member(node, "kind"), kind) || kind != "InitListExpr") {
            return false;
        }
        const json_value* inner = nl_member(node, "inner");
        if (inner == nullptr || !inner->is_array()) {
            return true;
        }
        const json_array array = inner->as_array();
        for (const json_value* child = array.begin(); child != array.end(); ++child) {
            string child_kind;
            if (nl_read_string(nl_member(*child, "kind"), child_kind) && child_kind != "ImplicitValueInitExpr" &&
                child_kind != "CXXDefaultInitExpr") {
                return false;
            }
        }
        return true;
    }
} // namespace


const nl_struct_def* nl_frontend_work::find_used_struct(const string& qualified_name) const {
    for (const nl_struct_def& definition: used_structs_) {
        if (definition.qualified_name_ == qualified_name) {
            return &definition;
        }
    }
    return nullptr;
}

bool nl_frontend_work::ensure_struct(const string& qualified_name, string& code, string& message) {
    if (find_used_struct(qualified_name) != nullptr) {
        return true;
    }
    const nl_struct_index_entry* chosen = nullptr;
    uint32_t complete_count = 0;
    for (const nl_struct_index_entry& entry: structs_) {
        if (entry.qualified_name_ != qualified_name || entry.is_implicit_) {
            continue;
        }
        if (entry.is_complete_) {
            chosen = &entry;
            ++complete_count;
        }
    }
    if (chosen == nullptr) {
        code = "NL-P1-STRUCT";
        message = "struct definition is incomplete or missing: " + qualified_name;
        return false;
    }
    if (complete_count > 1) {
        code = "NL-P1-STRUCT";
        message = "struct definition is ambiguous: " + qualified_name;
        return false;
    }
    if (!chosen->is_struct_ || chosen->is_nested_ || chosen->is_template_ || chosen->is_implicit_) {
        code = "NL-P1-STRUCT";
        message = "only namespace-scope non-template struct definitions are supported by P1: " + qualified_name;
        return false;
    }
    const json_value* bases = nl_member(*chosen->node_, "bases");
    if (bases != nullptr && bases->is_array() && !bases->as_array().empty()) {
        code = "NL-P1-STRUCT";
        message = "struct base classes are not supported by P1: " + qualified_name;
        return false;
    }
    nl_struct_def definition;
    definition.name_ = chosen->name_;
    definition.qualified_name_ = chosen->qualified_name_;
    definition.namespace_ = chosen->namespace_;
    definition.source_file_ = chosen->file_;
    if (!span_from_node(*chosen->node_, chosen->file_, definition.span_)) {
        code = "NL-P1-STRUCT";
        message = "struct source span cannot be computed: " + qualified_name;
        return false;
    }
    const json_value* inner = nl_member(*chosen->node_, "inner");
    if (inner == nullptr || !inner->is_array()) {
        code = "NL-P1-STRUCT";
        message = "struct definition has no member list: " + qualified_name;
        return false;
    }
    const json_array members = inner->as_array();
    vector<string> field_names;
    for (const json_value* member = members.begin(); member != members.end(); ++member) {
        string kind;
        if (!nl_read_string(nl_member(*member, "kind"), kind)) {
            continue;
        }
        bool implicit = false;
        if (nl_read_bool(nl_member(*member, "isImplicit"), implicit) && implicit) {
            continue;
        }
        if (kind == "FieldDecl") {
            string field_name;
            if (!nl_read_string(nl_member(*member, "name"), field_name) || !is_valid_identifier(field_name)) {
                code = "NL-P1-STRUCT";
                message = "struct field name is missing or invalid: " + qualified_name;
                return false;
            }
            for (const string& existing: field_names) {
                if (existing == field_name) {
                    code = "NL-P1-STRUCT";
                    message = "duplicate struct field: " + field_name;
                    return false;
                }
            }
            field_names.push_back(field_name);
            const json_value* field_attrs = nl_member(*member, "inner");
            if (field_attrs != nullptr && field_attrs->is_array()) {
                const json_array field_children = field_attrs->as_array();
                for (const json_value* child = field_children.begin(); child != field_children.end(); ++child) {
                    string child_kind;
                    if (nl_read_string(nl_member(*child, "kind"), child_kind) && is_attr_kind(child_kind)) {
                        code = "NL-P1-STRUCT";
                        message = "struct field attributes are not supported by P1: " + field_name;
                        return false;
                    }
                }
            }
            string storage_class;
            if (nl_read_string(nl_member(*member, "storageClass"), storage_class) && !storage_class.empty()) {
                code = "NL-P1-STRUCT";
                message = "static or non-automatic struct fields are not supported by P1: " + field_name;
                return false;
            }
            bool bitfield = false;
            if (nl_read_bool(nl_member(*member, "isBitfield"), bitfield) && bitfield) {
                code = "NL-P1-STRUCT";
                message = "bit-fields are not supported by P1: " + field_name;
                return false;
            }
            if (nl_member(*member, "bitWidth") != nullptr) {
                code = "NL-P1-STRUCT";
                message = "bit-fields are not supported by P1: " + field_name;
                return false;
            }
            nl_struct_field field;
            field.name_ = field_name;
            string type_code;
            string type_message;
            if (!parse_type_object(nl_member(*member, "type"), definition.namespace_, nl_type_context::declaration,
                                   field.type_, type_code, type_message)) {
                if (type_code == "NL-P1-VOLATILE") {
                    code = type_code;
                    message = type_message;
                } else if (type_code == "NL-P1-POINTER" || type_code == "NL-P1-ARRAY") {
                    code = "NL-P1-STRUCT";
                    message = "struct field type is not allowed by P1: " + field_name;
                } else {
                    code = type_code;
                    message = type_message;
                }
                return false;
            }
            if (field.type_.is_const_) {
                code = "NL-P1-STRUCT";
                message = "const struct fields are not supported by P1: " + field_name;
                return false;
            }
            if (field.type_.kind_ != nl_type_kind::scalar && field.type_.kind_ != nl_type_kind::array) {
                code = "NL-P1-STRUCT";
                message = "struct field must be a scalar or one-dimensional array: " + field_name;
                return false;
            }
            if (field.type_.kind_ == nl_type_kind::scalar &&
                (field.type_.signed_ || field.type_.floating_ || field.type_.character_ || field.type_.unsupported_)) {
                code = "NL-P1-STRUCT";
                message = "struct field scalar type is not allowed by P1: " + field_name;
                return false;
            }
            if (field.type_.kind_ == nl_type_kind::array && field.type_.element_ == "bool") {
                code = "NL-P1-STRUCT";
                message = "arrays of bool are not supported by P1: " + field_name;
                return false;
            }
            bool has_initializer = false;
            if (!nl_read_bool(nl_member(*member, "hasInClassInitializer"), has_initializer) || !has_initializer) {
                code = "NL-P1-STRUCT";
                message = "every struct field requires a default member initializer: " + field_name;
                return false;
            }
            const json_value* initializer = first_non_attr_child(*member);
            if (initializer == nullptr) {
                code = "NL-P1-STRUCT";
                message = "every struct field requires a default member initializer: " + field_name;
                return false;
            }
            string initializer_kind;
            (void) nl_read_string(nl_member(*initializer, "kind"), initializer_kind);
            if (field.type_.kind_ == nl_type_kind::array) {
                if (initializer_kind != "InitListExpr" || !is_empty_init_list(*initializer)) {
                    code = "NL-P1-STRUCT";
                    message = "array struct fields require an empty {} default initializer: " + field_name;
                    return false;
                }
                field.initializer_.zero_ = true;
            } else {
                string value;
                string constant_code;
                string constant_message;
                if (!extract_scalar_constant(*initializer, field.type_, value, constant_code, constant_message)) {
                    code = "NL-P1-STRUCT";
                    message = "invalid struct field default initializer for " + field_name + ": " + constant_message;
                    return false;
                }
                field.initializer_.zero_ = false;
                field.initializer_.value_ = value;
            }
            if (!span_from_node(*member, chosen->file_, field.span_)) {
                code = "NL-P1-STRUCT";
                message = "struct field source span cannot be computed: " + field_name;
                return false;
            }
            definition.fields_.push_back(field);
        } else if (kind == "Attr" || is_attr_kind(kind)) {
            code = "NL-P1-STRUCT";
            message = "struct attributes are not supported by P1: " + qualified_name;
            return false;
        } else {
            code = "NL-P1-STRUCT";
            message = "unsupported struct member declaration: " + kind;
            return false;
        }
    }
    if (definition.fields_.empty()) {
        code = "NL-P1-STRUCT";
        message = "empty struct definitions are not supported by P1: " + qualified_name;
        return false;
    }
    used_structs_.push_back(definition);
    return true;
}

bool nl_frontend_work::ensure_constant(const nl_var_index_entry& entry, string& code, string& message) {
    for (const nl_constant& existing: used_constants_) {
        if (existing.qualified_name_ == entry.qualified_name_) {
            return true;
        }
    }
    if (!entry.is_constexpr_) {
        code = "NL-P1-STORAGE";
        message = "only namespace-scope constexpr scalars are supported by P1: " + entry.qualified_name_;
        return false;
    }
    if (entry.node_ == nullptr) {
        code = "NL-P1-STORAGE";
        message = "constant declaration AST is missing: " + entry.qualified_name_;
        return false;
    }
    nl_type type;
    string type_code;
    string type_message;
    if (!parse_type_object(nl_member(*entry.node_, "type"), entry.namespace_, nl_type_context::declaration, type,
                           type_code, type_message)) {
        code = type_code;
        message = type_message;
        return false;
    }
    if (type.kind_ != nl_type_kind::scalar || type.signed_ || type.floating_ || type.character_ || type.unsupported_) {
        code = "NL-P1-STORAGE";
        message = "namespace-scope constexpr constant must have an allowed scalar type: " + entry.qualified_name_;
        return false;
    }
    const json_value* initializer = first_non_attr_child(*entry.node_);
    if (initializer == nullptr) {
        code = "NL-P1-STORAGE";
        message = "constexpr constant has no initializer: " + entry.qualified_name_;
        return false;
    }
    string value;
    string constant_code;
    string constant_message;
    if (!extract_scalar_constant(*initializer, type, value, constant_code, constant_message)) {
        code = "NL-P1-STORAGE";
        message = "constexpr constant is not a supported compile-time literal: " + entry.qualified_name_;
        return false;
    }
    nl_constant constant;
    constant.name_ = entry.name_;
    constant.qualified_name_ = entry.qualified_name_;
    constant.namespace_ = entry.namespace_;
    constant.type_ = type;
    constant.is_constexpr_ = true;
    constant.value_ = value;
    constant.source_file_ = entry.file_;
    if (!span_from_node(*entry.node_, entry.file_, constant.span_)) {
        code = "NL-P1-STORAGE";
        message = "constant source span cannot be computed: " + entry.qualified_name_;
        return false;
    }
    used_constants_.push_back(constant);
    return true;
}


namespace {
    bool is_valid_qualified_name(const string& name) {
        string text = name;
        if (text.starts_with("::")) {
            text = text.substr(2);
        }
        if (text.empty()) {
            return false;
        }
        size_t begin = 0;
        while (begin <= text.size()) {
            const size_t end = text.find("::", begin);
            const string part = end == string::npos ? text.substr(begin) : text.substr(begin, end - begin);
            if (!is_valid_identifier(part)) {
                return false;
            }
            if (end == string::npos) {
                break;
            }
            begin = end + 2;
        }
        return true;
    }

    string normalize_qualified_name(const string& name) {
        if (name.starts_with("::")) {
            return name.substr(2);
        }
        return name;
    }

    bool forbidden_argument(const nl_profile_info& profile, const string& arg) {
        for (const string& forbidden: profile.forbidden_args_) {
            if (arg == forbidden) {
                return true;
            }
        }
        for (const string& prefix: profile.forbidden_prefixes_) {
            if (arg.starts_with(prefix)) {
                return true;
            }
        }
        return false;
    }

    bool safe_diagnostic_flag(const string& arg) {
        return arg == "-fcolor-diagnostics" || arg == "-fno-color-diagnostics" || arg == "-fno-diagnostics-color" ||
               arg == "-fno-caret-diagnostics" || arg == "-fno-diagnostics-show-option" ||
               arg.starts_with("-finput-charset=") || arg.starts_with("-fexec-charset=") ||
               arg.starts_with("-fdiagnostics-color=");
    }

    bool validate_and_build_flags(const nl_frontend_work& work, const vector<string>& user_args, vector<string>& flags,
                                  vector<string>& defines, string& code, string& message) {
        const nl_profile_info& profile = *work.profile_;
        flags.clear();
        for (const string& arg: profile.required_args_) {
            flags.push_back(arg);
        }
        defines.clear();
        size_t index = 0;
        while (index < user_args.size()) {
            const string& arg = user_args[index];
            if (forbidden_argument(profile, arg)) {
                code = "NL-TOOLCHAIN";
                message = "forbidden Clang argument: " + arg;
                return false;
            }
            if (arg.starts_with("-std=")) {
                const string expected = string("-std=") + profile.cxx_standard_;
                if (arg != expected) {
                    code = "NL-TOOLCHAIN";
                    message = "C++ standard mismatch: " + arg;
                    return false;
                }
                flags.push_back(arg);
                ++index;
                continue;
            }
            if (arg == "-std") {
                if (index + 1 >= user_args.size() || user_args[index + 1] != profile.cxx_standard_) {
                    code = "NL-TOOLCHAIN";
                    message = "C++ standard mismatch in -std argument.";
                    return false;
                }
                flags.push_back(arg);
                flags.push_back(user_args[index + 1]);
                index += 2;
                continue;
            }
            if (arg.starts_with("-target=") || arg.starts_with("--target=")) {
                const string value = arg.substr(arg.find('=') + 1);
                if (value != profile.target_triple_) {
                    code = "NL-TOOLCHAIN";
                    message = "target triple mismatch: " + arg;
                    return false;
                }
                flags.push_back(arg);
                ++index;
                continue;
            }
            if (arg == "-target") {
                if (index + 1 >= user_args.size() || user_args[index + 1] != profile.target_triple_) {
                    code = "NL-TOOLCHAIN";
                    message = "target triple mismatch in -target argument.";
                    return false;
                }
                flags.push_back(arg);
                flags.push_back(user_args[index + 1]);
                index += 2;
                continue;
            }
            if (arg == "-triple" || arg.starts_with("-triple=")) {
                code = "NL-TOOLCHAIN";
                message = "unsupported target argument: " + arg;
                return false;
            }
            if (arg.starts_with("-m")) {
                code = "NL-TOOLCHAIN";
                message = "target/ABI-changing Clang argument is forbidden: " + arg;
                return false;
            }
            if (arg.starts_with("-Xclang")) {
                code = "NL-TOOLCHAIN";
                message = "internal Clang argument is forbidden: " + arg;
                return false;
            }
            if (arg.starts_with("-f")) {
                if (!safe_diagnostic_flag(arg)) {
                    code = "NL-TOOLCHAIN";
                    message = "unsupported -f Clang argument: " + arg;
                    return false;
                }
                flags.push_back(arg);
                ++index;
                continue;
            }
            if (arg == "-I" || arg == "-isystem" || arg == "-iquote" || arg == "-idirafter" || arg == "-D" ||
                arg == "-U") {
                if (index + 1 >= user_args.size()) {
                    code = "NL-TOOLCHAIN";
                    message = "Clang argument requires a value: " + arg;
                    return false;
                }
                flags.push_back(arg);
                flags.push_back(user_args[index + 1]);
                if (arg == "-D") {
                    defines.push_back(user_args[index + 1]);
                }
                index += 2;
                continue;
            }
            if (arg.starts_with("-I") || arg.starts_with("-D") || arg.starts_with("-U")) {
                flags.push_back(arg);
                if (arg.starts_with("-D") && arg.size() > 2) {
                    defines.push_back(arg.substr(2));
                }
                ++index;
                continue;
            }
            if (arg.starts_with("-O") || arg.starts_with("-g") || arg.starts_with("-W") || arg == "-w" ||
                arg == "-pthread") {
                if (arg == "-Ofast") {
                    code = "NL-TOOLCHAIN";
                    message = "forbidden optimization flag: " + arg;
                    return false;
                }
                flags.push_back(arg);
                ++index;
                continue;
            }
            code = "NL-TOOLCHAIN";
            message = "unsupported Clang argument: " + arg;
            return false;
        }
        path include_dir = work.root_ / "include";
        if (include_dir.is_directory()) {
            flags.push_back("-Iinclude");
        }
        path source_dir = work.root_ / "src";
        if (source_dir.is_directory()) {
            flags.push_back("-Isrc");
        }
        sort(defines.begin(), defines.end());
        return true;
    }

    bool run_process(const path& root, const string& executable, const vector<string>& args, string& stdout_output,
                     string& stderr_output, int& exit_code, string& error_message) {
        try {
            process child;
            child.set_capture_stdout(true).set_capture_stderr(true).set_work_dir(root);
            child.start(executable, args);
            const int result = child.wait(milliseconds{60000});
            if (result == -1) {
                child.terminate();
                error_message = "external process timed out.";
                exit_code = -1;
                return false;
            }
            stdout_output = child.stdout_output();
            stderr_output = child.stderr_output();
            exit_code = child.exit_code();
            return true;
        } catch (const exception& error) {
            error_message = error.what();
            exit_code = -1;
            return false;
        }
    }

    bool read_clang_version(const string& text, string& version) {
        const size_t marker = text.find("clang version ");
        if (marker == string::npos) {
            return false;
        }
        size_t begin = marker + 14;
        size_t end = begin;
        while (end < text.size() && text[end] != ' ' && text[end] != '\t' && text[end] != '\n' && text[end] != '\r' &&
               text[end] != '(') {
            ++end;
        }
        if (end == begin) {
            return false;
        }
        version = text.substr(begin, end - begin);
        return !version.empty();
    }

    string resolve_clang_executable(const path& root, const string& clang_path) {
        if (clang_path.empty()) {
            return "clang++";
        }
        path candidate(clang_path);
        if (candidate.is_absolute()) {
            return candidate.lexically_normal().str();
        }
        if (clang_path.find('/') != string::npos || clang_path.find('\\') != string::npos) {
            return (root / candidate).lexically_normal().str();
        }
        return clang_path;
    }

    bool parse_dependency_output(const string& text, nl_frontend_work& work, vector<string>& files) {
        size_t start = text.find("nexuslift:");
        if (start == string::npos) {
            start = text.find(':');
            if (start == string::npos) {
                return false;
            }
            ++start;
        } else {
            start += 10;
        }
        string token;
        for (size_t i = start; i <= text.size(); ++i) {
            const char ch = i < text.size() ? text[i] : ' ';
            if (ch == '\\') {
                if (i + 1 >= text.size()) {
                    break;
                }
                const char next = text[i + 1];
                if (next == '\n') {
                    ++i;
                    continue;
                }
                if (next == '\r') {
                    ++i;
                    if (i + 1 < text.size() && text[i + 1] == '\n') {
                        ++i;
                    }
                    continue;
                }
                token += next;
                ++i;
                continue;
            }
            if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\0') {
                if (!token.empty()) {
                    path absolute;
                    if (nl_resolve_root_path(work.root_, token, absolute)) {
                        string relative;
                        if (nl_to_repo_relative(work.root_, absolute, relative)) {
                            bool seen = false;
                            for (const string& existing: files) {
                                if (existing == relative) {
                                    seen = true;
                                    break;
                                }
                            }
                            if (!seen) {
                                files.push_back(relative);
                            }
                            if (work.ensure_file(relative) == nullptr) {
                                return false;
                            }
                        }
                    }
                    token.clear();
                }
                continue;
            }
            token += ch;
        }
        return true;
    }

    const nl_function_index_entry* find_function_by_id(const nl_frontend_work& work, const string& id) {
        for (const nl_function_index_entry& entry: work.functions_) {
            if (entry.id_ == id) {
                return &entry;
            }
        }
        return nullptr;
    }

    bool find_function_definition(const nl_frontend_work& work, const string& qualified_name,
                                  const nl_function_index_entry*& definition, string& code, string& message) {
        definition = nullptr;
        vector<string> signatures;
        vector<const nl_function_index_entry*> matching;
        for (const nl_function_index_entry& entry: work.functions_) {
            if (entry.qualified_name_ != qualified_name || entry.is_implicit_) {
                continue;
            }
            matching.push_back(&entry);
            bool seen = false;
            for (const string& signature: signatures) {
                if (signature == entry.mangled_name_) {
                    seen = true;
                    break;
                }
            }
            if (!seen) {
                signatures.push_back(entry.mangled_name_);
            }
        }
        if (matching.empty()) {
            code = "NL-P1-FUNCTION";
            message = "function is not a P1 free function definition in the translation unit: " + qualified_name;
            return false;
        }
        if (signatures.size() > 1) {
            code = "NL-P1-FUNCTION";
            message = "overloaded functions are not supported by P1: " + qualified_name;
            return false;
        }
        uint32_t definitions = 0;
        for (const nl_function_index_entry* entry: matching) {
            if (entry->has_body_) {
                definition = entry;
                ++definitions;
            }
        }
        if (definitions == 0) {
            code = "NL-P1-FUNCTION";
            message = "function has no complete definition in the translation unit: " + qualified_name;
            return false;
        }
        if (definitions > 1) {
            code = "NL-P1-FUNCTION";
            message = "multiple definitions of function are not supported by P1: " + qualified_name;
            return false;
        }
        if (definition->is_template_) {
            code = "NL-P1-FUNCTION";
            message = "function templates are not supported by P1: " + qualified_name;
            return false;
        }
        if (definition->is_extern_c_) {
            code = "NL-P1-FUNCTION";
            message = "extern \"C\" functions are not supported by P1: " + qualified_name;
            return false;
        }
        return true;
    }

    void finish_frontend(nl_frontend_work& work, nl_frontend_output& result, nl_frontend_output& output) {
        result.structs_ = move(work.used_structs_);
        result.constants_ = move(work.used_constants_);
        sort(result.structs_.begin(), result.structs_.end(), [](const nl_struct_def& left, const nl_struct_def& right) {
            return left.qualified_name_ < right.qualified_name_;
        });
        sort(result.constants_.begin(), result.constants_.end(), [](const nl_constant& left, const nl_constant& right) {
            return left.qualified_name_ < right.qualified_name_;
        });
        result.source_files_.clear();
        for (const nl_file_entry& file_entry: work.files_) {
            nl_source_file source;
            source.path_ = file_entry.path_;
            source.sha256_ = file_entry.sha256_;
            result.source_files_.push_back(source);
        }
        sort(result.source_files_.begin(), result.source_files_.end(),
             [](const nl_source_file& left, const nl_source_file& right) { return left.path_ < right.path_; });
        output = move(result);
    }

    bool has_error_diagnostic(const vector<nl_diagnostic>& diagnostics) {
        for (const nl_diagnostic& diagnostic: diagnostics) {
            if (diagnostic.severity_ == "error") {
                return true;
            }
        }
        return false;
    }
} // namespace


void nl_run_frontend(const path& root, const nl_profile_info& profile, const string& tu_path, const string& function,
                     const string& compile_args_path, const string& clang_path, nl_frontend_output& output) {
    nl_frontend_output result;
    nl_frontend_work work;
    work.root_ = root;
    work.profile_ = &profile;
    work.output_ = &result;
    const string entry_name = normalize_qualified_name(function);
    result.entry_function_ = entry_name;
    if (!is_valid_qualified_name(entry_name)) {
        nl_add_diagnostic(result.diagnostics_, "NL-INPUT", "error", "function name is not a valid qualified name.");
        result.fatal_exit_ = 2;
        finish_frontend(work, result, output);
        return;
    }
    path tu_absolute;
    if (!nl_resolve_root_path(root, tu_path, tu_absolute)) {
        nl_add_diagnostic(result.diagnostics_, "NL-INPUT", "error",
                          "translation unit must be inside the repository root.");
        result.fatal_exit_ = 2;
        finish_frontend(work, result, output);
        return;
    }
    string tu_relative;
    if (!nl_to_repo_relative(root, tu_absolute, tu_relative)) {
        nl_add_diagnostic(result.diagnostics_, "NL-INPUT", "error",
                          "translation unit path is not repository-relative.");
        result.fatal_exit_ = 2;
        finish_frontend(work, result, output);
        return;
    }
    result.translation_unit_ = tu_relative;
    if (work.ensure_file(tu_relative) == nullptr) {
        nl_add_diagnostic(result.diagnostics_, "NL-INPUT", "error", "translation unit cannot be read.");
        result.fatal_exit_ = 2;
        finish_frontend(work, result, output);
        return;
    }
    result.translation_unit_file_.path_ = tu_relative;
    result.translation_unit_file_.sha256_ = work.find_file(tu_relative)->sha256_;
    vector<string> user_args;
    int compile_args_exit = 0;
    if (!nl_load_compile_args(root, compile_args_path, user_args, result.diagnostics_, compile_args_exit)) {
        result.fatal_exit_ = compile_args_exit;
        finish_frontend(work, result, output);
        return;
    }
    vector<string> flags;
    vector<string> defines;
    string flag_code;
    string flag_message;
    if (!validate_and_build_flags(work, user_args, flags, defines, flag_code, flag_message)) {
        nl_add_diagnostic(result.diagnostics_, flag_code.data(), "error", flag_message, entry_name);
        result.fatal_exit_ = flag_code == "NL-TOOLCHAIN" ? 3 : 2;
        finish_frontend(work, result, output);
        return;
    }
    result.compile_.target_triple_ = profile.target_triple_;
    result.compile_.cxx_standard_ = profile.cxx_standard_;
    result.compile_.flags_ = flags;
    result.compile_.defines_ = defines;
    const string clang_executable = resolve_clang_executable(root, clang_path);
    string version_stdout;
    string version_stderr;
    string process_error;
    int process_exit = 0;
    vector<string> version_args;
    version_args.push_back("--version");
    if (!run_process(root, clang_executable, version_args, version_stdout, version_stderr, process_exit,
                     process_error)) {
        nl_add_diagnostic(result.diagnostics_, "NL-TOOLCHAIN", "error",
                          "Clang executable cannot be started: " + process_error, entry_name);
        result.fatal_exit_ = 3;
        finish_frontend(work, result, output);
        return;
    }
    string actual_version;
    if (process_exit != 0 || !read_clang_version(version_stdout, actual_version)) {
        nl_add_diagnostic(result.diagnostics_, "NL-TOOLCHAIN", "error",
                          "Clang version output is missing or unrecognized.", entry_name);
        result.fatal_exit_ = 3;
        finish_frontend(work, result, output);
        return;
    }
    if (actual_version != profile.clang_version_) {
        nl_add_diagnostic(result.diagnostics_, "NL-TOOLCHAIN", "error",
                          "Clang version mismatch: expected " + profile.clang_version_ + ", got " + actual_version,
                          entry_name);
        result.fatal_exit_ = 3;
        finish_frontend(work, result, output);
        return;
    }
    result.compile_.clang_version_ = actual_version;
    vector<string> dependency_args = flags;
    dependency_args.push_back("-M");
    dependency_args.push_back("-MT");
    dependency_args.push_back("nexuslift");
    dependency_args.push_back(tu_relative);
    string dependency_stdout;
    string dependency_stderr;
    if (!run_process(root, clang_executable, dependency_args, dependency_stdout, dependency_stderr, process_exit,
                     process_error)) {
        nl_add_diagnostic(result.diagnostics_, "NL-TOOLCHAIN", "error",
                          "Clang dependency scan could not be started: " + process_error, entry_name);
        result.fatal_exit_ = 3;
        finish_frontend(work, result, output);
        return;
    }
    if (process_exit != 0) {
        nl_add_diagnostic(result.diagnostics_, "NL-INPUT", "error", "Clang failed to preprocess the translation unit.",
                          entry_name);
        result.fatal_exit_ = 2;
        finish_frontend(work, result, output);
        return;
    }
    vector<string> dependency_files;
    if (!parse_dependency_output(dependency_stdout, work, dependency_files)) {
        nl_add_diagnostic(result.diagnostics_, "NL-INPUT", "error",
                          "Clang dependency output is malformed or contains an unreadable project file.", entry_name);
        result.fatal_exit_ = 2;
        finish_frontend(work, result, output);
        return;
    }
    result.has_source_ = true;
    vector<string> ast_args = flags;
    ast_args.push_back("-fsyntax-only");
    ast_args.push_back("-Xclang");
    ast_args.push_back("-ast-dump=json");
    ast_args.push_back(tu_relative);
    string ast_stdout;
    string ast_stderr;
    if (!run_process(root, clang_executable, ast_args, ast_stdout, ast_stderr, process_exit, process_error)) {
        nl_add_diagnostic(result.diagnostics_, "NL-TOOLCHAIN", "error",
                          "Clang AST dump could not be started: " + process_error, entry_name);
        result.fatal_exit_ = 3;
        finish_frontend(work, result, output);
        return;
    }
    if (process_exit != 0) {
        nl_add_diagnostic(result.diagnostics_, "NL-INPUT", "error", "Clang failed to produce the translation unit AST.",
                          entry_name);
        result.fatal_exit_ = 2;
        finish_frontend(work, result, output);
        return;
    }
    json_document ast_document;
    try {
        json_parser parser((string(ast_stdout)));
        ast_document = parser.parse();
    } catch (const exception&) {
        nl_add_diagnostic(result.diagnostics_, "NL-INTERNAL", "error",
                          "Clang AST JSON cannot be parsed by the NexusLift front end.", entry_name);
        result.fatal_exit_ = 4;
        finish_frontend(work, result, output);
        return;
    }
    if (!ast_document.root().is_object()) {
        nl_add_diagnostic(result.diagnostics_, "NL-INTERNAL", "error", "Clang AST JSON root is not an object.",
                          entry_name);
        result.fatal_exit_ = 4;
        finish_frontend(work, result, output);
        return;
    }
    nl_scanner scanner(work);
    scanner.run(ast_document.root());
    const nl_function_index_entry* entry = nullptr;
    string function_code;
    string function_message;
    if (!find_function_definition(work, entry_name, entry, function_code, function_message)) {
        nl_add_diagnostic(result.diagnostics_, function_code.data(), "error", function_message, entry_name);
        result.p1_accepted_ = false;
        result.fatal_exit_ = 0;
        finish_frontend(work, result, output);
        return;
    }
    result.entry_source_file_ = entry->file_;
    const nl_file_entry* entry_file = work.find_file(entry->file_);
    if (entry_file != nullptr) {
        result.entry_source_sha256_ = entry_file->sha256_;
    }
    const bool analyzed = nl_analyze_program(work, *entry, entry_name);
    result.p1_accepted_ = analyzed && !has_error_diagnostic(result.diagnostics_);
    result.fatal_exit_ = 0;
    finish_frontend(work, result, output);
}


namespace {
    bool get_function_parameter_types(nl_frontend_work& work, const nl_function_index_entry& function,
                                      vector<nl_type>& types, string& code, string& message) {
        types.clear();
        const nl_function_children children = collect_function_children(*function.node_);
        for (const json_value* parameter: children.parameters_) {
            nl_type type;
            if (!work.parse_type_object(nl_member(*parameter, "type"), function.namespace_,
                                        nl_type_context::declaration, type, code, message)) {
                return false;
            }
            types.push_back(type);
        }
        return true;
    }

    enum class nl_expr_use : uint8_t {
        read,      ///< 读取
        write,     ///< 写入
        read_write ///< 读改写
    };

    struct nl_function_builder {
        nl_frontend_work& work_;
        vector<nl_diagnostic>& diagnostics_;
        const nl_function_index_entry& entry_;
        nl_function* function_ = nullptr;
        vector<vector<string>> scopes_;
        uint32_t local_counter_ = 0;

        nl_function_builder(nl_frontend_work& work, vector<nl_diagnostic>& diagnostics,
                            const nl_function_index_entry& entry);

        bool build(unique_ptr<nl_function>& out);
        void add_error(const char* code, const string& message, const json_value* node = nullptr,
                       const string& rule = string(), const string& loop_id = string());
        bool span_of(const json_value& node, nl_source_span& out) const;
        nl_expr* new_expr(nl_expr_kind kind, const json_value& node);
        nl_stmt* new_stmt(nl_stmt_kind kind, const json_value& node);
        NEFORCE_NODISCARD bool name_in_use(const string& name) const;
        bool add_local_declaration(nl_local_decl& declaration);
        bool parse_parameters();
        bool parse_function_type(const string& type_text, nl_type& return_type, bool& is_noexcept);
        bool parse_attributes(const json_value& node, const bool function_attributes, vector<string>& attrs);
        bool parse_local_initializer(const json_value& var_decl, const nl_type& type, nl_initializer& initializer);
        bool parse_var_decl(const json_value& node, nl_local_decl& declaration);
        nl_stmt* parse_block(const json_value& node);
        nl_stmt* parse_statement(const json_value& node);
        nl_stmt* parse_decl_stmt(const json_value& node);
        nl_stmt* parse_if(const json_value& node);
        nl_stmt* parse_for(const json_value& node);
        nl_stmt* parse_while(const json_value& node);
        nl_stmt* parse_do(const json_value& node);
        nl_stmt* parse_return(const json_value& node);
        nl_stmt* parse_expr_statement(const json_value& node);
        bool parse_assignment(const json_value& node, nl_stmt*& out);
        bool parse_inc_dec(const json_value& node, nl_stmt*& out);
        nl_expr* parse_expr(const json_value& node, nl_expr_use use, bool allow_call);
        nl_expr* parse_literal(const json_value& node);
        nl_expr* parse_name(const json_value& node);
        nl_expr* parse_member(const json_value& node, bool allow_call);
        nl_expr* parse_subscript(const json_value& node, nl_expr_use use, bool allow_call);
        nl_expr* parse_unary(const json_value& node, bool allow_call);
        nl_expr* parse_binary(const json_value& node, bool allow_call);
        nl_expr* parse_cast(const json_value& node);
        nl_expr* parse_call(const json_value& node);
        nl_expr* parse_conditional(const json_value& node);
        bool parse_condition(const json_value& node, nl_expr*& out);
        bool parse_typed_operand(const json_value& node, bool allow_bool, nl_expr*& out, nl_type& type);
        bool validate_operand_conversion(const json_value& node, bool allow_bool, nl_type& type);
        bool parse_bool_operand(const json_value& node, nl_expr*& out);
        bool parse_shift_literal(const json_value& node, uint64_t& value);
        bool validate_assignment_target(const nl_expr& target, bool compound, const json_value* node);
        void create_loop_fact(nl_stmt* statement);
        NEFORCE_NODISCARD const nl_parameter* find_parameter_by_id(const string& id) const;
        NEFORCE_NODISCARD const nl_parameter* find_pointer_parameter(const string& name) const;
        NEFORCE_NODISCARD const nl_local_fact* find_local_by_id(const string& id) const;
        void record_pointer_access(const string& name, nl_expr_use use);
    };

    void add_unique_name(vector<string>& values, const string& value) {
        for (const string& existing: values) {
            if (existing == value) {
                return;
            }
        }
        values.push_back(value);
    }

    vector<const json_value*> non_attr_children(const json_value& node) {
        vector<const json_value*> children;
        const json_value* inner = nl_member(node, "inner");
        if (inner == nullptr || !inner->is_array()) {
            return children;
        }
        const json_array array = inner->as_array();
        for (const json_value* child = array.begin(); child != array.end(); ++child) {
            string kind;
            if (nl_read_string(nl_member(*child, "kind"), kind) && !is_attr_kind(kind)) {
                children.push_back(child);
            }
        }
        return children;
    }

    bool has_preprocessor_directive(const nl_frontend_work& work, const string& file, const nl_source_span& span) {
        const nl_file_entry* entry = work.find_file(file);
        if (entry == nullptr || span.begin_line_ == 0 || span.end_line_ == 0 ||
            span.begin_line_ > entry->lines_.size()) {
            return false;
        }
        uint64_t end_line = span.end_line_;
        end_line = min<uint64_t>(end_line, entry->lines_.size());
        for (uint64_t line = span.begin_line_; line <= end_line; ++line) {
            const size_t begin = entry->lines_[static_cast<size_t>(line - 1)];
            const size_t end =
                    line < entry->lines_.size() ? entry->lines_[static_cast<size_t>(line)] : entry->content_.size();
            size_t index = begin;
            while (index < end && (entry->content_[index] == ' ' || entry->content_[index] == '\t')) {
                ++index;
            }
            if (index < end && entry->content_[index] == '#') {
                return true;
            }
        }
        return false;
    }

    const json_value* find_callee_reference(const json_value& node) {
        string kind;
        if (nl_read_string(nl_member(node, "kind"), kind)) {
            if (kind == "DeclRefExpr") {
                const json_value* referenced = nl_member(node, "referencedDecl");
                string referenced_kind;
                if (referenced != nullptr && nl_read_string(nl_member(*referenced, "kind"), referenced_kind) &&
                    referenced_kind == "FunctionDecl") {
                    return &node;
                }
                return nullptr;
            }
            if (kind != "ImplicitCastExpr" && kind != "ParenExpr" && kind != "ConstantExpr" &&
                kind != "ExprWithCleanups" && kind != "MaterializeTemporaryExpr") {
                return nullptr;
            }
        }
        const vector<const json_value*> children = non_attr_children(node);
        for (const json_value* child: children) {
            const json_value* found = find_callee_reference(*child);
            if (found != nullptr) {
                return found;
            }
        }
        return nullptr;
    }

    const json_value* find_direct_decl_reference(const json_value& node) {
        string kind;
        if (!nl_read_string(nl_member(node, "kind"), kind)) {
            return nullptr;
        }
        if (kind == "DeclRefExpr") {
            return &node;
        }
        if (kind == "ImplicitCastExpr" || kind == "ParenExpr" || kind == "ConstantExpr" || kind == "ExprWithCleanups" ||
            kind == "MaterializeTemporaryExpr") {
            const vector<const json_value*> children = non_attr_children(node);
            for (const json_value* child: children) {
                const json_value* found = find_direct_decl_reference(*child);
                if (found != nullptr) {
                    return found;
                }
            }
        }
        return nullptr;
    }
} // namespace


nl_function_builder::nl_function_builder(nl_frontend_work& work, vector<nl_diagnostic>& diagnostics,
                                         const nl_function_index_entry& entry) :
work_(work),
diagnostics_(diagnostics),
entry_(entry) {}

nl_expr* nl_function_builder::new_expr(const nl_expr_kind kind, const json_value& node) {
    unique_ptr<nl_expr> value = make_unique<nl_expr>();
    value->kind_ = kind;
    if (function_ != nullptr) {
        span_of(node, value->span_);
    }
    nl_expr* raw = value.get();
    // NOLINTNEXTLINE(clang-analyzer-core.CallAndMessage)
    function_->expr_pool_.push_back(move(value));
    return raw;
}

nl_stmt* nl_function_builder::new_stmt(const nl_stmt_kind kind, const json_value& node) {
    unique_ptr<nl_stmt> value = make_unique<nl_stmt>();
    value->kind_ = kind;
    if (function_ != nullptr) {
        span_of(node, value->span_);
    }
    nl_stmt* raw = value.get();
    // NOLINTNEXTLINE(clang-analyzer-core.CallAndMessage)
    function_->stmt_pool_.push_back(move(value));
    return raw;
}

bool nl_function_builder::span_of(const json_value& node, nl_source_span& out) const {
    return work_.span_from_node(node, function_->source_file_, out);
}

void nl_function_builder::add_error(const char* code, const string& message, const json_value* node, const string& rule,
                                    const string& loop_id) {
    nl_source_span span;
    const nl_source_span* span_ptr = nullptr;
    if (node != nullptr && function_ != nullptr && span_of(*node, span)) {
        span_ptr = &span;
    }
    nl_add_diagnostic(diagnostics_, code, "error", message,
                      function_ != nullptr ? function_->qualified_name_ : entry_.qualified_name_, rule, span_ptr,
                      loop_id);
}

bool nl_function_builder::name_in_use(const string& name) const {
    for (const nl_parameter& parameter: function_->parameters_) {
        if (parameter.name_ == name) {
            return true;
        }
    }
    for (const nl_local_fact& local: function_->locals_) {
        if (local.name_ == name) {
            return true;
        }
    }
    return false;
}

bool nl_function_builder::add_local_declaration(nl_local_decl& declaration) {
    if (declaration.name_.empty() || name_in_use(declaration.name_)) {
        add_error("NL-P1-STATEMENT", "local declaration shadows or redeclares a name in the same function.", nullptr);
        return false;
    }
    declaration.id_ = string("l") + to_string(static_cast<uint64_t>(local_counter_++));
    nl_local_fact fact;
    fact.id_ = declaration.id_;
    fact.name_ = declaration.name_;
    fact.clang_id_ = declaration.clang_id_;
    fact.type_ = declaration.type_;
    function_->locals_.push_back(fact);
    if (scopes_.empty()) {
        scopes_.push_back(vector<string>());
    }
    scopes_[scopes_.size() - 1].push_back(declaration.name_);
    return true;
}

bool nl_function_builder::parse_attributes(const json_value& node, const bool function_attributes,
                                           vector<string>& attrs) {
    bool ok = true;
    const vector<const json_value*> children = non_attr_children(node);
    const json_value* inner = nl_member(node, "inner");
    if (inner == nullptr || !inner->is_array()) {
        return true;
    }
    const json_array array = inner->as_array();
    for (const json_value* child = array.begin(); child != array.end(); ++child) {
        string kind;
        if (!nl_read_string(nl_member(*child, "kind"), kind) || !is_attr_kind(kind)) {
            continue;
        }
        const string name = attr_name(kind);
        if (name.empty() || (!function_attributes && name != "maybe_unused")) {
            add_error("NL-P1-ATTRIBUTE", "unsupported P1 attribute: " + kind, child);
            ok = false;
            continue;
        }
        add_unique_name(attrs, name);
    }
    (void) children;
    return ok;
}

bool nl_function_builder::parse_function_type(const string& type_text, nl_type& return_type, bool& is_noexcept) {
    if (type_text.find("...") != string::npos) {
        add_error("NL-P1-FUNCTION", "variadic functions are not supported by P1.", entry_.node_);
        return false;
    }
    if (type_text.find("(*") != string::npos) {
        add_error("NL-P1-FUNCTION", "function pointer types are not supported by P1.", entry_.node_);
        return false;
    }
    const size_t open = type_text.find('(');
    if (open == string::npos) {
        add_error("NL-P1-FUNCTION", "function type has no parameter list.", entry_.node_);
        return false;
    }
    size_t depth = 0;
    size_t close = string::npos;
    for (size_t i = open; i < type_text.size(); ++i) {
        if (type_text[i] == '(') {
            ++depth;
        } else if (type_text[i] == ')') {
            if (depth == 0) {
                break;
            }
            --depth;
            if (depth == 0) {
                close = i;
                break;
            }
        }
    }
    if (close == string::npos) {
        add_error("NL-P1-FUNCTION", "function type has no closing parameter list.", entry_.node_);
        return false;
    }
    const string return_text = nl_trim(type_text.substr(0, open));
    string suffix = nl_trim(type_text.substr(close + 1));
    string compact_suffix;
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (suffix[i] != ' ' && suffix[i] != '\t') {
            compact_suffix += suffix[i];
        }
    }
    if (compact_suffix != "noexcept" && compact_suffix != "noexcept(true)") {
        add_error("NL-P1-FUNCTION", "only noexcept or noexcept(true) functions are supported by P1.", entry_.node_);
        return false;
    }
    is_noexcept = true;
    string code;
    string message;
    if (!work_.parse_type_text(return_text, entry_.namespace_, nl_type_context::declaration, return_type, code,
                               message)) {
        add_error(code.data(), message, entry_.node_);
        return false;
    }
    if (return_type.kind_ == nl_type_kind::pointer || return_type.kind_ == nl_type_kind::array) {
        add_error("NL-P1-FUNCTION", "pointer and array return types are not supported by P1.", entry_.node_);
        return false;
    }
    if (return_type.kind_ == nl_type_kind::struct_ && return_type.is_const_) {
        add_error("NL-P1-STRUCT", "const struct return types are not supported by P1.", entry_.node_);
        return false;
    }
    if (return_type.kind_ == nl_type_kind::scalar &&
        (return_type.signed_ || return_type.floating_ || return_type.character_ || return_type.unsupported_)) {
        add_error("NL-P1-TYPE", "return type is not an allowed unsigned scalar type.", entry_.node_);
        return false;
    }
    return true;
}

const nl_parameter* nl_function_builder::find_parameter_by_id(const string& id) const {
    for (const nl_parameter& parameter: function_->parameters_) {
        if (parameter.clang_id_ == id) {
            return &parameter;
        }
    }
    return nullptr;
}

const nl_parameter* nl_function_builder::find_pointer_parameter(const string& name) const {
    for (const nl_parameter& parameter: function_->parameters_) {
        if (parameter.name_ == name && parameter.type_.kind_ == nl_type_kind::pointer) {
            return &parameter;
        }
    }
    return nullptr;
}

const nl_local_fact* nl_function_builder::find_local_by_id(const string& id) const {
    for (const nl_local_fact& local: function_->locals_) {
        if (local.clang_id_ == id) {
            return &local;
        }
    }
    return nullptr;
}

void nl_function_builder::record_pointer_access(const string& name, const nl_expr_use use) {
    for (nl_pointer_access& access: function_->pointer_accesses_) {
        if (access.name_ != name) {
            continue;
        }
        if (use == nl_expr_use::read || use == nl_expr_use::read_write) {
            access.read_ = true;
        }
        if (use == nl_expr_use::write || use == nl_expr_use::read_write) {
            access.write_ = true;
        }
        return;
    }
}

bool nl_function_builder::parse_parameters() {
    bool ok = true;
    const nl_function_children children = collect_function_children(*entry_.node_);
    for (const json_value* parameter_node: children.parameters_) {
        string name;
        if (!nl_read_string(nl_member(*parameter_node, "name"), name) || !is_valid_identifier(name)) {
            add_error("NL-P1-FUNCTION", "parameter name is missing or invalid.", parameter_node);
            ok = false;
            continue;
        }
        for (const nl_parameter& existing: function_->parameters_) {
            if (existing.name_ == name) {
                add_error("NL-P1-FUNCTION", "duplicate parameter name: " + name, parameter_node);
                ok = false;
            }
        }
        if (function_has_default_argument(*parameter_node)) {
            add_error("NL-P1-FUNCTION", "default arguments are not supported by P1.", parameter_node);
            ok = false;
        }
        nl_parameter parameter;
        parameter.name_ = name;
        parameter.clang_id_.clear();
        (void) nl_read_string(nl_member(*parameter_node, "id"), parameter.clang_id_);
        parameter.id_ = string("p") + to_string(static_cast<uint64_t>(function_->parameters_.size()));
        parameter.attributes_.clear();
        if (!parse_attributes(*parameter_node, false, parameter.attributes_)) {
            ok = false;
        }
        string type_code;
        string type_message;
        if (!work_.parse_type_object(nl_member(*parameter_node, "type"), entry_.namespace_,
                                     nl_type_context::declaration, parameter.type_, type_code, type_message)) {
            add_error(type_code.data(), type_message, parameter_node);
            ok = false;
            continue;
        }
        const nl_type& type = parameter.type_;
        if (type.kind_ == nl_type_kind::pointer) {
            if (type.is_const_) {
                add_error("NL-P1-POINTER", "top-level const pointer parameters are not supported by P1.",
                          parameter_node);
                ok = false;
            }
            parameter.is_const_ = false;
        } else if (type.kind_ == nl_type_kind::scalar) {
            parameter.is_const_ = type.is_const_;
        } else if (type.kind_ == nl_type_kind::struct_) {
            if (type.is_const_) {
                add_error("NL-P1-STRUCT", "const struct parameters are not supported by P1.", parameter_node);
                ok = false;
            }
            parameter.is_const_ = false;
        } else {
            add_error("NL-P1-FUNCTION", "parameter type is not supported by P1.", parameter_node);
            ok = false;
            continue;
        }
        if (type.kind_ == nl_type_kind::scalar &&
            (type.signed_ || type.floating_ || type.character_ || type.unsupported_)) {
            add_error("NL-P1-TYPE", "parameter type is not an allowed unsigned scalar type.", parameter_node);
            ok = false;
        }
        if (!span_of(*parameter_node, parameter.span_)) {
            add_error("NL-P1-FUNCTION", "parameter source span cannot be computed.", parameter_node);
            ok = false;
        }
        if (type.kind_ == nl_type_kind::pointer) {
            nl_pointer_access access;
            access.name_ = name;
            function_->pointer_accesses_.push_back(access);
        }
        function_->parameters_.push_back(parameter);
    }
    return ok;
}


bool nl_function_builder::build(unique_ptr<nl_function>& out) {
    unique_ptr<nl_function> model = make_unique<nl_function>();
    function_ = model.get();
    function_->qualified_name_ = entry_.qualified_name_;
    function_->name_ = entry_.name_;
    function_->namespace_ = entry_.namespace_;
    function_->source_file_ = entry_.file_;
    function_->clang_id_ = entry_.id_;
    if (!span_of(*entry_.node_, function_->span_)) {
        add_error("NL-P1-FUNCTION", "function source span cannot be computed.", entry_.node_);
    }
    if (node_has_macro_location(*entry_.node_)) {
        add_error("NL-P1-MACRO", "macro invocations are not supported in P1 function definitions.", entry_.node_);
    }
    if (function_->span_.valid_ && has_preprocessor_directive(work_, entry_.file_, function_->span_)) {
        add_error("NL-P1-MACRO", "preprocessor directives are not supported inside P1 function definitions.",
                  entry_.node_);
    }
    parse_attributes(*entry_.node_, true, function_->attributes_);
    bool is_inline = false;
    if (nl_read_bool(nl_member(*entry_.node_, "inline"), is_inline) && is_inline) {
        function_->specifiers_.push_back("inline");
    }
    string storage_class;
    if (nl_read_string(nl_member(*entry_.node_, "storageClass"), storage_class) && !storage_class.empty()) {
        if (storage_class == "static") {
            function_->specifiers_.push_back("static");
        } else {
            add_error("NL-P1-FUNCTION", "unsupported function storage class: " + storage_class, entry_.node_);
        }
    }
    const char* unsupported_fields[] = {"constexpr",         "consteval",  "virtual", "explicit",
                                        "explicitSpecified", "isExplicit", "friend",  "isFriend"};
    for (const char* field: unsupported_fields) {
        bool present = false;
        if (nl_read_bool(nl_member(*entry_.node_, field), present) && present) {
            add_error("NL-P1-FUNCTION", string("unsupported function specifier: ") + field, entry_.node_);
        }
    }
    nl_type return_type;
    bool is_noexcept = false;
    if (parse_function_type(entry_.type_text_, return_type, is_noexcept)) {
        function_->return_type_ = return_type;
        function_->is_noexcept_ = is_noexcept;
    } else {
        function_->is_noexcept_ = false;
    }
    parse_parameters();
    const nl_function_children children = collect_function_children(*entry_.node_);
    if (children.body_ == nullptr) {
        add_error("NL-P1-FUNCTION", "function has no body.", entry_.node_);
    } else {
        string body_kind;
        (void) nl_read_string(nl_member(*children.body_, "kind"), body_kind);
        if (body_kind == "CXXTryStmt") {
            add_error("NL-P1-EXCEPTION", "function try blocks are not supported by P1.", children.body_);
        } else if (body_kind != "CompoundStmt") {
            add_error("NL-P1-FUNCTION", "function body is not a compound statement.", children.body_);
        } else {
            function_->body_ = parse_block(*children.body_);
        }
    }
    sort(function_->attributes_.begin(), function_->attributes_.end());
    sort(function_->specifiers_.begin(), function_->specifiers_.end());
    out = move(model);
    return true;
}


bool nl_function_builder::parse_local_initializer(const json_value& var_decl, const nl_type& type,
                                                  nl_initializer& initializer) {
    const json_value* init_node = first_non_attr_child(var_decl);
    string init_style;
    (void) nl_read_string(nl_member(var_decl, "init"), init_style);
    if (type.kind_ == nl_type_kind::array) {
        if (init_node == nullptr) {
            add_error("NL-P1-INIT", "local arrays require an empty {} initializer.", &var_decl);
            return false;
        }
        string kind;
        (void) nl_read_string(nl_member(*init_node, "kind"), kind);
        if (kind != "InitListExpr" || !is_empty_init_list(*init_node)) {
            add_error("NL-P1-INIT", "local arrays require an empty {} initializer.", init_node);
            return false;
        }
        initializer.kind_ = nl_initializer_kind::zero;
        return true;
    }
    if (type.kind_ == nl_type_kind::struct_) {
        if (init_node == nullptr) {
            initializer.kind_ = nl_initializer_kind::default_;
            return true;
        }
        string kind;
        (void) nl_read_string(nl_member(*init_node, "kind"), kind);
        if (kind == "InitListExpr") {
            if (!is_empty_init_list(*init_node)) {
                add_error("NL-P1-INIT", "local structs require default or copy initialization.", init_node);
                return false;
            }
            initializer.kind_ = nl_initializer_kind::default_;
            return true;
        }
        if (kind == "CXXConstructExpr") {
            const vector<const json_value*> arguments = non_attr_children(*init_node);
            if (arguments.empty()) {
                initializer.kind_ = nl_initializer_kind::default_;
                return true;
            }
            if (arguments.size() != 1 || init_style == "call") {
                add_error("NL-P1-INIT", "local struct direct initialization with arguments is not supported by P1.",
                          init_node);
                return false;
            }
            nl_expr* expression = parse_expr(*arguments[0], nl_expr_use::read, true);
            if (expression == nullptr) {
                return false;
            }
            if (expression->type_.kind_ != nl_type_kind::struct_ ||
                expression->type_.struct_qualified_ != type.struct_qualified_) {
                add_error("NL-P1-INIT", "local struct copy initialization requires the same struct type.", init_node);
                return false;
            }
            initializer.kind_ = nl_initializer_kind::expression;
            initializer.expr_ = expression;
            return true;
        }
        if (init_style == "call") {
            add_error("NL-P1-INIT", "direct local struct initialization is not supported by P1.", init_node);
            return false;
        }
        nl_expr* expression = parse_expr(*init_node, nl_expr_use::read, true);
        if (expression == nullptr) {
            return false;
        }
        if (expression->type_.kind_ != nl_type_kind::struct_ ||
            expression->type_.struct_qualified_ != type.struct_qualified_) {
            add_error("NL-P1-INIT", "local struct initializer requires the same struct type.", init_node);
            return false;
        }
        initializer.kind_ = nl_initializer_kind::expression;
        initializer.expr_ = expression;
        return true;
    }
    if (type.kind_ != nl_type_kind::scalar) {
        add_error("NL-P1-INIT", "unsupported local initializer type.", init_node);
        return false;
    }
    if (init_node == nullptr) {
        add_error("NL-P1-INIT", "local scalar variables require an initializer.", &var_decl);
        return false;
    }
    string kind;
    (void) nl_read_string(nl_member(*init_node, "kind"), kind);
    if (kind == "InitListExpr") {
        const vector<const json_value*> children = non_attr_children(*init_node);
        if (children.size() > 1) {
            add_error("NL-P1-INIT", "scalar initializer list has too many elements.", init_node);
            return false;
        }
        if (children.empty()) {
            nl_expr* zero = new_expr(nl_expr_kind::literal, *init_node);
            zero->type_ = type;
            zero->type_.is_const_ = false;
            zero->literal_value_ = type.scalar_ == "bool" ? "false" : "0";
            initializer.kind_ = nl_initializer_kind::expression;
            initializer.expr_ = zero;
            return true;
        }
        nl_expr* expression = parse_expr(*children[0], nl_expr_use::read, true);
        if (expression == nullptr) {
            return false;
        }
        if (expression->type_.kind_ != nl_type_kind::scalar ||
            (type.scalar_ == "bool") != (expression->type_.scalar_ == "bool") || expression->type_.signed_ ||
            expression->type_.floating_ || expression->type_.character_ || expression->type_.unsupported_) {
            add_error("NL-P1-INIT", "scalar initializer type is not compatible with the declared scalar type.",
                      init_node);
            return false;
        }
        initializer.kind_ = nl_initializer_kind::expression;
        initializer.expr_ = expression;
        return true;
    }
    nl_expr* expression = parse_expr(*init_node, nl_expr_use::read, true);
    if (expression == nullptr) {
        return false;
    }
    if (expression->type_.kind_ != nl_type_kind::scalar ||
        (type.scalar_ == "bool") != (expression->type_.scalar_ == "bool") || expression->type_.signed_ ||
        expression->type_.floating_ || expression->type_.character_ || expression->type_.unsupported_) {
        add_error("NL-P1-INIT", "scalar initializer type is not compatible with the declared scalar type.", init_node);
        return false;
    }
    initializer.kind_ = nl_initializer_kind::expression;
    initializer.expr_ = expression;
    return true;
}

bool nl_function_builder::parse_var_decl(const json_value& node, nl_local_decl& declaration) {
    string name;
    if (!nl_read_string(nl_member(node, "name"), name) || !is_valid_identifier(name)) {
        add_error("NL-P1-STATEMENT", "local variable name is missing or invalid.", &node);
        return false;
    }
    declaration.name_ = name;
    (void) nl_read_string(nl_member(node, "id"), declaration.clang_id_);
    string storage_class;
    if (nl_read_string(nl_member(node, "storageClass"), storage_class) && !storage_class.empty()) {
        add_error("NL-P1-STORAGE", "non-automatic local storage class is not supported by P1: " + storage_class, &node);
        return false;
    }
    if (nl_member(node, "tls") != nullptr) {
        add_error("NL-P1-THREAD-LOCAL", "thread_local local variables are not supported by P1.", &node);
        return false;
    }
    parse_attributes(node, false, declaration.attributes_);
    string type_code;
    string type_message;
    if (!work_.parse_type_object(nl_member(node, "type"), entry_.namespace_, nl_type_context::declaration,
                                 declaration.type_, type_code, type_message)) {
        add_error(type_code.data(), type_message, &node);
        return false;
    }
    if (declaration.type_.kind_ == nl_type_kind::pointer) {
        add_error("NL-P1-POINTER", "local pointer variables are not supported by P1.", &node);
        return false;
    }
    if (declaration.type_.kind_ == nl_type_kind::array && declaration.type_.is_const_) {
        add_error("NL-P1-ARRAY", "const local arrays are not supported by P1.", &node);
        return false;
    }
    if (declaration.type_.kind_ == nl_type_kind::struct_ && declaration.type_.is_const_) {
        add_error("NL-P1-STRUCT", "const local structs are not supported by P1.", &node);
        return false;
    }
    if (declaration.type_.kind_ == nl_type_kind::void_) {
        add_error("NL-P1-TYPE", "void local variables are not supported by P1.", &node);
        return false;
    }
    if (declaration.type_.kind_ == nl_type_kind::scalar &&
        (declaration.type_.signed_ || declaration.type_.floating_ || declaration.type_.character_ ||
         declaration.type_.unsupported_)) {
        add_error("NL-P1-TYPE", "local scalar type is not an allowed unsigned scalar type.", &node);
        return false;
    }
    declaration.is_const_ = declaration.type_.is_const_;
    bool is_constexpr = false;
    if (nl_read_bool(nl_member(node, "constexpr"), is_constexpr)) {
        declaration.is_constexpr_ = is_constexpr;
    }
    if (declaration.type_.kind_ == nl_type_kind::struct_ && declaration.is_constexpr_) {
        add_error("NL-P1-STRUCT", "constexpr local structs are not supported by P1.", &node);
        return false;
    }
    if (declaration.type_.kind_ == nl_type_kind::array && declaration.is_constexpr_) {
        add_error("NL-P1-ARRAY", "constexpr local arrays are not supported by P1.", &node);
        return false;
    }
    if (!parse_local_initializer(node, declaration.type_, declaration.initializer_)) {
        return false;
    }
    if (!span_of(node, declaration.span_)) {
        add_error("NL-P1-STATEMENT", "local variable source span cannot be computed.", &node);
        return false;
    }
    return true;
}


namespace {
    const json_value* raw_inner_child(const json_value& node, const size_t index) {
        const json_value* inner = nl_member(node, "inner");
        if (inner == nullptr || !inner->is_array()) {
            return nullptr;
        }
        const json_array array = inner->as_array();
        return array.get_element(index);
    }

    bool child_has_kind(const json_value* node) {
        if (node == nullptr || !node->is_object()) {
            return false;
        }
        string kind;
        return nl_read_string(nl_member(*node, "kind"), kind) && !kind.empty();
    }

    const json_value* unwrap_statement_expression(const json_value& node) {
        const json_value* current = &node;
        for (int depth = 0; depth < 16; ++depth) {
            string kind;
            if (!nl_read_string(nl_member(*current, "kind"), kind)) {
                break;
            }
            if (kind != "ParenExpr" && kind != "ExprWithCleanups" && kind != "ConstantExpr" &&
                kind != "MaterializeTemporaryExpr") {
                break;
            }
            const json_value* child = first_non_attr_child(*current);
            if (child == nullptr) {
                break;
            }
            current = child;
        }
        return current;
    }
} // namespace


nl_stmt* nl_function_builder::parse_block(const json_value& node) {
    nl_stmt* block = new_stmt(nl_stmt_kind::block, node);
    scopes_.push_back(vector<string>());
    const json_value* inner = nl_member(node, "inner");
    if (inner != nullptr && inner->is_array()) {
        const json_array array = inner->as_array();
        for (const json_value* child = array.begin(); child != array.end(); ++child) {
            nl_stmt* statement = parse_statement(*child);
            if (statement != nullptr) {
                block->statements_.push_back(statement);
            }
        }
    }
    if (!scopes_.empty()) {
        scopes_.pop_back();
    }
    return block;
}

nl_stmt* nl_function_builder::parse_statement(const json_value& node) {
    string kind;
    if (!nl_read_string(nl_member(node, "kind"), kind) || kind.empty()) {
        add_error("NL-P1-STATEMENT", "statement has no node kind.", &node);
        return nullptr;
    }
    if (is_expression_kind(kind)) {
        return parse_expr_statement(node);
    }
    if (kind == "CompoundStmt") {
        return parse_block(node);
    }
    if (kind == "DeclStmt") {
        return parse_decl_stmt(node);
    }
    if (kind == "IfStmt") {
        return parse_if(node);
    }
    if (kind == "ForStmt") {
        return parse_for(node);
    }
    if (kind == "WhileStmt") {
        return parse_while(node);
    }
    if (kind == "DoStmt") {
        return parse_do(node);
    }
    if (kind == "ReturnStmt") {
        return parse_return(node);
    }
    if (kind == "BreakStmt") {
        return new_stmt(nl_stmt_kind::break_, node);
    }
    if (kind == "ContinueStmt") {
        return new_stmt(nl_stmt_kind::continue_, node);
    }
    if (kind == "NullStmt") {
        add_error("NL-P1-STATEMENT", "empty statements are not supported by P1.", &node);
        return nullptr;
    }
    if (kind == "SwitchStmt" || kind == "GotoStmt" || kind == "LabelStmt" || kind == "GCCAsmStmt" ||
        kind == "CXXForRangeStmt" || kind == "IndirectGotoStmt") {
        add_error("NL-P1-STATEMENT", "statement is not supported by P1: " + kind, &node);
        return nullptr;
    }
    if (kind == "CXXTryStmt" || kind == "CXXCatchStmt" || kind == "CXXThrowExpr") {
        add_error("NL-P1-EXCEPTION", "exception handling is not supported by P1.", &node);
        return nullptr;
    }
    if (kind == "AttributedStmt") {
        add_error("NL-P1-ATTRIBUTE", "statement attributes are not supported by P1.", &node);
        return nullptr;
    }
    if (kind == "CXXRecordDecl" || kind == "RecordDecl") {
        add_error("NL-P1-STRUCT", "local struct definitions are not supported by P1.", &node);
        return nullptr;
    }
    if (kind == "TypeAliasDecl" || kind == "TypedefDecl" || kind == "UsingDecl" || kind == "UsingDirectiveDecl" ||
        kind == "NamespaceAliasDecl") {
        add_error("NL-P1-TYPE", "local type aliases are not supported by P1.", &node);
        return nullptr;
    }
    if (is_attr_kind(kind)) {
        add_error("NL-P1-ATTRIBUTE", "statement attributes are not supported by P1.", &node);
        return nullptr;
    }
    add_error("NL-P1-STATEMENT", "unsupported statement node: " + kind, &node);
    return nullptr;
}

nl_stmt* nl_function_builder::parse_decl_stmt(const json_value& node) {
    nl_stmt* statement = new_stmt(nl_stmt_kind::var_decl, node);
    const vector<const json_value*> children = non_attr_children(node);
    for (const json_value* child: children) {
        string kind;
        if (!nl_read_string(nl_member(*child, "kind"), kind)) {
            continue;
        }
        if (kind == "VarDecl") {
            nl_local_decl declaration;
            if (parse_var_decl(*child, declaration)) {
                if (add_local_declaration(declaration)) {
                    statement->declarations_.push_back(declaration);
                }
            }
        } else if (kind == "TypeAliasDecl" || kind == "TypedefDecl" || kind == "UsingDecl" ||
                   kind == "UsingDirectiveDecl") {
            add_error("NL-P1-TYPE", "local type aliases are not supported by P1.", child);
        } else if (kind == "CXXRecordDecl" || kind == "RecordDecl") {
            add_error("NL-P1-STRUCT", "local struct definitions are not supported by P1.", child);
        } else {
            add_error("NL-P1-STATEMENT", "unsupported declaration statement node: " + kind, child);
        }
    }
    if (statement->declarations_.empty()) {
        return nullptr;
    }
    return statement;
}

nl_stmt* nl_function_builder::parse_if(const json_value& node) {
    nl_stmt* statement = new_stmt(nl_stmt_kind::if_, node);
    const vector<const json_value*> children = non_attr_children(node);
    if (children.size() < 2) {
        add_error("NL-P1-STATEMENT", "if statement is missing its condition or body.", &node);
        return statement;
    }
    nl_expr* condition = nullptr;
    if (!parse_condition(*children[0], condition)) {
        return statement;
    }
    statement->condition_ = condition;
    string then_kind;
    (void) nl_read_string(nl_member(*children[1], "kind"), then_kind);
    if (then_kind != "CompoundStmt") {
        add_error("NL-P1-STATEMENT", "if branch bodies must be compound statements in P1.", children[1]);
    } else {
        statement->then_ = parse_block(*children[1]);
    }
    bool has_else = false;
    (void) nl_read_bool(nl_member(node, "hasElse"), has_else);
    if (children.size() >= 3) {
        string else_kind;
        (void) nl_read_string(nl_member(*children[2], "kind"), else_kind);
        if (else_kind != "CompoundStmt") {
            add_error("NL-P1-STATEMENT", "else branch bodies must be compound statements in P1.", children[2]);
        } else {
            statement->else_ = parse_block(*children[2]);
        }
    } else if (has_else) {
        add_error("NL-P1-STATEMENT", "if statement declares an else branch without a body.", &node);
    }
    return statement;
}

nl_stmt* nl_function_builder::parse_return(const json_value& node) {
    nl_stmt* statement = new_stmt(nl_stmt_kind::return_, node);
    const json_value* value_node = first_non_attr_child(node);
    const bool returns_void = function_->return_type_.kind_ == nl_type_kind::void_;
    if (value_node == nullptr) {
        if (!returns_void) {
            add_error("NL-P1-STATEMENT", "non-void return statement requires a value.", &node);
        }
        return statement;
    }
    if (returns_void) {
        add_error("NL-P1-STATEMENT", "void return statement must not have a value.", value_node);
        return statement;
    }
    nl_expr* value = parse_expr(*value_node, nl_expr_use::read, false);
    if (value == nullptr) {
        return statement;
    }
    statement->value_ = value;
    if (function_->return_type_.kind_ == nl_type_kind::scalar) {
        if (value->type_.kind_ != nl_type_kind::scalar ||
            (function_->return_type_.scalar_ == "bool") != (value->type_.scalar_ == "bool") || value->type_.signed_ ||
            value->type_.floating_ || value->type_.character_ || value->type_.unsupported_) {
            add_error("NL-P1-STATEMENT", "return value type is not compatible with the declared return type.",
                      value_node);
        }
    } else if (function_->return_type_.kind_ == nl_type_kind::struct_) {
        if (value->type_.kind_ != nl_type_kind::struct_ ||
            value->type_.struct_qualified_ != function_->return_type_.struct_qualified_) {
            add_error("NL-P1-STATEMENT", "return value does not match the declared struct return type.", value_node);
        }
    } else {
        add_error("NL-P1-FUNCTION", "return type is not supported by P1.", &node);
    }
    return statement;
}


void nl_function_builder::create_loop_fact(nl_stmt* statement) {
    nl_loop_fact fact;
    fact.loop_id_ = string("loop-") + to_string(static_cast<uint64_t>(function_->loops_.size() + 1));
    fact.span_ = statement->span_;
    for (const vector<string>& scope: scopes_) {
        for (const string& name: scope) {
            fact.visible_locals_.push_back(name);
        }
    }
    function_->loops_.push_back(fact);
    statement->loop_id_ = fact.loop_id_;
}

nl_stmt* nl_function_builder::parse_while(const json_value& node) {
    nl_stmt* statement = new_stmt(nl_stmt_kind::while_, node);
    const vector<const json_value*> children = non_attr_children(node);
    if (children.size() < 2) {
        add_error("NL-P1-STATEMENT", "while statement is missing its condition or body.", &node);
        return statement;
    }
    nl_expr* condition = nullptr;
    if (!parse_condition(*children[0], condition)) {
        return statement;
    }
    statement->condition_ = condition;
    create_loop_fact(statement);
    string body_kind;
    (void) nl_read_string(nl_member(*children[1], "kind"), body_kind);
    if (body_kind != "CompoundStmt") {
        add_error("NL-P1-STATEMENT", "loop bodies must be compound statements in P1.", children[1]);
    } else {
        statement->body_ = parse_block(*children[1]);
    }
    return statement;
}

nl_stmt* nl_function_builder::parse_do(const json_value& node) {
    nl_stmt* statement = new_stmt(nl_stmt_kind::do_while_, node);
    const vector<const json_value*> children = non_attr_children(node);
    if (children.size() < 2) {
        add_error("NL-P1-STATEMENT", "do-while statement is missing its body or condition.", &node);
        return statement;
    }
    create_loop_fact(statement);
    string body_kind;
    (void) nl_read_string(nl_member(*children[0], "kind"), body_kind);
    if (body_kind != "CompoundStmt") {
        add_error("NL-P1-STATEMENT", "loop bodies must be compound statements in P1.", children[0]);
    } else {
        statement->body_ = parse_block(*children[0]);
    }
    nl_expr* condition = nullptr;
    if (parse_condition(*children[1], condition)) {
        statement->condition_ = condition;
    }
    return statement;
}

nl_stmt* nl_function_builder::parse_for(const json_value& node) {
    nl_stmt* statement = new_stmt(nl_stmt_kind::for_, node);
    const json_value* init_node = raw_inner_child(node, 0);
    const json_value* condition_variable = raw_inner_child(node, 1);
    const json_value* condition_node = raw_inner_child(node, 2);
    const json_value* step_node = raw_inner_child(node, 3);
    const json_value* body_node = raw_inner_child(node, 4);
    if (condition_variable != nullptr && child_has_kind(condition_variable)) {
        add_error("NL-P1-STATEMENT", "for-loop condition declarations are not supported by P1.", condition_variable);
    }
    scopes_.push_back(vector<string>());
    if (init_node != nullptr && child_has_kind(init_node)) {
        string init_kind;
        (void) nl_read_string(nl_member(*init_node, "kind"), init_kind);
        if (init_kind == "DeclStmt") {
            statement->init_ = parse_decl_stmt(*init_node);
        } else if (init_kind == "BinaryOperator" || init_kind == "CompoundAssignOperator") {
            nl_stmt* init_statement = nullptr;
            if (parse_assignment(*init_node, init_statement)) {
                statement->init_ = init_statement;
            }
        } else if (init_kind == "UnaryOperator") {
            string opcode;
            (void) nl_read_string(nl_member(*init_node, "opcode"), opcode);
            if (opcode == "++" || opcode == "--") {
                nl_stmt* init_statement = nullptr;
                if (parse_inc_dec(*init_node, init_statement)) {
                    statement->init_ = init_statement;
                }
            } else {
                add_error("NL-P1-STATEMENT", "unsupported for-loop initializer expression.", init_node);
            }
        } else {
            add_error("NL-P1-STATEMENT", "unsupported for-loop initializer.", init_node);
        }
    }
    create_loop_fact(statement);
    if (condition_node != nullptr && child_has_kind(condition_node)) {
        nl_expr* condition = nullptr;
        if (parse_condition(*condition_node, condition)) {
            statement->condition_ = condition;
        }
    }
    if (body_node != nullptr && child_has_kind(body_node)) {
        string body_kind;
        (void) nl_read_string(nl_member(*body_node, "kind"), body_kind);
        if (body_kind != "CompoundStmt") {
            add_error("NL-P1-STATEMENT", "loop bodies must be compound statements in P1.", body_node);
        } else {
            statement->body_ = parse_block(*body_node);
        }
    } else {
        add_error("NL-P1-STATEMENT", "for-loop body is missing.", &node);
    }
    if (step_node != nullptr && child_has_kind(step_node)) {
        string step_kind;
        (void) nl_read_string(nl_member(*step_node, "kind"), step_kind);
        if (step_kind == "BinaryOperator" || step_kind == "CompoundAssignOperator") {
            nl_stmt* step_statement = nullptr;
            if (parse_assignment(*step_node, step_statement)) {
                statement->step_ = step_statement;
            }
        } else if (step_kind == "UnaryOperator") {
            string opcode;
            (void) nl_read_string(nl_member(*step_node, "opcode"), opcode);
            if (opcode == "++" || opcode == "--") {
                nl_stmt* step_statement = nullptr;
                if (parse_inc_dec(*step_node, step_statement)) {
                    statement->step_ = step_statement;
                }
            } else {
                add_error("NL-P1-STATEMENT", "unsupported for-loop step expression.", step_node);
            }
        } else {
            add_error("NL-P1-STATEMENT", "unsupported for-loop step.", step_node);
        }
    }
    if (!scopes_.empty()) {
        scopes_.pop_back();
    }
    return statement;
}

nl_stmt* nl_function_builder::parse_expr_statement(const json_value& node) {
    const json_value* expression = unwrap_statement_expression(node);
    string kind;
    (void) nl_read_string(nl_member(*expression, "kind"), kind);
    if (kind == "BinaryOperator" || kind == "CompoundAssignOperator" || kind == "CXXOperatorCallExpr") {
        nl_stmt* statement = nullptr;
        if (parse_assignment(*expression, statement)) {
            return statement;
        }
        return nullptr;
    }
    if (kind == "UnaryOperator") {
        string opcode;
        (void) nl_read_string(nl_member(*expression, "opcode"), opcode);
        if (opcode == "++" || opcode == "--") {
            nl_stmt* statement = nullptr;
            if (parse_inc_dec(*expression, statement)) {
                return statement;
            }
            return nullptr;
        }
    }
    nl_expr* value = parse_expr(*expression, nl_expr_use::read, true);
    if (value == nullptr) {
        return nullptr;
    }
    if (value->kind_ != nl_expr_kind::call) {
        add_error("NL-P1-STATEMENT", "expression statements must be function calls in P1.", expression);
        return nullptr;
    }
    nl_stmt* statement = new_stmt(nl_stmt_kind::expr_stmt, node);
    statement->expr_ = value;
    return statement;
}

bool nl_function_builder::validate_assignment_target(const nl_expr& target, const bool compound,
                                                     const json_value* node) {
    if (target.kind_ != nl_expr_kind::name && target.kind_ != nl_expr_kind::member &&
        target.kind_ != nl_expr_kind::index_array && target.kind_ != nl_expr_kind::index_pointer) {
        add_error("NL-P1-STATEMENT", "assignment target is not an allowed lvalue.", node);
        return false;
    }
    if (target.kind_ == nl_expr_kind::name && target.binding_.kind_ == nl_name_binding::kind::constant) {
        add_error("NL-P1-STATEMENT", "constexpr constants cannot be assignment targets.", node);
        return false;
    }
    if (target.type_.is_const_) {
        add_error("NL-P1-STATEMENT", "const objects cannot be assignment targets.", node);
        return false;
    }
    if (target.type_.kind_ == nl_type_kind::array || target.type_.kind_ == nl_type_kind::pointer ||
        target.type_.kind_ == nl_type_kind::void_) {
        add_error("NL-P1-STATEMENT", "assignment target type is not supported by P1.", node);
        return false;
    }
    if (target.type_.kind_ == nl_type_kind::scalar &&
        (target.type_.signed_ || target.type_.floating_ || target.type_.character_ || target.type_.unsupported_)) {
        add_error("NL-P1-STATEMENT", "assignment target scalar type is not allowed by P1.", node);
        return false;
    }
    if (compound) {
        if (target.type_.kind_ != nl_type_kind::scalar || target.type_.scalar_ == "bool") {
            add_error("NL-P1-STATEMENT", "compound assignment or increment target must be an unsigned scalar.", node);
            return false;
        }
    } else if (target.type_.kind_ != nl_type_kind::scalar && target.type_.kind_ != nl_type_kind::struct_) {
        add_error("NL-P1-STATEMENT", "assignment target type is not supported by P1.", node);
        return false;
    }
    return true;
}

bool nl_function_builder::parse_assignment(const json_value& node, nl_stmt*& out) {
    string kind;
    (void) nl_read_string(nl_member(node, "kind"), kind);
    if (kind == "CXXOperatorCallExpr") {
        const vector<const json_value*> children = non_attr_children(node);
        if (children.size() != 3) {
            add_error("NL-P1-STATEMENT", "struct assignment operator shape is not supported by P1.", &node);
            return false;
        }
        const json_value* callee = find_direct_decl_reference(*children[0]);
        string operator_name;
        if (callee != nullptr) {
            const json_value* referenced = nl_member(*callee, "referencedDecl");
            if (referenced != nullptr) {
                (void) nl_read_string(nl_member(*referenced, "name"), operator_name);
            }
        }
        if (operator_name != "operator=") {
            add_error("NL-P1-STATEMENT", "only implicit struct assignment is supported by P1.", &node);
            return false;
        }
        nl_expr* target = parse_expr(*children[1], nl_expr_use::write, false);
        nl_expr* value = parse_expr(*children[2], nl_expr_use::read, true);
        if (target == nullptr || value == nullptr) {
            return false;
        }
        if (!validate_assignment_target(*target, false, &node)) {
            return false;
        }
        if (target->type_.kind_ != nl_type_kind::struct_ || value->type_.kind_ != nl_type_kind::struct_ ||
            target->type_.struct_qualified_ != value->type_.struct_qualified_) {
            add_error("NL-P1-STATEMENT", "struct assignment requires both sides to have the same struct type.", &node);
            return false;
        }
        nl_stmt* statement = new_stmt(nl_stmt_kind::assign, node);
        statement->target_ = target;
        statement->value_ = value;
        statement->op_ = "=";
        out = statement;
        return true;
    }
    string opcode;
    (void) nl_read_string(nl_member(node, "opcode"), opcode);
    bool compound = false;
    if (kind == "BinaryOperator") {
        if (opcode != "=") {
            add_error("NL-P1-STATEMENT", "only assignment expressions are supported as statements in P1.", &node);
            return false;
        }
    } else if (kind == "CompoundAssignOperator") {
        compound = true;
        if (opcode.empty()) {
            add_error("NL-P1-STATEMENT", "compound assignment operator is missing.", &node);
            return false;
        }
    } else {
        add_error("NL-P1-STATEMENT", "unsupported assignment expression kind: " + kind, &node);
        return false;
    }
    const vector<const json_value*> children = non_attr_children(node);
    if (children.size() != 2) {
        add_error("NL-P1-STATEMENT", "assignment expression has an unexpected shape.", &node);
        return false;
    }
    nl_expr* target = parse_expr(*children[0], compound ? nl_expr_use::read_write : nl_expr_use::write, false);
    nl_expr* value = parse_expr(*children[1], nl_expr_use::read, true);
    if (target == nullptr || value == nullptr) {
        return false;
    }
    if (!validate_assignment_target(*target, compound, &node)) {
        return false;
    }
    if (compound) {
        if (value->type_.kind_ != nl_type_kind::scalar || value->type_.scalar_ == "bool" || value->type_.signed_ ||
            value->type_.floating_ || value->type_.character_ || value->type_.unsupported_) {
            add_error("NL-P1-STATEMENT", "compound assignment requires an unsigned scalar right-hand side.",
                      children[1]);
            return false;
        }
    } else if (target->type_.kind_ == nl_type_kind::scalar) {
        if (value->type_.kind_ != nl_type_kind::scalar ||
            (target->type_.scalar_ == "bool") != (value->type_.scalar_ == "bool") || value->type_.signed_ ||
            value->type_.floating_ || value->type_.character_ || value->type_.unsupported_) {
            add_error("NL-P1-STATEMENT", "assignment value type is not compatible with the target type.", children[1]);
            return false;
        }
    } else if (target->type_.kind_ == nl_type_kind::struct_) {
        if (value->type_.kind_ != nl_type_kind::struct_ ||
            value->type_.struct_qualified_ != target->type_.struct_qualified_) {
            add_error("NL-P1-STATEMENT", "struct assignment requires both sides to have the same struct type.",
                      children[1]);
            return false;
        }
    } else {
        add_error("NL-P1-STATEMENT", "assignment target type is not supported by P1.", &node);
        return false;
    }
    nl_stmt* statement = new_stmt(nl_stmt_kind::assign, node);
    statement->target_ = target;
    statement->value_ = value;
    statement->op_ = opcode;
    out = statement;
    return true;
}

bool nl_function_builder::parse_inc_dec(const json_value& node, nl_stmt*& out) {
    string kind;
    string opcode;
    (void) nl_read_string(nl_member(node, "kind"), kind);
    (void) nl_read_string(nl_member(node, "opcode"), opcode);
    if (kind != "UnaryOperator" || (opcode != "++" && opcode != "--")) {
        add_error("NL-P1-STATEMENT", "increment/decrement statement has an unsupported shape.", &node);
        return false;
    }
    const vector<const json_value*> children = non_attr_children(node);
    if (children.size() != 1) {
        add_error("NL-P1-STATEMENT", "increment/decrement statement has an unsupported operand shape.", &node);
        return false;
    }
    nl_expr* target = parse_expr(*children[0], nl_expr_use::read_write, false);
    if (target == nullptr) {
        return false;
    }
    if (!validate_assignment_target(*target, true, &node)) {
        return false;
    }
    nl_stmt* statement = new_stmt(nl_stmt_kind::inc_dec, node);
    statement->target_ = target;
    statement->op_ = opcode == "++" ? "increment" : "decrement";
    out = statement;
    return true;
}


namespace {
    bool parse_expression_type(nl_frontend_work& work, const json_value& node, const vector<string>& namespaces,
                               nl_type& type, string& code, string& message) {
        return work.parse_type_object(nl_member(node, "type"), namespaces, nl_type_context::expression, type, code,
                                      message);
    }

    bool find_integer_literal_value(const json_value& node, uint64_t& value) {
        const json_value* current = &node;
        for (int depth = 0; depth < 32; ++depth) {
            string kind;
            if (!nl_read_string(nl_member(*current, "kind"), kind)) {
                return false;
            }
            if (kind == "ParenExpr" || kind == "ConstantExpr" || kind == "ExprWithCleanups" ||
                kind == "MaterializeTemporaryExpr" || kind == "ImplicitCastExpr") {
                const json_value* child = first_non_attr_child(*current);
                if (child == nullptr) {
                    return false;
                }
                current = child;
                continue;
            }
            if (kind != "IntegerLiteral") {
                return false;
            }
            string text;
            if (!nl_read_string(nl_member(*current, "value"), text)) {
                return false;
            }
            return read_u64_digits(text, value);
        }
        return false;
    }

    bool is_narrow_scalar(const string& scalar_name) { return scalar_name == "uint8" || scalar_name == "uint16"; }

    bool is_allowed_index_scalar(const nl_type& type) {
        return type.kind_ == nl_type_kind::scalar && (type.scalar_ == "uint32" || type.scalar_ == "uint64") &&
               !type.signed_ && !type.floating_ && !type.character_ && !type.unsupported_;
    }
} // namespace


nl_expr* nl_function_builder::parse_literal(const json_value& node) {
    string kind;
    (void) nl_read_string(nl_member(node, "kind"), kind);
    nl_expr* expression = new_expr(nl_expr_kind::literal, node);
    if (kind == "CXXBoolLiteralExpr") {
        bool state = false;
        if (!nl_read_bool(nl_member(node, "value"), state)) {
            add_error("NL-P1-EXPR", "bool literal value is missing.", &node);
            return nullptr;
        }
        expression->type_ = nl_type();
        expression->type_.kind_ = nl_type_kind::scalar;
        expression->type_.scalar_ = "bool";
        expression->type_.width_ = 1;
        expression->type_.raw_builtin_ = true;
        expression->literal_value_ = state ? "true" : "false";
        return expression;
    }
    if (kind != "IntegerLiteral") {
        add_error("NL-P1-EXPR", "unsupported literal expression: " + kind, &node);
        return nullptr;
    }
    string text;
    if (!nl_read_string(nl_member(node, "value"), text)) {
        add_error("NL-P1-EXPR", "integer literal value is missing.", &node);
        return nullptr;
    }
    uint64_t value = 0;
    if (!read_u64_digits(text, value)) {
        add_error("NL-P1-EXPR", "integer literal value is out of range.", &node);
        return nullptr;
    }
    nl_type type;
    string type_code;
    string type_message;
    if (!parse_expression_type(work_, node, entry_.namespace_, type, type_code, type_message)) {
        add_error(type_code.data(), type_message, &node);
        return nullptr;
    }
    if (type.kind_ != nl_type_kind::scalar || type.floating_ || type.character_ || type.unsupported_ ||
        type.scalar_ == "bool") {
        add_error("NL-P1-EXPR", "unsupported integer literal type.", &node);
        return nullptr;
    }
    type.signed_ = false;
    type.is_const_ = false;
    type.raw_builtin_ = true;
    expression->type_ = type;
    expression->literal_value_ = to_string(value);
    return expression;
}

nl_expr* nl_function_builder::parse_name(const json_value& node) {
    const json_value* referenced = nl_member(node, "referencedDecl");
    if (referenced == nullptr || !referenced->is_object()) {
        add_error("NL-P1-EXPR", "name expression has no referenced declaration.", &node);
        return nullptr;
    }
    string kind;
    string id;
    (void) nl_read_string(nl_member(*referenced, "kind"), kind);
    (void) nl_read_string(nl_member(*referenced, "id"), id);
    if (kind == "ParmVarDecl") {
        const nl_parameter* parameter = find_parameter_by_id(id);
        if (parameter == nullptr) {
            add_error("NL-P1-EXPR", "name does not bind to a parameter of this function.", &node);
            return nullptr;
        }
        if (parameter->type_.kind_ == nl_type_kind::pointer) {
            add_error("NL-P1-POINTER", "pointer parameters may only be used as index bases.", &node);
            return nullptr;
        }
        nl_expr* expression = new_expr(nl_expr_kind::name, node);
        expression->binding_.kind_ = nl_name_binding::kind::parameter;
        expression->binding_.id_ = parameter->id_;
        expression->type_ = parameter->type_;
        return expression;
    }
    if (kind == "VarDecl") {
        const nl_local_fact* local = find_local_by_id(id);
        if (local != nullptr) {
            if (local->type_.kind_ == nl_type_kind::pointer) {
                add_error("NL-P1-POINTER", "local pointer variables are not supported in expressions.", &node);
                return nullptr;
            }
            nl_expr* expression = new_expr(nl_expr_kind::name, node);
            expression->binding_.kind_ = nl_name_binding::kind::local;
            expression->binding_.id_ = local->id_;
            expression->type_ = local->type_;
            return expression;
        }
        const nl_var_index_entry* global = nullptr;
        for (const nl_var_index_entry& candidate: work_.vars_) {
            if (candidate.id_ == id) {
                global = &candidate;
                break;
            }
        }
        if (global == nullptr) {
            add_error("NL-P1-EXPR", "name is not bound to a local, parameter, or namespace constexpr scalar.", &node);
            return nullptr;
        }
        string code;
        string message;
        if (!work_.ensure_constant(*global, code, message)) {
            add_error(code.data(), message, &node);
            return nullptr;
        }
        const nl_constant* constant = nullptr;
        for (const nl_constant& candidate: work_.used_constants_) {
            if (candidate.qualified_name_ == global->qualified_name_) {
                constant = &candidate;
                break;
            }
        }
        if (constant == nullptr) {
            add_error("NL-P1-EXPR", "constant binding was not recorded.", &node);
            return nullptr;
        }
        nl_expr* expression = new_expr(nl_expr_kind::name, node);
        expression->binding_.kind_ = nl_name_binding::kind::constant;
        expression->binding_.qualified_name_ = constant->qualified_name_;
        expression->type_ = constant->type_;
        return expression;
    }
    if (kind == "FunctionDecl") {
        add_error("NL-P1-CALL", "function names may only be used as direct call callees.", &node);
        return nullptr;
    }
    add_error("NL-P1-EXPR", "unsupported name binding kind: " + kind, &node);
    return nullptr;
}

nl_expr* nl_function_builder::parse_member(const json_value& node, const bool allow_call) {
    bool is_arrow = false;
    if (nl_read_bool(nl_member(node, "isArrow"), is_arrow) && is_arrow) {
        add_error("NL-P1-POINTER", "pointer member access is not supported by P1.", &node);
        return nullptr;
    }
    const vector<const json_value*> children = non_attr_children(node);
    if (children.size() != 1) {
        add_error("NL-P1-EXPR", "member access has an unexpected base shape.", &node);
        return nullptr;
    }
    nl_expr* base = parse_expr(*children[0], nl_expr_use::read, allow_call);
    if (base == nullptr) {
        return nullptr;
    }
    if (base->type_.kind_ != nl_type_kind::struct_) {
        add_error("NL-P1-EXPR", "member access requires a struct base.", &node);
        return nullptr;
    }
    if (work_.find_used_struct(base->type_.struct_qualified_) == nullptr) {
        string code;
        string message;
        if (!work_.ensure_struct(base->type_.struct_qualified_, code, message)) {
            add_error(code.data(), message, &node);
            return nullptr;
        }
    }
    const nl_struct_def* definition = work_.find_used_struct(base->type_.struct_qualified_);
    if (definition == nullptr) {
        add_error("NL-P1-STRUCT", "struct definition is unavailable for member access.", &node);
        return nullptr;
    }
    string field_name;
    if (!nl_read_string(nl_member(node, "name"), field_name) || field_name.empty()) {
        add_error("NL-P1-EXPR", "member name is missing.", &node);
        return nullptr;
    }
    const nl_struct_field* field = nullptr;
    for (const nl_struct_field& candidate: definition->fields_) {
        if (candidate.name_ == field_name) {
            field = &candidate;
            break;
        }
    }
    if (field == nullptr) {
        add_error("NL-P1-EXPR", "struct has no field named " + field_name + ".", &node);
        return nullptr;
    }
    nl_expr* expression = new_expr(nl_expr_kind::member, node);
    expression->base_ = base;
    expression->member_field_ = field_name;
    expression->type_ = field->type_;
    return expression;
}

nl_expr* nl_function_builder::parse_subscript(const json_value& node, const nl_expr_use use, const bool allow_call) {
    (void) allow_call;
    const vector<const json_value*> children = non_attr_children(node);
    if (children.size() != 2) {
        add_error("NL-P1-EXPR", "index expression has an unexpected shape.", &node);
        return nullptr;
    }
    const json_value* base_node = children[0];
    const json_value* index_node = children[1];
    const json_value* stripped = base_node;
    for (int depth = 0; depth < 16; ++depth) {
        string kind;
        if (!nl_read_string(nl_member(*stripped, "kind"), kind)) {
            break;
        }
        if (kind == "ParenExpr" || kind == "ConstantExpr" || kind == "ExprWithCleanups" ||
            kind == "MaterializeTemporaryExpr") {
            const json_value* child = first_non_attr_child(*stripped);
            if (child == nullptr) {
                break;
            }
            stripped = child;
            continue;
        }
        if (kind == "ImplicitCastExpr") {
            string cast_kind;
            (void) nl_read_string(nl_member(*stripped, "castKind"), cast_kind);
            if (cast_kind == "LValueToRValue" || cast_kind == "NoOp") {
                const json_value* child = first_non_attr_child(*stripped);
                if (child == nullptr) {
                    break;
                }
                stripped = child;
                continue;
            }
        }
        break;
    }
    string stripped_kind;
    (void) nl_read_string(nl_member(*stripped, "kind"), stripped_kind);
    if (stripped_kind == "DeclRefExpr") {
        const json_value* referenced = nl_member(*stripped, "referencedDecl");
        string referenced_kind;
        string referenced_id;
        if (referenced != nullptr && nl_read_string(nl_member(*referenced, "kind"), referenced_kind) &&
            referenced_kind == "ParmVarDecl" && nl_read_string(nl_member(*referenced, "id"), referenced_id)) {
            const nl_parameter* parameter = find_parameter_by_id(referenced_id);
            if (parameter != nullptr && parameter->type_.kind_ == nl_type_kind::pointer) {
                const nl_parameter* pointer = find_pointer_parameter(parameter->name_);
                if (pointer != nullptr) {
                    nl_expr* index = parse_expr(*index_node, nl_expr_use::read, false);
                    if (index == nullptr) {
                        return nullptr;
                    }
                    if (!is_allowed_index_scalar(index->type_)) {
                        add_error("NL-P1-EXPR", "index expression must have type uint32 or uint64.", index_node);
                        return nullptr;
                    }
                    const bool writes = use == nl_expr_use::write || use == nl_expr_use::read_write;
                    if (writes && pointer->type_.pointee_const_) {
                        add_error("NL-P1-POINTER", "writing through a pointer to const is not supported by P1.", &node);
                        return nullptr;
                    }
                    nl_expr* expression = new_expr(nl_expr_kind::index_pointer, node);
                    expression->pointer_parameter_ = pointer->name_;
                    expression->index_ = index;
                    expression->type_ = nl_type();
                    expression->type_.kind_ = nl_type_kind::scalar;
                    expression->type_.scalar_ = pointer->type_.pointee_;
                    expression->type_.width_ = scalar_width(pointer->type_.pointee_);
                    expression->type_.spelling_ = pointer->type_.pointee_spelling_;
                    expression->type_.is_const_ = pointer->type_.pointee_const_;
                    record_pointer_access(pointer->name_, use);
                    return expression;
                }
            }
        }
    }
    string base_kind;
    (void) nl_read_string(nl_member(*stripped, "kind"), base_kind);
    if (base_kind == "ImplicitCastExpr") {
        string cast_kind;
        (void) nl_read_string(nl_member(*stripped, "castKind"), cast_kind);
        if (cast_kind == "ArrayToPointerDecay") {
            const json_value* array_node = first_non_attr_child(*stripped);
            if (array_node == nullptr) {
                add_error("NL-P1-ARRAY", "array decay has no base expression.", stripped);
                return nullptr;
            }
            nl_expr* array = parse_expr(*array_node, nl_expr_use::read, false);
            if (array == nullptr) {
                return nullptr;
            }
            if (array->type_.kind_ != nl_type_kind::array) {
                add_error("NL-P1-ARRAY", "array indexing requires an array base.", stripped);
                return nullptr;
            }
            nl_expr* index = parse_expr(*index_node, nl_expr_use::read, false);
            if (index == nullptr) {
                return nullptr;
            }
            if (!is_allowed_index_scalar(index->type_)) {
                add_error("NL-P1-EXPR", "index expression must have type uint32 or uint64.", index_node);
                return nullptr;
            }
            nl_expr* expression = new_expr(nl_expr_kind::index_array, node);
            expression->base_ = array;
            expression->index_ = index;
            expression->type_ = nl_type();
            expression->type_.kind_ = nl_type_kind::scalar;
            expression->type_.scalar_ = array->type_.element_;
            expression->type_.width_ = scalar_width(array->type_.element_);
            expression->type_.spelling_ = array->type_.element_spelling_;
            return expression;
        }
    }
    nl_expr* base = parse_expr(*base_node, nl_expr_use::read, false);
    if (base == nullptr) {
        return nullptr;
    }
    if (base->type_.kind_ != nl_type_kind::array) {
        add_error("NL-P1-POINTER", "unsupported index base type.", base_node);
        return nullptr;
    }
    nl_expr* index = parse_expr(*index_node, nl_expr_use::read, false);
    if (index == nullptr) {
        return nullptr;
    }
    if (!is_allowed_index_scalar(index->type_)) {
        add_error("NL-P1-EXPR", "index expression must have type uint32 or uint64.", index_node);
        return nullptr;
    }
    nl_expr* expression = new_expr(nl_expr_kind::index_array, node);
    expression->base_ = base;
    expression->index_ = index;
    expression->type_ = nl_type();
    expression->type_.kind_ = nl_type_kind::scalar;
    expression->type_.scalar_ = base->type_.element_;
    expression->type_.width_ = scalar_width(base->type_.element_);
    expression->type_.spelling_ = base->type_.element_spelling_;
    return expression;
}

nl_expr* nl_function_builder::parse_cast(const json_value& node) {
    nl_type target;
    string target_code;
    string target_message;
    if (!work_.parse_type_object(nl_member(node, "type"), entry_.namespace_, nl_type_context::cast_target, target,
                                 target_code, target_message)) {
        add_error(target_code.data(), target_message, &node);
        return nullptr;
    }
    if (target.kind_ != nl_type_kind::scalar || target.signed_ || target.floating_ || target.character_ ||
        target.unsupported_) {
        add_error("NL-P1-CAST", "cast target must be an allowed unsigned or bool scalar type.", &node);
        return nullptr;
    }
    const json_value* operand_node = first_non_attr_child(node);
    for (int depth = 0; depth < 16 && operand_node != nullptr; ++depth) {
        string kind;
        if (!nl_read_string(nl_member(*operand_node, "kind"), kind)) {
            break;
        }
        if (kind == "ImplicitCastExpr" || kind == "ParenExpr" || kind == "ConstantExpr" || kind == "ExprWithCleanups" ||
            kind == "MaterializeTemporaryExpr") {
            const json_value* child = first_non_attr_child(*operand_node);
            if (child == nullptr) {
                break;
            }
            operand_node = child;
            continue;
        }
        break;
    }
    if (operand_node == nullptr) {
        add_error("NL-P1-CAST", "cast expression has no operand.", &node);
        return nullptr;
    }
    nl_expr* operand = parse_expr(*operand_node, nl_expr_use::read, false);
    if (operand == nullptr) {
        return nullptr;
    }
    if (operand->type_.kind_ != nl_type_kind::scalar || operand->type_.signed_ || operand->type_.floating_ ||
        operand->type_.character_ || operand->type_.unsupported_) {
        add_error("NL-P1-CAST", "cast operand must be an allowed scalar expression.", operand_node);
        return nullptr;
    }
    nl_expr* expression = new_expr(nl_expr_kind::cast, node);
    expression->operand_ = operand;
    expression->target_type_ = target;
    expression->target_type_.is_const_ = false;
    expression->type_ = expression->target_type_;
    return expression;
}

bool nl_function_builder::parse_shift_literal(const json_value& node, uint64_t& value) {
    return find_integer_literal_value(node, value);
}


namespace {
    bool is_binary_opcode(const string& opcode) {
        return opcode == "+" || opcode == "-" || opcode == "*" || opcode == "/" || opcode == "%" || opcode == "<<" ||
               opcode == ">>" || opcode == "&" || opcode == "|" || opcode == "^" || opcode == "<" || opcode == "<=" ||
               opcode == ">" || opcode == ">=" || opcode == "==" || opcode == "!=" || opcode == "&&" || opcode == "||";
    }

    bool is_comparison_opcode(const string& opcode) {
        return opcode == "<" || opcode == "<=" || opcode == ">" || opcode == ">=" || opcode == "==" || opcode == "!=";
    }

    bool is_shift_opcode(const string& opcode) { return opcode == "<<" || opcode == ">>"; }

    bool is_logical_opcode(const string& opcode) { return opcode == "&&" || opcode == "||"; }

    bool is_unary_opcode(const string& opcode) {
        return opcode == "!" || opcode == "~" || opcode == "-" || opcode == "+";
    }
} // namespace


bool nl_function_builder::validate_operand_conversion(const json_value& node, const bool allow_bool, nl_type& type) {
    const json_value* current = &node;
    for (int depth = 0; depth < 32; ++depth) {
        string kind;
        if (!nl_read_string(nl_member(*current, "kind"), kind)) {
            add_error("NL-P1-EXPR", "operand has no expression kind.", current);
            return false;
        }
        if (kind == "ParenExpr" || kind == "ConstantExpr" || kind == "ExprWithCleanups" ||
            kind == "MaterializeTemporaryExpr") {
            const json_value* child = first_non_attr_child(*current);
            if (child == nullptr) {
                add_error("NL-P1-EXPR", "operand wrapper has no child expression.", current);
                return false;
            }
            current = child;
            continue;
        }
        nl_type current_type;
        string code;
        string message;
        if (!parse_expression_type(work_, *current, entry_.namespace_, current_type, code, message)) {
            add_error(code.data(), message, current);
            return false;
        }
        if (current_type.kind_ != nl_type_kind::scalar) {
            add_error("NL-P1-EXPR", "operand must have a scalar type.", current);
            return false;
        }
        if (current_type.signed_ || current_type.floating_ || current_type.character_ || current_type.unsupported_) {
            add_error("NL-P1-EXPR", "signed, character, or floating operands are not supported by P1.", current);
            return false;
        }
        if (current_type.scalar_ == "bool" && !allow_bool) {
            add_error("NL-P1-EXPR", "bool operands are not allowed for this operator in P1.", current);
            return false;
        }
        if (!allow_bool && is_narrow_scalar(current_type.scalar_)) {
            add_error("NL-P1-EXPR", "narrow unsigned operands must be explicitly cast to uint32 or uint64.", current);
            return false;
        }
        type = current_type;
        if (kind != "ImplicitCastExpr") {
            return true;
        }
        string cast_kind;
        (void) nl_read_string(nl_member(*current, "castKind"), cast_kind);
        if (cast_kind == "LValueToRValue" || cast_kind == "NoOp") {
            const json_value* child = first_non_attr_child(*current);
            if (child == nullptr) {
                add_error("NL-P1-EXPR", "implicit cast wrapper has no child expression.", current);
                return false;
            }
            current = child;
            continue;
        }
        if (cast_kind == "IntegralCast") {
            if (current_type.scalar_ == "bool") {
                add_error("NL-P1-EXPR", "implicit integer-to-bool conversion is not supported by P1.", current);
                return false;
            }
            const json_value* child = first_non_attr_child(*current);
            if (child == nullptr) {
                add_error("NL-P1-EXPR", "implicit integral conversion has no source expression.", current);
                return false;
            }
            nl_type source_type;
            if (!parse_expression_type(work_, *child, entry_.namespace_, source_type, code, message)) {
                add_error(code.data(), message, child);
                return false;
            }
            if (source_type.kind_ != nl_type_kind::scalar) {
                add_error("NL-P1-EXPR", "implicit integral conversion source is not scalar.", child);
                return false;
            }
            if (source_type.floating_ || source_type.character_ || source_type.unsupported_) {
                add_error("NL-P1-EXPR", "implicit conversion from a character or floating type is not supported by P1.",
                          child);
                return false;
            }
            if (source_type.signed_) {
                uint64_t literal_value = 0;
                if (!find_integer_literal_value(*child, literal_value)) {
                    add_error("NL-P1-EXPR", "signed promotion in an operand is not supported by P1.", child);
                    return false;
                }
                if (literal_value > max_scalar_value(current_type.scalar_)) {
                    add_error("NL-P1-EXPR", "integer literal does not fit the canonical operation type.", child);
                    return false;
                }
                return true;
            }
            if (source_type.scalar_ == "bool") {
                add_error("NL-P1-EXPR", "implicit bool-to-integer conversion is not supported by P1.", child);
                return false;
            }
            if (is_narrow_scalar(source_type.scalar_)) {
                add_error("NL-P1-EXPR",
                          "narrow unsigned operand promotion is not supported by P1; use an explicit cast.", child);
                return false;
            }
            return true;
        }
        if (cast_kind == "IntegralToBoolean" || cast_kind == "BooleanToSignedIntegral") {
            add_error("NL-P1-EXPR", "implicit bool conversion is not supported by P1.", current);
            return false;
        }
        add_error("NL-P1-EXPR", "unsupported implicit conversion in expression operand: " + cast_kind, current);
        return false;
    }
    add_error("NL-P1-EXPR", "operand conversion chain is too deep.", &node);
    return false;
}

bool nl_function_builder::parse_typed_operand(const json_value& node, const bool allow_bool, nl_expr*& out,
                                              nl_type& type) {
    if (!validate_operand_conversion(node, allow_bool, type)) {
        return false;
    }
    out = parse_expr(node, nl_expr_use::read, false);
    return out != nullptr;
}

bool nl_function_builder::parse_bool_operand(const json_value& node, nl_expr*& out) {
    out = parse_expr(node, nl_expr_use::read, false);
    if (out == nullptr) {
        return false;
    }
    if (out->type_.kind_ != nl_type_kind::scalar || out->type_.scalar_ != "bool" || out->type_.signed_ ||
        out->type_.floating_ || out->type_.character_ || out->type_.unsupported_) {
        add_error("NL-P1-EXPR", "this operator requires a bool operand in P1.", &node);
        return false;
    }
    return true;
}

bool nl_function_builder::parse_condition(const json_value& node, nl_expr*& out) {
    return parse_bool_operand(node, out);
}

nl_expr* nl_function_builder::parse_unary(const json_value& node, const bool allow_call) {
    (void) allow_call;
    string opcode;
    (void) nl_read_string(nl_member(node, "opcode"), opcode);
    if (!is_unary_opcode(opcode)) {
        add_error("NL-P1-EXPR", "unsupported unary operator: " + opcode, &node);
        return nullptr;
    }
    const vector<const json_value*> children = non_attr_children(node);
    if (children.size() != 1) {
        add_error("NL-P1-EXPR", "unary expression has an unexpected shape.", &node);
        return nullptr;
    }
    nl_type result_type;
    string code;
    string message;
    if (!parse_expression_type(work_, node, entry_.namespace_, result_type, code, message)) {
        add_error(code.data(), message, &node);
        return nullptr;
    }
    if (result_type.kind_ != nl_type_kind::scalar || result_type.signed_ || result_type.floating_ ||
        result_type.character_ || result_type.unsupported_) {
        add_error("NL-P1-EXPR", "unary operator result is not an allowed scalar type.", &node);
        return nullptr;
    }
    nl_expr* operand = nullptr;
    if (opcode == "!") {
        if (result_type.scalar_ != "bool") {
            add_error("NL-P1-EXPR", "logical not must produce bool.", &node);
            return nullptr;
        }
        if (!parse_bool_operand(*children[0], operand)) {
            return nullptr;
        }
    } else {
        if (result_type.scalar_ == "bool") {
            add_error("NL-P1-EXPR", "arithmetic unary operators must not produce bool.", &node);
            return nullptr;
        }
        nl_type operand_type;
        if (!parse_typed_operand(*children[0], false, operand, operand_type)) {
            return nullptr;
        }
    }
    nl_expr* expression = new_expr(nl_expr_kind::unary, node);
    expression->op_ = opcode;
    expression->operand_ = operand;
    expression->type_ = result_type;
    return expression;
}

nl_expr* nl_function_builder::parse_binary(const json_value& node, const bool allow_call) {
    (void) allow_call;
    string opcode;
    (void) nl_read_string(nl_member(node, "opcode"), opcode);
    if (!is_binary_opcode(opcode)) {
        add_error("NL-P1-EXPR", "unsupported binary operator: " + opcode, &node);
        return nullptr;
    }
    const vector<const json_value*> children = non_attr_children(node);
    if (children.size() != 2) {
        add_error("NL-P1-EXPR", "binary expression has an unexpected shape.", &node);
        return nullptr;
    }
    nl_type result_type;
    string code;
    string message;
    if (!parse_expression_type(work_, node, entry_.namespace_, result_type, code, message)) {
        add_error(code.data(), message, &node);
        return nullptr;
    }
    if (result_type.kind_ != nl_type_kind::scalar || result_type.signed_ || result_type.floating_ ||
        result_type.character_ || result_type.unsupported_) {
        add_error("NL-P1-EXPR", "binary operator result is not an allowed scalar type.", &node);
        return nullptr;
    }
    nl_expr* left = nullptr;
    nl_expr* right = nullptr;
    if (is_logical_opcode(opcode)) {
        if (result_type.scalar_ != "bool") {
            add_error("NL-P1-EXPR", "logical operator must produce bool.", &node);
            return nullptr;
        }
        if (!parse_bool_operand(*children[0], left) || !parse_bool_operand(*children[1], right)) {
            return nullptr;
        }
    } else if (is_comparison_opcode(opcode)) {
        if (result_type.scalar_ != "bool") {
            add_error("NL-P1-EXPR", "comparison operator must produce bool.", &node);
            return nullptr;
        }
        nl_type left_type;
        nl_type right_type;
        if (!parse_typed_operand(*children[0], false, left, left_type) ||
            !parse_typed_operand(*children[1], false, right, right_type)) {
            return nullptr;
        }
    } else {
        if (result_type.scalar_ == "bool") {
            add_error("NL-P1-EXPR", "arithmetic and bitwise operators must produce an unsigned scalar.", &node);
            return nullptr;
        }
        nl_type left_type;
        if (!parse_typed_operand(*children[0], false, left, left_type)) {
            return nullptr;
        }
        if (is_shift_opcode(opcode)) {
            uint64_t literal_value = 0;
            if (parse_shift_literal(*children[1], literal_value)) {
                right = parse_expr(*children[1], nl_expr_use::read, false);
                if (right == nullptr) {
                    return nullptr;
                }
                const uint16_t width = scalar_width(result_type.scalar_);
                if (width == 0 || literal_value >= static_cast<uint64_t>(width)) {
                    add_error("NL-P1-EXPR", "literal shift count is outside the shift width.", children[1]);
                    return nullptr;
                }
            } else {
                nl_type right_type;
                if (!parse_typed_operand(*children[1], false, right, right_type)) {
                    return nullptr;
                }
            }
        } else {
            nl_type right_type;
            if (!parse_typed_operand(*children[1], false, right, right_type)) {
                return nullptr;
            }
        }
    }
    nl_expr* expression = new_expr(nl_expr_kind::binary, node);
    expression->op_ = opcode;
    expression->left_ = left;
    expression->right_ = right;
    expression->type_ = result_type;
    return expression;
}

nl_expr* nl_function_builder::parse_conditional(const json_value& node) {
    const vector<const json_value*> children = non_attr_children(node);
    if (children.size() != 3) {
        add_error("NL-P1-EXPR", "conditional expression has an unexpected shape.", &node);
        return nullptr;
    }
    nl_expr* condition = nullptr;
    if (!parse_condition(*children[0], condition)) {
        return nullptr;
    }
    nl_type result_type;
    string code;
    string message;
    if (!parse_expression_type(work_, node, entry_.namespace_, result_type, code, message)) {
        add_error(code.data(), message, &node);
        return nullptr;
    }
    if (result_type.kind_ != nl_type_kind::scalar || result_type.signed_ || result_type.floating_ ||
        result_type.character_ || result_type.unsupported_) {
        add_error("NL-P1-EXPR", "conditional expression result is not an allowed scalar type.", &node);
        return nullptr;
    }
    const bool allow_bool = result_type.scalar_ == "bool";
    nl_expr* then_expression = nullptr;
    nl_expr* else_expression = nullptr;
    nl_type then_type;
    nl_type else_type;
    if (!parse_typed_operand(*children[1], allow_bool, then_expression, then_type) ||
        !parse_typed_operand(*children[2], allow_bool, else_expression, else_type)) {
        return nullptr;
    }
    nl_expr* expression = new_expr(nl_expr_kind::conditional, node);
    expression->condition_ = condition;
    expression->then_ = then_expression;
    expression->else_ = else_expression;
    expression->type_ = result_type;
    return expression;
}


nl_expr* nl_function_builder::parse_call(const json_value& node) {
    const vector<const json_value*> children = non_attr_children(node);
    if (children.empty()) {
        add_error("NL-P1-CALL", "call expression has no callee.", &node);
        return nullptr;
    }
    const json_value* callee_reference = find_callee_reference(*children[0]);
    if (callee_reference == nullptr) {
        add_error("NL-P1-CALL", "only direct free-function calls are supported by P1.", children[0]);
        return nullptr;
    }
    const json_value* referenced = nl_member(*callee_reference, "referencedDecl");
    if (referenced == nullptr) {
        add_error("NL-P1-CALL", "call callee has no referenced declaration.", children[0]);
        return nullptr;
    }
    string referenced_kind;
    string referenced_id;
    (void) nl_read_string(nl_member(*referenced, "kind"), referenced_kind);
    (void) nl_read_string(nl_member(*referenced, "id"), referenced_id);
    const nl_function_index_entry* referenced_entry = find_function_by_id(work_, referenced_id);
    if (referenced_entry == nullptr) {
        add_error("NL-P1-CALL", "call callee is not a project P1 free function.", children[0]);
        return nullptr;
    }
    const string callee_name = referenced_entry->qualified_name_;
    const nl_function_index_entry* definition = nullptr;
    string function_code;
    string function_message;
    if (!find_function_definition(work_, callee_name, definition, function_code, function_message)) {
        add_error(function_code.data(), function_message, children[0]);
        return nullptr;
    }
    if (definition->qualified_name_ == function_->qualified_name_) {
        add_error("NL-P1-CALL", "recursive calls are not supported by P1.", children[0]);
        return nullptr;
    }
    if (definition->type_text_.find("...") != string::npos) {
        add_error("NL-P1-CALL", "calls to variadic functions are not supported by P1.", children[0]);
        return nullptr;
    }
    vector<nl_type> parameter_types;
    string parameter_code;
    string parameter_message;
    if (!get_function_parameter_types(work_, *definition, parameter_types, parameter_code, parameter_message)) {
        add_error(parameter_code.data(), parameter_message, children[0]);
        return nullptr;
    }
    for (const nl_type& parameter_type: parameter_types) {
        if (parameter_type.kind_ == nl_type_kind::pointer) {
            add_error("NL-P1-CALL", "callees with pointer parameters are not supported by P1.", children[0]);
            return nullptr;
        }
        if (parameter_type.kind_ != nl_type_kind::scalar && parameter_type.kind_ != nl_type_kind::struct_) {
            add_error("NL-P1-CALL", "callee parameter type is not supported by P1.", children[0]);
            return nullptr;
        }
        if (parameter_type.kind_ == nl_type_kind::scalar &&
            (parameter_type.signed_ || parameter_type.floating_ || parameter_type.character_ ||
             parameter_type.unsupported_)) {
            add_error("NL-P1-CALL", "callee parameter type is not an allowed unsigned scalar.", children[0]);
            return nullptr;
        }
    }
    if (children.size() - 1 != parameter_types.size()) {
        add_error("NL-P1-CALL", "call argument count does not match the callee definition.", &node);
        return nullptr;
    }
    vector<nl_expr*> arguments;
    for (size_t index = 0; index < parameter_types.size(); ++index) {
        nl_expr* argument = parse_expr(*children[index + 1], nl_expr_use::read, false);
        if (argument == nullptr) {
            return nullptr;
        }
        const nl_type& parameter_type = parameter_types[index];
        if (argument->type_.kind_ != nl_type_kind::scalar && argument->type_.kind_ != nl_type_kind::struct_) {
            add_error("NL-P1-CALL", "call argument type is not supported by P1.", children[index + 1]);
            return nullptr;
        }
        if (argument->type_.kind_ == nl_type_kind::scalar &&
            (argument->type_.signed_ || argument->type_.floating_ || argument->type_.character_ ||
             argument->type_.unsupported_)) {
            add_error("NL-P1-CALL", "call argument scalar type is not allowed by P1.", children[index + 1]);
            return nullptr;
        }
        if (parameter_type.kind_ == nl_type_kind::scalar) {
            if (argument->type_.kind_ != nl_type_kind::scalar ||
                (parameter_type.scalar_ == "bool") != (argument->type_.scalar_ == "bool")) {
                add_error("NL-P1-CALL", "call argument type is not compatible with the callee parameter.",
                          children[index + 1]);
                return nullptr;
            }
        } else if (argument->type_.kind_ != nl_type_kind::struct_ ||
                   argument->type_.struct_qualified_ != parameter_type.struct_qualified_) {
            add_error("NL-P1-CALL", "call argument struct type does not match the callee parameter.",
                      children[index + 1]);
            return nullptr;
        }
        arguments.push_back(argument);
    }
    nl_type result_type;
    string result_code;
    string result_message;
    if (!parse_expression_type(work_, node, entry_.namespace_, result_type, result_code, result_message)) {
        add_error(result_code.data(), result_message, &node);
        return nullptr;
    }
    if (result_type.kind_ != nl_type_kind::scalar && result_type.kind_ != nl_type_kind::struct_ &&
        result_type.kind_ != nl_type_kind::void_) {
        add_error("NL-P1-CALL", "call result type is not supported by P1.", &node);
        return nullptr;
    }
    if (result_type.kind_ == nl_type_kind::scalar &&
        (result_type.signed_ || result_type.floating_ || result_type.character_ || result_type.unsupported_)) {
        add_error("NL-P1-CALL", "call result scalar type is not allowed by P1.", &node);
        return nullptr;
    }
    nl_expr* expression = new_expr(nl_expr_kind::call, node);
    expression->callee_ = definition->qualified_name_;
    expression->arguments_ = arguments;
    expression->type_ = result_type;
    nl_call_fact fact;
    fact.callee_ = definition->qualified_name_;
    fact.span_ = expression->span_;
    fact.callee_id_ = definition->id_;
    function_->calls_.push_back(fact);
    return expression;
}

nl_expr* nl_function_builder::parse_expr(const json_value& node, const nl_expr_use use, const bool allow_call) {
    string kind;
    if (!nl_read_string(nl_member(node, "kind"), kind) || kind.empty()) {
        add_error("NL-P1-EXPR", "expression has no node kind.", &node);
        return nullptr;
    }
    if (kind == "ImplicitCastExpr") {
        string cast_kind;
        (void) nl_read_string(nl_member(node, "castKind"), cast_kind);
        if (cast_kind == "LValueToRValue" || cast_kind == "NoOp" || cast_kind == "IntegralCast" ||
            cast_kind == "IntegralToBoolean" || cast_kind == "BooleanToSignedIntegral") {
            const json_value* child = first_non_attr_child(node);
            if (child == nullptr) {
                add_error("NL-P1-EXPR", "implicit conversion has no child expression.", &node);
                return nullptr;
            }
            return parse_expr(*child, use, allow_call);
        }
        if (cast_kind == "ArrayToPointerDecay") {
            add_error("NL-P1-ARRAY", "array decay is only allowed as an index base in P1.", &node);
            return nullptr;
        }
        if (cast_kind == "FunctionToPointerDecay") {
            add_error("NL-P1-CALL", "function decay is only allowed as a direct call callee in P1.", &node);
            return nullptr;
        }
        add_error("NL-P1-EXPR", "unsupported implicit conversion: " + cast_kind, &node);
        return nullptr;
    }
    if (kind == "ParenExpr" || kind == "ExprWithCleanups" || kind == "ConstantExpr" ||
        kind == "MaterializeTemporaryExpr") {
        const json_value* child = first_non_attr_child(node);
        if (child == nullptr) {
            add_error("NL-P1-EXPR", "expression wrapper has no child.", &node);
            return nullptr;
        }
        return parse_expr(*child, use, allow_call);
    }
    if (kind == "IntegerLiteral" || kind == "CXXBoolLiteralExpr") {
        return parse_literal(node);
    }
    if (kind == "DeclRefExpr") {
        return parse_name(node);
    }
    if (kind == "MemberExpr") {
        return parse_member(node, allow_call);
    }
    if (kind == "ArraySubscriptExpr") {
        return parse_subscript(node, use, allow_call);
    }
    if (kind == "UnaryOperator") {
        return parse_unary(node, allow_call);
    }
    if (kind == "BinaryOperator") {
        return parse_binary(node, allow_call);
    }
    if (kind == "CXXStaticCastExpr") {
        return parse_cast(node);
    }
    if (kind == "CallExpr") {
        if (!allow_call) {
            add_error("NL-P1-CALL", "calls are only allowed as complete right-hand sides or call statements in P1.",
                      &node);
            return nullptr;
        }
        return parse_call(node);
    }
    if (kind == "ConditionalOperator") {
        return parse_conditional(node);
    }
    if (kind == "CompoundAssignOperator") {
        add_error("NL-P1-EXPR", "assignment expressions are not allowed as expressions in P1.", &node);
        return nullptr;
    }
    if (kind == "CXXOperatorCallExpr" || kind == "CXXMemberCallExpr") {
        add_error("NL-P1-CALL", "operator or member calls are not supported by P1.", &node);
        return nullptr;
    }
    if (kind == "CXXNullPtrLiteralExpr") {
        add_error("NL-P1-POINTER", "null pointer literals are not supported by P1.", &node);
        return nullptr;
    }
    if (kind == "CXXDefaultArgExpr") {
        add_error("NL-P1-CALL", "default arguments are not supported by P1.", &node);
        return nullptr;
    }
    if (kind == "CXXDefaultInitExpr" || kind == "ImplicitValueInitExpr") {
        add_error("NL-P1-EXPR", "implicit initializer expressions are only allowed in initializers.", &node);
        return nullptr;
    }
    if (kind == "CXXConstructExpr") {
        const vector<const json_value*> children = non_attr_children(node);
        if (children.size() != 1) {
            add_error("NL-P1-INIT", "struct default or aggregate temporary initialization is not supported by P1.",
                      &node);
            return nullptr;
        }
        return parse_expr(*children[0], use, allow_call);
    }
    if (kind == "InitListExpr") {
        add_error("NL-P1-INIT", "aggregate or list initialization is not supported by P1.", &node);
        return nullptr;
    }
    if (kind == "CXXTemporaryObjectExpr") {
        add_error("NL-P1-INIT", "temporary aggregate initialization is not supported by P1.", &node);
        return nullptr;
    }
    if (kind == "CXXThisExpr") {
        add_error("NL-P1-CALL", "member function this expressions are not supported by P1.", &node);
        return nullptr;
    }
    if (kind == "CXXNewExpr" || kind == "CXXDeleteExpr") {
        add_error("NL-P1-STORAGE", "dynamic allocation is not supported by P1.", &node);
        return nullptr;
    }
    if (kind == "CXXThrowExpr") {
        add_error("NL-P1-EXCEPTION", "exceptions are not supported by P1.", &node);
        return nullptr;
    }
    if (kind == "CStyleCastExpr" || kind == "CXXReinterpretCastExpr" || kind == "CXXConstCastExpr" ||
        kind == "CXXDynamicCastExpr" || kind == "CXXFunctionalCastExpr") {
        add_error("NL-P1-CAST", "only static_cast between allowed scalar types is supported by P1.", &node);
        return nullptr;
    }
    if (kind == "CharacterLiteral" || kind == "StringLiteral" || kind == "FloatingLiteral") {
        add_error("NL-P1-EXPR", "character, string, and floating literals are not supported by P1.", &node);
        return nullptr;
    }
    if (kind == "UnaryExprOrTypeTraitExpr" || kind == "SubstNonTypeTemplateParmExpr") {
        add_error("NL-P1-EXPR", "expression is not supported by P1: " + kind, &node);
        return nullptr;
    }
    add_error("NL-P1-UNSUPPORTED", "unsupported expression node: " + kind, &node);
    return nullptr;
}


namespace {
    struct nl_analysis_context {
        nl_frontend_work& work_;
        nl_frontend_output& output_;
        vector<string> active_;

        nl_analysis_context(nl_frontend_work& work, nl_frontend_output& output) :
        work_(work),
        output_(output) {}

        NEFORCE_NODISCARD const nl_function* find_existing(const string& qualified_name) const {
            for (const unique_ptr<nl_function>& function: output_.functions_) {
                if (function->qualified_name_ == qualified_name) {
                    return function.get();
                }
            }
            return nullptr;
        }

        bool analyze(const nl_function_index_entry& entry, nl_function*& out) {
            for (const string& active: active_) {
                if (active == entry.qualified_name_) {
                    nl_add_diagnostic(output_.diagnostics_, "NL-P1-CALL", "error",
                                      "recursive function call closure is not supported by P1.", entry.qualified_name_);
                    return false;
                }
            }
            const nl_function* existing = find_existing(entry.qualified_name_);
            if (existing != nullptr) {
                out = const_cast<nl_function*>(existing);
                return true;
            }
            active_.push_back(entry.qualified_name_);
            nl_function_builder builder(work_, output_.diagnostics_, entry);
            unique_ptr<nl_function> model;
            if (!builder.build(model) || !model) {
                active_.pop_back();
                return false;
            }
            nl_function* function = model.get();
            output_.functions_.push_back(move(model));
            for (const nl_call_fact& call: function->calls_) {
                bool recursive = false;
                for (const string& active: active_) {
                    if (active == call.callee_) {
                        recursive = true;
                        break;
                    }
                }
                if (recursive) {
                    nl_add_diagnostic(output_.diagnostics_, "NL-P1-CALL", "error",
                                      "recursive or mutually recursive calls are not supported by P1.",
                                      function->qualified_name_, string(), &call.span_);
                    continue;
                }
                const nl_function_index_entry* definition = nullptr;
                string code;
                string message;
                if (!find_function_definition(work_, call.callee_, definition, code, message)) {
                    nl_add_diagnostic(output_.diagnostics_, "NL-P1-CALL", "error", message, function->qualified_name_,
                                      string(), &call.span_);
                    continue;
                }
                nl_function* callee = nullptr;
                if (!analyze(*definition, callee)) {
                    continue;
                }
                if (callee == nullptr) {
                    continue;
                }
                for (const nl_parameter& parameter: callee->parameters_) {
                    if (parameter.type_.kind_ == nl_type_kind::pointer) {
                        nl_add_diagnostic(output_.diagnostics_, "NL-P1-CALL", "error",
                                          "callees with pointer parameters are not supported by P1.",
                                          function->qualified_name_, string(), &call.span_);
                        break;
                    }
                }
                if (!callee->loops_.empty()) {
                    nl_add_diagnostic(output_.diagnostics_, "NL-LOOP-CONTRACT", "error",
                                      "the single-function contract sidecar cannot provide loop contracts for callees; "
                                      "callees with loops are not supported in this milestone.",
                                      function->qualified_name_, "loop_policy.termination_requirement", &call.span_);
                }
            }
            active_.pop_back();
            out = function;
            return true;
        }
    };
} // namespace


bool nl_analyze_program(nl_frontend_work& work, const nl_function_index_entry& entry,
                        const string& entry_qualified_name) {
    (void) entry_qualified_name;
    nl_analysis_context context(work, *work.output_);
    nl_function* function = nullptr;
    return context.analyze(entry, function);
}

const nl_function* nl_frontend_entry(const nl_frontend_output& output) {
    for (const unique_ptr<nl_function>& function: output.functions_) {
        if (function && function->qualified_name_ == output.entry_function_) {
            return function.get();
        }
    }
    return nullptr;
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
