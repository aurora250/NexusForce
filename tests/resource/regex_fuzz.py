#!/usr/bin/env python3
"""Continuously fuzz the regex engine's public invariants.

The unit-test binary contains RegexFuzzTest.RandomPatternsKeepResultInvariants,
which accepts NEFORCE_REGEX_FUZZ_SEED and NEFORCE_REGEX_FUZZ_ITERATIONS.
This driver runs that test with a stream of seeds so a release process can
run a short deterministic smoke test in CI and a longer campaign before a
release without rebuilding.
"""

import argparse
import os
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_FILTER = "RegexFuzzTest.*"
DEFAULT_CANDIDATES = (
    ROOT / "build" / "bin" / "NexusForceUnitTests",
    ROOT / "build" / "bin" / "Debug" / "NexusForceUnitTests",
    ROOT / ".tmp" / "coverage-build" / "bin" / "Debug" / "NexusForceUnitTests",
)


def find_binary(explicit):
    if explicit:
        path = Path(explicit)
        if not path.is_absolute():
            path = ROOT / path
        return path
    for candidate in DEFAULT_CANDIDATES:
        if candidate.exists() and os.access(candidate, os.X_OK):
            return candidate
    return None


def next_seed(seed):
    # SplitMix64-style step; always non-zero.
    seed = (seed + 0x9E3779B97F4A7C15) & 0xFFFFFFFFFFFFFFFF
    z = seed
    z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & 0xFFFFFFFFFFFFFFFF
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & 0xFFFFFFFFFFFFFFFF
    return (z ^ (z >> 31)) & 0xFFFFFFFFFFFFFFFF or 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", help="NexusForceUnitTests executable")
    parser.add_argument("--iterations", type=int, default=5000, help="fuzz iterations per seed")
    parser.add_argument("--seed", type=lambda value: int(value, 0), default=None, help="initial seed (default: time based)")
    parser.add_argument("--rounds", type=int, default=1, help="number of seed rounds (0 with --duration for continuous)")
    parser.add_argument("--duration", type=float, default=0.0, help="run for this many seconds (0: use --rounds)")
    parser.add_argument("--gtest-filter", default=DEFAULT_FILTER, help="gtest filter")
    parser.add_argument("--log-dir", default=".tmp/regex-fuzz", help="directory for failure logs")
    args = parser.parse_args()

    if args.iterations <= 0:
        parser.error("--iterations must be positive")
    if args.rounds <= 0 and args.duration <= 0:
        parser.error("--rounds must be positive unless --duration is set")

    binary = find_binary(args.binary)
    if binary is None:
        print("NexusForceUnitTests binary not found; pass --binary PATH", file=sys.stderr)
        return 2
    if not binary.exists() or not os.access(binary, os.X_OK):
        print(f"test binary is not executable: {binary}", file=sys.stderr)
        return 2

    seed = args.seed if args.seed is not None else (time.time_ns() & 0xFFFFFFFFFFFFFFFF) or 1
    deadline = time.monotonic() + args.duration if args.duration > 0 else None
    log_dir = Path(args.log_dir)
    if not log_dir.is_absolute():
        log_dir = ROOT / log_dir

    rounds = 0
    while True:
        if deadline is not None and time.monotonic() >= deadline:
            break
        if deadline is None and rounds >= args.rounds:
            break

        env = os.environ.copy()
        env["NEFORCE_REGEX_FUZZ_SEED"] = str(seed)
        env["NEFORCE_REGEX_FUZZ_ITERATIONS"] = str(args.iterations)
        command = [str(binary), f"--gtest_filter={args.gtest_filter}", "--gtest_color=no"]
        started = time.monotonic()
        result = subprocess.run(command, cwd=ROOT, env=env, text=True, capture_output=True)
        elapsed = time.monotonic() - started
        rounds += 1
        print(
            f"[regex-fuzz] round={rounds} seed={seed} iterations={args.iterations} "
            f"exit={result.returncode} elapsed={elapsed:.2f}s",
            flush=True,
        )

        if result.returncode != 0:
            log_dir.mkdir(parents=True, exist_ok=True)
            failure = log_dir / f"failure-seed-{seed}.log"
            failure.write_text(result.stdout + result.stderr)
            print(result.stdout, end="")
            print(result.stderr, end="", file=sys.stderr)
            print(f"[regex-fuzz] failure log: {failure}", file=sys.stderr)
            return 1

        seed = next_seed(seed)

    print(f"[regex-fuzz] completed {rounds} round(s)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
