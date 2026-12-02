#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.12"
# ///
"""Names the function behind `MODULE.dll+0xOFFSET` in a player's crash line, from that release's own DLL.

Why: #1004 (01/12/2026) crashed at `SDL3.dll+0x1d9de5`. Our SDL3.dll ships without symbols and the one built locally
is not byte-identical, so the 220 MB release zip was downloaded to disassemble one function by hand. This reads only
the zip's directory and that member from GitHub (HTTP range requests, a few MB), keeps it in
scratchpad/symbolize/<version>/, and prints the nearest exported symbol and the instructions around the address
(llvm-objdump; exports only, so a static function shows as the export before it plus an offset).

Usage: uv run tools/github/symbolize.py v0.1.20 SDL3.dll+0x1d9de5 [--asset windows-x64.zip] [--before 0x80]
       [--repo OWNER/REPO]
"""

from __future__ import annotations

import argparse
import io
import re
import shutil
import subprocess
import sys
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/github"))
import ghapi  # noqa: E402

CACHE = ROOT / "scratchpad/symbolize"


class HttpRange(io.RawIOBase):
    """A read-only, seekable view of a URL through Range requests: zipfile reads only what it needs."""

    def __init__(self, url: str) -> None:
        req = urllib.request.Request(url, method="HEAD")
        with urllib.request.urlopen(req, timeout=30) as r:
            self.url, self.size = r.url, int(r.headers["Content-Length"])
        self.pos = 0

    def seekable(self) -> bool:
        return True

    def readable(self) -> bool:
        return True

    def tell(self) -> int:
        return self.pos

    def seek(self, off: int, whence: int = 0) -> int:
        self.pos = off if whence == 0 else self.pos + off if whence == 1 else self.size + off
        return self.pos

    def read(self, n: int = -1) -> bytes:
        end = self.size if n < 0 else min(self.size, self.pos + n)
        if end <= self.pos:
            return b""
        req = urllib.request.Request(self.url, headers={"Range": f"bytes={self.pos}-{end - 1}"})
        with urllib.request.urlopen(req, timeout=60) as r:
            data = r.read()
        self.pos += len(data)
        return data

    def readinto(self, buffer) -> int:  # noqa: ANN001  (io's Buffer)
        view = memoryview(buffer).cast("B")
        data = self.read(len(view))
        view[: len(data)] = data
        return len(data)


def module_file(repo: str, version: str, asset_suffix: str, module: str) -> Path:
    dst = CACHE / version / module
    if dst.exists():
        return dst
    assets = ghapi.api(f"repos/{repo}/releases/tags/{version}")["assets"]
    asset = next((a for a in assets if a["name"].endswith(asset_suffix)), None)
    if not asset:
        sys.exit(f"symbolize: {version} has no asset ending in {asset_suffix}")
    with zipfile.ZipFile(HttpRange(asset["browser_download_url"])) as z:
        member = next((n for n in z.namelist() if n.rsplit("/", 1)[-1].lower() == module.lower()), None)
        if not member:
            sys.exit(f"symbolize: no {module} in {asset['name']}")
        dst.parent.mkdir(parents=True, exist_ok=True)
        with z.open(member) as src, open(dst, "wb") as out:
            shutil.copyfileobj(src, out)
    return dst


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("version", help="the release tag, e.g. v0.1.20")
    ap.add_argument("where", help="MODULE+0xOFFSET as the crash line prints it")
    ap.add_argument("--asset", default="windows-x64.zip", help="the release asset's name ending")
    ap.add_argument("--before", default="0x80", help="bytes disassembled before the address")
    ap.add_argument("--repo", default="adriadam10/mkw-recomp")
    args = ap.parse_args()
    m = re.fullmatch(r"(.+)\+0x([0-9a-fA-F]+)", args.where)
    if not m:
        sys.exit("symbolize: give MODULE+0xOFFSET, e.g. SDL3.dll+0x1d9de5")
    module, off = m.group(1), int(m.group(2), 16)
    if not shutil.which("llvm-objdump"):
        sys.exit("symbolize: llvm-objdump not found (pacman -S llvm)")
    f = module_file(args.repo, args.version, args.asset, module)
    head = subprocess.run(["llvm-objdump", "-p", str(f)], capture_output=True, text=True, check=True).stdout
    found = re.search(r"ImageBase\s+([0-9a-fA-F]+)", head)
    if not found:
        sys.exit(f"symbolize: {f.name} is not a PE file (no ImageBase)")
    base = int(found.group(1), 16)
    addr = base + off
    start, stop = addr - int(args.before, 16), addr + 0x20
    dis = subprocess.run(
        [
            "llvm-objdump",
            "-d",
            "--no-show-raw-insn",
            f"--start-address={start:#x}",
            f"--stop-address={stop:#x}",
            str(f),
        ],
        capture_output=True,
        text=True,
        check=True,
    ).stdout
    want = f"{addr:x}:"
    for line in dis.splitlines():
        if line.strip().startswith(want):
            line = f"{line}    <== {args.where}"
        if line.strip() and not line.startswith(str(f)) and "file format" not in line:
            print(line)
    print(f"symbolize: {f.relative_to(ROOT)}, image base {base:#x}, address {addr:#x}", file=sys.stderr)


if __name__ == "__main__":
    main()
