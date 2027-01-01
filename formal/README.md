# NexusForce crypto formal verification

Lean 4 verification project for the self-developed cryptography core.
The project is intentionally separate from the CMake tree and pins both the
Lean toolchain (`lean-toolchain`) and Mathlib (`lake-manifest.json`).

## Build and proof checks

```bash
cd formal
lake exe cache get
lake build
cd ..
python3 scripts/check_formal.py
python3 scripts/update_formal_registry.py --check
PATH="$HOME/.elan/bin:$PATH" python3 scripts/check_formal_axioms.py
python3 scripts/generate_ct_arith_vectors.py --check
python3 scripts/generate_bigint_vectors.py --check
```

`check_formal.py` rejects unfinished/unsafe proof constructs.
The registry is the index of public theorems;
`check_formal_axioms.py` asks the Lean kernel for the transitive axiom set of every indexed theorem and
only allows `propext`, `Classical.choice` and `Quot.sound`.
