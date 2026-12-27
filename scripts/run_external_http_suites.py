#!/usr/bin/env python3
"""Run the NeForce external HTTP conformance suites.

The suites are ordinary GoogleTest cases inside ``NexusForceHttpInteropTest``:

* ``H2SpecTlsConformance`` - h2spec against the TLS/ALPN HTTP/2 server.
* ``AutobahnFuzzingClientConformance`` - Autobahn|Testsuite fuzzingclient
  against the WebSocket echo server.

Both tests skip when their tool is missing.  This driver discovers the test
executable and the tools, exports ``H2SPEC`` / ``WSTEST`` for the test process,
runs the selected cases and forwards the GoogleTest output unchanged.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

TEST_CASES = {
    "h2spec": "HttpProcessInteropTest.H2SpecTlsConformance",
    "nghttp2": "HttpProcessInteropTest.Nghttp2TlsClientConformance",
    "autobahn": "HttpProcessInteropTest.AutobahnFuzzingClientConformance",
}

EXECUTABLE_NAMES = ["NexusForceHttpInteropTest.exe", "NexusForceHttpInteropTest"]
BUILD_DIR_NAMES = ["build", "cmake-build-release-msvc-x64", "cmake-build-debug-msvc-x64",
                   "cmake-build-release-clang-x64", "cmake-build-debug-clang-x64"]


def repo_root_from_script() -> Path:
    return Path(__file__).resolve().parent.parent


def find_test_executable(explicit: str | None, build_root: Path) -> Path | None:
    if explicit:
        candidate = Path(explicit).expanduser()
        if candidate.is_file():
            return candidate.resolve()
        return None

    configured = os.environ.get("NEXUSFORCE_HTTP_INTEROP_TEST")
    if configured:
        candidate = Path(configured).expanduser()
        if candidate.is_file():
            return candidate.resolve()

    relative_candidates = [
        Path("bin/Release"),
        Path("bin/Debug"),
        Path("tests/integration/Release"),
        Path("tests/integration/Debug"),
        Path("tests/integration"),
    ]
    for name in BUILD_DIR_NAMES:
        build_dir = build_root / name
        if not build_dir.is_dir():
            continue
        for relative in relative_candidates:
            for executable in EXECUTABLE_NAMES:
                candidate = build_dir / relative / executable
                if candidate.is_file():
                    return candidate.resolve()

    for executable in EXECUTABLE_NAMES:
        matches = sorted(build_root.glob(f"**/{executable}"))
        for candidate in matches:
            if candidate.is_file():
                return candidate.resolve()
    return None


def probe_tool(path: Path, arguments: list[str], marker: str) -> bool:
    try:
        completed = subprocess.run(
            [str(path), *arguments],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            timeout=20,
            encoding="utf-8",
            errors="replace",
        )
    except (OSError, subprocess.SubprocessError):
        return False
    return marker in (completed.stdout or "")


def find_tool(explicit: str | None, environment_name: str, executable_name: str,
              probe_arguments: list[str], marker: str) -> Path | None:
    candidates: list[Path] = []
    if explicit:
        candidates.append(Path(explicit).expanduser())
    configured = os.environ.get(environment_name)
    if configured:
        candidates.append(Path(configured).expanduser())
    located = shutil.which(executable_name)
    if located:
        candidates.append(Path(located))

    for candidate in candidates:
        if candidate.is_file() and probe_tool(candidate, probe_arguments, marker):
            return candidate.resolve()
    return None


def parse_gtest_summary(output: str) -> dict[str, int]:
    counts = {"passed": 0, "failed": 0, "skipped": 0}
    summary = re.compile(r"^\[\s+(PASSED|FAILED|SKIPPED)\s+\]\s+(\d+)\s+tests?\b")
    for line in re.sub(r"\x1b\[[0-9;]*m", "", output).splitlines():
        match = summary.match(line.strip())
        if match is None:
            continue
        key = match.group(1).lower()
        counts[key] = max(counts[key], int(match.group(2)))
    return counts


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--case", choices=["all", *TEST_CASES], default="all",
                        help="external suite to run (default: all)")
    parser.add_argument("--test-exe", help="path to NexusForceHttpInteropTest")
    parser.add_argument("--build-dir", default=str(repo_root_from_script()),
                        help="directory that contains the build trees")
    parser.add_argument("--h2spec", help="path to the h2spec executable")
    parser.add_argument("--wstest", help="path to the Autobahn wstest executable")
    parser.add_argument("--timeout", type=int, default=900,
                        help="overall test process timeout in seconds (default: 900)")
    parser.add_argument("--list", action="store_true", help="show discovered tools and exit")
    args = parser.parse_args(argv)

    build_root = Path(args.build_dir).expanduser().resolve()
    executable = find_test_executable(args.test_exe, build_root)
    if executable is None:
        print("error: NexusForceHttpInteropTest was not found.", file=sys.stderr)
        print(f"       searched below {build_root} and NEXUSFORCE_HTTP_INTEROP_TEST", file=sys.stderr)
        print("       build it with: cmake --build <build-dir> --target NexusForceHttpInteropTest",
              file=sys.stderr)
        return 2

    h2spec = find_tool(args.h2spec, "H2SPEC", "h2spec", ["--version"], "Version:")
    wstest = find_tool(args.wstest, "WSTEST", "wstest", ["--help"], "fuzzingclient")

    if h2spec is None:
        for candidate in (args.h2spec, os.environ.get("H2SPEC"), shutil.which("h2spec")):
            if candidate:
                print(f"warning: {candidate} failed the h2spec --version probe; "
                      "the h2spec case will skip", file=sys.stderr)
                break
    if wstest is None:
        for candidate in (args.wstest, os.environ.get("WSTEST"), shutil.which("wstest")):
            if candidate:
                print(f"warning: {candidate} failed the wstest --help probe; "
                      "the Autobahn case will skip", file=sys.stderr)
                break

    if args.list:
        print(f"test executable: {executable}")
        print(f"h2spec:          {h2spec if h2spec else 'not found (h2spec case will skip)'}")
        print(f"wstest:          {wstest if wstest else 'not found (Autobahn case will skip)'}")
        for name, test_case in TEST_CASES.items():
            print(f"case {name:9s}: {test_case}")
        return 0

    if args.case == "all":
        test_filter = ":".join(TEST_CASES.values())
    else:
        test_filter = TEST_CASES[args.case]

    environment = os.environ.copy()
    if h2spec:
        environment["H2SPEC"] = str(h2spec)
    if wstest:
        environment["WSTEST"] = str(wstest)

    command = [str(executable), f"--gtest_filter={test_filter}", "--gtest_color=yes"]
    print(f"running: {' '.join(command)}")
    print(f"         cwd={repo_root_from_script()}")
    print(f"         H2SPEC={h2spec if h2spec else '<unset>'}")
    print(f"         WSTEST={wstest if wstest else '<unset>'}")
    sys.stdout.flush()

    try:
        completed = subprocess.run(
            command,
            cwd=str(repo_root_from_script()),
            env=environment,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            timeout=args.timeout,
            encoding="utf-8",
            errors="replace",
        )
    except subprocess.TimeoutExpired as timeout:
        print(timeout.stdout or "", end="")
        print(f"\nerror: external suites exceeded {args.timeout}s", file=sys.stderr)
        return 1
    except OSError as error:
        print(f"error: cannot execute {executable}: {error}", file=sys.stderr)
        return 2

    output = completed.stdout or ""
    print(output, end="" if output.endswith("\n") else "\n")
    counts = parse_gtest_summary(output)
    print(f"summary: passed={counts['passed']} failed={counts['failed']} skipped={counts['skipped']}")

    if completed.returncode != 0 or counts["failed"] > 0:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
