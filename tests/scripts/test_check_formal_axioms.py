#!/usr/bin/env python3
"""Self-tests for scripts/check_formal_axioms.py.

No project convention exists yet for Python-script tests, so this is a
standalone unittest runnable with ``python3 tests/scripts/test_check_formal_axioms.py``.
It deliberately does not invoke Lean: the scanner and verdict logic are tested
against synthetic trees and synthetic ``#print axioms`` output.
"""

from __future__ import annotations

import sys
import tempfile
import textwrap
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPTS_DIR = REPO_ROOT / "scripts"
TMP_ROOT = REPO_ROOT / ".tmp"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import check_formal_axioms as axiom_audit


class ProofLayerDiscoveryTests(unittest.TestCase):
    def setUp(self) -> None:
        TMP_ROOT.mkdir(parents=True, exist_ok=True)
        self._temporary = tempfile.TemporaryDirectory(prefix="formal-axiom-test-", dir=TMP_ROOT)
        self.root = Path(self._temporary.name)

    def tearDown(self) -> None:
        self._temporary.cleanup()

    def write(self, relative: str, content: str) -> None:
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(textwrap.dedent(content), encoding="utf-8")

    def test_discovers_nested_and_future_proof_modules(self) -> None:
        self.write(
            "NexusLift.lean",
            """
            import NexusLift.Future
            """,
        )
        self.write(
            "NexusLift/Future.lean",
            """
            namespace NexusLift.P1
            namespace Nested
            @[simp] theorem attr_theorem : True := by trivial
            private theorem hidden_private : True := by trivial
            end Nested
            theorem future_theorem : True := by trivial
            -- theorem commented_out : True := by trivial
            /- theorem commented_block : True := by trivial -/
            end NexusLift.P1
            """,
        )
        self.write(
            "Unrelated.lean",
            """
            theorem unrelated_theorem : True := by trivial
            """,
        )

        self.assertEqual(
            axiom_audit.proof_modules(self.root),
            ["NexusLift", "NexusLift.Future"],
        )
        theorems = axiom_audit.public_proof_theorems(self.root)
        self.assertEqual(
            {name for _module, name, _line, _path in theorems},
            {
                "NexusLift.P1.Nested.attr_theorem",
                "NexusLift.P1.future_theorem",
            },
        )
        self.assertNotIn(
            "NexusLift.P1.Nested.hidden_private",
            {name for _module, name, _line, _path in theorems},
        )

    def test_audit_source_imports_every_proof_module(self) -> None:
        self.write(
            "NexusLift.lean",
            """
            import NexusLift.P1.Types
            """,
        )
        self.write(
            "NexusLift/P1/Types.lean",
            """
            namespace NexusLift.P1
            theorem typed : True := by trivial
            end NexusLift.P1
            """,
        )
        theorems = axiom_audit.public_proof_theorems(self.root)
        imports = ["NexusForce", *axiom_audit.proof_modules(self.root)]
        source = axiom_audit.build_audit_source(theorems, imports)
        self.assertIn("import NexusForce\n", source)
        self.assertIn("import NexusLift\n", source)
        self.assertIn("import NexusLift.P1.Types\n", source)
        self.assertIn("#print axioms NexusLift.P1.typed\n", source)


class AxiomVerdictTests(unittest.TestCase):
    def test_parse_output_handles_apostrophes_and_native_axioms(self) -> None:
        stdout = (
            "'NexusLift.P1.good' does not depend on any axioms\n"
            "'probe'' depends on axioms: [sorryAx]\n"
            "'native' depends on axioms: [native._native.native_decide.ax_1_1]\n"
            "'custom' depends on axioms: [custom_axiom]\n"
            "'of_reduce' depends on axioms: [Lean.ofReduceBool]\n"
            "'allowed' depends on axioms: [propext, Classical.choice, Quot.sound]\n"
        )
        dependencies = axiom_audit.parse_axiom_results(stdout)
        self.assertEqual(dependencies["NexusLift.P1.good"], set())
        self.assertEqual(dependencies["probe'"], {"sorryAx"})
        self.assertEqual(dependencies["native"], {"native._native.native_decide.ax_1_1"})
        self.assertEqual(dependencies["allowed"], {"propext", "Classical.choice", "Quot.sound"})

        missing, unexpected, bad = axiom_audit.analyze_axiom_results(set(dependencies), dependencies)
        self.assertEqual(missing, [])
        self.assertEqual(unexpected, [])
        self.assertEqual(
            [name for name, _axioms in bad],
            ["custom", "native", "of_reduce", "probe'"],
        )
        self.assertEqual(
            dict(bad)["native"],
            ["native._native.native_decide.ax_1_1"],
        )

    def test_only_the_three_standard_axioms_pass(self) -> None:
        allowed = {"propext", "Classical.choice", "Quot.sound"}
        dependencies = {"allowed_theorem": allowed}
        missing, unexpected, bad = axiom_audit.analyze_axiom_results(
            {"allowed_theorem"}, dependencies
        )
        self.assertEqual(missing, [])
        self.assertEqual(unexpected, [])
        self.assertEqual(bad, [])

        missing, unexpected, bad = axiom_audit.analyze_axiom_results(
            {"allowed_theorem", "missing_theorem"},
            dependencies,
        )
        self.assertEqual(missing, ["missing_theorem"])
        self.assertEqual(unexpected, [])

        missing, unexpected, bad = axiom_audit.analyze_axiom_results(
            {"allowed_theorem"},
            {**dependencies, "extra_theorem": set()},
        )
        self.assertEqual(unexpected, ["extra_theorem"])


if __name__ == "__main__":
    unittest.main()
