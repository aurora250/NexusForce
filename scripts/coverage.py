#!/usr/bin/env python3
"""Measure GCC gcov line and branch coverage for selected project modules.

Uses the same module tree and baseline target resolution as
scripts/boundary_mutation.py.  Leaf modules combine the include hpp component
with its corresponding src (when present).  The script can configure/build a
coverage build, run the unit-test target in resilient chunks and aggregate the
gcov data by module.  Baseline targets are read from baseline.yaml and output
as target/current/status comparisons in summary.json and modules.csv.  Gcov
branches flagged as throw edges are excluded from branch coverage because they
represent implicit exception/unwind paths rather than explicit decisions.
Compiler-generated coroutine cleanup branch groups at a function closing brace
are also excluded, since they are not explicit decisions in the source.
"""

import argparse
import csv
import fnmatch
import json
import os
import shutil
import signal
import subprocess
import sys
import xml.etree.ElementTree as ET
from collections import defaultdict
from datetime import datetime
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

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
DEFAULT_BUILD_DIR = ROOT / ".tmp" / "coverage-build"
DEFAULT_REPORT_DIR = ROOT / ".tmp" / "coverage" / "report"


def eprint(*args, **kwargs):
    print(*args, file=sys.stderr, **kwargs)


def resolve_path(value, default):
    if not value:
        return default
    path = Path(value)
    return path if path.is_absolute() else (ROOT / path)


def configure_if_needed(build_dir, jobs):
    if (build_dir / "CMakeCache.txt").exists():
        return
    cmake = shutil.which("cmake")
    if not cmake:
        raise SystemExit("cmake not found; cannot configure coverage build")
    build_dir.mkdir(parents=True, exist_ok=True)
    cmd = [
        cmake,
        "-S",
        str(ROOT),
        "-B",
        str(build_dir),
        "-DCMAKE_BUILD_TYPE=Debug",
        "-DCMAKE_CXX_FLAGS=--coverage -fprofile-arcs -ftest-coverage -Wno-changes-meaning",
        "-DCMAKE_BUILD_EXPORT_COMPILE_COMMANDS=ON",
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
    eprint(f"[coverage] configuring {build_dir}")
    proc = subprocess.run(cmd)
    if proc.returncode != 0:
        raise SystemExit(f"cmake configure failed with exit code {proc.returncode}")


def build_tests(build_dir, jobs):
    cmake = shutil.which("cmake")
    if not cmake:
        raise SystemExit("cmake not found; cannot build coverage tests")
    eprint(f"[coverage] building NexusForceUnitTests in {build_dir}")
    proc = subprocess.run(
        [cmake, "--build", str(build_dir), "--target", "NexusForceUnitTests", "--parallel", str(jobs)]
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


def clean_gcda(build_dir):
    removed = 0
    for path in build_dir.rglob("*.gcda"):
        if "vcpkg_installed" in path.parts:
            continue
        try:
            path.unlink()
            removed += 1
        except OSError:
            pass
    eprint(f"[coverage] removed {removed} old .gcda files")


def list_tests(binary):
    proc = subprocess.run(
        [str(binary), "--gtest_list_tests"],
        stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL,
        text=True,
    )
    if proc.returncode != 0:
        raise SystemExit("failed to list unit tests")
    tests = []
    suite = None
    for line in proc.stdout.splitlines():
        code = line.split("#", 1)[0]
        if not code.strip():
            continue
        if not line.startswith("  "):
            suite = code.strip().rstrip(".")
            continue
        name = code.strip()
        if suite and name:
            tests.append(f"{suite}.{name}")
    return tests


def filter_tests(tests, expression):
    if not expression:
        return tests
    if "-" in expression:
        positive, negative = expression.split("-", 1)
    else:
        positive, negative = expression, ""
    positives = [p for p in positive.split(":") if p] or ["*"]
    negatives = [p for p in negative.split(":") if p]

    def matches(name, pattern):
        return fnmatch.fnmatchcase(name, pattern)

    return [
        name
        for name in tests
        if any(matches(name, p) for p in positives) and not any(matches(name, n) for n in negatives)
    ]


def run_chunk(binary, tests, xml_path, log_path, timeout_s):
    filt = ":".join(tests)
    cmd = [str(binary), f"--gtest_filter={filt}", f"--gtest_output=xml:{xml_path}"]
    with open(log_path, "w") as log:
        proc = subprocess.Popen(cmd, stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
        try:
            rc = proc.wait(timeout=timeout_s)
        except subprocess.TimeoutExpired:
            try:
                os.killpg(proc.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            proc.wait()
            return "timeout"
    if rc == 0:
        return "passed"
    if rc < 0 or rc > 128:
        return "crashed"
    if os.path.exists(xml_path):
        try:
            root = ET.parse(xml_path).getroot()
            failures = sum(int(suite.attrib.get("failures", 0)) for suite in root.iter("testsuite"))
            return "failed" if failures else "passed"
        except ET.ParseError:
            pass
    return "crashed"


def run_tests(binary, report_dir, chunk_size, timeout_s, tests_file, gtest_filter):
    tests = list_tests(binary)
    if tests_file:
        wanted = []
        with open(tests_file) as f:
            for line in f:
                value = line.strip()
                if value and not value.startswith("#"):
                    wanted.append(value)
        selected = wanted
    else:
        selected = filter_tests(tests, gtest_filter)
    if not selected:
        raise SystemExit("no unit tests selected")
    eprint(f"[coverage] running {len(selected)} selected tests (of {len(tests)})")

    xml_dir = report_dir / "test_xml"
    log_dir = report_dir / "test_logs"
    for directory in (xml_dir, log_dir):
        if directory.exists():
            shutil.rmtree(directory)
        directory.mkdir(parents=True, exist_ok=True)

    results = {
        "selected": len(selected),
        "passed": 0,
        "failed": [],
        "skipped": [],
        "crash_or_timeout": [],
        "chunks": [],
    }
    counter = 0

    def record_xml(path):
        try:
            root = ET.parse(path).getroot()
        except ET.ParseError:
            return
        for suite in root.iter("testsuite"):
            for case in suite.iter("testcase"):
                full_name = case.attrib.get("classname", "") + "." + case.attrib.get("name", "")
                if case.find("failure") is not None or case.find("error") is not None:
                    results["failed"].append(full_name)
                elif case.find("skipped") is not None:
                    results["skipped"].append(full_name)
                else:
                    results["passed"] += 1

    def process(batch, depth=0):
        nonlocal counter
        if not batch:
            return
        counter += 1
        cid = f"chunk_{counter:04d}"
        xml_path = xml_dir / f"{cid}.xml"
        log_path = log_dir / f"{cid}.log"
        if xml_path.exists():
            xml_path.unlink()
        status = run_chunk(binary, batch, xml_path, log_path, timeout_s)
        if status in ("passed", "failed"):
            record_xml(xml_path)
            results["chunks"].append({"id": cid, "count": len(batch), "status": status})
            print(f"[coverage] {cid} {status} ({len(batch)} tests)", file=sys.stderr, flush=True)
            return
        results["chunks"].append({"id": cid, "count": len(batch), "status": status})
        print(f"[coverage] {cid} {status}; splitting {len(batch)} tests", file=sys.stderr, flush=True)
        if len(batch) == 1:
            item = {"test": batch[0], "status": status}
            results["crash_or_timeout"].append(item)
            return
        mid = len(batch) // 2
        process(batch[:mid], depth + 1)
        process(batch[mid:], depth + 1)

    for index in range(0, len(selected), chunk_size):
        process(selected[index:index + chunk_size], 0)
        (report_dir / "test_results.json").write_text(json.dumps(results, indent=2))

    (report_dir / "test_results.json").write_text(json.dumps(results, indent=2))
    eprint(
        f"[coverage] tests: passed={results['passed']} failed={len(results['failed'])} "
        f"skipped={len(results['skipped'])} isolated_crash_or_timeout={len(results['crash_or_timeout'])}"
    )
    return results


def collect_coverage(build_dir, report_dir, jobs, tree):
    gcov = shutil.which("gcov")
    if not gcov:
        raise SystemExit("gcov not found; GCC --coverage build is required")
    gcno_files = []
    for dirpath, dirnames, filenames in os.walk(build_dir):
        dirnames[:] = [d for d in dirnames if d not in ("vcpkg_installed", ".git")]
        for filename in filenames:
            if filename.endswith(".gcno"):
                gcno_files.append(os.path.join(dirpath, filename))
    gcno_files.sort()
    if not gcno_files:
        raise SystemExit(f"no .gcno files found under {build_dir}; build the coverage target first")
    gcda_files = [p for p in build_dir.rglob("*.gcda") if "vcpkg_installed" not in p.parts]
    if not gcda_files:
        raise SystemExit(f"no .gcda files found under {build_dir}; run the tests without --collect-only first")

    root_str = str(ROOT.resolve())
    eprint(f"[coverage] collecting gcov data from {len(gcno_files)} objects")

    def run_gcov_chunk(files):
        proc = subprocess.run(
            [gcov, "-j", "-b", "-t", *files],
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            cwd=root_str,
        )
        docs = []
        for line in proc.stdout.splitlines():
            line = line.strip()
            if not line.startswith("{"):
                continue
            try:
                docs.append(json.loads(line))
            except json.JSONDecodeError:
                pass
        return docs

    docs = []
    chunks = [gcno_files[i:i + 20] for i in range(0, len(gcno_files), 20)]
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for chunk_docs in pool.map(run_gcov_chunk, chunks):
            docs.extend(chunk_docs)
    if not docs:
        raise SystemExit("gcov produced no JSON data")

    file_lines = defaultdict(dict)
    source_line_cache = {}
    prefix = root_str + os.sep

    def source_line(rel, lineno):
        key = (rel, lineno)
        if key not in source_line_cache:
            try:
                with open(os.path.join(root_str, rel), "r", encoding="utf-8", errors="replace") as handle:
                    lines = handle.readlines()
                source_line_cache[key] = lines[lineno - 1].strip() if 0 < lineno <= len(lines) else ""
            except OSError:
                source_line_cache[key] = ""
        return source_line_cache[key]
    for doc in docs:
        for fentry in doc.get("files", []):
            raw_path = fentry.get("file", "")
            if not raw_path:
                continue
            normalized = os.path.normpath(raw_path)
            if not normalized.startswith(prefix):
                continue
            rel = os.path.relpath(normalized, root_str).replace("\\", "/")
            if not (rel.startswith("src/") or rel.startswith("include/")):
                continue
            for lentry in fentry.get("lines", []):
                lineno = lentry.get("line_number")
                if lineno is None:
                    continue
                count = lentry.get("count", 0) or 0
                branches = lentry.get("branches") or []
                slot = file_lines[rel].setdefault(
                    lineno,
                    {
                        "covered": False,
                        "branch_taken": set(),
                        "branch_slots": 0,
                        "branch_throw": [],
                        "coroutine_cleanup": False,
                    },
                )
                if count > 0:
                    slot["covered"] = True
                if len(branches) > slot["branch_slots"]:
                    slot["branch_slots"] = len(branches)
                    slot["branch_throw"] = [bool(branch.get("throw", False)) for branch in branches]
                if len(branches) >= 7 and sum(1 for branch in branches if not branch.get("throw", False)) >= 6:
                    if source_line(rel, lineno) == "}":
                        slot["coroutine_cleanup"] = True
                for index, branch in enumerate(branches):
                    if (branch.get("count", 0) or 0) > 0:
                        slot["branch_taken"].add(index)

    rows = []
    uncovered_map = {}
    for rel, lines in sorted(file_lines.items()):
        total_lines = len(lines)
        covered_lines = sum(1 for value in lines.values() if value["covered"])
        total_branches = 0
        taken_branches = 0
        partial_branches = []

        for lineno, value in sorted(lines.items()):
            if value.get("coroutine_cleanup"):
                continue
            throw_flags = value["branch_throw"]
            nonthrow_slots = [
                index
                for index in range(value["branch_slots"])
                if index >= len(throw_flags) or not throw_flags[index]
            ]
            nonthrow_taken = sum(1 for index in nonthrow_slots if index in value["branch_taken"])
            total_branches += len(nonthrow_slots)
            taken_branches += nonthrow_taken

            if nonthrow_slots and nonthrow_taken < len(nonthrow_slots):
                partial_branches.append(
                    {"line": lineno, "taken": nonthrow_taken, "total": len(nonthrow_slots)}
                )

        line_pct = (100.0 * covered_lines / total_lines) if total_lines else 0.0
        branch_pct = (100.0 * taken_branches / total_branches) if total_branches else 100.0
        scope = "src" if rel.startswith("src/") else "include"
        rows.append(
            {
                "file": rel,
                "scope": scope,
                "node": tree.node_for_file(rel),
                "lines_total": total_lines,
                "lines_covered": covered_lines,
                "line_pct": round(line_pct, 2),
                "branches_total": total_branches,
                "branches_taken": taken_branches,
                "branch_pct": round(branch_pct, 2),
            }
        )
        uncovered_lines = sorted(lineno for lineno, value in lines.items() if not value["covered"])
        if uncovered_lines or partial_branches:
            uncovered_map[rel] = {
                "uncovered_lines": uncovered_lines,
                "partial_branches": partial_branches,
            }

    report_dir.mkdir(parents=True, exist_ok=True)
    with open(report_dir / "uncovered.json", "w") as f:
        json.dump(uncovered_map, f, separators=(",", ":"))

    return rows


def coverage_counts():
    return {
        "files": 0,
        "lines_total": 0,
        "lines_covered": 0,
        "branches_total": 0,
        "branches_taken": 0,
    }


def finalize_coverage_counts(counts):
    result = dict(counts)
    result["line_pct"] = (
        round(100.0 * result["lines_covered"] / result["lines_total"], 2)
        if result["lines_total"]
        else 0.0
    )
    result["branch_pct"] = (
        round(100.0 * result["branches_taken"] / result["branches_total"], 2)
        if result["branches_total"]
        else 100.0
    )
    return result


def aggregate_coverage(rows, tree):
    raw = {
        "src": defaultdict(coverage_counts),
        "include": defaultdict(coverage_counts),
    }
    for row in rows:
        node = row.get("node")
        scope = row.get("scope")
        if not node or scope not in raw:
            continue
        for path in [node] + tree.ancestors(node):
            slot = raw[scope][path]
            slot["files"] += 1
            slot["lines_total"] += row["lines_total"]
            slot["lines_covered"] += row["lines_covered"]
            slot["branches_total"] += row["branches_total"]
            slot["branches_taken"] += row["branches_taken"]
    return {
        scope: {
            path: finalize_coverage_counts(counts)
            for path, counts in modules.items()
        }
        for scope, modules in raw.items()
    }


def coverage_total(rows, scope=None):
    counts = coverage_counts()
    for row in rows:
        if scope is not None and row.get("scope") != scope:
            continue
        counts["files"] += 1
        counts["lines_total"] += row["lines_total"]
        counts["lines_covered"] += row["lines_covered"]
        counts["branches_total"] += row["branches_total"]
        counts["branches_taken"] += row["branches_taken"]
    return finalize_coverage_counts(counts)


def coverage_branch_current(stats_by_scope, path, scopes):
    seen = False
    taken = 0
    total = 0
    for scope in scopes:
        stats = stats_by_scope.get(scope, {}).get(path)
        if stats is None:
            continue
        seen = True
        taken += stats["branches_taken"]
        total += stats["branches_total"]
    if not seen:
        return None
    return (100.0 * taken / total) if total else 100.0


def build_comparisons(selection, tree, stats_by_scope, baseline):
    comparisons = {}
    for path in selection.paths:
        scopes = [
            scope for scope in ("src", "include")
            if scope in selection.effective_scopes(path)
        ]
        current = coverage_branch_current(stats_by_scope, path, scopes)
        comparison = compare_with_baseline(
            baseline, path, current, "branch-coverage"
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


def write_files_csv(report_dir, rows):
    fieldnames = [
        "file", "scope", "node", "lines_total", "lines_covered",
        "line_pct", "branches_total", "branches_taken", "branch_pct",
    ]
    with open(report_dir / "files.csv", "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        for row in rows:
            writer.writerow({name: row.get(name) for name in fieldnames})


def print_coverage_total(label, stats):
    print(label)
    print(
        f"  lines   : {stats.get('lines_covered', 0)}/{stats.get('lines_total', 0)} "
        f"{stats.get('line_pct', 0.0):6.2f}%"
    )
    print(
        f"  branches: {stats.get('branches_taken', 0)}/{stats.get('branches_total', 0)} "
        f"{stats.get('branch_pct', 0.0):6.2f}%"
    )


def print_node(tree, selection, stats_by_scope, comparisons, path):
    print(f"{path} [{tree.kind(path)}]")
    print_baseline_comparison(comparisons[path], "branch-coverage")
    shown = False
    for scope in ("src", "include"):
        if scope not in selection.effective_scopes(path):
            continue
        stats = stats_by_scope.get(scope, {}).get(path)
        if stats is None:
            continue
        shown = True
        print(
            f"  {scope}: lines {stats['lines_covered']}/{stats['lines_total']} "
            f"({stats['line_pct']:.2f}%), branches "
            f"{stats['branches_taken']}/{stats['branches_total']} "
            f"({stats['branch_pct']:.2f}%)"
        )
    if not shown:
        print("  no coverage data")


def show_files(rows, tree, selection, path):
    scopes = selection.effective_scopes(path)
    files = set(tree.files_for(path, scopes))
    selected = [row for row in rows if row["file"] in files]
    selected.sort(
        key=lambda row: (row["line_pct"], row["branch_pct"], row["file"])
    )
    for row in selected:
        print(
            f"  {row['file']}: lines {row['lines_covered']}/{row['lines_total']} "
            f"({row['line_pct']:.2f}%), branches "
            f"{row['branches_taken']}/{row['branches_total']} "
            f"({row['branch_pct']:.2f}%)"
        )


def main():
    parser = argparse.ArgumentParser(
        description="Measure line and branch coverage for selected project modules.",
        epilog=(
            "Examples:\n"
            "  python3 scripts/coverage.py core\n"
            "  python3 scripts/coverage.py core/string/regex --scope both\n"
            "  python3 scripts/coverage.py --all --report-only\n"
            "  python3 scripts/coverage.py --all --list\n"
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    add_selection_arguments(parser)
    add_baseline_arguments(parser)
    parser.add_argument("--collect-only", "--report-only", action="store_true", dest="collect_only",
                        help="reuse existing .gcda; do not build/run tests")
    parser.add_argument("--no-build", action="store_true", help="skip configure/build; still run tests")
    parser.add_argument("--build-dir", default=str(DEFAULT_BUILD_DIR))
    parser.add_argument("--report-dir", default=str(DEFAULT_REPORT_DIR))
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    parser.add_argument("--chunk-size", type=int, default=150)
    parser.add_argument("--timeout", type=float, default=60.0)
    parser.add_argument("--tests-file", default="")
    parser.add_argument("--gtest-filter", default="")
    parser.add_argument("--keep-gcda", action="store_true", help="keep existing .gcda before running tests")
    parser.add_argument("--files", action="store_true", help="show per-file coverage for selected modules")
    args = parser.parse_args()

    baseline = load_baseline_args(args)
    tree = ModuleTree(baseline)
    validate_baseline_tree(baseline, tree, "coverage")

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
            "[coverage] note: baseline leaf targets are hpp+src pairs; "
            f"--scope {args.scope} compares only that side"
        )
    for warning in warnings:
        eprint(f"[coverage] warning: {warning}")
    if not selection.paths:
        raise SystemExit("no matching coverage data for selected modules")

    build_dir = resolve_path(args.build_dir, DEFAULT_BUILD_DIR)
    report_dir = resolve_path(args.report_dir, DEFAULT_REPORT_DIR)
    if not args.collect_only:
        if not args.no_build:
            configure_if_needed(build_dir, args.jobs)
            build_tests(build_dir, args.jobs)
        binary = find_test_binary(build_dir)
        if not args.keep_gcda:
            clean_gcda(build_dir)
        run_tests(
            binary,
            report_dir,
            args.chunk_size,
            args.timeout,
            args.tests_file,
            args.gtest_filter,
        )
    rows = collect_coverage(build_dir, report_dir, args.jobs, tree)

    selected_rows = [
        row for row in rows
        if row.get("node") and selection.includes(row["node"], row["scope"])
    ]
    stats_by_scope = aggregate_coverage(rows, tree)
    comparisons = build_comparisons(
        selection, tree, stats_by_scope, baseline
    )

    modules = {"src": {}, "include": {}}
    for path in selection.paths:
        kind = tree.kind(path)
        for scope in ("src", "include"):
            if scope not in selection.effective_scopes(path):
                continue
            stats = stats_by_scope.get(scope, {}).get(path)
            if stats is not None:
                modules[scope][path] = {"kind": kind, **stats}

    total_src = coverage_total(selected_rows, "src")
    total_include = coverage_total(selected_rows, "include")
    overall = coverage_total(selected_rows)
    baseline_meta = baseline_metadata(args, baseline, "branch-coverage")
    summary = {
        "source": "覆盖率（行/分支，gcov）",
        "generated_at": datetime.now().isoformat(timespec="seconds"),
        "metric": "branch-coverage",
        "tool": {"gcov": shutil.which("gcov")},
        "definition": {
            "line_pct": "lines_covered / lines_total * 100",
            "branch_pct": "non-throw branches_taken / non-throw branches_total * 100",
            "branch_filter": "exclude gcov throw branches and compiler-generated coroutine cleanup branches at a closing brace",
            "baseline_metric": "branch-coverage",
            "baseline_compare": (
                "node branch_pct over its effective selected scopes vs the "
                "resolved baseline target"
            ),
            "leaf_module": "include component plus corresponding src (if any)",
        },
        "runtime": {
            "gtest_filter": args.gtest_filter or None,
            "tests_file": args.tests_file or None,
            "collect_only": bool(args.collect_only),
            "scope": args.scope,
            "all_modules": args.all_modules,
            "jobs": args.jobs,
            "chunk_size": args.chunk_size,
            "timeout_seconds": args.timeout,
        },
        "baseline": baseline_meta,
        "total_src": total_src,
        "total_include": total_include,
        "modules_src": modules["src"],
        "modules_include": modules["include"],
        "overall": overall,
        "baseline_comparison": {
            "metric": "branch-coverage",
            "scope": args.scope,
            "nodes": comparisons,
            "summary": comparison_summary(comparisons),
        },
    }
    report_dir.mkdir(parents=True, exist_ok=True)
    with open(report_dir / "summary.json", "w") as f:
        json.dump(summary, f, indent=2, ensure_ascii=False)
    write_files_csv(report_dir, selected_rows)
    write_modules_csv(
        report_dir / "modules.csv",
        comparison_rows(selection, comparisons),
    )

    print(
        f"[coverage] baseline: "
        f"{baseline_meta['path'] if baseline_meta['loaded'] else 'disabled'}"
        f" (branch-coverage)"
    )
    for path in selection.paths:
        print_node(tree, selection, stats_by_scope, comparisons, path)
        if args.files:
            show_files(selected_rows, tree, selection, path)

    if "src" in scopes:
        print_coverage_total("src/(selected total)", total_src)
    if "include" in scopes:
        print_coverage_total("include/(selected total)", total_include)
    print_coverage_total("overall", overall)

    below = [
        path for path in selection.paths
        if comparisons[path].get("status") == "below"
    ]
    if args.fail_on_baseline and below:
        eprint(
            f"[coverage] FAILED: {len(below)} selected module(s) below baseline: "
            + ", ".join(below)
        )
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
