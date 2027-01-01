#include "NexusLiftFrontend.hpp"
#include <NeForce/core/file/json/json_builder.hpp>
#include <NeForce/core/file/json/json_parser.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

namespace {
    void write_string_array(json_builder& builder, const vector<string>& values) {
        builder.begin_array();
        for (const string& value: values) {
            builder.value(value);
        }
        builder.end_array();
    }

    void write_span(json_builder& builder, const nl_source_span& span) {
        builder.begin_object()
                .key("file")
                .value(span.file_)
                .key("begin_line")
                .value(static_cast<uint64_t>(span.begin_line_))
                .key("begin_column")
                .value(static_cast<uint64_t>(span.begin_column_))
                .key("end_line")
                .value(static_cast<uint64_t>(span.end_line_))
                .key("end_column")
                .value(static_cast<uint64_t>(span.end_column_))
                .end_object();
    }

    void write_type(json_builder& builder, const nl_type& type) {
        if (type.kind_ == nl_type_kind::void_) {
            builder.begin_object().key("kind").value("void").end_object();
            return;
        }
        if (type.kind_ == nl_type_kind::struct_) {
            builder.begin_object().key("kind").value("struct").key("name").value(type.struct_name_);
            if (!type.spelling_.empty()) {
                builder.key("spelling").value(type.spelling_);
            }
            builder.end_object();
            return;
        }
        if (type.kind_ == nl_type_kind::pointer) {
            builder.begin_object().key("kind").value("pointer").key("pointee").begin_object();
            builder.key("kind").value("scalar").key("name").value(type.pointee_);
            if (!type.pointee_spelling_.empty()) {
                builder.key("spelling").value(type.pointee_spelling_);
            }
            builder.end_object().key("is_const").value(type.pointee_const_);
            if (!type.spelling_.empty()) {
                builder.key("spelling").value(type.spelling_);
            }
            builder.end_object();
            return;
        }
        if (type.kind_ == nl_type_kind::array) {
            builder.begin_object().key("kind").value("array").key("element").begin_object();
            builder.key("kind").value("scalar").key("name").value(type.element_);
            if (!type.element_spelling_.empty()) {
                builder.key("spelling").value(type.element_spelling_);
            }
            builder.end_object().key("length").value(static_cast<uint64_t>(type.length_));
            if (!type.spelling_.empty()) {
                builder.key("spelling").value(type.spelling_);
            }
            builder.end_object();
            return;
        }
        builder.begin_object().key("kind").value("scalar").key("name").value(type.scalar_);
        if (!type.spelling_.empty()) {
            builder.key("spelling").value(type.spelling_);
        }
        builder.end_object();
    }

    void write_binding(json_builder& builder, const nl_name_binding& binding) {
        builder.begin_object();
        switch (binding.kind_) {
            case nl_name_binding::kind::local:
                builder.key("kind").value("local").key("id").value(binding.id_);
                break;
            case nl_name_binding::kind::parameter:
                builder.key("kind").value("parameter").key("id").value(binding.id_);
                break;
            case nl_name_binding::kind::constant:
                builder.key("kind").value("constant").key("qualified_name").value(binding.qualified_name_);
                break;
        }
        builder.end_object();
    }

    void write_expr(json_builder& builder, const nl_expr* expression) {
        if (expression == nullptr) {
            builder.value(nullptr);
            return;
        }
        switch (expression->kind_) {
            case nl_expr_kind::literal:
                builder.begin_object().key("kind").value("literal").key("type");
                write_type(builder, expression->type_);
                builder.key("value").value(expression->literal_value_).key("span");
                write_span(builder, expression->span_);
                builder.end_object();
                break;
            case nl_expr_kind::name:
                builder.begin_object().key("kind").value("name").key("binding");
                write_binding(builder, expression->binding_);
                builder.key("type");
                write_type(builder, expression->type_);
                builder.key("span");
                write_span(builder, expression->span_);
                builder.end_object();
                break;
            case nl_expr_kind::member:
                builder.begin_object().key("kind").value("member").key("base");
                write_expr(builder, expression->base_);
                builder.key("field").value(expression->member_field_).key("type");
                write_type(builder, expression->type_);
                builder.key("span");
                write_span(builder, expression->span_);
                builder.end_object();
                break;
            case nl_expr_kind::index_array:
                builder.begin_object().key("kind").value("index_array").key("base");
                write_expr(builder, expression->base_);
                builder.key("index");
                write_expr(builder, expression->index_);
                builder.key("type");
                write_type(builder, expression->type_);
                builder.key("span");
                write_span(builder, expression->span_);
                builder.end_object();
                break;
            case nl_expr_kind::index_pointer:
                builder.begin_object()
                        .key("kind")
                        .value("index_pointer")
                        .key("pointer_parameter")
                        .value(expression->pointer_parameter_);
                builder.key("index");
                write_expr(builder, expression->index_);
                builder.key("type");
                write_type(builder, expression->type_);
                builder.key("span");
                write_span(builder, expression->span_);
                builder.end_object();
                break;
            case nl_expr_kind::unary:
                builder.begin_object().key("kind").value("unary").key("op").value(expression->op_).key("operand");
                write_expr(builder, expression->operand_);
                builder.key("type");
                write_type(builder, expression->type_);
                builder.key("span");
                write_span(builder, expression->span_);
                builder.end_object();
                break;
            case nl_expr_kind::binary:
                builder.begin_object().key("kind").value("binary").key("op").value(expression->op_).key("left");
                write_expr(builder, expression->left_);
                builder.key("right");
                write_expr(builder, expression->right_);
                builder.key("type");
                write_type(builder, expression->type_);
                builder.key("span");
                write_span(builder, expression->span_);
                builder.end_object();
                break;
            case nl_expr_kind::cast:
                builder.begin_object().key("kind").value("cast").key("target_type");
                write_type(builder, expression->target_type_);
                builder.key("operand");
                write_expr(builder, expression->operand_);
                builder.key("type");
                write_type(builder, expression->type_);
                builder.key("span");
                write_span(builder, expression->span_);
                builder.end_object();
                break;
            case nl_expr_kind::call:
                builder.begin_object().key("kind").value("call").key("callee").value(expression->callee_);
                builder.key("arguments").begin_array();
                for (const nl_expr* argument: expression->arguments_) {
                    write_expr(builder, argument);
                }
                builder.end_array().key("type");
                write_type(builder, expression->type_);
                builder.key("span");
                write_span(builder, expression->span_);
                builder.end_object();
                break;
            case nl_expr_kind::conditional:
                builder.begin_object().key("kind").value("conditional").key("condition");
                write_expr(builder, expression->condition_);
                builder.key("then");
                write_expr(builder, expression->then_);
                builder.key("else");
                write_expr(builder, expression->else_);
                builder.key("type");
                write_type(builder, expression->type_);
                builder.key("span");
                write_span(builder, expression->span_);
                builder.end_object();
                break;
        }
    }

    void write_initializer(json_builder& builder, const nl_initializer& initializer) {
        builder.begin_object();
        switch (initializer.kind_) {
            case nl_initializer_kind::expression:
                builder.key("kind").value("expression").key("expr");
                write_expr(builder, initializer.expr_);
                break;
            case nl_initializer_kind::zero:
                builder.key("kind").value("zero");
                break;
            case nl_initializer_kind::default_:
                builder.key("kind").value("default");
                break;
        }
        builder.end_object();
    }

    void write_local_decl(json_builder& builder, const nl_local_decl& declaration) {
        builder.begin_object().key("id").value(declaration.id_).key("name").value(declaration.name_).key("type");
        write_type(builder, declaration.type_);
        builder.key("is_const").value(declaration.is_const_);
        builder.key("is_constexpr").value(declaration.is_constexpr_);
        builder.key("initializer");
        write_initializer(builder, declaration.initializer_);
        if (!declaration.attributes_.empty()) {
            builder.key("attributes");
            write_string_array(builder, declaration.attributes_);
        }
        builder.key("span");
        write_span(builder, declaration.span_);
        builder.end_object();
    }

    void write_parameter(json_builder& builder, const nl_parameter& parameter) {
        builder.begin_object().key("id").value(parameter.id_).key("name").value(parameter.name_).key("type");
        write_type(builder, parameter.type_);
        builder.key("is_const").value(parameter.is_const_);
        if (!parameter.attributes_.empty()) {
            builder.key("attributes");
            write_string_array(builder, parameter.attributes_);
        }
        builder.key("span");
        write_span(builder, parameter.span_);
        builder.end_object();
    }

    void write_stmt(json_builder& builder, const nl_stmt* statement) {
        if (statement == nullptr) {
            builder.value(nullptr);
            return;
        }
        switch (statement->kind_) {
            case nl_stmt_kind::block:
                builder.begin_object().key("kind").value("block").key("statements").begin_array();
                for (const nl_stmt* child: statement->statements_) {
                    write_stmt(builder, child);
                }
                builder.end_array().key("span");
                write_span(builder, statement->span_);
                builder.end_object();
                break;
            case nl_stmt_kind::var_decl:
                builder.begin_object().key("kind").value("var_decl").key("declarations").begin_array();
                for (const nl_local_decl& declaration: statement->declarations_) {
                    write_local_decl(builder, declaration);
                }
                builder.end_array().key("span");
                write_span(builder, statement->span_);
                builder.end_object();
                break;
            case nl_stmt_kind::assign:
                builder.begin_object().key("kind").value("assign").key("target");
                write_expr(builder, statement->target_);
                builder.key("op").value(statement->op_).key("value");
                write_expr(builder, statement->value_);
                builder.key("span");
                write_span(builder, statement->span_);
                builder.end_object();
                break;
            case nl_stmt_kind::inc_dec:
                builder.begin_object().key("kind").value("inc_dec").key("target");
                write_expr(builder, statement->target_);
                builder.key("op").value(statement->op_).key("span");
                write_span(builder, statement->span_);
                builder.end_object();
                break;
            case nl_stmt_kind::if_:
                builder.begin_object().key("kind").value("if").key("condition");
                write_expr(builder, statement->condition_);
                builder.key("then");
                write_stmt(builder, statement->then_);
                builder.key("else");
                if (statement->else_ == nullptr) {
                    builder.value(nullptr);
                } else {
                    write_stmt(builder, statement->else_);
                }
                builder.key("span");
                write_span(builder, statement->span_);
                builder.end_object();
                break;
            case nl_stmt_kind::for_:
                builder.begin_object().key("kind").value("for").key("init");
                if (statement->init_ == nullptr) {
                    builder.value(nullptr);
                } else {
                    write_stmt(builder, statement->init_);
                }
                builder.key("condition");
                if (statement->condition_ == nullptr) {
                    builder.value(nullptr);
                } else {
                    write_expr(builder, statement->condition_);
                }
                builder.key("step");
                if (statement->step_ == nullptr) {
                    builder.value(nullptr);
                } else {
                    write_stmt(builder, statement->step_);
                }
                builder.key("body");
                write_stmt(builder, statement->body_);
                builder.key("loop_id").value(statement->loop_id_).key("span");
                write_span(builder, statement->span_);
                builder.end_object();
                break;
            case nl_stmt_kind::while_:
                builder.begin_object().key("kind").value("while").key("condition");
                write_expr(builder, statement->condition_);
                builder.key("body");
                write_stmt(builder, statement->body_);
                builder.key("loop_id").value(statement->loop_id_).key("span");
                write_span(builder, statement->span_);
                builder.end_object();
                break;
            case nl_stmt_kind::do_while_:
                builder.begin_object().key("kind").value("do_while").key("body");
                write_stmt(builder, statement->body_);
                builder.key("condition");
                write_expr(builder, statement->condition_);
                builder.key("loop_id").value(statement->loop_id_).key("span");
                write_span(builder, statement->span_);
                builder.end_object();
                break;
            case nl_stmt_kind::break_:
                builder.begin_object().key("kind").value("break").key("span");
                write_span(builder, statement->span_);
                builder.end_object();
                break;
            case nl_stmt_kind::continue_:
                builder.begin_object().key("kind").value("continue").key("span");
                write_span(builder, statement->span_);
                builder.end_object();
                break;
            case nl_stmt_kind::return_:
                builder.begin_object().key("kind").value("return").key("value");
                if (statement->value_ == nullptr) {
                    builder.value(nullptr);
                } else {
                    write_expr(builder, statement->value_);
                }
                builder.key("span");
                write_span(builder, statement->span_);
                builder.end_object();
                break;
            case nl_stmt_kind::expr_stmt:
                builder.begin_object().key("kind").value("expr_stmt").key("expr");
                write_expr(builder, statement->expr_);
                builder.key("span");
                write_span(builder, statement->span_);
                builder.end_object();
                break;
        }
    }

    void write_function(json_builder& builder, const nl_function* function) {
        builder.begin_object()
                .key("qualified_name")
                .value(function->qualified_name_)
                .key("name")
                .value(function->name_)
                .key("namespace");
        write_string_array(builder, function->namespace_);
        builder.key("return_type");
        write_type(builder, function->return_type_);
        builder.key("parameters").begin_array();
        for (const nl_parameter& parameter: function->parameters_) {
            write_parameter(builder, parameter);
        }
        builder.end_array().key("is_noexcept").value(function->is_noexcept_).key("specifiers");
        write_string_array(builder, function->specifiers_);
        builder.key("attributes");
        write_string_array(builder, function->attributes_);
        builder.key("body");
        write_stmt(builder, function->body_);
        builder.key("span");
        write_span(builder, function->span_);
        builder.end_object();
    }

    void write_struct(json_builder& builder, const nl_struct_def& definition) {
        builder.begin_object()
                .key("name")
                .value(definition.name_)
                .key("qualified_name")
                .value(definition.qualified_name_);
        builder.key("namespace");
        write_string_array(builder, definition.namespace_);
        builder.key("fields").begin_array();
        for (const nl_struct_field& field: definition.fields_) {
            builder.begin_object().key("name").value(field.name_).key("type");
            write_type(builder, field.type_);
            builder.key("default_initializer").begin_object();
            if (field.initializer_.zero_) {
                builder.key("kind").value("zero");
            } else {
                builder.key("kind").value("constant").key("value").value(field.initializer_.value_);
            }
            builder.end_object().key("span");
            write_span(builder, field.span_);
            builder.end_object();
        }
        builder.end_array().key("span");
        write_span(builder, definition.span_);
        builder.end_object();
    }

    void write_constant(json_builder& builder, const nl_constant& constant) {
        builder.begin_object().key("name").value(constant.name_).key("qualified_name").value(constant.qualified_name_);
        builder.key("namespace");
        write_string_array(builder, constant.namespace_);
        builder.key("type");
        write_type(builder, constant.type_);
        builder.key("value").value(constant.value_).key("is_constexpr").value(true).key("span");
        write_span(builder, constant.span_);
        builder.end_object();
    }

    void write_diagnostic(json_builder& builder, const nl_diagnostic& diagnostic) {
        builder.begin_object()
                .key("code")
                .value(diagnostic.code_)
                .key("severity")
                .value(diagnostic.severity_)
                .key("message")
                .value(diagnostic.message_);
        if (diagnostic.has_span_ && diagnostic.span_.valid_) {
            builder.key("span");
            write_span(builder, diagnostic.span_);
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

    bool valid_sha256(const string& text) {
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

    bool models_complete(const nl_frontend_output& frontend) {
        if (frontend.functions_.empty()) {
            return false;
        }
        for (const unique_ptr<nl_function>& function: frontend.functions_) {
            if (!function || function->body_ == nullptr || function->qualified_name_.empty() ||
                !function->span_.valid_) {
                return false;
            }
        }
        for (const nl_struct_def& definition: frontend.structs_) {
            if (definition.fields_.empty() || !definition.span_.valid_) {
                return false;
            }
        }
        for (const nl_constant& constant: frontend.constants_) {
            if (!constant.span_.valid_) {
                return false;
            }
        }
        return true;
    }
} // namespace


bool nl_build_canonical_ast_document(const nl_frontend_output& frontend, const nl_profile_info& profile,
                                     const string& contract_schema_version, const string& contract_sha256,
                                     const vector<nl_diagnostic>& diagnostics, bool accepted, const string& tool_name,
                                     const string& tool_version, const string& source_commit, json_document& document,
                                     string& integrity_sha256) {
    if (!frontend.has_source_ || frontend.translation_unit_.empty() || frontend.translation_unit_file_.path_.empty() ||
        frontend.translation_unit_file_.sha256_.empty() || frontend.source_files_.empty() ||
        frontend.compile_.clang_version_.empty() || frontend.compile_.target_triple_.empty() ||
        frontend.compile_.cxx_standard_.empty() || contract_schema_version.empty() || !valid_sha256(contract_sha256) ||
        !profile.loaded_ || profile.id_.empty() || profile.version_.empty() || !valid_sha256(profile.sha256_) ||
        tool_name != "NexusLift" || tool_version.empty() || source_commit.empty()) {
        return false;
    }
    vector<nl_diagnostic> current_diagnostics = diagnostics;
    bool has_error = false;
    for (const nl_diagnostic& diagnostic: current_diagnostics) {
        if (diagnostic.severity_ == "error") {
            has_error = true;
            break;
        }
    }
    bool effective_accepted = accepted && !has_error && frontend.p1_accepted_ && models_complete(frontend);
    if (!effective_accepted && !has_error) {
        nl_diagnostic fallback;
        fallback.code_ = "NL-AST";
        fallback.severity_ = "error";
        fallback.message_ = "canonical AST is rejected but no error diagnostic was supplied.";
        current_diagnostics.push_back(fallback);
        has_error = true;
    }
    nl_sort_diagnostics(current_diagnostics);

    json_builder builder;
    builder.begin_object()
            .key("schema_version")
            .value("1.0.0")
            .key("status")
            .value(effective_accepted ? "accepted" : "rejected")
            .key("profile")
            .begin_object()
            .key("id")
            .value(profile.id_)
            .key("version")
            .value(profile.version_)
            .key("sha256")
            .value(profile.sha256_)
            .end_object()
            .key("tool")
            .begin_object()
            .key("name")
            .value(tool_name)
            .key("version")
            .value(tool_version)
            .key("source_commit")
            .value(source_commit)
            .end_object()
            .key("source")
            .begin_object()
            .key("translation_unit")
            .begin_object()
            .key("path")
            .value(frontend.translation_unit_file_.path_)
            .key("sha256")
            .value(frontend.translation_unit_file_.sha256_)
            .end_object()
            .key("files")
            .begin_array();
    for (const nl_source_file& file: frontend.source_files_) {
        builder.begin_object().key("path").value(file.path_).key("sha256").value(file.sha256_).end_object();
    }
    builder.end_array()
            .key("compile")
            .begin_object()
            .key("clang_version")
            .value(frontend.compile_.clang_version_)
            .key("target_triple")
            .value(frontend.compile_.target_triple_)
            .key("cxx_standard")
            .value(frontend.compile_.cxx_standard_)
            .key("flags");
    write_string_array(builder, frontend.compile_.flags_);
    builder.key("defines");
    write_string_array(builder, frontend.compile_.defines_);
    builder.end_object()
            .end_object()
            .key("contract")
            .begin_object()
            .key("schema_version")
            .value(contract_schema_version)
            .key("sha256")
            .value(contract_sha256)
            .end_object();
    builder.key("ast");
    if (!effective_accepted) {
        builder.value(nullptr);
    } else {
        builder.begin_object().key("entry_function").value(frontend.entry_function_).key("functions").begin_array();
        for (const unique_ptr<nl_function>& function: frontend.functions_) {
            write_function(builder, function.get());
        }
        builder.end_array().key("structs").begin_array();
        for (const nl_struct_def& definition: frontend.structs_) {
            write_struct(builder, definition);
        }
        builder.end_array().key("constants").begin_array();
        for (const nl_constant& constant: frontend.constants_) {
            write_constant(builder, constant);
        }
        builder.end_array().end_object();
    }
    builder.key("diagnostics").begin_array();
    for (const nl_diagnostic& diagnostic: current_diagnostics) {
        write_diagnostic(builder, diagnostic);
    }
    builder.end_array().end_object();

    json_document unsigned_document = builder.build();
    string body;
    if (!nl_document_to_jcs(unsigned_document, body) || body.empty() || body[body.size() - 1] != '}') {
        return false;
    }
    const string hash = nl_sha256_hex(body);
    string final_text = body.substr(0, body.size() - 1);
    final_text += R"(,"integrity":{"algorithm":"sha256","canonicalization":"RFC8785-JCS","sha256":")";
    final_text += hash;
    final_text += "\"}}";
    try {
        json_parser parser(final_text);
        document = parser.parse();
    } catch (...) {
        return false;
    }
    integrity_sha256 = hash;
    return true;
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
