#!/usr/bin/env python3
"""Proof-policy guard for the NexusForce Lean verification tree.

The script recursively scans ``formal/`` for ``.lean`` sources and rejects
proof escapes that would invalidate the implementation-level verification
claims.  It uses only the Python standard library and does not require a Lean
toolchain.

Policy (no uses are approved today):
  * ``sorry``, ``sorryAx``, ``admit``: unfinished proofs.
  * ``axiom``: unapproved axiom declarations.
  * ``unsafe``, ``unsafeCast``: unsafe definitions or casts.
  * ``implemented_by``: runtime implementation overrides.
  * ``native_decide``: native computation inside a security-critical proof.

Every proof under ``formal/`` belongs to the security-critical crypto
verification chain, so ``native_decide`` is rejected in all of them.  Generated
build artifacts and dependencies (``.lake`` and ``.git`` directories) are not
sources of this project and are skipped.

Before keywords are matched, the lexer masks line comments, nested block
comments, string and character literals, raw strings, and escaped identifiers.
A policy token mentioned in a comment or a string literal is therefore not
reported, while code inside an interpolated ``s!"..."`` expression is still
checked.

Exit status is 0 when the tree passes the policy, and 1 when a violation is
found or when the guard cannot find any Lean source to check.
"""

from __future__ import annotations

import os
import re
import sys
from dataclasses import dataclass
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
FORMAL_ROOT = REPO_ROOT / "formal"

# Build output and dependency checkouts may contain thousands of upstream Lean
# files; only sources owned by this project are part of the proof policy.
SKIPPED_DIRECTORIES = {".lake", ".git"}

FORBIDDEN_TOKENS = {
    "sorry": "unfinished proof",
    "sorryAx": "axiom used by an unfinished proof",
    "admit": "unfinished proof",
    "axiom": "unapproved axiom declaration",
    "unsafe": "unsafe declaration or use",
    "unsafeCast": "unsafe cast",
    "implemented_by": "unapproved runtime implementation override",
    "native_decide": "native computation in a security-critical proof",
}

_TOKEN_RE = re.compile(
    r"(?<![\w'])(?P<token>"
    + "|".join(
        re.escape(token) for token in sorted(FORBIDDEN_TOKENS, key=len, reverse=True)
    )
    + r")(?![\w'])"
)

# A single-character Lean literal, including the common escaped forms.  This
# must be recognised before an unrelated double quote can be mistaken for the
# start of a string.
_CHAR_LITERAL_RE = re.compile(
    r"'(?:\\(?:u\{[0-9A-Fa-f]+\}|[xXuU][0-9A-Fa-f]{2,8}|.)|[^\\'\n\r])'"
)

_RAW_STRING_OPEN_RE = re.compile(r'r(#*)"')


def mask_lean_source(source: str) -> str:
    """Return ``source`` with comments and literals replaced by spaces.

    Newlines are preserved so offsets in the masked text map to the original
    line numbers.  Code inside interpolation expressions remains visible.
    """

    masked = list(source)
    length = len(source)

    def blank(start: int, end: int) -> None:
        for index in range(start, end):
            if masked[index] not in "\r\n":
                masked[index] = " "

    def at_token_boundary(index: int) -> bool:
        if index == 0:
            return True
        previous = source[index - 1]
        return not (previous.isalnum() or previous in "_'")

    def skip_block_comment(index: int) -> int:
        depth = 1
        index += 2
        while index < length and depth > 0:
            if source.startswith("/-", index):
                depth += 1
                index += 2
            elif source.startswith("-/", index):
                depth -= 1
                index += 2
            else:
                index += 1
        return index

    def skip_line_comment(index: int) -> int:
        while index < length and source[index] not in "\r\n":
            index += 1
        return index

    def skip_plain_string(index: int) -> int:
        index += 1
        while index < length:
            character = source[index]
            if character == "\\":
                index += 2
            elif character == '"':
                return index + 1
            else:
                index += 1
        return length

    def skip_raw_string(index: int) -> int:
        match = _RAW_STRING_OPEN_RE.match(source, index)
        if match is None:
            return index
        closing = '"' + match.group(1)
        end = source.find(closing, match.end())
        if end == -1:
            return length
        return end + len(closing)

    def scan_interpolated_string(prefix_index: int) -> int:
        # prefix_index points at the ``s`` in ``s!"..."``; content begins after
        # the opening quote at prefix_index + 2 and is literal text until ``{``.
        index = prefix_index + 3
        while index < length:
            character = source[index]
            if character == "\\":
                end = min(index + 2, length)
                blank(index, end)
                index = end
            elif character == '"':
                return index + 1
            elif character == "{":
                index = scan_code(index + 1, stop_at_closing_brace=True)
            else:
                blank(index, index + 1)
                index += 1
        return length

    def scan_code(index: int, stop_at_closing_brace: bool) -> int:
        while index < length:
            if source.startswith("/-", index):
                end = skip_block_comment(index)
                blank(index, end)
                index = end
                continue
            if source.startswith("--", index):
                end = skip_line_comment(index)
                blank(index, end)
                index = end
                continue

            character = source[index]
            if character == '"':
                end = skip_plain_string(index)
                blank(index, end)
                index = end
                continue
            if character == "'":
                match = _CHAR_LITERAL_RE.match(source, index)
                if match is not None:
                    blank(index, match.end())
                    index = match.end()
                else:
                    index += 1
                continue
            if character == "r" and at_token_boundary(index):
                end = skip_raw_string(index)
                if end != index:
                    blank(index, end)
                    index = end
                    continue
            if (
                character in "smf"
                and at_token_boundary(index)
                and source.startswith('!"', index + 1)
            ):
                index = scan_interpolated_string(index)
                continue
            if character == "«":
                end = source.find("»", index + 1)
                if end != -1:
                    end += 1
                    blank(index, end)
                    index = end
                    continue

            if stop_at_closing_brace:
                if character == "{":
                    index = scan_code(index + 1, stop_at_closing_brace=True)
                    continue
                if character == "}":
                    return index + 1

            index += 1
        return length

    scan_code(0, stop_at_closing_brace=False)
    return "".join(masked)


@dataclass(frozen=True)
class Violation:
    path: str
    line: int
    column: int
    token: str


def find_lean_files(root: Path) -> list[Path]:
    """Return project-owned Lean sources below ``root`` in stable order."""

    files: list[Path] = []
    for directory, subdirectories, names in os.walk(root):
        subdirectories[:] = sorted(
            name for name in subdirectories if name not in SKIPPED_DIRECTORIES
        )
        for name in sorted(names):
            if not name.endswith(".lean"):
                continue
            path = Path(directory) / name
            if path.is_file():
                files.append(path)
    return sorted(files)


def scan_file(path: Path, display_path: str) -> tuple[list[Violation], int]:
    """Return policy violations and the source line count for one file."""

    text = path.read_text(encoding="utf-8")
    masked = mask_lean_source(text)
    violations: list[Violation] = []
    for match in _TOKEN_RE.finditer(masked):
        line = masked.count("\n", 0, match.start()) + 1
        line_start = masked.rfind("\n", 0, match.start()) + 1
        violations.append(
            Violation(
                path=display_path,
                line=line,
                column=match.start() - line_start + 1,
                token=match.group("token"),
            )
        )
    return violations, len(text.splitlines())


def main() -> int:
    if not FORMAL_ROOT.is_dir():
        print("Formal proof policy check: FAIL")
        print(f"formal directory not found: {FORMAL_ROOT}", file=sys.stderr)
        return 1

    files = find_lean_files(FORMAL_ROOT)
    if not files:
        print("Formal proof policy check: FAIL")
        print(f"no .lean files found under {FORMAL_ROOT}", file=sys.stderr)
        return 1

    violations: list[Violation] = []
    total_lines = 0
    for path in files:
        try:
            found, line_count = scan_file(
                path, path.relative_to(REPO_ROOT).as_posix()
            )
        except (OSError, UnicodeDecodeError) as error:
            print("Formal proof policy check: FAIL")
            print(f"cannot read {path}: {error}", file=sys.stderr)
            return 1
        violations.extend(found)
        total_lines += line_count

    violations.sort(
        key=lambda violation: (
            violation.path,
            violation.line,
            violation.column,
            violation.token,
        )
    )
    counts = {token: 0 for token in FORBIDDEN_TOKENS}
    for violation in violations:
        counts[violation.token] += 1

    for violation in violations:
        reason = FORBIDDEN_TOKENS[violation.token]
        print(
            f"{violation.path}:{violation.line}:{violation.column}: "
            f"forbidden token `{violation.token}` ({reason})"
        )

    status = "FAIL" if violations else "PASS"
    print(f"Formal proof policy check: {status}")
    print(f"  root:       {FORMAL_ROOT}")
    print(f"  lean files: {len(files)}")
    print(f"  lean lines: {total_lines}")
    print(f"  violations: {len(violations)}")
    print(
        "  tokens:     "
        + ", ".join(f"{token}={count}" for token, count in counts.items())
    )
    if violations:
        print(f"  result:     {len(violations)} forbidden construct(s) found")
    return 1 if violations else 0


if __name__ == "__main__":
    sys.exit(main())
