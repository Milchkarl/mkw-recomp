"""GitHub's API through the gh CLI, for the tools of this folder and the maintainers' own scripts.

Why: seven tools each wrapped `gh api` themselves, and the copies differed: two decoded gh's output with the
locale's code page, which fails on Windows (cp1252) with issue texts gh writes in UTF-8 (moderate.py), and the GraphQL
callers passed variables with -F (typed: "123" becomes a number) or -f by hand.

Usage: import ghapi (sys.path holding tools/github); ghapi.api("rate_limit"), ghapi.rest("repos/O/R/issues?per_page=100"),
ghapi.graphql(QUERY, owner="O", n=12).
"""

from __future__ import annotations

import json
import subprocess
from typing import Any


def api(*args: str, env: dict[str, str] | None = None) -> Any:
    """`gh api ARGS`, its JSON. gh writes UTF-8 whatever the code page."""
    out = subprocess.run(["gh", "api", *args], capture_output=True, encoding="utf-8", check=True, env=env).stdout
    return json.loads(out)


def rest(path: str, env: dict[str, str] | None = None) -> Any:
    """Every page of a REST path: lists joined into one, an object as it is."""
    pages = api("--paginate", "--slurp", path, env=env)
    return [x for p in pages for x in p] if pages and isinstance(pages[0], list) else pages[0]


def graphql(query: str, **variables: str | int | None) -> dict:
    """A GraphQL query's data: strings go as -f (as written), integers as -F (typed); None leaves a variable out.
    A failure stops with gh's own message."""
    args = ["gh", "api", "graphql", "-f", f"query={query}"]
    for k, v in variables.items():
        if v is not None:
            args += ["-F" if isinstance(v, int) else "-f", f"{k}={v}"]
    r = subprocess.run(args, capture_output=True, encoding="utf-8")
    if r.returncode:
        raise SystemExit(f"gh api graphql: {r.stderr.strip() or r.stdout.strip()}")
    return json.loads(r.stdout)["data"]
