#include "NexusLiftLean.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

namespace {
    bool is_digits(const string& text) {
        if (text.empty()) {
            return false;
        }
        for (size_t index = 0; index < text.size(); ++index) {
            if (text[index] < '0' || text[index] > '9') {
                return false;
            }
        }
        return true;
    }

    void append_lean_string(string& out, const string& text) {
        out += '"';
        for (size_t index = 0; index < text.size(); ++index) {
            const auto ch = static_cast<unsigned char>(text[index]);
            if (ch == '"') {
                out += "\\\"";
            } else if (ch == '\\') {
                out += "\\\\";
            } else if (ch == '\n') {
                out += "\\n";
            } else if (ch == '\r') {
                out += "\\r";
            } else if (ch == '\t') {
                out += "\\t";
            } else if (ch < 0x20U) {
                static constexpr string_view hex = "0123456789abcdef";
                out += "\\x";
                out += hex[(ch >> 4U) & 0x0FU];
                out += hex[ch & 0x0FU];
            } else {
                out += static_cast<char>(ch);
            }
        }
        out += '"';
    }

    void append_lean_string_list(string& out, const vector<string>& values) {
        out += '[';
        for (size_t index = 0; index < values.size(); ++index) {
            if (index != 0) {
                out += ", ";
            }
            append_lean_string(out, values[index]);
        }
        out += ']';
    }

    string_view scalar_constructor(const string_view scalar) {
        if (scalar == "bool") {
            return ".bool";
        }
        if (scalar == "uint8") {
            return ".uint8";
        }
        if (scalar == "uint16") {
            return ".uint16";
        }
        if (scalar == "uint32") {
            return ".uint32";
        }
        if (scalar == "uint64") {
            return ".uint64";
        }
        return string_view();
    }

    string_view word_constructor(const string_view scalar) {
        if (scalar == "uint8") {
            return ".w8";
        }
        if (scalar == "uint16") {
            return ".w16";
        }
        if (scalar == "uint32") {
            return ".w32";
        }
        if (scalar == "uint64") {
            return ".w64";
        }
        return string_view();
    }

    string_view boolean_text(const bool value) { return value ? "true" : "false"; }

    class lean_encoder {
    public:
        lean_encoder(const nl_frontend_output& frontend, const nl_contract_info& contract,
                     const nl_profile_info& profile, string canonical_ast_json_sha256) :
        frontend_(frontend),
        contract_(contract),
        profile_(profile),
        canonical_ast_json_sha256_(move(canonical_ast_json_sha256)) {}

        bool encode(string& out, string& error) {
            if (!frontend_.has_source_ || !frontend_.p1_accepted_ || frontend_.functions_.empty() ||
                frontend_.entry_function_.empty() || frontend_.translation_unit_file_.path_.empty() ||
                frontend_.translation_unit_file_.sha256_.empty() || frontend_.source_files_.empty() ||
                frontend_.compile_.clang_version_.empty() || frontend_.compile_.target_triple_.empty() ||
                frontend_.compile_.cxx_standard_.empty()) {
                error = "accepted frontend output is incomplete for Lean encoding.";
                return false;
            }
            if (!contract_.loaded_ || contract_.schema_version_.empty() || contract_.sha256_.empty() ||
                contract_.function_qualified_name_ != frontend_.entry_function_ ||
                contract_.source_file_ != frontend_.entry_source_file_ ||
                contract_.source_sha256_ != frontend_.entry_source_sha256_ || contract_.profile_id_ != profile_.id_ ||
                contract_.profile_version_ != profile_.version_ || contract_.profile_sha256_ != profile_.sha256_) {
                error = "entry contract binding is incomplete or does not match the accepted frontend output.";
                return false;
            }
            for (size_t index = 0; index < frontend_.entry_function_.size(); ++index) {
                const char ch = frontend_.entry_function_[index];
                if (ch == '\n' || ch == '\r' || ch == '\xBB' || ch == '\xAB') {
                    error = "entry function qualified name cannot be used as a Lean namespace.";
                    return false;
                }
            }
            append_header();
            append_provenance_types();
            append_provenance_def();
            append_program_def();
            append_entry_contract_def();
            out_ += "\nend «";
            out_ += frontend_.entry_function_;
            out_ += "»\n\nend NexusLift.Ast\n";
            if (!ok_) {
                error = error_;
                return false;
            }
            out = out_;
            return true;
        }

    private:
        const nl_frontend_output& frontend_;
        const nl_contract_info& contract_;
        const nl_profile_info& profile_;
        string canonical_ast_json_sha256_;
        string out_;
        string error_;
        bool ok_ = true;

        void fail(const string& message) {
            if (ok_) {
                ok_ = false;
                error_ = message;
            }
        }

        void append_header() {
            out_ += "-- Automatically generated by NexusLift from an accepted canonical.ast.json.\n";
            out_ += "-- Trusted front-end encoding; do not edit by hand.\n";
            out_ += "-- The semantic source AST is NexusLift.P1.Program below; entryContract is the\n";
            out_ += "-- semantic NexusLift.P1.Contract. The parallel CanonicalAstProvenance record\n";
            out_ += "-- preserves outer canonical metadata and struct declaration metadata not\n";
            out_ += "-- carried by the current StructDef/FieldDef.\n";
            out_ += "import NexusLift.P1.Ast\n";
            out_ += "import NexusLift.P1.Contract\n\n";
            out_ += "open NexusLift.P1\n\n";
            out_ += "namespace NexusLift.Ast\n\n";
            out_ += "namespace «";
            out_ += frontend_.entry_function_;
            out_ += "»\n\n";
        }

        void append_provenance_types() {
            out_ += R"LEAN(structure CanonicalProfile where
  id : String
  version : String
  sha256 : String

structure CanonicalTool where
  name : String
  version : String
  sourceCommit : String

structure CanonicalSourceFile where
  path : String
  sha256 : String

structure CanonicalCompileRecipe where
  clangVersion : String
  targetTriple : String
  cxxStandard : String
  flags : List String
  defines : List String

structure CanonicalSource where
  translationUnit : CanonicalSourceFile
  files : List CanonicalSourceFile
  compile : CanonicalCompileRecipe

structure CanonicalContractProvenance where
  schemaVersion : String
  sha256 : String
  functionName : String
  sourceFile : String
  sourceSha256 : String
  notes : String

structure CanonicalIntegrity where
  algorithm : String
  canonicalization : String
  sha256 : String

structure CanonicalFieldProvenance where
  name : String
  span : SourceSpan

structure CanonicalStructProvenance where
  name : String
  qualifiedName : String
  namespaceParts : List String
  span : SourceSpan
  fields : List CanonicalFieldProvenance

structure CanonicalAstProvenance where
  schemaVersion : String
  status : String
  profile : CanonicalProfile
  tool : CanonicalTool
  source : CanonicalSource
  contract : CanonicalContractProvenance
  integrity : CanonicalIntegrity
  canonicalAstJsonSha256 : String
  structs : List CanonicalStructProvenance

def provenance : CanonicalAstProvenance :=
)LEAN";
        }

        void append_span(const nl_source_span& span) {
            if (!ok_) {
                return;
            }
            if (!span.valid_ || span.file_.empty() || span.begin_line_ == 0 || span.begin_column_ == 0 ||
                span.end_line_ == 0 || span.end_column_ == 0) {
                fail("accepted AST contains an invalid source span.");
                return;
            }
            out_ += "{ file := ";
            append_lean_string(out_, span.file_);
            out_ += ", beginLine := ";
            out_ += to_string(static_cast<uint64_t>(span.begin_line_));
            out_ += ", beginColumn := ";
            out_ += to_string(static_cast<uint64_t>(span.begin_column_));
            out_ += ", endLine := ";
            out_ += to_string(static_cast<uint64_t>(span.end_line_));
            out_ += ", endColumn := ";
            out_ += to_string(static_cast<uint64_t>(span.end_column_));
            out_ += " }";
        }

        void append_scalar_type(const string& scalar) {
            if (!ok_) {
                return;
            }
            const string ctor = scalar_constructor(scalar.view());
            if (ctor.empty()) {
                fail("unsupported scalar type in accepted AST: " + scalar);
                return;
            }
            out_ += ctor;
        }

        void append_word_width(const string& scalar) {
            if (!ok_) {
                return;
            }
            const string ctor = word_constructor(scalar.view());
            if (ctor.empty()) {
                fail("unsupported unsigned word type in accepted AST: " + scalar);
                return;
            }
            out_ += ctor;
        }

        void append_p1_type(const nl_type& type) {
            if (!ok_) {
                return;
            }
            switch (type.kind_) {
                case nl_type_kind::scalar:
                    out_ += "(.scalar ";
                    append_scalar_type(type.scalar_);
                    out_ += ")";
                    return;
                case nl_type_kind::struct_:
                    out_ += "(.struct ";
                    append_lean_string(out_, type.struct_name_);
                    out_ += ")";
                    return;
                case nl_type_kind::pointer:
                    out_ += "(.pointer ";
                    append_word_width(type.pointee_);
                    out_ += ' ';
                    out_ += boolean_text(type.pointee_const_);
                    out_ += ")";
                    return;
                case nl_type_kind::array:
                    out_ += "(.array { element := ";
                    append_word_width(type.element_);
                    out_ += ", length := ";
                    out_ += to_string(static_cast<uint64_t>(type.length_));
                    out_ += " })";
                    return;
                case nl_type_kind::void_:
                    out_ += "(.void)";
                    return;
            }
            fail("unsupported P1 type kind in accepted AST.");
        }

        void append_field_type(const nl_type& type) {
            if (!ok_) {
                return;
            }
            if (type.kind_ == nl_type_kind::scalar) {
                out_ += "(.scalar ";
                append_scalar_type(type.scalar_);
                out_ += ")";
                return;
            }
            if (type.kind_ == nl_type_kind::array) {
                out_ += "(.array { element := ";
                append_word_width(type.element_);
                out_ += ", length := ";
                out_ += to_string(static_cast<uint64_t>(type.length_));
                out_ += " })";
                return;
            }
            fail("unsupported field type in accepted AST.");
        }

        void append_literal(const string& scalar, const string& value) {
            if (!ok_) {
                return;
            }
            if (scalar == "bool") {
                if (value != "true" && value != "false") {
                    fail("bool literal value is not true/false in accepted AST.");
                    return;
                }
                out_ += "(Literal.boolean ";
                out_ += value;
                out_ += ")";
                return;
            }
            if (scalar_constructor(scalar.view()).empty()) {
                fail("unsupported literal scalar type in accepted AST: " + scalar);
                return;
            }
            if (!is_digits(value)) {
                fail("integer literal value is not a non-negative decimal integer in accepted AST.");
                return;
            }
            out_ += "(Literal.integer ";
            out_ += value;
            out_ += ")";
        }

        void append_binding(const nl_name_binding& binding) {
            if (!ok_) {
                return;
            }
            switch (binding.kind_) {
                case nl_name_binding::kind::local:
                    out_ += "(NameBinding.localVar ";
                    append_lean_string(out_, binding.id_);
                    out_ += ")";
                    return;
                case nl_name_binding::kind::parameter:
                    out_ += "(NameBinding.parameter ";
                    append_lean_string(out_, binding.id_);
                    out_ += ")";
                    return;
                case nl_name_binding::kind::constant:
                    out_ += "(NameBinding.constant ";
                    append_lean_string(out_, binding.qualified_name_);
                    out_ += ")";
                    return;
            }
            fail("unsupported name binding kind in accepted AST.");
        }

        void append_unary_op(const string& op) {
            if (op == "!") {
                out_ += ".logicalNot";
            } else if (op == "~") {
                out_ += ".bitNot";
            } else if (op == "-") {
                out_ += ".neg";
            } else if (op == "+") {
                out_ += ".pos";
            } else {
                fail("unsupported unary operator in accepted AST: " + op);
            }
        }

        void append_binary_op(const string& op) {
            if (op == "+") {
                out_ += ".add";
            } else if (op == "-") {
                out_ += ".sub";
            } else if (op == "*") {
                out_ += ".mul";
            } else if (op == "/") {
                out_ += ".div";
            } else if (op == "%") {
                out_ += ".rem";
            } else if (op == "<<") {
                out_ += ".shiftLeft";
            } else if (op == ">>") {
                out_ += ".shiftRight";
            } else if (op == "<") {
                out_ += ".lt";
            } else if (op == "<=") {
                out_ += ".le";
            } else if (op == ">") {
                out_ += ".gt";
            } else if (op == ">=") {
                out_ += ".ge";
            } else if (op == "==") {
                out_ += ".eq";
            } else if (op == "!=") {
                out_ += ".ne";
            } else if (op == "&") {
                out_ += ".bitAnd";
            } else if (op == "|") {
                out_ += ".bitOr";
            } else if (op == "^") {
                out_ += ".bitXor";
            } else if (op == "&&") {
                out_ += ".logicalAnd";
            } else if (op == "||") {
                out_ += ".logicalOr";
            } else {
                fail("unsupported binary operator in accepted AST: " + op);
            }
        }

        void append_assign_op(const string& op) {
            if (op == "=") {
                out_ += ".assign";
            } else if (op == "+=") {
                out_ += ".addAssign";
            } else if (op == "-=") {
                out_ += ".subAssign";
            } else if (op == "*=") {
                out_ += ".mulAssign";
            } else if (op == "/=") {
                out_ += ".divAssign";
            } else if (op == "%=") {
                out_ += ".modAssign";
            } else if (op == "<<=") {
                out_ += ".shlAssign";
            } else if (op == ">>=") {
                out_ += ".shrAssign";
            } else if (op == "&=") {
                out_ += ".andAssign";
            } else if (op == "|=") {
                out_ += ".orAssign";
            } else if (op == "^=") {
                out_ += ".xorAssign";
            } else {
                fail("unsupported assignment operator in accepted AST: " + op);
            }
        }

        void append_inc_dec_op(const string& op) {
            if (op == "increment") {
                out_ += ".increment";
            } else if (op == "decrement") {
                out_ += ".decrement";
            } else {
                fail("unsupported increment/decrement operator in accepted AST: " + op);
            }
        }

        void append_expr(const nl_expr* expression) {
            if (!ok_) {
                return;
            }
            if (expression == nullptr) {
                fail("accepted AST contains a null expression.");
                return;
            }
            switch (expression->kind_) {
                case nl_expr_kind::literal:
                    out_ += "(Expr.literal ";
                    append_scalar_type(expression->type_.scalar_);
                    out_ += ' ';
                    append_literal(expression->type_.scalar_, expression->literal_value_);
                    out_ += ' ';
                    append_span(expression->span_);
                    out_ += ")";
                    return;
                case nl_expr_kind::name:
                    out_ += "(Expr.name ";
                    append_binding(expression->binding_);
                    out_ += ' ';
                    append_p1_type(expression->type_);
                    out_ += ' ';
                    append_span(expression->span_);
                    out_ += ")";
                    return;
                case nl_expr_kind::member:
                    out_ += "(Expr.member ";
                    append_expr(expression->base_);
                    out_ += ' ';
                    append_lean_string(out_, expression->member_field_);
                    out_ += ' ';
                    append_field_type(expression->type_);
                    out_ += ' ';
                    append_span(expression->span_);
                    out_ += ")";
                    return;
                case nl_expr_kind::index_array:
                    out_ += "(Expr.indexArray ";
                    append_expr(expression->base_);
                    out_ += ' ';
                    append_expr(expression->index_);
                    out_ += ' ';
                    append_word_width(expression->type_.scalar_);
                    out_ += ' ';
                    append_span(expression->span_);
                    out_ += ")";
                    return;
                case nl_expr_kind::index_pointer:
                    out_ += "(Expr.indexPointer ";
                    append_lean_string(out_, expression->pointer_parameter_);
                    out_ += ' ';
                    append_expr(expression->index_);
                    out_ += ' ';
                    append_word_width(expression->type_.scalar_);
                    out_ += ' ';
                    append_span(expression->span_);
                    out_ += ")";
                    return;
                case nl_expr_kind::unary:
                    out_ += "(Expr.unary ";
                    append_unary_op(expression->op_);
                    out_ += ' ';
                    append_expr(expression->operand_);
                    out_ += ' ';
                    append_scalar_type(expression->type_.scalar_);
                    out_ += ' ';
                    append_span(expression->span_);
                    out_ += ")";
                    return;
                case nl_expr_kind::binary:
                    out_ += "(Expr.binary ";
                    append_binary_op(expression->op_);
                    out_ += ' ';
                    append_expr(expression->left_);
                    out_ += ' ';
                    append_expr(expression->right_);
                    out_ += ' ';
                    append_scalar_type(expression->type_.scalar_);
                    out_ += ' ';
                    append_span(expression->span_);
                    out_ += ")";
                    return;
                case nl_expr_kind::cast:
                    out_ += "(Expr.cast ";
                    append_scalar_type(expression->target_type_.scalar_);
                    out_ += ' ';
                    append_expr(expression->operand_);
                    out_ += ' ';
                    append_scalar_type(expression->type_.scalar_);
                    out_ += ' ';
                    append_span(expression->span_);
                    out_ += ")";
                    return;
                case nl_expr_kind::call:
                    out_ += "(Expr.call ";
                    append_lean_string(out_, expression->callee_);
                    out_ += " [";
                    for (size_t index = 0; index < expression->arguments_.size(); ++index) {
                        if (index != 0) {
                            out_ += ", ";
                        }
                        append_expr(expression->arguments_[index]);
                    }
                    out_ += "] ";
                    append_p1_type(expression->type_);
                    out_ += ' ';
                    append_span(expression->span_);
                    out_ += ")";
                    return;
                case nl_expr_kind::conditional:
                    out_ += "(Expr.conditional ";
                    append_expr(expression->condition_);
                    out_ += ' ';
                    append_expr(expression->then_);
                    out_ += ' ';
                    append_expr(expression->else_);
                    out_ += ' ';
                    append_scalar_type(expression->type_.scalar_);
                    out_ += ' ';
                    append_span(expression->span_);
                    out_ += ")";
                    return;
            }
            fail("unsupported expression kind in accepted AST.");
        }

        void append_lvalue(const nl_expr* target) {
            if (!ok_) {
                return;
            }
            if (target == nullptr) {
                fail("accepted AST contains a null assignment target.");
                return;
            }
            switch (target->kind_) {
                case nl_expr_kind::name:
                    out_ += "(LValue.name ";
                    append_binding(target->binding_);
                    out_ += ' ';
                    append_p1_type(target->type_);
                    out_ += ' ';
                    append_span(target->span_);
                    out_ += ")";
                    return;
                case nl_expr_kind::member:
                    out_ += "(LValue.member ";
                    append_expr(target->base_);
                    out_ += ' ';
                    append_lean_string(out_, target->member_field_);
                    out_ += ' ';
                    append_field_type(target->type_);
                    out_ += ' ';
                    append_span(target->span_);
                    out_ += ")";
                    return;
                case nl_expr_kind::index_array:
                    out_ += "(LValue.indexArray ";
                    append_expr(target->base_);
                    out_ += ' ';
                    append_expr(target->index_);
                    out_ += ' ';
                    append_word_width(target->type_.scalar_);
                    out_ += ' ';
                    append_span(target->span_);
                    out_ += ")";
                    return;
                case nl_expr_kind::index_pointer:
                    out_ += "(LValue.indexPointer ";
                    append_lean_string(out_, target->pointer_parameter_);
                    out_ += ' ';
                    append_expr(target->index_);
                    out_ += ' ';
                    append_word_width(target->type_.scalar_);
                    out_ += ' ';
                    append_span(target->span_);
                    out_ += ")";
                    return;
                default:
                    fail("assignment target is not a supported lvalue in accepted AST.");
            }
        }

        void append_initializer(const nl_initializer& initializer) {
            if (!ok_) {
                return;
            }
            switch (initializer.kind_) {
                case nl_initializer_kind::expression:
                    out_ += "(.expression ";
                    append_expr(initializer.expr_);
                    out_ += ")";
                    return;
                case nl_initializer_kind::zero:
                    out_ += ".zero";
                    return;
                case nl_initializer_kind::default_:
                    out_ += ".default";
                    return;
            }
            fail("unsupported initializer kind in accepted AST.");
        }

        void append_local_decl(const nl_local_decl& declaration) {
            if (!ok_) {
                return;
            }
            out_ += "{ id := ";
            append_lean_string(out_, declaration.id_);
            out_ += ", name := ";
            append_lean_string(out_, declaration.name_);
            out_ += ", type := ";
            append_p1_type(declaration.type_);
            out_ += ", isConst := ";
            out_ += boolean_text(declaration.is_const_);
            out_ += ", isConstexpr := ";
            out_ += boolean_text(declaration.is_constexpr_);
            out_ += ", initializer := ";
            append_initializer(declaration.initializer_);
            out_ += ", attributes := ";
            append_lean_string_list(out_, declaration.attributes_);
            out_ += ", span := ";
            append_span(declaration.span_);
            out_ += " }";
        }

        void append_parameter(const nl_parameter& parameter) {
            if (!ok_) {
                return;
            }
            out_ += "{ id := ";
            append_lean_string(out_, parameter.id_);
            out_ += ", name := ";
            append_lean_string(out_, parameter.name_);
            out_ += ", type := ";
            append_p1_type(parameter.type_);
            out_ += ", isConst := ";
            out_ += boolean_text(parameter.is_const_);
            out_ += ", attributes := ";
            append_lean_string_list(out_, parameter.attributes_);
            out_ += ", span := ";
            append_span(parameter.span_);
            out_ += " }";
        }

        void append_var_decl_payload(const nl_stmt& statement) {
            if (!ok_) {
                return;
            }
            if (statement.kind_ != nl_stmt_kind::var_decl) {
                fail("expected a var_decl statement payload in accepted AST.");
                return;
            }
            out_ += "{ declarations := [";
            for (size_t index = 0; index < statement.declarations_.size(); ++index) {
                if (index != 0) {
                    out_ += ", ";
                }
                append_local_decl(statement.declarations_[index]);
            }
            out_ += "], span := ";
            append_span(statement.span_);
            out_ += " }";
        }

        void append_assign_payload(const nl_stmt& statement) {
            if (!ok_) {
                return;
            }
            if (statement.kind_ != nl_stmt_kind::assign) {
                fail("expected an assign statement payload in accepted AST.");
                return;
            }
            out_ += "{ target := ";
            append_lvalue(statement.target_);
            out_ += ", op := ";
            append_assign_op(statement.op_);
            out_ += ", value := ";
            append_expr(statement.value_);
            out_ += ", span := ";
            append_span(statement.span_);
            out_ += " }";
        }

        void append_inc_dec_payload(const nl_stmt& statement) {
            if (!ok_) {
                return;
            }
            if (statement.kind_ != nl_stmt_kind::inc_dec) {
                fail("expected an inc_dec statement payload in accepted AST.");
                return;
            }
            out_ += "{ target := ";
            append_lvalue(statement.target_);
            out_ += ", op := ";
            append_inc_dec_op(statement.op_);
            out_ += ", span := ";
            append_span(statement.span_);
            out_ += " }";
        }

        void append_block_payload(const nl_stmt* block, const int indent) {
            (void) indent;
            if (!ok_) {
                return;
            }
            if (block == nullptr || block->kind_ != nl_stmt_kind::block) {
                fail("expected a block in accepted AST.");
                return;
            }
            out_ += "({ statements := [";
            for (size_t index = 0; index < block->statements_.size(); ++index) {
                if (index != 0) {
                    out_ += ", ";
                }
                append_stmt(block->statements_[index], indent + 2);
            }
            out_ += "], span := ";
            append_span(block->span_);
            out_ += " } : Block)";
        }

        void append_option_expr(const nl_expr* expression) {
            if (!ok_) {
                return;
            }
            if (expression == nullptr) {
                out_ += "none";
                return;
            }
            out_ += "(some ";
            append_expr(expression);
            out_ += ")";
        }

        void append_option_block(const nl_stmt* block, const int indent) {
            if (!ok_) {
                return;
            }
            if (block == nullptr) {
                out_ += "none";
                return;
            }
            out_ += "(some ";
            append_block_payload(block, indent);
            out_ += ")";
        }

        void append_for_init(const nl_stmt* init, const int indent) {
            if (!ok_) {
                return;
            }
            if (init == nullptr) {
                out_ += "none";
                return;
            }
            if (init->kind_ == nl_stmt_kind::var_decl) {
                out_ += "(some (ForInit.varDecl ";
                append_var_decl_payload(*init);
                out_ += "))";
                return;
            }
            if (init->kind_ == nl_stmt_kind::assign) {
                out_ += "(some (ForInit.assign ";
                append_assign_payload(*init);
                out_ += "))";
                return;
            }
            if (init->kind_ == nl_stmt_kind::inc_dec) {
                out_ += "(some (ForInit.incDec ";
                append_inc_dec_payload(*init);
                out_ += "))";
                return;
            }
            (void) indent;
            fail("unsupported for-init statement in accepted AST.");
        }

        void append_for_step(const nl_stmt* step) {
            if (!ok_) {
                return;
            }
            if (step == nullptr) {
                out_ += "none";
                return;
            }
            if (step->kind_ == nl_stmt_kind::assign) {
                out_ += "(some (ForStep.assign ";
                append_assign_payload(*step);
                out_ += "))";
                return;
            }
            if (step->kind_ == nl_stmt_kind::inc_dec) {
                out_ += "(some (ForStep.incDec ";
                append_inc_dec_payload(*step);
                out_ += "))";
                return;
            }
            fail("unsupported for-step statement in accepted AST.");
        }

        void append_stmt(const nl_stmt* statement, const int indent) {
            if (!ok_) {
                return;
            }
            if (statement == nullptr) {
                fail("accepted AST contains a null statement.");
                return;
            }
            switch (statement->kind_) {
                case nl_stmt_kind::block:
                    out_ += "Stmt.block ";
                    append_block_payload(statement, indent + 2);
                    return;
                case nl_stmt_kind::var_decl:
                    out_ += "Stmt.varDecl ";
                    append_var_decl_payload(*statement);
                    return;
                case nl_stmt_kind::assign:
                    out_ += "Stmt.assign ";
                    append_assign_payload(*statement);
                    return;
                case nl_stmt_kind::inc_dec:
                    out_ += "Stmt.incDec ";
                    append_inc_dec_payload(*statement);
                    return;
                case nl_stmt_kind::if_:
                    out_ += "Stmt.ifStmt ";
                    append_expr(statement->condition_);
                    out_ += ' ';
                    append_block_payload(statement->then_, indent + 2);
                    out_ += ' ';
                    append_option_block(statement->else_, indent + 2);
                    out_ += ' ';
                    append_span(statement->span_);
                    return;
                case nl_stmt_kind::for_:
                    out_ += "Stmt.forStmt ";
                    append_for_init(statement->init_, indent + 2);
                    out_ += ' ';
                    append_option_expr(statement->condition_);
                    out_ += ' ';
                    append_for_step(statement->step_);
                    out_ += ' ';
                    append_block_payload(statement->body_, indent + 2);
                    out_ += ' ';
                    append_lean_string(out_, statement->loop_id_);
                    out_ += ' ';
                    append_span(statement->span_);
                    return;
                case nl_stmt_kind::while_:
                    out_ += "Stmt.whileStmt ";
                    append_expr(statement->condition_);
                    out_ += ' ';
                    append_block_payload(statement->body_, indent + 2);
                    out_ += ' ';
                    append_lean_string(out_, statement->loop_id_);
                    out_ += ' ';
                    append_span(statement->span_);
                    return;
                case nl_stmt_kind::do_while_:
                    out_ += "Stmt.doWhileStmt ";
                    append_block_payload(statement->body_, indent + 2);
                    out_ += ' ';
                    append_expr(statement->condition_);
                    out_ += ' ';
                    append_lean_string(out_, statement->loop_id_);
                    out_ += ' ';
                    append_span(statement->span_);
                    return;
                case nl_stmt_kind::break_:
                    out_ += "Stmt.breakStmt ";
                    append_span(statement->span_);
                    return;
                case nl_stmt_kind::continue_:
                    out_ += "Stmt.continueStmt ";
                    append_span(statement->span_);
                    return;
                case nl_stmt_kind::return_:
                    out_ += "Stmt.returnStmt ";
                    append_option_expr(statement->value_);
                    out_ += ' ';
                    append_span(statement->span_);
                    return;
                case nl_stmt_kind::expr_stmt:
                    out_ += "Stmt.exprStmt ";
                    append_expr(statement->expr_);
                    out_ += ' ';
                    append_span(statement->span_);
                    return;
            }
            fail("unsupported statement kind in accepted AST.");
        }

        void append_function(const nl_function* function) {
            if (!ok_) {
                return;
            }
            if (function == nullptr) {
                fail("accepted AST contains a null function.");
                return;
            }
            out_ += "{ qualifiedName := ";
            append_lean_string(out_, function->qualified_name_);
            out_ += ", name := ";
            append_lean_string(out_, function->name_);
            out_ += ", namespaceParts := ";
            append_lean_string_list(out_, function->namespace_);
            out_ += ", returnType := ";
            append_p1_type(function->return_type_);
            out_ += ", parameters := [";
            for (size_t index = 0; index < function->parameters_.size(); ++index) {
                if (index != 0) {
                    out_ += ", ";
                }
                append_parameter(function->parameters_[index]);
            }
            out_ += "], isNoexcept := ";
            out_ += boolean_text(function->is_noexcept_);
            out_ += ", specifiers := ";
            append_lean_string_list(out_, function->specifiers_);
            out_ += ", attributes := ";
            append_lean_string_list(out_, function->attributes_);
            out_ += ", body := ";
            append_block_payload(function->body_, 2);
            out_ += ", span := ";
            append_span(function->span_);
            out_ += " }";
        }

        void append_field_default(const nl_struct_field& field) {
            if (!ok_) {
                return;
            }
            if (field.type_.kind_ == nl_type_kind::scalar) {
                if (field.type_.scalar_ == "bool") {
                    const string value = field.initializer_.zero_ ? "false" : field.initializer_.value_;
                    if (value != "true" && value != "false") {
                        fail("bool struct field default is not true/false in accepted AST.");
                        return;
                    }
                    out_ += value;
                    return;
                }
                const string value = field.initializer_.zero_ ? "0" : field.initializer_.value_;
                if (!is_digits(value)) {
                    fail("unsigned struct field default is not a non-negative decimal integer in accepted AST.");
                    return;
                }
                out_ += "(BitVec.ofNat ";
                out_ += to_string(static_cast<uint64_t>(field.type_.width_));
                out_ += ' ';
                out_ += value;
                out_ += ")";
                return;
            }
            if (field.type_.kind_ == nl_type_kind::array) {
                out_ += "(ArrayType.zero { element := ";
                append_word_width(field.type_.element_);
                out_ += ", length := ";
                out_ += to_string(static_cast<uint64_t>(field.type_.length_));
                out_ += " })";
                return;
            }
            fail("unsupported struct field type in accepted AST.");
        }

        void append_struct(const nl_struct_def& definition) {
            if (!ok_) {
                return;
            }
            out_ += "{ name := ";
            append_lean_string(out_, definition.name_);
            out_ += ", fields := [";
            for (size_t index = 0; index < definition.fields_.size(); ++index) {
                if (index != 0) {
                    out_ += ", ";
                }
                const nl_struct_field& field = definition.fields_[index];
                out_ += "{ name := ";
                append_lean_string(out_, field.name_);
                out_ += ", type := ";
                append_field_type(field.type_);
                out_ += ", default := ";
                append_field_default(field);
                out_ += " }";
            }
            out_ += "] }";
        }

        void append_constant(const nl_constant& constant) {
            if (!ok_) {
                return;
            }
            out_ += "{ name := ";
            append_lean_string(out_, constant.name_);
            out_ += ", qualifiedName := ";
            append_lean_string(out_, constant.qualified_name_);
            out_ += ", namespaceParts := ";
            append_lean_string_list(out_, constant.namespace_);
            out_ += ", type := ";
            append_scalar_type(constant.type_.scalar_);
            out_ += ", value := ";
            append_literal(constant.type_.scalar_, constant.value_);
            out_ += ", isConstexpr := ";
            out_ += boolean_text(constant.is_constexpr_);
            out_ += ", span := ";
            append_span(constant.span_);
            out_ += " }";
        }

        void append_source_file(const nl_source_file& file) {
            if (!ok_) {
                return;
            }
            out_ += "{ path := ";
            append_lean_string(out_, file.path_);
            out_ += ", sha256 := ";
            append_lean_string(out_, file.sha256_);
            out_ += " }";
        }

        void append_compile_recipe(const nl_compile_recipe& compile) {
            if (!ok_) {
                return;
            }
            out_ += "{ clangVersion := ";
            append_lean_string(out_, compile.clang_version_);
            out_ += ", targetTriple := ";
            append_lean_string(out_, compile.target_triple_);
            out_ += ", cxxStandard := ";
            append_lean_string(out_, compile.cxx_standard_);
            out_ += ", flags := ";
            append_lean_string_list(out_, compile.flags_);
            out_ += ", defines := ";
            append_lean_string_list(out_, compile.defines_);
            out_ += " }";
        }

        void append_contract_access(const string& access) {
            if (!ok_) {
                return;
            }
            if (access == "read") {
                out_ += ".read";
            } else if (access == "write") {
                out_ += ".write";
            } else if (access == "read_write") {
                out_ += ".readWrite";
            } else {
                fail("unsupported contract access mode in accepted AST: " + access);
            }
        }

        void append_contract_length(const nl_contract_region& region) {
            if (!ok_) {
                return;
            }
            if (region.length_is_parameter_) {
                out_ += "(LengthSpec.parameter ";
                append_lean_string(out_, region.length_parameter_);
                out_ += ")";
            } else {
                out_ += "(LengthSpec.constant ";
                out_ += to_string(static_cast<uint64_t>(region.length_constant_));
                out_ += ")";
            }
        }

        void append_contract_relation(const string& relation) {
            if (!ok_) {
                return;
            }
            if (relation == "disjoint") {
                out_ += ".disjoint";
            } else if (relation == "may_alias") {
                out_ += ".mayAlias";
            } else {
                fail("unsupported contract alias relation in accepted AST: " + relation);
            }
        }

        void append_contract_measure(const nl_contract_measure& measure) {
            if (!ok_) {
                return;
            }
            switch (measure.kind_) {
                case nl_contract_measure_kind::literal:
                    out_ += "(Measure.literal ";
                    out_ += to_string(static_cast<uint64_t>(measure.value_));
                    out_ += ")";
                    return;
                case nl_contract_measure_kind::parameter:
                    out_ += "(Measure.parameter ";
                    append_lean_string(out_, measure.name_);
                    out_ += ")";
                    return;
                case nl_contract_measure_kind::local:
                    out_ += "(Measure.local ";
                    append_lean_string(out_, measure.name_);
                    out_ += ")";
                    return;
                case nl_contract_measure_kind::add:
                case nl_contract_measure_kind::sub:
                    if (measure.left_ == nullptr || measure.right_ == nullptr) {
                        fail("contract measure binary node is missing an operand.");
                        return;
                    }
                    out_ += measure.kind_ == nl_contract_measure_kind::add ? "(Measure.add " : "(Measure.sub ";
                    append_contract_measure(*measure.left_);
                    out_ += ' ';
                    append_contract_measure(*measure.right_);
                    out_ += ")";
                    return;
            }
            fail("unsupported contract measure kind in accepted AST.");
        }

        void append_contract_region(const nl_contract_region& region) {
            if (!ok_) {
                return;
            }
            if (region.alignment_ != "natural") {
                fail("unsupported contract region alignment in accepted AST: " + region.alignment_);
                return;
            }
            out_ += "{ pointerParameter := ";
            append_lean_string(out_, region.pointer_parameter_);
            out_ += ", elementType := ";
            append_word_width(region.element_type_);
            out_ += ", access := ";
            append_contract_access(region.access_);
            out_ += ", length := ";
            append_contract_length(region);
            out_ += ", nullWhenLengthZero := ";
            out_ += boolean_text(region.null_when_length_zero_);
            out_ += ", alignment := .natural }";
        }

        void append_contract_alias(const nl_contract_alias& alias) {
            if (!ok_) {
                return;
            }
            out_ += "{ left := ";
            append_lean_string(out_, alias.left_);
            out_ += ", right := ";
            append_lean_string(out_, alias.right_);
            out_ += ", relation := ";
            append_contract_relation(alias.relation_);
            out_ += " }";
        }

        void append_contract_loop(const nl_contract_loop& loop) {
            if (!ok_) {
                return;
            }
            out_ += "{ loopId := ";
            append_lean_string(out_, loop.loop_id_);
            out_ += ", sourceSpan := ";
            append_span(loop.span_);
            out_ += ", measure := ";
            append_contract_measure(loop.measure_);
            out_ += " }";
        }

        void append_entry_contract_def() {
            if (!ok_) {
                return;
            }
            out_ += "\ndef entryContract : NexusLift.P1.Contract :=\n";
            out_ += "  { regions := [";
            for (size_t index = 0; index < contract_.regions_.size(); ++index) {
                if (index != 0) {
                    out_ += ", ";
                }
                append_contract_region(contract_.regions_[index]);
            }
            out_ += "],\n    aliasing := [";
            for (size_t index = 0; index < contract_.aliasing_.size(); ++index) {
                if (index != 0) {
                    out_ += ", ";
                }
                append_contract_alias(contract_.aliasing_[index]);
            }
            out_ += "],\n    loops := [";
            for (size_t index = 0; index < contract_.loops_.size(); ++index) {
                if (index != 0) {
                    out_ += ", ";
                }
                append_contract_loop(contract_.loops_[index]);
            }
            out_ += "] }\n";
        }

        void append_provenance_def() {
            if (!ok_) {
                return;
            }
            out_ += "  { schemaVersion := \"1.0.0\",\n";
            out_ += "    status := \"accepted\",\n";
            out_ += "    profile := { id := ";
            append_lean_string(out_, profile_.id_);
            out_ += ", version := ";
            append_lean_string(out_, profile_.version_);
            out_ += ", sha256 := ";
            append_lean_string(out_, profile_.sha256_);
            out_ += " },\n";
            out_ += "    tool := { name := ";
            append_lean_string(out_, nl_tool_name());
            out_ += ", version := ";
            append_lean_string(out_, nl_tool_version());
            out_ += ", sourceCommit := ";
            append_lean_string(out_, nl_source_commit());
            out_ += " },\n";
            out_ += "    source := { translationUnit := ";
            append_source_file(frontend_.translation_unit_file_);
            out_ += ", files := [";
            for (size_t index = 0; index < frontend_.source_files_.size(); ++index) {
                if (index != 0) {
                    out_ += ", ";
                }
                append_source_file(frontend_.source_files_[index]);
            }
            out_ += "], compile := ";
            append_compile_recipe(frontend_.compile_);
            out_ += " },\n";
            out_ += "    contract := { schemaVersion := ";
            append_lean_string(out_, contract_.schema_version_);
            out_ += ", sha256 := ";
            append_lean_string(out_, contract_.sha256_);
            out_ += ", functionName := ";
            append_lean_string(out_, contract_.function_qualified_name_);
            out_ += ", sourceFile := ";
            append_lean_string(out_, contract_.source_file_);
            out_ += ", sourceSha256 := ";
            append_lean_string(out_, contract_.source_sha256_);
            out_ += ", notes := ";
            append_lean_string(out_, contract_.notes_);
            out_ += " },\n";
            out_ += R"(    integrity := { algorithm := "sha256", canonicalization := "RFC8785-JCS", sha256 := )";
            append_lean_string(out_, canonical_ast_json_sha256_);
            out_ += " },\n";
            out_ += "    canonicalAstJsonSha256 := ";
            append_lean_string(out_, canonical_ast_json_sha256_);
            out_ += ",\n    structs := [";
            for (size_t index = 0; index < frontend_.structs_.size(); ++index) {
                if (index != 0) {
                    out_ += ", ";
                }
                const nl_struct_def& definition = frontend_.structs_[index];
                out_ += "{ name := ";
                append_lean_string(out_, definition.name_);
                out_ += ", qualifiedName := ";
                append_lean_string(out_, definition.qualified_name_);
                out_ += ", namespaceParts := ";
                append_lean_string_list(out_, definition.namespace_);
                out_ += ", span := ";
                append_span(definition.span_);
                out_ += ", fields := [";
                for (size_t field_index = 0; field_index < definition.fields_.size(); ++field_index) {
                    if (field_index != 0) {
                        out_ += ", ";
                    }
                    out_ += "{ name := ";
                    append_lean_string(out_, definition.fields_[field_index].name_);
                    out_ += ", span := ";
                    append_span(definition.fields_[field_index].span_);
                    out_ += " }";
                }
                out_ += "] }";
            }
            out_ += "] }\n";
        }

        void append_program_def() {
            if (!ok_) {
                return;
            }
            out_ += "\ndef program : NexusLift.P1.Program :=\n";
            out_ += "  { entryFunction := ";
            append_lean_string(out_, frontend_.entry_function_);
            out_ += ",\n    functions := [\n";
            for (size_t index = 0; index < frontend_.functions_.size(); ++index) {
                out_ += "      ";
                append_function(frontend_.functions_[index].get());
                if (index + 1 < frontend_.functions_.size()) {
                    out_ += ",";
                }
                out_ += "\n";
            }
            out_ += "    ],\n    structs := [";
            for (size_t index = 0; index < frontend_.structs_.size(); ++index) {
                if (index != 0) {
                    out_ += ", ";
                }
                append_struct(frontend_.structs_[index]);
            }
            out_ += "],\n    constants := [";
            for (size_t index = 0; index < frontend_.constants_.size(); ++index) {
                if (index != 0) {
                    out_ += ", ";
                }
                append_constant(frontend_.constants_[index]);
            }
            out_ += "] }\n";
        }
    };

    bool read_file_text(const path& file, string& out) { return nl_read_file(file, out); }

    struct lean_process_result {
        int exit_code = -1;
        string stdout_output;
        string stderr_output;
        string error;
        bool started = false;
    };

    lean_process_result run_lean_process(const path& work_dir, const string& executable,
                                         const vector<string>& arguments) {
        lean_process_result result;
        try {
            process child;
            child.set_capture_stdout(true).set_capture_stderr(true).set_work_dir(work_dir);
            child.start(executable, arguments);
            const int waited = child.wait(milliseconds{180000});
            if (waited == -1) {
                child.terminate();
                result.error = "external Lean process timed out.";
                return result;
            }
            result.stdout_output = child.stdout_output();
            result.stderr_output = child.stderr_output();
            result.exit_code = child.exit_code();
            result.started = true;
            return result;
        } catch (const exception& error) {
            result.error = error.what();
            return result;
        }
    }
} // namespace


bool nl_encode_canonical_ast_lean(const nl_frontend_output& frontend, const nl_contract_info& contract,
                                  const nl_profile_info& profile, const string& canonical_ast_json_sha256, string& out,
                                  string& error) {
    lean_encoder encoder(frontend, contract, profile, canonical_ast_json_sha256);
    return encoder.encode(out, error);
}

bool nl_check_canonical_ast_lean(const path& root, const path& lean_file, vector<nl_diagnostic>& diagnostics,
                                 int& fatal_exit) {
    fatal_exit = 0;
    const path formal_dir = root / "formal";
    string toolchain;
    if (!read_file_text(formal_dir / "lean-toolchain", toolchain)) {
        nl_add_diagnostic(diagnostics, "NL-TOOLCHAIN", "error",
                          "formal/lean-toolchain cannot be read; cannot verify the Lean toolchain.");
        fatal_exit = 3;
        return false;
    }
    if (nl_trim(toolchain) != "leanprover/lean4:v4.37.1") {
        nl_add_diagnostic(diagnostics, "NL-TOOLCHAIN", "error", "formal/lean-toolchain is not pinned to Lean 4.37.1.");
        fatal_exit = 3;
        return false;
    }
    vector<string> version_args;
    version_args.push_back("env");
    version_args.push_back("lean");
    version_args.push_back("--version");
    const lean_process_result version = run_lean_process(formal_dir, "lake", version_args);
    if (!version.started || version.exit_code != 0 || version.stdout_output.find("version 4.37.1") == string::npos) {
        nl_add_diagnostic(diagnostics, "NL-TOOLCHAIN", "error", "Lean 4.37.1 is unavailable through 'lake env lean'.");
        fatal_exit = 3;
        return false;
    }
    vector<string> check_args;
    check_args.push_back("env");
    check_args.push_back("lean");
    check_args.push_back(lean_file.lexically_normal().str());
    const lean_process_result check = run_lean_process(formal_dir, "lake", check_args);
    if (!check.started || check.exit_code != 0) {
        nl_add_diagnostic(diagnostics, "NL-INTERNAL", "error",
                          "generated canonical.ast.lean failed Lean type checking.");
        fatal_exit = 4;
        return false;
    }
    return true;
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
