/**
 * @file NexusLift.cpp
 * @brief NexusLift CLI frontend.
 *
 * Implements the inspect/extract command fronts over the P1 profile and the
 * external Clang frontend, plus static validate/manifest handling for
 * candidate bundles.
 */

#include "NexusLiftBundle.hpp"
#include "NexusLiftContract.hpp"
#include "NexusLiftLean.hpp"
#include "NexusLiftLift.hpp"
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/json/json_builder.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/system/cmdline.hpp>
#include <NeForce/core/system/console.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

namespace {
    constexpr int exit_domain = 1;
    constexpr int exit_usage = 2;
    constexpr int exit_internal = 4;

    struct cli_context {
        bool json = false;
        const nl_profile_info* profile = nullptr;
        string function;
        string source_file;
        string source_sha256;
        string stage;
    };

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

    bool valid_source_path(const string& text) {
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

    void add_usage_diagnostic(vector<nl_diagnostic>& diagnostics, const string& message) {
        nl_add_diagnostic(diagnostics, "NL-USAGE", "error", message);
    }

    void add_input_diagnostic(vector<nl_diagnostic>& diagnostics, const string& message) {
        nl_add_diagnostic(diagnostics, "NL-INPUT", "error", message);
    }

    bool raw_has_json(const vector<string>& tokens) {
        for (const string& token: tokens) {
            if (token == "--json" || token == "-j") {
                return true;
            }
        }
        return false;
    }

    void print_human_diagnostics(const vector<nl_diagnostic>& diagnostics, const bool to_stderr) {
        for (const nl_diagnostic& diagnostic: diagnostics) {
            const string line = diagnostic.severity_ + " " + diagnostic.code_ + ": " + diagnostic.message_;
            if (to_stderr) {
                eprintln(line);
            } else {
                println(line);
            }
            if (!diagnostic.function_.empty()) {
                const string detail = string("  function: ") + diagnostic.function_;
                if (to_stderr) {
                    eprintln(detail);
                } else {
                    println(detail);
                }
            }
            if (diagnostic.has_span_ && diagnostic.span_.valid_) {
                const string span = string("  span: ") + diagnostic.span_.file_ + ":" +
                                    to_string(static_cast<uint64_t>(diagnostic.span_.begin_line_)) + ":" +
                                    to_string(static_cast<uint64_t>(diagnostic.span_.begin_column_)) + "-" +
                                    to_string(static_cast<uint64_t>(diagnostic.span_.end_line_)) + ":" +
                                    to_string(static_cast<uint64_t>(diagnostic.span_.end_column_));
                if (to_stderr) {
                    eprintln(span);
                } else {
                    println(span);
                }
            }
            if (!diagnostic.rule_.empty()) {
                const string rule = string("  rule: ") + diagnostic.rule_;
                if (to_stderr) {
                    eprintln(rule);
                } else {
                    println(rule);
                }
            }
            if (!diagnostic.loop_id_.empty()) {
                const string loop = string("  loop: ") + diagnostic.loop_id_;
                if (to_stderr) {
                    eprintln(loop);
                } else {
                    println(loop);
                }
            }
        }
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
        const string summary = string("summary: ") + to_string(errors) + " error(s), " + to_string(warnings) +
                               " warning(s), " + to_string(notes) + " note(s)";
        if (to_stderr) {
            eprintln(summary);
        } else {
            println(summary);
        }
    }

    int finish(const cli_context& context, vector<nl_diagnostic>& diagnostics, const int exit_code,
               const bool human_to_stderr) {
        nl_sort_diagnostics(diagnostics);
        if (context.json) {
            string source_file = context.source_file;
            string source_sha256 = context.source_sha256;
            if (!valid_source_path(source_file) || !valid_sha256(source_sha256)) {
                source_file.clear();
                source_sha256.clear();
            }
            json_document document;
            nl_build_diagnostics_document(nl_tool_name(), nl_tool_version(), nl_source_commit(), context.profile,
                                          context.profile != nullptr && context.profile->loaded_, context.function,
                                          source_file, source_sha256, context.stage, diagnostics, document);
            string text;
            if (nl_document_to_jcs(document, text)) {
                println(text);
            } else {
                eprintln("NexusLift: internal error while serializing diagnostics.");
                return exit_internal;
            }
        } else {
            print_human_diagnostics(diagnostics, human_to_stderr);
        }
        return exit_code;
    }

    int usage_error(const bool json, const string& message, const string& stage) {
        vector<nl_diagnostic> diagnostics;
        add_usage_diagnostic(diagnostics, message);
        cli_context context;
        context.json = json;
        context.stage = stage;
        return finish(context, diagnostics, exit_usage, true);
    }

    bool resolve_root(const string& root_argument, path& root, vector<nl_diagnostic>& diagnostics) {
        if (!root_argument.empty()) {
            path candidate(root_argument);
            if (!candidate.is_absolute()) {
                candidate = path::current_path() / candidate;
            }
            candidate = candidate.lexically_normal();
            if (!candidate.exists() || !candidate.is_directory() || !(candidate / ".git").exists()) {
                add_input_diagnostic(diagnostics, "repository root does not contain a .git marker.");
                return false;
            }
            root = candidate;
            return true;
        }
        path current = path::current_path().lexically_normal();
        for (int depth = 0; depth < 256; ++depth) {
            if ((current / ".git").exists()) {
                root = current;
                return true;
            }
            const path parent = current.parent_path();
            if (parent.str() == current.str()) {
                break;
            }
            current = parent;
        }
        add_input_diagnostic(diagnostics, "repository root cannot be determined; use --root.");
        return false;
    }

    void add_help_option(cmdline& options) { options.add_option("help", 'h', "Show command help and exit"); }

    void add_root_option(cmdline& options) { options.add_option("root", 'r', "Repository root", true); }

    void add_json_option(cmdline& options) {
        options.add_option("json", 'j', "Write a diagnostics document to stdout");
    }

    void add_analysis_options(cmdline& options) {
        options.add_option("tu", 't', "Translation unit to parse", true);
        options.add_option("function", 'f', "Entry function qualified name", true);
        options.add_option("profile", 'p', "Path to p1.json profile", true);
        options.add_option("contract", 'c', "Path to contract sidecar", true);
        options.add_option("compile-args", 'a', "Path to compile-args JSON array", true);
        options.add_option("clang", 'x', "Path to clang++ executable", true);
        add_json_option(options);
        add_root_option(options);
        add_help_option(options);
    }

    void add_bundle_options(cmdline& options) {
        options.add_option("bundle-dir", 'b', "Candidate bundle directory", true);
        options.add_option("profile", 'p', "Path to p1.json profile", true);
        options.add_option("contract", 'c', "Path to contract sidecar", true);
        add_json_option(options);
        add_root_option(options);
        add_help_option(options);
    }

    void add_command_options(cmdline& options, const string& command) {
        if (command == "inspect" || command == "extract") {
            add_analysis_options(options);
            if (command == "extract") {
                options.add_option("bundle-dir", 'b', "Candidate bundle directory", true);
            }
            return;
        }
        if (command == "lift" || command == "validate" || command == "manifest") {
            add_bundle_options(options);
            return;
        }
        if (command == "check") {
            add_bundle_options(options);
            options.add_option("proof-root", 'P', "Proof root directory", true);
            options.add_option("proof-target", 'T', "Proof target name", true);
            options.add_option("lake", 'L', "Path to lake executable", true);
            options.add_option("lean", 'N', "Path to lean executable", true);
        }
    }

    string command_description(const string& command) {
        if (command == "inspect") {
            return "Report P1 eligibility and contract completeness without writing artifacts.";
        }
        if (command == "extract") {
            return "Generate a canonical AST bundle with a trusted Lean AST encoding.";
        }
        if (command == "lift") {
            return "Generate candidate shallow Lean model and translation proof obligations (not proof-checked).";
        }
        if (command == "validate") {
            return "Validate candidate bundle consistency without running Lean.";
        }
        if (command == "manifest") {
            return "Generate a candidate bundle manifest (candidate only).";
        }
        if (command == "check") {
            return "Check bundle consistency and optional Lean proofs (not implemented in this milestone).";
        }
        return "";
    }

    void print_global_help() {
        println("NexusLift - C++ to Lean lifting tool (stage 2/4 CLI)");
        println("Usage: NexusLift [global-options] <command> [command-options]");
        println();
        println("Commands:");
        println("  inspect    Report P1 eligibility and contract facts (implemented)");
        println("  extract    Generate a canonical AST bundle with trusted Lean AST encoding (implemented)");
        println("  lift       Generate candidate shallow Lean model/obligations (implemented)");
        println("  validate   Validate a candidate bundle statically (implemented)");
        println("  manifest   Generate a candidate manifest (implemented)");
        println("  check      Check a candidate bundle (not implemented)");
        println();
        println("Global options:");
        println("  -h, --help       Show this help and exit");
        println("  -V, --version    Show version and exit");
        println("      --json       With --version, print machine-readable version fields");
        println();
        println("Run 'NexusLift <command> --help' for command options.");
    }

    void print_version_json() {
        json_builder builder;
        builder.begin_object()
                .key("schema_version")
                .value("1.0.0")
                .key("tool")
                .begin_object()
                .key("name")
                .value(nl_tool_name())
                .key("version")
                .value(nl_tool_version())
                .key("source_commit")
                .value(nl_source_commit())
                .end_object()
                .key("profiles")
                .begin_array()
                .begin_object()
                .key("id")
                .value("p1")
                .key("version")
                .value("1.0.0")
                .key("sha256")
                .value("257ca71f33ede32637da2149fbebca73bfe91a6ce1c72505e32c3be860ae94f7")
                .end_object()
                .end_array()
                .key("artifact_schemas")
                .begin_object()
                .key("canonical_ast")
                .value("1.0.0")
                .key("contract")
                .value("1.0.0")
                .key("manifest")
                .value("1.0.0")
                .key("diagnostics")
                .value("1.0.0")
                .end_object()
                .key("commands")
                .begin_array()
                .value("inspect")
                .value("extract")
                .value("lift")
                .value("validate")
                .value("manifest")
                .value("check")
                .end_array()
                .key("implemented_commands")
                .begin_array()
                .value("inspect")
                .value("extract")
                .value("lift")
                .value("validate")
                .value("manifest")
                .end_array()
                .key("expected_toolchain")
                .begin_object()
                .key("clang_version")
                .value("21.1.8")
                .key("target_triple")
                .value("x86_64-unknown-linux-gnu")
                .key("cxx_standard")
                .value("c++20")
                .key("lean_toolchain")
                .value("4.37.1")
                .key("mathlib")
                .value("v4.37.1")
                .end_object()
                .end_object();
        const json_document document = builder.build();
        string text;
        if (nl_document_to_jcs(document, text)) {
            println(text);
        }
    }

    bool required_option(const cmdline& options, const string& name, string& out, vector<nl_diagnostic>& diagnostics) {
        if (!options.has(name)) {
            add_usage_diagnostic(diagnostics, "missing required option --" + name + ".");
            return false;
        }
        out = options.get(name);
        if (out.empty()) {
            add_usage_diagnostic(diagnostics, "option --" + name + " requires a non-empty value.");
            return false;
        }
        return true;
    }

    bool resolve_contract_path(const path& root, const string& contract_argument, path& absolute,
                               vector<nl_diagnostic>& diagnostics) {
        if (!nl_resolve_root_path(root, contract_argument, absolute)) {
            add_input_diagnostic(diagnostics, "contract path must be inside the repository root.");
            return false;
        }
        return true;
    }

    bool resolve_bundle_path(const path& root, const string& bundle_argument, path& absolute,
                             vector<nl_diagnostic>& diagnostics) {
        if (!nl_resolve_root_path(root, bundle_argument, absolute)) {
            add_input_diagnostic(diagnostics, "bundle directory must be inside the repository root.");
            return false;
        }
        string relative;
        if (!nl_to_repo_relative(root, absolute, relative) || relative.empty()) {
            add_input_diagnostic(diagnostics, "bundle directory must be a subdirectory of the repository root.");
            return false;
        }
        if (relative == "formal" || nl_starts_with(relative, "formal/") || relative == ".git" ||
            nl_starts_with(relative, ".git/")) {
            add_input_diagnostic(diagnostics, "bundle directory must not be under formal/ or .git/.");
            return false;
        }
        return true;
    }

    bool write_rejected_canonical(const path& bundle, const nl_frontend_output& frontend,
                                  const nl_profile_info& profile, const nl_contract_info& contract,
                                  vector<nl_diagnostic>& diagnostics) {
        json_document document;
        string integrity_sha256;
        if (!nl_build_canonical_ast_document(frontend, profile, contract.schema_version_, contract.sha256_, diagnostics,
                                             false, nl_tool_name(), nl_tool_version(), nl_source_commit(), document,
                                             integrity_sha256)) {
            add_input_diagnostic(diagnostics, "rejected canonical AST could not be constructed.");
            return false;
        }
        string text;
        if (!nl_document_to_jcs(document, text)) {
            add_input_diagnostic(diagnostics, "rejected canonical AST could not be serialized.");
            return false;
        }
        if (!filesystem::create_directories(bundle)) {
            add_input_diagnostic(diagnostics, "bundle directory cannot be created.");
            return false;
        }
        const path target = bundle / "canonical.ast.json";
        const path temporary = bundle / "canonical.ast.json.tmp";
        {
            file output(temporary, false, file_access::write, file_shared::share_read_write,
                        file_creation::create_force);
            if (!output.is_opened()) {
                add_input_diagnostic(diagnostics, "rejected canonical AST temporary file cannot be opened.");
                return false;
            }
            const string content = text + "\n";
            if (output.write(content) != content.size()) {
                add_input_diagnostic(diagnostics, "rejected canonical AST cannot be written.");
                return false;
            }
            if (!output.flush()) {
                add_input_diagnostic(diagnostics, "rejected canonical AST cannot be flushed.");
                return false;
            }
            output.close();
        }
        if (!filesystem::move(temporary, target, true)) {
            filesystem::remove(temporary);
            add_input_diagnostic(diagnostics, "rejected canonical AST cannot be moved into place.");
            return false;
        }
        return true;
    }

    bool write_text_file(const path& target_file, const string& text, string& error) {
        file output(target_file, false, file_access::write, file_shared::share_read_write, file_creation::create_force);
        if (!output.is_opened()) {
            error = "file cannot be opened for writing.";
            return false;
        }
        if (output.write(text) != text.size()) {
            error = "file cannot be written.";
            return false;
        }
        if (!output.flush()) {
            error = "file cannot be flushed.";
            return false;
        }
        output.close();
        return true;
    }

    void remove_file_if_exists(const path& target_file) { filesystem::remove(target_file); }

    void remove_lift_outputs(const path& bundle) {
        remove_file_if_exists(bundle / "lift.model.lean");
        remove_file_if_exists(bundle / "lift.obligations.lean");
        remove_file_if_exists(bundle / "lift.model.lean.tmp");
        remove_file_if_exists(bundle / "lift.obligations.lean.tmp");
    }

    int run_accepted_extract(const path& root, const path& bundle, const nl_frontend_output& frontend,
                             const nl_contract_info& contract, const nl_profile_info& profile,
                             vector<nl_diagnostic>& diagnostics, cli_context& context) {
        nl_sort_diagnostics(diagnostics);
        json_document document;
        string integrity_sha256;
        if (!nl_build_canonical_ast_document(frontend, profile, contract.schema_version_, contract.sha256_, diagnostics,
                                             true, nl_tool_name(), nl_tool_version(), nl_source_commit(), document,
                                             integrity_sha256)) {
            nl_add_diagnostic(diagnostics, "NL-AST", "error", "accepted canonical AST could not be constructed.");
            return finish(context, diagnostics, exit_internal, true);
        }
        string json_text;
        if (!nl_document_to_jcs(document, json_text)) {
            nl_add_diagnostic(diagnostics, "NL-INTERNAL", "error", "accepted canonical AST could not be serialized.");
            return finish(context, diagnostics, exit_internal, true);
        }
        string lean_text;
        string lean_error;
        if (!nl_encode_canonical_ast_lean(frontend, contract, profile, integrity_sha256, lean_text, lean_error)) {
            nl_add_diagnostic(diagnostics, "NL-INTERNAL", "error",
                              "accepted canonical AST could not be encoded as Lean: " + lean_error);
            return finish(context, diagnostics, exit_internal, true);
        }
        if (!filesystem::create_directories(bundle)) {
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "bundle directory cannot be created.");
            return finish(context, diagnostics, exit_internal, true);
        }
        const path json_final = bundle / "canonical.ast.json";
        const path lean_final = bundle / "canonical.ast.lean";
        const path json_temporary = bundle / "canonical.ast.json.tmp";
        const path lean_temporary = bundle / "canonical.ast.lean.tmp.lean";
        remove_file_if_exists(json_temporary);
        remove_file_if_exists(lean_temporary);
        string write_error;
        if (!write_text_file(json_temporary, json_text + "\n", write_error)) {
            remove_file_if_exists(json_temporary);
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error",
                              "accepted canonical AST temporary file cannot be written: " + write_error);
            return finish(context, diagnostics, exit_internal, true);
        }
        if (!write_text_file(lean_temporary, lean_text, write_error)) {
            remove_file_if_exists(json_temporary);
            remove_file_if_exists(lean_temporary);
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error",
                              "accepted canonical Lean temporary file cannot be written: " + write_error);
            return finish(context, diagnostics, exit_internal, true);
        }
        int lean_fatal_exit = 0;
        if (!nl_check_canonical_ast_lean(root, lean_temporary, diagnostics, lean_fatal_exit)) {
            remove_file_if_exists(json_temporary);
            remove_file_if_exists(lean_temporary);
            remove_file_if_exists(bundle / "canonical.ast.lean.tmp.olean");
            remove_file_if_exists(bundle / "canonical.ast.lean.tmp.ilean");
            return finish(context, diagnostics, lean_fatal_exit > 0 ? lean_fatal_exit : exit_internal, true);
        }
        if (!filesystem::move(json_temporary, json_final, true)) {
            remove_file_if_exists(json_temporary);
            remove_file_if_exists(lean_temporary);
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "accepted canonical AST cannot be moved into place.");
            return finish(context, diagnostics, exit_internal, true);
        }
        if (!filesystem::move(lean_temporary, lean_final, true)) {
            remove_file_if_exists(json_temporary);
            remove_file_if_exists(lean_temporary);
            remove_file_if_exists(json_final);
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error",
                              "accepted canonical Lean AST cannot be moved into place.");
            return finish(context, diagnostics, exit_internal, true);
        }
        return finish(context, diagnostics, 0, false);
    }

    int run_inspect(const cmdline& options, const string& command, const bool json) {
        vector<nl_diagnostic> diagnostics;
        cli_context context;
        context.json = json;
        context.stage = command;
        string tu_argument;
        string function_argument;
        string profile_argument;
        string contract_argument;
        string compile_args_argument;
        string clang_argument;
        string root_argument;
        if (!required_option(options, "tu", tu_argument, diagnostics) ||
            !required_option(options, "function", function_argument, diagnostics) ||
            !required_option(options, "profile", profile_argument, diagnostics)) {
            context.function = function_argument;
            return finish(context, diagnostics, exit_usage, true);
        }
        if (options.has("contract")) {
            contract_argument = options.get("contract");
        }
        if (options.has("compile-args")) {
            compile_args_argument = options.get("compile-args");
        }
        if (options.has("clang")) {
            clang_argument = options.get("clang");
        }
        if (options.has("root")) {
            root_argument = options.get("root");
        }
        context.function = function_argument;
        path root;
        if (!resolve_root(root_argument, root, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        nl_profile_info profile;
        int profile_fatal_exit = 0;
        if (!nl_load_profile(root, profile_argument, profile, diagnostics, profile_fatal_exit)) {
            return finish(context, diagnostics, profile_fatal_exit > 0 ? profile_fatal_exit : exit_domain,
                          profile_fatal_exit > 0);
        }
        context.profile = &profile;
        nl_contract_info contract;
        bool has_contract = false;
        if (!contract_argument.empty()) {
            path contract_path;
            if (!resolve_contract_path(root, contract_argument, contract_path, diagnostics)) {
                return finish(context, diagnostics, exit_usage, true);
            }
            string contract_error;
            if (!nl_load_contract_file(contract_path, contract, contract_error)) {
                nl_add_diagnostic(diagnostics, "NL-CONTRACT", "error", contract_error);
                return finish(context, diagnostics, exit_usage, true);
            }
            has_contract = true;
        }
        nl_frontend_output frontend;
        nl_run_frontend(root, profile, tu_argument, function_argument, compile_args_argument, clang_argument, frontend);
        for (const nl_diagnostic& diagnostic: frontend.diagnostics_) {
            diagnostics.push_back(diagnostic);
        }
        if (frontend.has_source_) {
            context.function = frontend.entry_function_;
            context.source_file = frontend.entry_source_file_;
            context.source_sha256 = frontend.entry_source_sha256_;
        }
        if (frontend.fatal_exit_ > 0) {
            return finish(context, diagnostics, frontend.fatal_exit_, true);
        }
        if (has_contract) {
            nl_validate_contract(contract, profile, frontend, diagnostics);
        } else {
            nl_add_diagnostic(diagnostics, "NL-CONTRACT", "error",
                              "contract sidecar is required for a complete P1 inspection.");
            nl_report_contract_facts(frontend, diagnostics);
        }
        bool has_error = false;
        for (const nl_diagnostic& diagnostic: diagnostics) {
            if (diagnostic.severity_ == "error") {
                has_error = true;
                break;
            }
        }
        return finish(context, diagnostics, has_error ? exit_domain : 0, false);
    }

    int run_extract(const cmdline& options, const string& command, const bool json) {
        vector<nl_diagnostic> diagnostics;
        cli_context context;
        context.json = json;
        context.stage = command;
        string tu_argument;
        string function_argument;
        string profile_argument;
        string contract_argument;
        string bundle_argument;
        string compile_args_argument;
        string clang_argument;
        string root_argument;
        if (!required_option(options, "tu", tu_argument, diagnostics) ||
            !required_option(options, "function", function_argument, diagnostics) ||
            !required_option(options, "profile", profile_argument, diagnostics) ||
            !required_option(options, "contract", contract_argument, diagnostics) ||
            !required_option(options, "bundle-dir", bundle_argument, diagnostics)) {
            context.function = function_argument;
            return finish(context, diagnostics, exit_usage, true);
        }
        if (options.has("compile-args")) {
            compile_args_argument = options.get("compile-args");
        }
        if (options.has("clang")) {
            clang_argument = options.get("clang");
        }
        if (options.has("root")) {
            root_argument = options.get("root");
        }
        context.function = function_argument;
        path root;
        if (!resolve_root(root_argument, root, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        path bundle;
        if (!resolve_bundle_path(root, bundle_argument, bundle, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        nl_profile_info profile;
        int profile_fatal_exit = 0;
        if (!nl_load_profile(root, profile_argument, profile, diagnostics, profile_fatal_exit)) {
            return finish(context, diagnostics, profile_fatal_exit > 0 ? profile_fatal_exit : exit_domain,
                          profile_fatal_exit > 0);
        }
        context.profile = &profile;
        path contract_path;
        if (!resolve_contract_path(root, contract_argument, contract_path, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        nl_contract_info contract;
        string contract_error;
        if (!nl_load_contract_file(contract_path, contract, contract_error)) {
            nl_add_diagnostic(diagnostics, "NL-CONTRACT", "error", contract_error);
            return finish(context, diagnostics, exit_usage, true);
        }
        nl_frontend_output frontend;
        nl_run_frontend(root, profile, tu_argument, function_argument, compile_args_argument, clang_argument, frontend);
        for (const nl_diagnostic& diagnostic: frontend.diagnostics_) {
            diagnostics.push_back(diagnostic);
        }
        if (frontend.has_source_) {
            context.function = frontend.entry_function_;
            context.source_file = frontend.entry_source_file_;
            context.source_sha256 = frontend.entry_source_sha256_;
        }
        if (frontend.fatal_exit_ > 0) {
            return finish(context, diagnostics, frontend.fatal_exit_, true);
        }
        nl_validate_contract(contract, profile, frontend, diagnostics);
        bool has_error = false;
        for (const nl_diagnostic& diagnostic: diagnostics) {
            if (diagnostic.severity_ == "error") {
                has_error = true;
                break;
            }
        }
        if (frontend.p1_accepted_ && !has_error) {
            if (!frontend.has_source_) {
                nl_add_diagnostic(diagnostics, "NL-INPUT", "error",
                                  "accepted frontend output has no bound source information.");
                return finish(context, diagnostics, exit_internal, true);
            }
            return run_accepted_extract(root, bundle, frontend, contract, profile, diagnostics, context);
        }
        if (!frontend.has_source_) {
            return finish(context, diagnostics, exit_domain, false);
        }
        if (!write_rejected_canonical(bundle, frontend, profile, contract, diagnostics)) {
            return finish(context, diagnostics, exit_internal, true);
        }
        return finish(context, diagnostics, exit_domain, false);
    }

    int run_validate(const cmdline& options, const string& command, const bool json) {
        vector<nl_diagnostic> diagnostics;
        cli_context context;
        context.json = json;
        context.stage = command;
        string bundle_argument;
        string profile_argument;
        string contract_argument;
        string root_argument;
        if (!required_option(options, "bundle-dir", bundle_argument, diagnostics) ||
            !required_option(options, "profile", profile_argument, diagnostics) ||
            !required_option(options, "contract", contract_argument, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        if (options.has("root")) {
            root_argument = options.get("root");
        }
        path root;
        if (!resolve_root(root_argument, root, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        path bundle;
        if (!resolve_bundle_path(root, bundle_argument, bundle, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        nl_profile_info profile;
        int profile_fatal_exit = 0;
        if (!nl_load_profile(root, profile_argument, profile, diagnostics, profile_fatal_exit)) {
            return finish(context, diagnostics, profile_fatal_exit > 0 ? profile_fatal_exit : exit_domain,
                          profile_fatal_exit > 0);
        }
        context.profile = &profile;
        path contract_path;
        if (!resolve_contract_path(root, contract_argument, contract_path, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        nl_contract_info contract;
        string contract_error;
        if (!nl_load_contract_file(contract_path, contract, contract_error)) {
            nl_add_diagnostic(diagnostics, "NL-CONTRACT", "error", contract_error);
            return finish(context, diagnostics, exit_usage, true);
        }
        string contract_relative;
        if (!nl_to_repo_relative(root, contract_path, contract_relative) || contract_relative.empty()) {
            add_input_diagnostic(diagnostics, "contract path must be inside the repository root.");
            return finish(context, diagnostics, exit_usage, true);
        }
        nl_bundle_validation result;
        int fatal_exit = 0;
        const bool ok = nl_validate_bundle(root, bundle, profile, contract, contract_relative, false, true, result,
                                           diagnostics, fatal_exit);
        if (!result.entry_function_.empty()) {
            context.function = result.entry_function_;
        }
        if (!result.entry_source_file_.empty()) {
            context.source_file = result.entry_source_file_;
        }
        if (!result.entry_source_sha256_.empty()) {
            context.source_sha256 = result.entry_source_sha256_;
        }
        if (fatal_exit > 0) {
            return finish(context, diagnostics, fatal_exit, true);
        }
        if (!ok) {
            return finish(context, diagnostics, exit_domain, false);
        }
        if (result.accepted_) {
            nl_add_diagnostic(diagnostics, "NL-VALIDATION", "note", "bundle static validation passed.",
                              context.function, "bundle");
        } else {
            nl_add_diagnostic(diagnostics, "NL-VALIDATION", "note",
                              "rejected bundle static validation passed; no candidate artifacts present.",
                              context.function, "bundle");
        }
        return finish(context, diagnostics, 0, false);
    }

    int run_manifest(const cmdline& options, const string& command, const bool json) {
        vector<nl_diagnostic> diagnostics;
        cli_context context;
        context.json = json;
        context.stage = command;
        string bundle_argument;
        string profile_argument;
        string contract_argument;
        string root_argument;
        if (!required_option(options, "bundle-dir", bundle_argument, diagnostics) ||
            !required_option(options, "profile", profile_argument, diagnostics) ||
            !required_option(options, "contract", contract_argument, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        if (options.has("root")) {
            root_argument = options.get("root");
        }
        path root;
        if (!resolve_root(root_argument, root, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        path bundle;
        if (!resolve_bundle_path(root, bundle_argument, bundle, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        nl_profile_info profile;
        int profile_fatal_exit = 0;
        if (!nl_load_profile(root, profile_argument, profile, diagnostics, profile_fatal_exit)) {
            return finish(context, diagnostics, profile_fatal_exit > 0 ? profile_fatal_exit : exit_domain,
                          profile_fatal_exit > 0);
        }
        context.profile = &profile;
        path contract_path;
        if (!resolve_contract_path(root, contract_argument, contract_path, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        nl_contract_info contract;
        string contract_error;
        if (!nl_load_contract_file(contract_path, contract, contract_error)) {
            nl_add_diagnostic(diagnostics, "NL-CONTRACT", "error", contract_error);
            return finish(context, diagnostics, exit_usage, true);
        }
        string contract_relative;
        if (!nl_to_repo_relative(root, contract_path, contract_relative) || contract_relative.empty()) {
            add_input_diagnostic(diagnostics, "contract path must be inside the repository root.");
            return finish(context, diagnostics, exit_usage, true);
        }
        nl_bundle_validation result;
        string manifest_text;
        string manifest_relative;
        int fatal_exit = 0;
        const bool ok = nl_generate_candidate_manifest(root, bundle, profile, contract, contract_relative, result,
                                                       manifest_text, manifest_relative, diagnostics, fatal_exit);
        if (!result.entry_function_.empty()) {
            context.function = result.entry_function_;
        }
        if (!result.entry_source_file_.empty()) {
            context.source_file = result.entry_source_file_;
        }
        if (!result.entry_source_sha256_.empty()) {
            context.source_sha256 = result.entry_source_sha256_;
        }
        if (fatal_exit > 0) {
            return finish(context, diagnostics, fatal_exit, true);
        }
        if (!ok) {
            return finish(context, diagnostics, exit_domain, false);
        }
        const path manifest_final = bundle / "manifest.json";
        const path manifest_temporary = bundle / "manifest.json.tmp";
        remove_file_if_exists(manifest_temporary);
        string write_error;
        if (!write_text_file(manifest_temporary, manifest_text + "\n", write_error)) {
            remove_file_if_exists(manifest_temporary);
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error",
                              "candidate manifest temporary file cannot be written: " + write_error);
            return finish(context, diagnostics, exit_internal, true);
        }
        if (!filesystem::move(manifest_temporary, manifest_final, true)) {
            remove_file_if_exists(manifest_temporary);
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "candidate manifest cannot be moved into place.");
            return finish(context, diagnostics, exit_internal, true);
        }
        nl_add_diagnostic(diagnostics, "NL-MANIFEST", "note", "candidate manifest written: " + manifest_relative + ".",
                          context.function, "manifest");
        return finish(context, diagnostics, 0, false);
    }

    int run_lift(const cmdline& options, const string& command, const bool json) {
        vector<nl_diagnostic> diagnostics;
        cli_context context;
        context.json = json;
        context.stage = command;
        string bundle_argument;
        string profile_argument;
        string contract_argument;
        string root_argument;
        if (!required_option(options, "bundle-dir", bundle_argument, diagnostics) ||
            !required_option(options, "profile", profile_argument, diagnostics) ||
            !required_option(options, "contract", contract_argument, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        if (options.has("root")) {
            root_argument = options.get("root");
        }
        path root;
        if (!resolve_root(root_argument, root, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        path bundle;
        if (!resolve_bundle_path(root, bundle_argument, bundle, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        remove_lift_outputs(bundle);
        nl_profile_info profile;
        int profile_fatal_exit = 0;
        if (!nl_load_profile(root, profile_argument, profile, diagnostics, profile_fatal_exit)) {
            return finish(context, diagnostics, profile_fatal_exit > 0 ? profile_fatal_exit : exit_domain,
                          profile_fatal_exit > 0);
        }
        context.profile = &profile;
        path contract_path;
        if (!resolve_contract_path(root, contract_argument, contract_path, diagnostics)) {
            return finish(context, diagnostics, exit_usage, true);
        }
        nl_contract_info contract;
        string contract_error;
        if (!nl_load_contract_file(contract_path, contract, contract_error)) {
            nl_add_diagnostic(diagnostics, "NL-CONTRACT", "error", contract_error);
            return finish(context, diagnostics, exit_usage, true);
        }
        string contract_relative;
        if (!nl_to_repo_relative(root, contract_path, contract_relative) || contract_relative.empty()) {
            add_input_diagnostic(diagnostics, "contract path must be inside the repository root.");
            return finish(context, diagnostics, exit_usage, true);
        }
        nl_bundle_validation result;
        string model_text;
        string obligations_text;
        int fatal_exit = 0;
        const bool ok = nl_generate_candidate_lift(root, bundle, profile, contract, contract_relative, result,
                                                   model_text, obligations_text, diagnostics, fatal_exit);
        if (!result.entry_function_.empty()) {
            context.function = result.entry_function_;
        }
        if (!result.entry_source_file_.empty()) {
            context.source_file = result.entry_source_file_;
            context.source_sha256 = result.entry_source_sha256_;
        }
        if (fatal_exit > 0) {
            remove_lift_outputs(bundle);
            return finish(context, diagnostics, fatal_exit, true);
        }
        if (!ok) {
            remove_lift_outputs(bundle);
            return finish(context, diagnostics, exit_domain, false);
        }
        const path model_final = bundle / "lift.model.lean";
        const path obligations_final = bundle / "lift.obligations.lean";
        const path model_temporary = bundle / "lift.model.lean.tmp";
        const path obligations_temporary = bundle / "lift.obligations.lean.tmp";
        remove_file_if_exists(model_temporary);
        remove_file_if_exists(obligations_temporary);
        string write_error;
        if (!write_text_file(model_temporary, model_text, write_error)) {
            remove_lift_outputs(bundle);
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error",
                              "candidate lift model temporary file cannot be written: " + write_error);
            return finish(context, diagnostics, exit_internal, true);
        }
        if (!write_text_file(obligations_temporary, obligations_text, write_error)) {
            remove_lift_outputs(bundle);
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error",
                              "candidate lift obligations temporary file cannot be written: " + write_error);
            return finish(context, diagnostics, exit_internal, true);
        }
        if (!filesystem::move(model_temporary, model_final, true)) {
            remove_lift_outputs(bundle);
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error", "candidate lift model cannot be moved into place.");
            return finish(context, diagnostics, exit_internal, true);
        }
        if (!filesystem::move(obligations_temporary, obligations_final, true)) {
            remove_lift_outputs(bundle);
            nl_add_diagnostic(diagnostics, "NL-INPUT", "error",
                              "candidate lift obligations cannot be moved into place.");
            return finish(context, diagnostics, exit_internal, true);
        }
        nl_add_diagnostic(diagnostics, "NL-VALIDATION", "note",
                          "candidate lift artifacts written; proof obligations are placeholders and are not "
                          "proof-checked.",
                          context.function, "lift");
        return finish(context, diagnostics, 0, false);
    }

    int run_command(const string& command, const vector<string>& command_arguments, const bool json) {
        if (command != "inspect" && command != "extract" && command != "lift" && command != "validate" &&
            command != "manifest" && command != "check") {
            return usage_error(json, "unknown command '" + command + "'.", "cli");
        }
        cmdline options;
        add_command_options(options, command);
        try {
            options.parse(command_arguments);
        } catch (const exception& error) {
            return usage_error(json, string("invalid command line: ") + error.what(), command);
        }
        if (options.has("help")) {
            println("NexusLift ", command, " - ", command_description(command));
            options.print_help();
            return 0;
        }
        const vector<string>& positional = options.positional_args();
        if (positional.size() != 1 || positional[0] != command) {
            return usage_error(json, "unexpected positional arguments.", command);
        }
        if (command == "inspect") {
            return run_inspect(options, command, json);
        }
        if (command == "extract") {
            return run_extract(options, command, json);
        }
        if (command == "lift") {
            return run_lift(options, command, json);
        }
        if (command == "validate") {
            return run_validate(options, command, json);
        }
        if (command == "manifest") {
            return run_manifest(options, command, json);
        }
        vector<nl_diagnostic> diagnostics;
        nl_add_diagnostic(diagnostics, "NL-NOT-IMPLEMENTED", "error",
                          "command '" + command + "' is not implemented in this milestone.", string(), "cli");
        cli_context context;
        context.json = json;
        context.stage = command;
        return finish(context, diagnostics, exit_domain, false);
    }

    int run(const int argc, const char* argv[]) {
        vector<string> tokens;
        for (int index = 1; index < argc; ++index) {
            tokens.push_back(argv[index] != nullptr ? argv[index] : "");
        }
        const bool raw_json = raw_has_json(tokens);
        bool saw_help = false;
        bool saw_version = false;
        bool saw_json = false;
        bool end_of_options = false;
        vector<string> pre_command_flags;
        size_t command_index = tokens.size();
        for (size_t index = 0; index < tokens.size(); ++index) {
            const string& argument = tokens[index];
            if (!end_of_options && argument == "--") {
                end_of_options = true;
                continue;
            }
            if (!end_of_options) {
                if (argument == "--help" || argument == "-h") {
                    saw_help = true;
                    continue;
                }
                if (argument == "--version" || argument == "-V") {
                    saw_version = true;
                    continue;
                }
                if (argument == "--json" || argument == "-j") {
                    saw_json = true;
                    pre_command_flags.push_back(argument);
                    continue;
                }
                if (!argument.empty() && argument[0] == '-') {
                    return usage_error(raw_json, "unknown global option '" + argument + "'.", "cli");
                }
            }
            command_index = index;
            break;
        }
        if (saw_version) {
            if (saw_json) {
                print_version_json();
            } else {
                println(nl_tool_name(), " ", nl_tool_version(), " (source ", nl_source_commit(), ")");
            }
            return 0;
        }
        if (saw_help) {
            print_global_help();
            return 0;
        }
        if (command_index == tokens.size()) {
            return usage_error(raw_json, "no command specified.", "cli");
        }
        const string command = tokens[command_index];
        vector<string> command_arguments;
        command_arguments.push_back(argv[0] != nullptr ? argv[0] : nl_tool_name());
        for (const string& flag: pre_command_flags) {
            command_arguments.push_back(flag);
        }
        for (size_t index = command_index; index < tokens.size(); ++index) {
            command_arguments.push_back(tokens[index]);
        }
        return run_command(command, command_arguments, saw_json || raw_json);
    }
} // namespace

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__


int main(const int argc, const char* argv[]) {
    using namespace neforce;
    using namespace neforce::inner;

    try {
        return run(argc, argv);
    } catch (const exception& error) {
        eprintln("NexusLift: fatal error: ", error.what());
        return 4;
    } catch (...) {
        eprintln("NexusLift: fatal error.");
        return 4;
    }
}
