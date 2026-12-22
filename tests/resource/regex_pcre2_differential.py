#!/usr/bin/env python3
"""Run a live PCRE2 differential fuzz pass for PCRE-mode regex.

This generator uses the PCRE2 8-bit C API through ctypes, produces a
temporary conformance corpus, and replays it through RegexConformanceTest.
It complements the checked-in PCRE2/ECMAScript/POSIX corpora; it is meant
for longer release campaigns on machines that provide a PCRE2 shared
library.  The checked-in corpus uses PCRE2 10.49 as its reference; an older
PCRE2 may legitimately differ on version-dependent details such as caseless
Unicode property matching.  ECMAScript and POSIX semantics are deliberately
not compared against PCRE2 here: they use separate reference corpora and
documented differences in include/NeForce/core/string/regex.hpp.
"""

import argparse
import ctypes
import ctypes.util
import os
import random
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_CANDIDATES = (
    ROOT / "build" / "bin" / "NexusForceUnitTests",
    ROOT / "build" / "bin" / "Debug" / "NexusForceUnitTests",
    ROOT / ".tmp" / "coverage-build" / "bin" / "Debug" / "NexusForceUnitTests",
)

PCRE2_CASELESS = 0x00000008
PCRE2_DOLLAR_ENDONLY = 0x00000010
PCRE2_DOTALL = 0x00000020
PCRE2_EXTENDED = 0x00000080
PCRE2_MULTILINE = 0x00000400
PCRE2_UCP = 0x00020000
PCRE2_UNGREEDY = 0x00040000
PCRE2_UTF = 0x00080000
PCRE2_ALLOW_EMPTY_CLASS = 0x00000001
PCRE2_ALT_BSUX = 0x00000002
PCRE2_LITERAL = 0x02000000
PCRE2_UNSET = ctypes.c_size_t(-1).value


def find_binary(explicit):
    if explicit:
        path = Path(explicit)
        return path if path.is_absolute() else ROOT / path
    for candidate in DEFAULT_CANDIDATES:
        if candidate.exists() and os.access(candidate, os.X_OK):
            return candidate
    return None


def load_pcre2(path):
    candidates = []
    if path:
        candidates.append(path)
    else:
        found = ctypes.util.find_library("pcre2-8")
        if found:
            candidates.append(found)
        candidates.extend(("libpcre2-8.so.0", "libpcre2-8.dylib", "pcre2-8.dll"))
    for candidate in candidates:
        try:
            lib = ctypes.CDLL(candidate)
            break
        except OSError:
            continue
    else:
        raise SystemExit(
            "PCRE2 8-bit shared library not found; pass --pcre2-lib PATH"
        )

    size = ctypes.c_size_t
    lib.pcre2_compile_8.restype = ctypes.c_void_p
    lib.pcre2_compile_8.argtypes = [
        ctypes.c_char_p, size, ctypes.c_uint32,
        ctypes.POINTER(ctypes.c_int), ctypes.POINTER(size), ctypes.c_void_p,
    ]
    lib.pcre2_code_free_8.argtypes = [ctypes.c_void_p]
    lib.pcre2_match_data_create_from_pattern_8.restype = ctypes.c_void_p
    lib.pcre2_match_data_create_from_pattern_8.argtypes = [
        ctypes.c_void_p, ctypes.c_void_p,
    ]
    lib.pcre2_match_data_free_8.argtypes = [ctypes.c_void_p]
    lib.pcre2_match_8.restype = ctypes.c_int
    lib.pcre2_match_8.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, size, size, ctypes.c_uint32,
        ctypes.c_void_p, ctypes.c_void_p,
    ]
    lib.pcre2_get_ovector_pointer_8.restype = ctypes.POINTER(size)
    lib.pcre2_get_ovector_pointer_8.argtypes = [ctypes.c_void_p]
    return lib


def option_mask(options):
    mask = 0
    table = {
        "i": PCRE2_CASELESS, "m": PCRE2_MULTILINE, "s": PCRE2_DOTALL,
        "x": PCRE2_EXTENDED, "U": PCRE2_UNGREEDY, "u": PCRE2_UTF,
        "p": PCRE2_UCP, "d": PCRE2_DOLLAR_ENDONLY,
        "a": PCRE2_ALLOW_EMPTY_CLASS, "A": PCRE2_ALT_BSUX,
        "l": PCRE2_LITERAL,
    }
    for option in options:
        mask |= table.get(option, 0)
    return mask


def options_string(mask):
    bits = [
        (1, "i"), (2, "m"), (4, "s"), (8, "x"), (16, "U"),
        (32, "u"), (64, "p"), (128, "d"), (256, "a"),
        (512, "A"), (1024, "l"),
    ]
    return "".join(option for bit, option in bits if mask & bit)


def pcre2_expected(lib, pattern, options, subject):
    flags = option_mask(options)
    error = ctypes.c_int()
    offset = ctypes.c_size_t()
    code = lib.pcre2_compile_8(
        pattern.encode(), len(pattern.encode()), flags,
        ctypes.byref(error), ctypes.byref(offset), None,
    )
    if not code:
        return None
    data = lib.pcre2_match_data_create_from_pattern_8(code, None)
    if not data:
        lib.pcre2_code_free_8(code)
        return None
    encoded = subject.encode()
    rc = lib.pcre2_match_8(
        code, encoded, len(encoded), 0, 0, data, None
    )
    if rc == -1:
        result = "N"
    elif rc < 0:
        lib.pcre2_match_data_free_8(data)
        lib.pcre2_code_free_8(code)
        return None
    else:
        ovector = lib.pcre2_get_ovector_pointer_8(data)
        parts = []
        for index in range(rc):
            start = ovector[index * 2]
            end = ovector[index * 2 + 1]
            if start == PCRE2_UNSET or end == PCRE2_UNSET:
                parts.append("-;")
            else:
                parts.append(f"{start},{end - start};")
        result = "".join(parts)
    lib.pcre2_match_data_free_8(data)
    lib.pcre2_code_free_8(code)
    return result


def escape_field(value):
    return (
        value.replace("\\", "\\\\")
        .replace("\t", "\\t")
        .replace("\n", "\\n")
        .replace("\r", "\\r")
    )


def append_atom(out, rng, depth):
    kind = rng.randrange(15)
    if kind == 0:
        out.append(chr(ord("a") + rng.randrange(3)))
    elif kind == 1:
        out.append(".")
    elif kind == 2:
        out.append("\\d")
    elif kind == 3:
        out.append("\\w")
    elif kind == 4:
        out.append("\\s")
    elif kind == 5:
        out.append("[a-c]")
    elif kind == 6:
        out.append("[^0-9]")
    elif kind == 7:
        out.append("\\b")
    elif kind == 8:
        out.append("\\B")
    elif kind == 9:
        out.append("^")
    elif kind == 10:
        out.append("$")
    elif kind == 11:
        out.append("\\p{Lu}")
    elif kind == 12:
        if depth < 2:
            out.extend(("(?:", "".join(sequence(rng, depth + 1)), ")"))
        else:
            out.append("b")
    elif kind == 13:
        if depth < 2:
            out.extend(("(?=", "".join(sequence(rng, depth + 1)), ")"))
        else:
            out.append("c")
    else:
        out.append(str(rng.randrange(4)))


def sequence(rng, depth):
    out = []
    for _ in range(1 + rng.randrange(3)):
        if rng.randrange(100) < 10:
            out.append("^")
        append_atom(out, rng, depth)
        quantifier = rng.randrange(9)
        if quantifier == 0:
            out.append("*")
        elif quantifier == 1:
            out.append("+")
        elif quantifier == 2:
            out.append("?")
        elif quantifier == 3:
            out.append("{0,2}")
        elif quantifier == 4:
            out.append("{1,3}")
        elif quantifier == 5:
            out.append("{2}")
        if out and out[-1] in ("*", "+", "?", "{0,2}", "{1,3}", "{2}") and rng.randrange(100) < 15:
            out.append("?" if rng.randrange(2) else "+")
    if rng.randrange(100) < 15:
        out.append("|")
        append_atom(out, rng, depth)
    return out


def random_pattern(rng):
    out = []
    if rng.randrange(100) < 15:
        out.append("^")
    out.extend(sequence(rng, 0))
    if rng.randrange(100) < 15:
        out.append("$")
    return "".join(out)


def random_subject(rng):
    fragments = ["a", "b", "c", "0", "1", "2", " ", "\n", "_", "x", "-", "中"]
    return "".join(rng.choice(fragments) for _ in range(rng.randrange(16)))


def random_options(rng):
    mask = 0
    for bit, chance in (
        (1, 15), (2, 8), (4, 8), (8, 5), (16, 5), (32, 20),
        (64, 10), (128, 5), (256, 3), (512, 3), (1024, 3),
    ):
        if rng.randrange(100) < chance:
            mask |= bit
    return mask


def make_cases(lib, count, rng):
    cases = []
    seen = set()
    curated = [
        ("a+", 0, ""), ("a+", 1, "AAA"), ("(?x) a + b", 8, "aab"),
        ("\\d+|^$", 0, "b1"), ("^a|b", 0, "xb"), ("a+?", 16, "aaa"),
        ("\\p{Lu}", 32 | 64, "A"), ("\\X", 32, "a\xe2\x83\x9d"),
        ("\\d?", 32 | 64, "\u4e2d"), ("^[^0-9]??", 16, "a2_"),
    ]
    candidates = [(pattern, options_string(mask), subject) for pattern, mask, subject in curated]
    attempts = 0
    while len(cases) < count and attempts < count * 20:
        attempts += 1
        if len(candidates) <= attempts - 1:
            mask = random_options(rng)
            candidates.append((random_pattern(rng), options_string(mask), random_subject(rng)))
        pattern, options, subject = candidates[(attempts - 1) % len(candidates)]
        if "\t" in pattern or "\n" in pattern or "\r" in pattern:
            continue
        key = (pattern, options, subject)
        if key in seen:
            continue
        seen.add(key)
        expected = pcre2_expected(lib, pattern, options, subject)
        if expected is None:
            continue
        cases.append((pattern, options, subject, expected))
    return cases


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", help="NexusForceUnitTests executable")
    parser.add_argument("--pcre2-lib", help="path/name of the PCRE2 8-bit shared library")
    parser.add_argument("--cases", type=int, default=300, help="differential cases per round")
    parser.add_argument("--seed", type=lambda value: int(value, 0), default=None)
    parser.add_argument("--rounds", type=int, default=1)
    parser.add_argument("--duration", type=float, default=0.0)
    parser.add_argument("--log-dir", default=".tmp/regex-fuzz", help="directory for failure logs")
    args = parser.parse_args()

    if args.cases <= 0:
        parser.error("--cases must be positive")
    if args.rounds <= 0 and args.duration <= 0:
        parser.error("--rounds must be positive unless --duration is set")

    binary = find_binary(args.binary)
    if binary is None or not binary.exists() or not os.access(binary, os.X_OK):
        print("executable NexusForceUnitTests not found; pass --binary PATH", file=sys.stderr)
        return 2
    lib = load_pcre2(args.pcre2_lib)
    seed = args.seed if args.seed is not None else (time.time_ns() & 0xFFFFFFFFFFFFFFFF) or 1
    log_dir = Path(args.log_dir)
    if not log_dir.is_absolute():
        log_dir = ROOT / log_dir
    deadline = time.monotonic() + args.duration if args.duration > 0 else None

    rounds = 0
    while True:
        if deadline is not None and time.monotonic() >= deadline:
            break
        if deadline is None and rounds >= args.rounds:
            break
        rng = random.Random(seed)
        cases = make_cases(lib, args.cases, rng)
        if len(cases) < 50:
            print("[regex-diff] could not generate enough valid PCRE2 cases", file=sys.stderr)
            return 2
        corpus = log_dir / "differential-cases.txt"
        corpus.parent.mkdir(parents=True, exist_ok=True)
        lines = ["# pattern\toptions\tsubject\texpected-ovector (generated by PCRE2)"]
        lines.extend("\t".join((escape_field(p), o, escape_field(s), e)) for p, o, s, e in cases)
        corpus.write_text("\n".join(lines) + "\n")
        env = os.environ.copy()
        env["NEFORCE_REGEX_CONFORMANCE_FILE"] = str(corpus)
        command = [
            str(binary),
            "--gtest_filter=RegexConformanceTest.MatchesRecordedBehaviour",
            "--gtest_color=no",
        ]
        result = subprocess.run(command, cwd=ROOT, env=env, text=True, capture_output=True)
        rounds += 1
        print(
            f"[regex-diff] round={rounds} seed={seed} cases={len(cases)} exit={result.returncode}",
            flush=True,
        )
        if result.returncode != 0:
            failure = log_dir / f"differential-failure-seed-{seed}.log"
            failure.write_text(result.stdout + result.stderr)
            print(result.stdout, end="")
            print(result.stderr, end="", file=sys.stderr)
            print(f"[regex-diff] failure log: {failure}", file=sys.stderr)
            return 1
        seed = (seed * 6364136223846793005 + 1442695040888963407) & 0xFFFFFFFFFFFFFFFF or 1
    print(f"[regex-diff] completed {rounds} round(s)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
