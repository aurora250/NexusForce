#!/usr/bin/env python3
"""Shared module-tree, baseline-target and target-comparison helpers.

Both scripts/coverage.py and scripts/boundary_mutation.py use this module so
that module discovery, nested/leaf support and baseline handling stay aligned.
"""

import re
import sys
from collections import defaultdict
from dataclasses import dataclass, field
from pathlib import Path

try:
    import yaml
except ImportError:  # pragma: no cover - reported when a baseline is loaded
    yaml = None

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BASELINE = ROOT / "baseline.yaml"
TEST_ROOT = ROOT / "tests" / "unit"

TARGET_METRICS = ("branch-coverage", "mutation-lethality")
SOURCE_SUFFIXES = {
    ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl",
}
HEADER_SUFFIXES = {".h", ".hh", ".hpp", ".hxx", ".inl"}
SCOPE_ORDER = ("src", "include")


def eprint(*args, **kwargs):
    print(*args, file=sys.stderr, **kwargs)


def resolve_path(value, default):
    if not value:
        return default
    path = Path(value)
    return path if path.is_absolute() else (ROOT / path)


def scope_of_relative(rel):
    if rel.startswith("src/"):
        return "src"
    if rel.startswith("include/NeForce/"):
        return "include"
    return None


@dataclass(frozen=True)
class Target:
    raw: str
    value: float
    stretch: bool


def parse_target(value):
    raw = str(value).strip()
    match = re.fullmatch(r"(\d+(?:\.\d+)?)\s*(\+)?", raw)
    if match is None:
        raise ValueError(f"invalid baseline target: {value!r}")
    return Target(raw=raw, value=float(match.group(1)), stretch=bool(match.group(2)))


class Baseline:
    """Targets loaded from baseline.yaml with per-metric inheritance."""

    def __init__(self, path=None):
        self.path = Path(path) if path is not None else None
        self.loaded = False
        self.module_paths = set()
        self.leaf_paths = set()
        self.targets = {}
        self._raw = None

    @classmethod
    def load(cls, path):
        if yaml is None:
            raise RuntimeError("PyYAML is required to read baseline.yaml")
        path = Path(path)
        if not path.is_file():
            raise FileNotFoundError(path)
        data = yaml.safe_load(path.read_text())
        if not isinstance(data, dict) or not isinstance(data.get("module"), dict):
            raise ValueError(f"{path}: expected a top-level 'module' mapping")
        baseline = cls(path)
        baseline._raw = data
        for name, node in data["module"].items():
            baseline._walk(node, name, is_leaf=False)
        baseline.loaded = True
        return baseline

    def _node_metrics(self, node, path):
        metrics = {}
        for metric in TARGET_METRICS:
            if metric in node:
                metrics[metric] = parse_target(node[metric])
        if metrics:
            self.targets[path] = metrics
        return metrics

    def _walk(self, node, path, is_leaf=False):
        if not isinstance(node, dict):
            raise ValueError(f"invalid baseline node at {path}")
        if is_leaf:
            self.leaf_paths.add(path)
            self._node_metrics(node, path)
            return
        self.module_paths.add(path)
        self._node_metrics(node, path)
        for name, child in (node.get("submodule") or {}).items():
            self._walk(child, f"{path}/{name}", is_leaf=False)
        for name, child in (node.get("leaf-modules") or {}).items():
            self._walk(child or {}, f"{path}/{name}", is_leaf=True)

    @property
    def node_paths(self):
        return self.module_paths | self.leaf_paths

    def metric_target(self, path, metric):
        """Return (Target, defining_path) for a node, inheriting per metric."""
        current = path
        while current:
            entry = self.targets.get(current)
            if entry and metric in entry:
                return entry[metric], current
            if "/" not in current:
                break
            current = current.rsplit("/", 1)[0]
        return None, None

    def compare(self, path, current, metric):
        target, source = self.metric_target(path, metric)
        result = {
            "metric": metric,
            "current": round(current, 2) if current is not None else None,
        }
        if target is None:
            result.update({
                "target": None,
                "target_value": None,
                "stretch": False,
                "delta": None,
                "status": "no_target",
                "target_source": None,
            })
            return result
        result.update({
            "target": target.raw,
            "target_value": target.value,
            "stretch": target.stretch,
            "delta": round(current - target.value, 2) if current is not None else None,
            "status": (
                "no_data" if current is None
                else "met" if current + 1e-9 >= target.value
                else "below"
            ),
            "target_source": source,
        })
        return result


@dataclass
class Node:
    path: str
    kind: str
    parent: str = None
    children: set = field(default_factory=set)


class ModuleTree:
    """Canonical project modules.

    Module nodes come from tests/unit directories.  Leaf modules are component
    pairs: an include component (hpp) and its corresponding source (if any),
    plus test-only components that are explicitly named by the baseline.
    """

    def __init__(self, baseline=None):
        self.nodes = {}
        self.aliases = {}
        self._file_index = None
        self._build(baseline)

    def _scan_tests(self):
        test_files = []
        test_dirs = set()
        if not TEST_ROOT.is_dir():
            return test_files, test_dirs
        for path in sorted(TEST_ROOT.rglob("test_*.cpp")):
            rel = path.relative_to(TEST_ROOT)
            if len(rel.parts) < 2:
                continue
            directory = "/".join(rel.parts[:-1])
            test_files.append((directory, path.stem[5:]))
            for index in range(1, len(rel.parts)):
                test_dirs.add("/".join(rel.parts[:index]))
        return test_files, test_dirs

    def _discover_aliases(self, directories, baseline):
        if baseline is None:
            return {}
        result = {}
        for target in baseline.module_paths:
            if target in directories or "/" not in target:
                continue
            top = target.split("/")[0]
            leaf = target.split("/")[-1]
            matches = [
                candidate for candidate in directories
                if candidate.split("/")[0] == top
                and candidate.split("/")[-1] == leaf
            ]
            if len(matches) == 1:
                result[matches[0]] = target
        return result

    def apply_alias(self, path):
        best = None
        for source in self.aliases:
            if path == source or path.startswith(source + "/"):
                if best is None or len(source) > len(best):
                    best = source
        if best is None:
            return path
        return self.aliases[best] + path[len(best):]

    def _add_module_chain(self, path):
        parts = path.split("/")
        for index in range(1, len(parts) + 1):
            current = "/".join(parts[:index])
            if current in self.nodes:
                if self.nodes[current].kind == "leaf":
                    # A path cannot be both a leaf component and a module.
                    self.nodes[current].kind = "module"
                continue
            parent = "/".join(parts[:index - 1]) if index > 1 else None
            self.nodes[current] = Node(current, "module", parent)
            if parent:
                self.nodes[parent].children.add(current)

    def _add_leaf(self, path):
        if path in self.nodes:
            return
        parent = path.rsplit("/", 1)[0] if "/" in path else None
        if parent:
            self._add_module_chain(parent)
        self.nodes[path] = Node(path, "leaf", parent)
        if parent:
            self.nodes[parent].children.add(path)

    def _build(self, baseline):
        test_files, test_dirs = self._scan_tests()
        self.aliases = self._discover_aliases(test_dirs, baseline)

        for directory in sorted(test_dirs):
            self._add_module_chain(self.apply_alias(directory))

        leaf_candidates = set()
        for directory, component in test_files:
            directory = self.apply_alias(directory)
            leaf_candidates.add(f"{directory}/{component}")

        # Include hpp components directly under module directories.  This
        # pairs a leaf hpp with its corresponding src during file mapping.
        for path, node in list(self.nodes.items()):
            if node.kind != "module":
                continue
            include_dir = ROOT / "include" / "NeForce" / path
            if not include_dir.is_dir():
                continue
            for file in include_dir.iterdir():
                if file.is_file() and file.suffix.lower() in HEADER_SUFFIXES:
                    leaf_candidates.add(f"{path}/{file.stem}")

        if baseline is not None:
            leaf_candidates.update(baseline.leaf_paths)
            for missing in baseline.module_paths:
                if missing not in self.nodes:
                    self._add_module_chain(missing)

        # A module-directory name wins over a same-named leaf component.
        for path in sorted(leaf_candidates):
            if path in self.nodes and self.nodes[path].kind == "module":
                continue
            self._add_leaf(path)

    def all_paths(self):
        return sorted(self.nodes)

    def module_paths(self):
        return sorted(path for path, node in self.nodes.items() if node.kind == "module")

    def leaf_paths(self):
        return sorted(path for path, node in self.nodes.items() if node.kind == "leaf")

    def kind(self, path):
        node = self.nodes.get(path)
        return node.kind if node else None

    def ancestors(self, path, include_self=False):
        node = self.nodes.get(path)
        result = []
        if include_self:
            result.append(path)
        current = node.parent if node else None
        while current:
            result.append(current)
            current = self.nodes[current].parent
        return result

    def _relative_components(self, rel):
        if rel.startswith("src/"):
            return rel[4:]
        if rel.startswith("include/NeForce/"):
            return rel[len("include/NeForce/"):]
        return None

    def node_for_file(self, rel):
        inner = self._relative_components(rel)
        if inner is None:
            return None
        path = Path(inner)
        logical = "/".join(path.parts[:-1] + (path.stem,))
        logical = self.apply_alias(logical)
        best = None
        for candidate, node in self.nodes.items():
            if node.kind == "module":
                match = logical == candidate or logical.startswith(candidate + "/")
            else:
                match = (
                    logical == candidate
                    or logical.startswith(candidate + "/")
                    or logical.startswith(candidate + "_")
                )
            if match and (best is None or len(candidate) > len(best)):
                best = candidate
        if best is not None and self.nodes[best].kind == "module":
            # An implementation header (e.g. core/simd/arch/x86/arithmetic.hpp)
            # belongs to the leaf component with the same basename directly
            # under its nearest module (core/simd/arithmetic).
            leaf_candidate = f"{best}/{path.stem}"
            leaf_node = self.nodes.get(leaf_candidate)
            if leaf_node is not None and leaf_node.kind == "leaf":
                return leaf_candidate
        return best

    def _scan_source_files(self):
        files = []
        for scope, base in (("src", ROOT / "src"), ("include", ROOT / "include" / "NeForce")):
            if not base.is_dir():
                continue
            for path in base.rglob("*"):
                if not path.is_file() or path.suffix.lower() not in SOURCE_SUFFIXES:
                    continue
                files.append(path.relative_to(ROOT).as_posix())
        return sorted(files)

    def file_index(self):
        if self._file_index is not None:
            return self._file_index
        index = defaultdict(set)
        for rel in self._scan_source_files():
            primary = self.node_for_file(rel)
            if primary is None:
                continue
            current = primary
            while current:
                index[current].add(rel)
                current = self.nodes[current].parent
        self._file_index = {path: sorted(files) for path, files in index.items()}
        return self._file_index

    def files_for(self, path, scopes=None):
        files = self.file_index().get(path, [])
        if scopes is not None:
            allowed = set(scopes)
            files = [rel for rel in files if scope_of_relative(rel) in allowed]
        return files


class Selection:
    """Selected module nodes and the scopes used for each node."""

    def __init__(self, tree, node_scopes, global_scopes):
        self.tree = tree
        self.node_scopes = node_scopes
        self.global_scopes = tuple(global_scopes)
        self.paths = list(node_scopes)

    def effective_scopes(self, path):
        return self.node_scopes.get(path, set())

    def effective_scope_label(self, path):
        scopes = self.effective_scopes(path)
        if scopes == {"src", "include"}:
            return "both"
        if scopes:
            return next(iter(scopes))
        return "none"

    def includes(self, primary_node, scope):
        current = primary_node
        while current:
            if scope in self.node_scopes.get(current, set()):
                return True
            node = self.tree.nodes.get(current)
            current = node.parent if node else None
        return False


def build_selection(tree, module_args, all_modules, scopes):
    """Resolve CLI module names to canonical node paths with effective scopes."""
    warnings = []
    node_scopes = {}
    global_scopes = set(scopes)
    if all_modules:
        for path in tree.all_paths():
            node_scopes[path] = set(global_scopes)
        return Selection(tree, node_scopes, scopes), warnings

    for raw in module_args:
        value = raw.strip()
        scope_override = None
        if value.startswith("src/"):
            value = value[4:]
            scope_override = "src"
        elif value.startswith("include/"):
            value = value[8:]
            scope_override = "include"
        if value not in tree.nodes:
            warnings.append(f"{raw}: unknown module (not found in tests/unit tree)")
            continue
        if scope_override is None:
            effective = set(global_scopes)
        else:
            effective = {scope_override}
        node_scopes.setdefault(value, set()).update(effective)
    return Selection(tree, node_scopes, scopes), warnings


def load_baseline_args(args):
    """Load baseline.yaml according to common CLI arguments."""
    if getattr(args, "no_baseline", False):
        return None
    path = resolve_path(args.baseline, DEFAULT_BASELINE)
    explicit = args.baseline is not None
    try:
        baseline = Baseline.load(path)
    except FileNotFoundError:
        if explicit:
            raise SystemExit(f"baseline file not found: {path}")
        eprint(f"[baseline] warning: {path} not found; baseline comparison disabled")
        return None
    except (ValueError, RuntimeError) as exc:
        raise SystemExit(f"failed to load baseline {path}: {exc}")
    return baseline


def validate_baseline_tree(baseline, tree, log_prefix):
    if baseline is None:
        return []
    missing = sorted(baseline.node_paths - set(tree.nodes))
    for path in missing:
        eprint(f"[{log_prefix}] warning: baseline target {path} is not in the module tree")
    return missing


def comparison_summary(comparisons):
    summary = {"nodes": 0, "met": 0, "below": 0, "no_data": 0, "no_target": 0}
    for comparison in comparisons.values():
        summary["nodes"] += 1
        status = comparison.get("status", "no_target")
        if status in summary:
            summary[status] += 1
    return summary


def write_modules_csv(path, rows):
    import csv
    fieldnames = [
        "node", "kind", "scope", "metric", "current", "target",
        "target_value", "stretch", "delta", "status", "target_source",
    ]
    with open(path, "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fieldnames, extrasaction="ignore")
        writer.writeheader()
        for row in rows:
            writer.writerow(row)


def print_baseline_comparison(comparison, metric):
    status = comparison.get("status")
    target = comparison.get("target")
    current = comparison.get("current")
    if status == "no_target":
        print(f"  baseline {metric}: target not set")
        return
    if status == "no_data":
        print(f"  baseline {metric}: target {target}; current n/a (no data)")
        return
    delta = comparison.get("delta")
    print(
        f"  baseline {metric}: target {target}  current {current:.2f}%  "
        f"{status} (delta {delta:+.2f})"
    )


def print_module_list(tree, baseline):
    for path in tree.all_paths():
        kind = tree.kind(path)
        targets = []
        if baseline is not None:
            for metric in TARGET_METRICS:
                target, source = baseline.metric_target(path, metric)
                if target is None:
                    targets.append(f"{metric}=unset")
                else:
                    suffix = f" (from {source})" if source != path else ""
                    targets.append(f"{metric}={target.raw}{suffix}")
        print(f"{path} [{kind}]  " + "  ".join(targets))


def add_selection_arguments(parser):
    parser.add_argument("modules", nargs="*", help="module names, e.g. core, network/http, core/string/regex")
    parser.add_argument("--module", action="append", default=[], help="module name (repeatable)")
    parser.add_argument("--all", action="store_true", dest="all_modules", help="include all modules and leaf modules")
    parser.add_argument("--scope", choices=["src", "include", "both"], default="both")
    parser.add_argument("--list", action="store_true", help="list detected modules and baseline targets, then exit")


def add_baseline_arguments(parser):
    parser.add_argument(
        "--baseline",
        default=None,
        help="baseline YAML with target module metrics (default: baseline.yaml)",
    )
    parser.add_argument("--no-baseline", action="store_true", help="disable baseline target comparison")
    parser.add_argument(
        "--fail-on-baseline",
        action="store_true",
        help="exit non-zero when any selected module is below its baseline target",
    )


def baseline_metadata(args, baseline, metric):
    if getattr(args, "no_baseline", False):
        path = None
    else:
        path = str(resolve_path(getattr(args, "baseline", None), DEFAULT_BASELINE))
    return {
        "path": path,
        "loaded": bool(baseline is not None and baseline.loaded),
        "target_metric": metric,
    }


def compare_with_baseline(baseline, path, current, metric):
    if baseline is None:
        return {
            "metric": metric,
            "current": round(current, 2) if current is not None else None,
            "target": None,
            "target_value": None,
            "stretch": False,
            "delta": None,
            "status": "no_target",
            "target_source": None,
        }
    return baseline.compare(path, current, metric)
