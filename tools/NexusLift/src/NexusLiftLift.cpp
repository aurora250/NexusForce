#include "NexusLiftLift.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

namespace {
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

    string scalar_constructor(const string& scalar) {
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
        return string();
    }

    string word_constructor(const string& scalar) {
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
        return string();
    }

    bool read_string_field(const json_value& object, const char* key, string& out) {
        return nl_read_string(nl_member(object, key), out);
    }

    bool read_bool_field(const json_value& object, const char* key, bool& out) {
        return nl_read_bool(nl_member(object, key), out);
    }

    bool read_u64_field(const json_value& object, const char* key, uint64_t& out) {
        return nl_read_u64(nl_member(object, key), out);
    }

    bool read_span(const json_value& owner, nl_source_span& span) {
        const json_value* span_value = nl_member(owner, "span");
        if (span_value == nullptr || !span_value->is_object()) {
            return false;
        }
        uint64_t begin_line = 0;
        uint64_t begin_column = 0;
        uint64_t end_line = 0;
        uint64_t end_column = 0;
        if (!read_string_field(*span_value, "file", span.file_) ||
            !read_u64_field(*span_value, "begin_line", begin_line) ||
            !read_u64_field(*span_value, "begin_column", begin_column) ||
            !read_u64_field(*span_value, "end_line", end_line) ||
            !read_u64_field(*span_value, "end_column", end_column)) {
            return false;
        }
        span.begin_line_ = begin_line;
        span.begin_column_ = begin_column;
        span.end_line_ = end_line;
        span.end_column_ = end_column;
        span.valid_ = true;
        return true;
    }

    string module_component(const string& entry) {
        string base;
        for (size_t index = 0; index < entry.size(); ++index) {
            const auto ch = static_cast<unsigned char>(entry[index]);
            const bool allowed =
                    (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_';
            if (allowed) {
                base += static_cast<char>(ch);
            } else {
                base += '_';
            }
        }
        if (base.empty()) {
            base = "entry";
        }
        if (base[0] >= '0' && base[0] <= '9') {
            base = "E_" + base;
        }
        const string hash = nl_sha256_hex(entry);
        return base + "_" + hash.substr(0, 12);
    }

    class lift_builder {
    public:
        lift_builder(const nl_bundle_validation& result, const nl_contract_info& contract,
                     vector<nl_diagnostic>& diagnostics) :
        result_(result),
        diagnostics_(diagnostics),
        contract_(&contract) {}

        bool prepare() {
            const json_value& root = result_.canonical_document_.root();
            const json_value* ast = nl_member(root, "ast");
            if (ast == nullptr || !ast->is_object()) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                  "candidate lift requires an object canonical AST.", string(), "lift");
                return false;
            }
            const json_value* entry_name = nl_member(*ast, "entry_function");
            if (!nl_read_string(entry_name, entry_name_)) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                  "candidate lift requires an entry function name.", string(), "lift");
                return false;
            }
            const json_value* functions = nl_member(*ast, "functions");
            if (functions == nullptr || !functions->is_array()) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                  "candidate lift requires a canonical function list.", entry_name_, "lift");
                return false;
            }
            const json_array function_array = functions->as_array();
            for (const json_value* function = function_array.begin(); function != function_array.end(); ++function) {
                if (function == nullptr || !function->is_object()) {
                    continue;
                }
                string qualified_name;
                if (read_string_field(*function, "qualified_name", qualified_name) && qualified_name == entry_name_) {
                    entry_ = function;
                    break;
                }
            }
            if (entry_ == nullptr) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                  "candidate lift cannot find the canonical entry function.", entry_name_, "lift");
                return false;
            }
            if (result_.entry_function_ != entry_name_) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                  "candidate lift entry binding disagrees with the accepted bundle.", entry_name_,
                                  "lift");
                return false;
            }
            module_component_ = module_component(entry_name_);
            return true;
        }

        bool scan() {
            bool ok = true;
            if (result_.function_names_.size() != 1) {
                nl_add_diagnostic(diagnostics_, "NL-P1-UNSUPPORTED", "error",
                                  "lift supports a single-entry, call-free closure only; the accepted "
                                  "closure has " +
                                          to_string(static_cast<uint64_t>(result_.function_names_.size())) +
                                          " functions.",
                                  entry_name_, "lift");
                ok = false;
            }
            const json_value* return_type = nl_member(*entry_, "return_type");
            string return_kind;
            if (!type_kind(return_type, return_kind)) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                  "candidate lift cannot read the entry return type.", entry_name_, "lift");
                return false;
            }
            return_type_kind_ = return_kind;
            if (return_kind != "scalar" && return_kind != "void") {
                unsupported(*entry_, "lift does not support array, struct or pointer return types; only scalar/void "
                                     "returns are covered.");
                ok = false;
            }
            const json_value* parameters = nl_member(*entry_, "parameters");
            if (parameters == nullptr || !parameters->is_array()) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error", "candidate lift cannot read entry parameters.",
                                  entry_name_, "lift");
                return false;
            }
            const json_array parameter_array = parameters->as_array();
            for (const json_value* parameter = parameter_array.begin(); parameter != parameter_array.end();
                 ++parameter) {
                if (parameter == nullptr || !parameter->is_object()) {
                    continue;
                }
                const json_value* type = nl_member(*parameter, "type");
                string kind;
                if (!type_kind(type, kind)) {
                    nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                      "candidate lift cannot read a parameter type.", entry_name_, "lift");
                    return false;
                }
                if (kind == "pointer") {
                    const json_value* pointee = nl_member(*type, "pointee");
                    string pointee_kind;
                    string pointee_name;
                    if (!type_kind(pointee, pointee_kind) ||
                        (pointee_kind != "scalar" || !read_string_field(*pointee, "name", pointee_name) ||
                         word_constructor(pointee_name).empty())) {
                        unsupported(*parameter, "lift supports pointer parameters only when the pointee is an unsigned "
                                                "word.");
                        ok = false;
                    }
                    continue;
                }
                if (kind != "scalar") {
                    unsupported(*parameter, "lift does not support struct, array or pointer local/by-value parameter "
                                            "types.");
                    ok = false;
                }
            }
            const json_value* body = nl_member(*entry_, "body");
            if (body == nullptr || !body->is_object() || !check_statement(*body)) {
                if (body == nullptr || !body->is_object()) {
                    nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                      "candidate lift cannot read the entry body.", entry_name_, "lift");
                    return false;
                }
                ok = false;
            }
            return ok;
        }

        bool emit(string& model_text, string& obligations_text) {
            model_text.clear();
            obligations_text.clear();
            string loop_functions;
            if (!loops_.empty() && !emit_loop_functions(loop_functions)) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                  "candidate lift failed while emitting loop helpers: " + error_, entry_name_, "lift");
                return false;
            }
            string body_code;
            const json_value* body = nl_member(*entry_, "body");
            if (body == nullptr || !body->is_object() || !emit_statement(*body, "s0", 2, body_code)) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                  "candidate lift failed while emitting the shallow body.", entry_name_, "lift");
                return false;
            }
            if (!ok_) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                  "candidate lift failed while emitting the shallow body: " + error_, entry_name_,
                                  "lift");
                return false;
            }

            const bool looped = !loops_.empty();
            model_text += "-- CANDIDATE shallow model generated by the untrusted NexusLift lifter.\n";
            model_text += "-- This file is not proof-checked and is not evidence on its own.\n";
            model_text += "-- The trusted canonical AST module is `NexusLift.Ast`.\n";
            if (looped) {
                model_text += "-- Looped candidate: `LoopCertificates` plus an open `rawModel` builder;\n";
                model_text += "-- no proof or certificate is embedded in this model module.\n";
            }
            model_text += "-- Proof-project placement for this candidate:\n";
            model_text += "--   canonical.ast.lean -> NexusLift/Ast.lean (module NexusLift.Ast)\n";
            model_text += "--   lift.model.lean -> NexusLift/Generated/Model/" + module_component_ +
                          ".lean (module NexusLift.Generated.Model." + module_component_ + ")\n";
            model_text += "--   lift.obligations.lean -> NexusLift/Validation/" + module_component_ + ".lean\n";
            model_text += "\n";
            model_text += "import NexusLift.Ast\n";
            if (looped) {
                model_text += "import NexusLift.P1.ModelLoop\n\n";
            } else {
                model_text += "import NexusLift.P1.Model\n";
                if (uses_inc_dec_) {
                    model_text += "import NexusLift.P1.ModelLoop\n";
                }
                model_text += "\n";
            }
            model_text += "open NexusLift.P1\n\n";
            model_text += "namespace NexusLift.Generated.Model.«";
            model_text += entry_name_;
            model_text += "»\n\n";
            model_text += "def sourceProvenance := NexusLift.Ast.«";
            model_text += entry_name_;
            model_text += "».provenance\n";
            model_text += "def sourceCanonicalAstJsonSha256 : String := sourceProvenance.canonicalAstJsonSha256\n";
            model_text += "def sourceContractSha256 : String := sourceProvenance.contract.sha256\n";
            model_text += "def sourceProfileSha256 : String := sourceProvenance.profile.sha256\n\n";
            model_text += "def liftToolName : String := ";
            append_lean_string(model_text, nl_tool_name());
            model_text += "\ndef liftToolVersion : String := ";
            append_lean_string(model_text, nl_tool_version());
            model_text += "\ndef liftToolSourceCommit : String := ";
            append_lean_string(model_text, nl_source_commit());
            model_text += "\n\n";
            model_text += "def sourceProgram : Program := NexusLift.Ast.«";
            model_text += entry_name_;
            model_text += "».program\n";
            model_text += "def entryContract : Contract := NexusLift.Ast.«";
            model_text += entry_name_;
            model_text += "».entryContract\n";
            if (!looped) {
                model_text += "def entryFunctionName : String := sourceProgram.entryFunction\n";
            }
            model_text += "def entryReturnType : P1Type := ";
            const json_value* return_type = nl_member(*entry_, "return_type");
            if (return_type == nullptr || !emit_type(*return_type, model_text)) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                  "candidate lift failed while emitting the entry return type.", entry_name_, "lift");
                return false;
            }
            model_text += "\n\n";
            model_text += "def contracts : ContractEnv :=\n";
            if (looped) {
                model_text += "  Model.singleEntryContractEnv sourceProgram entryContract\n\n";
            } else {
                model_text += "  fun q => if q = entryFunctionName then some entryContract else none\n\n";
            }
            model_text += "def exprCtx : ExprCtx :=\n";
            model_text += "  { program := sourceProgram, contract := entryContract }\n\n";
            model_text += "/-- Generated shallow control-flow composition.  It propagates non-normal\n";
            model_text += "control and never delegates to a source statement relation. -/\n";
            model_text += "private def continueAfterNormal (result : Outcome StateControl)\n";
            model_text += "    (rest : RuntimeState → Outcome StateControl) : Outcome StateControl :=\n";
            model_text += "  match result with\n";
            model_text += "  | .ok (next, .normal) => rest next\n";
            model_text += "  | .ok (next, control) => .ok (next, control)\n";
            model_text += "  | .ub => .ub\n";
            model_text += "  | .diverge => .diverge\n\n";
            model_text += loop_functions;
            if (looped) {
                model_text += "def entryShallowBody (certificates : LoopCertificates) (s0 : RuntimeState) : "
                              "Outcome StateControl :=\n";
            } else {
                model_text += "def entryShallowBody (s0 : RuntimeState) : Outcome StateControl :=\n";
            }
            model_text += body_code;
            model_text += "\n\n";
            if (looped) {
                model_text += "def runEntry (certificates : LoopCertificates) (inputs : EntryInputs) : "
                              "Outcome Model.EntryResult :=\n";
            } else {
                model_text += "def runEntry (inputs : EntryInputs) : Outcome Model.EntryResult :=\n";
            }
            model_text += "  match sourceProgram.findFunction? sourceProgram.entryFunction with\n";
            model_text += "  | none => .diverge\n";
            model_text += "  | some entry =>\n";
            model_text += "      match bindEntry? entryContract entry inputs with\n";
            model_text += "      | none => .diverge\n";
            model_text += "      | some initial =>\n";
            if (looped) {
                model_text += "          match entryShallowBody certificates initial with\n";
            } else {
                model_text += "          match entryShallowBody initial with\n";
            }
            model_text += "          | .ok (final, control) =>\n";
            model_text += "              match finishCall? entry.returnType (.ok (final, control)) with\n";
            model_text += "              | some (.ok value) => .ok { value := value, regions := final.regions }\n";
            model_text += "              | some .ub => .ub\n";
            model_text += "              | some .diverge => .diverge\n";
            model_text += "              | none => .diverge\n";
            model_text += "          | .ub => .ub\n";
            model_text += "          | .diverge => .diverge\n\n";
            if (looped) {
                model_text += "def rawModel (certificates : LoopCertificates) : Model.Program :=\n";
                model_text += "  { entryFunction := sourceProgram.entryFunction,\n";
                model_text += "    functions := [{ qualifiedName := sourceProgram.entryFunction,\n";
                model_text += "                    execBody := entryShallowBody certificates }],\n";
                model_text += "    contracts := contracts,\n";
                model_text += "    entryContract := entryContract,\n";
                model_text += "    execEntry := runEntry certificates }\n\n";
            } else {
                model_text += "def model : Model.Program :=\n";
                model_text += "  { entryFunction := sourceProgram.entryFunction,\n";
                model_text += "    functions := [{ qualifiedName := sourceProgram.entryFunction,\n";
                model_text += "                    execBody := entryShallowBody }],\n";
                model_text += "    contracts := contracts,\n";
                model_text += "    entryContract := entryContract,\n";
                model_text += "    execEntry := runEntry }\n\n";
            }
            model_text += "end NexusLift.Generated.Model.«";
            model_text += entry_name_;
            model_text += "»\n";

            if (looped) {
                obligations_text += "-- CANDIDATE looped translation-validity obligations generated by the\n";
                obligations_text += "-- untrusted NexusLift lifter.  This file is not proof-checked and is\n";
                obligations_text += "-- not evidence.  The certificate proof fields in `loopCertificates` and\n";
                obligations_text += "-- `translation_valid` use `sorry` placeholders; the gate must prove\n";
                obligations_text += "-- them and replace every placeholder before constructing acceptance\n";
                obligations_text += "-- evidence.\n";
                obligations_text += "-- The trusted source is `NexusLift.Ast`; the raw builder lives in\n";
                obligations_text += "-- module `NexusLift.Generated.Model." + module_component_ + "`.\n\n";
                obligations_text += "import NexusLift.Ast\n";
                obligations_text += "import NexusLift.P1.LiftProtocol\n";
                obligations_text += "import NexusLift.Generated.Model." + module_component_ + "\n\n";
                obligations_text += "open NexusLift.P1\n";
                obligations_text += "open NexusLift.Generated.Model.«";
                obligations_text += entry_name_;
                obligations_text += "»\n\n";
                obligations_text += "namespace NexusLift.Validation.«";
                obligations_text += entry_name_;
                obligations_text += "»\n\n";
                obligations_text += "def sourceContracts : ContractEnv :=\n";
                obligations_text += "  Model.singleEntryContractEnv sourceProgram entryContract\n\n";
                obligations_text +=
                        "def rawCandidate : Lift.RawCandidate sourceProgram sourceContracts entryContract :=\n";
                obligations_text += "  { certificateType := LoopCertificates, rawModel := rawModel }\n\n";
                obligations_text += "def loopCertificates : LoopCertificates :=\n";
                obligations_text += "  {";
                for (size_t index = 0; index < loops_.size(); ++index) {
                    if (index != 0) {
                        obligations_text += ",";
                    }
                    obligations_text += "\n    ";
                    obligations_text += loops_[index].certificate_field_;
                    obligations_text += " := by sorry";
                }
                obligations_text += " }\n\n";
                obligations_text += "def acceptedModel : Model.Program :=\n";
                obligations_text += "  rawCandidate.rawModel loopCertificates\n\n";
                obligations_text += "/-- Candidate translation-validity obligation.  The loop certificate\n";
                obligations_text += "proof fields and this proof are placeholders; this is not accepted evidence. -/\n";
                obligations_text += "theorem translation_valid :\n";
                obligations_text +=
                        "    Translation.Valid sourceProgram sourceContracts entryContract acceptedModel := by\n";
                obligations_text += "  sorry\n\n";
                obligations_text += "-- Gate requirements: check Lift.SingleEntryContractBinding sourceProgram\n";
                obligations_text += "-- entryContract sourceContracts, prove the loop certificates and this theorem,\n";
                obligations_text += "-- and construct acceptance evidence only after every placeholder is gone.\n";
                obligations_text += "end NexusLift.Validation.«";
                obligations_text += entry_name_;
                obligations_text += "»\n";
            } else {
                obligations_text += "-- CANDIDATE translation-validity obligation generated by the untrusted\n";
                obligations_text += "-- NexusLift lifter.  This file is not proof-checked and is not evidence.\n";
                obligations_text += "-- The `sorry` below is an intentional placeholder, not a proof.\n";
                obligations_text += "-- The trusted source is `NexusLift.Ast`; the candidate model lives in\n";
                obligations_text += "-- module `NexusLift.Generated.Model." + module_component_ + "`.\n\n";
                obligations_text += "import NexusLift.Ast\n";
                obligations_text += "import NexusLift.P1.Translation\n";
                obligations_text += "import NexusLift.Generated.Model." + module_component_ + "\n\n";
                obligations_text += "namespace NexusLift.Validation.«";
                obligations_text += entry_name_;
                obligations_text += "»\n\n";
                obligations_text += "def sourceContracts : NexusLift.P1.ContractEnv :=\n";
                obligations_text += "  fun q => if q = ";
                append_lean_string(obligations_text, entry_name_);
                obligations_text += " then some (NexusLift.Ast.«";
                obligations_text += entry_name_;
                obligations_text += "».entryContract) else none\n\n";
                obligations_text += "/-- Candidate translation-validity obligation.  The proof is a placeholder;\n";
                obligations_text += "it must be replaced by a kernel-checked proof before any gate accepts it. -/\n";
                obligations_text += "theorem translation_valid :\n";
                obligations_text += "    NexusLift.P1.Translation.Valid\n";
                obligations_text += "      (NexusLift.Ast.«";
                obligations_text += entry_name_;
                obligations_text += "».program)\n";
                obligations_text += "      sourceContracts\n";
                obligations_text += "      (NexusLift.Ast.«";
                obligations_text += entry_name_;
                obligations_text += "».entryContract)\n";
                obligations_text += "      (NexusLift.Generated.Model.«";
                obligations_text += entry_name_;
                obligations_text += "».model) := by\n";
                obligations_text += "  sorry\n\n";
                obligations_text += "end NexusLift.Validation.«";
                obligations_text += entry_name_;
                obligations_text += "»\n";
            }
            return true;
        }

    private:
        struct loop_info {
            const json_value* node_ = nullptr;
            string function_name_;
            string measure_name_;
            string condition_name_;
            string body_name_;
            string step_name_;
            string init_name_;
            string certificate_field_;
            string loop_id_;
            bool is_for_ = false;
            const json_value* init_ = nullptr;
            const json_value* condition_ = nullptr;
            const json_value* step_ = nullptr;
            const json_value* body_ = nullptr;
        };

        const nl_bundle_validation& result_;
        vector<nl_diagnostic>& diagnostics_;
        const nl_contract_info* contract_ = nullptr;
        const json_value* entry_ = nullptr;
        string entry_name_;
        string module_component_;
        string return_type_kind_;
        bool ok_ = true;
        string error_;
        vector<loop_info> loops_;
        int loop_depth_ = 0;
        bool uses_inc_dec_ = false;

        bool type_kind(const json_value* type, string& kind) {
            return type != nullptr && type->is_object() && read_string_field(*type, "kind", kind);
        }

        bool reject(const json_value& span_owner, const string& message) {
            nl_source_span span;
            if (read_span(span_owner, span)) {
                nl_add_diagnostic(diagnostics_, "NL-P1-UNSUPPORTED", "error", message, entry_name_, "lift", &span);
            } else {
                nl_add_diagnostic(diagnostics_, "NL-P1-UNSUPPORTED", "error", message, entry_name_, "lift");
            }
            return false;
        }

        bool check_statement(const json_value& statement) {
            string kind;
            if (!read_string_field(statement, "kind", kind)) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error", "candidate lift cannot read a statement kind.",
                                  entry_name_, "lift");
                return false;
            }
            if (kind == "block") {
                const json_value* statements = nl_member(statement, "statements");
                if (statements == nullptr || !statements->is_array()) {
                    nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                      "candidate lift cannot read a block statement list.", entry_name_, "lift");
                    return false;
                }
                bool ok = true;
                const json_array array = statements->as_array();
                for (const json_value* child = array.begin(); child != array.end(); ++child) {
                    if (child == nullptr || !child->is_object()) {
                        continue;
                    }
                    if (!check_statement(*child)) {
                        ok = false;
                    }
                }
                return ok;
            }
            if (kind == "var_decl") {
                const json_value* declarations = nl_member(statement, "declarations");
                if (declarations == nullptr || !declarations->is_array()) {
                    nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                      "candidate lift cannot read local declarations.", entry_name_, "lift");
                    return false;
                }
                bool ok = true;
                const json_array array = declarations->as_array();
                for (const json_value* declaration = array.begin(); declaration != array.end(); ++declaration) {
                    if (declaration == nullptr || !declaration->is_object()) {
                        continue;
                    }
                    const json_value* type = nl_member(*declaration, "type");
                    string type_name;
                    if (!type_kind(type, type_name)) {
                        nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                          "candidate lift cannot read a local declaration type.", entry_name_, "lift");
                        return false;
                    }
                    if (type_name != "scalar") {
                        unsupported(*declaration,
                                    "lift supports scalar local declarations with expression initializers "
                                    "only.");
                        ok = false;
                    }
                    const json_value* initializer = nl_member(*declaration, "initializer");
                    string initializer_kind;
                    if (initializer == nullptr || !read_string_field(*initializer, "kind", initializer_kind)) {
                        nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                          "candidate lift cannot read a local initializer.", entry_name_, "lift");
                        return false;
                    }
                    if (initializer_kind == "expression") {
                        const json_value* expression = nl_member(*initializer, "expr");
                        if (expression == nullptr || !check_expression(*expression)) {
                            ok = false;
                        }
                    } else if (initializer_kind == "zero") {
                        unsupported(*declaration,
                                    "lift does not support `{}` zero local initializers; the current "
                                    "Model.Primitive boundary has no default/zero declaration primitive.");
                        ok = false;
                    } else if (initializer_kind == "default") {
                        unsupported(*declaration,
                                    "lift does not support default (array/struct) local initializers; the "
                                    "current Model.Primitive boundary has no default/zero declaration "
                                    "primitive.");
                        ok = false;
                    } else {
                        unsupported(*declaration, "lift does not support this local initializer kind.");
                        ok = false;
                    }
                }
                return ok;
            }
            if (kind == "assign") {
                const json_value* target = nl_member(statement, "target");
                const json_value* value = nl_member(statement, "value");
                bool ok = true;
                if (target == nullptr || !check_lvalue(*target)) {
                    ok = false;
                }
                if (value == nullptr || !check_expression(*value)) {
                    ok = false;
                }
                return ok;
            }
            if (kind == "if") {
                const json_value* condition = nl_member(statement, "condition");
                bool ok = true;
                if (condition == nullptr || !check_expression(*condition)) {
                    ok = false;
                }
                const json_value* then_block = nl_member(statement, "then");
                if (then_block == nullptr || !check_statement(*then_block)) {
                    ok = false;
                }
                const json_value* else_block = nl_member(statement, "else");
                if (else_block != nullptr && !else_block->is_null()) {
                    if (!check_statement(*else_block)) {
                        ok = false;
                    }
                }
                return ok;
            }
            if (kind == "return") {
                const json_value* value = nl_member(statement, "value");
                if (value == nullptr || value->is_null()) {
                    if (return_type_kind_ != "void") {
                        unsupported(statement, "lift does not support a bare return in a non-void entry.");
                        return false;
                    }
                    return true;
                }
                if (return_type_kind_ == "void") {
                    unsupported(statement, "lift does not support a value return in a void entry.");
                    return false;
                }
                return check_expression(*value);
            }
            if (kind == "for" || kind == "while") {
                return check_loop(statement, kind);
            }
            if (kind == "do_while") {
                unsupported(statement, "lift does not support do-while loops in the first loop subset.");
                return false;
            }
            if (kind == "inc_dec") {
                const json_value* target = nl_member(statement, "target");
                string op;
                uses_inc_dec_ = true;
                if (target == nullptr || !read_string_field(statement, "op", op)) {
                    nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                      "candidate lift cannot read an increment/decrement statement.", entry_name_,
                                      "lift");
                    return false;
                }
                if (op != "increment" && op != "decrement") {
                    unsupported(statement, "lift does not support this increment/decrement operator.");
                    return false;
                }
                return check_lvalue(*target);
            }
            if (kind == "expression") {
                unsupported(statement, "lift does not support expression statements (call statements are "
                                       "outside this candidate subset).");
                return false;
            }
            if (kind == "break" || kind == "continue") {
                unsupported(statement, "lift does not support break/continue statements in the first loop "
                                       "subset.");
                return false;
            }
            unsupported(statement, "lift does not support statement kind `" + kind + "`.");
            return false;
        }

        bool check_for_clause(const json_value& clause, const bool allow_var_decl) {
            string kind;
            if (!read_string_field(clause, "kind", kind)) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error", "candidate lift cannot read a for-clause kind.",
                                  entry_name_, "lift");
                return false;
            }
            if (kind != "assign" && kind != "inc_dec" && !(allow_var_decl && kind == "var_decl")) {
                unsupported(clause, "lift supports only variable-declaration, assignment and increment/decrement "
                                    "for-init clauses and assignment/increment/decrement for-step clauses.");
                return false;
            }
            return check_statement(clause);
        }

        bool check_loop(const json_value& statement, const string& kind) {
            if (loop_depth_ > 0) {
                unsupported(statement, "lift does not support nested loops in the first loop subset.");
                return false;
            }
            string loop_id;
            if (!read_string_field(statement, "loop_id", loop_id) || loop_id.empty()) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error", "candidate lift cannot read a loop id.",
                                  entry_name_, "lift");
                return false;
            }
            bool has_contract_loop = false;
            if (contract_ != nullptr) {
                for (size_t index = 0; index < contract_->loops_.size(); ++index) {
                    if (contract_->loops_[index].loop_id_ == loop_id) {
                        has_contract_loop = true;
                        break;
                    }
                }
            }
            if (!has_contract_loop) {
                nl_add_diagnostic(diagnostics_, "NL-CONTRACT", "error",
                                  "candidate loop `" + loop_id + "` has no contract loop measure.", entry_name_,
                                  "lift");
                return false;
            }
            bool ok = true;
            if (kind == "for") {
                const json_value* init = nl_member(statement, "init");
                if (init != nullptr && !init->is_null()) {
                    if (!check_for_clause(*init, true)) {
                        ok = false;
                    }
                }
                const json_value* condition = nl_member(statement, "condition");
                if (condition != nullptr && !condition->is_null()) {
                    if (!check_expression(*condition)) {
                        ok = false;
                    }
                }
                const json_value* step = nl_member(statement, "step");
                if (step != nullptr && !step->is_null()) {
                    if (!check_for_clause(*step, false)) {
                        ok = false;
                    }
                }
            } else {
                const json_value* condition = nl_member(statement, "condition");
                if (condition == nullptr || condition->is_null() || !check_expression(*condition)) {
                    unsupported(statement, "lift requires an explicit expression for while conditions.");
                    ok = false;
                }
            }
            const json_value* body = nl_member(statement, "body");
            if (body == nullptr || !body->is_object()) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error", "candidate lift cannot read a loop body.",
                                  entry_name_, "lift");
                return false;
            }
            ++loop_depth_;
            if (!check_statement(*body)) {
                ok = false;
            }
            --loop_depth_;
            loop_info info;
            info.node_ = &statement;
            const string loop_suffix = to_string(static_cast<uint64_t>(loops_.size() + 1));
            info.function_name_ = "runLoop_" + loop_suffix;
            info.measure_name_ = "loopMeasure_" + loop_suffix;
            info.condition_name_ = "loopCondition_" + loop_suffix;
            info.body_name_ = "loopBody_" + loop_suffix;
            info.step_name_ = "loopStep_" + loop_suffix;
            info.init_name_ = "loopInit_" + loop_suffix;
            info.certificate_field_ = "loop_" + loop_suffix;
            info.loop_id_ = loop_id;
            info.is_for_ = kind == "for";
            info.init_ = nl_member(statement, "init");
            info.condition_ = nl_member(statement, "condition");
            info.step_ = nl_member(statement, "step");
            info.body_ = body;
            loops_.push_back(info);
            return ok;
        }

        bool check_lvalue(const json_value& target) {
            string kind;
            if (!read_string_field(target, "kind", kind)) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                  "candidate lift cannot read an assignment target kind.", entry_name_, "lift");
                return false;
            }
            if (kind == "name") {
                const json_value* type = nl_member(target, "type");
                string type_name;
                if (!type_kind(type, type_name) || type_name != "scalar") {
                    unsupported(target, "lift supports scalar/pointer-index assignment targets only.");
                    return false;
                }
                return true;
            }
            if (kind == "index_pointer") {
                const json_value* index = nl_member(target, "index");
                return index != nullptr && check_expression(*index);
            }
            if (kind == "member" || kind == "index_array") {
                unsupported(target, "lift does not support struct/array assignment targets.");
                return false;
            }
            unsupported(target, "lift does not support this assignment target kind.");
            return false;
        }

        bool check_expression(const json_value& expression) {
            string kind;
            if (!read_string_field(expression, "kind", kind)) {
                nl_add_diagnostic(diagnostics_, "NL-INTERNAL", "error",
                                  "candidate lift cannot read an expression kind.", entry_name_, "lift");
                return false;
            }
            if (kind == "call") {
                unsupported(expression, "lift does not support call expressions; call closure lifting is "
                                        "outside this candidate subset.");
                return false;
            }
            if (kind == "member" || kind == "index_array") {
                unsupported(expression, "lift does not support struct/array expression reads; only scalar "
                                        "and pointer-index expressions are covered.");
                return false;
            }
            if (kind == "literal") {
                const json_value* type = nl_member(expression, "type");
                string type_name;
                return type_kind(type, type_name) && type_name == "scalar";
            }
            if (kind == "name") {
                const json_value* type = nl_member(expression, "type");
                string type_name;
                if (!type_kind(type, type_name) || type_name != "scalar") {
                    unsupported(expression, "lift supports scalar name expressions only.");
                    return false;
                }
                return true;
            }
            if (kind == "index_pointer") {
                const json_value* type = nl_member(expression, "type");
                string type_name;
                const json_value* index = nl_member(expression, "index");
                bool ok = index != nullptr && check_expression(*index);
                if (!type_kind(type, type_name) || type_name != "scalar") {
                    unsupported(expression, "lift supports pointer-index expressions with scalar results only.");
                    ok = false;
                }
                return ok;
            }
            if (kind == "unary" || kind == "cast" || kind == "conditional") {
                const json_value* type = nl_member(expression, "type");
                string type_name;
                bool ok = type_kind(type, type_name) && type_name == "scalar";
                if (!ok) {
                    unsupported(expression, "lift supports scalar expressions only.");
                }
                const json_value* operand = nl_member(expression, "operand");
                const json_value* condition = nl_member(expression, "condition");
                const json_value* then_expr = nl_member(expression, "then");
                const json_value* else_expr = nl_member(expression, "else");
                if (kind == "unary") {
                    if (operand == nullptr || !check_expression(*operand)) {
                        ok = false;
                    }
                } else if (kind == "cast") {
                    if (operand == nullptr || !check_expression(*operand)) {
                        ok = false;
                    }
                } else {
                    if (condition == nullptr || !check_expression(*condition) || then_expr == nullptr ||
                        !check_expression(*then_expr) || else_expr == nullptr || !check_expression(*else_expr)) {
                        ok = false;
                    }
                }
                return ok;
            }
            if (kind == "binary") {
                const json_value* type = nl_member(expression, "type");
                string type_name;
                bool ok = type_kind(type, type_name) && type_name == "scalar";
                if (!ok) {
                    unsupported(expression, "lift supports scalar binary expressions only.");
                }
                const json_value* left = nl_member(expression, "left");
                const json_value* right = nl_member(expression, "right");
                if (left == nullptr || !check_expression(*left) || right == nullptr || !check_expression(*right)) {
                    ok = false;
                }
                return ok;
            }
            unsupported(expression, "lift does not support expression kind `" + kind + "`.");
            return false;
        }

        bool unsupported(const json_value& span_owner, const string& message) { return reject(span_owner, message); }

        bool emit_type(const json_value& type, string& out) {
            string kind;
            if (!read_string_field(type, "kind", kind)) {
                error_ = "missing type kind";
                return false;
            }
            if (kind == "scalar") {
                string scalar;
                if (!read_string_field(type, "name", scalar) || scalar_constructor(scalar).empty()) {
                    error_ = "unsupported scalar type";
                    return false;
                }
                out += "(.scalar ";
                out += scalar_constructor(scalar);
                out += ")";
                return true;
            }
            if (kind == "struct") {
                string name;
                if (!read_string_field(type, "name", name)) {
                    error_ = "missing struct name";
                    return false;
                }
                out += "(.struct ";
                append_lean_string(out, name);
                out += ")";
                return true;
            }
            if (kind == "pointer") {
                const json_value* pointee = nl_member(type, "pointee");
                string pointee_name;
                bool is_const = false;
                if (pointee == nullptr || !read_string_field(*pointee, "name", pointee_name) ||
                    word_constructor(pointee_name).empty()) {
                    error_ = "unsupported pointer pointee";
                    return false;
                }
                if (!read_bool_field(type, "is_const", is_const)) {
                    error_ = "missing pointer constness";
                    return false;
                }
                out += "(.pointer ";
                out += word_constructor(pointee_name);
                out += is_const ? " true)" : " false)";
                return true;
            }
            if (kind == "array") {
                const json_value* element = nl_member(type, "element");
                string element_name;
                uint64_t length = 0;
                if (element == nullptr || !read_string_field(*element, "name", element_name) ||
                    word_constructor(element_name).empty() || !read_u64_field(type, "length", length)) {
                    error_ = "unsupported array type";
                    return false;
                }
                out += "(.array { element := ";
                out += word_constructor(element_name);
                out += ", length := ";
                out += to_string(length);
                out += " })";
                return true;
            }
            if (kind == "void") {
                out += "(.void)";
                return true;
            }
            error_ = "unknown type kind";
            return false;
        }

        bool emit_field_type(const json_value& type, string& out) {
            string kind;
            if (!read_string_field(type, "kind", kind)) {
                return false;
            }
            if (kind == "scalar") {
                string scalar;
                if (!read_string_field(type, "name", scalar) || scalar_constructor(scalar).empty()) {
                    return false;
                }
                out += "(.scalar ";
                out += scalar_constructor(scalar);
                out += ")";
                return true;
            }
            if (kind == "array") {
                const json_value* element = nl_member(type, "element");
                string element_name;
                uint64_t length = 0;
                if (element == nullptr || !read_string_field(*element, "name", element_name) ||
                    word_constructor(element_name).empty() || !read_u64_field(type, "length", length)) {
                    return false;
                }
                out += "(.array { element := ";
                out += word_constructor(element_name);
                out += ", length := ";
                out += to_string(length);
                out += " })";
                return true;
            }
            return false;
        }

        bool emit_span(const json_value& owner, string& out) {
            nl_source_span span;
            if (!read_span(owner, span)) {
                return false;
            }
            out += "{ file := ";
            append_lean_string(out, span.file_);
            out += ", beginLine := ";
            out += to_string(span.begin_line_);
            out += ", beginColumn := ";
            out += to_string(span.begin_column_);
            out += ", endLine := ";
            out += to_string(span.end_line_);
            out += ", endColumn := ";
            out += to_string(span.end_column_);
            out += " }";
            return true;
        }

        bool emit_binding(const json_value& binding, string& out) {
            string kind;
            if (!read_string_field(binding, "kind", kind)) {
                return false;
            }
            if (kind == "local" || kind == "parameter") {
                string id;
                if (!read_string_field(binding, "id", id)) {
                    return false;
                }
                out += kind == "local" ? "(NameBinding.localVar " : "(NameBinding.parameter ";
                append_lean_string(out, id);
                out += ")";
                return true;
            }
            if (kind == "constant") {
                string qualified_name;
                if (!read_string_field(binding, "qualified_name", qualified_name)) {
                    return false;
                }
                out += "(NameBinding.constant ";
                append_lean_string(out, qualified_name);
                out += ")";
                return true;
            }
            return false;
        }

        bool emit_expr(const json_value& expression, string& out) {
            string kind;
            if (!read_string_field(expression, "kind", kind)) {
                return false;
            }
            if (kind == "literal") {
                const json_value* type = nl_member(expression, "type");
                string scalar;
                string value;
                if (type == nullptr || !read_string_field(*type, "name", scalar) ||
                    !read_string_field(expression, "value", value)) {
                    return false;
                }
                out += "(Expr.literal ";
                out += scalar_constructor(scalar);
                out += " ";
                if (scalar == "bool") {
                    if (value != "true" && value != "false") {
                        return false;
                    }
                    out += "(Literal.boolean ";
                    out += value;
                    out += ")";
                } else {
                    if (!is_digits(value)) {
                        return false;
                    }
                    out += "(Literal.integer ";
                    out += value;
                    out += ")";
                }
                out += " ";
                if (!emit_span(expression, out)) {
                    return false;
                }
                out += ")";
                return true;
            }
            if (kind == "name") {
                const json_value* binding = nl_member(expression, "binding");
                const json_value* type = nl_member(expression, "type");
                if (binding == nullptr || type == nullptr) {
                    return false;
                }
                out += "(Expr.name ";
                if (!emit_binding(*binding, out)) {
                    return false;
                }
                out += " ";
                if (!emit_type(*type, out)) {
                    return false;
                }
                out += " ";
                if (!emit_span(expression, out)) {
                    return false;
                }
                out += ")";
                return true;
            }
            if (kind == "member") {
                const json_value* base = nl_member(expression, "base");
                string field;
                const json_value* type = nl_member(expression, "type");
                if (base == nullptr || type == nullptr || !read_string_field(expression, "field", field)) {
                    return false;
                }
                out += "(Expr.member ";
                if (!emit_expr(*base, out)) {
                    return false;
                }
                out += " ";
                append_lean_string(out, field);
                out += " ";
                if (!emit_field_type(*type, out)) {
                    return false;
                }
                out += " ";
                if (!emit_span(expression, out)) {
                    return false;
                }
                out += ")";
                return true;
            }
            if (kind == "index_array" || kind == "index_pointer") {
                const json_value* index = nl_member(expression, "index");
                const json_value* type = nl_member(expression, "type");
                string scalar;
                if (index == nullptr || type == nullptr || !read_string_field(*type, "name", scalar) ||
                    word_constructor(scalar).empty()) {
                    return false;
                }
                if (kind == "index_array") {
                    const json_value* base = nl_member(expression, "base");
                    if (base == nullptr) {
                        return false;
                    }
                    out += "(Expr.indexArray ";
                    if (!emit_expr(*base, out)) {
                        return false;
                    }
                } else {
                    string pointer_parameter;
                    if (!read_string_field(expression, "pointer_parameter", pointer_parameter)) {
                        return false;
                    }
                    out += "(Expr.indexPointer ";
                    append_lean_string(out, pointer_parameter);
                }
                out += " ";
                if (!emit_expr(*index, out)) {
                    return false;
                }
                out += " ";
                out += word_constructor(scalar);
                out += " ";
                if (!emit_span(expression, out)) {
                    return false;
                }
                out += ")";
                return true;
            }
            if (kind == "unary" || kind == "binary" || kind == "cast" || kind == "conditional") {
                const json_value* type = nl_member(expression, "type");
                string scalar;
                if (type == nullptr || !read_string_field(*type, "name", scalar) ||
                    scalar_constructor(scalar).empty()) {
                    return false;
                }
                if (kind == "unary") {
                    string op;
                    const json_value* operand = nl_member(expression, "operand");
                    if (operand == nullptr || !read_string_field(expression, "op", op)) {
                        return false;
                    }
                    out += "(Expr.unary ";
                    if (!emit_unary_op(op, out)) {
                        return false;
                    }
                    out += " ";
                    if (!emit_expr(*operand, out)) {
                        return false;
                    }
                    out += " ";
                    out += scalar_constructor(scalar);
                    out += " ";
                    if (!emit_span(expression, out)) {
                        return false;
                    }
                    out += ")";
                    return true;
                }
                if (kind == "binary") {
                    string op;
                    const json_value* left = nl_member(expression, "left");
                    const json_value* right = nl_member(expression, "right");
                    if (left == nullptr || right == nullptr || !read_string_field(expression, "op", op)) {
                        return false;
                    }
                    out += "(Expr.binary ";
                    if (!emit_binary_op(op, out)) {
                        return false;
                    }
                    out += " ";
                    if (!emit_expr(*left, out)) {
                        return false;
                    }
                    out += " ";
                    if (!emit_expr(*right, out)) {
                        return false;
                    }
                    out += " ";
                    out += scalar_constructor(scalar);
                    out += " ";
                    if (!emit_span(expression, out)) {
                        return false;
                    }
                    out += ")";
                    return true;
                }
                if (kind == "cast") {
                    const json_value* target_type = nl_member(expression, "target_type");
                    const json_value* operand = nl_member(expression, "operand");
                    string target_scalar;
                    if (operand == nullptr || target_type == nullptr ||
                        !read_string_field(*target_type, "name", target_scalar) ||
                        scalar_constructor(target_scalar).empty()) {
                        return false;
                    }
                    out += "(Expr.cast ";
                    out += scalar_constructor(target_scalar);
                    out += " ";
                    if (!emit_expr(*operand, out)) {
                        return false;
                    }
                    out += " ";
                    out += scalar_constructor(scalar);
                    out += " ";
                    if (!emit_span(expression, out)) {
                        return false;
                    }
                    out += ")";
                    return true;
                }
                const json_value* condition = nl_member(expression, "condition");
                const json_value* then_expr = nl_member(expression, "then");
                const json_value* else_expr = nl_member(expression, "else");
                if (condition == nullptr || then_expr == nullptr || else_expr == nullptr) {
                    return false;
                }
                out += "(Expr.conditional ";
                if (!emit_expr(*condition, out)) {
                    return false;
                }
                out += " ";
                if (!emit_expr(*then_expr, out)) {
                    return false;
                }
                out += " ";
                if (!emit_expr(*else_expr, out)) {
                    return false;
                }
                out += " ";
                out += scalar_constructor(scalar);
                out += " ";
                if (!emit_span(expression, out)) {
                    return false;
                }
                out += ")";
                return true;
            }
            return false;
        }

        bool emit_unary_op(const string& op, string& out) {
            if (op == "!") {
                out += ".logicalNot";
            } else if (op == "~") {
                out += ".bitNot";
            } else if (op == "-") {
                out += ".neg";
            } else if (op == "+") {
                out += ".pos";
            } else {
                return false;
            }
            return true;
        }

        bool emit_binary_op(const string& op, string& out) {
            if (op == "+") {
                out += ".add";
            } else if (op == "-") {
                out += ".sub";
            } else if (op == "*") {
                out += ".mul";
            } else if (op == "/") {
                out += ".div";
            } else if (op == "%") {
                out += ".rem";
            } else if (op == "<<") {
                out += ".shiftLeft";
            } else if (op == ">>") {
                out += ".shiftRight";
            } else if (op == "<") {
                out += ".lt";
            } else if (op == "<=") {
                out += ".le";
            } else if (op == ">") {
                out += ".gt";
            } else if (op == ">=") {
                out += ".ge";
            } else if (op == "==") {
                out += ".eq";
            } else if (op == "!=") {
                out += ".ne";
            } else if (op == "&") {
                out += ".bitAnd";
            } else if (op == "|") {
                out += ".bitOr";
            } else if (op == "^") {
                out += ".bitXor";
            } else if (op == "&&") {
                out += ".logicalAnd";
            } else if (op == "||") {
                out += ".logicalOr";
            } else {
                return false;
            }
            return true;
        }

        bool emit_assign_op(const string& op, string& out) {
            if (op == "=") {
                out += ".assign";
            } else if (op == "+=") {
                out += ".addAssign";
            } else if (op == "-=") {
                out += ".subAssign";
            } else if (op == "*=") {
                out += ".mulAssign";
            } else if (op == "/=") {
                out += ".divAssign";
            } else if (op == "%=") {
                out += ".modAssign";
            } else if (op == "<<=") {
                out += ".shlAssign";
            } else if (op == ">>=") {
                out += ".shrAssign";
            } else if (op == "&=") {
                out += ".andAssign";
            } else if (op == "|=") {
                out += ".orAssign";
            } else if (op == "^=") {
                out += ".xorAssign";
            } else {
                return false;
            }
            return true;
        }

        bool emit_lvalue(const json_value& target, string& out) {
            string kind;
            if (!read_string_field(target, "kind", kind)) {
                return false;
            }
            if (kind == "name") {
                const json_value* binding = nl_member(target, "binding");
                const json_value* type = nl_member(target, "type");
                if (binding == nullptr || type == nullptr) {
                    return false;
                }
                out += "(LValue.name ";
                if (!emit_binding(*binding, out)) {
                    return false;
                }
                out += " ";
                if (!emit_type(*type, out)) {
                    return false;
                }
                out += " ";
                if (!emit_span(target, out)) {
                    return false;
                }
                out += ")";
                return true;
            }
            if (kind == "member") {
                const json_value* base = nl_member(target, "base");
                string field;
                const json_value* type = nl_member(target, "type");
                if (base == nullptr || type == nullptr || !read_string_field(target, "field", field)) {
                    return false;
                }
                out += "(LValue.member ";
                if (!emit_expr(*base, out)) {
                    return false;
                }
                out += " ";
                append_lean_string(out, field);
                out += " ";
                if (!emit_field_type(*type, out)) {
                    return false;
                }
                out += " ";
                if (!emit_span(target, out)) {
                    return false;
                }
                out += ")";
                return true;
            }
            if (kind == "index_array" || kind == "index_pointer") {
                const json_value* index = nl_member(target, "index");
                const json_value* type = nl_member(target, "type");
                string scalar;
                if (index == nullptr || type == nullptr || !read_string_field(*type, "name", scalar) ||
                    word_constructor(scalar).empty()) {
                    return false;
                }
                if (kind == "index_array") {
                    const json_value* base = nl_member(target, "base");
                    if (base == nullptr) {
                        return false;
                    }
                    out += "(LValue.indexArray ";
                    if (!emit_expr(*base, out)) {
                        return false;
                    }
                } else {
                    string pointer_parameter;
                    if (!read_string_field(target, "pointer_parameter", pointer_parameter)) {
                        return false;
                    }
                    out += "(LValue.indexPointer ";
                    append_lean_string(out, pointer_parameter);
                }
                out += " ";
                if (!emit_expr(*index, out)) {
                    return false;
                }
                out += " ";
                out += word_constructor(scalar);
                out += " ";
                if (!emit_span(target, out)) {
                    return false;
                }
                out += ")";
                return true;
            }
            return false;
        }

        bool emit_local_decl(const json_value& declaration, string& out) {
            string id;
            string name;
            if (!read_string_field(declaration, "id", id) || !read_string_field(declaration, "name", name)) {
                return false;
            }
            bool is_const = false;
            bool is_constexpr = false;
            if (!read_bool_field(declaration, "is_const", is_const) ||
                !read_bool_field(declaration, "is_constexpr", is_constexpr)) {
                return false;
            }
            const json_value* type = nl_member(declaration, "type");
            const json_value* initializer = nl_member(declaration, "initializer");
            if (type == nullptr || initializer == nullptr) {
                return false;
            }
            out += "{ id := ";
            append_lean_string(out, id);
            out += ", name := ";
            append_lean_string(out, name);
            out += ", type := ";
            if (!emit_type(*type, out)) {
                return false;
            }
            out += ", isConst := ";
            out += is_const ? "true" : "false";
            out += ", isConstexpr := ";
            out += is_constexpr ? "true" : "false";
            out += ", initializer := ";
            string initializer_kind;
            if (!read_string_field(*initializer, "kind", initializer_kind)) {
                return false;
            }
            if (initializer_kind == "expression") {
                const json_value* expression = nl_member(*initializer, "expr");
                if (expression == nullptr) {
                    return false;
                }
                out += "(.expression ";
                if (!emit_expr(*expression, out)) {
                    return false;
                }
                out += ")";
            } else if (initializer_kind == "zero") {
                out += ".zero";
            } else if (initializer_kind == "default") {
                out += ".default";
            } else {
                return false;
            }
            out += ", attributes := [";
            const json_value* attributes = nl_member(declaration, "attributes");
            if (attributes != nullptr && attributes->is_array()) {
                bool first = true;
                const json_array array = attributes->as_array();
                for (const json_value* attribute = array.begin(); attribute != array.end(); ++attribute) {
                    string value;
                    if (attribute == nullptr || !nl_read_string(attribute, value)) {
                        return false;
                    }
                    if (!first) {
                        out += ", ";
                    }
                    first = false;
                    append_lean_string(out, value);
                }
            }
            out += "], span := ";
            if (!emit_span(declaration, out)) {
                return false;
            }
            out += " }";
            return true;
        }

        bool emit_initializer_expr(const json_value& declaration, string& out) {
            const json_value* initializer = nl_member(declaration, "initializer");
            if (initializer == nullptr) {
                return false;
            }
            string kind;
            if (!read_string_field(*initializer, "kind", kind) || kind != "expression") {
                return false;
            }
            const json_value* expression = nl_member(*initializer, "expr");
            return expression != nullptr && emit_expr(*expression, out);
        }

        string fresh_state() { return "s" + to_string(static_cast<uint64_t>(next_state_++)); }

        size_t next_state_ = 1;

        bool emit_statement(const json_value& statement, const string& state, int indent, string& out) {
            string kind;
            if (!read_string_field(statement, "kind", kind)) {
                ok_ = false;
                error_ = "missing statement kind";
                return false;
            }
            if (kind == "block") {
                const json_value* statements = nl_member(statement, "statements");
                if (statements == nullptr || !statements->is_array()) {
                    ok_ = false;
                    error_ = "missing block statements";
                    return false;
                }
                vector<const json_value*> items;
                const json_array array = statements->as_array();
                for (const json_value* child = array.begin(); child != array.end(); ++child) {
                    if (child != nullptr && child->is_object()) {
                        items.push_back(child);
                    }
                }
                return emit_statements(items, state, indent, out);
            }
            if (kind == "var_decl") {
                const json_value* declarations = nl_member(statement, "declarations");
                if (declarations == nullptr || !declarations->is_array()) {
                    ok_ = false;
                    error_ = "missing local declarations";
                    return false;
                }
                vector<const json_value*> items;
                const json_array array = declarations->as_array();
                for (const json_value* child = array.begin(); child != array.end(); ++child) {
                    if (child != nullptr && child->is_object()) {
                        items.push_back(child);
                    }
                }
                return emit_declaration_sequence(items, state, indent, out);
            }
            if (kind == "assign") {
                const json_value* target = nl_member(statement, "target");
                const json_value* value = nl_member(statement, "value");
                string op;
                if (target == nullptr || value == nullptr || !read_string_field(statement, "op", op)) {
                    ok_ = false;
                    error_ = "missing assignment fields";
                    return false;
                }
                string op_text;
                if (!emit_assign_op(op, op_text)) {
                    ok_ = false;
                    error_ = "unsupported assignment operator";
                    return false;
                }
                string target_text;
                string value_text;
                if (!emit_lvalue(*target, target_text) || !emit_expr(*value, value_text)) {
                    ok_ = false;
                    error_ = "cannot emit assignment target or value";
                    return false;
                }
                append_indent(out, indent);
                out += "match evalExpr? exprCtx ";
                out += state;
                out += " ";
                out += value_text;
                out += " with\n";
                append_indent(out, indent);
                out += "| none => .ub\n";
                append_indent(out, indent);
                out += "| some .ub => .ub\n";
                append_indent(out, indent);
                out += "| some .diverge => .diverge\n";
                append_indent(out, indent);
                out += "| some (.ok v) =>\n";
                append_indent(out, indent + 2);
                out += "match assignWithValue? exprCtx ";
                out += state;
                out += " ";
                out += target_text;
                out += " ";
                out += op_text;
                out += " v with\n";
                append_indent(out, indent + 2);
                out += "| none => .ub\n";
                append_indent(out, indent + 2);
                out += "| some .ub => .ub\n";
                append_indent(out, indent + 2);
                out += "| some .diverge => .diverge\n";
                append_indent(out, indent + 2);
                out += "| some (.ok sAssigned) => .ok (sAssigned, .normal)";
                return true;
            }
            if (kind == "inc_dec") {
                const json_value* target = nl_member(statement, "target");
                string op;
                if (target == nullptr || !read_string_field(statement, "op", op)) {
                    ok_ = false;
                    error_ = "missing increment/decrement fields";
                    return false;
                }
                if (op != "increment" && op != "decrement") {
                    ok_ = false;
                    error_ = "unsupported increment/decrement operator";
                    return false;
                }
                string target_text;
                if (!emit_lvalue(*target, target_text)) {
                    ok_ = false;
                    error_ = "cannot emit increment/decrement target";
                    return false;
                }
                const string op_text = op == "increment" ? ".increment" : ".decrement";
                append_indent(out, indent);
                out += "match Model.Primitive.execIncDec? exprCtx ";
                out += state;
                out += " ";
                out += target_text;
                out += " ";
                out += op_text;
                out += " with\n";
                append_indent(out, indent);
                out += "| none => .ub\n";
                append_indent(out, indent);
                out += "| some .ub => .ub\n";
                append_indent(out, indent);
                out += "| some .diverge => .diverge\n";
                append_indent(out, indent);
                out += "| some (.ok sWritten) => .ok (sWritten, .normal)";
                return true;
            }
            if (kind == "for" || kind == "while") {
                const loop_info* info = find_loop(statement);
                if (info == nullptr) {
                    ok_ = false;
                    error_ = "loop helper is missing for a loop statement";
                    return false;
                }
                if (kind == "for" && info->init_ != nullptr && !info->init_->is_null()) {
                    append_indent(out, indent);
                    out += "match ";
                    out += info->init_name_;
                    out += " ";
                    out += state;
                    out += " with\n";
                    append_indent(out, indent);
                    out += "| .ok (sInit, .normal) => ";
                    out += info->function_name_;
                    out += " certificates sInit\n";
                    append_indent(out, indent);
                    out += "| .ok (sInit, control) => .ok (sInit, control)\n";
                    append_indent(out, indent);
                    out += "| .ub => .ub\n";
                    append_indent(out, indent);
                    out += "| .diverge => .diverge";
                    return true;
                }
                append_indent(out, indent);
                out += info->function_name_;
                out += " certificates ";
                out += state;
                return true;
            }
            if (kind == "if") {
                const json_value* condition = nl_member(statement, "condition");
                const json_value* then_block = nl_member(statement, "then");
                const json_value* else_block = nl_member(statement, "else");
                if (condition == nullptr || then_block == nullptr) {
                    ok_ = false;
                    error_ = "missing if fields";
                    return false;
                }
                string condition_text;
                if (!emit_expr(*condition, condition_text)) {
                    ok_ = false;
                    error_ = "cannot emit if condition";
                    return false;
                }
                append_indent(out, indent);
                out += "match evalCondition? exprCtx ";
                out += state;
                out += " ";
                out += condition_text;
                out += " with\n";
                append_indent(out, indent);
                out += "| some (.ok true) =>\n";
                if (!emit_statement(*then_block, state, indent + 2, out)) {
                    return false;
                }
                out += "\n";
                append_indent(out, indent);
                out += "| some (.ok false) =>\n";
                if (else_block != nullptr && !else_block->is_null()) {
                    if (!emit_statement(*else_block, state, indent + 2, out)) {
                        return false;
                    }
                } else {
                    append_indent(out, indent + 2);
                    out += ".ok (";
                    out += state;
                    out += ", .normal)";
                }
                out += "\n";
                append_indent(out, indent);
                out += "| some .ub => .ub\n";
                append_indent(out, indent);
                out += "| some .diverge => .diverge\n";
                append_indent(out, indent);
                out += "| none => .ub";
                return true;
            }
            if (kind == "return") {
                const json_value* value = nl_member(statement, "value");
                if (value == nullptr || value->is_null()) {
                    append_indent(out, indent);
                    out += ".ok (";
                    out += state;
                    out += ", .return none)";
                    return true;
                }
                string value_text;
                if (!emit_expr(*value, value_text)) {
                    ok_ = false;
                    error_ = "cannot emit return expression";
                    return false;
                }
                append_indent(out, indent);
                out += "match evalExpr? exprCtx ";
                out += state;
                out += " ";
                out += value_text;
                out += " with\n";
                append_indent(out, indent);
                out += "| none => .ub\n";
                append_indent(out, indent);
                out += "| some .ub => .ub\n";
                append_indent(out, indent);
                out += "| some .diverge => .diverge\n";
                append_indent(out, indent);
                out += "| some (.ok v) =>\n";
                append_indent(out, indent + 2);
                out += "match RValue.coerceAssign? entryReturnType v with\n";
                append_indent(out, indent + 2);
                out += "| some v' => .ok (";
                out += state;
                out += ", .return (some v'))\n";
                append_indent(out, indent + 2);
                out += "| none => .ub";
                return true;
            }
            ok_ = false;
            error_ = "unsupported statement kind during emission";
            return false;
        }

        bool emit_statements(const vector<const json_value*>& statements, const string& state, int indent,
                             string& out) {
            if (statements.empty()) {
                append_indent(out, indent);
                out += ".ok (";
                out += state;
                out += ", .normal)";
                return true;
            }
            if (statements.size() == 1) {
                return emit_statement(*statements[0], state, indent, out);
            }
            string first;
            if (!emit_statement(*statements[0], state, indent + 2, first)) {
                return false;
            }
            vector<const json_value*> rest(statements.begin() + 1, statements.end());
            const string continuation = fresh_state();
            append_indent(out, indent);
            out += "continueAfterNormal\n";
            append_indent(out, indent + 2);
            out += "(\n";
            out += first;
            out += "\n";
            append_indent(out, indent + 2);
            out += ")\n";
            append_indent(out, indent + 2);
            out += "(fun ";
            out += continuation;
            out += " =>\n";
            string rest_text;
            if (!emit_statements(rest, continuation, indent + 4, rest_text)) {
                return false;
            }
            out += rest_text;
            out += ")";
            return true;
        }

        bool emit_declaration_action(const json_value& declaration, const string& state, int indent, string& out) {
            string initializer_text;
            if (!emit_initializer_expr(declaration, initializer_text)) {
                ok_ = false;
                error_ = "cannot emit declaration initializer";
                return false;
            }
            string declaration_text;
            if (!emit_local_decl(declaration, declaration_text)) {
                ok_ = false;
                error_ = "cannot emit local declaration";
                return false;
            }
            append_indent(out, indent);
            out += "match evalExpr? exprCtx ";
            out += state;
            out += " ";
            out += initializer_text;
            out += " with\n";
            append_indent(out, indent);
            out += "| none => .ub\n";
            append_indent(out, indent);
            out += "| some .ub => .ub\n";
            append_indent(out, indent);
            out += "| some .diverge => .diverge\n";
            append_indent(out, indent);
            out += "| some (.ok v) =>\n";
            append_indent(out, indent + 2);
            out += "match declareLocalValue? ";
            out += state;
            out += " ";
            out += declaration_text;
            out += " v with\n";
            append_indent(out, indent + 2);
            out += "| some sDeclared => .ok (sDeclared, .normal)\n";
            append_indent(out, indent + 2);
            out += "| none => .ub";
            return true;
        }

        bool emit_declaration_sequence(const vector<const json_value*>& declarations, const string& state, int indent,
                                       string& out) {
            if (declarations.empty()) {
                append_indent(out, indent);
                out += ".ok (";
                out += state;
                out += ", .normal)";
                return true;
            }
            if (declarations.size() == 1) {
                return emit_declaration_action(*declarations[0], state, indent, out);
            }
            string first;
            if (!emit_declaration_action(*declarations[0], state, indent + 2, first)) {
                return false;
            }
            vector<const json_value*> rest(declarations.begin() + 1, declarations.end());
            const string continuation = fresh_state();
            append_indent(out, indent);
            out += "continueAfterNormal\n";
            append_indent(out, indent + 2);
            out += "(\n";
            out += first;
            out += "\n";
            append_indent(out, indent + 2);
            out += ")\n";
            append_indent(out, indent + 2);
            out += "(fun ";
            out += continuation;
            out += " =>\n";
            string rest_text;
            if (!emit_declaration_sequence(rest, continuation, indent + 4, rest_text)) {
                return false;
            }
            out += rest_text;
            out += ")";
            return true;
        }

        NEFORCE_NODISCARD const loop_info* find_loop(const json_value& node) const {
            for (size_t index = 0; index < loops_.size(); ++index) {
                if (loops_[index].node_ == &node) {
                    return &loops_[index];
                }
            }
            return nullptr;
        }

        bool emit_loop_step_helper(const loop_info& info, string& out) {
            if (info.step_ == nullptr || !info.step_->is_object()) {
                ok_ = false;
                error_ = "loop step is not an object";
                return false;
            }
            string kind;
            if (!read_string_field(*info.step_, "kind", kind)) {
                ok_ = false;
                error_ = "cannot read loop step kind";
                return false;
            }
            if (kind == "inc_dec") {
                const json_value* target = nl_member(*info.step_, "target");
                string op;
                if (target == nullptr || !read_string_field(*info.step_, "op", op)) {
                    ok_ = false;
                    error_ = "missing loop step increment/decrement fields";
                    return false;
                }
                string target_text;
                if (!emit_lvalue(*target, target_text)) {
                    ok_ = false;
                    error_ = "cannot emit loop step target";
                    return false;
                }
                const string op_text = op == "increment" ? ".increment" : ".decrement";
                out += "def ";
                out += info.step_name_;
                out += " (s : RuntimeState) : Outcome RuntimeState :=\n";
                out += "  match Model.Primitive.execIncDec? exprCtx s ";
                out += target_text;
                out += " ";
                out += op_text;
                out += " with\n";
                out += "  | none => .ub\n";
                out += "  | some out => out\n\n";
                return true;
            }
            if (kind == "assign") {
                const json_value* target = nl_member(*info.step_, "target");
                const json_value* value = nl_member(*info.step_, "value");
                string op;
                if (target == nullptr || value == nullptr || !read_string_field(*info.step_, "op", op)) {
                    ok_ = false;
                    error_ = "missing loop step assignment fields";
                    return false;
                }
                string target_text;
                string value_text;
                string op_text;
                if (!emit_lvalue(*target, target_text) || !emit_expr(*value, value_text) ||
                    !emit_assign_op(op, op_text)) {
                    ok_ = false;
                    error_ = "cannot emit loop step assignment";
                    return false;
                }
                out += "def ";
                out += info.step_name_;
                out += " (s : RuntimeState) : Outcome RuntimeState :=\n";
                out += "  match Model.Primitive.evalExpr? exprCtx s ";
                out += value_text;
                out += " with\n";
                out += "  | none => .ub\n";
                out += "  | some .ub => .ub\n";
                out += "  | some .diverge => .diverge\n";
                out += "  | some (.ok rhs) =>\n";
                out += "      match Model.Primitive.assignWithValue? exprCtx s ";
                out += target_text;
                out += " ";
                out += op_text;
                out += " rhs with\n";
                out += "      | none => .ub\n";
                out += "      | some out => out\n\n";
                return true;
            }
            ok_ = false;
            error_ = "unsupported loop step kind";
            return false;
        }

        bool emit_loop_functions(string& out) {
            for (size_t index = 0; index < loops_.size(); ++index) {
                const loop_info& info = loops_[index];
                out += "def ";
                out += info.condition_name_;
                out += " (s : RuntimeState) : Outcome Bool :=\n";
                if (info.condition_ != nullptr && !info.condition_->is_null()) {
                    string condition_text;
                    if (!emit_expr(*info.condition_, condition_text)) {
                        ok_ = false;
                        error_ = "cannot emit loop condition";
                        return false;
                    }
                    out += "  Model.Primitive.loopGuard exprCtx (some ";
                    out += condition_text;
                    out += ") s\n\n";
                } else {
                    out += "  Model.Primitive.loopGuard exprCtx none s\n\n";
                }
                if (info.is_for_ && info.init_ != nullptr && !info.init_->is_null()) {
                    string init_code;
                    if (!emit_statement(*info.init_, "s", 2, init_code)) {
                        return false;
                    }
                    out += "def ";
                    out += info.init_name_;
                    out += " (s : RuntimeState) : Outcome StateControl :=\n";
                    out += init_code;
                    out += "\n\n";
                }
                if (info.body_ == nullptr || !info.body_->is_object()) {
                    ok_ = false;
                    error_ = "loop body is not an object";
                    return false;
                }
                string body_code;
                if (!emit_statement(*info.body_, "s", 2, body_code)) {
                    return false;
                }
                out += "def ";
                out += info.body_name_;
                out += " (s : RuntimeState) : Outcome StateControl :=\n";
                out += body_code;
                out += "\n\n";
                const bool has_step = info.is_for_ && info.step_ != nullptr && !info.step_->is_null();
                if (has_step) {
                    if (!emit_loop_step_helper(info, out)) {
                        return false;
                    }
                }
                out += "def ";
                out += info.measure_name_;
                out += " (s : RuntimeState) : Nat :=\n";
                out += "  Model.Primitive.contractLoopMeasure entryContract ";
                append_lean_string(out, info.loop_id_);
                out += " s\n\n";
            }
            out += "structure LoopCertificates : Type where\n";
            for (size_t index = 0; index < loops_.size(); ++index) {
                const loop_info& info = loops_[index];
                const bool has_step = info.is_for_ && info.step_ != nullptr && !info.step_->is_null();
                out += "  ";
                out += info.certificate_field_;
                out += " : ";
                if (info.is_for_) {
                    out += "Model.ForLoopCertificate ";
                } else {
                    out += "Model.WhileLoopCertificate ";
                }
                out += info.condition_name_;
                out += " ";
                out += info.body_name_;
                if (info.is_for_) {
                    out += " ";
                    out += has_step ? info.step_name_ : "Model.noStep";
                }
                out += " ";
                out += info.measure_name_;
                out += "\n";
            }
            out += "\n";
            for (size_t index = 0; index < loops_.size(); ++index) {
                const loop_info& info = loops_[index];
                const bool has_step = info.is_for_ && info.step_ != nullptr && !info.step_->is_null();
                out += "def ";
                out += info.function_name_;
                out += " (certificates : LoopCertificates) (s : RuntimeState) : Outcome StateControl :=\n";
                if (info.is_for_) {
                    out += "  Model.forLoop ";
                    out += info.condition_name_;
                    out += " ";
                    out += info.body_name_;
                    out += " ";
                    out += has_step ? info.step_name_ : "Model.noStep";
                    out += " ";
                    out += info.measure_name_;
                    out += " certificates.";
                    out += info.certificate_field_;
                    out += " s\n\n";
                } else {
                    out += "  Model.whileLoop ";
                    out += info.condition_name_;
                    out += " ";
                    out += info.body_name_;
                    out += " ";
                    out += info.measure_name_;
                    out += " certificates.";
                    out += info.certificate_field_;
                    out += " s\n\n";
                }
            }
            return true;
        }

        void append_indent(string& out, int indent) {
            for (int index = 0; index < indent; ++index) {
                out += ' ';
            }
        }
    };
} // namespace


bool nl_generate_candidate_lift(const path& root, const path& bundle, const nl_profile_info& profile,
                                const nl_contract_info& contract, const string& contract_relative,
                                nl_bundle_validation& result, string& model_text, string& obligations_text,
                                vector<nl_diagnostic>& diagnostics, int& fatal_exit) {
    fatal_exit = 0;
    if (!nl_validate_bundle(root, bundle, profile, contract, contract_relative, true, false, result, diagnostics,
                            fatal_exit)) {
        return false;
    }
    if (fatal_exit > 0) {
        return false;
    }
    const string source_commit = nl_source_commit();
    if (source_commit.empty() || source_commit == "unknown") {
        nl_add_diagnostic(diagnostics, "NL-INTERNAL", "error",
                          "candidate lift requires a build with a known tool source commit for binding.",
                          result.entry_function_, "lift");
        fatal_exit = 4;
        return false;
    }
    lift_builder builder(result, contract, diagnostics);
    if (!builder.prepare()) {
        fatal_exit = 4;
        return false;
    }
    if (!builder.scan()) {
        return false;
    }
    if (!builder.emit(model_text, obligations_text)) {
        fatal_exit = 4;
        return false;
    }
    return true;
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
