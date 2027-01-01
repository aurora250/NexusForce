#!/usr/bin/env python3
"""Lightweight regression guard for reviewed constant-time patterns.

This is a source-text guard, not a constant-time proof.  It prevents two
previously fixed patterns from silently returning:

* variable-length ``bigint::to_bytes`` calls on secret cryptographic paths;
* mask-select loops written without the reviewed opaque-mask barrier.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
CRYPTO_DIR = REPO_ROOT / "src" / "core" / "crypto"
TO_BYTES_ALLOWLIST = {"asn1.cpp"}
RAW_SELECT_RE = re.compile(r"\(lhs\[i\]\s*&\s*~mask\)\s*\|\s*\(rhs\[i\]\s*&\s*mask\)")


def main() -> int:
    violations: list[str] = []
    sources = sorted(CRYPTO_DIR.glob("*.cpp")) + sorted(CRYPTO_DIR.glob("*.hpp"))
    for path in sources:
        text = path.read_text(encoding="utf-8")
        if path.suffix in {".cpp", ".hpp"}:
            for line_no, line in enumerate(text.splitlines(), start=1):
                if ".to_bytes(" in line and path.name not in TO_BYTES_ALLOWLIST:
                    violations.append(
                        f"{path.relative_to(REPO_ROOT)}:{line_no}: variable-length to_bytes on a crypto path"
                    )
                if RAW_SELECT_RE.search(line):
                    violations.append(
                        f"{path.relative_to(REPO_ROOT)}:{line_no}: mask select without ct_opaque_mask"
                    )
                if "add_mask" in line and "= ct_mask(" in line:
                    violations.append(
                        f"{path.relative_to(REPO_ROOT)}:{line_no}: add_mask without ct_opaque_mask"
                    )
    arith = (CRYPTO_DIR / "ct_arith.hpp").read_text(encoding="utf-8")
    bigint = (CRYPTO_DIR / "bigint.cpp").read_text(encoding="utf-8")
    if "ct_opaque_mask" not in arith:
        violations.append("src/core/crypto/ct_arith.hpp: missing ct_opaque_mask barrier")
    if "inner::ct_opaque_mask" not in bigint:
        violations.append("src/core/crypto/bigint.cpp: missing inner::ct_opaque_mask barrier")

    if violations:
        print("Crypto CT pattern guard: FAIL")
        for violation in violations:
            print(f"  {violation}")
        return 1
    print("Crypto CT pattern guard: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
