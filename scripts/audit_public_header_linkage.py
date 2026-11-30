#!/usr/bin/env python3
"""Classify out-of-line function declarations in installed rinruntime headers.

For every header under include/rinruntime, find top-level function declarations that are not
static or inline, then search the runtime sources for a definition of the same name. Each header
is reported as one of:

  defined      every declared function has a definition in the runtime sources
  undefined    at least one declared function has no definition here (provided by another owner,
               a kernel/service-only interface, or an unresolved gap)

The report is written as JSON so the classification can be reviewed and checked in CI.
"""

from __future__ import annotations

import argparse
import json
import pathlib
import re
import sys

DECL_RE = re.compile(
    r"^(?!\s*(?:static|inline|#|//|/\*|\*|typedef|return|if|for|while|switch|case|else))"
    r"[A-Za-z_][\w \t\*]*?\b(?P<name>[A-Za-z_]\w*)\s*\([^;{]*\)\s*(?:__attribute__\s*\(\([^)]*\)\)\s*)?;",
    re.MULTILINE,
)
DEF_RE_TEMPLATE = r"\b{name}\s*\([^;{{}}]*\)\s*\{{"


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.DOTALL)
    return re.sub(r"//[^\n]*", " ", text)


def declared_functions(header: pathlib.Path) -> set[str]:
    text = strip_comments(header.read_text(encoding="utf-8", errors="replace"))
    names: set[str] = set()
    for match in DECL_RE.finditer(text):
        line_start = text.rfind("\n", 0, match.start()) + 1
        line = text[line_start:match.end()]
        if re.search(r"\b(static|inline)\b", line):
            continue
        names.add(match.group("name"))
    return names


def defined_in_sources(name: str, sources: list[str]) -> bool:
    pattern = re.compile(DEF_RE_TEMPLATE.format(name=re.escape(name)), re.DOTALL)
    return any(pattern.search(text) for text in sources)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", default=".", help="rinruntime source root")
    parser.add_argument("--output", default="-", help="JSON report path, or - for stdout")
    args = parser.parse_args()

    root = pathlib.Path(args.root).resolve()
    include_root = root / "include" / "rinruntime"
    source_files = [
        path for path in root.rglob("*")
        if path.suffix in {".c", ".cc", ".cpp"} and "include" not in path.relative_to(root).parts[:1]
    ]
    source_texts = [
        strip_comments(path.read_text(encoding="utf-8", errors="replace")) for path in source_files
    ]
    header_texts = {
        header: strip_comments(header.read_text(encoding="utf-8", errors="replace"))
        for header in sorted(include_root.rglob("*.h")) + sorted(include_root.rglob("*.hpp"))
    }

    report = {}
    for header in sorted(include_root.rglob("*.h")) + sorted(include_root.rglob("*.hpp")):
        rel = header.relative_to(root).as_posix()
        names = sorted(declared_functions(header))
        in_header = [name for name in names if defined_in_sources(name, [header_texts[header]])]
        others = [name for name in names if name not in in_header]
        missing = [name for name in others if not defined_in_sources(name, source_texts)]
        if missing:
            status = "undefined"
        elif in_header:
            status = "defined-in-header-guard"
        elif names:
            status = "defined"
        else:
            status = "no-out-of-line-functions"
        report[rel] = {
            "declared": names,
            "defined_in_header": in_header,
            "undefined_in_runtime": missing,
            "status": status,
        }

    payload = json.dumps(report, indent=2, ensure_ascii=False, sort_keys=True) + "\n"
    if args.output == "-":
        sys.stdout.write(payload)
    else:
        pathlib.Path(args.output).write_text(payload, encoding="utf-8")
    counts: dict[str, int] = {}
    for entry in report.values():
        counts[entry["status"]] = counts.get(entry["status"], 0) + 1
    print(json.dumps({"headers": len(report), **counts}), file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
