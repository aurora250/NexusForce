#!/usr/bin/env python3
"""Re-run the P1 NexusLift fixture matrix against a built NexusLift binary.

The script uses only repository schemas, the P1 profile, and repository
fixtures.  It validates accepted canonical JSON/Lean artifacts, independently
type-checks every generated canonical.ast.lean with Lean 4.37.1, checks that
all contract/P1 rejections stay rejected, and exercises static validate and
candidate manifest generation with tamper/failure-closure cases.  It also
checks the loop-free candidate lift model/obligations and records the explicit
formal raw/cert protocol gap for the looped ct_add candidate.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

try:
    import jsonschema
except ImportError:
    print("error: Python package 'jsonschema' is required", file=sys.stderr)
    sys.exit(2)

ROOT = Path(__file__).resolve().parents[3]
FIXTURES = ROOT / "tools" / "NexusLift" / "tests" / "fixtures" / "p1"
PROFILE_PATH = ROOT / "tools" / "NexusLift" / "profiles" / "p1.json"
CANONICAL_SCHEMA_PATH = ROOT / "tools" / "NexusLift" / "profiles" / "canonical-ast.schema.json"
CONTRACT_SCHEMA_PATH = ROOT / "tools" / "NexusLift" / "profiles" / "contract.schema.json"
DIAGNOSTICS_SCHEMA_PATH = ROOT / "tools" / "NexusLift" / "profiles" / "diagnostics.schema.json"
MANIFEST_SCHEMA_PATH = ROOT / "tools" / "NexusLift" / "profiles" / "manifest.schema.json"
FORMAL = ROOT / "formal"

POSITIVES = [
    ("pos_ct_add", "neforce::inner::ct_add", "pos_ct_add/contract.json"),
    ("pos_scalars", "nl_fixture::pos_scalars", "pos_scalars/contract.json"),
    ("pos_control_flow", "nl_fixture::pos_control_flow", "pos_control_flow/contract.json"),
    ("pos_arrays_struct", "nl_fixture::pos_arrays_struct", "pos_arrays_struct/contract.json"),
    ("pos_call", "nl_fixture::pos_call", "pos_call/contract.json"),
    ("pos_struct_value", "nl_fixture::make_pair", "pos_struct_value/contract_make.json"),
    ("pos_struct_value", "nl_fixture::sum_pair", "pos_struct_value/contract_sum.json"),
    ("pos_void", "nl_fixture::pos_void", "pos_void/contract.json"),
]

NEGATIVES = [
    ("neg_bool_equal", "nl_fixture::bool_equal", "neg_bool_equal/contract.json", "NL-P1-EXPR"),
    ("neg_bool_not_equal", "nl_fixture::bool_not_equal", "neg_bool_not_equal/contract.json", "NL-P1-EXPR"),
    ("neg_narrow_shift", "nl_fixture::narrow_shift", "neg_narrow_shift/contract.json", "NL-P1-EXPR"),
    ("neg_conditional_signed", "nl_fixture::conditional_signed", "neg_conditional_signed/contract.json", "NL-P1-EXPR"),
    ("neg_conditional_mixed", "nl_fixture::conditional_mixed", "neg_conditional_mixed/contract.json", "NL-P1-EXPR"),
    ("neg_condition_nonbool", "nl_fixture::condition_nonbool", "neg_condition_nonbool/contract.json", "NL-P1-EXPR"),
    ("neg_signed_type", "nl_fixture::signed_type", "neg_signed_type/contract.json", "NL-P1-TYPE"),
    ("neg_raw_builtin", "nl_fixture::raw_builtin", "neg_raw_builtin/contract.json", "NL-P1-TYPE"),
    ("neg_macro", "nl_fixture::macro_use", "neg_macro/contract.json", "NL-P1-MACRO"),
    ("neg_init", "nl_fixture::missing_init", "neg_init/contract.json", "NL-P1-INIT"),
    ("neg_array_init", "nl_fixture::array_init", "neg_array_init/contract.json", "NL-P1-INIT"),
    ("neg_pointer_local", "nl_fixture::pointer_local", "neg_pointer_local/contract.json", "NL-P1-POINTER"),
    ("neg_struct_default", "nl_fixture::struct_default", "neg_struct_default/contract.json", "NL-P1-STRUCT"),
    ("neg_call_external", "nl_fixture::call_external", "neg_call_external/contract.json", "NL-P1-FUNCTION"),
    ("neg_recursion", "nl_fixture::recursion", "neg_recursion/contract.json", "NL-P1-CALL"),
    ("neg_call_callee_pointer", "nl_fixture::call_pointer", "neg_call_callee_pointer/contract.json", "NL-P1-CALL"),
    ("neg_contract_region", "nl_fixture::store", "neg_contract_region/contract.json", "NL-REGION"),
    ("neg_contract_alias", "nl_fixture::copy", "neg_contract_alias/contract.json", "NL-ALIAS"),
    ("neg_contract_loop", "nl_fixture::loop_contract", "neg_contract_loop/contract.json", "NL-LOOP-CONTRACT"),
    ("neg_contract_binding", "nl_fixture::simple", "neg_contract_binding/contract.json", "NL-CONTRACT"),
]

FAILURES = []


def check(condition, message):
    if not condition:
        FAILURES.append(message)


def sha256_file(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def canonical_lean_without_tool_commit(path):
    text = Path(path).read_text()
    text = re.sub(r'(sourceCommit := ")[^"]*(")', r"\1<commit>\2", text)
    text = re.sub(r'(canonicalization := "RFC8785-JCS", sha256 := ")[^"]*(")',
                  r"\1<integrity>\2", text)
    return re.sub(r'(canonicalAstJsonSha256 := ")[^"]*(")', r"\1<integrity>\2", text)


def jcs_integrity_ok(document):
    body = dict(document)
    integrity = body.pop("integrity")
    text = json.dumps(body, ensure_ascii=False, separators=(",", ":"), sort_keys=True)
    return hashlib.sha256(text.encode("utf-8")).hexdigest() == integrity["sha256"]


def repo_relative(path):
    return Path(path).resolve().relative_to(ROOT).as_posix()


def write_jcs_with_integrity(document, path):
    body = dict(document)
    body.pop("integrity", None)
    text = json.dumps(body, ensure_ascii=False, separators=(",", ":"), sort_keys=True)
    document["integrity"] = {
        "algorithm": "sha256",
        "canonicalization": "RFC8785-JCS",
        "sha256": hashlib.sha256(text.encode("utf-8")).hexdigest(),
    }
    Path(path).write_text(json.dumps(document, ensure_ascii=False, separators=(",", ":"), sort_keys=True))


def check_no_error_diagnostics(output_path, diagnostics_schema, label):
    try:
        document = json.loads(Path(output_path).read_text())
        jsonschema.validate(document, diagnostics_schema)
    except Exception as error:
        FAILURES.append(f"{label}: diagnostics JSON/schema failure: {error}")
        return
    check(not any(item["severity"] == "error" for item in document["diagnostics"]),
          f"{label}: diagnostics contain errors")


def check_manifest_document(manifest_path, bundle, contract, contract_document, canonical_document,
                            profile_document, version_json, manifest_schema, label):
    try:
        manifest = json.loads(Path(manifest_path).read_text())
        jsonschema.validate(manifest, manifest_schema)
    except Exception as error:
        FAILURES.append(f"{label}: manifest schema failure: {error}")
        return
    check(jcs_integrity_ok(manifest), f"{label}: manifest integrity mismatch")
    check(manifest["schema_version"] == "1.0.0", f"{label}: manifest schema_version mismatch")
    check(manifest["artifact_class"] == "candidate", f"{label}: manifest artifact_class is not candidate")
    check("accepted" not in manifest and "verified" not in manifest,
          f"{label}: manifest contains accepted/verified self-report fields")
    check(manifest["tool"] == version_json["tool"], f"{label}: manifest tool does not match --version --json")
    check(manifest["tool"]["source_commit"] not in ("", "unknown"),
          f"{label}: manifest tool source_commit is unavailable")
    check(manifest["profile"] == canonical_document["profile"], f"{label}: manifest profile mismatch")
    check(manifest["source"] == canonical_document["source"], f"{label}: manifest source mismatch")
    entry_function = canonical_document["ast"]["entry_function"]
    entry = next((item for item in canonical_document["ast"]["functions"]
                  if item["qualified_name"] == entry_function), None)
    check(entry is not None, f"{label}: canonical entry function missing")
    if entry is not None:
        source_hashes = {item["path"]: item["sha256"] for item in canonical_document["source"]["files"]}
        expected_function = {"qualified_name": entry_function, "source_file": entry["span"]["file"],
                             "source_sha256": source_hashes.get(entry["span"]["file"])}
        check(manifest["function"] == expected_function, f"{label}: manifest function binding mismatch")
    check(manifest["contract"] == {"schema_version": contract_document["schema_version"],
                                   "path": repo_relative(contract), "sha256": sha256_file(contract)},
          f"{label}: manifest contract binding mismatch")
    function_names = [item["qualified_name"] for item in canonical_document["ast"]["functions"]]
    check(manifest["functions"] == function_names, f"{label}: manifest functions mismatch")
    check(manifest["functions"] and len(manifest["functions"]) == len(set(manifest["functions"])),
          f"{label}: manifest functions is empty or contains duplicates")
    if len(function_names) > 1:
        check("callee contract" in manifest.get("notes", ""),
              f"{label}: manifest does not disclose the callee contract coverage limitation")
    bundle_relative = repo_relative(bundle)
    checks = {
        "canonical_ast": repo_relative(bundle / "canonical.ast.json"),
        "canonical_ast_lean": repo_relative(bundle / "canonical.ast.lean"),
        "lean_model": repo_relative(bundle / "lift.model.lean"),
        "translation_obligations": repo_relative(bundle / "lift.obligations.lean"),
        "validation_report": repo_relative(bundle / "validation_report.json"),
        "check_report": repo_relative(bundle / "check_report.json"),
        "diagnostics": repo_relative(bundle / "diagnostics.json"),
    }
    input_paths = set()
    contract_inputs = 0
    for item in manifest["inputs"]:
        path = ROOT / item["path"]
        check(path.is_file(), f"{label}: manifest input missing: {item['path']}")
        if path.is_file():
            check(sha256_file(path) == item["sha256"], f"{label}: manifest input hash mismatch: {item['path']}")
        check(item["path"] not in input_paths, f"{label}: duplicate manifest input path: {item['path']}")
        input_paths.add(item["path"])
        if item["role"] == "contract":
            contract_inputs += 1
            check(item["path"] == repo_relative(contract) and item["sha256"] == sha256_file(contract),
                  f"{label}: manifest contract input mismatch")
            check(item.get("schema_version") == contract_document["schema_version"],
                  f"{label}: manifest contract input schema_version mismatch")
    check(contract_inputs == 1, f"{label}: manifest must have exactly one contract input")
    output_paths = set()
    output_roles = set()
    for item in manifest["outputs"]:
        path = ROOT / item["path"]
        check(path.is_file(), f"{label}: manifest output missing: {item['path']}")
        if path.is_file():
            check(sha256_file(path) == item["sha256"], f"{label}: manifest output hash mismatch: {item['path']}")
        check(item["path"].startswith(bundle_relative + "/"),
              f"{label}: manifest output is outside the bundle: {item['path']}")
        check(item["path"] != repo_relative(bundle / "manifest.json"),
              f"{label}: manifest lists itself as an output")
        check(item["path"] not in output_paths, f"{label}: duplicate manifest output path: {item['path']}")
        output_paths.add(item["path"])
        output_roles.add(item["role"])
        expected_path = checks.get(item["role"])
        if expected_path is not None:
            check(item["path"] == expected_path,
                  f"{label}: manifest role {item['role']} has wrong path {item['path']}")
        if item["role"] == "canonical_ast":
            check(item.get("schema_version") == canonical_document["schema_version"],
                  f"{label}: manifest canonical_ast output schema_version mismatch")
    check({"canonical_ast", "canonical_ast_lean"} <= output_roles,
          f"{label}: manifest outputs are missing canonical_ast/canonical_ast_lean")
    for role, path in checks.items():
        if role in ("canonical_ast", "canonical_ast_lean"):
            continue
        check((role in output_roles) == (ROOT / path).is_file(),
              f"{label}: manifest optional output role {role} does not match existing artifacts")


def run(command, cwd=ROOT, env=None):
    return subprocess.run([str(part) for part in command], cwd=str(cwd), env=env, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE)


def tool_tag(directory, function):
    return directory + "_" + function.split("::")[-1]


def validate_diagnostics(output_path, diagnostics_schema, expected_exit, expected_code, label):
    try:
        document = json.loads(output_path.read_text())
        jsonschema.validate(document, diagnostics_schema)
    except Exception as error:
        FAILURES.append(f"{label}: diagnostics JSON/schema failure: {error}")
        return
    codes = [item["code"] for item in document["diagnostics"] if item["severity"] == "error"]
    check(expected_code in codes, f"{label}: expected {expected_code}, got {codes}")


def validate_lean(lean_file):
    result = run(["lake", "env", "lean", str(lean_file)], cwd=FORMAL)
    if result.returncode != 0:
        FAILURES.append(f"Lean type check failed for {lean_file}: {result.stdout[:500]} {result.stderr[:500]}")


def verify_profile_toolchain():
    try:
        toolchain = (FORMAL / "lean-toolchain").read_text().strip()
    except OSError as error:
        FAILURES.append(f"cannot read formal/lean-toolchain: {error}")
        return
    check(toolchain == "leanprover/lean4:v4.37.1",
          f"formal/lean-toolchain is not leanprover/lean4:v4.37.1: {toolchain!r}")
    if shutil.which("lake") is None:
        FAILURES.append("lake is not available on PATH")
        return
    result = run(["lake", "env", "lean", "--version"], cwd=FORMAL)
    check(result.returncode == 0 and "version 4.37.1" in result.stdout,
          f"lake env lean --version is not Lean 4.37.1: {result.stdout!r} {result.stderr!r}")


def verify_contracts(contract_schema):
    contracts = sorted(FIXTURES.glob("*/contract*.json"))
    check(len(contracts) == 28, f"expected 28 contracts, found {len(contracts)}")
    for path in contracts:
        try:
            jsonschema.validate(json.loads(path.read_text()), contract_schema)
        except Exception as error:
            FAILURES.append(f"contract schema failure {path}: {error}")
    return len(contracts)


def lean_string(text):
    result = '"'
    for ch in text:
        if ch == '"':
            result += '\\"'
        elif ch == '\\':
            result += '\\\\'
        elif ch == '\n':
            result += '\\n'
        elif ch == '\r':
            result += '\\r'
        elif ch == '\t':
            result += '\\t'
        elif ord(ch) < 0x20:
            result += '\\x%02x' % ord(ch)
        else:
            result += ch
    return result + '"'


def lean_word(element_type):
    return {"uint8": ".w8", "uint16": ".w16", "uint32": ".w32", "uint64": ".w64"}[element_type]


def lean_access(access):
    return {"read": ".read", "write": ".write", "read_write": ".readWrite"}[access]


def lean_length(length):
    if length["kind"] == "parameter":
        return "(LengthSpec.parameter " + lean_string(length["name"]) + ")"
    return "(LengthSpec.constant " + str(length["value"]) + ")"


def lean_relation(relation):
    return {"disjoint": ".disjoint", "may_alias": ".mayAlias"}[relation]


def lean_measure(measure):
    kind = measure["kind"]
    if kind == "literal":
        return "(Measure.literal " + str(measure["value"]) + ")"
    if kind == "parameter":
        return "(Measure.parameter " + lean_string(measure["name"]) + ")"
    if kind == "local":
        return "(Measure.local " + lean_string(measure["name"]) + ")"
    if kind == "add":
        return "(Measure.add " + lean_measure(measure["left"]) + " " + lean_measure(measure["right"]) + ")"
    if kind == "sub":
        return "(Measure.sub " + lean_measure(measure["left"]) + " " + lean_measure(measure["right"]) + ")"
    raise ValueError("unknown measure kind: " + kind)


def lean_span(span):
    return ("{ file := " + lean_string(span["file"]) + ", beginLine := " + str(span["begin_line"]) +
            ", beginColumn := " + str(span["begin_column"]) + ", endLine := " + str(span["end_line"]) +
            ", endColumn := " + str(span["end_column"]) + " }")


def lean_region(region):
    return ("{ pointerParameter := " + lean_string(region["pointer_parameter"]) + ", elementType := " +
            lean_word(region["element_type"]) + ", access := " + lean_access(region["access"]) +
            ", length := " + lean_length(region["length"]) + ", nullWhenLengthZero := " +
            ("true" if region["null_when_length_zero"] else "false") + ", alignment := .natural }")


def lean_alias(alias):
    return ("{ left := " + lean_string(alias["left"]) + ", right := " + lean_string(alias["right"]) +
            ", relation := " + lean_relation(alias["relation"]) + " }")


def lean_loop(loop):
    return ("{ loopId := " + lean_string(loop["loop_id"]) + ", sourceSpan := " + lean_span(loop["source_span"]) +
            ", measure := " + lean_measure(loop["measure"]) + " }")


def verify_positive(tool, tag, directory, function, contract_relative, out_dir, canonical_schema,
                    diagnostics_schema, profile_document):
    tu = (FIXTURES / directory / "tu.cpp")
    contract = FIXTURES / contract_relative
    inspect = run([tool, "inspect", "--tu", tu, "--function", function, "--profile", PROFILE_PATH,
                   "--contract", contract, "--json"])
    check(inspect.returncode == 0, f"{tag}: inspect exit {inspect.returncode}")
    try:
        inspect_doc = json.loads(inspect.stdout)
        jsonschema.validate(inspect_doc, diagnostics_schema)
        check(not any(item["severity"] == "error" for item in inspect_doc["diagnostics"]),
              f"{tag}: inspect reported errors")
    except Exception as error:
        FAILURES.append(f"{tag}: inspect JSON/schema failure: {error}")
    bundle = out_dir / "positive" / tag
    if bundle.exists():
        shutil.rmtree(bundle)
    extract = run([tool, "extract", "--tu", tu, "--function", function, "--profile", PROFILE_PATH,
                   "--contract", contract, "--bundle-dir", bundle, "--json"])
    check(extract.returncode == 0, f"{tag}: accepted extract exit {extract.returncode}")
    try:
        extract_doc = json.loads(extract.stdout)
        jsonschema.validate(extract_doc, diagnostics_schema)
        check(not any(item["severity"] == "error" for item in extract_doc["diagnostics"]),
              f"{tag}: accepted extract reported errors")
    except Exception as error:
        FAILURES.append(f"{tag}: extract diagnostics JSON/schema failure: {error}")
    files = sorted(path.name for path in bundle.glob("*")) if bundle.exists() else []
    check(files == ["canonical.ast.json", "canonical.ast.lean"],
          f"{tag}: accepted bundle files are {files}")
    json_path = bundle / "canonical.ast.json"
    lean_path = bundle / "canonical.ast.lean"
    if not json_path.exists() or not lean_path.exists():
        return
    try:
        canonical = json.loads(json_path.read_text())
        jsonschema.validate(canonical, canonical_schema)
        check(canonical["status"] == "accepted" and canonical["ast"] is not None,
              f"{tag}: canonical is not accepted")
        check(canonical["ast"]["entry_function"] == function, f"{tag}: entry function mismatch")
        check(jcs_integrity_ok(canonical), f"{tag}: canonical integrity mismatch")
        check(canonical["contract"]["sha256"] == sha256_file(contract), f"{tag}: contract hash mismatch")
        check(canonical["profile"]["id"] == profile_document["profile_id"], f"{tag}: profile id mismatch")
        check(canonical["profile"]["version"] == profile_document["profile_version"],
              f"{tag}: profile version mismatch")
        check(canonical["profile"]["sha256"] == profile_document["integrity"]["sha256"],
              f"{tag}: profile hash mismatch")
        for source_file in canonical["source"]["files"]:
            path = ROOT / source_file["path"]
            check(path.is_file(), f"{tag}: source file missing: {source_file['path']}")
            if path.is_file():
                check(sha256_file(path) == source_file["sha256"],
                      f"{tag}: source hash mismatch: {source_file['path']}")
        lean_text = lean_path.read_text()
        check("def program : NexusLift.P1.Program" in lean_text, f"{tag}: Lean program definition missing")
        check(canonical["integrity"]["sha256"] in lean_text, f"{tag}: Lean JSON hash binding missing")
        check("import NexusLift.P1.Contract" in lean_text, f"{tag}: Lean contract import missing")
        check("def entryContract : NexusLift.P1.Contract" in lean_text,
              f"{tag}: Lean entryContract definition missing")
        check("structure Contract where" not in lean_text and "inductive Contract where" not in lean_text,
              f"{tag}: generated Lean file defines a second contract type")
        contract_sha = sha256_file(contract)
        check(contract_sha in lean_text, f"{tag}: Lean contract hash binding missing")
        contract_document = json.loads(contract.read_text())
        check(contract_document["profile"]["id"] == profile_document["profile_id"] and
              contract_document["profile"]["version"] == profile_document["profile_version"] and
              contract_document["profile"]["sha256"] == profile_document["integrity"]["sha256"],
              f"{tag}: contract profile binding differs from repository profile")
        entry_function = next((item for item in canonical["ast"]["functions"]
                               if item["qualified_name"] == function), None)
        check(entry_function is not None, f"{tag}: entry function absent from canonical AST")
        if entry_function is not None:
            check(contract_document["function"]["qualified_name"] == function,
                  f"{tag}: contract function qualification mismatch")
            check(contract_document["function"]["source_file"] == entry_function["span"]["file"],
                  f"{tag}: contract source file does not match entry function source")
            source_hashes = {item["path"]: item["sha256"] for item in canonical["source"]["files"]}
            check(contract_document["function"]["source_sha256"] ==
                  source_hashes.get(contract_document["function"]["source_file"]),
                  f"{tag}: contract source hash binding mismatch")
        provenance_contract = ("contract := { schemaVersion := " +
                               lean_string(contract_document["schema_version"]) + ", sha256 := " +
                               lean_string(contract_sha) + ", functionName := " +
                               lean_string(contract_document["function"]["qualified_name"]) +
                               ", sourceFile := " +
                               lean_string(contract_document["function"]["source_file"]) +
                               ", sourceSha256 := " +
                               lean_string(contract_document["function"]["source_sha256"]) +
                               ", notes := " + lean_string(contract_document.get("notes", "")) + " }")
        check(provenance_contract in lean_text, f"{tag}: provenance contract metadata mismatch")
        entry_start = lean_text.find("def entryContract : NexusLift.P1.Contract")
        entry_end = lean_text.find("\nend ", entry_start)
        if entry_start < 0 or entry_end < 0:
            FAILURES.append(f"{tag}: cannot locate entryContract value in Lean file")
        else:
            entry_text = lean_text[entry_start:entry_end]
            regions_expected = "regions := [" + ", ".join(lean_region(item)
                                                         for item in contract_document["regions"]) + "]"
            aliasing_expected = "aliasing := [" + ", ".join(lean_alias(item)
                                                            for item in contract_document["aliasing"]) + "]"
            loops_expected = "loops := [" + ", ".join(lean_loop(item)
                                                       for item in contract_document["loops"]) + "]"
            check(regions_expected in entry_text, f"{tag}: entryContract regions mapping mismatch")
            check(aliasing_expected in entry_text, f"{tag}: entryContract aliasing mapping mismatch")
            check(loops_expected in entry_text, f"{tag}: entryContract loops mapping mismatch")
        validate_lean(lean_path)
    except Exception as error:
        FAILURES.append(f"{tag}: accepted artifact validation failure: {error}")


def run_case(tool, args, expected_exit, diagnostics_path, diagnostics_schema, expected_code, label):
    result = run([tool] + args)
    check(result.returncode == expected_exit,
          f"{label}: expected exit {expected_exit}, got {result.returncode}")
    Path(diagnostics_path).write_text(result.stdout)
    if expected_code is None:
        check_no_error_diagnostics(diagnostics_path, diagnostics_schema, label)
    else:
        validate_diagnostics(diagnostics_path, diagnostics_schema, expected_exit, expected_code, label)
    return result


def verify_cli_surface(tool, out_dir, diagnostics_schema):
    version_result = run([tool, "--version", "--json"])
    check(version_result.returncode == 0, f"version JSON exit {version_result.returncode}")
    version_path = out_dir / "version.json"
    version_path.write_text(version_result.stdout)
    try:
        version_document = json.loads(version_result.stdout)
        check(version_document["commands"] == ["inspect", "extract", "lift", "validate", "manifest", "check"],
              "version JSON commands list mismatch")
        check(version_document["implemented_commands"] == ["inspect", "extract", "lift", "validate", "manifest"],
              "version JSON implemented_commands mismatch")
        check(version_document["tool"]["name"] == "NexusLift", "version JSON tool name mismatch")
    except Exception as error:
        FAILURES.append(f"version JSON parse failure: {error}")
        version_document = {"tool": {"name": "NexusLift", "version": "", "source_commit": ""}}
    global_help = run([tool, "--help"])
    check(global_help.returncode == 0, f"global help exit {global_help.returncode}")
    check("lift" in global_help.stdout and "validate" in global_help.stdout and "manifest" in global_help.stdout,
          "global help does not advertise lift/validate/manifest")
    for command in ("lift", "validate", "manifest"):
        command_help = run([tool, command, "--help"])
        check(command_help.returncode == 0, f"{command} help exit {command_help.returncode}")
        check(command in command_help.stdout, f"{command} help does not mention the command")
    run_case(tool, ["lift", "--json"], 2, out_dir / "lift-missing-options.json", diagnostics_schema,
             "NL-USAGE", "lift missing options")
    for command in ("check",):
        result = run_case(tool, [command, "--json"], 1, out_dir / f"{command}.json", diagnostics_schema,
                          "NL-NOT-IMPLEMENTED", command)
        check(not result.stdout.strip().startswith("{") or "NL-NOT-IMPLEMENTED" in result.stdout,
              f"{command} JSON output missing NL-NOT-IMPLEMENTED")
    return version_document


def verify_validate_manifest(tool, out_dir, version_document, diagnostics_schema, manifest_schema,
                             profile_document):
    diag_dir = out_dir / "validate-manifest"
    diag_dir.mkdir(parents=True, exist_ok=True)
    for directory, function, contract_relative in POSITIVES:
        tag = tool_tag(directory, function)
        bundle = out_dir / "positive" / tag
        contract = FIXTURES / contract_relative
        json_path = bundle / "canonical.ast.json"
        lean_path = bundle / "canonical.ast.lean"
        manifest_path = bundle / "manifest.json"
        if not json_path.is_file() or not lean_path.is_file():
            FAILURES.append(f"{tag}: positive bundle missing before validate/manifest")
            continue
        before_json = sha256_file(json_path)
        before_lean = sha256_file(lean_path)
        validate_result = run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH,
                                          "--contract", contract, "--json"], 0,
                                   diag_dir / f"{tag}.validate-before.json", diagnostics_schema, None,
                                   f"{tag} validate before manifest")
        check(sha256_file(json_path) == before_json and sha256_file(lean_path) == before_lean,
              f"{tag}: validate modified canonical artifacts")
        check(os.path.exists(manifest_path) is False, f"{tag}: validate created manifest.json")
        check(validate_result.returncode == 0, f"{tag}: validate before manifest failed")
        manifest_result = run_case(tool, ["manifest", "--bundle-dir", bundle, "--profile", PROFILE_PATH,
                                          "--contract", contract, "--json"], 0,
                                   diag_dir / f"{tag}.manifest.json", diagnostics_schema, None,
                                   f"{tag} manifest")
        check(sha256_file(json_path) == before_json and sha256_file(lean_path) == before_lean,
              f"{tag}: manifest modified canonical artifacts")
        check(manifest_path.is_file(), f"{tag}: manifest.json was not written")
        if not manifest_path.is_file():
            continue
        check_manifest_document(manifest_path, bundle, contract, json.loads(contract.read_text()),
                                json.loads(json_path.read_text()), profile_document, version_document,
                                manifest_schema, tag)
        manifest_before = sha256_file(manifest_path)
        validate_after = run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH,
                                         "--contract", contract, "--json"], 0,
                                  diag_dir / f"{tag}.validate-after.json", diagnostics_schema, None,
                                  f"{tag} validate after manifest")
        check(sha256_file(manifest_path) == manifest_before, f"{tag}: validate modified manifest.json")
        check(validate_after.returncode == 0, f"{tag}: validate after manifest failed")
    deterministic_tag = tool_tag("pos_ct_add", "neforce::inner::ct_add")
    deterministic_bundle = out_dir / "positive" / deterministic_tag
    if (deterministic_bundle / "manifest.json").is_file():
        first = (deterministic_bundle / "manifest.json").read_bytes()
        run_case(tool, ["manifest", "--bundle-dir", deterministic_bundle, "--profile", PROFILE_PATH,
                        "--contract", FIXTURES / "pos_ct_add" / "contract.json", "--json"], 0,
                 diag_dir / "manifest-determinism.json", diagnostics_schema, None, "manifest determinism")
        second = (deterministic_bundle / "manifest.json").read_bytes()
        check(first == second, "manifest determinism mismatch")


def verify_bundle_negatives(tool, out_dir, version_document, diagnostics_schema, manifest_schema,
                            profile_document):
    source_bundle = out_dir / "positive" / tool_tag("pos_scalars", "nl_fixture::pos_scalars")
    base_contract = FIXTURES / "pos_scalars" / "contract.json"
    diag_dir = out_dir / "bundle-negatives" / "diagnostics"
    diag_dir.mkdir(parents=True, exist_ok=True)
    case_root = out_dir / "bundle-negatives"
    for child in case_root.iterdir():
        if child.is_dir() and child.name != "diagnostics":
            shutil.rmtree(child)
    if not source_bundle.is_dir():
        FAILURES.append("bundle-negatives: source positive bundle is missing")
        return

    def clone(name, with_manifest):
        target = case_root / name
        shutil.copytree(source_bundle, target)
        manifest = target / "manifest.json"
        if manifest.exists():
            manifest.unlink()
        if with_manifest:
            result = run([tool, "manifest", "--bundle-dir", target, "--profile", PROFILE_PATH,
                          "--contract", base_contract, "--json"])
            check(result.returncode == 0, f"bundle-negatives: cannot create manifest for {name}")
        return target

    def make_contract(name, mutate):
        contract = json.loads(base_contract.read_text())
        mutate(contract)
        path = case_root / f"{name}.contract.json"
        path.write_text(json.dumps(contract, ensure_ascii=False, indent=2) + "\n")
        return path, sha256_file(path)

    def point_canonical_at_contract(bundle, contract_path):
        document = json.loads((bundle / "canonical.ast.json").read_text())
        document["contract"]["sha256"] = sha256_file(contract_path)
        write_jcs_with_integrity(document, bundle / "canonical.ast.json")

    def assert_manifest_absent(bundle, label):
        check(not (bundle / "manifest.json").exists(), f"{label}: manifest.json should not exist")

    # Tampered canonical AST: integrity must fail and manifest must not be written.
    bundle = clone("tampered_ast_integrity", False)
    document = json.loads((bundle / "canonical.ast.json").read_text())
    document["ast"]["entry_function"] += "X"
    (bundle / "canonical.ast.json").write_text(json.dumps(document, ensure_ascii=False, separators=(",", ":")))
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", base_contract,
                    "--json"], 1, diag_dir / "tampered_ast_integrity.json", diagnostics_schema, "NL-AST",
             "tampered AST integrity")
    run_case(tool, ["manifest", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", base_contract,
                    "--json"], 1, diag_dir / "tampered_ast_integrity.manifest.json", diagnostics_schema,
             "NL-AST", "tampered AST manifest")
    assert_manifest_absent(bundle, "tampered AST manifest")

    # Missing Lean AST.
    bundle = clone("missing_lean", False)
    (bundle / "canonical.ast.lean").unlink()
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", base_contract,
                    "--json"], 1, diag_dir / "missing_lean.json", diagnostics_schema, "NL-VALIDATION",
             "missing Lean")
    run_case(tool, ["manifest", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", base_contract,
                    "--json"], 1, diag_dir / "missing_lean.manifest.json", diagnostics_schema,
             "NL-VALIDATION", "missing Lean manifest")
    assert_manifest_absent(bundle, "missing Lean manifest")

    # Missing canonical JSON.
    bundle = clone("missing_ast", False)
    (bundle / "canonical.ast.json").unlink()
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", base_contract,
                    "--json"], 1, diag_dir / "missing_ast.json", diagnostics_schema, "NL-AST", "missing AST")
    run_case(tool, ["manifest", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", base_contract,
                    "--json"], 1, diag_dir / "missing_ast.manifest.json", diagnostics_schema, "NL-AST",
             "missing AST manifest")
    assert_manifest_absent(bundle, "missing AST manifest")

    # Tampered Lean AST after manifest generation.
    bundle = clone("tampered_lean", True)
    with (bundle / "canonical.ast.lean").open("a") as handle:
        handle.write("\n-- tamper\n")
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", base_contract,
                    "--json"], 1, diag_dir / "tampered_lean.json", diagnostics_schema, "NL-MANIFEST",
             "tampered Lean")

    # Wrong manifest output role with recomputed manifest integrity.
    bundle = clone("wrong_role", True)
    manifest = json.loads((bundle / "manifest.json").read_text())
    for item in manifest["outputs"]:
        if item["role"] == "canonical_ast_lean":
            item["role"] = "other"
    write_jcs_with_integrity(manifest, bundle / "manifest.json")
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", base_contract,
                    "--json"], 1, diag_dir / "wrong_role.json", diagnostics_schema, "NL-MANIFEST", "wrong role")

    # Forged accepted field/class in manifest.
    bundle = clone("manifest_accepted_field", True)
    manifest = json.loads((bundle / "manifest.json").read_text())
    manifest["accepted"] = True
    write_jcs_with_integrity(manifest, bundle / "manifest.json")
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", base_contract,
                    "--json"], 1, diag_dir / "manifest_accepted_field.json", diagnostics_schema, "NL-MANIFEST",
             "manifest accepted field")
    bundle = clone("manifest_class_accepted", True)
    manifest = json.loads((bundle / "manifest.json").read_text())
    manifest["artifact_class"] = "accepted"
    write_jcs_with_integrity(manifest, bundle / "manifest.json")
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", base_contract,
                    "--json"], 1, diag_dir / "manifest_class_accepted.json", diagnostics_schema, "NL-MANIFEST",
             "manifest artifact_class accepted")
    bundle = clone("manifest_integrity_tamper", True)
    manifest = json.loads((bundle / "manifest.json").read_text())
    manifest["notes"] = "tampered without integrity update"
    (bundle / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, separators=(",", ":")))
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", base_contract,
                    "--json"], 1, diag_dir / "manifest_integrity_tamper.json", diagnostics_schema, "NL-MANIFEST",
             "manifest integrity tamper")

    # Wrong profile and wrong contract file.
    bundle = clone("wrong_profile", False)
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", FIXTURES / "neg_profile" / "profile.json",
                    "--contract", base_contract, "--json"], 1, diag_dir / "wrong_profile.json",
             diagnostics_schema, "NL-PROFILE", "wrong profile")
    bundle = clone("wrong_contract_file", False)
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract",
                    FIXTURES / "pos_control_flow" / "contract.json", "--json"], 1,
             diag_dir / "wrong_contract_file.json", diagnostics_schema, "NL-CONTRACT", "wrong contract file")

    # Contract profile binding and region binding after matching the contract hash.
    # These cases need a contract with pointer regions, so use the ct_add bundle.
    ct_add_source = out_dir / "positive" / tool_tag("pos_ct_add", "neforce::inner::ct_add")
    ct_add_contract = FIXTURES / "pos_ct_add" / "contract.json"

    def clone_ct_add(name):
        target = case_root / name
        shutil.copytree(ct_add_source, target)
        manifest = target / "manifest.json"
        if manifest.exists():
            manifest.unlink()
        return target

    def make_ct_add_contract(name, mutate):
        contract_document = json.loads(ct_add_contract.read_text())
        mutate(contract_document)
        path = case_root / f"{name}.contract.json"
        path.write_text(json.dumps(contract_document, ensure_ascii=False, indent=2) + "\n")
        return path

    bundle = clone_ct_add("contract_profile_binding")
    contract = make_ct_add_contract("contract_profile_binding",
                                    lambda item: item["profile"].__setitem__("sha256", "0" * 64))
    point_canonical_at_contract(bundle, contract)
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", contract,
                    "--json"], 1, diag_dir / "contract_profile_binding.json", diagnostics_schema, "NL-CONTRACT",
             "contract profile binding")
    bundle = clone_ct_add("contract_region_binding")

    def change_region_access(item):
        for region in item["regions"]:
            if region["pointer_parameter"] == "result":
                region["access"] = "read"

    contract = make_ct_add_contract("contract_region_binding", change_region_access)
    point_canonical_at_contract(bundle, contract)
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", contract,
                    "--json"], 1, diag_dir / "contract_region_binding.json", diagnostics_schema, "NL-REGION",
             "contract region binding")

    # Forged accepted status on a rejected canonical AST.
    rejected = out_dir / "negative" / tool_tag("neg_bool_equal", "nl_fixture::bool_equal")
    bundle = case_root / "forged_accepted"
    shutil.copytree(rejected, bundle)
    document = json.loads((bundle / "canonical.ast.json").read_text())
    document["status"] = "accepted"
    write_jcs_with_integrity(document, bundle / "canonical.ast.json")
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract",
                    FIXTURES / "neg_bool_equal" / "contract.json", "--json"], 1,
             diag_dir / "forged_accepted.json", diagnostics_schema, "NL-AST", "forged accepted")

    # Rejected bundle rules and rejected manifest generation.
    rejected = out_dir / "negative" / tool_tag("neg_bool_equal", "nl_fixture::bool_equal")
    rejected_contract = FIXTURES / "neg_bool_equal" / "contract.json"
    bundle = case_root / "manifest_on_rejected"
    shutil.copytree(rejected, bundle)
    run_case(tool, ["manifest", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract",
                    rejected_contract, "--json"], 1, diag_dir / "manifest_on_rejected.json",
             diagnostics_schema, "NL-VALIDATION", "manifest on rejected")
    assert_manifest_absent(bundle, "manifest on rejected")
    bundle = case_root / "rejected_with_lean"
    shutil.copytree(rejected, bundle)
    (bundle / "canonical.ast.lean").write_text("-- fabricated\n")
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract",
                    rejected_contract, "--json"], 1, diag_dir / "rejected_with_lean.json",
             diagnostics_schema, "NL-VALIDATION", "rejected with Lean")
    bundle = case_root / "rejected_with_manifest"
    shutil.copytree(rejected, bundle)
    if (source_bundle / "manifest.json").is_file():
        shutil.copy2(source_bundle / "manifest.json", bundle / "manifest.json")
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract",
                    rejected_contract, "--json"], 1, diag_dir / "rejected_with_manifest.json",
             diagnostics_schema, "NL-MANIFEST", "rejected with manifest")

    # Existing lift artifacts are listed; an existing unlisted artifact fails validation.
    bundle = clone("lift_files_listed", False)
    (bundle / "lift.model.lean").write_text("-- candidate model\n")
    (bundle / "lift.obligations.lean").write_text("-- candidate obligations\n")
    manifest_result = run_case(tool, ["manifest", "--bundle-dir", bundle, "--profile", PROFILE_PATH,
                                      "--contract", base_contract, "--json"], 0,
                               diag_dir / "lift_files_listed.manifest.json", diagnostics_schema, None,
                               "lift files manifest")
    check(manifest_result.returncode == 0, "lift files manifest failed")
    if (bundle / "manifest.json").is_file():
        manifest = json.loads((bundle / "manifest.json").read_text())
        roles = {item["role"] for item in manifest["outputs"]}
        check({"lean_model", "translation_obligations"} <= roles,
              "lift files manifest does not list lift model/obligations")
        check_manifest_document(bundle / "manifest.json", bundle, base_contract,
                                json.loads(base_contract.read_text()),
                                json.loads((bundle / "canonical.ast.json").read_text()), profile_document,
                                version_document, manifest_schema, "lift files manifest")
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", base_contract,
                    "--json"], 0, diag_dir / "lift_files_listed.validate.json", diagnostics_schema, None,
             "lift files validate")
    bundle = clone("unlisted_lift", True)
    (bundle / "lift.model.lean").write_text("-- candidate model\n")
    run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", base_contract,
                    "--json"], 1, diag_dir / "unlisted_lift.json", diagnostics_schema, "NL-MANIFEST",
             "unlisted lift artifact")


LEAN_MODULE_ENV = None


def lean_module_environment():
    global LEAN_MODULE_ENV
    if LEAN_MODULE_ENV is not None:
        return LEAN_MODULE_ENV
    base = run(["lake", "env", "printenv", "LEAN_PATH"], cwd=FORMAL)
    path_result = run(["lake", "env", "printenv", "PATH"], cwd=FORMAL)
    lean = None
    if base.returncode == 0 and path_result.returncode == 0:
        for entry in path_result.stdout.strip().split(os.pathsep):
            candidate = Path(entry) / "lean"
            if candidate.is_file():
                lean = candidate
                break
    if lean is None:
        FAILURES.append("lift Lean module check cannot locate lean in the lake environment")
    LEAN_MODULE_ENV = (lean, base.stdout.strip() if base.returncode == 0 else "")
    return LEAN_MODULE_ENV


def compile_lift_module(module_root, relative_source, relative_olean, label):
    lean, base_lean_path = lean_module_environment()
    if lean is None:
        FAILURES.append(f"{label}: lean executable unavailable for module typecheck")
        return None
    environment = os.environ.copy()
    environment["LEAN_PATH"] = str(module_root) + (os.pathsep + base_lean_path if base_lean_path else "")
    return run([str(lean), "-R", str(module_root), "-o", str(module_root / relative_olean),
                str(module_root / relative_source)], cwd=ROOT, env=environment)


def verify_lift_lean(bundle, module_root, label, use_formal_ast=False, formal_artifact=None):
    model_text = (bundle / "lift.model.lean").read_text()
    obligations_text = (bundle / "lift.obligations.lean").read_text()
    match = re.search(r"^import NexusLift\.Generated\.Model\.([A-Za-z0-9_]+)$", obligations_text,
                      re.MULTILINE)
    if match is None:
        FAILURES.append(f"{label}: lift obligations do not import the candidate model module")
        return
    component = match.group(1)
    if module_root.exists():
        shutil.rmtree(module_root)
    nexus_root = module_root / "NexusLift"
    nexus_root.mkdir(parents=True, exist_ok=True)
    formal_lean = FORMAL / ".lake" / "build" / "lib" / "lean" / "NexusLift"
    if not formal_lean.is_dir():
        FAILURES.append(f"{label}: formal NexusLift Lean build tree is missing")
        return
    if use_formal_ast:
        for child in sorted(formal_lean.iterdir()):
            (nexus_root / child.name).symlink_to(child.resolve())
        check((formal_lean / "Ast.olean").is_file() and (formal_lean / "Ast").is_dir(),
              f"{label}: formal NexusLift.Ast aggregator/artifact is unavailable")
        if formal_artifact is not None:
            artifact_path = FORMAL / formal_artifact
            check(artifact_path.is_file() and
                  canonical_lean_without_tool_commit(artifact_path) ==
                  canonical_lean_without_tool_commit(bundle / "canonical.ast.lean"),
                  f"{label}: bundle canonical AST differs from the trusted formal artifact")
    else:
        (nexus_root / "P1").symlink_to((formal_lean / "P1").resolve())
        shutil.copy2(bundle / "canonical.ast.lean", nexus_root / "Ast.lean")
    (nexus_root / "Generated" / "Model").mkdir(parents=True, exist_ok=True)
    (nexus_root / "Validation").mkdir(parents=True, exist_ok=True)
    shutil.copy2(bundle / "lift.model.lean", nexus_root / "Generated" / "Model" / f"{component}.lean")
    shutil.copy2(bundle / "lift.obligations.lean", nexus_root / "Validation" / f"{component}.lean")
    if not use_formal_ast:
        ast_result = compile_lift_module(module_root, "NexusLift/Ast.lean", "NexusLift/Ast.olean",
                                         f"{label} trusted AST")
        if ast_result is None or ast_result.returncode != 0:
            detail = "" if ast_result is None else (ast_result.stdout + ast_result.stderr)[:600]
            FAILURES.append(f"{label}: trusted canonical AST module typecheck failed: {detail}")
            return
    model_result = compile_lift_module(module_root, f"NexusLift/Generated/Model/{component}.lean",
                                       f"NexusLift/Generated/Model/{component}.olean",
                                       f"{label} candidate model")
    if model_result is None or model_result.returncode != 0:
        detail = "" if model_result is None else (model_result.stdout + model_result.stderr)[:600]
        FAILURES.append(f"{label}: candidate model module typecheck failed: {detail}")
        return
    check("declaration uses" not in (model_result.stdout + model_result.stderr),
          f"{label}: candidate model module contains a placeholder declaration")
    obligations_result = compile_lift_module(module_root, f"NexusLift/Validation/{component}.lean",
                                             f"NexusLift/Validation/{component}.olean",
                                             f"{label} obligations")
    if obligations_result is None or obligations_result.returncode != 0:
        detail = "" if obligations_result is None else (obligations_result.stdout + obligations_result.stderr)[:600]
        FAILURES.append(f"{label}: candidate obligations module typecheck failed: {detail}")
        return
    combined = obligations_result.stdout + obligations_result.stderr
    check("declaration uses" in combined and "sorry" in combined,
          f"{label}: obligations typecheck did not report the intentional sorry placeholder")


def verify_lift(tool, out_dir, version_document, diagnostics_schema, manifest_schema, profile_document):
    lift_root = out_dir / "lift"
    diag_dir = lift_root / "diagnostics"
    diag_dir.mkdir(parents=True, exist_ok=True)
    checked = 0

    def clone(source_tag, name):
        target = lift_root / name
        if target.exists():
            shutil.rmtree(target)
        shutil.copytree(out_dir / "positive" / source_tag, target)
        for artifact in ("manifest.json", "lift.model.lean", "lift.obligations.lean"):
            path = target / artifact
            if path.exists():
                path.unlink()
        return target

    def lift_args(bundle, contract):
        return ["lift", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", contract, "--json"]

    for directory, function, contract_relative, looped, formal_artifact in (
            ("pos_scalars", "nl_fixture::pos_scalars", "pos_scalars/contract.json", False, None),
            ("pos_void", "nl_fixture::pos_void", "pos_void/contract.json", False, None),
            ("pos_ct_add", "neforce::inner::ct_add", "pos_ct_add/contract.json", True,
             "proofs/NexusLift/Ast/CtAdd.lean")):
        tag = tool_tag(directory, function)
        bundle = clone(tag, tag)
        contract = FIXTURES / contract_relative
        before_json = sha256_file(bundle / "canonical.ast.json")
        before_lean = sha256_file(bundle / "canonical.ast.lean")
        result = run_case(tool, lift_args(bundle, contract), 0, diag_dir / f"{tag}.lift.json",
                          diagnostics_schema, None, f"{tag} lift")
        check(result.returncode == 0, f"{tag}: lift did not succeed")
        files = sorted(path.name for path in bundle.glob("*"))
        check(files == ["canonical.ast.json", "canonical.ast.lean", "lift.model.lean",
                        "lift.obligations.lean"],
              f"{tag}: lift bundle files are {files}")
        model_path = bundle / "lift.model.lean"
        obligations_path = bundle / "lift.obligations.lean"
        if not model_path.is_file() or not obligations_path.is_file():
            FAILURES.append(f"{tag}: lift artifacts are missing")
            continue
        check(sha256_file(bundle / "canonical.ast.json") == before_json and
              sha256_file(bundle / "canonical.ast.lean") == before_lean,
              f"{tag}: lift modified canonical artifacts")
        model_text = model_path.read_text()
        obligations_text = obligations_path.read_text()
        check("CANDIDATE" in model_text and "not proof-checked" in model_text,
              f"{tag}: candidate model marker missing")
        check("Model.Program" in model_text and "execBody :=" in model_text,
              f"{tag}: candidate model does not define Model.Program/shallow functions")
        check("NexusLift.Ast." in model_text and "sourceProvenance" in model_text and
              "sourceCanonicalAstJsonSha256" in model_text and "sourceContractSha256" in model_text and
              "sourceProfileSha256" in model_text,
              f"{tag}: source/contract/profile binding missing from candidate model")
        check("liftToolVersion" in model_text and "liftToolSourceCommit" in model_text,
              f"{tag}: lift tool binding missing from candidate model")
        if looped:
            check("structure LoopCertificates : Type" in model_text,
                  f"{tag}: looped candidate does not define LoopCertificates : Type")
            check("def rawModel (certificates : LoopCertificates) : Model.Program" in model_text,
                  f"{tag}: looped candidate does not expose open rawModel : LoopCertificates -> Model.Program")
            check("def model : Model.Program" not in model_text,
                  f"{tag}: looped candidate must not embed a closed def model")
            check("loop_1 : Model.ForLoopCertificate" in model_text,
                  f"{tag}: looped candidate missing loop-1 ForLoopCertificate field")
            check("Model.forLoop" in model_text, f"{tag}: looped candidate does not use Model.forLoop")
            check("Model.Primitive.loopGuard" in model_text,
                  f"{tag}: looped candidate does not use Model.Primitive.loopGuard")
            check("Model.Primitive.contractLoopMeasure" in model_text,
                  f"{tag}: looped candidate does not use Model.Primitive.contractLoopMeasure")
            check("Model.Primitive.execIncDec?" in model_text,
                  f"{tag}: looped candidate does not use Model.Primitive.execIncDec?")
            check("Model.singleEntryContractEnv" in model_text and
                  "import NexusLift.P1.ModelLoop" in model_text,
                  f"{tag}: looped candidate missing single-entry contract env or ModelLoop import")
            check("termination_by" not in model_text and "decreasing_by" not in model_text,
                  f"{tag}: looped candidate embeds its own termination proof")
        else:
            check("def model : Model.Program" in model_text,
                  f"{tag}: loop-free candidate must define closed model : Model.Program")
            for primitive in ("bindEntry?", "finishCall?", "evalExpr?", "evalCondition?",
                              "assignWithValue?", "declareLocalValue?"):
                check(primitive in model_text,
                      f"{tag}: trusted primitive {primitive} missing from candidate model")
        for forbidden in ("ExecStmt", "ExecSeq", "ExecLoop", "ExecCall", "ExecEntry"):
            check(forbidden not in model_text, f"{tag}: candidate model contains forbidden {forbidden}")
        check("fuel" not in model_text.lower(), f"{tag}: candidate model uses fuel")
        check("sorry" not in model_text, f"{tag}: candidate model contains a placeholder proof")
        check("accepted" not in model_text.lower() and "verified" not in model_text.lower(),
              f"{tag}: candidate model self-reports accepted/verified")
        check("CANDIDATE" in obligations_text and "Translation.Valid" in obligations_text and
              "theorem translation_valid" in obligations_text and "sorry" in obligations_text and
              "placeholder" in obligations_text,
              f"{tag}: candidate obligations do not carry the Translation.Valid statement and placeholder")
        if looped:
            check("NexusLift.P1.LiftProtocol" in obligations_text and
                  "Lift.RawCandidate" in obligations_text and "rawCandidate" in obligations_text and
                  "loopCertificates" in obligations_text and "acceptedModel" in obligations_text and
                  "loop_1 := by sorry" in obligations_text and
                  "Model.singleEntryContractEnv" in obligations_text and
                  "sourceProgram" in obligations_text and "entryContract" in obligations_text,
                  f"{tag}: looped obligations do not implement the raw/cert protocol")
            check("verified" not in obligations_text.lower() and
                  "acceptedEvidence" not in obligations_text and
                  "Lift.AcceptedEvidence" not in obligations_text,
                  f"{tag}: looped candidate obligations claim acceptance evidence or verification")
        else:
            check("NexusLift.Ast." in obligations_text and ".program" in obligations_text and
                  ".entryContract" in obligations_text,
                  f"{tag}: candidate obligations do not bind the trusted canonical AST/contract")
            check("accepted" not in obligations_text.lower() and "verified" not in obligations_text.lower(),
                  f"{tag}: candidate obligations self-report accepted/verified")
        for forbidden in ("ExecStmt", "ExecSeq", "ExecLoop", "ExecCall", "ExecEntry"):
            check(forbidden not in obligations_text, f"{tag}: candidate obligations contain forbidden {forbidden}")
        check("sorry" in obligations_text, f"{tag}: candidate obligations are missing the placeholder proof")
        first_model = model_path.read_bytes()
        first_obligations = obligations_path.read_bytes()
        run_case(tool, lift_args(bundle, contract), 0, diag_dir / f"{tag}.lift.second.json",
                 diagnostics_schema, None, f"{tag} lift determinism")
        check(model_path.read_bytes() == first_model and obligations_path.read_bytes() == first_obligations,
              f"{tag}: lift artifacts are not deterministic")
        manifest_result = run_case(tool, ["manifest", "--bundle-dir", bundle, "--profile", PROFILE_PATH,
                                          "--contract", contract, "--json"], 0,
                                   diag_dir / f"{tag}.manifest.json", diagnostics_schema, None,
                                   f"{tag} lift manifest")
        if manifest_result.returncode == 0 and (bundle / "manifest.json").is_file():
            check_manifest_document(bundle / "manifest.json", bundle, contract,
                                    json.loads(contract.read_text()),
                                    json.loads((bundle / "canonical.ast.json").read_text()),
                                    profile_document, version_document, manifest_schema, f"{tag} lift")
        run_case(tool, ["validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", contract,
                        "--json"], 0, diag_dir / f"{tag}.validate.json", diagnostics_schema, None,
                 f"{tag} lift validate")
        check(model_path.read_bytes() == first_model and obligations_path.read_bytes() == first_obligations,
              f"{tag}: manifest/validate modified candidate lift artifacts")
        verify_lift_lean(bundle, lift_root / "modules" / tag, tag, use_formal_ast=looped,
                         formal_artifact=formal_artifact)
        checked += 1

    unsupported = [
        ("pos_control_flow", "nl_fixture::pos_control_flow", "pos_control_flow/contract.json"),
        ("pos_call", "nl_fixture::pos_call", "pos_call/contract.json"),
        ("pos_arrays_struct", "nl_fixture::pos_arrays_struct", "pos_arrays_struct/contract.json"),
        ("pos_struct_value", "nl_fixture::make_pair", "pos_struct_value/contract_make.json"),
        ("pos_struct_value", "nl_fixture::sum_pair", "pos_struct_value/contract_sum.json"),
    ]
    for index, (directory, function, contract_relative) in enumerate(unsupported):
        tag = tool_tag(directory, function)
        bundle = clone(tag, f"unsupported-{tag}")
        contract = FIXTURES / contract_relative
        before_json = sha256_file(bundle / "canonical.ast.json")
        if index == 0:
            (bundle / "lift.model.lean").write_text("-- stale candidate model\n")
            (bundle / "lift.obligations.lean").write_text("-- stale candidate obligations\n")
        run_case(tool, lift_args(bundle, contract), 1, diag_dir / f"unsupported-{tag}.json",
                 diagnostics_schema, "NL-P1-UNSUPPORTED", f"unsupported lift {tag}")
        check(not (bundle / "lift.model.lean").exists() and
              not (bundle / "lift.obligations.lean").exists(),
              f"unsupported lift {tag}: lift artifacts remain after failure")
        check(sha256_file(bundle / "canonical.ast.json") == before_json,
              f"unsupported lift {tag}: failed lift modified canonical AST")
        checked += 1

    rejected_tag = tool_tag("neg_bool_equal", "nl_fixture::bool_equal")
    rejected = out_dir / "negative" / rejected_tag
    rejected_bundle = lift_root / "rejected"
    if rejected_bundle.exists():
        shutil.rmtree(rejected_bundle)
    shutil.copytree(rejected, rejected_bundle)
    (rejected_bundle / "lift.model.lean").write_text("-- stale candidate model\n")
    run_case(tool, lift_args(rejected_bundle, FIXTURES / "neg_bool_equal" / "contract.json"), 1,
             diag_dir / "rejected.lift.json", diagnostics_schema, "NL-VALIDATION", "lift rejected bundle")
    check(not (rejected_bundle / "lift.model.lean").exists() and
          not (rejected_bundle / "lift.obligations.lean").exists(),
          "lift rejected bundle: lift artifacts remain after failure")
    checked += 1

    tampered = clone(tool_tag("pos_scalars", "nl_fixture::pos_scalars"), "tampered-ast")
    document = json.loads((tampered / "canonical.ast.json").read_text())
    document["ast"]["entry_function"] += "X"
    (tampered / "canonical.ast.json").write_text(json.dumps(document, ensure_ascii=False, separators=(",", ":")))
    run_case(tool, lift_args(tampered, FIXTURES / "pos_scalars" / "contract.json"), 1,
             diag_dir / "tampered-ast.lift.json", diagnostics_schema, "NL-AST", "lift tampered AST")
    check(not (tampered / "lift.model.lean").exists() and
          not (tampered / "lift.obligations.lean").exists(),
          "lift tampered AST: lift artifacts remain after failure")
    checked += 1

    mismatch = clone(tool_tag("pos_scalars", "nl_fixture::pos_scalars"), "contract-mismatch")
    run_case(tool, lift_args(mismatch, FIXTURES / "pos_control_flow" / "contract.json"), 1,
             diag_dir / "contract-mismatch.lift.json", diagnostics_schema, "NL-CONTRACT",
             "lift contract mismatch")
    check(not (mismatch / "lift.model.lean").exists() and
          not (mismatch / "lift.obligations.lean").exists(),
          "lift contract mismatch: lift artifacts remain after failure")
    checked += 1
    return checked


def verify_negative(tool, tag, directory, function, contract_relative, expected_code, out_dir,
                    canonical_schema, diagnostics_schema):
    tu = (FIXTURES / directory / "tu.cpp")
    contract = FIXTURES / contract_relative
    inspect = run([tool, "inspect", "--tu", tu, "--function", function, "--profile", PROFILE_PATH,
                   "--contract", contract, "--json"])
    check(inspect.returncode == 1, f"{tag}: negative inspect exit {inspect.returncode}")
    try:
        inspect_doc = json.loads(inspect.stdout)
        jsonschema.validate(inspect_doc, diagnostics_schema)
        codes = [item["code"] for item in inspect_doc["diagnostics"] if item["severity"] == "error"]
        check(expected_code in codes, f"{tag}: inspect expected {expected_code}, got {codes}")
    except Exception as error:
        FAILURES.append(f"{tag}: negative inspect JSON/schema failure: {error}")
    bundle = out_dir / "negative" / tag
    if bundle.exists():
        shutil.rmtree(bundle)
    extract = run([tool, "extract", "--tu", tu, "--function", function, "--profile", PROFILE_PATH,
                   "--contract", contract, "--bundle-dir", bundle, "--json"])
    check(extract.returncode == 1, f"{tag}: rejected extract exit {extract.returncode}")
    files = sorted(path.name for path in bundle.glob("*")) if bundle.exists() else []
    check(files == ["canonical.ast.json"], f"{tag}: rejected bundle files are {files}")
    json_path = bundle / "canonical.ast.json"
    if json_path.exists():
        try:
            canonical = json.loads(json_path.read_text())
            jsonschema.validate(canonical, canonical_schema)
            check(canonical["status"] == "rejected" and canonical["ast"] is None,
                  f"{tag}: rejected canonical is not rejected/null")
            check(jcs_integrity_ok(canonical), f"{tag}: rejected integrity mismatch")
            codes = [item["code"] for item in canonical["diagnostics"] if item["severity"] == "error"]
            check(expected_code in codes, f"{tag}: rejected expected {expected_code}, got {codes}")
        except Exception as error:
            FAILURES.append(f"{tag}: rejected artifact validation failure: {error}")
    validate = run([tool, "validate", "--bundle-dir", bundle, "--profile", PROFILE_PATH, "--contract", contract,
                    "--json"])
    check(validate.returncode == 0, f"{tag}: rejected validate exit {validate.returncode}")
    validate_path = out_dir / "negative" / f"{tag}.validate.json"
    validate_path.write_text(validate.stdout)
    check_no_error_diagnostics(validate_path, diagnostics_schema, f"{tag} rejected validate")


def verify_command_negatives(tool, out_dir, diagnostics_schema):
    diagnostics = out_dir / "command-negatives"
    diagnostics.mkdir(parents=True, exist_ok=True)
    profile_bad = FIXTURES / "neg_profile" / "profile.json"
    inspect = run([tool, "inspect", "--tu", FIXTURES / "neg_profile" / "tu.cpp", "--function",
                   "nl_fixture::profile_probe", "--profile", profile_bad, "--json"])
    check(inspect.returncode == 1, f"neg_profile: inspect exit {inspect.returncode}")
    path = diagnostics / "neg_profile.json"
    path.write_text(inspect.stdout)
    validate_diagnostics(path, diagnostics_schema, 1, "NL-PROFILE", "neg_profile")
    args = FIXTURES / "neg_toolchain" / "args.json"
    inspect = run([tool, "inspect", "--tu", FIXTURES / "neg_toolchain" / "tu.cpp", "--function",
                   "nl_fixture::toolchain_probe", "--profile", PROFILE_PATH, "--compile-args", args, "--json"])
    check(inspect.returncode == 3, f"neg_toolchain: inspect exit {inspect.returncode}")
    path = diagnostics / "neg_toolchain.json"
    path.write_text(inspect.stdout)
    validate_diagnostics(path, diagnostics_schema, 3, "NL-TOOLCHAIN", "neg_toolchain")


def verify_fail_closed(tool, out_dir, diagnostics_schema):
    fake_dir = out_dir / "fake-lake"
    fake_dir.mkdir(parents=True, exist_ok=True)
    fake_lake = fake_dir / "lake"
    fake_lake.write_text("#!/bin/sh\n"
                         "if [ \"$1\" = \"env\" ] && [ \"$2\" = \"lean\" ] && [ \"$3\" = \"--version\" ]; then\n"
                         "  echo \"Lean (version 4.37.1, fake)\"\n"
                         "  exit 0\n"
                         "fi\n"
                         "echo \"simulated Lean type error\" >&2\n"
                         "exit 1\n")
    fake_lake.chmod(0o755)
    bundle = out_dir / "fail-closed"
    if bundle.exists():
        shutil.rmtree(bundle)
    environment = os.environ.copy()
    environment["PATH"] = str(fake_dir) + os.pathsep + environment.get("PATH", "")
    result = run([tool, "extract", "--tu", FIXTURES / "pos_ct_add" / "tu.cpp", "--function",
                  "neforce::inner::ct_add", "--profile", PROFILE_PATH, "--contract",
                  FIXTURES / "pos_ct_add" / "contract.json", "--bundle-dir", bundle, "--json"],
                 env=environment)
    check(result.returncode == 4, f"fail-closed Lean check exit {result.returncode}")
    path = out_dir / "fail-closed.json"
    path.write_text(result.stdout)
    validate_diagnostics(path, diagnostics_schema, 4, "NL-INTERNAL", "fail-closed Lean check")
    files = sorted(item.name for item in bundle.glob("*")) if bundle.exists() else []
    check(files == [], f"fail-closed bundle files are {files}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tool", default=os.environ.get("NEXUSLIFT_TOOL"),
                        help="path to the built NexusLift executable (or set NEXUSLIFT_TOOL)")
    parser.add_argument("--out", default=".tmp/nexuslift-fixtures",
                        help="test output directory inside the repository .tmp directory")
    arguments = parser.parse_args()
    if not arguments.tool:
        print("error: --tool or NEXUSLIFT_TOOL is required", file=sys.stderr)
        return 2
    tool = Path(arguments.tool)
    if not tool.is_absolute():
        tool = ROOT / tool
    if not tool.is_file():
        print(f"error: NexusLift executable not found: {tool}", file=sys.stderr)
        return 2
    out_dir = Path(arguments.out)
    if not out_dir.is_absolute():
        out_dir = ROOT / out_dir
    tmp_root = (ROOT / ".tmp").resolve()
    try:
        out_dir.resolve().relative_to(tmp_root)
    except ValueError:
        print(f"error: --out must be inside the repository .tmp directory: {out_dir}", file=sys.stderr)
        return 2
    if out_dir.resolve() == tmp_root:
        print("error: --out must be a subdirectory of .tmp, not .tmp itself", file=sys.stderr)
        return 2
    if out_dir.exists():
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    canonical_schema = json.loads(CANONICAL_SCHEMA_PATH.read_text())
    contract_schema = json.loads(CONTRACT_SCHEMA_PATH.read_text())
    diagnostics_schema = json.loads(DIAGNOSTICS_SCHEMA_PATH.read_text())
    manifest_schema = json.loads(MANIFEST_SCHEMA_PATH.read_text())
    profile_document = json.loads(PROFILE_PATH.read_text())

    version_document = verify_cli_surface(tool, out_dir, diagnostics_schema)
    verify_profile_toolchain()
    contract_count = verify_contracts(contract_schema)

    for directory, function, contract_relative in POSITIVES:
        verify_positive(tool, tool_tag(directory, function), directory, function, contract_relative, out_dir,
                        canonical_schema, diagnostics_schema, profile_document)
    for directory, function, contract_relative, expected_code in NEGATIVES:
        verify_negative(tool, tool_tag(directory, function), directory, function, contract_relative,
                        expected_code, out_dir, canonical_schema, diagnostics_schema)
    verify_command_negatives(tool, out_dir, diagnostics_schema)
    verify_fail_closed(tool, out_dir, diagnostics_schema)

    # Determinism of the accepted JSON/Lean pair for representative contract forms.
    deterministic = out_dir / "determinism"
    for directory, function, contract_relative in (
            ("pos_ct_add", "neforce::inner::ct_add", "pos_ct_add/contract.json"),
            ("pos_control_flow", "nl_fixture::pos_control_flow", "pos_control_flow/contract.json"),
            ("pos_call", "nl_fixture::pos_call", "pos_call/contract.json")):
        tag = tool_tag(directory, function)
        first = deterministic / tag / "a"
        second = deterministic / tag / "b"
        for bundle in (first, second):
            if bundle.exists():
                shutil.rmtree(bundle)
            result = run([tool, "extract", "--tu", FIXTURES / directory / "tu.cpp", "--function", function,
                          "--profile", PROFILE_PATH, "--contract", FIXTURES / contract_relative,
                          "--bundle-dir", bundle, "--json"])
            check(result.returncode == 0, f"determinism extract failed: {tag}")
        for name in ("canonical.ast.json", "canonical.ast.lean"):
            left = first / name
            right = second / name
            check(left.is_file() and right.is_file() and left.read_bytes() == right.read_bytes(),
                  f"determinism mismatch: {tag} {name}")

    verify_validate_manifest(tool, out_dir, version_document, diagnostics_schema, manifest_schema,
                             profile_document)
    verify_bundle_negatives(tool, out_dir, version_document, diagnostics_schema, manifest_schema,
                            profile_document)
    lift_count = verify_lift(tool, out_dir, version_document, diagnostics_schema, manifest_schema,
                             profile_document)

    if FAILURES:
        print(f"FAILURES: {len(FAILURES)}")
        for failure in FAILURES:
            print(f"  - {failure}")
        return 1
    print("ALL CHECKS PASSED")
    print(f"contracts={contract_count} positives={len(POSITIVES)} negatives={len(NEGATIVES)} "
          f"lift_cases={lift_count}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
