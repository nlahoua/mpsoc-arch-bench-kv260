#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Validate all relative Markdown links and image embeds across README.md and docs/*.md."""
from __future__ import annotations

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
LINK_RE = re.compile(r"!?\[[^\]]*\]\(([^)]+)\)")


def check_file(md_path: pathlib.Path) -> list[str]:
    errs: list[str] = []
    text = md_path.read_text(encoding="utf-8", errors="replace")
    for ln, line in enumerate(text.splitlines(), 1):
        for m in LINK_RE.finditer(line):
            raw = m.group(1).strip().split("#", 1)[0].strip()
            if not raw or raw.startswith(("http://", "https://", "mailto:", "file://")):
                continue
            target = (md_path.parent / raw).resolve()
            if not target.exists():
                errs.append(f"{md_path.relative_to(ROOT)}:{ln}: missing -> {raw}")
    return errs


def main() -> int:
    files = (
        [ROOT / "README.md", ROOT / "CHANGELOG.md", ROOT / "CONTRIBUTING.md"]
        + sorted((ROOT / "docs").glob("*.md"))
        + sorted((ROOT / "data" / "processed").glob("*.md"))
    )
    all_errs: list[str] = []
    checked = 0
    for f in files:
        if f.is_file():
            checked += 1
            all_errs.extend(check_file(f))
    if all_errs:
        print("\n".join(all_errs), file=sys.stderr)
        print(f"[check_links] FAIL: {len(all_errs)} broken link(s) in {checked} file(s)", file=sys.stderr)
        return 1
    print(f"[check_links] PASS: 0 broken links across {checked} markdown file(s).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
