#!/usr/bin/env python3
"""Validate Valgrind ctgrind logs against a versioned finding baseline."""

from __future__ import annotations

import argparse
import datetime as _datetime
import json
import pathlib
import re
import sys

ERROR_RE = re.compile(
    r"^==\d+== ("
    r"Conditional jump or move depends on uninitialised value\(s\)|"
    r"Use of uninitialised value(?: of size \d+)?|"
    r"Invalid (?:read|write) of size \d+|"
    r"Invalid free\(\)|Mismatched free\(\)/delete|Mismatched free\(\)/delete\[\]|"
    r"Syscall param .* contains uninitialised byte\(s\)|"
    r"Source and destination overlap in .*"
    r")$"
)
TOP_RE = re.compile(r"^==\d+==\s+at 0x[0-9A-Fa-f]+: (.+)$")
SUMMARY_RE = re.compile(r"^==\d+== ERROR SUMMARY: (\d+) errors? from (\d+) contexts?")
SOURCE_RE = re.compile(r"\((?:src/|tests/|vg_|[^()]*:\d+)([^()]*:\d+)\)\s*$")


def category_for(message: str) -> str:
    if message.startswith("Conditional jump"):
        return "conditional"
    if message.startswith("Use of uninitialised value"):
        return "uninitialised"
    return message


def top_location(line: str) -> str | None:
    match = SOURCE_RE.search(line)
    if match is None:
        return None
    return match.group(0)[1:-1]


def top_function(line: str) -> str:
    text = line.strip()
    text = re.sub(r"\s+\((?:in [^()]*|[^()]*:\d+)\)\s*$", "", text)
    text = text.split(" [clone", 1)[0].strip()
    # Remove the final argument list while preserving the literal "(anonymous namespace)".
    marker = "__NEFORCE_ANONYMOUS_NAMESPACE__"
    text = text.replace("(anonymous namespace)", marker)
    position = text.rfind("(")
    if position != -1:
        text = text[:position].strip()
    return text.replace(marker, "(anonymous namespace)")


def parse_log(path: pathlib.Path) -> tuple[list[dict[str, str]], tuple[int, int] | None]:
    findings: list[dict[str, str]] = []
    current: dict[str, str] | None = None
    summary: tuple[int, int] | None = None
    for raw in path.read_text(errors="replace").splitlines():
        summary_match = SUMMARY_RE.match(raw)
        if summary_match is not None:
            summary = (int(summary_match.group(1)), int(summary_match.group(2)))
        error_match = ERROR_RE.match(raw)
        if error_match is not None:
            current = {"category": category_for(error_match.group(1))}
            findings.append(current)
            continue
        if current is not None and "function" not in current:
            top_match = TOP_RE.match(raw)
            if top_match is not None:
                line = top_match.group(1)
                current["function"] = top_function(line)
                location = top_location(line)
                if location is not None:
                    current["location"] = location
    return findings, summary


def load_baseline(path: pathlib.Path) -> dict:
    with path.open(encoding="utf-8") as stream:
        value = json.load(stream)
    if not isinstance(value, dict) or not isinstance(value.get("modes"), dict):
        raise ValueError("baseline must contain a 'modes' object")
    return value


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", required=True, type=pathlib.Path)
    parser.add_argument("--log-dir", required=True, type=pathlib.Path)
    parser.add_argument("--modes", nargs="+", required=True)
    arguments = parser.parse_args(argv)

    try:
        baseline = load_baseline(arguments.baseline)
    except Exception as error:  # noqa: BLE001 - report a concise validation failure
        print(f"ctgrind baseline: cannot read {arguments.baseline}: {error}", file=sys.stderr)
        return 2

    expires = baseline.get("expires")
    if expires is not None:
        try:
            expiry = _datetime.date.fromisoformat(expires)
        except ValueError:
            print(f"ctgrind baseline: invalid expires date: {expires}", file=sys.stderr)
            return 2
        if _datetime.date.today() > expiry:
            print(f"ctgrind baseline: baseline expired on {expires}", file=sys.stderr)
            return 99

    failed = False
    open_findings = 0
    for mode in arguments.modes:
        log_path = arguments.log_dir / f"{mode}.log"
        if not log_path.is_file():
            print(f"CTGRIND_BASELINE mode={mode} status=MISSING_LOG log={log_path}")
            failed = True
            continue
        if mode not in baseline["modes"]:
            print(f"CTGRIND_BASELINE mode={mode} status=NO_BASELINE_ENTRY")
            failed = True
            continue

        findings, summary = parse_log(log_path)
        if summary is not None and len(findings) != summary[1]:
            print(
                f"CTGRIND_BASELINE mode={mode} status=UNPARSED_FINDINGS "
                f"parsed={len(findings)} summary_contexts={summary[1]}"
            )
            failed = True
        if any("function" not in finding for finding in findings):
            print(f"CTGRIND_BASELINE mode={mode} status=MISSING_TOP_FRAME")
            failed = True
            continue

        actual: dict[tuple[str, str], int] = {}
        locations: dict[tuple[str, str], set[str]] = {}
        for finding in findings:
            key = (finding["category"], finding["function"])
            actual[key] = actual.get(key, 0) + 1
            locations.setdefault(key, set()).add(finding.get("location", ""))

        expected: dict[tuple[str, str], int] = {}
        for entry in baseline["modes"][mode]:
            key = (entry["category"], entry["function"])
            if key in expected:
                print(
                    f"ctgrind baseline: duplicate entry for mode={mode} "
                    f"category={key[0]} function={key[1]}",
                    file=sys.stderr,
                )
                return 2
            expected[key] = int(entry["count"])
            entry_expires = entry.get("expires")
            if entry_expires is not None:
                try:
                    entry_expiry = _datetime.date.fromisoformat(entry_expires)
                except ValueError:
                    print(f"ctgrind baseline: invalid entry expiry: {entry_expires}", file=sys.stderr)
                    return 2
                if _datetime.date.today() > entry_expiry:
                    print(
                        f"ctgrind baseline: baseline entry expired on {entry_expires}: "
                        f"mode={mode} category={key[0]} function={key[1]}",
                        file=sys.stderr,
                    )
                    return 99
            if entry.get("status", "").startswith("open"):
                open_findings += 1

        total_actual = sum(actual.values())
        total_expected = sum(expected.values())
        mode_failed = False
        for key in sorted(set(actual) | set(expected)):
            actual_count = actual.get(key, 0)
            expected_count = expected.get(key, 0)
            if actual_count != expected_count:
                mode_failed = True
                print(
                    f"CTGRIND_BASELINE mode={mode} status=COUNT_MISMATCH "
                    f"category={key[0]} function={key[1]} actual={actual_count} expected={expected_count}"
                )
        if total_actual != total_expected:
            mode_failed = True
        if mode_failed:
            failed = True
            print(
                f"CTGRIND_BASELINE mode={mode} status=FAILED actual={total_actual} expected={total_expected}"
            )
        else:
            print(
                f"CTGRIND_BASELINE mode={mode} status=OK actual={total_actual} expected={total_expected}"
            )
        if any(entry.get("status", "").startswith("open") for entry in baseline["modes"][mode]):
            print(f"CTGRIND_BASELINE mode={mode} status=HAS_OPEN_RESIDUAL")

    print(f"CTGRIND_BASELINE_RESULT failed={'yes' if failed else 'no'} open_entries={open_findings}")
    return 99 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
