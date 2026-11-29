#!/usr/bin/env python3
"""Refuses the commonest rewrites of a shared helper in the Python tools being committed, naming the module to use.
Why: on 29/11/2026, 12 groups of tools had each rewritten a helper that already existed (gh api calls, a file's
sha256, frames.tsv readers, the build/run folder); AGENTS.md (Conventions) lists the shared modules.
Only lines the commit adds count, in .py files under tools/ of the repo checked: a file that already had one is not
refused when it is touched for something else. --git DIR checks another clone's staged tools (a maintainer's own
scripts that import these helpers).

Run by tools/git/pre-commit; exit 1 with file:line and the module to use.
Usage: uv run tools/git/shared_helpers.py [--git DIR]
"""

from __future__ import annotations

import argparse
import ast
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCOPE = "tools/"

GH_API = re.compile(r"""["']gh["']\s*,\s*["']api["']""")
OK = "# shared-helpers: ok"  # on the line or the one above, with the reason the shared module does not fit
TSV_READER = re.compile(r"""csv\.(Dict)?[Rr]eader\(.*delimiter\s*=\s*["']\\t["']""")
RUN_DIR = re.compile(r"""["']build/run["']|["']build["']\s*\)?\s*/\s*["']run["']""")


def hash_loops(tree: ast.AST) -> list[int]:
    """Lines of a loop that reads a stream in blocks only to feed a hash: `while b := f.read(n): h.update(b)` or
    `for b in iter(lambda: f.read(n), b"")`. A loop that also writes the block (a download) is left alone."""
    found = []
    for node in ast.walk(tree):
        if isinstance(node, ast.While) and isinstance(node.test, ast.NamedExpr):
            reads = _calls_read(node.test.value)
        elif isinstance(node, ast.For) and isinstance(node.iter, ast.Call):
            reads = getattr(node.iter.func, "id", "") == "iter" and any(_calls_read(a) for a in node.iter.args)
        else:
            continue
        if not reads or len(node.body) != 1:
            continue
        stmt = node.body[0]
        if isinstance(stmt, ast.Expr) and isinstance(stmt.value, ast.Call):
            if getattr(stmt.value.func, "attr", "") == "update":
                found.append(node.lineno)
    return found


def _calls_read(node: ast.AST) -> bool:
    return any(isinstance(n, ast.Call) and getattr(n.func, "attr", "") == "read" for n in ast.walk(node))


def check(path: str, text: str, added: set[int]) -> list[str]:
    """The refusals for one file: path relative to the public repo's root, its staged text, the lines the commit adds."""
    out = []
    lines = text.splitlines()

    def hit(n: int, what: str) -> None:
        out.append(f"{path}:{n}: {what}")

    for n in sorted(added):
        line = lines[n - 1] if 0 < n <= len(lines) else ""
        if OK in line or (n > 1 and OK in lines[n - 2]):
            continue
        if GH_API.search(line) and path != "tools/github/ghapi.py":
            hit(n, "gh api called directly: use tools/github/ghapi.py (REST pages, GraphQL, UTF-8)")
        if TSV_READER.search(line) and ".frames.tsv" in text and path != "tools/runner/abstat.py":
            hit(n, "frames.tsv read with csv: use tools/runner/abstat.py read_rows")
        if RUN_DIR.search(line) and path != "tools/runner/paths.py":
            hit(n, "build/run spelled out: use tools/runner/paths.py run_dir() (honours MKW_RUN_DIR)")
    try:
        tree = ast.parse(text)
    except SyntaxError:
        return out
    for n in hash_loops(tree):
        if n in added:
            hit(n, "a file hashed block by block: use hashlib.file_digest(f, 'sha256')")
    return out


def staged(git: Path) -> dict[str, set[int]]:
    """Staged .py files under tools/ and the line numbers each one adds."""
    diff = subprocess.run(
        ["git", "-C", str(git), "diff", "--cached", "-U0", "--diff-filter=ACM", "--no-color", "--", "*.py"],
        capture_output=True, text=True, encoding="utf-8", errors="replace", check=True,
    ).stdout  # fmt: skip
    files: dict[str, set[int]] = {}
    current = None
    for line in diff.splitlines():
        if line.startswith("+++ "):
            name = line[6:] if line.startswith("+++ b/") else None
            current = name if name and name.startswith(SCOPE) else None
            if current:
                files[current] = set()
        elif current and line.startswith("@@"):
            m = re.match(r"@@ -\S+ \+(\d+)(?:,(\d+))? @@", line)
            if m:
                start, count = int(m[1]), int(m[2] if m[2] is not None else 1)
                files[current].update(range(start, start + count))
    return files


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--git", type=Path, default=ROOT, help="the repo whose staged files to check (default this one)")
    a = ap.parse_args()
    git = a.git.resolve()
    bad = []
    for path, added in staged(git).items():
        text = subprocess.run(
            ["git", "-C", str(git), "show", f":{path}"],
            capture_output=True, text=True, encoding="utf-8", errors="replace", check=True,
        ).stdout  # fmt: skip
        bad += check(path, text, added)
    if bad:
        print("shared_helpers: a shared helper rewritten (AGENTS.md, Conventions):", *bad, sep="\n", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
