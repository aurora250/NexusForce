#!/usr/bin/env python3
"""Regenerate docs/MAINPAGE.md from README.CN.md.

MAINPAGE.md is the Doxygen main page. It is a subset of README.CN.md: the
centered HTML header and badges become a plain Markdown title plus badge links,
the table of contents and the sections that only make sense in the repository
README are dropped, and repository-relative links become absolute GitHub URLs so
they still resolve from the generated documentation.

Run it directly to refresh the page:

    python scripts/update_mainpage.py

Use --check to verify that the checked-in page is current (exit code 1 when it
is not), which is convenient for CI.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path
from urllib.parse import quote

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_README = REPO_ROOT / "README.CN.md"
DEFAULT_OUTPUT = REPO_ROOT / "docs" / "MAINPAGE.md"
REPO_URL = "https://github.com/aurora250/NexusForce/blob/dev/"

# Sections of README.CN.md that belong in the generated API documentation.
KEEP_SECTIONS = (
    "项目简介",
    "支持环境",
    "工程质量",
    "标准合规",
    "特性",
    "常见问题",
    "协议",
    "更新日志",
    "贡献者",
)

FENCE = chr(96) * 3
BADGE = re.compile(r'<a href="([^"]+)"><img src="([^"]+)" alt="([^"]*)"\s*/?></a>')
LINK = re.compile(r'(!?\[[^\]]*\]\()([^)\s]+)(\))')
ABSOLUTE_PREFIXES = ("http://", "https://", "//", "#", "mailto:", "data:")


def read_text(path: Path) -> tuple[str, str]:
    raw = path.read_bytes()
    newline = "\r\n" if b"\r\n" in raw else "\n"
    return raw.decode("utf-8").replace("\r\n", "\n"), newline


def split_sections(lines: list[str]) -> tuple[list[str], list[tuple[int, str]]]:
    headings: list[tuple[int, str]] = []
    fenced = False
    for index, line in enumerate(lines):
        stripped = line.lstrip()
        if stripped.startswith(FENCE) or stripped.startswith("~~~"):
            fenced = not fenced
        elif not fenced and line.startswith("## "):
            headings.append((index, line[3:].strip()))
    return lines, headings


def section_body(lines: list[str], headings: list[tuple[int, str]], index: int) -> list[str]:
    start = headings[index][0] + 1
    end = headings[index + 1][0] if index + 1 < len(headings) else len(lines)
    body = lines[start:end]
    while body and not body[0].strip():
        body.pop(0)
    while body and (not body[-1].strip() or body[-1].strip() == "---"):
        body.pop()
    return body


def rewrite_links(text: str) -> str:
    def replace(match: re.Match[str]) -> str:
        target = match.group(2)
        if target.startswith(ABSOLUTE_PREFIXES) or "://" in target:
            return match.group(0)
        path, separator, fragment = target.partition("#")
        if not path:
            return match.group(0)
        encoded = quote(path, safe="/.-_~")
        return f"{match.group(1)}{REPO_URL}{encoded}{separator}{fragment}{match.group(3)}"

    return LINK.sub(replace, text)


def render(readme_text: str) -> str:
    lines = readme_text.splitlines()
    _, headings = split_sections(lines)
    if not headings:
        raise SystemExit("README.CN.md has no level-2 sections")

    header = "\n".join(lines[: headings[0][0]])
    badges = BADGE.findall(header)

    output: list[str] = ["# NexusForce", ""]
    for href, src, alt in badges:
        output.append(f"[![{alt}]({src})]({href})")
    output.append("")
    output.append("---")
    output.append("")

    kept = 0
    for index, (_, title) in enumerate(headings):
        if not any(name in title for name in KEEP_SECTIONS):
            continue
        kept += 1
        output.append(f"## {title}")
        output.append("")
        body = rewrite_links("\n".join(section_body(lines, headings, index)))
        if body:
            output.append(body)
            output.append("")
        output.append("---")
        output.append("")

    while output and output[-1] == "":
        output.pop()
    if output and output[-1] == "---":
        output.append("")
    return "\n".join(output)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--readme", type=Path, default=DEFAULT_README)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument("--check", action="store_true", help="do not write; fail when the output is stale")
    args = parser.parse_args()

    readme_text, newline = read_text(args.readme)
    rendered = render(readme_text)
    payload = rendered.replace("\n", newline).encode("utf-8")

    current = args.output.read_bytes() if args.output.exists() else None
    if current == payload:
        print(f"{args.output} is up to date")
        return 0
    if args.check:
        print(f"{args.output} is stale; run scripts/update_mainpage.py", file=sys.stderr)
        return 1

    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(payload)
    print(f"updated {args.output} from {args.readme}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
