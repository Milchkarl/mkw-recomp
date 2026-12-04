#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.12"
# ///
"""How each known error of signatures.toml matches the reports already fetched (dev/tools/issues.py's
scratchpad/issues/<n>/): how many logs carry all its strings, and how many of those end in an error line (FATAL, an
assertion) at all.

Why: the bot answers a log with the first signature whose strings are all in it. #220's were AMD's driver and the two
programs the device was lost after; those two programs are in logs that run fine, so 18 of its 27 matches had no
error and #1107's black screen was sent to the wrong issue (04/12/2026). A new or changed signature is measured here
before it goes in: matches without an error line are where it would answer wrongly.
Usage: uv run tools/github/sigcheck.py [ISSUE...] [--dir scratchpad/issues] [--all]
  ISSUE: only those signatures; --all lists every signature, not only those with matches lacking an error line.
"""

import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "runner"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from classify import load_signatures  # noqa: E402
from paths import ROOT  # noqa: E402

ERROR = re.compile(r"^(\[host\] )?FATAL|Assertion .* failed|^fatal signal", re.M)


def reports(top: Path) -> dict[Path, str]:
    """Every log and issue text under top, lower-cased once."""
    out = {}
    for p in sorted(top.glob("*/*")):
        if p.is_file() and p.suffix in (".log", ".md", ".txt"):
            out[p] = p.read_text(encoding="utf-8", errors="replace")
    return out


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("issues", nargs="*", type=int)
    ap.add_argument("--dir", type=Path, default=ROOT / "scratchpad/issues")
    ap.add_argument("--all", action="store_true")
    a = ap.parse_args()
    if not a.dir.is_dir():
        sys.exit(f"sigcheck: no {a.dir} (dev/tools/issues.py fetches the reports there)")
    texts = reports(a.dir)
    low = {p: t.lower() for p, t in texts.items()}
    sigs = [s for s in load_signatures() if not a.issues or s.issue in a.issues]
    print(f"{len(texts)} files under {a.dir}")
    for s in sigs:
        hits = [p for p, t in low.items() if all(part in t for part in s.all)]
        bare = [p for p in hits if not ERROR.search(texts[p])]
        if not (a.all or a.issues) and not bare:
            continue
        print(f"#{s.issue} {s.all}: {len(hits)} files match, {len(bare)} without an error line")
        for p in bare[:8]:
            print(f"  {p.relative_to(a.dir)}")


if __name__ == "__main__":
    main()
