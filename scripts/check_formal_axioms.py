#!/usr/bin/env python3
"""Check the transitive axiom set of every public Lean theorem in Git.

This is intentionally separate from ``check_formal.py``: the lexical policy
guard rejects source-level proof escapes, while this script asks the Lean
kernel which axioms each public theorem actually depends on.
"""

from __future__ import annotations

import re
import shutil
import subprocess
import sys
from pathlib import Path

from check_formal import mask_lean_source

REPO_ROOT = Path(__file__).resolve().parents[1]
FORMAL_ROOT = REPO_ROOT / "formal"
ALLOWED_AXIOMS = {"propext", "Classical.choice", "Quot.sound"}
DECLARATION_RE = re.compile(
    r"^[ \t]*(?:@\[[^\n]*\][ \t]*)?"
    r"(?:(?:protected|noncomputable|partial|unsafe)[ \t]+)*"
    r"(?P<visibility>private[ \t]+)?"
    # Dotted declaration names are valid Lean names (e.g. structure namespace-qualified lemmas);
    # keep the full suffix so the registry and #print axioms lookup use the same kernel name.
    r"(?:theorem|lemma)[ \t]+(?P<name>[A-Za-z_][A-Za-z0-9_'.?!]*)"
)
NAMESPACE_RE = re.compile(r"^[ \t]*namespace[ \t]+([A-Za-z0-9_.]+)")
END_RE = re.compile(r"^[ \t]*end[ \t]+([A-Za-z0-9_.]+)")
AXIOM_RESULT_RE = re.compile(
    r"'([^']+)' (?:depends on axioms: \[([^\]]*)\]|does not depend on any axioms)",
    re.DOTALL,
)


def public_theorems() -> list[tuple[str, str, int, str]]:
    """Return ``(module, full_name, line, path)`` for every public theorem."""
    result: list[tuple[str, str, int, str]] = []
    for path in sorted((FORMAL_ROOT / "NexusForce").rglob("*.lean")):
        text = path.read_text(encoding="utf-8")
        masked = mask_lean_source(text)
        module = "NexusForce." + ".".join(path.relative_to(FORMAL_ROOT).with_suffix("").parts)
        namespaces: list[str] = []
        for line_no, line in enumerate(masked.splitlines(), start=1):
            namespace = NAMESPACE_RE.match(line)
            if namespace is not None:
                namespaces.append(namespace.group(1))
                continue
            ending = END_RE.match(line)
            if ending is not None:
                if namespaces and namespaces[-1] == ending.group(1):
                    namespaces.pop()
                continue
            match = DECLARATION_RE.match(line)
            if match is None or match.group("visibility") is not None:
                continue
            full_name = ".".join([*namespaces, match.group("name")])
            result.append((module, full_name, line_no, path.relative_to(REPO_ROOT).as_posix()))
    return result


def main() -> int:
    if not FORMAL_ROOT.is_dir():
        print("Formal axiom check: FAIL (formal directory is missing)", file=sys.stderr)
        return 1
    lake = shutil.which("lake")
    if lake is None:
        print("Formal axiom check: FAIL (lake is not in PATH)", file=sys.stderr)
        return 1
    theorems = public_theorems()
    if not theorems:
        print("Formal axiom check: FAIL (no public theorems found)", file=sys.stderr)
        return 1

    audit_dir = FORMAL_ROOT / ".lake"
    audit_dir.mkdir(parents=True, exist_ok=True)
    audit_file = audit_dir / "axiom_audit.lean"
    lines = ["import NexusForce", ""]
    for _module, name, _line, _path in theorems:
        lines.append(f"#print axioms {name}")
    audit_file.write_text("\n".join(lines) + "\n", encoding="utf-8")

    try:
        process = subprocess.run(
            [lake, "env", "lean", str(audit_file)],
            cwd=FORMAL_ROOT,
            text=True,
            capture_output=True,
            check=False,
        )
    finally:
        audit_file.unlink(missing_ok=True)
    if process.returncode != 0:
        print("Formal axiom check: FAIL (Lean audit failed)", file=sys.stderr)
        print(process.stdout, file=sys.stderr)
        print(process.stderr, file=sys.stderr)
        return 1

    dependencies: dict[str, set[str]] = {}
    for match in AXIOM_RESULT_RE.finditer(process.stdout):
        name = match.group(1)
        names = set()
        if match.group(2):
            names = {item.strip() for item in match.group(2).split(",") if item.strip()}
        dependencies[name] = names

    expected = {name for _module, name, _line, _path in theorems}
    missing = sorted(expected - set(dependencies))
    unexpected = sorted(set(dependencies) - expected)
    bad = [
        (name, sorted(axioms - ALLOWED_AXIOMS))
        for name, axioms in dependencies.items()
        if axioms - ALLOWED_AXIOMS
    ]
    if missing or unexpected or bad:
        print("Formal axiom check: FAIL")
        if missing:
            print(f"  theorems without an axiom result: {len(missing)}")
            for name in missing[:20]:
                print(f"    {name}")
        if unexpected:
            print(f"  unexpected theorem results: {len(unexpected)}")
            for name in unexpected[:20]:
                print(f"    {name}")
        if bad:
            print(f"  forbidden transitive axioms: {len(bad)}")
            for name, axioms in bad[:20]:
                print(f"    {name}: {axioms}")
        return 1
    print("Formal axiom check: PASS")
    print(f"  public theorems/lemmas: {len(dependencies)}")
    print(f"  allowed axioms:        {', '.join(sorted(ALLOWED_AXIOMS))}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
