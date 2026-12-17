#!/usr/bin/env python3
"""Measure GCC gcov line and branch coverage for selected project modules.

The script is self-contained: it can configure/build a coverage build, run the
unit-test target in resilient chunks, collect gcov JSON data and aggregate it by
module.  A baseline file (scripts/coverage_baseline.json) is used by --check to
enforce the per-module baselines documented in CLAUDE.md.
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
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BASELINE_PATH = ROOT / "scripts" / "coverage_baseline.json"
DEFAULT_BUILD_DIR = ROOT / ".tmp" / "coverage-build"
DEFAULT_REPORT_DIR = ROOT / ".tmp" / "coverage" / "report"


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


def collect_coverage(build_dir, report_dir, jobs):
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
    prefix = root_str + os.sep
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
                    lineno, {"covered": False, "branch_taken": set(), "branch_slots": 0}
                )
                if count > 0:
                    slot["covered"] = True
                if len(branches) > slot["branch_slots"]:
                    slot["branch_slots"] = len(branches)
                for index, branch in enumerate(branches):
                    if (branch.get("count", 0) or 0) > 0:
                        slot["branch_taken"].add(index)

    rows = []
    uncovered_map = {}
    for rel, lines in sorted(file_lines.items()):
        total_lines = len(lines)
        covered_lines = sum(1 for value in lines.values() if value["covered"])
        total_branches = sum(value["branch_slots"] for value in lines.values())
        taken_branches = sum(
            min(len(value["branch_taken"]), value["branch_slots"]) for value in lines.values()
        )
        line_pct = (100.0 * covered_lines / total_lines) if total_lines else 0.0
        branch_pct = (100.0 * taken_branches / total_branches) if total_branches else 0.0
        kind = "src" if rel.startswith("src/") else "include"
        rows.append(
            {
                "file": rel,
                "kind": kind,
                "lines_total": total_lines,
                "lines_covered": covered_lines,
                "line_pct": round(line_pct, 2),
                "branches_total": total_branches,
                "branches_taken": taken_branches,
                "branch_pct": round(branch_pct, 2),
            }
        )
        uncovered_lines = sorted(lineno for lineno, value in lines.items() if not value["covered"])
        partial_branches = [
            {
                "line": lineno,
                "taken": min(len(value["branch_taken"]), value["branch_slots"]),
                "total": value["branch_slots"],
            }
            for lineno, value in sorted(lines.items())
            if value["branch_slots"] > 0 and len(value["branch_taken"]) < value["branch_slots"]
        ]
        if uncovered_lines or partial_branches:
            uncovered_map[rel] = {
                "uncovered_lines": uncovered_lines,
                "partial_branches": partial_branches,
            }

    report_dir.mkdir(parents=True, exist_ok=True)
    with open(report_dir / "files.csv", "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(rows[0].keys()) if rows else ["file"])
        writer.writeheader()
        writer.writerows(rows)
    with open(report_dir / "uncovered.json", "w") as f:
        json.dump(uncovered_map, f, separators=(",", ":"))

    def aggregate(kind):
        module_stats = defaultdict(
            lambda: {
                "lines_total": 0,
                "lines_covered": 0,
                "branches_total": 0,
                "branches_taken": 0,
                "files": 0,
            }
        )
        for row in rows:
            if row["kind"] != kind:
                continue
            mod = module_stats[module_name(row["file"])]
            mod["lines_total"] += row["lines_total"]
            mod["lines_covered"] += row["lines_covered"]
            mod["branches_total"] += row["branches_total"]
            mod["branches_taken"] += row["branches_taken"]
            mod["files"] += 1
        modules = {}
        total = {
            "files": 0,
            "lines_total": 0,
            "lines_covered": 0,
            "branches_total": 0,
            "branches_taken": 0,
        }
        for name, mod in sorted(module_stats.items()):
            modules[name] = {
                "files": mod["files"],
                "lines_total": mod["lines_total"],
                "lines_covered": mod["lines_covered"],
                "line_pct": round(100.0 * mod["lines_covered"] / mod["lines_total"], 2)
                if mod["lines_total"]
                else 0.0,
                "branches_total": mod["branches_total"],
                "branches_taken": mod["branches_taken"],
                "branch_pct": round(100.0 * mod["branches_taken"] / mod["branches_total"], 2)
                if mod["branches_total"]
                else 0.0,
            }
            for key in total:
                total[key] += mod[key]
        total["line_pct"] = round(100.0 * total["lines_covered"] / total["lines_total"], 2) if total["lines_total"] else 0.0
        total["branch_pct"] = (
            round(100.0 * total["branches_taken"] / total["branches_total"], 2)
            if total["branches_total"]
            else 0.0
        )
        return modules, total

    src_modules, src_total = aggregate("src")
    include_modules, include_total = aggregate("include")
    summary = {
        "total_src": src_total,
        "total_include": include_total,
        "modules_src": src_modules,
        "modules_include": include_modules,
    }
    with open(report_dir / "summary.json", "w") as f:
        json.dump(summary, f, indent=2, ensure_ascii=False)
    eprint(f"[coverage] report written to {report_dir}")
    return summary, rows


def load_baseline():
    if not BASELINE_PATH.exists():
        return {}
    try:
        return json.loads(BASELINE_PATH.read_text())
    except json.JSONDecodeError as error:
        raise SystemExit(f"invalid baseline file {BASELINE_PATH}: {error}")


def format_metric(label, covered, total, pct, base, missing_baseline, tolerance):
    if total == 0:
        pct_text = "N/A"
        actual = None
    else:
        pct_text = f"{pct:6.2f}%"
        actual = pct
    if missing_baseline:
        base_text = "missing"
        status = "MISSING"
        delta_text = "n/a"
    elif base is None:
        base_text = "—"
        status = "N/A" if actual is None else "OK"
        delta_text = "n/a"
    elif actual is None:
        base_text = f"{base:6.2f}%"
        status = "N/A"
        delta_text = "n/a"
    else:
        delta = actual - base
        base_text = f"{base:6.2f}%"
        delta_text = f"{delta:+.2f} pp"
        status = "OK" if actual + tolerance + 1e-9 >= base else "BELOW"
    return (
        f"  {label}: {covered}/{total} {pct_text}  baseline {base_text}  delta {delta_text}  [{status}]",
        status,
    )


def print_module_block(scope, name, stats, baseline_entry, tolerance, missing_baseline):
    entry = baseline_entry or {}
    line_text, line_status = format_metric(
        "lines   ",
        stats.get("lines_covered", 0),
        stats.get("lines_total", 0),
        stats.get("line_pct", 0.0),
        entry.get("line"),
        missing_baseline,
        tolerance,
    )
    branch_text, branch_status = format_metric(
        "branches",
        stats.get("branches_taken", 0),
        stats.get("branches_total", 0),
        stats.get("branch_pct", 0.0),
        entry.get("branch"),
        missing_baseline,
        tolerance,
    )
    print(f"{scope}/{name}")
    print(line_text)
    print(branch_text)
    return line_status, branch_status


def show_files(rows, scope, name):
    selected = [row for row in rows if row["kind"] == scope and module_name(row["file"]) == name]
    selected.sort(key=lambda row: (row["line_pct"], row["branch_pct"], row["file"]))
    for row in selected:
        print(
            f"  {row['file']}: lines {row['lines_covered']}/{row['lines_total']} "
            f"({row['line_pct']:.2f}%), branches {row['branches_taken']}/{row['branches_total']} "
            f"({row['branch_pct']:.2f}%)"
        )


def main():
    parser = argparse.ArgumentParser(
        description="Measure line and branch coverage for selected project modules.",
        epilog=(
            "Examples:\n"
            "  python3 scripts/coverage.py core\n"
            "  python3 scripts/coverage.py network/http db --scope src --check\n"
            "  python3 scripts/coverage.py --all --collect-only --check\n"
            "  python3 scripts/coverage.py tui --gtest-filter='Tui*' --collect-only\n"
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("modules", nargs="*", help="module names, e.g. core, network/http, tui")
    parser.add_argument("--module", action="append", default=[], help="module name (repeatable)")
    parser.add_argument("--all", action="store_true", dest="all_modules", help="show all modules")
    parser.add_argument("--scope", choices=["src", "include", "both"], default="both")
    parser.add_argument("--list", action="store_true", help="list baseline modules and exit")
    parser.add_argument("--collect-only", action="store_true", help="reuse existing .gcda; do not build/run tests")
    parser.add_argument("--no-build", action="store_true", help="skip configure/build; still run tests")
    parser.add_argument("--build-dir", default=str(DEFAULT_BUILD_DIR))
    parser.add_argument("--report-dir", default=str(DEFAULT_REPORT_DIR))
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    parser.add_argument("--chunk-size", type=int, default=150)
    parser.add_argument("--timeout", type=float, default=60.0)
    parser.add_argument("--tests-file", default="")
    parser.add_argument("--gtest-filter", default="")
    parser.add_argument("--keep-gcda", action="store_true", help="keep existing .gcda before running tests")
    parser.add_argument("--check", action="store_true", help="exit nonzero when below baseline")
    parser.add_argument("--tolerance", type=float, default=0.0, help="allowed percentage-point drop")
    parser.add_argument("--files", action="store_true", help="show per-file coverage for selected modules")
    args = parser.parse_args()

    baseline = load_baseline()
    if args.list:
        for scope in ("src", "include"):
            print(f"{scope}:")
            for name, entry in sorted(baseline.get(scope, {}).items()):
                pieces = []
                line = entry.get("line")
                branch = entry.get("branch")
                if isinstance(line, (int, float)):
                    pieces.append(f"lines {line:.2f}%")
                if isinstance(branch, (int, float)):
                    pieces.append(f"branches {branch:.2f}%")
                if not pieces:
                    pieces.append("branches —")
                print(f"  {name:<15} " + "  ".join(pieces))
        return 0

    module_args = list(args.module) + list(args.modules)
    if not module_args and not args.all_modules:
        parser.error("specify at least one module, or use --all / --list")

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
    summary, rows = collect_coverage(build_dir, report_dir, args.jobs)

    scopes = ["src", "include"] if args.scope == "both" else [args.scope]
    specs = []
    if args.all_modules:
        names = set()
        for scope in scopes:
            names.update(summary.get(f"modules_{scope}", {}).keys())
            names.update(baseline.get(scope, {}).keys())
        for scope in scopes:
            for name in sorted(names):
                specs.append((scope, name))
    else:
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

    found = 0
    failed = False
    for scope, name in specs:
        stats = summary.get(f"modules_{scope}", {}).get(name)
        if stats is None:
            if not args.all_modules:
                eprint(f"[coverage] no coverage data for {scope}/{name}")
            continue
        found += 1
        module_baseline = baseline.get(scope, {})
        missing_baseline = name not in module_baseline
        entry = module_baseline.get(name)
        statuses = print_module_block(scope, name, stats, entry, args.tolerance, missing_baseline)
        if any(status in ("BELOW", "MISSING") for status in statuses):
            failed = True
        if args.files:
            show_files(rows, scope, name)

    if args.all_modules:
        for scope in scopes:
            stats = summary.get(f"total_{scope}", {})
            if not stats:
                continue
            total_entry = baseline.get("totals", {}).get(scope)
            missing = total_entry is None
            expected = total_entry or {}
            statuses = print_module_block(scope, "(total)", stats, expected, args.tolerance, missing)
            if any(status in ("BELOW", "MISSING") for status in statuses):
                failed = True

    if found == 0 and not args.all_modules:
        raise SystemExit("no matching coverage data for selected modules")
    if args.check and failed:
        eprint("[coverage] FAILED: selected coverage is below the defined baseline")
        return 1
    return 0


def total_baseline_line(baseline, scope):
    entry = baseline.get("totals", {}).get(scope, {})
    return entry.get("line")


def total_baseline_branch(baseline, scope):
    entry = baseline.get("totals", {}).get(scope, {})
    return entry.get("branch")


if __name__ == "__main__":
    sys.exit(main())
