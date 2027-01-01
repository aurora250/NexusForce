#!/usr/bin/env python3
"""Generate or check the Lean theorem registry."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from check_formal_axioms import REPO_ROOT, public_theorems

REGISTRY = REPO_ROOT / "formal" / "registry" / "theorems.json"


def render() -> str:
    entries = [
        {"file": path, "line": line, "name": name}
        for _module, name, line, path in sorted(public_theorems(), key=lambda item: (item[3], item[2], item[1]))
    ]
    return json.dumps({"schema": 1, "theorems": entries}, ensure_ascii=False, indent=2) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    rendered = render()
    count = len(json.loads(rendered)["theorems"])
    if args.check:
        if not REGISTRY.exists():
            print("Formal theorem registry: FAIL (missing registry)", file=sys.stderr)
            return 1
        if REGISTRY.read_text(encoding="utf-8") != rendered:
            print("Formal theorem registry: FAIL (registry is stale)", file=sys.stderr)
            return 1
        print(f"Formal theorem registry: PASS ({count} theorems)")
        return 0
    REGISTRY.parent.mkdir(parents=True, exist_ok=True)
    REGISTRY.write_text(rendered, encoding="utf-8")
    print(f"Wrote {REGISTRY} ({count} theorems)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
