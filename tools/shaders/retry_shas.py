"""Re-translate the given census sha1s, or with --reason the programs of build/spirv/failed.tsv whose reason starts
with one of the given prefixes; print each outcome (with --reason, counted by outcome) and update their rows of
build/spirv/failed.tsv (the pre-commit wants it no older than any result: without this, a commit of a few retranslated
programs needed a whole translate.py pass, 12/11/2026). retry_failed.py was the --reason form, without the update.

Usage: retry_shas.py SHA1... | retry_shas.py --reason PREFIX..."""

import argparse
import csv
import sys
from collections import Counter
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FAILED = ROOT / "build/spirv/failed.tsv"
sys.path.insert(0, str(ROOT / "tools/shaders"))
import translate as T  # noqa: E402


def with_reason(prefixes: list[str]) -> list[str]:
    """The programs of failed.tsv whose reason starts with one of prefixes."""
    shas = []
    for line in FAILED.read_text().splitlines():
        reason, _, rest = line.partition("\t")
        if any(reason.startswith(p) for p in prefixes):
            shas += rest.split()
    return shas


def update_failed(outcomes: dict[str, str]) -> None:
    """failed.tsv (reason, programs; as translate.py writes it) with these programs' rows replaced."""
    failed: dict[str, list[str]] = {}
    if FAILED.exists():
        for line in FAILED.read_text().splitlines():
            why, _, shas = line.partition("\t")
            failed[why] = [s for s in shas.split() if s not in outcomes]
    for sha, why in outcomes.items():
        if why != "ok":
            failed.setdefault(why, []).append(sha)
    FAILED.write_text("".join(f"{w}\t{' '.join(s)}\n" for w, s in sorted(failed.items(), key=lambda x: -len(x[1])) if s))


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("items", nargs="+", help="census sha1s, or reason prefixes with --reason")
    ap.add_argument("--reason", action="store_true", help="items are failed.tsv reason prefixes")
    a = ap.parse_args()
    shas = with_reason(a.items) if a.reason else a.items
    idx = {r["sha1"]: r["stage"] for r in csv.DictReader((ROOT / "build/shaders/index.csv").open())}
    jobs = [(s, idx[s], str(ROOT / "build/shaders"), str(ROOT / "build/spirv"), False, T.translator_hash()) for s in shas]
    outcomes = {}
    with ProcessPoolExecutor(initializer=T.init) as pool:
        for s, r in pool.map(T.work, jobs):
            if not a.reason:
                print(s[:12], r[:150])
            outcomes[s] = r
    if a.reason:
        for k, n in Counter(outcomes.values()).most_common():
            print(n, k[:150])
    update_failed(outcomes)


if __name__ == "__main__":
    main()
