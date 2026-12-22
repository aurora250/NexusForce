#!/usr/bin/env python3
"""Measure boundary-mutation kill rates with Mull.

The script builds NexusForceUnitTests with a Clang/Mull pass plugin, runs
mull-runner with only the cxx_boundary mutation group enabled, and aggregates
the reported mutants by module.  It uses the same module tree and baseline
target resolution as scripts/coverage.py; leaf modules combine the include hpp
component with its corresponding src (when present).

Mull mutates LLVM IR at compile time, so the source tree is not modified.
The instrumented build is kept in a separate build directory.

Requirements:
  * mull-runner and the mull-ir-frontend-<LLVM major> plugin matching the
    Clang used to build the project (Mull 0.39 or newer is recommended).
  * A Clang toolchain matching the plugin version.
  * PyYAML for baseline.yaml target resolution and mutation-equivalents.yaml.

Output files in --report-dir:
  * mutation-report.json / mutation-report.html: raw Mull Elements report.
  * summary.json: per-module and per-scope boundary statistics, baseline comparison and metadata.
  * files.csv: per-file statistics (includes canonical module node).
  * mutants.csv: every selected boundary mutant with its status and node.
  * equivalent-exclusions.csv: selected mutants removed by the equivalent-mutant filter.
  * modules.csv: one row per module node with baseline target/status.
  * mull-runner.log: output from the mull-runner invocation.
"""

import argparse
import csv
import json
import os
import re
import shutil
import subprocess
import sys
from collections import defaultdict
from datetime import datetime
from pathlib import Path

try:
    import yaml
except ImportError:
    yaml = None

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(Path(__file__).resolve().parent))

from metrics_common import (  # noqa: E402
    ModuleTree,
    add_baseline_arguments,
    add_selection_arguments,
    baseline_metadata,
    build_selection,
    compare_with_baseline,
    comparison_summary,
    load_baseline_args,
    print_baseline_comparison,
    print_module_list,
    validate_baseline_tree,
    write_modules_csv,
)
DEFAULT_BUILD_DIR = ROOT / ".tmp" / "mutation-build"
DEFAULT_REPORT_DIR = ROOT / ".tmp" / "mutation" / "report"
DEFAULT_REPORT_NAME = "mutation-report"
DEFAULT_EQUIVALENTS = ROOT / "mutation-equivalents.yaml"

MULL_BOUNDARY_GROUP = "cxx_boundary"
BOUNDARY_MUTATORS = {
    "cxx_lt_to_le",
    "cxx_le_to_lt",
    "cxx_gt_to_ge",
    "cxx_ge_to_gt",
}
KILLED_STATUSES = {"Killed", "RuntimeError", "Timeout"}
KNOWN_STATUSES = {"Killed", "Survived", "NoCoverage", "Timeout", "RuntimeError"}
SOURCE_SUFFIXES = {
    ".c",
    ".cc",
    ".cpp",
    ".cxx",
    ".h",
    ".hh",
    ".hpp",
    ".hxx",
    ".inl",
}

# Paths that should never be mutated even if a broad include pattern matches.
EXCLUDE_PATH_PATTERNS = [
    r"[\\/](?:tests|benchmark|examples|third_party|vcpkg_installed|\.git|\.tmp)[\\/]",
    r"[\\/]cmake-build[^\\/]*[\\/]",
]


def eprint(*args, **kwargs):
    print(*args, file=sys.stderr, **kwargs)


def resolve_path(value, default):
    if not value:
        return default
    path = Path(value)
    return path if path.is_absolute() else (ROOT / path)


def scope_of_relative(rel):
    if rel.startswith("src/"):
        return "src"
    if rel.startswith("include/NeForce/"):
        return "include"
    return None


def relative_source_path(filepath):
    raw = str(filepath).replace("\\", "/")
    path = Path(raw)
    try:
        if path.is_absolute():
            rel = path.resolve().relative_to(ROOT.resolve())
        else:
            rel = path
    except ValueError:
        # File paths may be relative to a build directory or come from a
        # different checkout path.  Fall back to locating the source root.
        for marker in ("/src/", "/include/NeForce/"):
            index = raw.rfind(marker)
            if index != -1:
                return raw[index + 1:]
        return None
    result = rel.as_posix()
    if result.startswith("./"):
        result = result[2:]
    if scope_of_relative(result) is not None:
        return result
    # Fall back to locating the source root for paths that are relative to a
    # build directory, or that come from a different checkout location.
    raw_with_root = raw if raw.startswith("/") else "/" + raw
    for marker in ("/src/", "/include/NeForce/"):
        index = raw_with_root.rfind(marker)
        if index != -1:
            return raw_with_root[index + 1:]
    return result


def run_capture(cmd, timeout=None):
    return subprocess.run(
        cmd,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        timeout=timeout,
        check=False,
    )


def yaml_quote(value):
    return "'" + str(value).replace("'", "''") + "'"


def write_mull_config(path, compile_commands, include_patterns, exclude_patterns):
    lines = [
        "mutators:",
        f"  - {MULL_BOUNDARY_GROUP}",
        f"compilationDatabasePath: {yaml_quote(compile_commands)}",
    ]
    if include_patterns:
        lines.append("includePaths:")
        lines.extend(f"  - {yaml_quote(pattern)}" for pattern in include_patterns)
    if exclude_patterns:
        lines.append("excludePaths:")
        lines.extend(f"  - {yaml_quote(pattern)}" for pattern in exclude_patterns)
    path.write_text("\n".join(lines) + "\n")


PLUGIN_VERSION_RE = re.compile(
    r"(.+?mull-ir-frontend-(\d+))\s+\(mull\s+([^,]+),\s*LLVM\s+([^)]+)\)"
)


def discover_plugins(runner, version_output):
    plugins = []
    for line in version_output.splitlines():
        match = PLUGIN_VERSION_RE.search(line)
        if not match:
            continue
        plugins.append(
            {
                "path": match.group(1).strip(),
                "major": int(match.group(2)),
                "mull": match.group(3).strip(),
                "llvm": match.group(4).strip(),
            }
        )

    if not plugins:
        roots = [
            Path(runner).resolve().parent.parent / "lib",
            Path("/usr/lib"),
            Path("/opt/homebrew/lib"),
            Path("/usr/local/lib"),
        ]
        for root in roots:
            if not root.is_dir():
                continue
            for path in sorted(root.glob("mull-ir-frontend-*")):
                match = re.search(r"mull-ir-frontend-(\d+)$", path.name)
                if not match or not path.is_file():
                    continue
                plugins.append(
                    {
                        "path": str(path),
                        "major": int(match.group(1)),
                        "mull": "unknown",
                        "llvm": "unknown",
                    }
                )
    unique = {}
    for plugin in plugins:
        unique.setdefault(plugin["path"], plugin)
    return list(unique.values())


def compiler_major(compiler):
    try:
        proc = run_capture([str(compiler), "--version"], timeout=30)
    except (OSError, subprocess.TimeoutExpired):
        return None
    match = re.search(r"clang version (\d+)\.", proc.stdout)
    return int(match.group(1)) if match else None


def locate_program(value):
    path = Path(value)
    if path.is_file():
        return str(path)
    if not path.is_absolute():
        candidate = ROOT / path
        if candidate.is_file():
            return str(candidate)
    found = shutil.which(value)
    if found:
        return found
    return None


def normalize_cxx_compiler(compiler):
    path = Path(compiler)
    if "++" in path.name:
        return str(path)
    for name in (path.name + "++", path.name.replace("clang", "clang++")):
        candidate = path.with_name(name)
        if candidate.is_file():
            return str(candidate)
    found = shutil.which(f"{path.name}++")
    return found or str(path)


def find_c_compiler(cxx_compiler, major):
    path = Path(cxx_compiler)
    for name in (path.name.replace("clang++", "clang"), "clang"):
        candidate = path.with_name(name)
        if candidate.is_file() and compiler_major(candidate) == major:
            return str(candidate)
    for name in (f"clang-{major}", "clang"):
        found = shutil.which(name)
        if found and compiler_major(found) == major:
            return found
    raise SystemExit(
        f"cannot find a Clang C compiler matching LLVM major version {major} "
        f"(C++ compiler: {cxx_compiler})"
    )


def candidate_cxx_compilers(major):
    candidates = [
        f"clang++-{major}",
        f"/usr/lib/llvm-{major}/bin/clang++",
        f"/opt/homebrew/opt/llvm@{major}/bin/clang++",
        f"/usr/local/opt/llvm@{major}/bin/clang++",
        "clang++",
    ]
    result = []
    for candidate in candidates:
        path = Path(candidate)
        if path.is_file():
            result.append(str(path))
            continue
        found = shutil.which(candidate)
        if found:
            result.append(found)
    return list(dict.fromkeys(result))


def detect_toolchain(args):
    runner_value = args.mull_runner or os.environ.get("MULL_RUNNER") or "mull-runner"
    runner = locate_program(runner_value)
    if not runner:
        raise SystemExit(
            "mull-runner not found; install Mull (e.g. mull-20) or pass --mull-runner"
        )
    try:
        version_proc = run_capture([runner, "--version"], timeout=60)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise SystemExit(f"cannot run {runner} --version: {error}")
    version_output = version_proc.stdout
    if version_proc.returncode != 0:
        raise SystemExit(
            f"mull-runner --version failed with exit code {version_proc.returncode}:\n"
            f"{version_output}"
        )

    plugins = discover_plugins(runner, version_output)
    if args.mull_plugin or os.environ.get("MULL_PLUGIN"):
        plugin_value = args.mull_plugin or os.environ.get("MULL_PLUGIN")
        plugin_path = locate_program(plugin_value)
        if not plugin_path:
            raise SystemExit(f"cannot find Mull plugin at {plugin_value}")
        match = re.search(r"mull-ir-frontend-(\d+)$", Path(plugin_path).name)
        if not match:
            raise SystemExit(
                f"cannot determine LLVM major version from plugin name: {plugin_path}"
            )
        known = next((p for p in plugins if p["path"] == plugin_path), None)
        plugin = known or {
            "path": plugin_path,
            "major": int(match.group(1)),
            "mull": "unknown",
            "llvm": "unknown",
        }
        plugins = [plugin]
    if not plugins:
        raise SystemExit(
            "no Mull plugin found; install mull-ir-frontend-<LLVM major> next to "
            "mull-runner or pass --mull-plugin"
        )

    clang_value = args.clang or os.environ.get("MULL_CLANG")
    clangxx = None
    selected_plugin = None
    if clang_value:
        explicit = locate_program(clang_value)
        if not explicit:
            raise SystemExit(f"cannot find Clang compiler at {clang_value}")
        clangxx = normalize_cxx_compiler(explicit)
        major = compiler_major(clangxx)
        if major is None:
            raise SystemExit(f"cannot determine Clang version for {clangxx}")
        selected_plugin = next((p for p in plugins if p["major"] == major), None)
        if not selected_plugin:
            available = ", ".join(str(p["major"]) for p in plugins)
            raise SystemExit(
                f"Clang {major} has no matching Mull plugin (available LLVM majors: "
                f"{available})"
            )
    else:
        for plugin in sorted(plugins, key=lambda item: item["major"], reverse=True):
            for candidate in candidate_cxx_compilers(plugin["major"]):
                if compiler_major(candidate) != plugin["major"]:
                    continue
                clangxx = candidate
                selected_plugin = plugin
                break
            if clangxx:
                break
        if not clangxx:
            available = ", ".join(str(p["major"]) for p in plugins)
            raise SystemExit(
                "cannot find a Clang C++ compiler matching any installed Mull plugin "
                f"(LLVM majors: {available}); pass --clang"
            )

    clang_c = find_c_compiler(clangxx, selected_plugin["major"])
    help_proc = run_capture([runner, "--help"], timeout=60)
    help_output = help_proc.stdout
    return {
        "runner": runner,
        "runner_version": version_output,
        "plugin": selected_plugin,
        "clangxx": clangxx,
        "clang_c": clang_c,
        "supports_no_cache": "--no-cache" in help_output,
        "supports_include_not_covered": "--include-not-covered" in help_output,
    }


def configure_build(build_dir, toolchain, reconfigure):
    cache = build_dir / "CMakeCache.txt"
    flags = " ".join(
        [
            "-O0",
            "-g",
            "-grecord-command-line",
            f"-fpass-plugin={toolchain['plugin']['path']}",
        ]
    )
    if cache.exists() and not reconfigure:
        text = cache.read_text(errors="replace")
        compiler_line = next(
            (line for line in text.splitlines() if line.startswith("CMAKE_CXX_COMPILER")),
            "",
        )
        flags_line = next(
            (line for line in text.splitlines() if line.startswith("CMAKE_CXX_FLAGS:")),
            "",
        )
        if toolchain["clangxx"] not in compiler_line or toolchain["plugin"]["path"] not in flags_line:
            raise SystemExit(
                f"{build_dir} was configured with a different compiler or Mull plugin; "
                "use a different --build-dir or pass --reconfigure"
            )
        return
    cmake = shutil.which("cmake")
    if not cmake:
        raise SystemExit("cmake not found; cannot configure mutation build")
    build_dir.mkdir(parents=True, exist_ok=True)
    cmd = [
        cmake,
        "-S",
        str(ROOT),
        "-B",
        str(build_dir),
        "-DCMAKE_BUILD_TYPE=Debug",
        f"-DCMAKE_C_COMPILER={toolchain['clang_c']}",
        f"-DCMAKE_CXX_COMPILER={toolchain['clangxx']}",
        f"-DCMAKE_C_FLAGS={flags}",
        f"-DCMAKE_CXX_FLAGS={flags}",
        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
        "-DNEXUSFORCE_BUILD_TESTS=ON",
        "-DNEXUSFORCE_BUILD_DOCS=OFF",
        "-DNEXUSFORCE_BUILD_EXAMPLES=OFF",
        "-DNEXUSFORCE_BUILD_BENCHMARKS=OFF",
        "-DNEXUSFORCE_BUILD_FUZZERS=OFF",
        "-DNEXUSFORCE_CLANG_TIDY=OFF",
        "-DNEXUSFORCE_FORMAT=OFF",
    ]
    if shutil.which("ninja"):
        cmd[1:1] = ["-G", "Ninja"]
    eprint(f"[mutation] configuring {build_dir}")
    proc = subprocess.run(cmd)
    if proc.returncode != 0:
        raise SystemExit(f"cmake configure failed with exit code {proc.returncode}")
    compile_commands = build_dir / "compile_commands.json"
    if not compile_commands.exists():
        raise SystemExit(f"cmake did not generate {compile_commands}")


def build_tests(build_dir, jobs, config_path):
    cmake = shutil.which("cmake")
    if not cmake:
        raise SystemExit("cmake not found; cannot build mutation tests")
    eprint(f"[mutation] building NexusForceUnitTests in {build_dir}")
    # The Mull plugin reads the mutator selection from MULL_CONFIG while
    # compiling, so the build must see the boundary-only configuration.
    env = os.environ.copy()
    env["MULL_CONFIG"] = str(config_path)
    proc = subprocess.run(
        [
            cmake,
            "--build",
            str(build_dir),
            "--target",
            "NexusForceUnitTests",
            "--parallel",
            str(jobs),
        ],
        env=env,
    )
    if proc.returncode != 0:
        raise SystemExit(f"build failed with exit code {proc.returncode}")


def find_test_binary(build_dir):
    candidates = []
    for path in build_dir.rglob("NexusForceUnitTests*"):
        if any(part in ("CMakeFiles", "vcpkg_installed") for part in path.parts):
            continue
        if not path.is_file():
            continue
        if path.suffix in (".o", ".obj", ".a", ".lib", ".pdb", ".ilk", ".gcno", ".gcda", ".cmake"):
            continue
        name = path.name.lower()
        if name.endswith("nexusforceunittests") or name.endswith("nexusforceunittests.exe"):
            candidates.append(path)
    if not candidates:
        raise SystemExit(f"cannot find NexusForceUnitTests binary under {build_dir}")
    candidates.sort(key=lambda p: (0 if os.access(p, os.X_OK) else 1, len(str(p))))
    return candidates[0]


def build_runner_args(args):
    if args.tests_file:
        tests = []
        with open(args.tests_file) as f:
            for line in f:
                value = line.strip()
                if value and not value.startswith("#"):
                    tests.append(value)
        if not tests:
            raise SystemExit("no tests found in --tests-file")
        return [f"--gtest_filter={':'.join(tests)}"]
    if args.gtest_filter:
        return [f"--gtest_filter={args.gtest_filter}"]
    return []


def run_mull(args, report_dir, toolchain, config_path, binary, runner_args):
    report_path = report_dir / f"{args.report_name}.json"
    log_path = report_dir / "mull-runner.log"
    if report_path.exists():
        report_path.unlink()
    report_dir.mkdir(parents=True, exist_ok=True)
    cmd = [
        toolchain["runner"],
        "--allow-surviving",
        "--workers",
        str(args.workers),
        "--timeout",
        str(int(args.timeout * 1000)),
        "--reporters",
        "Elements",
        "--report-dir",
        str(report_dir),
        "--report-name",
        args.report_name,
    ]
    if not args.covered_only:
        if toolchain["supports_include_not_covered"]:
            cmd.append("--include-not-covered")
        else:
            eprint(
                "[mutation] this mull-runner lacks --include-not-covered; "
                "uncovered mutants will be omitted"
            )
    if toolchain["supports_no_cache"]:
        cmd.append("--no-cache")
    cmd.append(str(binary))
    cmd.extend(runner_args)
    env = os.environ.copy()
    env["MULL_CONFIG"] = str(config_path)
    eprint("[mutation] running mull-runner")
    with open(log_path, "w") as log:
        proc = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, env=env, cwd=ROOT)
    if proc.returncode != 0:
        try:
            tail = log_path.read_text(errors="replace").splitlines()[-40:]
        except OSError:
            tail = []
        raise SystemExit(
            f"mull-runner failed with exit code {proc.returncode}; see {log_path}\n"
            + "\n".join(tail)
        )
    if not report_path.exists():
        eprint(
            f"[mutation] mull-runner produced no {report_path}; "
            "no boundary mutants matched the selected modules"
        )
        return report_path, False
    return report_path, True


def load_equivalent_rules(path):
    if not path.exists():
        return 0, []
    if yaml is None:
        raise SystemExit("PyYAML is required to read the equivalent-mutant exclusion file")
    data = yaml.safe_load(path.read_text()) or {}
    version = int(data.get("version", 0)) if isinstance(data, dict) else 0
    raw_rules = data.get("equivalents", []) if isinstance(data, dict) else []
    if not isinstance(raw_rules, list):
        raise SystemExit(f"invalid equivalents file: {path} (expected a list under 'equivalents')")

    rules = []
    seen = set()
    for index, raw in enumerate(raw_rules):
        if not isinstance(raw, dict):
            raise SystemExit(f"invalid equivalent rule #{index + 1} in {path}: expected a mapping")
        try:
            rule = {
                "file": str(raw["file"]).replace("\\", "/"),
                "line": int(raw["line"]),
                "column": int(raw["column"]),
                "mutator": str(raw["mutator"]),
                "replacement": str(raw["replacement"]),
                "reason": str(raw.get("reason", "")).strip(),
            }
        except (KeyError, TypeError, ValueError) as error:
            raise SystemExit(f"invalid equivalent rule #{index + 1} in {path}: {error}") from error
        if not rule["reason"]:
            raise SystemExit(f"equivalent rule #{index + 1} in {path} has no reason")
        key = (rule["file"], rule["line"], rule["column"], rule["mutator"], rule["replacement"])
        if key in seen:
            raise SystemExit(f"duplicate equivalent rule in {path}: {key}")
        seen.add(key)
        rules.append(rule)
    return version, rules


def mutant_key(mutant):
    return (
        mutant["file"],
        int(mutant["line"]),
        int(mutant["column"]),
        mutant["mutator"],
        mutant["replacement"],
    )


def filter_equivalent_mutants(mutants, rules):
    rule_by_key = {
        (rule["file"], rule["line"], rule["column"], rule["mutator"], rule["replacement"]): rule
        for rule in rules
    }
    matched = set()
    kept = []
    excluded = []

    for mutant in mutants:
        key = mutant_key(mutant)
        rule = rule_by_key.get(key)
        if rule is None:
            kept.append(mutant)
            continue
        matched.add(key)
        entry = dict(mutant)
        entry["reason"] = rule["reason"]
        excluded.append(entry)

    unmatched = [
        rule for key, rule in rule_by_key.items()
        if key not in matched
    ]
    return kept, excluded, unmatched


def load_boundary_mutants(report_path, tree):
    data = json.loads(report_path.read_text())
    mutants = []
    for filepath, file_info in data.get("files", {}).items():
        for mutant in file_info.get("mutants", []):
            if mutant.get("mutatorName") not in BOUNDARY_MUTATORS:
                continue
            location = mutant.get("location", {})
            start = location.get("start", {})
            end = location.get("end", {})
            rel = relative_source_path(filepath)
            if rel is None:
                continue
            scope = scope_of_relative(rel)
            if scope is None:
                continue
            mutants.append(
                {
                    "file": rel,
                    "scope": scope,
                    "node": tree.node_for_file(rel),
                    "line": start.get("line"),
                    "column": start.get("column"),
                    "end_line": end.get("line"),
                    "end_column": end.get("column"),
                    "id": mutant.get("id", ""),
                    "mutator": mutant.get("mutatorName", ""),
                    "status": mutant.get("status", ""),
                    "replacement": mutant.get("replacement", ""),
                }
            )
    return mutants


def new_counts():
    return {"total": 0, **{status: 0 for status in KNOWN_STATUSES}, "Other": 0}


def add_status(counts, status):
    counts["total"] += 1
    if status in KNOWN_STATUSES:
        counts[status] += 1
    else:
        counts["Other"] += 1


def finalize_counts(counts):
    total = counts["total"]
    killed = sum(counts[status] for status in KILLED_STATUSES)
    survived = counts["Survived"]
    no_coverage = counts["NoCoverage"]
    covered = killed + survived
    return {
        "mutants": total,
        "killed": killed,
        "test_failure": counts["Killed"],
        "runtime_error": counts["RuntimeError"],
        "timeout": counts["Timeout"],
        "survived": survived,
        "no_coverage": no_coverage,
        "other": counts["Other"],
        "kill_pct": round(100.0 * killed / total, 2) if total else None,
        "kill_pct_covered": round(100.0 * killed / covered, 2) if covered else None,
    }


def build_include_patterns(tree, selection, scopes, all_modules):
    patterns = []
    if all_modules:
        for scope in scopes:
            base = r"src" if scope == "src" else r"include[\\/]NeForce"
            patterns.append(rf"(?:^|[\\/]){base}[\\/]")
    else:
        for path in selection.paths:
            effective = selection.effective_scopes(path)
            files = tree.files_for(path, effective)
            if tree.kind(path) == "leaf":
                for rel in files:
                    parts = rel.split("/")
                    patterns.append(
                        r"(?:^|[\\/])" + r"[\\/]".join(
                            re.escape(part) for part in parts
                        ) + "$"
                    )
            else:
                directories = sorted({
                    rel.rsplit("/", 1)[0]
                    for rel in files
                    if "/" in rel
                })
                for directory in directories:
                    parts = directory.split("/")
                    patterns.append(
                        r"(?:^|[\\/])" + r"[\\/]".join(
                            re.escape(part) for part in parts
                        ) + r"[\\/]"
                    )
    if not patterns:
        # A selected leaf with no source files must not turn into "all files".
        patterns.append(r"(?:^|[\\/])__no_selected_source_files__[\\/]")
    return list(dict.fromkeys(patterns))


def aggregate_node_mutants(mutants, tree):
    counts = {
        "src": defaultdict(new_counts),
        "include": defaultdict(new_counts),
    }
    files = {
        "src": defaultdict(set),
        "include": defaultdict(set),
    }
    for mutant in mutants:
        node = mutant.get("node")
        scope = mutant.get("scope")
        if not node or scope not in counts:
            continue
        for path in [node] + tree.ancestors(node):
            add_status(counts[scope][path], mutant["status"])
            files[scope][path].add(mutant["file"])
    result = {"src": {}, "include": {}}
    for scope in ("src", "include"):
        for path, counts_for_node in counts[scope].items():
            stats = finalize_counts(counts_for_node)
            stats["files"] = len(files[scope][path])
            stats["kind"] = tree.kind(path)
            result[scope][path] = stats
    return result


def select_mutants(mutants, selection):
    return [
        mutant for mutant in mutants
        if mutant.get("node") and selection.includes(
            mutant["node"], mutant["scope"]
        )
    ]


def build_file_rows(mutants):
    file_counts = defaultdict(new_counts)
    meta = {}
    for mutant in mutants:
        file_counts[mutant["file"]]
        add_status(file_counts[mutant["file"]], mutant["status"])
        meta[mutant["file"]] = (mutant["scope"], mutant["node"])
    rows = []
    for file in sorted(file_counts):
        scope, node = meta[file]
        row = {"file": file, "scope": scope, "node": node}
        row.update(finalize_counts(file_counts[file]))
        rows.append(row)
    return rows


def snapshot_mutants(mutants, scope=None):
    counts = new_counts()
    files = set()
    for mutant in mutants:
        if scope is not None and mutant.get("scope") != scope:
            continue
        add_status(counts, mutant["status"])
        files.add(mutant["file"])
    stats = finalize_counts(counts)
    stats["files"] = len(files)
    return stats


def node_kill_current(stats_by_scope, path, scopes):
    seen = False
    total = 0
    killed = 0
    for scope in scopes:
        stats = stats_by_scope.get(scope, {}).get(path)
        if stats is None:
            continue
        seen = True
        total += stats["mutants"]
        killed += stats["killed"]
    if not seen or not total:
        return None
    return 100.0 * killed / total


def build_comparisons(selection, tree, stats_by_scope, baseline):
    comparisons = {}
    for path in selection.paths:
        scopes = [
            scope for scope in ("src", "include")
            if scope in selection.effective_scopes(path)
        ]
        current = node_kill_current(stats_by_scope, path, scopes)
        comparison = compare_with_baseline(
            baseline, path, current, "mutation-lethality"
        )
        comparison["kind"] = tree.kind(path)
        comparison["scope"] = selection.effective_scope_label(path)
        comparisons[path] = comparison
    return comparisons


def comparison_rows(selection, comparisons):
    return [
        {"node": path, **comparisons[path]}
        for path in selection.paths
    ]


def print_boundary_stats(label, stats):
    kill_pct = (
        "N/A" if stats["kill_pct"] is None
        else f"{stats['kill_pct']:6.2f}%"
    )
    print(label)
    print(
        f"  boundary: {stats['killed']}/{stats['mutants']} killed {kill_pct}"
        f"  survived {stats['survived']}  no_coverage {stats['no_coverage']}"
        f"  timeout {stats['timeout']}  runtime_error {stats['runtime_error']}"
        + (f"  other {stats['other']}" if stats["other"] else "")
    )


def print_node(tree, selection, stats_by_scope, comparisons, path):
    print(f"{path} [{tree.kind(path)}]")
    print_baseline_comparison(comparisons[path], "mutation-lethality")
    shown = False
    for scope in ("src", "include"):
        if scope not in selection.effective_scopes(path):
            continue
        stats = stats_by_scope.get(scope, {}).get(path)
        if stats is None:
            continue
        shown = True
        kill_pct = (
            "N/A" if stats["kill_pct"] is None
            else f"{stats['kill_pct']:.2f}%"
        )
        print(
            f"  {scope}: boundary {stats['killed']}/{stats['mutants']} killed "
            f"{kill_pct}, survived {stats['survived']}, "
            f"no_coverage {stats['no_coverage']}, timeout {stats['timeout']}"
        )
    if not shown:
        print("  no mutation data")


def show_files(rows, tree, selection, path):
    scopes = selection.effective_scopes(path)
    files = set(tree.files_for(path, scopes))
    selected = [row for row in rows if row["file"] in files]
    selected.sort(
        key=lambda row: (
            row["kill_pct"] if row["kill_pct"] is not None else 100.0,
            row["file"],
        )
    )
    for row in selected:
        kill_pct = (
            "N/A" if row["kill_pct"] is None
            else f"{row['kill_pct']:.2f}%"
        )
        print(
            f"  {row['file']}: {row['killed']}/{row['mutants']} killed "
            f"({kill_pct}), survived {row['survived']}, "
            f"no_coverage {row['no_coverage']}"
        )


def write_reports(report_dir, rows, mutants, modules, totals, comparisons,
                  selection, toolchain, args, baseline, equivalent_exclusions,
                  equivalents_meta):
    report_dir.mkdir(parents=True, exist_ok=True)
    with open(report_dir / "files.csv", "w", newline="") as f:
        fieldnames = [
            "file", "scope", "node", "mutants", "killed", "test_failure",
            "runtime_error", "timeout", "survived", "no_coverage", "other",
            "kill_pct", "kill_pct_covered",
        ]
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        for row in rows:
            writer.writerow({name: row.get(name) for name in fieldnames})
    with open(report_dir / "mutants.csv", "w", newline="") as f:
        fieldnames = [
            "file", "scope", "node", "line", "column", "end_line",
            "end_column", "id", "mutator", "status", "replacement",
        ]
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        for mutant in sorted(
            mutants,
            key=lambda item: (
                item["file"], item["line"] or 0, item["column"] or 0
            ),
        ):
            writer.writerow({name: mutant.get(name) for name in fieldnames})
    with open(report_dir / "equivalent-exclusions.csv", "w", newline="") as f:
        fieldnames = [
            "file", "scope", "node", "line", "column", "end_line",
            "end_column", "id", "mutator", "status", "replacement", "reason",
        ]
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        for mutant in sorted(
            equivalent_exclusions,
            key=lambda item: (
                item["file"], item["line"] or 0, item["column"] or 0
            ),
        ):
            writer.writerow({name: mutant.get(name) for name in fieldnames})

    summary = {
        "source": "边界变异杀伤率（Mull cxx_boundary）",
        "generated_at": datetime.now().isoformat(timespec="seconds"),
        "metric": "mutation-lethality",
        "tool": {
            "runner": toolchain["runner"] if toolchain else None,
            "mull": toolchain["plugin"]["mull"] if toolchain else None,
            "plugin": toolchain["plugin"]["path"] if toolchain else None,
            "llvm": toolchain["plugin"]["llvm"] if toolchain else None,
            "clangxx": toolchain["clangxx"] if toolchain else None,
            "clang": toolchain["clang_c"] if toolchain else None,
        },
        "definition": {
            "mutator_group": MULL_BOUNDARY_GROUP,
            "mutators": sorted(BOUNDARY_MUTATORS),
            "killed_statuses": sorted(KILLED_STATUSES),
            "killed": "Killed + RuntimeError + Timeout",
            "kill_pct": "killed / boundary mutants after equivalent-mutant filtering * 100",
            "kill_pct_covered": "killed / (killed + survived) after equivalent-mutant filtering * 100",
            "no_coverage": "mutants not reached by the selected tests",
            "equivalent_filter": "mutants matching mutation-equivalents.yaml are excluded",
            "baseline_metric": "mutation-lethality",
            "baseline_compare": (
                "node kill_pct over its effective selected scopes vs the "
                "resolved baseline target"
            ),
            "leaf_module": "include component plus corresponding src (if any)",
        },
        "runtime": {
            "gtest_filter": args.gtest_filter or None,
            "tests_file": args.tests_file or None,
            "covered_only": args.covered_only,
            "timeout_seconds": args.timeout,
            "workers": args.workers,
            "report_only": args.report_only or bool(args.report_file),
            "scope": args.scope,
            "all_modules": args.all_modules,
        },
        "baseline": baseline_metadata(args, baseline, "mutation-lethality"),
        "equivalents": equivalents_meta,
        "total_src": totals["src"],
        "total_include": totals["include"],
        "modules_src": modules["src"],
        "modules_include": modules["include"],
        "overall": totals["overall"],
        "baseline_comparison": {
            "metric": "mutation-lethality",
            "scope": args.scope,
            "nodes": comparisons,
            "summary": comparison_summary(comparisons),
        },
    }
    with open(report_dir / "summary.json", "w") as f:
        json.dump(summary, f, indent=2, ensure_ascii=False)
    write_modules_csv(
        report_dir / "modules.csv",
        comparison_rows(selection, comparisons),
    )
    return summary


def main():
    parser = argparse.ArgumentParser(
        description="Measure boundary-mutation kill rates with Mull.",
        epilog=(
            "Examples:\n"
            "  python3 scripts/boundary_mutation.py core/string\n"
            "  python3 scripts/boundary_mutation.py core/string/regex\n"
            "  python3 scripts/boundary_mutation.py --all --report-only\n"
            "  python3 scripts/boundary_mutation.py --all --list\n"
            "  python3 scripts/boundary_mutation.py core/string/regex --report-only --no-equivalents\n"
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    add_selection_arguments(parser)
    add_baseline_arguments(parser)
    parser.add_argument("--build-dir", default=str(DEFAULT_BUILD_DIR))
    parser.add_argument("--report-dir", default=str(DEFAULT_REPORT_DIR))
    parser.add_argument("--report-name", default=DEFAULT_REPORT_NAME)
    parser.add_argument("--report-file", default="", help="parse this Elements JSON report and skip build/run")
    parser.add_argument("--report-only", action="store_true", help="parse the existing report; do not build/run Mull")
    parser.add_argument("--no-build", action="store_true", help="skip configure/build; still run Mull on an existing build")
    parser.add_argument("--reconfigure", action="store_true", help="re-run CMake configure even if the build exists")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4, help="parallel build jobs")
    parser.add_argument(
        "--workers",
        type=int,
        default=max(1, min(8, os.cpu_count() or 4)),
        help="parallel mutant runs for mull-runner (default: min(8, CPU count))",
    )
    parser.add_argument("--timeout", type=float, default=60.0, help="timeout per mutant test run in seconds")
    parser.add_argument("--tests-file", default="", help="file with one GTest name per line; overrides --gtest-filter")
    parser.add_argument("--gtest-filter", default="", help="GTest filter passed to NexusForceUnitTests")
    parser.add_argument("--covered-only", action="store_true", help="omit mutants not covered by the selected tests")
    parser.add_argument(
        "--equivalents",
        default="",
        help="equivalent-mutant exclusion YAML (default: mutation-equivalents.yaml)",
    )
    parser.add_argument(
        "--no-equivalents",
        action="store_true",
        help="disable equivalent-mutant filtering",
    )
    parser.add_argument("--min-kill-rate", type=float, default=None, help="fail if the overall kill rate is below this percentage")
    parser.add_argument("--files", action="store_true", help="show per-file mutation statistics")
    parser.add_argument("--mull-runner", default="", help="path to mull-runner (default: PATH or $MULL_RUNNER)")
    parser.add_argument("--mull-plugin", default="", help="path to mull-ir-frontend-<LLVM major> (default: discovered)")
    parser.add_argument("--clang", default="", help="Clang C++ compiler matching the Mull plugin (default: discovered)")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if args.workers < 1:
        parser.error("--workers must be positive")
    if args.timeout <= 0:
        parser.error("--timeout must be positive")
    if args.min_kill_rate is not None and not 0.0 <= args.min_kill_rate <= 100.0:
        parser.error("--min-kill-rate must be between 0 and 100")

    baseline = load_baseline_args(args)
    tree = ModuleTree(baseline)
    validate_baseline_tree(baseline, tree, "mutation")

    if args.list:
        print_module_list(tree, baseline)
        return 0

    module_args = list(args.module) + list(args.modules)
    if not module_args and not args.all_modules:
        parser.error("specify at least one module, or use --all")
    scopes = ["src", "include"] if args.scope == "both" else [args.scope]
    selection, warnings = build_selection(
        tree, module_args, args.all_modules, scopes
    )
    if baseline is not None and args.scope != "both":
        eprint(
            "[mutation] note: baseline leaf targets are hpp+src pairs; "
            f"--scope {args.scope} compares only that side"
        )
    for warning in warnings:
        eprint(f"[mutation] warning: {warning}")
    if not selection.paths:
        raise SystemExit("no modules selected for the requested scope")

    build_dir = resolve_path(args.build_dir, DEFAULT_BUILD_DIR)
    report_dir = resolve_path(args.report_dir, DEFAULT_REPORT_DIR)
    equivalents_path = None
    if not args.no_equivalents:
        configured_equivalents = args.equivalents or str(DEFAULT_EQUIVALENTS)
        equivalents_path = resolve_path(configured_equivalents, DEFAULT_EQUIVALENTS)
        if not equivalents_path.exists() and args.equivalents:
            raise SystemExit(f"equivalent-mutant exclusion file not found: {equivalents_path}")
    report_only = args.report_only or bool(args.report_file)
    toolchain = None
    if report_only:
        if args.report_file:
            report_path = resolve_path(
                args.report_file, report_dir / f"{args.report_name}.json"
            )
        else:
            report_path = report_dir / f"{args.report_name}.json"
        if not report_path.exists():
            raise SystemExit(f"mutation report not found: {report_path}")
    else:
        toolchain = detect_toolchain(args)
        compile_commands = build_dir / "compile_commands.json"
        if args.no_build and not compile_commands.exists():
            raise SystemExit(
                f"{compile_commands} not found; build an instrumented build first or drop --no-build"
            )
        if args.no_build:
            eprint(
                "[mutation] warning: --no-build assumes the existing build was "
                "compiled with Mull and the cxx_boundary mutator group"
            )
        if not args.no_build:
            configure_build(build_dir, toolchain, args.reconfigure)
            if not compile_commands.exists():
                raise SystemExit(f"missing compile database: {compile_commands}")
            build_config_path = build_dir / "mull-build.yml"
            write_mull_config(
                build_config_path,
                compile_commands,
                [],
                EXCLUDE_PATH_PATTERNS,
            )
            build_tests(build_dir, args.jobs, build_config_path)
        if not compile_commands.exists():
            raise SystemExit(f"missing compile database: {compile_commands}")

        include_patterns = build_include_patterns(
            tree, selection, scopes, args.all_modules
        )
        config_path = build_dir / "mull-run.yml"
        write_mull_config(
            config_path,
            compile_commands,
            include_patterns,
            EXCLUDE_PATH_PATTERNS,
        )
        binary = find_test_binary(build_dir)
        runner_args = build_runner_args(args)
        if not args.gtest_filter and not args.tests_file:
            eprint(
                "[mutation] warning: no --gtest-filter or --tests-file; every "
                "mutant will run the full unit test suite"
            )
        report_path, has_report = run_mull(
            args, report_dir, toolchain, config_path, binary, runner_args
        )
        if not has_report:
            report_path = report_dir / f"{args.report_name}.json"

    if report_path.exists():
        mutants = load_boundary_mutants(report_path, tree)
    else:
        mutants = []

    if equivalents_path is not None:
        equivalents_version, equivalent_rules = load_equivalent_rules(equivalents_path)
    else:
        equivalents_version, equivalent_rules = 0, []
    equivalent_exclusions = []
    unmatched_equivalents = []
    if equivalent_rules:
        mutants, equivalent_exclusions, unmatched_equivalents = filter_equivalent_mutants(
            mutants, equivalent_rules
        )
        if unmatched_equivalents:
            eprint(
                f"[mutation] warning: {len(unmatched_equivalents)} equivalent rules "
                f"matched no mutant in the report"
            )

    selected_mutants = select_mutants(mutants, selection)
    selected_exclusions = select_mutants(equivalent_exclusions, selection)
    if selected_exclusions:
        eprint(
            f"[mutation] excluded {len(selected_exclusions)} equivalent mutants "
            f"using {equivalents_path}"
        )
    stats_by_scope = aggregate_node_mutants(mutants, tree)
    comparisons = build_comparisons(
        selection, tree, stats_by_scope, baseline
    )
    rows = build_file_rows(selected_mutants)

    modules = {"src": {}, "include": {}}
    for path in selection.paths:
        kind = tree.kind(path)
        for scope in ("src", "include"):
            if scope not in selection.effective_scopes(path):
                continue
            stats = stats_by_scope.get(scope, {}).get(path)
            if stats is not None:
                entry = {"kind": kind, "files": stats.get("files", 0)}
                entry.update(
                    {key: value for key, value in stats.items()
                     if key not in ("kind", "files")}
                )
                modules[scope][path] = entry

    totals = {
        "src": snapshot_mutants(selected_mutants, "src"),
        "include": snapshot_mutants(selected_mutants, "include"),
        "overall": snapshot_mutants(selected_mutants),
    }
    equivalents_meta = {
        "path": str(equivalents_path) if equivalents_path is not None else None,
        "enabled": equivalents_path is not None,
        "version": equivalents_version,
        "rules": len(equivalent_rules),
        "matched_rules": len(equivalent_rules) - len(unmatched_equivalents),
        "unmatched_rules": [
            {
                "file": rule["file"],
                "line": rule["line"],
                "column": rule["column"],
                "mutator": rule["mutator"],
                "replacement": rule["replacement"],
            }
            for rule in unmatched_equivalents
        ],
        "excluded_mutants": len(selected_exclusions),
        "excluded_mutants_in_report": len(equivalent_exclusions),
    }
    summary = write_reports(
        report_dir, rows, selected_mutants, modules, totals, comparisons,
        selection, toolchain, args, baseline, selected_exclusions,
        equivalents_meta,
    )

    baseline_meta = summary["baseline"]
    print(
        f"[mutation] baseline: "
        f"{baseline_meta['path'] if baseline_meta['loaded'] else 'disabled'}"
        f" (mutation-lethality)"
    )
    for path in selection.paths:
        print_node(tree, selection, stats_by_scope, comparisons, path)
        if args.files:
            show_files(rows, tree, selection, path)

    if "src" in scopes:
        print_boundary_stats("src/(selected total)", totals["src"])
    if "include" in scopes:
        print_boundary_stats("include/(selected total)", totals["include"])
    overall = summary["overall"]
    print_boundary_stats("overall", overall)

    below = [
        path for path in selection.paths
        if comparisons[path].get("status") == "below"
    ]
    if args.fail_on_baseline and below:
        eprint(
            f"[mutation] FAILED: {len(below)} selected module(s) below baseline: "
            + ", ".join(below)
        )
        return 1
    if args.min_kill_rate is not None:
        if overall["kill_pct"] is None:
            eprint("[mutation] FAILED: no mutants to compute a kill rate")
            return 1
        if overall["kill_pct"] + 1e-9 < args.min_kill_rate:
            eprint(
                f"[mutation] FAILED: boundary kill rate {overall['kill_pct']:.2f}% "
                f"is below {args.min_kill_rate:.2f}%"
            )
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
