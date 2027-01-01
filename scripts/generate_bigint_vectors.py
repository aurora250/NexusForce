#!/usr/bin/env python3
"""Generate the C++ conformance vector header from the Lean bigint model.

The script runs
``lake env lean --run formal/NexusForce/Conformance/GenerateBigInt.lean``,
validates the emitted TSV stream and writes
``tests/unit/core/crypto/test_bigint_conformance_vectors.hpp``.  Run with
``--check`` to verify that the committed header content is up to date without
modifying it; layout and whitespace changes, such as those made by a formatter,
are ignored.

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
DEFAULT_LEAN_FILE = FORMAL_DIR / "NexusForce" / "Conformance" / "GenerateBigInt.lean"
DEFAULT_OUTPUT = REPO_ROOT / "tests" / "unit" / "core" / "crypto" / "test_bigint_conformance_vectors.hpp"
DEFAULT_CACHE_DIR = REPO_ROOT / ".tmp" / "lean-mathlib" / ".cache"

HEADER_LINE = "# nexusforce-bigint-conformance v1"
MAX_UINT64 = (1 << 64) - 1

ERROR_NAMES = frozenset({
    "inputTooLarge",
    "outputTooLarge",
    "outputTooSmall",
    "fixedLengthOutOfRange",
    "addOverflow",
    "subUnderflow",
    "mulOverflow",
    "shlOverflow",
    "divisionByZero",
    "modulusZero",
})

# The public C++ API reports these categories only as value_exception, so these
# sets are used to validate the Lean generator output, not by the C++ test.
ALLOWED_ERRORS: Dict[str, frozenset[str]] = {
    "add": frozenset({"addOverflow"}),
    "sub": frozenset({"subUnderflow"}),
    "mul": frozenset({"mulOverflow"}),
    "shl": frozenset({"shlOverflow"}),
    "divmod": frozenset({"divisionByZero"}),
    "mod": frozenset({"modulusZero"}),
    "modadd": frozenset({"modulusZero"}),
    "modsub": frozenset({"modulusZero"}),
    "modmul": frozenset({"modulusZero"}),
    "modexp": frozenset({"modulusZero"}),
    "modexppublic": frozenset({"modulusZero"}),
    "modinverse": frozenset({"modulusZero"}),
    "frombytes": frozenset({"inputTooLarge"}),
    "tobytes": frozenset({"outputTooSmall", "outputTooLarge"}),
    "tofixedbytes": frozenset({"fixedLengthOutOfRange"}),
}

_FIELD_RE = re.compile(r"([a-z_]+)=(.*)", re.DOTALL)
_DECIMAL_RE = re.compile(r"[0-9]+")
_INT32_RE = re.compile(r"-?[0-9]+")
_HEX_BYTES_RE = re.compile(r"(?:[0-9a-f]{2})*")
_HEX_VALUE_RE = re.compile(r"(?:[0-9a-f]{2})+")


class VectorGenerationError(Exception):
    """Raised when the Lean output or the generated header cannot be produced."""


@dataclass(frozen=True)
class Field:
    name: str
    form: str


@dataclass(frozen=True)
class CaseLayout:
    name: str
    fields: Tuple[Field, ...]


@dataclass
class VectorCase:
    op: str
    fields: Dict[str, str]
    line: int


def _field(name: str, form: str) -> Field:
    return Field(name, form)


_STATUS = _field("status", "status")
_ERROR = _field("error", "error")
_VALUE_RESULT = _field("result", "value_or_none")
_BYTES_RESULT = _field("result", "bytes_or_none")

LAYOUTS: Tuple[CaseLayout, ...] = (
    CaseLayout("fromu64", (_field("value", "uint64"), _field("result", "value"))),
    CaseLayout("properties", (
        _field("x", "value"),
        _field("is_zero", "bool"),
        _field("is_odd", "bool"),
        _field("bit_length", "uint64"),
    )),
    CaseLayout("bit", (
        _field("x", "value"),
        _field("index", "uint64"),
        _field("result", "bool"),
    )),
    CaseLayout("compare", (
        _field("a", "value"),
        _field("b", "value"),
        _field("result", "int32"),
    )),
    CaseLayout("add", (
        _field("a", "value"), _field("b", "value"), _STATUS, _VALUE_RESULT, _ERROR,
    )),
    CaseLayout("sub", (
        _field("a", "value"), _field("b", "value"), _STATUS, _VALUE_RESULT, _ERROR,
    )),
    CaseLayout("mul", (
        _field("a", "value"), _field("b", "value"), _STATUS, _VALUE_RESULT, _ERROR,
    )),
    CaseLayout("shl", (
        _field("a", "value"), _field("bits", "uint64"), _STATUS, _VALUE_RESULT, _ERROR,
    )),
    CaseLayout("shr", (
        _field("a", "value"), _field("bits", "uint64"), _field("result", "value"),
    )),
    CaseLayout("divmod", (
        _field("a", "value"), _field("b", "value"), _STATUS,
        _field("quotient", "value_or_none"), _field("remainder", "value_or_none"), _ERROR,
    )),
    CaseLayout("mod", (
        _field("a", "value"), _field("modulus", "value"), _STATUS, _VALUE_RESULT, _ERROR,
    )),
    CaseLayout("modadd", (
        _field("a", "value"), _field("b", "value"), _field("modulus", "value"),
        _STATUS, _VALUE_RESULT, _ERROR,
    )),
    CaseLayout("modsub", (
        _field("a", "value"), _field("b", "value"), _field("modulus", "value"),
        _STATUS, _VALUE_RESULT, _ERROR,
    )),
    CaseLayout("modmul", (
        _field("a", "value"), _field("b", "value"), _field("modulus", "value"),
        _STATUS, _VALUE_RESULT, _ERROR,
    )),
    CaseLayout("modexp", (
        _field("base", "value"), _field("exponent", "value"), _field("modulus", "value"),
        _STATUS, _VALUE_RESULT, _ERROR,
    )),
    CaseLayout("modexppublic", (
        _field("base", "value"), _field("exponent", "value"), _field("modulus", "value"),
        _STATUS, _VALUE_RESULT, _ERROR,
    )),
    CaseLayout("modinverse", (
        _field("a", "value"), _field("modulus", "value"), _STATUS, _VALUE_RESULT, _ERROR,
    )),
    CaseLayout("conditional_assign", (
        _field("x", "value"), _field("other", "value"), _field("condition", "bool"),
        _field("result", "value"),
    )),
    CaseLayout("clear", (_field("x", "value"), _field("result", "value"))),
    CaseLayout("frombytes", (
        _field("data", "bytes"), _field("big_endian", "bool"),
        _STATUS, _VALUE_RESULT, _ERROR,
    )),
    CaseLayout("tobytes", (
        _field("x", "value"), _field("length", "uint64"), _field("big_endian", "bool"),
        _STATUS, _BYTES_RESULT, _ERROR,
    )),
    CaseLayout("tofixedbytes", (
        _field("x", "value"), _field("length", "uint64"), _field("big_endian", "bool"),
        _STATUS, _BYTES_RESULT, _ERROR,
    )),
)

LAYOUT_BY_OP: Dict[str, CaseLayout] = {layout.name: layout for layout in LAYOUTS}

CPP_TYPES: Dict[str, str] = {
    "uint64": "uint64_t",
    "int32": "int32_t",
    "bool": "bool",
    "status": "case_status",
    "error": "const char*",
    "value": "const char*",
    "bytes": "const char*",
    "value_or_none": "const char*",
    "bytes_or_none": "const char*",
}


def _field_label(op: str, name: str, line: int) -> str:
    return f"line {line}: {op}.{name}"


def _fail(op: str, name: str, line: int, message: str) -> None:
    raise VectorGenerationError(f"invalid vector at {_field_label(op, name, line)}: {message}")


def _validate_optional_field(op: str, field: Field, text: str, status: Optional[str],
                             line: int) -> None:
    if status is None:
        _fail(op, field.name, line, "optional result field without a status field")
    if status != "ok":
        if text != "none":
            _fail(op, field.name, line, f"status={status} requires the value \"none\"")
        return
    if text == "none":
        _fail(op, field.name, line, "status=ok requires a value")
    _validate_value(op, field, text, line)


def _validate_value(op: str, field: Field, text: str, line: int) -> None:
    if field.form in {"bytes", "bytes_or_none"}:
        if _HEX_BYTES_RE.fullmatch(text) is None:
            _fail(op, field.name, line, "expected an even-length lowercase hexadecimal byte string")
        return
    if _HEX_VALUE_RE.fullmatch(text) is None:
        _fail(op, field.name, line, "expected an even-length lowercase hexadecimal value")


def _validate_field(op: str, field: Field, text: str, status: Optional[str], line: int) -> None:
    form = field.form
    if form == "uint64":
        if _DECIMAL_RE.fullmatch(text) is None or int(text) > MAX_UINT64:
            _fail(op, field.name, line, "expected an unsigned 64-bit decimal integer")
    elif form == "int32":
        if _INT32_RE.fullmatch(text) is None:
            _fail(op, field.name, line, "expected a signed 32-bit decimal integer")
        if not -(1 << 31) <= int(text) < (1 << 31):
            _fail(op, field.name, line, "integer is outside the signed 32-bit range")
    elif form == "bool":
        if text not in {"0", "1"}:
            _fail(op, field.name, line, "expected 0 or 1")
    elif form == "status":
        if text not in {"ok", "error", "none"}:
            _fail(op, field.name, line, "expected ok, error or none")
    elif form == "error":
        if text != "none" and text not in ERROR_NAMES:
            _fail(op, field.name, line, "unknown BigIntError category")
    elif form in {"value", "bytes"}:
        _validate_value(op, field, text, line)
    elif form in {"value_or_none", "bytes_or_none"}:
        _validate_optional_field(op, field, text, status, line)
    else:
        raise VectorGenerationError(f"unknown field form {form!r} for {op}.{field.name}")


def _validate_status(op: str, layout: CaseLayout, fields: Dict[str, str], line: int) -> None:
    if not any(field.form == "status" for field in layout.fields):
        return
    status = fields["status"]
    error = fields["error"]
    if status == "ok":
        if error != "none":
            _fail(op, "error", line, "status=ok requires error=none")
    elif status == "error":
        if error == "none" or error not in ERROR_NAMES:
            _fail(op, "error", line, "status=error requires a BigIntError category")
        allowed = ALLOWED_ERRORS.get(op, frozenset())
        if error not in allowed:
            _fail(op, "error", line, f"category {error} is not an error of {op}")
    elif status == "none":
        if error != "none":
            _fail(op, "error", line, "status=none requires error=none")
        if op != "modinverse":
            _fail(op, "status", line, "status=none is only valid for modinverse")


def parse_vectors(text: str) -> Dict[str, List[VectorCase]]:
    lines = text.splitlines()
    if not lines or lines[0] != HEADER_LINE:
        raise VectorGenerationError(
            f"Lean output does not start with the expected header line {HEADER_LINE!r}")

    cases_by_op: Dict[str, List[VectorCase]] = {layout.name: [] for layout in LAYOUTS}
    for line_number, line in enumerate(lines[1:], start=2):
        if not line:
            raise VectorGenerationError(f"unexpected blank line at line {line_number}")
        parts = line.split("\t")
        op = parts[0]
        layout = LAYOUT_BY_OP.get(op)
        if layout is None:
            raise VectorGenerationError(f"unknown vector operation {op!r} at line {line_number}")

        fields: Dict[str, str] = {}
        for item in parts[1:]:
            match = _FIELD_RE.fullmatch(item)
            if match is None:
                raise VectorGenerationError(
                    f"line {line_number}: expected key=value field, got {item!r}")
            key, value = match.group(1), match.group(2)
            if key in fields:
                raise VectorGenerationError(
                    f"line {line_number}: duplicate field {key!r} for {op}")
            fields[key] = value

        expected = [field.name for field in layout.fields]
        actual = list(fields)
        if actual != expected:
            missing = [name for name in expected if name not in fields]
            extra = [name for name in actual if name not in expected]
            detail = []
            if missing:
                detail.append("missing " + ", ".join(missing))
            if extra:
                detail.append("unexpected " + ", ".join(extra))
            if not missing and not extra:
                detail.append("wrong field order")
            raise VectorGenerationError(
                f"line {line_number}: {op} fields do not match the schema ({'; '.join(detail)})")

        status = fields.get("status")
        for field in layout.fields:
            _validate_field(op, field, fields[field.name], status, line_number)
        _validate_status(op, layout, fields, line_number)
        cases_by_op[op].append(VectorCase(op, fields, line_number))

    for layout in LAYOUTS:
        if not cases_by_op[layout.name]:
            raise VectorGenerationError(f"Lean output contains no {layout.name} vectors")
    return cases_by_op


def _render_literal(field: Field, text: str) -> str:
    form = field.form
    if form == "uint64":
        return f"{int(text)}ULL"
    if form == "int32":
        return str(int(text))
    if form == "bool":
        return "true" if text == "1" else "false"
    if form == "status":
        return f"case_status::{text}"
    return f'"{text}"'


def render_header(cases_by_op: Dict[str, List[VectorCase]]) -> str:
    lines = [
        "// Generated by scripts/generate_bigint_vectors.py from",
        "// formal/NexusForce/Conformance/GenerateBigInt.lean. Do not edit by hand.",
        "// This header is a conformance bridge, not a refinement proof.",
        "//",
        "// The public bigint API exposes no limb-width accessor and reports every",
        "// failure as value_exception. These vectors compare values, bytes,",
        "// success/failure and optional emptiness only; the Lean error category is",
        "// retained in the error field for traceability.",
        "#ifndef NEFORCE_TEST_BIGINT_CONFORMANCE_VECTORS_HPP__",
        "#define NEFORCE_TEST_BIGINT_CONFORMANCE_VECTORS_HPP__",
        "",
        "#include <NeForce/core/typeinfo/types.hpp>",
        "",
        "namespace test_bigint_conformance_vectors {",
        "",
        "using neforce::int32_t;",
        "using neforce::uint32_t;",
        "using neforce::uint64_t;",
        "",
        "enum class case_status : uint32_t {",
        "    ok = 0,",
        "    error = 1,",
        "    none = 2,",
        "};",
        "",
    ]
    for layout in LAYOUTS:
        cases = cases_by_op[layout.name]
        lines.append(f"// {layout.name}: {len(cases)} cases")
        lines.append(f"struct {layout.name}_case {{")
        for field in layout.fields:
            lines.append(f"    {CPP_TYPES[field.form]} {field.name};")
        lines.append("};")
        lines.append(f"static const {layout.name}_case {layout.name}_cases[] = {{")
        for case in cases:
            values = ", ".join(_render_literal(field, case.fields[field.name]) for field in layout.fields)
            lines.append(f"    {{{values}}},")
        lines.append("};")
        lines.append("")
    lines.extend([
        "}  // namespace test_bigint_conformance_vectors",
        "",
        "#endif  // NEFORCE_TEST_BIGINT_CONFORMANCE_VECTORS_HPP__",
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
        detail = [f"Lean vector generator failed with exit code {process.returncode}"]
        if process.stderr.strip():
            detail.append("Lean diagnostics:\n" + process.stderr.strip())
        if process.stdout.strip():
            detail.append("Lean stdout:\n" + process.stdout.strip())
        raise VectorGenerationError("\n".join(detail))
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
        cases_by_op = parse_vectors(_run_lean(lake, lean_file, cache_dir))
        output_text = render_header(cases_by_op)
    except VectorGenerationError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    if args.check:
        if not output.is_file():
            print(f"error: generated header is missing: {_display(output)}", file=sys.stderr)
            print("run: python3 scripts/generate_bigint_vectors.py", file=sys.stderr)
            return 1
        if canonical_header(output.read_text(encoding="utf-8")) != canonical_header(output_text):
            print(f"error: generated header is out of date: {_display(output)}", file=sys.stderr)
            print("run: python3 scripts/generate_bigint_vectors.py", file=sys.stderr)
            return 1
        count = sum(len(cases) for cases in cases_by_op.values())
        print(f"bigint conformance vectors: PASS ({count} cases, {_display(output)})")
        return 0

    if output.is_file() and canonical_header(output.read_text(encoding="utf-8")) == canonical_header(output_text):
        count = sum(len(cases) for cases in cases_by_op.values())
        print(f"bigint conformance vectors unchanged: {_display(output)} ({count} cases)")
        return 0
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("w", encoding="utf-8", newline="\n") as stream:
        stream.write(output_text)
    count = sum(len(cases) for cases in cases_by_op.values())
    print(f"wrote {_display(output)} ({count} cases)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
