#!/usr/bin/env python3
"""Generate the C++ conformance vector header from the Lean ct_arith models.

The script runs ``lake env lean --run formal/NexusForce/Conformance/Generate.lean``,
validates the emitted TSV stream and writes
``tests/unit/core/crypto/test_ct_arith_vectors.hpp``.  Run with ``--check`` to
verify that the committed header content is up to date without modifying it;
layout and whitespace changes, such as those made by a formatter, are ignored.

Only the Python standard library is used.  The Lean toolchain is located from
PATH or, when it is absent there, from ``~/.elan/bin/lake``.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

REPO_ROOT = Path(__file__).resolve().parents[1]
FORMAL_DIR = REPO_ROOT / "formal"
DEFAULT_LEAN_FILE = FORMAL_DIR / "NexusForce" / "Conformance" / "Generate.lean"
DEFAULT_OUTPUT = REPO_ROOT / "tests" / "unit" / "core" / "crypto" / "test_ct_arith_vectors.hpp"
DEFAULT_CACHE_DIR = REPO_ROOT / ".tmp" / "lean-mathlib" / ".cache"

HEADER_LINE = "# nexusforce-ct-arith-conformance v1"
CT_MAX_LIMBS = 17
WORD_MASK = 0xffffffff

SCALAR = "scalar"
WORDS = "words"
BYTES = "bytes"

SCHEMA: Dict[str, Dict[str, str]] = {
    "add": {"count": SCALAR, "lhs": WORDS, "rhs": WORDS, "result": WORDS, "carry": SCALAR},
    "sub": {"count": SCALAR, "lhs": WORDS, "rhs": WORDS, "result": WORDS, "borrow": SCALAR},
    "compare": {"count": SCALAR, "lhs": WORDS, "rhs": WORDS, "result": SCALAR},
    "nonzero": {"count": SCALAR, "value": WORDS, "result": SCALAR},
    "bit_mask": {"count": SCALAR, "value": WORDS, "bit": SCALAR, "result": WORDS},
    "select": {"count": SCALAR, "lhs": WORDS, "rhs": WORDS, "mask": WORDS, "result": WORDS},
    "mul": {"count": SCALAR, "lhs": WORDS, "rhs": WORDS, "result": WORDS},
    "inverse": {"value": WORDS, "result": WORDS},
    "cond_sub_high": {"count": SCALAR, "value": WORDS, "modulus": WORDS, "result": WORDS},
    "reduce_once": {"count": SCALAR, "value": WORDS, "modulus": WORDS, "result": WORDS},
    "mod_add": {"count": SCALAR, "lhs": WORDS, "rhs": WORDS, "modulus": WORDS, "result": WORDS},
    "mod_sub": {"count": SCALAR, "lhs": WORDS, "rhs": WORDS, "modulus": WORDS, "result": WORDS},
    "from_bytes": {"count": SCALAR, "bytes": SCALAR, "data": BYTES, "result": WORDS},
    "to_bytes": {"count": SCALAR, "bytes": SCALAR, "value": WORDS, "result": BYTES},
}

_SCALAR_RE = re.compile(r"-?[0-9]+")
_WORD_RE = re.compile(r"0x[0-9a-fA-F]{1,8}")
_BYTE_RE = re.compile(r"0x[0-9a-fA-F]{1,2}")


class VectorGenerationError(Exception):
    """Raised when the Lean output or the generated header cannot be produced."""


@dataclass
class VectorCase:
    op: str
    fields: Dict[str, object]
    line: int


@dataclass(frozen=True)
class HeaderField:
    cpp_type: str
    name: str
    source: str
    form: str = "scalar"
    array: Optional[str] = None


@dataclass(frozen=True)
class CaseLayout:
    struct_name: str
    array_name: str
    fields: Tuple[HeaderField, ...]


def _field(cpp_type: str, name: str, source: str, form: str = "scalar",
           array: Optional[str] = None) -> HeaderField:
    return HeaderField(cpp_type, name, source, form, array)


CASE_LAYOUTS: Dict[str, CaseLayout] = {
    "add": CaseLayout("add_case", "add_cases", (
        _field("size_t", "count", "count"),
        _field("uint32_t", "lhs", "lhs", form="words", array="max_limbs"),
        _field("uint32_t", "rhs", "rhs", form="words", array="max_limbs"),
        _field("uint32_t", "result", "result", form="words", array="max_limbs"),
        _field("uint32_t", "carry", "carry"),
    )),
    "sub": CaseLayout("sub_case", "sub_cases", (
        _field("size_t", "count", "count"),
        _field("uint32_t", "lhs", "lhs", form="words", array="max_limbs"),
        _field("uint32_t", "rhs", "rhs", form="words", array="max_limbs"),
        _field("uint32_t", "result", "result", form="words", array="max_limbs"),
        _field("uint32_t", "borrow", "borrow"),
    )),
    "compare": CaseLayout("compare_case", "compare_cases", (
        _field("size_t", "count", "count"),
        _field("uint32_t", "lhs", "lhs", form="words", array="max_limbs"),
        _field("uint32_t", "rhs", "rhs", form="words", array="max_limbs"),
        _field("int", "result", "result"),
    )),
    "nonzero": CaseLayout("nonzero_case", "nonzero_cases", (
        _field("size_t", "count", "count"),
        _field("uint32_t", "value", "value", form="words", array="max_limbs"),
        _field("uint32_t", "result", "result"),
    )),
    "bit_mask": CaseLayout("bit_mask_case", "bit_mask_cases", (
        _field("size_t", "count", "count"),
        _field("uint32_t", "value", "value", form="words", array="max_limbs"),
        _field("size_t", "bit", "bit"),
        _field("uint32_t", "result", "result", form="word"),
    )),
    "select": CaseLayout("select_case", "select_cases", (
        _field("size_t", "count", "count"),
        _field("uint32_t", "lhs", "lhs", form="words", array="max_limbs"),
        _field("uint32_t", "rhs", "rhs", form="words", array="max_limbs"),
        _field("uint32_t", "mask", "mask", form="word"),
        _field("uint32_t", "result", "result", form="words", array="max_limbs"),
    )),
    "mul": CaseLayout("mul_case", "mul_cases", (
        _field("size_t", "count", "count"),
        _field("uint32_t", "lhs", "lhs", form="words", array="max_limbs"),
        _field("uint32_t", "rhs", "rhs", form="words", array="max_limbs"),
        _field("uint32_t", "result", "result", form="words", array="max_mul_limbs"),
    )),
    "inverse": CaseLayout("inverse_case", "inverse_cases", (
        _field("uint32_t", "value", "value", form="word"),
        _field("uint32_t", "result", "result", form="word"),
    )),
    "cond_sub_high": CaseLayout("cond_sub_high_case", "cond_sub_high_cases", (
        _field("size_t", "count", "count"),
        _field("uint32_t", "value", "value", form="words", array="max_value_limbs"),
        _field("uint32_t", "modulus", "modulus", form="words", array="max_limbs"),
        _field("uint32_t", "result", "result", form="words", array="max_value_limbs"),
    )),
    "reduce_once": CaseLayout("reduce_once_case", "reduce_once_cases", (
        _field("size_t", "count", "count"),
        _field("uint32_t", "value", "value", form="words", array="max_limbs"),
        _field("uint32_t", "modulus", "modulus", form="words", array="max_limbs"),
        _field("uint32_t", "result", "result", form="words", array="max_limbs"),
    )),
    "mod_add": CaseLayout("mod_add_case", "mod_add_cases", (
        _field("size_t", "count", "count"),
        _field("uint32_t", "lhs", "lhs", form="words", array="max_limbs"),
        _field("uint32_t", "rhs", "rhs", form="words", array="max_limbs"),
        _field("uint32_t", "modulus", "modulus", form="words", array="max_limbs"),
        _field("uint32_t", "result", "result", form="words", array="max_limbs"),
    )),
    "mod_sub": CaseLayout("mod_sub_case", "mod_sub_cases", (
        _field("size_t", "count", "count"),
        _field("uint32_t", "lhs", "lhs", form="words", array="max_limbs"),
        _field("uint32_t", "rhs", "rhs", form="words", array="max_limbs"),
        _field("uint32_t", "modulus", "modulus", form="words", array="max_limbs"),
        _field("uint32_t", "result", "result", form="words", array="max_limbs"),
    )),
    "from_bytes": CaseLayout("from_bytes_case", "from_bytes_cases", (
        _field("size_t", "count", "count"),
        _field("size_t", "bytes", "bytes"),
        _field("byte_t", "data", "data", form="bytes", array="max_bytes"),
        _field("uint32_t", "result", "result", form="words", array="max_limbs"),
    )),
    "to_bytes": CaseLayout("to_bytes_case", "to_bytes_cases", (
        _field("size_t", "count", "count"),
        _field("size_t", "bytes", "bytes"),
        _field("uint32_t", "value", "value", form="words", array="max_limbs"),
        _field("byte_t", "result", "result", form="bytes", array="max_bytes"),
    )),
}


def _error(case: VectorCase, message: str) -> VectorGenerationError:
    return VectorGenerationError(f"{case.op} vector on line {case.line}: {message}")


def _expect_length(case: VectorCase, key: str, expected: int) -> None:
    fields = case.fields
    value = fields[key]
    assert isinstance(value, list)
    if len(value) != expected:
        raise _error(case, f"field {key} has {len(value)} entries, expected {expected}")


def _limb_value(limbs: Sequence[int]) -> int:
    value = 0
    for limb in reversed(limbs):
        value = (value << 32) | limb
    return value


def _parse_scalar(raw: str, case: VectorCase, key: str) -> int:
    if _SCALAR_RE.fullmatch(raw) is None:
        raise _error(case, f"field {key} is not a decimal integer: {raw!r}")
    return int(raw, 10)


def _parse_words(raw: str, case: VectorCase, key: str) -> List[int]:
    if raw == "":
        return []
    values: List[int] = []
    for token in raw.split(","):
        if _WORD_RE.fullmatch(token) is None:
            raise _error(case, f"field {key} has an invalid 32-bit word: {token!r}")
        value = int(token, 16)
        if value > WORD_MASK:
            raise _error(case, f"field {key} has an out-of-range 32-bit word: {token!r}")
        values.append(value)
    return values


def _parse_bytes(raw: str, case: VectorCase, key: str) -> List[int]:
    if raw == "":
        return []
    values: List[int] = []
    for token in raw.split(","):
        if _BYTE_RE.fullmatch(token) is None:
            raise _error(case, f"field {key} has an invalid byte: {token!r}")
        value = int(token, 16)
        if value > 0xff:
            raise _error(case, f"field {key} has an out-of-range byte: {token!r}")
        values.append(value)
    return values


def validate_case(case: VectorCase) -> None:
    fields = case.fields
    op = case.op
    count = fields.get("count")
    if count is not None:
        assert isinstance(count, int)
        if count < 1 or count > CT_MAX_LIMBS:
            raise _error(case, f"count={count} is outside 1..{CT_MAX_LIMBS}")

    if op in ("add", "sub"):
        assert isinstance(count, int)
        for key in ("lhs", "rhs", "result"):
            _expect_length(case, key, count)
        flag = fields["carry" if op == "add" else "borrow"]
        if flag not in (0, 1):
            raise _error(case, f"{op} flag must be 0 or 1")
    elif op == "compare":
        assert isinstance(count, int)
        for key in ("lhs", "rhs"):
            _expect_length(case, key, count)
        if fields["result"] not in (-1, 0, 1):
            raise _error(case, "compare result must be -1, 0 or 1")
    elif op == "nonzero":
        assert isinstance(count, int)
        _expect_length(case, "value", count)
        if fields["result"] not in (0, 1):
            raise _error(case, "nonzero result must be 0 or 1")
    elif op == "bit_mask":
        assert isinstance(count, int)
        _expect_length(case, "value", count)
        bit = fields["bit"]
        assert isinstance(bit, int)
        if bit < 0 or bit >= 32 * count:
            raise _error(case, f"bit={bit} is outside 0..{32 * count - 1}")
        _expect_length(case, "result", 1)
        result = fields["result"][0]
        if result not in (0, WORD_MASK):
            raise _error(case, "bit_mask result must be 0 or 0xffffffff")
    elif op == "select":
        assert isinstance(count, int)
        for key in ("lhs", "rhs", "result"):
            _expect_length(case, key, count)
        _expect_length(case, "mask", 1)
    elif op == "mul":
        assert isinstance(count, int)
        for key in ("lhs", "rhs"):
            _expect_length(case, key, count)
        _expect_length(case, "result", 2 * count)
    elif op == "inverse":
        _expect_length(case, "value", 1)
        _expect_length(case, "result", 1)
        value = fields["value"][0]
        result = fields["result"][0]
        if value % 2 != 1:
            raise _error(case, "inverse input must be odd")
        if result % 2 != 1 or (value * result) % (1 << 32) != 1:
            raise _error(case, "inverse result does not satisfy value * result == 1 mod 2^32")
    elif op in ("cond_sub_high", "reduce_once"):
        assert isinstance(count, int)
        _expect_length(case, "modulus", count)
        if _limb_value(fields["modulus"]) == 0:
            raise _error(case, "modulus must be non-zero")
        value_length = count + 1 if op == "cond_sub_high" else count
        _expect_length(case, "value", value_length)
        _expect_length(case, "result", value_length)
    elif op in ("mod_add", "mod_sub"):
        assert isinstance(count, int)
        for key in ("lhs", "rhs", "modulus", "result"):
            _expect_length(case, key, count)
        modulus = _limb_value(fields["modulus"])
        lhs = _limb_value(fields["lhs"])
        rhs = _limb_value(fields["rhs"])
        result = _limb_value(fields["result"])
        if modulus == 0:
            raise _error(case, "modulus must be non-zero")
        if lhs >= modulus or rhs >= modulus:
            raise _error(case, "operands must be smaller than the modulus")
        expected = (lhs + rhs) % modulus if op == "mod_add" else (lhs - rhs) % modulus
        if result != expected:
            raise _error(case, f"result {result:#x} does not equal the expected {expected:#x}")
    elif op == "from_bytes":
        assert isinstance(count, int)
        byte_count = fields["bytes"]
        assert isinstance(byte_count, int)
        if byte_count < 0:
            raise _error(case, "bytes must be non-negative")
        _expect_length(case, "data", byte_count)
        _expect_length(case, "result", count)
    elif op == "to_bytes":
        assert isinstance(count, int)
        byte_count = fields["bytes"]
        assert isinstance(byte_count, int)
        if byte_count < 0:
            raise _error(case, "bytes must be non-negative")
        _expect_length(case, "value", count)
        _expect_length(case, "result", byte_count)
    else:
        raise AssertionError(f"unhandled operation {op}")


def parse_vectors(text: str) -> List[VectorCase]:
    lines = text.splitlines()
    if not lines:
        raise VectorGenerationError("Lean generator produced no output")
    if lines[0] != HEADER_LINE:
        raise VectorGenerationError(
            f"unexpected first line from Lean generator: {lines[0]!r}; expected {HEADER_LINE!r}")
    cases: List[VectorCase] = []
    for line_no, line in enumerate(lines[1:], start=2):
        if line == "":
            raise VectorGenerationError(f"empty vector line at line {line_no}")
        tokens = line.split("\t")
        op = tokens[0]
        if op not in SCHEMA:
            raise VectorGenerationError(f"unknown operation {op!r} on vector line {line_no}")
        case = VectorCase(op, {}, line_no)
        for token in tokens[1:]:
            if "=" not in token:
                raise VectorGenerationError(f"malformed field {token!r} on vector line {line_no}")
            key, raw = token.split("=", 1)
            if key in case.fields:
                raise VectorGenerationError(f"duplicate field {key!r} on vector line {line_no}")
            if key not in SCHEMA[op]:
                raise VectorGenerationError(f"unexpected field {key!r} for {op} on line {line_no}")
            kind = SCHEMA[op][key]
            if kind == SCALAR:
                case.fields[key] = _parse_scalar(raw, case, key)
            elif kind == WORDS:
                case.fields[key] = _parse_words(raw, case, key)
            elif kind == BYTES:
                case.fields[key] = _parse_bytes(raw, case, key)
            else:
                raise AssertionError(f"unknown field kind {kind}")
        missing = [key for key in SCHEMA[op] if key not in case.fields]
        if missing:
            raise VectorGenerationError(
                f"missing field(s) {', '.join(missing)} for {op} on vector line {line_no}")
        validate_case(case)
        cases.append(case)
    for op in SCHEMA:
        if not any(case.op == op for case in cases):
            raise VectorGenerationError(f"Lean generator emitted no vectors for {op}")
    return cases


def _word(value: int) -> str:
    return f"0x{value:08x}u"


def _byte(value: int) -> str:
    return f"0x{value:02x}"


def _word_array(values: Sequence[int], size: int) -> str:
    padded = list(values) + [0] * (size - len(values))
    return "{" + ", ".join(_word(value) for value in padded) + "}"


def _byte_array(values: Sequence[int], size: int) -> str:
    padded = list(values) + [0] * (size - len(values))
    return "{" + ", ".join(_byte(value) for value in padded) + "}"


def _render_field(case: VectorCase, field: HeaderField, array_sizes: Dict[str, int]) -> str:
    value = case.fields[field.source]
    if field.form == "scalar":
        return str(value)
    if field.form == "word":
        assert isinstance(value, list)
        return _word(value[0])
    assert field.array is not None
    size = array_sizes[field.array]
    assert isinstance(value, list)
    if field.form == "words":
        return _word_array(value, size)
    if field.form == "bytes":
        return _byte_array(value, size)
    raise AssertionError(f"unknown field form {field.form}")


def _render_layout(layout: CaseLayout, cases: Sequence[VectorCase],
                   array_sizes: Dict[str, int]) -> List[str]:
    lines = [f"struct {layout.struct_name} {{"]
    for field in layout.fields:
        if field.array is not None:
            lines.append(f"    {field.cpp_type} {field.name}[{field.array}];")
        else:
            lines.append(f"    {field.cpp_type} {field.name};")
    lines.append("};")
    lines.append(f"static const {layout.struct_name} {layout.array_name}[] = {{")
    for case in cases:
        entries = ", ".join(_render_field(case, field, array_sizes) for field in layout.fields)
        lines.append(f"    {{{entries}}},")
    lines.append("};")
    lines.append("")
    return lines


def render_header(cases: Sequence[VectorCase]) -> str:
    cases_by_op: Dict[str, List[VectorCase]] = {op: [] for op in SCHEMA}
    for case in cases:
        cases_by_op[case.op].append(case)
    max_bytes = max(
        [int(case.fields["bytes"]) for case in cases if "bytes" in case.fields] + [1])
    array_sizes = {
        "max_limbs": CT_MAX_LIMBS,
        "max_value_limbs": CT_MAX_LIMBS + 1,
        "max_mul_limbs": 2 * CT_MAX_LIMBS,
        "max_bytes": max_bytes,
    }
    lines = [
        "// Generated by scripts/generate_ct_arith_vectors.py from",
        "// formal/NexusForce/Conformance/Generate.lean. Do not edit by hand.",
        "// This header is a conformance bridge, not a refinement proof.",
        "#ifndef NEFORCE_TEST_CT_ARITH_VECTORS_HPP__",
        "#define NEFORCE_TEST_CT_ARITH_VECTORS_HPP__",
        "",
        "#include <NeForce/core/typeinfo/types.hpp>",
        "",
        "namespace test_ct_arith_vectors {",
        "",
        "using neforce::byte_t;",
        "using neforce::size_t;",
        "using neforce::uint32_t;",
        "",
        f"static constexpr size_t max_limbs = {CT_MAX_LIMBS};",
        f"static constexpr size_t max_value_limbs = {CT_MAX_LIMBS + 1};",
        f"static constexpr size_t max_mul_limbs = {2 * CT_MAX_LIMBS};",
        f"static constexpr size_t max_bytes = {max_bytes};",
        "",
    ]
    for op in SCHEMA:
        lines.extend(_render_layout(CASE_LAYOUTS[op], cases_by_op[op], array_sizes))
    lines.extend([
        "}  // namespace test_ct_arith_vectors",
        "",
        "#endif  // NEFORCE_TEST_CT_ARITH_VECTORS_HPP__",
        "",
    ])
    return "\n".join(lines)


def canonical_header(text: str) -> str:
    """Compare generated content independently of layout.

    The checked-in headers are clang-formatted.  The formatter changes
    whitespace and can split long string literals into adjacent literals.
    Comments and layout are therefore ignored, and adjacent string literals
    are concatenated before comparison.
    """

    length = len(text)

    def skip_trivia(position: int) -> int:
        while position < length:
            current = text[position]
            if current.isspace():
                position += 1
                continue
            if current == "/" and position + 1 < length:
                following = text[position + 1]
                if following == "/":
                    position += 2
                    while position < length and text[position] != "\n":
                        position += 1
                    continue
                if following == "*":
                    position += 2
                    while position + 1 < length and not (
                            text[position] == "*" and text[position + 1] == "/"):
                        position += 1
                    position = min(position + 2, length)
                    continue
            break
        return position

    result: List[str] = []
    index = 0
    while True:
        index = skip_trivia(index)
        if index >= length:
            break
        char = text[index]
        if char == "\"":
            content: List[str] = []
            while index < length and text[index] == "\"":
                index += 1
                while index < length:
                    current = text[index]
                    if current == "\\" and index + 1 < length:
                        content.append(current)
                        content.append(text[index + 1])
                        index += 2
                        continue
                    if current == "\"":
                        index += 1
                        break
                    content.append(current)
                    index += 1
                index = skip_trivia(index)
            result.append("\"")
            result.extend(content)
            result.append("\"")
            continue
        if char == "'":
            result.append(char)
            index += 1
            while index < length:
                current = text[index]
                result.append(current)
                index += 1
                if current == "\\" and index < length:
                    result.append(text[index])
                    index += 1
                    continue
                if current == "'":
                    break
            continue
        result.append(char)
        index += 1
    return "".join(result)


def _resolve_path(path: Path) -> Path:
    path = path.expanduser()
    if not path.is_absolute():
        path = Path.cwd() / path
    return path


def _find_lake(explicit: Optional[Path]) -> Path:
    if explicit is not None:
        candidate = _resolve_path(explicit)
        if candidate.is_file():
            return candidate
        found = shutil.which(str(explicit))
        if found is not None:
            return Path(found)
        raise VectorGenerationError(
            f"lake executable not found at {candidate}; install Lean via elan or pass a valid --lake path")
    found = shutil.which("lake")
    if found is not None:
        return Path(found)
    elan_lake = Path.home() / ".elan" / "bin" / ("lake.exe" if os.name == "nt" else "lake")
    if elan_lake.is_file():
        return elan_lake
    raise VectorGenerationError(
        "Lean's lake executable was not found; install the Lean toolchain with elan, add "
        "~/.elan/bin to PATH, or pass --lake /path/to/lake")


def _run_lean(lake: Path, lean_file: Path, cache_dir: Optional[Path]) -> str:
    if not lean_file.is_file():
        raise VectorGenerationError(f"Lean vector generator not found: {lean_file}")
    env = os.environ.copy()
    if cache_dir is not None:
        env["XDG_CACHE_HOME"] = str(cache_dir)
    elif not env.get("XDG_CACHE_HOME") and DEFAULT_CACHE_DIR.is_dir():
        env["XDG_CACHE_HOME"] = str(DEFAULT_CACHE_DIR)
    command = [str(lake), "env", "lean", "--run", str(lean_file)]
    try:
        process = subprocess.run(
            command,
            cwd=str(FORMAL_DIR),
            env=env,
            capture_output=True,
            text=True,
            encoding="utf-8",
            check=False,
        )
    except OSError as exc:
        raise VectorGenerationError(f"failed to start Lean via {lake}: {exc}") from exc
    if process.stderr.strip():
        sys.stderr.write(process.stderr)
    if process.returncode != 0:
        details = process.stdout.strip() or "(Lean printed no stdout)"
        raise VectorGenerationError(
            f"Lean vector generator failed with exit code {process.returncode}:\n{details}")
    return process.stdout


def _display(path: Path) -> str:
    try:
        return path.relative_to(REPO_ROOT).as_posix()
    except ValueError:
        return str(path)


def parse_args(argv: Optional[Sequence[str]]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--check",
        action="store_true",
        help="verify that the generated header is up to date without writing it")
    parser.add_argument(
        "--output",
        type=Path,
        default=DEFAULT_OUTPUT,
        help=f"generated C++ header path (default: {DEFAULT_OUTPUT.relative_to(REPO_ROOT)})")
    parser.add_argument(
        "--lean-file",
        type=Path,
        default=DEFAULT_LEAN_FILE,
        help=f"Lean vector generator (default: {DEFAULT_LEAN_FILE.relative_to(REPO_ROOT)})")
    parser.add_argument(
        "--lake",
        type=Path,
        default=None,
        help="lake executable; automatically discovered from PATH or ~/.elan/bin when omitted")
    parser.add_argument(
        "--cache-dir",
        type=Path,
        default=None,
        help="value for XDG_CACHE_HOME (defaults to the existing .tmp/lean-mathlib/.cache or the environment)")
    return parser.parse_args(argv)


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = parse_args(argv)
    try:
        lake = _find_lake(args.lake)
        lean_file = _resolve_path(args.lean_file)
        output = _resolve_path(args.output)
        cache_dir = _resolve_path(args.cache_dir) if args.cache_dir is not None else None
        output_text = render_header(parse_vectors(_run_lean(lake, lean_file, cache_dir)))
    except VectorGenerationError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    if args.check:
        if not output.is_file():
            print(f"error: generated header is missing: {_display(output)}", file=sys.stderr)
            print("run: python3 scripts/generate_ct_arith_vectors.py", file=sys.stderr)
            return 1
        if canonical_header(output.read_text(encoding="utf-8")) != canonical_header(output_text):
            print(f"error: generated header is out of date: {_display(output)}", file=sys.stderr)
            print("run: python3 scripts/generate_ct_arith_vectors.py", file=sys.stderr)
            return 1
        print(f"ct_arith conformance vectors: PASS ({_display(output)})")
        return 0

    if output.is_file() and canonical_header(output.read_text(encoding="utf-8")) == canonical_header(output_text):
        print(f"ct_arith conformance vectors unchanged: {_display(output)}")
        return 0
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("w", encoding="utf-8", newline="\n") as stream:
        stream.write(output_text)
    print(f"wrote {_display(output)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
