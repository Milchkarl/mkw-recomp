"""Checks a port of the code patches and version.c's addresses from one game version to the next, off the game.

Why: an update reorders main's functions but mostly keeps their code, so a port finds each address again by the code
around it (1.9.0, PR #1073). This checks such a port against the old version's, without running the game:
  sites   each site of the new patches file: its original word is in the new main, and the instructions around it are
          the old twin's (PC-relative fields masked; the twin named by "1.8.0's <offset>" in its comment, else the only
          old site of the set with the same original word); a bl into the patch page calls the same host offset.
  fields  version.c's code addresses of the two rows (function entries, return addresses, one store), the same way.
  data    version.c's race events: the RELATIVE slot of each holds a name getter returning the same AIGlobalSeq* name;
          frame_slot holds frame_update.
  seed    every GetSystemTick call in a function with the generator's 0x6c078965 (both versions), against the seed
          sites: what each file leaves alone.
  imports the SDK functions the new main imports and the old one does not; "?" when no string of runtime/ names it
          (no HOST_OVERRIDE): its SDK code runs, and one that opens a console service stops the game on IPC. Not all
          are: 1.0.0 -> 1.8.0 gives 91 "?" and 1.8.0 runs; 1.8.0 -> 1.9.0 gave 2, and one stopped the game (g190c).
A line per item; "!" marks one to look at. Exit 1 when a site's original word is not in the new main.

Usage: uv run tools/analisis/bin/port_check.py --old ~/Juegos/mkw-copias/1.8.0 --new ~/Juegos/mkw-copias/1.9.0 \
           --old-number 180 --new-number 190 [--new-patches recomp/patches-mkw-190.txt] [--only sites,fields,data,seed,imports]
The binary databases (seed, imports) are build/bindb-<number>.sqlite (bindb.py --exefs DIR --out ...); 1.0.0's is
build/bindb.sqlite. Patches files and version rows default to recomp/versions.py's and runtime/core/boot/version.c.
"""

import argparse
import re
import sqlite3
import sys
from collections import Counter
from pathlib import Path

from capstone import CS_ARCH_ARM64, CS_MODE_ARM, Cs

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "recomp"))
from nso import R_AARCH64_RELATIVE, Nso  # noqa: E402
from versions import VERSIONS  # noqa: E402

MD = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
PCREL = ("b", "bl", "adr", "adrp", "cbz", "cbnz", "tbz", "tbnz")
# version.c fields that are code: function entries compared over their first 24 instructions, return addresses and
# single instructions over the 8 on each side
FN_FIELDS = ("frame_update", "zstd_multiframe", "zstd_stream", "rb_create", "rb_alloc_init", "rb_pool_new",
             "rb_pool_init", "expheap_create", "display_set_fn", "pane_matrix_fn", "ui_focus_fn")  # fmt: skip
AT_FIELDS = ("display_store",)


class Exe:
    """One version's main: its image, its RELATIVE relocations and the patch page (first 4 KiB page after it)."""

    def __init__(self, game: Path):
        nso = Nso(str(game / "exefs/main"))
        self.img = bytes(nso.image)
        self.rel = {o: add for (o, kind, _s, add) in nso.relocs if kind == R_AARCH64_RELATIVE}
        self.page = (len(self.img) + 0xFFF) & ~0xFFF

    def word(self, off: int) -> int:
        return int.from_bytes(self.img[off : off + 4], "little")

    def shape(self, off: int, lo: int, hi: int) -> list[str]:
        """Instructions [off + 4*lo, off + 4*hi) as text, the PC-relative ones without their target."""
        out = []
        for k in range(lo, hi):
            p = off + 4 * k
            i = next(MD.disasm(self.img[p : p + 4], p), None)
            if i is None:
                out.append("?")
            elif i.mnemonic in PCREL or i.mnemonic.startswith("b."):
                out.append(f"{i.mnemonic} {i.op_str.split('#')[0]}")
            else:
                out.append(f"{i.mnemonic} {i.op_str}")
        return out


def differ(a: list[str], b: list[str]) -> int:
    """Instructions of a missing from b, order aside (a recompiled block reorders some)."""
    return sum((Counter(a) - Counter(b)).values())


def bl_target(word: int, pc: int) -> int | None:
    if word >> 26 != 0x25:
        return None
    imm = word & 0x3FFFFFF
    return pc + 4 * (imm - (1 << 26) if imm & 0x2000000 else imm)


def read_sites(path: Path) -> list[tuple[str, int, str, list[str], int | None]]:
    """(set, offset, original, replacements, the old twin's offset from a "1.8.0's <hex>" comment) of each site."""
    out = []
    for line in path.read_text().splitlines():
        f = line.split("#")[0].split()
        if len(f) >= 6 and f[0] == "site" and f[2] == "main":
            m = re.search(r"\d\.\d\.\d's ([0-9a-f]+)$|1\.8\.0's ([0-9a-f]+)", line.split("#", 1)[-1])
            twin = next((int(g, 16) for g in (m.groups() if m else ()) if g), None)
            out.append((f[1], int(f[3], 16), f[4], f[5:], twin))
    return out


def check_sites(old: Exe, new: Exe, old_p: Path, new_p: Path) -> int:
    olds = read_sites(old_p)
    bad_orig = 0
    news = read_sites(new_p)
    for st, off, orig, repl, twin in news:
        cands = [s for s in olds if s[0] == st]
        t = next((s for s in cands if s[1] == twin), None)
        if t is None:
            same = [s for s in cands if s[2] == orig]
            t = same[0] if len(same) == 1 else None
        notes = []
        if f"{new.word(off):08x}" != orig:
            notes.append(f"original {orig}, the new main has {new.word(off):08x}")
            bad_orig += 1
        if t is None:
            notes.append("no twin in the old file")
        else:
            d = differ(old.shape(t[1], -8, 9), new.shape(off, -8, 9))
            if d > 2:
                notes.append(f"{d}/17 instructions around are not the twin's")
            for rn, ro in zip(repl, t[3]):
                if rn.startswith("@") or ro.startswith("@"):
                    if rn != ro:
                        notes.append(f"replacement {rn}, the twin's {ro}")
                    continue
                tn, to = bl_target(int(rn, 16), off), bl_target(int(ro, 16), t[1])
                if (tn is None) != (to is None) or (tn is None and rn != ro):
                    notes.append(f"replacement {rn}, the twin's {ro}")
                elif tn is not None and to is not None and tn - new.page != to - old.page:
                    notes.append(f"calls patch page + {tn - new.page:#x}, the twin page + {to - old.page:#x}")
        twin_s = f" (old {t[1]:x})" if t else ""
        print(f"{'!' if notes else ' '} site {st} {off:x}{twin_s}" + "".join(f"; {n}" for n in notes))
    left = {(s[0], s[3][0]) for s in olds} - {(s[0], s[3][0]) for s in news}
    print(f"  sites: {len(news)} new, {len(olds)} old; sets only in the old file: "
          f"{sorted({s for s, _ in left} - {s[0] for s in news}) or 'none'}")  # fmt: skip
    return bad_orig


def version_rows() -> dict[int, dict[str, int]]:
    """runtime/core/boot/version.c's rows: {number: {field: value}} for the hex fields, race_events as a list."""
    text = (ROOT / "runtime/core/boot/version.c").read_text()
    rows = {}
    for block in re.split(r"\n    \{\n", text)[1:]:
        m = re.search(r"\.number = (\d+)", block)
        if not m:
            continue
        row: dict = {k: int(v, 16) for k, v in re.findall(r"\.(\w+) = (0x[0-9a-f]+)", block)}
        ev = re.search(r"RACE_EVENTS\(([^)]*)\)", block)
        row["race_events"] = [int(x, 16) for x in re.findall(r"0x[0-9a-f]+", ev.group(1))] if ev else []
        rows[int(m.group(1))] = row
    return rows


def check_fields(old: Exe, new: Exe, ro: dict, rn: dict) -> None:
    for name in sorted(k for k in rn if isinstance(rn[k], int) and k in ro):
        kind = "fn" if name in FN_FIELDS else "lr" if name.endswith("_lr") else "at" if name in AT_FIELDS else None
        if kind is None:
            continue
        a, b = ro[name], rn[name]
        lo, hi = (0, 24) if kind == "fn" else (-8, 9)
        d = differ(old.shape(a, lo, hi), new.shape(b, lo, hi))
        bl = ""
        if kind == "lr" and old.shape(a, -1, 0)[0].split()[0] != new.shape(b, -1, 0)[0].split()[0]:
            bl = "; the instruction before differs"
        print(f"{'!' if d > 3 or bl else ' '} field {name} {a:#x} -> {b:#x}: {d}/{hi - lo} instructions differ{bl}")


def getter_string(img: bytes, fn: int) -> str | None:
    """The C string an adrp/add pair in a name getter's first 8 instructions points to."""
    regs = {}
    for i in MD.disasm(img[fn : fn + 32], fn):
        ops = i.op_str.split(", ")
        if i.mnemonic == "adrp":
            regs[ops[0]] = int(ops[1].lstrip("#"), 16)
        elif i.mnemonic == "add" and len(ops) == 3 and ops[1] in regs and ops[2].startswith("#"):
            p = regs[ops[1]] + int(ops[2].lstrip("#"), 16)
            return img[p : img.index(b"\0", p)].decode(errors="replace") if p < len(img) else None
    return None


def check_data(old: Exe, new: Exe, ro: dict, rn: dict) -> None:
    for a, b in zip(ro["race_events"], rn["race_events"]):
        fa, fb = old.rel.get(a), new.rel.get(b)
        sa = getter_string(old.img, fa) if fa else None
        sb = getter_string(new.img, fb) if fb else None
        print(f"{'!' if sa != sb or sa is None else ' '} race event {a:#x} -> {b:#x}: {sa} | {sb}")
    for e, row, v in ((old, ro, "old"), (new, rn, "new")):
        got = e.rel.get(row.get("frame_slot", 0))
        ok = got == row.get("frame_update")
        print(f"{' ' if ok else '!'} frame_slot ({v}) {row.get('frame_slot', 0):#x} holds {got and hex(got)}, "
              f"frame_update {row.get('frame_update', 0):#x}")  # fmt: skip


def seed_calls(exe: Exe, db: Path) -> set[int]:
    """main offsets of the GetSystemTick calls whose function has the generator's 0x6c078965."""
    con = sqlite3.connect(db)
    base = con.execute("select base from module where name='main'").fetchone()[0]
    tick = [r[0] for r in con.execute("select addr from plt where module='main' and name like '%GetSystemTick%'")]
    rows = con.execute(
        f"select c.site, c.caller, f.end from call c join func f on f.addr = c.caller "
        f"where c.target in ({','.join(map(str, tick))})"
    ).fetchall()
    hits = set()
    for site, caller, end in rows:
        txt = " ".join(f"{i.mnemonic} {i.op_str};" for i in MD.disasm(exe.img[caller - base : end - base], caller))
        if "#0x8965" in txt and "#0x6c07" in txt:
            hits.add(site - base)
    return hits


def check_seed(old: Exe, new: Exe, args) -> None:
    for exe, num, patches in ((old, args.old_number, args.old_patches), (new, args.new_number, args.new_patches)):
        db = ROOT / ("build/bindb.sqlite" if num == 100 else f"build/bindb-{num}.sqlite")
        if not db.exists():
            print(f"! seed {num}: no {db.relative_to(ROOT)} (bindb.py --exefs ... --out {db.relative_to(ROOT)})")
            continue
        sites = {s[1] for s in read_sites(patches) if s[0] == "seed"}
        hits = seed_calls(exe, db)
        print(f"  seed {num}: {len(hits)} calls with the constant, {len(sites)} sites; left alone: "
              f"{', '.join(f'{x:x}' for x in sorted(hits - sites)) or 'none'}")  # fmt: skip
        if sites - hits:
            print(f"! seed {num}: sites with no such call: {', '.join(f'{x:x}' for x in sorted(sites - hits))}")


def main_imports(db: Path) -> dict[str, str]:
    """The names main imports, mangled to demangled (sym's imports; plt holds only the demangled one)."""
    con = sqlite3.connect(db)
    return dict(con.execute("select name, demangled from sym where module='main' and kind='import'").fetchall())


def replaced_symbols() -> set[str]:
    """Every mangled name a string literal of runtime/ holds: HOST_OVERRIDE's first argument, directly or through a
    #define (fs_host.c's S_* names)."""
    names = set()
    for p in (ROOT / "runtime").rglob("*.[ch]*"):
        names.update(re.findall(r'"(_Z[A-Za-z0-9_]+)"', p.read_text(encoding="utf-8", errors="replace")))
    return names


def check_imports(args) -> None:
    """The SDK functions the new main imports and the old one does not. One the runtime does not replace runs the
    SDK's own code, which for a console service opens it by IPC and stops the game (03/12/2026: 1.9.0's
    nn::fs::GetFreeSpaceSize, svc 0x1f at the first frame of g190c)."""
    dbs = [ROOT / ("build/bindb.sqlite" if n == 100 else f"build/bindb-{n}.sqlite")
           for n in (args.old_number, args.new_number)]  # fmt: skip
    if missing := [d for d in dbs if not d.exists()]:
        print(f"! imports: no {', '.join(str(d.relative_to(ROOT)) for d in missing)} (bindb.py --exefs ... --out ...)")
        return
    old_i, new_i = main_imports(dbs[0]), main_imports(dbs[1])
    new = sorted(new_i.keys() - old_i.keys())
    print(f"  imports: {len(new)} new in {args.new_number}, {len(old_i.keys() - new_i.keys())} gone")
    replaced = replaced_symbols()
    for name in new:
        shown = new_i[name] or name
        if name in replaced:
            print(f"  import {shown}: replaced by the runtime")
        else:
            print(f"? import {shown}: no string of runtime/ names it: its SDK code runs; read it for a service call")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--old", type=Path, required=True, help="the old version's copy (exefs/ inside)")
    ap.add_argument("--new", type=Path, required=True, help="the new version's copy")
    ap.add_argument("--old-number", type=int, required=True, help="RtGame.version: 100, 180, 190")
    ap.add_argument("--new-number", type=int, required=True)
    ap.add_argument("--old-patches", type=Path)
    ap.add_argument("--new-patches", type=Path)
    ap.add_argument("--only", default="sites,fields,data,seed,imports")
    args = ap.parse_args()
    by_number = {v.number: v.patches for v in VERSIONS}
    args.old_patches = args.old_patches or by_number[args.old_number]
    args.new_patches = args.new_patches or by_number.get(args.new_number)
    old, new = Exe(args.old.expanduser()), Exe(args.new.expanduser())
    only = set(args.only.split(","))
    bad = 0
    if "sites" in only:
        bad = check_sites(old, new, args.old_patches, args.new_patches)
    rows = version_rows()
    if only & {"fields", "data"}:
        if args.new_number not in rows:
            print(f"! version.c has no row {args.new_number}")
        else:
            if "fields" in only:
                check_fields(old, new, rows[args.old_number], rows[args.new_number])
            if "data" in only:
                check_data(old, new, rows[args.old_number], rows[args.new_number])
    if "seed" in only:
        check_seed(old, new, args)
    if "imports" in only:
        check_imports(args)
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
