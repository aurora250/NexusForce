#include "NexusLiftBundle.hpp"
#include <NeForce/core/file/json/json_builder.hpp>
#include <NeForce/core/file/json/json_parser.hpp>
#include <NeForce/core/string/to_string.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

namespace {
    constexpr string_view canonical_schema_version = "1.0.0";
    constexpr string_view manifest_schema_version = "1.0.0";

    enum class artifact_read_status : uint8_t {
        ok,
        missing,
        malformed,
        io_error
    };

    struct artifact_read_result {
        artifact_read_status status_ = artifact_read_status::ok;
        string detail_;
    };

    bool valid_sha256_text(const string& text) {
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

    bool valid_repo_relative_path(const string& text) {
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
        size_t start = 0;
        while (start <= text.size()) {
            const size_t slash = text.find('/', start);
            const size_t end = slash == string::npos ? text.size() : slash;
            if (end == start) {
                return false;
            }
            const string segment = text.substr(start, end - start);
            if (segment == "." || segment == "..") {
                return false;
            }
            if (slash == string::npos) {
                break;
            }
            start = slash + 1;
        }
        return true;
    }

    string join_repo_path(const string& base, const string& name) {
        if (base.empty()) {
            return name;
        }
        return base + "/" + name;
    }

    bool key_in(const string& key, const vector<string>& keys) {
        for (const string& candidate: keys) {
            if (candidate == key) {
                return true;
            }
        }
        return false;
    }

    bool object_required_keys(const json_value& object, const vector<string>& required, string& missing) {
        if (!object.is_object()) {
            missing = "value is not an object";
            return false;
        }
        for (const string& key: required) {
            if (nl_member(object, key) == nullptr) {
                missing = key;
                return false;
            }
        }
        return true;
    }

    bool object_only_keys(const json_value& object, const vector<string>& allowed, string& unknown) {
        if (!object.is_object()) {
            unknown = "value is not an object";
            return false;
        }
        const json_object members = object.as_object();
        for (const json_member* member = members.begin(); member != members.end(); ++member) {
            const string key(member->key().data(), member->key().size());
            if (!key_in(key, allowed)) {
                unknown = key;
                return false;
            }
        }
        return true;
    }

    bool read_required_string(const json_value& object, const char* key, string& out) {
        return nl_read_string(nl_member(object, key), out);
    }

    bool read_required_bool(const json_value& object, const char* key, bool& out) {
        return nl_read_bool(nl_member(object, key), out);
    }

    bool read_required_u64(const json_value& object, const char* key, uint64_t& out) {
        return nl_read_u64(nl_member(object, key), out);
    }

    bool read_span(const json_value& object, nl_source_span& span) {
        if (!object.is_object()) {
            return false;
        }
        string file;
        uint64_t begin_line = 0;
        uint64_t begin_column = 0;
        uint64_t end_line = 0;
        uint64_t end_column = 0;
        if (!read_required_string(object, "file", file) || !read_required_u64(object, "begin_line", begin_line) ||
            !read_required_u64(object, "begin_column", begin_column) ||
            !read_required_u64(object, "end_line", end_line) || !read_required_u64(object, "end_column", end_column)) {
            return false;
        }
        if (!valid_repo_relative_path(file) || begin_line == 0 || begin_column == 0 || end_line == 0 ||
            end_column == 0) {
            return false;
        }
        span.file_ = file;
        span.begin_line_ = begin_line;
        span.begin_column_ = begin_column;
        span.end_line_ = end_line;
        span.end_column_ = end_column;
        span.valid_ = true;
        return true;
    }

    bool read_member_span(const json_value& object, const char* key, nl_source_span& span) {
        const json_value* value = nl_member(object, key);
        return value != nullptr && read_span(*value, span);
    }

    bool same_span(const nl_source_span& left, const nl_source_span& right) {
        return left.valid_ && right.valid_ && left.file_ == right.file_ && left.begin_line_ == right.begin_line_ &&
               left.begin_column_ == right.begin_column_ && left.end_line_ == right.end_line_ &&
               left.end_column_ == right.end_column_;
    }

    bool json_values_equal(const json_value& left, const json_value& right) {
        string left_text;
        string right_text;
        if (!nl_jcs_serialize(left, false, left_text) || !nl_jcs_serialize(right, false, right_text)) {
            return false;
        }
        return left_text == right_text;
    }

    bool parse_json_text(const path& file, json_document& document, artifact_read_result& read_result) {
        if (!file.exists() || !file.is_file()) {
            read_result.status_ = artifact_read_status::missing;
            read_result.detail_ = "file is missing";
            return false;
        }
        string content;
        if (!nl_read_file(file, content)) {
            read_result.status_ = artifact_read_status::io_error;
            read_result.detail_ = "file cannot be read";
            return false;
        }
        try {
            json_parser parser(content);
            document = parser.parse();
        } catch (...) {
            read_result.status_ = artifact_read_status::malformed;
            read_result.detail_ = "file is not valid JSON";
            return false;
        }
        read_result.status_ = artifact_read_status::ok;
        read_result.detail_.clear();
        return true;
    }

    bool read_text_content(const path& file, string& content, artifact_read_result& read_result) {
        if (!file.exists() || !file.is_file()) {
            read_result.status_ = artifact_read_status::missing;
            read_result.detail_ = "file is missing";
            return false;
        }
        if (!nl_read_file(file, content)) {
            read_result.status_ = artifact_read_status::io_error;
            read_result.detail_ = "file cannot be read";
            return false;
        }
        read_result.status_ = artifact_read_status::ok;
        read_result.detail_.clear();
        return true;
    }

    bool valid_qualified_name(const string& text) {
        if (text.empty()) {
            return false;
        }
        size_t start = 0;
        if (text.size() >= 2 && text[0] == ':' && text[1] == ':') {
            start = 2;
        }
        if (start >= text.size()) {
            return false;
        }
        bool segment_start = true;
        for (size_t index = start; index < text.size(); ++index) {
            const char c = text[index];
            if (segment_start) {
                if ((c < 'a' || c > 'z') && (c < 'A' || c > 'Z') && c != '_') {
                    return false;
                }
                segment_start = false;
                continue;
            }
            if (c == ':') {
                if (index + 1 >= text.size() || text[index + 1] != ':') {
                    return false;
                }
                ++index;
                segment_start = true;
                continue;
            }
            if ((c < 'a' || c > 'z') && (c < 'A' || c > 'Z') && (c < '0' || c > '9') && c != '_') {
                return false;
            }
        }
        return !segment_start;
    }

    bool hash_repo_file(const path& root, const string& relative, string& sha256, artifact_read_result& read_result) {
        if (!valid_repo_relative_path(relative)) {
            read_result.status_ = artifact_read_status::malformed;
            read_result.detail_ = "path is not a valid repository-relative POSIX path";
            return false;
        }
        const path file = (root / path(relative)).lexically_normal();
        string content;
        if (!read_text_content(file, content, read_result)) {
            return false;
        }
        sha256 = nl_sha256_hex(content);
        return true;
    }

    struct canonical_type_info {
        bool is_scalar_ = false;
        bool is_pointer_ = false;
        bool is_array_ = false;
        bool is_struct_ = false;
        bool is_void_ = false;
        string scalar_name_;
        string pointee_name_;
        bool pointee_const_ = false;
    };

    bool scalar_name_allowed(const string& name, const bool allow_bool) {
        if (name == "uint8" || name == "uint16" || name == "uint32" || name == "uint64") {
            return true;
        }
        return allow_bool && name == "bool";
    }

    bool type_has_keys(const json_value& type, const vector<string>& required, const vector<string>& allowed) {
        string missing;
        string unknown;
        return object_required_keys(type, required, missing) && object_only_keys(type, allowed, unknown);
    }

    bool read_type_info(const json_value& type, canonical_type_info& info) {
        if (!type.is_object()) {
            return false;
        }
        string kind;
        if (!read_required_string(type, "kind", kind)) {
            return false;
        }
        if (kind == "void") {
            info.is_void_ = true;
            return type_has_keys(type, {"kind"}, {"kind"});
        }
        if (kind == "scalar") {
            info.is_scalar_ = true;
            const vector<string> required = {"kind", "name"};
            const vector<string> allowed = {"kind", "name", "spelling"};
            if (!type_has_keys(type, required, allowed) || !read_required_string(type, "name", info.scalar_name_) ||
                !scalar_name_allowed(info.scalar_name_, true)) {
                return false;
            }
            const json_value* spelling = nl_member(type, "spelling");
            return spelling == nullptr || spelling->is_string();
        }
        if (kind == "pointer") {
            info.is_pointer_ = true;
            const vector<string> required = {"kind", "pointee", "is_const"};
            const vector<string> allowed = {"kind", "pointee", "is_const", "spelling"};
            if (!type_has_keys(type, required, allowed)) {
                return false;
            }
            const json_value* pointee = nl_member(type, "pointee");
            if (pointee == nullptr || !pointee->is_object()) {
                return false;
            }
            const vector<string> pointee_required = {"kind", "name"};
            const vector<string> pointee_allowed = {"kind", "name", "spelling"};
            string pointee_kind;
            if (!type_has_keys(*pointee, pointee_required, pointee_allowed) ||
                !read_required_string(*pointee, "kind", pointee_kind) || pointee_kind != "scalar" ||
                !read_required_string(*pointee, "name", info.pointee_name_) ||
                !scalar_name_allowed(info.pointee_name_, false)) {
                return false;
            }
            const json_value* pointee_spelling = nl_member(*pointee, "spelling");
            if (pointee_spelling != nullptr && !pointee_spelling->is_string()) {
                return false;
            }
            if (!read_required_bool(type, "is_const", info.pointee_const_)) {
                return false;
            }
            const json_value* spelling = nl_member(type, "spelling");
            return spelling == nullptr || spelling->is_string();
        }
        if (kind == "array") {
            info.is_array_ = true;
            const vector<string> required = {"kind", "element", "length"};
            const vector<string> allowed = {"kind", "element", "length", "spelling"};
            if (!type_has_keys(type, required, allowed)) {
                return false;
            }
            const json_value* element = nl_member(type, "element");
            if (element == nullptr || !element->is_object()) {
                return false;
            }
            const vector<string> element_required = {"kind", "name"};
            const vector<string> element_allowed = {"kind", "name", "spelling"};
            string element_kind;
            string element_name;
            if (!type_has_keys(*element, element_required, element_allowed) ||
                !read_required_string(*element, "kind", element_kind) || element_kind != "scalar" ||
                !read_required_string(*element, "name", element_name) || !scalar_name_allowed(element_name, false)) {
                return false;
            }
            uint64_t length = 0;
            if (!read_required_u64(type, "length", length) || length == 0) {
                return false;
            }
            const json_value* spelling = nl_member(type, "spelling");
            return spelling == nullptr || spelling->is_string();
        }
        if (kind == "struct") {
            info.is_struct_ = true;
            const vector<string> required = {"kind", "name"};
            const vector<string> allowed = {"kind", "name", "spelling"};
            string name;
            if (!type_has_keys(type, required, allowed) || !read_required_string(type, "name", name) || name.empty()) {
                return false;
            }
            const json_value* spelling = nl_member(type, "spelling");
            return spelling == nullptr || spelling->is_string();
        }
        return false;
    }

    bool read_member_type_info(const json_value& object, const char* key, canonical_type_info& info) {
        const json_value* value = nl_member(object, key);
        return value != nullptr && read_type_info(*value, info);
    }

    bool measure_type_allowed(const canonical_type_info& type) {
        return type.is_scalar_ && type.scalar_name_ != "bool";
    }

    struct parameter_fact {
        string name_;
        canonical_type_info type_;
        bool measure_ok_ = false;
    };

    struct pointer_parameter_fact {
        string name_;
        string element_type_;
        bool pointee_const_ = false;
    };

    struct local_fact {
        string name_;
        bool measure_ok_ = false;
    };

    struct loop_fact {
        string loop_id_;
        nl_source_span span_;
        vector<string> visible_locals_;
    };

    struct pointer_access_fact {
        string name_;
        bool read_ = false;
        bool write_ = false;
    };

    struct function_facts {
        string qualified_name_;
        string source_file_;
        nl_source_span span_;
        vector<parameter_fact> parameters_;
        vector<pointer_parameter_fact> pointer_parameters_;
        vector<local_fact> locals_;
        vector<loop_fact> loops_;
        vector<pointer_access_fact> pointer_accesses_;
        vector<string> calls_;
    };

    bool find_local(const vector<local_fact>& locals, const string& name, const local_fact*& out) {
        for (const local_fact& local: locals) {
            if (local.name_ == name) {
                out = &local;
                return true;
            }
        }
        return false;
    }

    void record_pointer_access(vector<pointer_access_fact>& accesses, const string& name, const bool read,
                               const bool write) {
        for (pointer_access_fact& access: accesses) {
            if (access.name_ == name) {
                if (read) {
                    access.read_ = true;
                }
                if (write) {
                    access.write_ = true;
                }
                return;
            }
        }
        pointer_access_fact access;
        access.name_ = name;
        access.read_ = read;
        access.write_ = write;
        accesses.push_back(_NEFORCE move(access));
    }

    struct ast_walker {
        function_facts& facts_;
        vector<vector<string>> scopes_;
        bool failed_ = false;
        const char* code_ = "";
        string message_;

        explicit ast_walker(function_facts& facts) :
        facts_(facts) {}

        void fail(const char* code, const string& message) {
            if (!failed_) {
                failed_ = true;
                code_ = code;
                message_ = message;
            }
        }

        bool push_scope() {
            scopes_.push_back(vector<string>());
            return true;
        }

        void pop_scope() {
            if (!scopes_.empty()) {
                scopes_.pop_back();
            }
        }

        bool declare_local(const string& name, const canonical_type_info& type) {
            if (scopes_.empty()) {
                fail("NL-AST", "local declaration is outside any statement scope.");
                return false;
            }
            scopes_.back().push_back(name);
            local_fact fact;
            fact.name_ = name;
            fact.measure_ok_ = measure_type_allowed(type);
            facts_.locals_.push_back(_NEFORCE move(fact));
            return true;
        }

        NEFORCE_NODISCARD vector<string> visible_locals() const {
            vector<string> result;
            for (const vector<string>& scope: scopes_) {
                for (const string& name: scope) {
                    result.push_back(name);
                }
            }
            return result;
        }

        bool walk_expression(const json_value* expression, const bool read_use, const bool write_use) {
            if (expression == nullptr || !expression->is_object()) {
                fail("NL-AST", "canonical AST expression is missing or not an object.");
                return false;
            }
            string kind;
            if (!read_required_string(*expression, "kind", kind)) {
                fail("NL-AST", "canonical AST expression has no kind.");
                return false;
            }
            if (kind == "literal" || kind == "name") {
                return true;
            }
            if (kind == "member") {
                return walk_expression(nl_member(*expression, "base"), true, false);
            }
            if (kind == "index_array") {
                if (!walk_expression(nl_member(*expression, "base"), true, false)) {
                    return false;
                }
                return walk_expression(nl_member(*expression, "index"), true, false);
            }
            if (kind == "index_pointer") {
                string pointer_name;
                if (!read_required_string(*expression, "pointer_parameter", pointer_name)) {
                    fail("NL-AST", "pointer index expression has no pointer_parameter.");
                    return false;
                }
                if (!walk_expression(nl_member(*expression, "index"), true, false)) {
                    return false;
                }
                record_pointer_access(facts_.pointer_accesses_, pointer_name, read_use, write_use);
                return true;
            }
            if (kind == "unary") {
                return walk_expression(nl_member(*expression, "operand"), true, false);
            }
            if (kind == "binary") {
                if (!walk_expression(nl_member(*expression, "left"), true, false)) {
                    return false;
                }
                return walk_expression(nl_member(*expression, "right"), true, false);
            }
            if (kind == "cast") {
                return walk_expression(nl_member(*expression, "operand"), true, false);
            }
            if (kind == "call") {
                string callee;
                if (!read_required_string(*expression, "callee", callee)) {
                    fail("NL-AST", "call expression has no callee.");
                    return false;
                }
                facts_.calls_.push_back(callee);
                const json_value* arguments = nl_member(*expression, "arguments");
                if (arguments == nullptr || !arguments->is_array()) {
                    fail("NL-AST", "call expression has no argument array.");
                    return false;
                }
                const json_array array = arguments->as_array();
                for (const json_value* argument = array.begin(); argument != array.end(); ++argument) {
                    if (!walk_expression(argument, true, false)) {
                        return false;
                    }
                }
                return true;
            }
            if (kind == "conditional") {
                if (!walk_expression(nl_member(*expression, "condition"), true, false)) {
                    return false;
                }
                if (!walk_expression(nl_member(*expression, "then"), true, false)) {
                    return false;
                }
                return walk_expression(nl_member(*expression, "else"), true, false);
            }
            fail("NL-AST", "canonical AST contains an unsupported expression kind: " + kind + ".");
            return false;
        }

        bool walk_initializer(const json_value& initializer) {
            if (!initializer.is_object()) {
                fail("NL-AST", "local declaration initializer is not an object.");
                return false;
            }
            string kind;
            if (!read_required_string(initializer, "kind", kind)) {
                fail("NL-AST", "local declaration initializer has no kind.");
                return false;
            }
            if (kind == "expression") {
                return walk_expression(nl_member(initializer, "expr"), true, false);
            }
            if (kind == "zero" || kind == "default") {
                return true;
            }
            fail("NL-AST", "canonical AST contains an unsupported initializer kind: " + kind + ".");
            return false;
        }

        bool walk_block(const json_value* statement) {
            if (statement == nullptr || !statement->is_object()) {
                fail("NL-AST", "block statement is missing or not an object.");
                return false;
            }
            const json_value* statements = nl_member(*statement, "statements");
            if (statements == nullptr || !statements->is_array()) {
                fail("NL-AST", "block statement has no statements array.");
                return false;
            }
            push_scope();
            const json_array array = statements->as_array();
            for (const json_value* child = array.begin(); child != array.end(); ++child) {
                if (!walk_statement(child)) {
                    pop_scope();
                    return false;
                }
            }
            pop_scope();
            return true;
        }

        bool walk_loop_statement(const json_value* statement, const bool body_first, const char* kind_name) {
            if (statement == nullptr || !statement->is_object()) {
                fail("NL-AST", string(kind_name) + " statement is missing or not an object.");
                return false;
            }
            string loop_id;
            nl_source_span span;
            if (!read_required_string(*statement, "loop_id", loop_id) || !read_member_span(*statement, "span", span)) {
                fail("NL-AST", string(kind_name) + " statement has no valid loop_id/span.");
                return false;
            }
            loop_fact loop;
            loop.loop_id_ = loop_id;
            loop.span_ = span;
            loop.visible_locals_ = visible_locals();
            facts_.loops_.push_back(_NEFORCE move(loop));
            if (body_first) {
                if (!walk_statement(nl_member(*statement, "body"))) {
                    return false;
                }
                return walk_expression(nl_member(*statement, "condition"), true, false);
            }
            if (!walk_expression(nl_member(*statement, "condition"), true, false)) {
                return false;
            }
            return walk_statement(nl_member(*statement, "body"));
        }

        bool walk_statement(const json_value* statement) {
            if (statement == nullptr || !statement->is_object()) {
                fail("NL-AST", "canonical AST statement is missing or not an object.");
                return false;
            }
            string kind;
            if (!read_required_string(*statement, "kind", kind)) {
                fail("NL-AST", "canonical AST statement has no kind.");
                return false;
            }
            if (kind == "block") {
                return walk_block(statement);
            }
            if (kind == "var_decl") {
                const json_value* declarations = nl_member(*statement, "declarations");
                if (declarations == nullptr || !declarations->is_array()) {
                    fail("NL-AST", "var_decl statement has no declarations array.");
                    return false;
                }
                const json_array array = declarations->as_array();
                for (const json_value* declaration = array.begin(); declaration != array.end(); ++declaration) {
                    if (!declaration->is_object()) {
                        fail("NL-AST", "local declaration is not an object.");
                        return false;
                    }
                    string name;
                    canonical_type_info type;
                    if (!read_required_string(*declaration, "name", name) ||
                        !read_member_type_info(*declaration, "type", type)) {
                        fail("NL-AST", "local declaration has no valid name/type.");
                        return false;
                    }
                    const json_value* initializer = nl_member(*declaration, "initializer");
                    if (initializer == nullptr || !walk_initializer(*initializer)) {
                        return false;
                    }
                    if (!declare_local(name, type)) {
                        return false;
                    }
                }
                return true;
            }
            if (kind == "assign") {
                string op;
                if (!read_required_string(*statement, "op", op)) {
                    fail("NL-AST", "assignment statement has no op.");
                    return false;
                }
                const bool read_target = op != "=";
                if (!walk_expression(nl_member(*statement, "target"), read_target, true)) {
                    return false;
                }
                return walk_expression(nl_member(*statement, "value"), true, false);
            }
            if (kind == "inc_dec") {
                return walk_expression(nl_member(*statement, "target"), true, true);
            }
            if (kind == "if") {
                if (!walk_expression(nl_member(*statement, "condition"), true, false)) {
                    return false;
                }
                if (!walk_statement(nl_member(*statement, "then"))) {
                    return false;
                }
                const json_value* else_statement = nl_member(*statement, "else");
                if (else_statement != nullptr && !else_statement->is_null()) {
                    return walk_statement(else_statement);
                }
                return true;
            }
            if (kind == "for") {
                push_scope();
                const json_value* init = nl_member(*statement, "init");
                if (init != nullptr && !init->is_null() && !walk_statement(init)) {
                    pop_scope();
                    return false;
                }
                nl_source_span span;
                string loop_id;
                if (!read_required_string(*statement, "loop_id", loop_id) ||
                    !read_member_span(*statement, "span", span)) {
                    fail("NL-AST", "for statement has no valid loop_id/span.");
                    pop_scope();
                    return false;
                }
                loop_fact loop;
                loop.loop_id_ = loop_id;
                loop.span_ = span;
                loop.visible_locals_ = visible_locals();
                facts_.loops_.push_back(_NEFORCE move(loop));
                const json_value* condition = nl_member(*statement, "condition");
                if (condition != nullptr && !condition->is_null() && !walk_expression(condition, true, false)) {
                    pop_scope();
                    return false;
                }
                const json_value* step = nl_member(*statement, "step");
                if (step != nullptr && !step->is_null() && !walk_statement(step)) {
                    pop_scope();
                    return false;
                }
                if (!walk_statement(nl_member(*statement, "body"))) {
                    pop_scope();
                    return false;
                }
                pop_scope();
                return true;
            }
            if (kind == "while") {
                return walk_loop_statement(statement, false, "while");
            }
            if (kind == "do_while") {
                return walk_loop_statement(statement, true, "do_while");
            }
            if (kind == "break" || kind == "continue") {
                return true;
            }
            if (kind == "return") {
                const json_value* value = nl_member(*statement, "value");
                if (value != nullptr && !value->is_null()) {
                    return walk_expression(value, true, false);
                }
                return true;
            }
            if (kind == "expr_stmt") {
                return walk_expression(nl_member(*statement, "expr"), true, false);
            }
            fail("NL-AST", "canonical AST contains an unsupported statement kind: " + kind + ".");
            return false;
        }

        bool walk_function(const json_value& function) {
            if (!function.is_object()) {
                fail("NL-AST", "canonical AST function entry is not an object.");
                return false;
            }
            string qualified_name;
            if (!read_required_string(function, "qualified_name", qualified_name) ||
                !read_member_span(function, "span", facts_.span_)) {
                fail("NL-AST", "canonical AST function has no valid qualified_name/span.");
                return false;
            }
            facts_.qualified_name_ = qualified_name;
            facts_.source_file_ = facts_.span_.file_;
            const json_value* parameters = nl_member(function, "parameters");
            if (parameters == nullptr || !parameters->is_array()) {
                fail("NL-AST", "canonical AST function has no parameters array.");
                return false;
            }
            const json_array parameter_array = parameters->as_array();
            for (const json_value* parameter = parameter_array.begin(); parameter != parameter_array.end();
                 ++parameter) {
                if (parameter == nullptr || !parameter->is_object()) {
                    fail("NL-AST", "canonical AST function parameter is not an object.");
                    return false;
                }
                parameter_fact fact;
                canonical_type_info type;
                if (!read_required_string(*parameter, "name", fact.name_) ||
                    !read_member_type_info(*parameter, "type", type)) {
                    fail("NL-AST", "canonical AST function parameter has no valid name/type.");
                    return false;
                }
                fact.type_ = type;
                fact.measure_ok_ = measure_type_allowed(type);
                if (type.is_pointer_) {
                    pointer_parameter_fact pointer;
                    pointer.name_ = fact.name_;
                    pointer.element_type_ = type.pointee_name_;
                    pointer.pointee_const_ = type.pointee_const_;
                    facts_.pointer_parameters_.push_back(_NEFORCE move(pointer));
                }
                facts_.parameters_.push_back(_NEFORCE move(fact));
            }
            const json_value* body = nl_member(function, "body");
            if (body == nullptr || body->is_null() || !walk_statement(body)) {
                if (!failed_) {
                    fail("NL-AST", "canonical AST function has no valid body.");
                }
                return false;
            }
            return true;
        }
    };

    struct bundle_validator {
        const path& root_;
        const path& bundle_;
        const nl_profile_info& profile_;
        const nl_contract_info& contract_;
        const string& contract_relative_;
        const bool require_accepted_;
        const bool check_manifest_;
        nl_bundle_validation& result_;
        vector<nl_diagnostic>& diagnostics_;
        int& fatal_exit_;
        bool failed_ = false;

        bundle_validator(const path& root, const path& bundle, const nl_profile_info& profile,
                         const nl_contract_info& contract, const string& contract_relative, const bool require_accepted,
                         const bool check_manifest, nl_bundle_validation& result, vector<nl_diagnostic>& diagnostics,
                         int& fatal_exit) :
        root_(root),
        bundle_(bundle),
        profile_(profile),
        contract_(contract),
        contract_relative_(contract_relative),
        require_accepted_(require_accepted),
        check_manifest_(check_manifest),
        result_(result),
        diagnostics_(diagnostics),
        fatal_exit_(fatal_exit) {}

        void error(const char* code, const string& message, const string& rule = string()) {
            nl_add_diagnostic(diagnostics_, code, "error", message, result_.entry_function_, rule);
            failed_ = true;
        }

        void note(const char* code, const string& message, const string& rule = string()) {
            nl_add_diagnostic(diagnostics_, code, "note", message, result_.entry_function_, rule);
        }

        void io_error(const string& message) {
            error("NL-INPUT", message, "bundle");
            fatal_exit_ = 4;
        }

        bool shape(const json_value& object, const vector<string>& required, const vector<string>& allowed,
                   const string& label, const char* code, const string& rule) {
            if (!object.is_object()) {
                error(code, label + " must be a JSON object.", rule);
                return false;
            }
            string missing;
            if (!object_required_keys(object, required, missing)) {
                error(code, label + " is missing required member '" + missing + "'.", rule);
                return false;
            }
            string unknown;
            if (!object_only_keys(object, allowed, unknown)) {
                error(code, label + " contains unsupported member '" + unknown + "'.", rule);
                return false;
            }
            return true;
        }

        bool string_field(const json_value& object, const char* key, string& out, const string& label, const char* code,
                          const string& rule) {
            if (!read_required_string(object, key, out)) {
                error(code, label + " member '" + key + "' must be a string.", rule);
                return false;
            }
            return true;
        }

        bool bool_field(const json_value& object, const char* key, bool& out, const string& label, const char* code,
                        const string& rule) {
            if (!read_required_bool(object, key, out)) {
                error(code, label + " member '" + key + "' must be a boolean.", rule);
                return false;
            }
            return true;
        }

        bool object_field(const json_value& object, const char* key, const json_value*& out, const string& label,
                          const char* code, const string& rule) {
            out = nl_member(object, key);
            if (out == nullptr || !out->is_object()) {
                error(code, label + " member '" + key + "' must be an object.", rule);
                return false;
            }
            return true;
        }

        bool array_field(const json_value& object, const char* key, const json_value*& out, const string& label,
                         const char* code, const string& rule) {
            out = nl_member(object, key);
            if (out == nullptr || !out->is_array()) {
                error(code, label + " member '" + key + "' must be an array.", rule);
                return false;
            }
            return true;
        }

        bool sha_field(const json_value& object, const char* key, string& out, const string& label, const char* code,
                       const string& rule) {
            if (!read_required_string(object, key, out) || !valid_sha256_text(out)) {
                error(code, label + " member '" + key + "' must be a lowercase SHA-256.", rule);
                return false;
            }
            return true;
        }

        bool path_field(const json_value& object, const char* key, string& out, const string& label, const char* code,
                        const string& rule) {
            if (!read_required_string(object, key, out) || !valid_repo_relative_path(out)) {
                error(code, label + " member '" + key + "' must be a repository-relative POSIX path.", rule);
                return false;
            }
            return true;
        }

        void add_io_or_domain_error(const artifact_read_result& read, const string& relative, const char* code,
                                    const string& rule) {
            if (read.status_ == artifact_read_status::io_error) {
                io_error(relative + " cannot be read.");
            } else if (read.status_ == artifact_read_status::missing) {
                error(code, "bundle file is missing: " + relative + ".", rule);
            } else {
                error(code, relative + " is not valid JSON.", rule);
            }
        }

        bool check_object_required(const json_value& object, const vector<string>& required, const string& label,
                                   const char* code, const string& rule) {
            string missing;
            if (!object_required_keys(object, required, missing)) {
                error(code, label + " is missing required member '" + missing + "'.", rule);
                return false;
            }
            return true;
        }

        bool validate_canonical_root(const json_value& root) {
            const vector<string> required = {"schema_version", "status", "profile",     "tool",     "source",
                                             "contract",       "ast",    "diagnostics", "integrity"};
            const vector<string>& allowed = required;
            if (!shape(root, required, allowed, "canonical AST root", "NL-AST", "canonical_ast.root")) {
                return false;
            }
            string schema_version;
            string status;
            if (!string_field(root, "schema_version", schema_version, "canonical AST root", "NL-AST",
                              "canonical_ast.schema_version") ||
                !string_field(root, "status", status, "canonical AST root", "NL-AST", "canonical_ast.status")) {
                return false;
            }
            if (schema_version != canonical_schema_version) {
                error("NL-AST", "canonical AST schema_version is not 1.0.0.", "canonical_ast.schema_version");
                return false;
            }
            if (status != "accepted" && status != "rejected") {
                error("NL-AST", "canonical AST status must be accepted or rejected.", "canonical_ast.status");
                return false;
            }
            result_.accepted_ = status == "accepted";
            return true;
        }

        bool validate_profile(const json_value& root) {
            const json_value* profile_value = nullptr;
            if (!object_field(root, "profile", profile_value, "canonical AST root", "NL-AST",
                              "canonical_ast.profile")) {
                return false;
            }
            const vector<string> required = {"id", "version", "sha256"};
            if (!shape(*profile_value, required, required, "canonical AST profile", "NL-PROFILE",
                       "canonical_ast.profile")) {
                return false;
            }
            string id;
            string version;
            string sha256;
            if (!string_field(*profile_value, "id", id, "canonical AST profile", "NL-PROFILE",
                              "canonical_ast.profile") ||
                !string_field(*profile_value, "version", version, "canonical AST profile", "NL-PROFILE",
                              "canonical_ast.profile") ||
                !sha_field(*profile_value, "sha256", sha256, "canonical AST profile", "NL-PROFILE",
                           "canonical_ast.profile")) {
                return false;
            }
            if (id != profile_.id_ || version != profile_.version_ || sha256 != profile_.sha256_) {
                error("NL-PROFILE", "canonical AST profile does not match the loaded P1 profile.",
                      "canonical_ast.profile");
                return false;
            }
            return true;
        }

        bool validate_tool(const json_value& root) {
            const json_value* tool_value = nullptr;
            if (!object_field(root, "tool", tool_value, "canonical AST root", "NL-AST", "canonical_ast.tool")) {
                return false;
            }
            const vector<string> required = {"name", "version", "source_commit"};
            if (!shape(*tool_value, required, required, "canonical AST tool", "NL-AST", "canonical_ast.tool")) {
                return false;
            }
            string name;
            string version;
            string source_commit;
            if (!string_field(*tool_value, "name", name, "canonical AST tool", "NL-AST", "canonical_ast.tool") ||
                !string_field(*tool_value, "version", version, "canonical AST tool", "NL-AST", "canonical_ast.tool") ||
                !string_field(*tool_value, "source_commit", source_commit, "canonical AST tool", "NL-AST",
                              "canonical_ast.tool")) {
                return false;
            }
            if (name != "NexusLift" || version.empty() || source_commit.empty() || source_commit == "unknown") {
                error("NL-AST", "canonical AST tool identity is invalid.", "canonical_ast.tool");
                return false;
            }
            return true;
        }

        bool validate_source(const json_value& root) {
            const json_value* source_value = nullptr;
            if (!object_field(root, "source", source_value, "canonical AST root", "NL-AST", "canonical_ast.source")) {
                return false;
            }
            const vector<string> source_required = {"translation_unit", "files", "compile"};
            if (!shape(*source_value, source_required, source_required, "canonical AST source", "NL-AST",
                       "canonical_ast.source")) {
                return false;
            }
            const json_value* translation_unit = nullptr;
            if (!object_field(*source_value, "translation_unit", translation_unit, "canonical AST source", "NL-AST",
                              "canonical_ast.source")) {
                return false;
            }
            const vector<string> file_required = {"path", "sha256"};
            if (!shape(*translation_unit, file_required, file_required, "canonical AST translation_unit", "NL-AST",
                       "canonical_ast.source")) {
                return false;
            }
            string translation_path;
            string translation_sha;
            if (!path_field(*translation_unit, "path", translation_path, "canonical AST translation_unit", "NL-AST",
                            "canonical_ast.source") ||
                !sha_field(*translation_unit, "sha256", translation_sha, "canonical AST translation_unit", "NL-AST",
                           "canonical_ast.source")) {
                return false;
            }
            const json_value* files_value = nullptr;
            if (!array_field(*source_value, "files", files_value, "canonical AST source", "NL-AST",
                             "canonical_ast.source")) {
                return false;
            }
            const json_array files = files_value->as_array();
            if (files.empty()) {
                error("NL-AST", "canonical AST source.files must not be empty.", "canonical_ast.source");
                return false;
            }
            vector<string> seen_paths;
            bool translation_found = false;
            for (const json_value* file = files.begin(); file != files.end(); ++file) {
                if (file == nullptr || !file->is_object() ||
                    !shape(*file, file_required, file_required, "canonical AST source file", "NL-AST",
                           "canonical_ast.source")) {
                    return false;
                }
                string file_path;
                string file_sha;
                if (!path_field(*file, "path", file_path, "canonical AST source file", "NL-AST",
                                "canonical_ast.source") ||
                    !sha_field(*file, "sha256", file_sha, "canonical AST source file", "NL-AST",
                               "canonical_ast.source")) {
                    return false;
                }
                for (const string& seen: seen_paths) {
                    if (seen == file_path) {
                        error("NL-AST", "canonical AST source.files contains a duplicate path: " + file_path + ".",
                              "canonical_ast.source");
                        return false;
                    }
                }
                seen_paths.push_back(file_path);
                string actual_sha;
                artifact_read_result read_result;
                if (!hash_repo_file(root_, file_path, actual_sha, read_result)) {
                    if (read_result.status_ == artifact_read_status::io_error) {
                        io_error("source file cannot be read: " + file_path + ".");
                        return false;
                    }
                    error("NL-VALIDATION", "source file is missing or unreadable: " + file_path + ".",
                          "canonical_ast.source");
                    return false;
                }
                if (actual_sha != file_sha) {
                    error("NL-VALIDATION", "source file SHA-256 no longer matches: " + file_path + ".",
                          "canonical_ast.source");
                    return false;
                }
                if (file_path == translation_path) {
                    translation_found = true;
                    if (file_sha != translation_sha) {
                        error("NL-VALIDATION",
                              "translation_unit SHA-256 does not match the matching source.files entry.",
                              "canonical_ast.source");
                        return false;
                    }
                }
            }
            if (!translation_found) {
                error("NL-AST", "canonical AST source.files does not contain the translation unit.",
                      "canonical_ast.source");
                return false;
            }
            const json_value* compile_value = nullptr;
            if (!object_field(*source_value, "compile", compile_value, "canonical AST source", "NL-AST",
                              "canonical_ast.source")) {
                return false;
            }
            const vector<string> compile_required = {"clang_version", "target_triple", "cxx_standard", "flags",
                                                     "defines"};
            if (!shape(*compile_value, compile_required, compile_required, "canonical AST compile", "NL-AST",
                       "canonical_ast.source")) {
                return false;
            }
            string clang_version;
            string target_triple;
            string cxx_standard;
            if (!string_field(*compile_value, "clang_version", clang_version, "canonical AST compile", "NL-AST",
                              "canonical_ast.source") ||
                !string_field(*compile_value, "target_triple", target_triple, "canonical AST compile", "NL-AST",
                              "canonical_ast.source") ||
                !string_field(*compile_value, "cxx_standard", cxx_standard, "canonical AST compile", "NL-AST",
                              "canonical_ast.source")) {
                return false;
            }
            if (clang_version != profile_.clang_version_ || target_triple != profile_.target_triple_ ||
                cxx_standard != profile_.cxx_standard_) {
                error("NL-VALIDATION", "canonical AST compile recipe does not match the P1 profile target.",
                      "canonical_ast.source");
                return false;
            }
            const json_value* flags_value = nullptr;
            const json_value* defines_value = nullptr;
            if (!array_field(*compile_value, "flags", flags_value, "canonical AST compile", "NL-AST",
                             "canonical_ast.source") ||
                !array_field(*compile_value, "defines", defines_value, "canonical AST compile", "NL-AST",
                             "canonical_ast.source")) {
                return false;
            }
            vector<string> flags;
            vector<string> defines;
            const json_array flag_array = flags_value->as_array();
            for (const json_value* flag = flag_array.begin(); flag != flag_array.end(); ++flag) {
                string text;
                if (!nl_read_string(flag, text)) {
                    error("NL-AST", "canonical AST compile.flags contains a non-string value.", "canonical_ast.source");
                    return false;
                }
                flags.push_back(text);
            }
            const json_array define_array = defines_value->as_array();
            for (const json_value* define = define_array.begin(); define != define_array.end(); ++define) {
                string text;
                if (!nl_read_string(define, text)) {
                    error("NL-AST", "canonical AST compile.defines contains a non-string value.",
                          "canonical_ast.source");
                    return false;
                }
                defines.push_back(text);
            }
            for (const string& forbidden: profile_.forbidden_args_) {
                for (const string& flag: flags) {
                    if (flag == forbidden) {
                        error("NL-VALIDATION", "canonical AST compile.flags contains a forbidden flag: " + flag + ".",
                              "canonical_ast.source");
                        return false;
                    }
                }
            }
            for (const string& prefix: profile_.forbidden_prefixes_) {
                for (const string& flag: flags) {
                    if (nl_starts_with(flag, prefix.view())) {
                        error("NL-VALIDATION",
                              "canonical AST compile.flags contains a forbidden flag prefix: " + flag + ".",
                              "canonical_ast.source");
                        return false;
                    }
                }
            }
            return true;
        }

        bool validate_contract_metadata(const json_value& root) {
            const json_value* contract_value = nullptr;
            if (!object_field(root, "contract", contract_value, "canonical AST root", "NL-AST",
                              "canonical_ast.contract")) {
                return false;
            }
            const vector<string> required = {"schema_version", "sha256"};
            if (!shape(*contract_value, required, required, "canonical AST contract", "NL-AST",
                       "canonical_ast.contract")) {
                return false;
            }
            string schema_version;
            string sha256;
            if (!string_field(*contract_value, "schema_version", schema_version, "canonical AST contract", "NL-AST",
                              "canonical_ast.contract") ||
                !sha_field(*contract_value, "sha256", sha256, "canonical AST contract", "NL-AST",
                           "canonical_ast.contract")) {
                return false;
            }
            if (schema_version != contract_.schema_version_ || sha256 != contract_.sha256_) {
                error("NL-CONTRACT", "canonical AST contract reference does not match the supplied contract file.",
                      "canonical_ast.contract");
                return false;
            }
            return true;
        }

        bool validate_integrity(const json_value& root) {
            const json_value* integrity_value = nullptr;
            if (!object_field(root, "integrity", integrity_value, "canonical AST root", "NL-AST",
                              "canonical_ast.integrity")) {
                return false;
            }
            const vector<string> required = {"algorithm", "canonicalization", "sha256"};
            if (!shape(*integrity_value, required, required, "canonical AST integrity", "NL-AST",
                       "canonical_ast.integrity")) {
                return false;
            }
            string algorithm;
            string canonicalization;
            string sha256;
            if (!string_field(*integrity_value, "algorithm", algorithm, "canonical AST integrity", "NL-AST",
                              "canonical_ast.integrity") ||
                !string_field(*integrity_value, "canonicalization", canonicalization, "canonical AST integrity",
                              "NL-AST", "canonical_ast.integrity") ||
                !sha_field(*integrity_value, "sha256", sha256, "canonical AST integrity", "NL-AST",
                           "canonical_ast.integrity")) {
                return false;
            }
            if (algorithm != "sha256" || canonicalization != "RFC8785-JCS") {
                error("NL-AST", "canonical AST integrity algorithm/canonicalization is unsupported.",
                      "canonical_ast.integrity");
                return false;
            }
            const string computed = nl_jcs_sha256_without_integrity(root);
            if (computed.empty() || computed != sha256) {
                error("NL-AST", "canonical AST integrity SHA-256 does not match its content.",
                      "canonical_ast.integrity");
                return false;
            }
            return true;
        }

        bool validate_diagnostics(const json_value& root) {
            const json_value* diagnostics_value = nullptr;
            if (!array_field(root, "diagnostics", diagnostics_value, "canonical AST root", "NL-AST",
                             "canonical_ast.diagnostics")) {
                return false;
            }
            const json_array diagnostics = diagnostics_value->as_array();
            uint64_t errors = 0;
            for (const json_value* diagnostic = diagnostics.begin(); diagnostic != diagnostics.end(); ++diagnostic) {
                if (diagnostic == nullptr || !diagnostic->is_object()) {
                    error("NL-AST", "canonical AST diagnostics item is not an object.", "canonical_ast.diagnostics");
                    return false;
                }
                const vector<string> required = {"code", "severity", "message"};
                const vector<string> allowed = {"code", "severity", "message", "span", "function", "rule", "loop_id"};
                if (!shape(*diagnostic, required, allowed, "canonical AST diagnostic", "NL-AST",
                           "canonical_ast.diagnostics")) {
                    return false;
                }
                string code;
                string severity;
                string message;
                if (!string_field(*diagnostic, "code", code, "canonical AST diagnostic", "NL-AST",
                                  "canonical_ast.diagnostics") ||
                    !string_field(*diagnostic, "severity", severity, "canonical AST diagnostic", "NL-AST",
                                  "canonical_ast.diagnostics") ||
                    !string_field(*diagnostic, "message", message, "canonical AST diagnostic", "NL-AST",
                                  "canonical_ast.diagnostics")) {
                    return false;
                }
                if (severity != "error" && severity != "warning" && severity != "note") {
                    error("NL-AST", "canonical AST diagnostic severity is invalid.", "canonical_ast.diagnostics");
                    return false;
                }
                if (severity == "error") {
                    ++errors;
                }
            }
            if (result_.accepted_ && errors != 0) {
                error("NL-AST", "accepted canonical AST must not contain error diagnostics.",
                      "canonical_ast.diagnostics");
                return false;
            }
            if (!result_.accepted_ && errors == 0) {
                error("NL-AST", "rejected canonical AST must contain at least one error diagnostic.",
                      "canonical_ast.diagnostics");
                return false;
            }
            return true;
        }

        bool validate_rejected_rules() {
            const path lean_file = bundle_ / "canonical.ast.lean";
            if (lean_file.exists() || lean_file.is_file()) {
                error("NL-VALIDATION", "rejected bundle must not contain canonical.ast.lean.", "bundle.rejected");
                return false;
            }
            if (result_.has_manifest_) {
                error("NL-MANIFEST", "rejected bundle must not contain manifest.json.", "bundle.rejected");
                return false;
            }
            if (result_.has_lift_model_ || result_.has_lift_obligations_) {
                error("NL-VALIDATION", "rejected bundle must not contain lift model/obligation artifacts.",
                      "bundle.rejected");
                return false;
            }
            return true;
        }

        bool validate_lean_file(const string& integrity_sha256) {
            const path lean_file = bundle_ / "canonical.ast.lean";
            string lean_text;
            artifact_read_result read_result;
            if (!read_text_content(lean_file, lean_text, read_result)) {
                if (read_result.status_ == artifact_read_status::io_error) {
                    io_error("canonical.ast.lean cannot be read.");
                } else {
                    error("NL-VALIDATION", "accepted bundle is missing canonical.ast.lean.", "bundle.lean");
                }
                return false;
            }
            if (lean_text.empty()) {
                error("NL-VALIDATION", "canonical.ast.lean is empty.", "bundle.lean");
                return false;
            }
            const string json_binding = string("canonicalAstJsonSha256 := \"") + integrity_sha256 + "\"";
            if (lean_text.find(json_binding) == string::npos) {
                error("NL-VALIDATION", "canonical.ast.lean does not bind the canonical JSON integrity SHA-256.",
                      "bundle.lean");
                return false;
            }
            const string contract_binding = string("contract := { schemaVersion := \"") + contract_.schema_version_ +
                                            "\", sha256 := \"" + contract_.sha256_ + "\"";
            if (lean_text.find(contract_binding) == string::npos) {
                error("NL-VALIDATION", "canonical.ast.lean does not bind the supplied contract file SHA-256.",
                      "bundle.lean");
                return false;
            }
            if (lean_text.find("import NexusLift.P1.Contract") == string::npos ||
                lean_text.find("def program : NexusLift.P1.Program") == string::npos ||
                lean_text.find("def entryContract : NexusLift.P1.Contract") == string::npos) {
                error("NL-VALIDATION", "canonical.ast.lean is missing the trusted program/contract declarations.",
                      "bundle.lean");
                return false;
            }
            return true;
        }

        bool source_file_sha(const json_value& root, const string& file_path, string& sha256) {
            const json_value* source_value = nl_member(root, "source");
            if (source_value == nullptr || !source_value->is_object()) {
                return false;
            }
            const json_value* files_value = nl_member(*source_value, "files");
            if (files_value == nullptr || !files_value->is_array()) {
                return false;
            }
            const json_array files = files_value->as_array();
            for (const json_value* file = files.begin(); file != files.end(); ++file) {
                if (file == nullptr || !file->is_object()) {
                    continue;
                }
                string path;
                string file_sha;
                if (read_required_string(*file, "path", path) && path == file_path &&
                    read_required_string(*file, "sha256", file_sha)) {
                    sha256 = file_sha;
                    return true;
                }
            }
            return false;
        }

        bool validate_function_shape(const json_value& function, const size_t index) {
            const vector<string> required = {"qualified_name", "name",       "namespace",  "return_type", "parameters",
                                             "is_noexcept",    "specifiers", "attributes", "body",        "span"};
            const vector<string>& allowed = required;
            const string label = string("canonical AST function[") + to_string(static_cast<uint64_t>(index)) + "]";
            if (!shape(function, required, allowed, label, "NL-AST", "canonical_ast.function")) {
                return false;
            }
            string qualified_name;
            string name;
            if (!string_field(function, "qualified_name", qualified_name, label, "NL-AST", "canonical_ast.function") ||
                !string_field(function, "name", name, label, "NL-AST", "canonical_ast.function")) {
                return false;
            }
            if (!valid_qualified_name(qualified_name) || name.empty()) {
                error("NL-AST", label + " has an invalid qualified/name field.", "canonical_ast.function");
                return false;
            }
            const json_value* namespace_value = nullptr;
            const json_value* parameters_value = nullptr;
            const json_value* specifiers_value = nullptr;
            const json_value* attributes_value = nullptr;
            if (!array_field(function, "namespace", namespace_value, label, "NL-AST", "canonical_ast.function") ||
                !array_field(function, "parameters", parameters_value, label, "NL-AST", "canonical_ast.function") ||
                !array_field(function, "specifiers", specifiers_value, label, "NL-AST", "canonical_ast.function") ||
                !array_field(function, "attributes", attributes_value, label, "NL-AST", "canonical_ast.function")) {
                return false;
            }
            bool is_noexcept = false;
            if (!bool_field(function, "is_noexcept", is_noexcept, label, "NL-AST", "canonical_ast.function") ||
                !is_noexcept) {
                if (is_noexcept) {
                    error("NL-AST", label + " must be noexcept.", "canonical_ast.function");
                }
                return false;
            }
            const json_value* return_type = nullptr;
            if (!object_field(function, "return_type", return_type, label, "NL-AST", "canonical_ast.function")) {
                return false;
            }
            canonical_type_info return_info;
            if (!read_type_info(*return_type, return_info) || return_info.is_pointer_ || return_info.is_array_) {
                error("NL-AST", label + " has an unsupported return type.", "canonical_ast.function");
                return false;
            }
            const json_value* body_value = nullptr;
            if (!object_field(function, "body", body_value, label, "NL-AST", "canonical_ast.function")) {
                return false;
            }
            nl_source_span span;
            if (!read_member_span(function, "span", span)) {
                error("NL-AST", label + " has an invalid span.", "canonical_ast.function");
                return false;
            }
            const json_array parameters = parameters_value->as_array();
            for (const json_value* parameter = parameters.begin(); parameter != parameters.end(); ++parameter) {
                if (parameter == nullptr || !parameter->is_object()) {
                    error("NL-AST", label + " contains a non-object parameter.", "canonical_ast.function");
                    return false;
                }
                const vector<string> parameter_required = {"id", "name", "type", "is_const", "span"};
                const vector<string> parameter_allowed = {"id", "name", "type", "is_const", "span", "attributes"};
                if (!shape(*parameter, parameter_required, parameter_allowed, label + " parameter", "NL-AST",
                           "canonical_ast.function")) {
                    return false;
                }
                string parameter_name;
                bool parameter_const = false;
                if (!string_field(*parameter, "name", parameter_name, label + " parameter", "NL-AST",
                                  "canonical_ast.function") ||
                    !bool_field(*parameter, "is_const", parameter_const, label + " parameter", "NL-AST",
                                "canonical_ast.function")) {
                    return false;
                }
                if (parameter_name.empty()) {
                    error("NL-AST", label + " parameter name is empty.", "canonical_ast.function");
                    return false;
                }
                const json_value* parameter_type = nullptr;
                if (!object_field(*parameter, "type", parameter_type, label + " parameter", "NL-AST",
                                  "canonical_ast.function")) {
                    return false;
                }
                canonical_type_info parameter_info;
                if (!read_type_info(*parameter_type, parameter_info) || parameter_info.is_void_ ||
                    parameter_info.is_array_) {
                    error("NL-AST", label + " has an unsupported parameter type.", "canonical_ast.function");
                    return false;
                }
                nl_source_span parameter_span;
                if (!read_member_span(*parameter, "span", parameter_span)) {
                    error("NL-AST", label + " parameter has an invalid span.", "canonical_ast.function");
                    return false;
                }
            }
            return true;
        }

        bool collect_function_facts(const json_value& function, function_facts& facts) {
            ast_walker walker(facts);
            if (!walker.walk_function(function)) {
                error(walker.code_, walker.message_, "canonical_ast.function");
                return false;
            }
            return true;
        }

        bool validate_function_list(const vector<function_facts>& functions, const string& entry_function,
                                    size_t& entry_index) {
            vector<string> names;
            entry_index = 0;
            for (size_t index = 0; index < functions.size(); ++index) {
                const function_facts& function = functions[index];
                for (const string& seen: names) {
                    if (seen == function.qualified_name_) {
                        error("NL-VALIDATION",
                              "canonical AST functions contains a duplicate qualified name: " +
                                      function.qualified_name_ + ".",
                              "canonical_ast.closure");
                        return false;
                    }
                }
                names.push_back(function.qualified_name_);
                if (function.qualified_name_ == entry_function) {
                    entry_index = index;
                }
            }
            bool found = false;
            for (const string& name: names) {
                if (name == entry_function) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                error("NL-VALIDATION", "canonical AST entry_function is not present in ast.functions.",
                      "canonical_ast.closure");
                return false;
            }
            for (const function_facts& function: functions) {
                for (const string& callee: function.calls_) {
                    bool callee_found = false;
                    for (const string& name: names) {
                        if (name == callee) {
                            callee_found = true;
                            break;
                        }
                    }
                    if (!callee_found) {
                        error("NL-VALIDATION",
                              "canonical AST call closure is incomplete; call target '" + callee +
                                      "' is not in ast.functions.",
                              "canonical_ast.closure");
                        return false;
                    }
                }
            }
            vector<bool> reachable(functions.size(), false);
            vector<size_t> pending;
            reachable[entry_index] = true;
            pending.push_back(entry_index);
            for (size_t cursor = 0; cursor < pending.size(); ++cursor) {
                const function_facts& function = functions[pending[cursor]];
                for (const string& callee: function.calls_) {
                    for (size_t index = 0; index < functions.size(); ++index) {
                        if (functions[index].qualified_name_ == callee && !reachable[index]) {
                            reachable[index] = true;
                            pending.push_back(index);
                        }
                    }
                }
            }
            for (size_t index = 0; index < reachable.size(); ++index) {
                if (!reachable[index]) {
                    error("NL-VALIDATION",
                          "canonical AST functions contains an unreachable function: " +
                                  functions[index].qualified_name_ + ".",
                          "canonical_ast.closure");
                    return false;
                }
            }
            return true;
        }

        bool validate_measure(const nl_contract_measure& measure, const function_facts& entry, const loop_fact& loop) {
            switch (measure.kind_) {
                case nl_contract_measure_kind::literal:
                    return true;
                case nl_contract_measure_kind::parameter: {
                    bool found = false;
                    for (const parameter_fact& parameter: entry.parameters_) {
                        if (parameter.name_ == measure.name_) {
                            found = true;
                            if (!parameter.measure_ok_) {
                                error("NL-LOOP-CONTRACT",
                                      "loop measure parameter '" + measure.name_ +
                                              "' must have an allowed unsigned scalar type.",
                                      "contract.loops");
                                return false;
                            }
                            break;
                        }
                    }
                    if (!found) {
                        error("NL-LOOP-CONTRACT",
                              "loop measure references an unknown parameter '" + measure.name_ + ".", "contract.loops");
                        return false;
                    }
                    return true;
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
                        error("NL-LOOP-CONTRACT",
                              "loop measure local '" + measure.name_ + "' is not visible at the loop.",
                              "contract.loops");
                        return false;
                    }
                    const local_fact* local = nullptr;
                    if (!find_local(entry.locals_, measure.name_, local) || local == nullptr) {
                        error("NL-LOOP-CONTRACT", "loop measure local '" + measure.name_ + "' cannot be resolved.",
                              "contract.loops");
                        return false;
                    }
                    if (!local->measure_ok_) {
                        error("NL-LOOP-CONTRACT",
                              "loop measure local '" + measure.name_ + "' must have an allowed unsigned scalar type.",
                              "contract.loops");
                        return false;
                    }
                    return true;
                }
                case nl_contract_measure_kind::add:
                case nl_contract_measure_kind::sub:
                    if (measure.left_ == nullptr || measure.right_ == nullptr) {
                        error("NL-LOOP-CONTRACT", "loop measure binary node is missing an operand.", "contract.loops");
                        return false;
                    }
                    return validate_measure(*measure.left_, entry, loop) &&
                           validate_measure(*measure.right_, entry, loop);
            }
            error("NL-LOOP-CONTRACT", "loop measure kind is unsupported.", "contract.loops");
            return false;
        }

        bool validate_contract_semantics(const function_facts& entry) {
            if (contract_.profile_id_ != profile_.id_ || contract_.profile_version_ != profile_.version_ ||
                contract_.profile_sha256_ != profile_.sha256_) {
                error("NL-CONTRACT", "contract profile binding does not match the loaded P1 profile.",
                      "contract.profile");
                return false;
            }
            if (contract_.function_qualified_name_ != entry.qualified_name_ ||
                contract_.source_file_ != entry.source_file_ ||
                contract_.source_sha256_ != result_.entry_source_sha256_) {
                error("NL-CONTRACT", "contract function/profile/source binding does not match the accepted AST.",
                      "contract.function");
                return false;
            }
            vector<string> pointer_names;
            for (const pointer_parameter_fact& pointer: entry.pointer_parameters_) {
                pointer_names.push_back(pointer.name_);
            }
            vector<const nl_contract_region*> region_for_pointer(pointer_names.size(), nullptr);
            vector<string> seen_regions;
            for (const nl_contract_region& region: contract_.regions_) {
                bool parameter_found = false;
                const parameter_fact* parameter = nullptr;
                for (const parameter_fact& candidate: entry.parameters_) {
                    if (candidate.name_ == region.pointer_parameter_) {
                        parameter_found = true;
                        parameter = &candidate;
                        break;
                    }
                }
                if (!parameter_found || parameter == nullptr) {
                    error("NL-REGION",
                          "region references an unknown pointer parameter '" + region.pointer_parameter_ + "'.",
                          "contract.regions");
                    return false;
                }
                if (!parameter->type_.is_pointer_) {
                    error("NL-REGION", "region references a non-pointer parameter '" + region.pointer_parameter_ + "'.",
                          "contract.regions");
                    return false;
                }
                int pointer_index = -1;
                for (size_t index = 0; index < pointer_names.size(); ++index) {
                    if (pointer_names[index] == region.pointer_parameter_) {
                        pointer_index = static_cast<int>(index);
                        break;
                    }
                }
                if (pointer_index < 0) {
                    error("NL-REGION", "region references a parameter that is not a pointer parameter.",
                          "contract.regions");
                    return false;
                }
                for (const string& seen: seen_regions) {
                    if (seen == region.pointer_parameter_) {
                        error("NL-REGION",
                              "duplicate region for pointer parameter '" + region.pointer_parameter_ + "'.",
                              "contract.regions");
                        return false;
                    }
                }
                seen_regions.push_back(region.pointer_parameter_);
                region_for_pointer[static_cast<size_t>(pointer_index)] = &region;
                const pointer_parameter_fact& pointer = entry.pointer_parameters_[static_cast<size_t>(pointer_index)];
                if (region.element_type_ != pointer.element_type_) {
                    error("NL-REGION",
                          "region element_type does not match pointer parameter '" + region.pointer_parameter_ + "'.",
                          "contract.regions");
                    return false;
                }
                if (pointer.pointee_const_ && region.access_ != "read") {
                    error("NL-REGION",
                          "region for const pointer parameter '" + region.pointer_parameter_ +
                                  "' must have access read.",
                          "contract.regions");
                    return false;
                }
                if (region.length_is_parameter_) {
                    bool length_found = false;
                    for (const parameter_fact& candidate: entry.parameters_) {
                        if (candidate.name_ == region.length_parameter_) {
                            length_found = true;
                            if (!candidate.type_.is_scalar_ || candidate.type_.scalar_name_ != "uint64") {
                                error("NL-REGION",
                                      "region length parameter '" + region.length_parameter_ +
                                              "' must have canonical type uint64.",
                                      "contract.regions");
                                return false;
                            }
                            break;
                        }
                    }
                    if (!length_found) {
                        error("NL-REGION",
                              "region length references unknown parameter '" + region.length_parameter_ + "'.",
                              "contract.regions");
                        return false;
                    }
                }
            }
            for (size_t index = 0; index < pointer_names.size(); ++index) {
                if (region_for_pointer[index] == nullptr) {
                    error("NL-REGION", "missing region for pointer parameter '" + pointer_names[index] + "'.",
                          "contract.regions");
                    return false;
                }
                const nl_contract_region* region = region_for_pointer[index];
                bool actual_read = false;
                bool actual_write = false;
                for (const pointer_access_fact& access: entry.pointer_accesses_) {
                    if (access.name_ == pointer_names[index]) {
                        actual_read = access.read_;
                        actual_write = access.write_;
                        break;
                    }
                }
                if (region->access_ == "read" && actual_write) {
                    error("NL-REGION",
                          "contract access read for pointer parameter '" + pointer_names[index] +
                                  "' does not allow the observed write access.",
                          "contract.regions");
                    return false;
                }
                if (region->access_ == "write" && actual_read) {
                    error("NL-REGION",
                          "contract access write for pointer parameter '" + pointer_names[index] +
                                  "' does not allow the observed read access.",
                          "contract.regions");
                    return false;
                }
            }
            for (const pointer_access_fact& access: entry.pointer_accesses_) {
                bool known = false;
                for (const string& name: pointer_names) {
                    if (name == access.name_) {
                        known = true;
                        break;
                    }
                }
                if (!known) {
                    error("NL-REGION",
                          "canonical AST contains an access to an unknown pointer parameter '" + access.name_ + "'.",
                          "contract.regions");
                    return false;
                }
            }
            vector<string> seen_alias_pairs;
            for (const nl_contract_alias& alias: contract_.aliasing_) {
                int left_index = -1;
                int right_index = -1;
                for (size_t index = 0; index < pointer_names.size(); ++index) {
                    if (pointer_names[index] == alias.left_) {
                        left_index = static_cast<int>(index);
                    }
                    if (pointer_names[index] == alias.right_) {
                        right_index = static_cast<int>(index);
                    }
                }
                if (left_index < 0 || right_index < 0) {
                    error("NL-ALIAS", "aliasing entry references an unknown pointer parameter.", "contract.aliasing");
                    return false;
                }
                if (left_index == right_index) {
                    error("NL-ALIAS", "aliasing entry must relate two distinct pointer parameters.",
                          "contract.aliasing");
                    return false;
                }
                const int low = left_index < right_index ? left_index : right_index;
                const int high = left_index < right_index ? right_index : left_index;
                const string key = to_string(static_cast<uint64_t>(low)) + ":" + to_string(static_cast<uint64_t>(high));
                for (const string& seen: seen_alias_pairs) {
                    if (seen == key) {
                        error("NL-ALIAS", "duplicate aliasing entry for the same pointer parameter pair.",
                              "contract.aliasing");
                        return false;
                    }
                }
                seen_alias_pairs.push_back(key);
                if (alias.relation_ == "may_alias") {
                    const nl_contract_region* left_region = region_for_pointer[static_cast<size_t>(left_index)];
                    const nl_contract_region* right_region = region_for_pointer[static_cast<size_t>(right_index)];
                    if (left_region == nullptr || right_region == nullptr) {
                        error("NL-ALIAS", "may_alias requires declared regions for both pointer parameters.",
                              "contract.aliasing");
                        return false;
                    }
                    if (left_region->access_ != "read" || right_region->access_ != "read") {
                        error("NL-ALIAS", "may_alias is only allowed between two read-only regions.",
                              "contract.aliasing");
                        return false;
                    }
                }
            }
            for (size_t left = 0; left < pointer_names.size(); ++left) {
                for (size_t right = left + 1; right < pointer_names.size(); ++right) {
                    const string key =
                            to_string(static_cast<uint64_t>(left)) + ":" + to_string(static_cast<uint64_t>(right));
                    bool found = false;
                    for (const string& seen: seen_alias_pairs) {
                        if (seen == key) {
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        error("NL-ALIAS",
                              "missing aliasing relation for pointer parameter pair '" + pointer_names[left] +
                                      "' and '" + pointer_names[right] + "'.",
                              "contract.aliasing");
                        return false;
                    }
                }
            }
            vector<string> seen_loop_ids;
            for (const nl_contract_loop& contract_loop: contract_.loops_) {
                const loop_fact* loop = nullptr;
                for (const loop_fact& candidate: entry.loops_) {
                    if (candidate.loop_id_ == contract_loop.loop_id_) {
                        loop = &candidate;
                        break;
                    }
                }
                if (loop == nullptr) {
                    error("NL-LOOP-CONTRACT", "contract references unknown loop '" + contract_loop.loop_id_ + "'.",
                          "contract.loops");
                    return false;
                }
                for (const string& seen: seen_loop_ids) {
                    if (seen == contract_loop.loop_id_) {
                        error("NL-LOOP-CONTRACT", "duplicate contract entry for loop '" + contract_loop.loop_id_ + "'.",
                              "contract.loops");
                        return false;
                    }
                }
                seen_loop_ids.push_back(contract_loop.loop_id_);
                if (!same_span(contract_loop.span_, loop->span_)) {
                    error("NL-LOOP-CONTRACT", "contract loop source_span does not match the canonical loop span.",
                          "contract.loops");
                    return false;
                }
                if (!validate_measure(contract_loop.measure_, entry, *loop)) {
                    return false;
                }
            }
            for (const loop_fact& loop: entry.loops_) {
                bool found = false;
                for (const string& seen: seen_loop_ids) {
                    if (seen == loop.loop_id_) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    error("NL-LOOP-CONTRACT", "missing contract entry for loop '" + loop.loop_id_ + "'.",
                          "contract.loops");
                    return false;
                }
            }
            return true;
        }

        bool validate_accepted_ast() {
            const json_value& root = result_.canonical_document_.root();
            const json_value* ast_value = nl_member(root, "ast");
            if (ast_value == nullptr || !ast_value->is_object()) {
                error("NL-AST", "accepted canonical AST must contain an ast object.", "canonical_ast.ast");
                return false;
            }
            const vector<string> ast_required = {"entry_function", "functions", "structs", "constants"};
            if (!shape(*ast_value, ast_required, ast_required, "canonical AST ast", "NL-AST", "canonical_ast.ast")) {
                return false;
            }
            string entry_function;
            if (!string_field(*ast_value, "entry_function", entry_function, "canonical AST ast", "NL-AST",
                              "canonical_ast.ast") ||
                !valid_qualified_name(entry_function)) {
                error("NL-AST", "accepted canonical AST has an invalid entry_function.", "canonical_ast.ast");
                return false;
            }
            const json_value* functions_value = nullptr;
            const json_value* structs_value = nullptr;
            const json_value* constants_value = nullptr;
            if (!array_field(*ast_value, "functions", functions_value, "canonical AST ast", "NL-AST",
                             "canonical_ast.ast") ||
                !array_field(*ast_value, "structs", structs_value, "canonical AST ast", "NL-AST",
                             "canonical_ast.ast") ||
                !array_field(*ast_value, "constants", constants_value, "canonical AST ast", "NL-AST",
                             "canonical_ast.ast")) {
                return false;
            }
            const json_array functions = functions_value->as_array();
            if (functions.empty()) {
                error("NL-AST", "accepted canonical AST ast.functions must not be empty.", "canonical_ast.ast");
                return false;
            }
            const json_array structs = structs_value->as_array();
            for (const json_value* item = structs.begin(); item != structs.end(); ++item) {
                if (item == nullptr || !item->is_object()) {
                    error("NL-AST", "canonical AST structs contains a non-object item.", "canonical_ast.ast");
                    return false;
                }
            }
            const json_array constants = constants_value->as_array();
            for (const json_value* item = constants.begin(); item != constants.end(); ++item) {
                if (item == nullptr || !item->is_object()) {
                    error("NL-AST", "canonical AST constants contains a non-object item.", "canonical_ast.ast");
                    return false;
                }
            }
            vector<function_facts> facts;
            result_.function_names_.clear();
            size_t function_index = 0;
            for (const json_value* function = functions.begin(); function != functions.end(); ++function) {
                if (function == nullptr || !validate_function_shape(*function, function_index)) {
                    return false;
                }
                function_facts function_fact;
                if (!collect_function_facts(*function, function_fact)) {
                    return false;
                }
                result_.function_names_.push_back(function_fact.qualified_name_);
                facts.push_back(_NEFORCE move(function_fact));
                ++function_index;
            }
            size_t entry_index = 0;
            if (!validate_function_list(facts, entry_function, entry_index)) {
                return false;
            }
            const function_facts& entry = facts[entry_index];
            string entry_source_sha;
            if (!source_file_sha(root, entry.source_file_, entry_source_sha)) {
                error("NL-VALIDATION", "accepted canonical AST entry function source is not present in source.files.",
                      "canonical_ast.ast");
                return false;
            }
            result_.entry_function_ = entry_function;
            result_.entry_source_file_ = entry.source_file_;
            result_.entry_source_sha256_ = entry_source_sha;
            if (!validate_contract_semantics(entry)) {
                return false;
            }
            const json_value* integrity_value = nl_member(root, "integrity");
            string integrity_sha;
            if (integrity_value == nullptr || !integrity_value->is_object() ||
                !read_required_string(*integrity_value, "sha256", integrity_sha)) {
                error("NL-AST", "canonical AST integrity is unavailable.", "canonical_ast.integrity");
                return false;
            }
            if (!validate_lean_file(integrity_sha)) {
                return false;
            }
            if (result_.function_names_.size() > 1) {
                note("NL-VALIDATION",
                     "canonical AST call closure contains " +
                             to_string(static_cast<uint64_t>(result_.function_names_.size())) +
                             " functions; only the entry function contract is bound in this milestone "
                             "(known callee contract coverage limitation).",
                     "bundle.closure");
            }
            return true;
        }

        bool check_hash_item(const json_value& item, const string& label, const string& rule,
                             const vector<string>& allowed_roles, const bool is_output, string& role, string& path,
                             string& sha256) {
            const vector<string> required = {"role", "path", "sha256"};
            const vector<string> allowed = {"role", "path", "sha256", "schema_version"};
            if (!shape(item, required, allowed, label, "NL-MANIFEST", rule)) {
                return false;
            }
            if (!string_field(item, "role", role, label, "NL-MANIFEST", rule) ||
                !path_field(item, "path", path, label, "NL-MANIFEST", rule) ||
                !sha_field(item, "sha256", sha256, label, "NL-MANIFEST", rule)) {
                return false;
            }
            bool role_allowed = false;
            for (const string& candidate: allowed_roles) {
                if (candidate == role) {
                    role_allowed = true;
                    break;
                }
            }
            if (!role_allowed) {
                error("NL-MANIFEST", label + " has an unsupported role '" + role + "'.", rule);
                return false;
            }
            const json_value* schema_version = nl_member(item, "schema_version");
            if (schema_version != nullptr) {
                string version;
                if (!nl_read_string(schema_version, version) || version.empty()) {
                    error("NL-MANIFEST", label + " schema_version must be a non-empty string.", rule);
                    return false;
                }
            }
            if (is_output) {
                const string relative = result_.bundle_relative_ + "/";
                if (!nl_starts_with(path, relative.view())) {
                    error("NL-MANIFEST", label + " path is outside the bundle: " + path + ".", rule);
                    return false;
                }
            }
            if (path == result_.manifest_relative_) {
                error("NL-MANIFEST", label + " must not reference manifest.json itself.", rule);
                return false;
            }
            string actual_sha;
            artifact_read_result read_result;
            if (!hash_repo_file(root_, path, actual_sha, read_result)) {
                if (read_result.status_ == artifact_read_status::io_error) {
                    io_error(label + " file cannot be read: " + path + ".");
                } else {
                    error("NL-MANIFEST", label + " file is missing or unreadable: " + path + ".", rule);
                }
                return false;
            }
            if (actual_sha != sha256) {
                error("NL-MANIFEST", label + " SHA-256 does not match the actual file: " + path + ".", rule);
                return false;
            }
            return true;
        }

        static bool role_path_matches_output(const string& role, const string& path, const string& canonical_json,
                                             const string& canonical_lean, const string& bundle_relative) {
            if (role == "canonical_ast") {
                return path == canonical_json;
            }
            if (role == "canonical_ast_lean") {
                return path == canonical_lean;
            }
            if (role == "lean_model") {
                return path == join_repo_path(bundle_relative, "lift.model.lean");
            }
            if (role == "translation_obligations") {
                return path == join_repo_path(bundle_relative, "lift.obligations.lean");
            }
            if (role == "validation_report") {
                return path == join_repo_path(bundle_relative, "validation_report.json");
            }
            if (role == "check_report") {
                return path == join_repo_path(bundle_relative, "check_report.json");
            }
            if (role == "diagnostics") {
                return path == join_repo_path(bundle_relative, "diagnostics.json");
            }
            return role == "other";
        }

        static bool role_path_matches_input(const string& role, const string& path, const string& canonical_json,
                                            const string& contract_relative) {
            if (role == "contract") {
                return path == contract_relative;
            }
            if (role == "canonical_ast") {
                return path == canonical_json;
            }
            return role == "proof" || role == "other";
        }

        bool validate_manifest_items(const json_value& root, const bool is_output) {
            const char* key = is_output ? "outputs" : "inputs";
            const json_value* items_value = nullptr;
            if (!array_field(root, key, items_value, "manifest root", "NL-MANIFEST", "manifest")) {
                return false;
            }
            const json_array items = items_value->as_array();
            if (is_output && items.empty()) {
                error("NL-MANIFEST", "manifest outputs must not be empty.", "manifest.outputs");
                return false;
            }
            const vector<string> input_roles = {"contract", "canonical_ast", "proof", "other"};
            const vector<string> output_roles = {
                    "canonical_ast",     "canonical_ast_lean", "lean_model",  "translation_obligations",
                    "validation_report", "check_report",       "diagnostics", "other"};
            vector<string> seen_paths;
            bool contract_input = false;
            bool canonical_ast_output = false;
            bool canonical_ast_lean_output = false;
            for (const json_value* item = items.begin(); item != items.end(); ++item) {
                string role;
                string path;
                string sha256;
                const string label = string("manifest ") + key + " item";
                if (!check_hash_item(*item, label, "manifest." + string(key), is_output ? output_roles : input_roles,
                                     is_output, role, path, sha256)) {
                    return false;
                }
                for (const string& seen: seen_paths) {
                    if (seen == path) {
                        error("NL-MANIFEST", string("manifest ") + key + " contains a duplicate path: " + path + ".",
                              "manifest." + string(key));
                        return false;
                    }
                }
                seen_paths.push_back(path);
                if (is_output) {
                    if (!role_path_matches_output(role, path, result_.canonical_json_relative_,
                                                  result_.canonical_lean_relative_, result_.bundle_relative_)) {
                        error("NL-MANIFEST", "manifest output role '" + role + "' does not match path '" + path + "'.",
                              "manifest.outputs");
                        return false;
                    }
                    if (role == "canonical_ast") {
                        canonical_ast_output = true;
                    }
                    if (role == "canonical_ast_lean") {
                        canonical_ast_lean_output = true;
                    }
                } else {
                    if (!role_path_matches_input(role, path, result_.canonical_json_relative_, contract_relative_)) {
                        error("NL-MANIFEST", "manifest input role '" + role + "' does not match path '" + path + "'.",
                              "manifest.inputs");
                        return false;
                    }
                    if (role == "contract") {
                        if (path != contract_relative_ || sha256 != contract_.sha256_) {
                            error("NL-MANIFEST", "manifest contract input does not match the supplied contract.",
                                  "manifest.inputs");
                            return false;
                        }
                        contract_input = true;
                    }
                }
            }
            if (is_output) {
                if (!canonical_ast_output || !canonical_ast_lean_output) {
                    error("NL-MANIFEST", "manifest outputs must include canonical_ast and canonical_ast_lean roles.",
                          "manifest.outputs");
                    return false;
                }
                if (result_.has_lift_model_ && !contains_output_role(items, "lean_model")) {
                    error("NL-MANIFEST", "manifest does not list existing lift.model.lean.", "manifest.outputs");
                    return false;
                }
                if (result_.has_lift_obligations_ && !contains_output_role(items, "translation_obligations")) {
                    error("NL-MANIFEST", "manifest does not list existing lift.obligations.lean.", "manifest.outputs");
                    return false;
                }
                if (result_.has_validation_report_ && !contains_output_role(items, "validation_report")) {
                    error("NL-MANIFEST", "manifest does not list existing validation_report.json.", "manifest.outputs");
                    return false;
                }
                if (result_.has_check_report_ && !contains_output_role(items, "check_report")) {
                    error("NL-MANIFEST", "manifest does not list existing check_report.json.", "manifest.outputs");
                    return false;
                }
                if (result_.has_diagnostics_ && !contains_output_role(items, "diagnostics")) {
                    error("NL-MANIFEST", "manifest does not list existing diagnostics.json.", "manifest.outputs");
                    return false;
                }
            } else if (!contract_input) {
                error("NL-MANIFEST", "manifest inputs must include the supplied contract.", "manifest.inputs");
                return false;
            }
            return true;
        }

        static bool contains_output_role(const json_array& items, const string& role) {
            for (const json_value* item = items.begin(); item != items.end(); ++item) {
                if (item == nullptr || !item->is_object()) {
                    continue;
                }
                string item_role;
                if (read_required_string(*item, "role", item_role) && item_role == role) {
                    return true;
                }
            }
            return false;
        }

        bool validate_manifest_tool(const json_value& root) {
            const json_value* tool_value = nullptr;
            if (!object_field(root, "tool", tool_value, "manifest root", "NL-MANIFEST", "manifest")) {
                return false;
            }
            const vector<string> required = {"name", "version", "source_commit"};
            if (!shape(*tool_value, required, required, "manifest tool", "NL-MANIFEST", "manifest.tool")) {
                return false;
            }
            string name;
            string version;
            string source_commit;
            if (!string_field(*tool_value, "name", name, "manifest tool", "NL-MANIFEST", "manifest.tool") ||
                !string_field(*tool_value, "version", version, "manifest tool", "NL-MANIFEST", "manifest.tool") ||
                !string_field(*tool_value, "source_commit", source_commit, "manifest tool", "NL-MANIFEST",
                              "manifest.tool")) {
                return false;
            }
            if (name != "NexusLift" || version.empty() || source_commit.empty() || source_commit == "unknown") {
                error("NL-MANIFEST", "manifest tool identity is invalid.", "manifest.tool");
                return false;
            }
            return true;
        }

        bool validate_manifest_identity(const json_value& root) {
            string schema_version;
            string artifact_class;
            if (!string_field(root, "schema_version", schema_version, "manifest root", "NL-MANIFEST", "manifest") ||
                !string_field(root, "artifact_class", artifact_class, "manifest root", "NL-MANIFEST", "manifest")) {
                return false;
            }
            if (schema_version != manifest_schema_version) {
                error("NL-MANIFEST", "manifest schema_version is not 1.0.0.", "manifest");
                return false;
            }
            if (artifact_class != "candidate") {
                error("NL-MANIFEST", "manifest artifact_class must be candidate.", "manifest");
                return false;
            }
            const json_value* notes = nl_member(root, "notes");
            if (notes != nullptr && !notes->is_string()) {
                error("NL-MANIFEST", "manifest notes must be a string.", "manifest");
                return false;
            }
            return true;
        }

        bool validate_manifest_profile_source_function(const json_value& root) {
            const json_value* manifest_profile = nl_member(root, "profile");
            const json_value* canonical_profile = nl_member(result_.canonical_document_.root(), "profile");
            if (manifest_profile == nullptr || canonical_profile == nullptr ||
                !json_values_equal(*manifest_profile, *canonical_profile)) {
                error("NL-MANIFEST", "manifest profile does not match the canonical AST profile.", "manifest.profile");
                return false;
            }
            const json_value* manifest_source = nl_member(root, "source");
            const json_value* canonical_source = nl_member(result_.canonical_document_.root(), "source");
            if (manifest_source == nullptr || canonical_source == nullptr ||
                !json_values_equal(*manifest_source, *canonical_source)) {
                error("NL-MANIFEST", "manifest source does not match the canonical AST source.", "manifest.source");
                return false;
            }
            const json_value* manifest_function = nl_member(root, "function");
            if (manifest_function == nullptr || !manifest_function->is_object()) {
                error("NL-MANIFEST", "manifest function must be an object.", "manifest.function");
                return false;
            }
            const vector<string> function_required = {"qualified_name", "source_file", "source_sha256"};
            if (!shape(*manifest_function, function_required, function_required, "manifest function", "NL-MANIFEST",
                       "manifest.function")) {
                return false;
            }
            string qualified_name;
            string source_file;
            string source_sha256;
            if (!string_field(*manifest_function, "qualified_name", qualified_name, "manifest function", "NL-MANIFEST",
                              "manifest.function") ||
                !path_field(*manifest_function, "source_file", source_file, "manifest function", "NL-MANIFEST",
                            "manifest.function") ||
                !sha_field(*manifest_function, "source_sha256", source_sha256, "manifest function", "NL-MANIFEST",
                           "manifest.function")) {
                return false;
            }
            if (qualified_name != result_.entry_function_ || source_file != result_.entry_source_file_ ||
                source_sha256 != result_.entry_source_sha256_) {
                error("NL-MANIFEST", "manifest function does not match the canonical AST entry function.",
                      "manifest.function");
                return false;
            }
            return true;
        }

        bool validate_manifest_contract(const json_value& root) {
            const json_value* contract_value = nl_member(root, "contract");
            if (contract_value == nullptr || !contract_value->is_object()) {
                error("NL-MANIFEST", "manifest contract must be an object.", "manifest.contract");
                return false;
            }
            const vector<string> required = {"schema_version", "path", "sha256"};
            if (!shape(*contract_value, required, required, "manifest contract", "NL-MANIFEST", "manifest.contract")) {
                return false;
            }
            string schema_version;
            string path;
            string sha256;
            if (!string_field(*contract_value, "schema_version", schema_version, "manifest contract", "NL-MANIFEST",
                              "manifest.contract") ||
                !path_field(*contract_value, "path", path, "manifest contract", "NL-MANIFEST", "manifest.contract") ||
                !sha_field(*contract_value, "sha256", sha256, "manifest contract", "NL-MANIFEST",
                           "manifest.contract")) {
                return false;
            }
            if (schema_version != contract_.schema_version_ || path != contract_relative_ ||
                sha256 != contract_.sha256_) {
                error("NL-MANIFEST", "manifest contract does not match the supplied contract.", "manifest.contract");
                return false;
            }
            return true;
        }

        bool validate_manifest_functions(const json_value& root) {
            const json_value* functions_value = nullptr;
            if (!array_field(root, "functions", functions_value, "manifest root", "NL-MANIFEST", "manifest")) {
                return false;
            }
            const json_array functions = functions_value->as_array();
            if (functions.size() != result_.function_names_.size()) {
                error("NL-MANIFEST", "manifest functions do not match the canonical AST function closure.",
                      "manifest.functions");
                return false;
            }
            size_t index = 0;
            for (const json_value* function = functions.begin(); function != functions.end(); ++function, ++index) {
                string name;
                if (!nl_read_string(function, name) || name != result_.function_names_[index]) {
                    error("NL-MANIFEST", "manifest functions do not match the canonical AST function closure.",
                          "manifest.functions");
                    return false;
                }
            }
            return true;
        }

        bool validate_manifest_integrity(const json_value& root) {
            const json_value* integrity_value = nl_member(root, "integrity");
            if (integrity_value == nullptr || !integrity_value->is_object()) {
                error("NL-MANIFEST", "manifest integrity must be an object.", "manifest.integrity");
                return false;
            }
            const vector<string> required = {"algorithm", "canonicalization", "sha256"};
            if (!shape(*integrity_value, required, required, "manifest integrity", "NL-MANIFEST",
                       "manifest.integrity")) {
                return false;
            }
            string algorithm;
            string canonicalization;
            string sha256;
            if (!string_field(*integrity_value, "algorithm", algorithm, "manifest integrity", "NL-MANIFEST",
                              "manifest.integrity") ||
                !string_field(*integrity_value, "canonicalization", canonicalization, "manifest integrity",
                              "NL-MANIFEST", "manifest.integrity") ||
                !sha_field(*integrity_value, "sha256", sha256, "manifest integrity", "NL-MANIFEST",
                           "manifest.integrity")) {
                return false;
            }
            if (algorithm != "sha256" || canonicalization != "RFC8785-JCS") {
                error("NL-MANIFEST", "manifest integrity algorithm/canonicalization is unsupported.",
                      "manifest.integrity");
                return false;
            }
            const string computed = nl_jcs_sha256_without_integrity(root);
            if (computed.empty() || computed != sha256) {
                error("NL-MANIFEST", "manifest integrity SHA-256 does not match its content.", "manifest.integrity");
                return false;
            }
            return true;
        }

        bool validate_manifest() {
            const path manifest_file = bundle_ / "manifest.json";
            json_document document;
            artifact_read_result read_result;
            if (!parse_json_text(manifest_file, document, read_result)) {
                if (read_result.status_ == artifact_read_status::io_error) {
                    io_error("manifest.json cannot be read.");
                } else {
                    error("NL-MANIFEST", "manifest.json is missing or not valid JSON.", "manifest");
                }
                return false;
            }
            result_.manifest_document_ = _NEFORCE move(document);
            const json_value& root = result_.manifest_document_.root();
            const vector<string> required = {"schema_version", "artifact_class", "tool",     "profile",
                                             "function",       "source",         "contract", "functions",
                                             "inputs",         "outputs",        "integrity"};
            const vector<string> allowed = {"schema_version", "artifact_class", "tool",      "profile",
                                            "function",       "source",         "contract",  "functions",
                                            "inputs",         "outputs",        "integrity", "notes"};
            if (!shape(root, required, allowed, "manifest root", "NL-MANIFEST", "manifest")) {
                return false;
            }
            if (!validate_manifest_identity(root) || !validate_manifest_tool(root) ||
                !validate_manifest_profile_source_function(root) || !validate_manifest_contract(root) ||
                !validate_manifest_functions(root) || !validate_manifest_items(root, false) ||
                !validate_manifest_items(root, true) || !validate_manifest_integrity(root)) {
                return false;
            }
            return true;
        }

        void set_file_flags() {
            result_.has_manifest_ = (bundle_ / "manifest.json").exists();
            result_.has_lift_model_ = (bundle_ / "lift.model.lean").is_file();
            result_.has_lift_obligations_ = (bundle_ / "lift.obligations.lean").is_file();
            result_.has_validation_report_ = (bundle_ / "validation_report.json").is_file();
            result_.has_check_report_ = (bundle_ / "check_report.json").is_file();
            result_.has_diagnostics_ = (bundle_ / "diagnostics.json").is_file();
        }

        bool validate() {
            string bundle_relative;
            if (!nl_to_repo_relative(root_, bundle_, bundle_relative) || bundle_relative.empty()) {
                error("NL-INPUT", "bundle directory is not inside the repository root.", "bundle");
                return false;
            }
            result_.bundle_relative_ = bundle_relative;
            result_.canonical_json_relative_ = join_repo_path(bundle_relative, "canonical.ast.json");
            result_.canonical_lean_relative_ = join_repo_path(bundle_relative, "canonical.ast.lean");
            result_.manifest_relative_ = join_repo_path(bundle_relative, "manifest.json");
            result_.contract_relative_ = contract_relative_;
            set_file_flags();
            json_document document;
            artifact_read_result read_result;
            const path canonical_file = bundle_ / "canonical.ast.json";
            if (!parse_json_text(canonical_file, document, read_result)) {
                if (read_result.status_ == artifact_read_status::io_error) {
                    io_error("canonical.ast.json cannot be read.");
                } else if (read_result.status_ == artifact_read_status::missing) {
                    error("NL-AST", "bundle is missing canonical.ast.json.", "bundle.canonical_ast");
                } else {
                    error("NL-AST", "canonical.ast.json is not valid JSON.", "bundle.canonical_ast");
                }
                return false;
            }
            result_.canonical_document_ = _NEFORCE move(document);
            const json_value& root = result_.canonical_document_.root();
            if (!validate_canonical_root(root) || !validate_profile(root) || !validate_tool(root) ||
                !validate_source(root) || !validate_contract_metadata(root) || !validate_integrity(root) ||
                !validate_diagnostics(root)) {
                return false;
            }
            if (result_.accepted_) {
                if (!validate_accepted_ast()) {
                    return false;
                }
                if (check_manifest_ && result_.has_manifest_) {
                    if (!validate_manifest()) {
                        return false;
                    }
                }
            } else {
                if (!validate_rejected_rules()) {
                    return false;
                }
                if (require_accepted_) {
                    error("NL-VALIDATION", "manifest generation requires an accepted canonical AST.", "bundle");
                    return false;
                }
            }
            return !failed_;
        }

        bool append_manifest_output(json_builder& builder, const string& role, const string& relative,
                                    const string* schema_version) {
            string sha256;
            artifact_read_result read_result;
            if (!hash_repo_file(root_, relative, sha256, read_result)) {
                if (read_result.status_ == artifact_read_status::io_error) {
                    io_error("bundle artifact cannot be read: " + relative + ".");
                } else {
                    error("NL-MANIFEST", "bundle artifact is missing or unreadable: " + relative + ".",
                          "manifest.outputs");
                }
                return false;
            }
            builder.begin_object().key("role").value(role).key("path").value(relative).key("sha256").value(sha256);
            if (schema_version != nullptr) {
                builder.key("schema_version").value(*schema_version);
            }
            builder.end_object();
            return true;
        }

        bool build_manifest(string& manifest_text, string& manifest_relative) {
            if (!result_.accepted_) {
                error("NL-MANIFEST", "manifest generation requires an accepted canonical AST.", "manifest");
                return false;
            }
            const json_value& root = result_.canonical_document_.root();
            const json_value* profile_value = nl_member(root, "profile");
            const json_value* source_value = nl_member(root, "source");
            const json_value* contract_value = nl_member(root, "contract");
            string canonical_schema;
            string contract_schema;
            if (profile_value == nullptr || source_value == nullptr || contract_value == nullptr ||
                !read_required_string(root, "schema_version", canonical_schema) ||
                !read_required_string(*contract_value, "schema_version", contract_schema)) {
                error("NL-MANIFEST", "canonical AST is missing manifest binding fields.", "manifest");
                return false;
            }
            const string tool_source_commit = nl_source_commit();
            if (tool_source_commit.empty() || string(tool_source_commit) == "unknown") {
                error("NL-MANIFEST", "tool source commit is unavailable for a manifest.", "manifest.tool");
                return false;
            }
            string contract_actual_sha;
            artifact_read_result contract_read;
            if (!hash_repo_file(root_, contract_relative_, contract_actual_sha, contract_read)) {
                if (contract_read.status_ == artifact_read_status::io_error) {
                    io_error("contract file cannot be read.");
                } else {
                    error("NL-MANIFEST", "contract file is missing or unreadable.", "manifest.contract");
                }
                return false;
            }
            if (contract_actual_sha != contract_.sha256_) {
                error("NL-MANIFEST", "contract file SHA-256 changed during manifest generation.", "manifest.contract");
                return false;
            }
            json_builder builder;
            builder.begin_object()
                    .key("schema_version")
                    .value(manifest_schema_version)
                    .key("artifact_class")
                    .value("candidate")
                    .key("tool")
                    .begin_object()
                    .key("name")
                    .value(nl_tool_name())
                    .key("version")
                    .value(nl_tool_version())
                    .key("source_commit")
                    .value(tool_source_commit)
                    .end_object()
                    .key("profile")
                    .value(*profile_value)
                    .key("function")
                    .begin_object()
                    .key("qualified_name")
                    .value(result_.entry_function_)
                    .key("source_file")
                    .value(result_.entry_source_file_)
                    .key("source_sha256")
                    .value(result_.entry_source_sha256_)
                    .end_object()
                    .key("source")
                    .value(*source_value)
                    .key("contract")
                    .begin_object()
                    .key("schema_version")
                    .value(contract_schema)
                    .key("path")
                    .value(contract_relative_)
                    .key("sha256")
                    .value(contract_.sha256_)
                    .end_object()
                    .key("functions")
                    .begin_array();
            for (const string& function: result_.function_names_) {
                builder.value(function);
            }
            builder.end_array().key("inputs").begin_array().begin_object().key("role").value("contract").key("path");
            builder.value(contract_relative_);
            builder.key("sha256").value(contract_actual_sha).key("schema_version").value(contract_schema).end_object();
            builder.end_array().key("outputs").begin_array();
            if (!append_manifest_output(builder, "canonical_ast", result_.canonical_json_relative_,
                                        &canonical_schema)) {
                return false;
            }
            if (!append_manifest_output(builder, "canonical_ast_lean", result_.canonical_lean_relative_, nullptr)) {
                return false;
            }
            if (result_.has_lift_model_) {
                if (!append_manifest_output(builder, "lean_model",
                                            join_repo_path(result_.bundle_relative_, "lift.model.lean"), nullptr)) {
                    return false;
                }
            }
            if (result_.has_lift_obligations_) {
                if (!append_manifest_output(builder, "translation_obligations",
                                            join_repo_path(result_.bundle_relative_, "lift.obligations.lean"),
                                            nullptr)) {
                    return false;
                }
            }
            if (result_.has_validation_report_) {
                if (!append_manifest_output(builder, "validation_report",
                                            join_repo_path(result_.bundle_relative_, "validation_report.json"),
                                            nullptr)) {
                    return false;
                }
            }
            if (result_.has_check_report_) {
                if (!append_manifest_output(builder, "check_report",
                                            join_repo_path(result_.bundle_relative_, "check_report.json"), nullptr)) {
                    return false;
                }
            }
            if (result_.has_diagnostics_) {
                if (!append_manifest_output(builder, "diagnostics",
                                            join_repo_path(result_.bundle_relative_, "diagnostics.json"), nullptr)) {
                    return false;
                }
            }
            builder.end_array();
            if (result_.function_names_.size() > 1) {
                const string note_text = "canonical AST call closure contains " +
                                         to_string(static_cast<uint64_t>(result_.function_names_.size())) +
                                         " functions; only the entry function contract is bound in this milestone "
                                         "(known callee contract coverage limitation)";
                builder.key("notes").value(note_text);
            }
            builder.end_object();
            json_document unsigned_document = builder.build();
            string body;
            if (!nl_document_to_jcs(unsigned_document, body) || body.empty() || body[body.size() - 1] != '}') {
                error("NL-MANIFEST", "manifest document cannot be serialized.", "manifest");
                return false;
            }
            const string hash = nl_sha256_hex(body);
            string final_text = body.substr(0, body.size() - 1);
            final_text += R"(,"integrity":{"algorithm":"sha256","canonicalization":"RFC8785-JCS",)";
            final_text += R"("sha256":")";
            final_text += hash;
            final_text += "\"}}";
            manifest_relative = result_.manifest_relative_;
            manifest_text = final_text;
            return true;
        }
    };
} // namespace


bool nl_validate_bundle(const path& root, const path& bundle, const nl_profile_info& profile,
                        const nl_contract_info& contract, const string& contract_relative, const bool require_accepted,
                        const bool check_manifest, nl_bundle_validation& result, vector<nl_diagnostic>& diagnostics,
                        int& fatal_exit) {
    fatal_exit = 0;
    bundle_validator validator(root, bundle, profile, contract, contract_relative, require_accepted, check_manifest,
                               result, diagnostics, fatal_exit);
    return validator.validate();
}

bool nl_generate_candidate_manifest(const path& root, const path& bundle, const nl_profile_info& profile,
                                    const nl_contract_info& contract, const string& contract_relative,
                                    nl_bundle_validation& result, string& manifest_text, string& manifest_relative,
                                    vector<nl_diagnostic>& diagnostics, int& fatal_exit) {
    fatal_exit = 0;
    if (!nl_validate_bundle(root, bundle, profile, contract, contract_relative, true, false, result, diagnostics,
                            fatal_exit)) {
        return false;
    }
    bundle_validator validator(root, bundle, profile, contract, contract_relative, true, false, result, diagnostics,
                               fatal_exit);
    return validator.build_manifest(manifest_text, manifest_relative);
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
