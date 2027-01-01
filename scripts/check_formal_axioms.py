#!/usr/bin/env python3
"""Check the transitive axiom set of audited public Lean theorems.

This is intentionally separate from ``check_formal.py``: the lexical policy
guard rejects source-level proof escapes, while this script asks the Lean
kernel which axioms each public theorem actually depends on.

The audit covers both theorem layers under ``formal/``:

* the NexusForce model layer under ``formal/NexusForce/**`` (the public theorem
  index consumed by ``scripts/update_formal_registry.py``), and
* the NexusLift proof layer under ``formal/proofs/NexusLift.lean`` and future
  modules below ``formal/proofs/NexusLift/``.  Build that library before
  running this check::

      cd formal
      lake build NexusForceProofs

Files and declarations are discovered from the source tree; expected counts are
not hardcoded.  The only allowed transitive axioms are ``propext``,
``Classical.choice`` and ``Quot.sound``.
"""

from __future__ import annotations

import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Callable, Iterable

from check_formal import mask_lean_source

REPO_ROOT = Path(__file__).resolve().parents[1]
FORMAL_ROOT = REPO_ROOT / "formal"
MODEL_ROOT = FORMAL_ROOT / "NexusForce"
PROOFS_ROOT = FORMAL_ROOT / "proofs"
PROOF_MODULE_PREFIX = "NexusLift"
ALLOWED_AXIOMS = {"propext", "Classical.choice", "Quot.sound"}
AXIOM_AUDIT_TIMEOUT_SECONDS = 900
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
    r"^[ \t]*'(?P<name>.+?)' "
    r"(?:depends on axioms: \[(?P<axioms>[^\]]*)\]|does not depend on any axioms)"
    r"[ \t]*$",
    re.MULTILINE,
)


def _iter_lean_files(root: Path) -> list[Path]:
    """Return Lean sources below ``root`` in stable order.

    Generated build trees and VCS metadata are never part of the audit.
    """
    if not root.is_dir():
        return []
    files: list[Path] = []
    for path in sorted(root.rglob("*.lean")):
        relative = path.relative_to(root)
        if any(part in {".lake", ".git"} for part in relative.parts):
            continue
        if path.is_file():
            files.append(path)
    return files


def _module_name(root: Path, path: Path) -> str:
    return ".".join(path.relative_to(root).with_suffix("").parts)


def _display_path(path: Path) -> str:
    try:
        return path.relative_to(REPO_ROOT).as_posix()
    except ValueError:
        return path.as_posix()


def _scan_public_theorems(
    paths: Iterable[Path], module_for: Callable[[Path], str]
) -> list[tuple[str, str, int, str]]:
    result: list[tuple[str, str, int, str]] = []
    for path in paths:
        text = path.read_text(encoding="utf-8")
        masked = mask_lean_source(text)
        module = module_for(path)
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
            result.append((module, full_name, line_no, _display_path(path)))
    return result


def public_theorems() -> list[tuple[str, str, int, str]]:
    """Return ``(module, full_name, line, path)`` for public model theorems.

    This remains the NexusForce model-layer view consumed by
    ``scripts/update_formal_registry.py``.  The proof layer is audited by
    :func:`public_proof_theorems` and is intentionally not added to the L1
    theorem registry.
    """
    files = _iter_lean_files(MODEL_ROOT)
    return _scan_public_theorems(files, lambda path: _module_name(FORMAL_ROOT, path))


def proof_source_files(root: Path | None = None) -> list[Path]:
    """Return NexusLift proof sources below ``formal/proofs``.

    ``root`` lets tests point the scanner at a synthetic tree.  Every module
    whose name is ``NexusLift`` or starts with ``NexusLift.`` is included, so
    new modules below ``formal/proofs/NexusLift/`` are discovered without a
    hardcoded file list.
    """
    source_root = PROOFS_ROOT if root is None else root
    files: list[Path] = []
    for path in _iter_lean_files(source_root):
        module = _module_name(source_root, path)
        if module == PROOF_MODULE_PREFIX or module.startswith(PROOF_MODULE_PREFIX + "."):
            files.append(path)
    return files


def proof_modules(root: Path | None = None) -> list[str]:
    """Return proof modules that the Lean audit file must import."""
    source_root = PROOFS_ROOT if root is None else root
    return sorted({_module_name(source_root, path) for path in proof_source_files(source_root)})


def public_proof_theorems(root: Path | None = None) -> list[tuple[str, str, int, str]]:
    """Return ``(module, full_name, line, path)`` for public NexusLift theorems."""
    source_root = PROOFS_ROOT if root is None else root
    files = proof_source_files(source_root)
    return _scan_public_theorems(files, lambda path: _module_name(source_root, path))


def build_audit_source(
    theorems: Iterable[tuple[str, str, int, str]], imports: Iterable[str]
) -> str:
    """Build the temporary Lean file that requests all kernel axiom closures."""
    lines = [f"import {module}" for module in imports]
    lines.append("")
    lines.extend(f"#print axioms {name}" for _module, name, _line, _path in theorems)
    return "\n".join(lines) + "\n"


def parse_axiom_results(stdout: str) -> dict[str, set[str]]:
    """Parse ``#print axioms`` output into theorem name to axiom-name sets."""
    dependencies: dict[str, set[str]] = {}
    for match in AXIOM_RESULT_RE.finditer(stdout):
        axiom_list = match.group("axioms") or ""
        dependencies[match.group("name")] = {
            item.strip() for item in axiom_list.split(",") if item.strip()
        }
    return dependencies


def analyze_axiom_results(
    expected: set[str], dependencies: dict[str, set[str]]
) -> tuple[list[str], list[str], list[tuple[str, list[str]]]]:
    """Return missing theorems, unexpected results, and forbidden axiom closures."""
    missing = sorted(expected - set(dependencies))
    unexpected = sorted(set(dependencies) - expected)
    bad = sorted(
        (name, sorted(axioms - ALLOWED_AXIOMS))
        for name, axioms in dependencies.items()
        if axioms - ALLOWED_AXIOMS
    )
    return missing, unexpected, bad


def main() -> int:
    if not FORMAL_ROOT.is_dir():
        print("Formal axiom check: FAIL (formal directory is missing)", file=sys.stderr)
        return 1
    lake = shutil.which("lake")
    if lake is None:
        print("Formal axiom check: FAIL (lake is not in PATH)", file=sys.stderr)
        return 1

    model_theorems = public_theorems()
    proof_theorems = public_proof_theorems()
    if not model_theorems:
        print(
            "Formal axiom check: FAIL (no public NexusForce model theorems found)",
            file=sys.stderr,
        )
        return 1
    if not proof_theorems:
        print(
            "Formal axiom check: FAIL (no public NexusLift proof theorems found)",
            file=sys.stderr,
        )
        return 1

    theorems = [*model_theorems, *proof_theorems]
    imports = ["NexusForce", *proof_modules()]
    audit_source = build_audit_source(theorems, imports)

    audit_root = REPO_ROOT / ".tmp"
    try:
        audit_root.mkdir(parents=True, exist_ok=True)
    except OSError as error:
        print(
            f"Formal axiom check: FAIL "
            f"(cannot create temporary audit directory {audit_root}: {error})",
            file=sys.stderr,
        )
        return 1

    try:
        with tempfile.TemporaryDirectory(prefix="formal_axiom_audit_", dir=audit_root) as temporary:
            audit_file = Path(temporary) / "axiom_audit.lean"
            audit_file.write_text(audit_source, encoding="utf-8")
            command = [lake, "env", "lean", str(audit_file)]
            try:
                process = subprocess.run(
                    command,
                    cwd=FORMAL_ROOT,
                    text=True,
                    encoding="utf-8",
                    capture_output=True,
                    check=False,
                    timeout=AXIOM_AUDIT_TIMEOUT_SECONDS,
                )
            except subprocess.TimeoutExpired:
                print(
                    "Formal axiom check: FAIL "
                    f"(Lean audit timed out after {AXIOM_AUDIT_TIMEOUT_SECONDS}s)",
                    file=sys.stderr,
                )
                print(f"  command: {' '.join(command)}", file=sys.stderr)
                return 1
            except OSError as error:
                print(
                    f"Formal axiom check: FAIL (cannot run Lean audit: {error})",
                    file=sys.stderr,
                )
                print(f"  command: {' '.join(command)}", file=sys.stderr)
                return 1
            if process.returncode != 0:
                print("Formal axiom check: FAIL (Lean audit failed)", file=sys.stderr)
                print(f"  command: {' '.join(command)}", file=sys.stderr)
                print(process.stdout, file=sys.stderr)
                print(process.stderr, file=sys.stderr)
                return 1
            stdout = process.stdout
    except OSError as error:
        print(
            f"Formal axiom check: FAIL (cannot write temporary audit file: {error})",
            file=sys.stderr,
        )
        return 1

    dependencies = parse_axiom_results(stdout)
    expected = {name for _module, name, _line, _path in theorems}
    missing, unexpected, bad = analyze_axiom_results(expected, dependencies)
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
    print(f"  NexusForce model theorems/lemmas: {len(model_theorems)}")
    print(f"  NexusLift proof theorems/lemmas: {len(proof_theorems)}")
    print(f"  total public theorems/lemmas: {len(dependencies)}")
    print(f"  allowed axioms:        {', '.join(sorted(ALLOWED_AXIOMS))}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
