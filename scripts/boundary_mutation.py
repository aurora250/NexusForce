#!/usr/bin/env python3
"""Measure boundary-mutation kill rates with Mull.

The script builds NexusForceUnitTests with a Clang/Mull pass plugin, runs
mull-runner with only the cxx_boundary mutation group enabled, and aggregates
the reported mutants by module.  Module names match scripts/coverage.py so the
two reports can be compared directly.

Mull mutates LLVM IR at compile time, so the source tree is not modified.
The instrumented build is kept in a separate build directory.

Requirements:
  * mull-runner and the mull-ir-frontend-<LLVM major> plugin matching the
    Clang used to build the project (Mull 0.39 or newer is recommended).
  * A Clang toolchain matching the plugin version.

Output files in --report-dir:
  * mutation-report.json / mutation-report.html: raw Mull Elements report.
  * summary.json: per-module and per-scope boundary kill statistics.
  * files.csv: per-file statistics.
  * mutants.csv: every selected boundary mutant with its status.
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

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BUILD_DIR = ROOT / ".tmp" / "mutation-build"
DEFAULT_REPORT_DIR = ROOT / ".tmp" / "mutation" / "report"
DEFAULT_REPORT_NAME = "mutation-report"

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


def module_name(rel):
    parts = rel.split("/")
    if rel.startswith("src/"):
        if len(parts) >= 4 and parts[1] == "core":
            return "core/" + parts[2]
        if len(parts) >= 4 and parts[1] == "network":
            return "/".join(parts[1:3])
        return parts[1] if len(parts) > 1 else rel
    if len(parts) >= 4 and parts[1] == "NeForce":
        if parts[2] == "core" and len(parts) >= 5:
            return "core/" + parts[3]
        if parts[2] == "network" and len(parts) >= 5:
            return "/".join(parts[2:4])
        return parts[2]
    return "/".join(parts[1:2])


def collect_source_modules():
    modules = {"src": set(), "include": set()}
    for scope, base in (("src", ROOT / "src"), ("include", ROOT / "include" / "NeForce")):
        if not base.is_dir():
            continue
        for path in base.rglob("*"):
            if not path.is_file() or path.suffix.lower() not in SOURCE_SUFFIXES:
                continue
            rel = path.relative_to(ROOT).as_posix()
            modules[scope].add(module_name(rel))
    return modules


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


def module_path_pattern(scope, module):
    base = r"src" if scope == "src" else r"include[\\/]NeForce"
    module_regex = "".join(
        r"[\\/]" if char == "/" else re.escape(char) for char in module
    )
    pattern = rf"(?:^|[\\/]){base}[\\/]{module_regex}[\\/]"
    # core and network are the only modules for which module_name() stops at
    # one path component; nested directories belong to child modules.
    if "/" not in module and module in ("core", "network"):
        pattern += r"[^\\/]+$"
    return pattern


def build_include_patterns(specs, scopes, all_modules):
    patterns = []
    if all_modules:
        for scope in scopes:
            base = r"src" if scope == "src" else r"include[\\/]NeForce"
            patterns.append(rf"(?:^|[\\/]){base}[\\/]")
    else:
        for scope, module in specs:
            patterns.append(module_path_pattern(scope, module))
    # Preserve order while removing duplicates.
    return list(dict.fromkeys(patterns))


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


def load_boundary_mutants(report_path):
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
                    "module": module_name(rel),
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


def aggregate(mutants, scopes, specs, all_modules):
    file_counts = defaultdict(new_counts)
    module_counts = {"src": defaultdict(new_counts), "include": defaultdict(new_counts)}
    scope_counts = {"src": new_counts(), "include": new_counts()}
    selected = []
    wanted = set(specs)
    for mutant in mutants:
        if mutant["scope"] not in scopes:
            continue
        if not all_modules and (mutant["scope"], mutant["module"]) not in wanted:
            continue
        selected.append(mutant)
        key = (mutant["scope"], mutant["module"])
        add_status(file_counts[mutant["file"]], mutant["status"])
        add_status(module_counts[mutant["scope"]][mutant["module"]], mutant["status"])
        add_status(scope_counts[mutant["scope"]], mutant["status"])
    rows = []
    for rel, counts in sorted(file_counts.items()):
        row = {
            "file": rel,
            "scope": scope_of_relative(rel),
            "module": module_name(rel),
        }
        row.update(finalize_counts(counts))
        rows.append(row)
    modules = {
        scope: {name: finalize_counts(counts) for name, counts in sorted(values.items())}
        for scope, values in module_counts.items()
    }
    totals = {scope: finalize_counts(counts) for scope, counts in scope_counts.items()}
    return selected, rows, modules, totals


def print_stats(label, stats):
    kill_pct = "N/A" if stats["kill_pct"] is None else f"{stats['kill_pct']:6.2f}%"
    print(f"{label}")
    print(
        f"  boundary: {stats['killed']}/{stats['mutants']} killed {kill_pct}"
        f"  survived {stats['survived']}  no_coverage {stats['no_coverage']}"
        f"  timeout {stats['timeout']}  runtime_error {stats['runtime_error']}"
        + (f"  other {stats['other']}" if stats["other"] else "")
    )


def show_files(rows, scope, name):
    selected = [row for row in rows if row["scope"] == scope and row["module"] == name]
    selected.sort(key=lambda row: (row["kill_pct"] if row["kill_pct"] is not None else 100.0, row["file"]))
    for row in selected:
        kill_pct = "N/A" if row["kill_pct"] is None else f"{row['kill_pct']:.2f}%"
        print(
            f"  {row['file']}: {row['killed']}/{row['mutants']} killed ({kill_pct}), "
            f"survived {row['survived']}, no_coverage {row['no_coverage']}"
        )


def write_reports(report_dir, rows, mutants, modules, totals, toolchain, args):
    report_dir.mkdir(parents=True, exist_ok=True)
    with open(report_dir / "files.csv", "w", newline="") as f:
        fieldnames = [
            "file",
            "scope",
            "module",
            "mutants",
            "killed",
            "test_failure",
            "runtime_error",
            "timeout",
            "survived",
            "no_coverage",
            "other",
            "kill_pct",
            "kill_pct_covered",
        ]
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        for row in rows:
            writer.writerow({name: row.get(name) for name in fieldnames})
    with open(report_dir / "mutants.csv", "w", newline="") as f:
        fieldnames = [
            "file",
            "scope",
            "module",
            "line",
            "column",
            "end_line",
            "end_column",
            "id",
            "mutator",
            "status",
            "replacement",
        ]
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        for mutant in sorted(mutants, key=lambda item: (item["file"], item["line"] or 0, item["column"] or 0)):
            writer.writerow({name: mutant.get(name) for name in fieldnames})
    summary = {
        "source": "边界变异杀伤率（Mull cxx_boundary）",
        "generated_at": datetime.now().isoformat(timespec="seconds"),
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
            "kill_pct": "killed / boundary mutants * 100",
            "kill_pct_covered": "killed / (killed + survived) * 100",
            "no_coverage": "mutants not reached by the selected tests",
        },
        "runtime": {
            "gtest_filter": args.gtest_filter or None,
            "tests_file": args.tests_file or None,
            "covered_only": args.covered_only,
            "timeout_seconds": args.timeout,
            "workers": args.workers,
            "report_only": args.report_only or bool(args.report_file),
        },
        "total_src": totals["src"],
        "total_include": totals["include"],
        "modules_src": modules["src"],
        "modules_include": modules["include"],
    }
    # The "overall" block is built from finalized counters; recompute it from
    # the raw module totals so that statuses remain mutually exclusive.
    overall_counts = new_counts()
    for scope in ("src", "include"):
        overall_counts["total"] += totals[scope]["mutants"]
        overall_counts["Killed"] += totals[scope]["test_failure"]
        overall_counts["RuntimeError"] += totals[scope]["runtime_error"]
        overall_counts["Timeout"] += totals[scope]["timeout"]
        overall_counts["Survived"] += totals[scope]["survived"]
        overall_counts["NoCoverage"] += totals[scope]["no_coverage"]
        overall_counts["Other"] += totals[scope]["other"]
    summary["overall"] = finalize_counts(overall_counts)
    with open(report_dir / "summary.json", "w") as f:
        json.dump(summary, f, indent=2, ensure_ascii=False)
    return summary


def parse_specs(module_args, scopes):
    specs = []
    seen = set()
    for raw in module_args:
        name = raw
        scope_override = None
        if raw.startswith("src/"):
            name = raw[4:]
            scope_override = "src"
        elif raw.startswith("include/"):
            name = raw[8:]
            scope_override = "include"
        for scope in scopes:
            if scope_override and scope != scope_override:
                continue
            key = (scope, name)
            if key not in seen:
                seen.add(key)
                specs.append(key)
    return specs


def main():
    parser = argparse.ArgumentParser(
        description="Measure boundary-mutation kill rates with Mull.",
        epilog=(
            "Examples:\n"
            "  python3 scripts/boundary_mutation.py core/string\n"
            "  python3 scripts/boundary_mutation.py network/http --scope src\n"
            "  python3 scripts/boundary_mutation.py --all --gtest-filter='Regex*'\n"
            "  python3 scripts/boundary_mutation.py core/string --report-only\n"
            "  python3 scripts/boundary_mutation.py --all --list\n"
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("modules", nargs="*", help="module names, e.g. core, network/http, logging")
    parser.add_argument("--module", action="append", default=[], help="module name (repeatable)")
    parser.add_argument("--all", action="store_true", dest="all_modules", help="include all modules")
    parser.add_argument("--scope", choices=["src", "include", "both"], default="both")
    parser.add_argument("--list", action="store_true", help="list modules found under src and include and exit")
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

    known_modules = collect_source_modules()
    if args.list:
        for scope in ("src", "include"):
            print(f"{scope}:")
            for name in sorted(known_modules[scope]):
                print(f"  {name}")
        return 0

    module_args = list(args.module) + list(args.modules)
    if not module_args and not args.all_modules:
        parser.error("specify at least one module, or use --all")
    scopes = ["src", "include"] if args.scope == "both" else [args.scope]
    specs = parse_specs(module_args, scopes)
    if not args.all_modules:
        if not specs:
            raise SystemExit("no modules selected for the requested scope")
        unknown_specs = [
            spec for spec in specs if spec[1] not in known_modules[spec[0]]
        ]
        for scope, name in unknown_specs:
            eprint(f"[mutation] warning: {scope}/{name} is not a known source module")

    build_dir = resolve_path(args.build_dir, DEFAULT_BUILD_DIR)
    report_dir = resolve_path(args.report_dir, DEFAULT_REPORT_DIR)
    report_only = args.report_only or bool(args.report_file)
    toolchain = None
    if report_only:
        if args.report_file:
            report_path = resolve_path(args.report_file, report_dir / f"{args.report_name}.json")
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
            # Keep the build configuration independent of the selected modules:
            # the plugin uses it at compile time, while module filters are only
            # applied by mull-runner.  This lets module selection change without
            # recompiling the project.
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

        include_patterns = build_include_patterns(specs, scopes, args.all_modules)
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
            # Still emit empty reports so callers can consistently inspect
            # summary.json and files.csv.
            report_path = report_dir / f"{args.report_name}.json"

    if report_path.exists():
        mutants = load_boundary_mutants(report_path)
    else:
        mutants = []
    selected, rows, modules, totals = aggregate(
        mutants, scopes, specs, args.all_modules
    )
    summary = write_reports(
        report_dir, rows, selected, modules, totals, toolchain, args
    )

    if args.all_modules:
        for scope in scopes:
            for name, stats in modules[scope].items():
                print_stats(f"{scope}/{name}", stats)
                if args.files:
                    show_files(rows, scope, name)
    else:
        for scope, name in specs:
            stats = modules[scope].get(name)
            if stats is None:
                eprint(f"[mutation] no boundary mutants for {scope}/{name}")
                continue
            print_stats(f"{scope}/{name}", stats)
            if args.files:
                show_files(rows, scope, name)

    for scope in scopes:
        if args.all_modules or modules[scope]:
            print_stats(f"{scope}/(selected total)", totals[scope])
    overall = summary["overall"]
    if overall["mutants"] == 0:
        eprint("[mutation] no boundary mutants found for the selected modules")
    else:
        print_stats("overall", overall)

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
