"""The native UI's smaller core pages (runtime/ui/pages: setup, update, profiles, whats_new, about, tools, titles)
without a window, GPU or runtime: t_pages_misc.cpp is built with the pages' drawing files (*_view.cpp, pages_titles.cpp),
the UI kit's sources, ImGui's four .cpp files and the rasteriser of tests/ui/harness. Each page is fed a fake snapshot of
the state the runtime would give it; the test checks what a press answers (the setup's start and cancel, the update's
buttons, a profile's rename through the on-screen keyboard and its removal behind a question, the tools' jobs) and
compares every page with a golden PNG in tests/ui/golden/ (pages_misc_*.png). A failed comparison leaves <name>.actual.png
and <name>.diff.png in the test's temporary folder (printed on failure).

menu_text is the English of i18n/ui/mkw.pot: the test writes it into stub_text.cpp, so the pages' own text is what is
drawn, and a changed English text is a changed golden. Regenerate the goldens with UPDATE_GOLDEN=1 (rewritten in place,
then compressed) and look at the PNGs before committing them.

Compiler: $CXX, else clang++, else g++, else `zig c++` (MKW_ZIG or zig on PATH). The pages' files must build without a
warning under -Wall -Wextra.

Usage: uv run pytest tests/ui/pages/test_pages_misc.py
"""

import os
import re
import shlex
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "harness"))
from ui_sources import src, tree  # noqa: E402

# Windows runners pair LLVM's clang with MSVC's STL and CRT: the STL may demand a newer Clang than the image installs
# (STL1000 on MSVC 14.52) and the CRT deprecates fopen, strcpy and getenv, warnings the build must not have (as
# tests/translator/test_warp32.py and tests/runtime/test_nup.py).
WINDOWS = (
    ["-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH", "-D_CRT_SECURE_NO_WARNINGS", "-D_CRT_NONSTDC_NO_DEPRECATE"]
    if os.name == "nt"
    else []
)

ROOT = Path(__file__).resolve().parents[3]
GOLDEN = ROOT / "tests/ui/golden/pages"
HARNESS = ROOT / "tests/ui/harness"
IMGUI = ROOT / "runtime/third_party/imgui"
KIT = ROOT / "runtime/ui/kit"
PAGES = ROOT / "runtime/ui/pages"
VIEWS = [
    "setup_view.cpp",
    "update_view.cpp",
    "profiles_view.cpp",
    "whats_new_view.cpp",
    "whats_new_notes.cpp",
    "about_view.cpp",
    "tools_view.cpp",
    "pages_titles.cpp",
]
POT = ROOT / "i18n/ui/mkw.pot"


def find_cxx() -> list[str] | None:
    """The C++ compiler command: $CXX, clang++, g++, then zig c++."""
    if os.environ.get("CXX"):
        return shlex.split(os.environ["CXX"], posix=os.name != "nt")
    for name in ("clang++", "g++"):
        if shutil.which(name):
            return [name]
    zig = os.environ.get("MKW_ZIG") or shutil.which("zig")
    return [zig, "c++"] if zig else None


def recompress(png: Path) -> None:
    """Rewrite a PNG with its pixel data deflated (the harness stores it raw); the pixels do not change."""
    data = png.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", png
    at, chunks, idat = 8, [], b""
    while at < len(data):
        (size,) = struct.unpack(">I", data[at : at + 4])
        kind, body = data[at + 4 : at + 8], data[at + 8 : at + 8 + size]
        at += 12 + size
        if kind == b"IDAT":
            idat += body
        else:
            chunks.append((kind, body))
    packed = zlib.compress(zlib.decompress(idat), 9)
    out = data[:8]
    for kind, body in chunks:
        if kind == b"IEND":
            out += struct.pack(">I", len(packed)) + b"IDAT" + packed + struct.pack(">I", zlib.crc32(b"IDAT" + packed))
        out += struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    if len(out) < len(data):
        png.write_bytes(out)


def stub_text() -> str:
    """menu_text as a switch over mkw.pot's English: each entry's msgctxt is its UiTextId, its msgid a C string."""
    cases = []
    for block in re.split(r"\n\s*\n", POT.read_text(encoding="utf-8").replace("\r\n", "\n").strip()):
        ctx = re.search(r'^msgctxt "(\w+)"', block, re.M)
        msgid = re.search(r"^msgid (.*?)^msgstr", block, re.M | re.S)
        if ctx and msgid and ctx[1].startswith("UI_"):
            cases.append(f"    case {ctx[1]}: return {msgid[1].strip()};")
    body = "\n".join(cases)
    return f'extern "C" {{\n#include "ui_text.h"\n}}\nextern "C" const char *menu_text(UiTextId id) {{\n  switch (id) {{\n{body}\n  default: return "";\n  }}\n}}\n'


@pytest.fixture(scope="module")
def exe(tmp_path_factory: pytest.TempPathFactory) -> Path:
    cxx = find_cxx()
    if not cxx:
        pytest.skip("no C++ compiler (set CXX, or install clang++ or zig)")
    work = tmp_path_factory.mktemp("ui_pages_misc")
    out = work / ("t_pages_misc.exe" if os.name == "nt" else "t_pages_misc")
    stub = work / "stub_text.cpp"
    stub.write_text(stub_text(), encoding="utf-8")
    srcs = [IMGUI / f for f in ("imgui.cpp", "imgui_draw.cpp", "imgui_tables.cpp", "imgui_widgets.cpp")]
    srcs += [HARNESS / "raster.cpp", HARNESS / "golden.cpp", *sorted(KIT.rglob("*.cpp"))]
    srcs += [src(PAGES, v) for v in VIEWS] + [stub, ROOT / "tests/ui/pages/t_pages_misc.cpp"]
    env = dict(os.environ)
    if cxx[-1] == "c++":  # zig: keep its cache out of the user's profile and the repo
        env.setdefault("ZIG_GLOBAL_CACHE_DIR", str(work / "zig-global"))
        env.setdefault("ZIG_LOCAL_CACHE_DIR", str(work / "zig-local"))
    incs = [
        IMGUI,
        HARNESS,
        *tree(KIT),
        *tree(PAGES),
        ROOT / "runtime",
        ROOT / "runtime/third_party/stb",
        ROOT / "runtime/gfx/nvn/host",
        ROOT / "runtime/core/base",
    ]
    # -ffp-contract=off: no fused multiply-add, so the same bytes on every compiler and CPU.
    cmd = [*cxx, "-std=c++17", "-O1", "-ffp-contract=off", "-Wall", "-Wextra", *WINDOWS, *[f"-I{i}" for i in incs], *map(str, srcs), "-o", str(out)]  # fmt: skip
    r = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=1200)
    assert r.returncode == 0, r.stdout + r.stderr
    # Our own files build warning-free (ImGui's and the kit's own warnings are not these pages' to chase).
    mine = (str(PAGES), "t_pages_misc.cpp")
    ours = [ln for ln in r.stderr.splitlines() if "warning:" in ln and any(m in ln for m in mine)]
    assert not ours, "\n".join(ours)
    return out


def test_pages_misc(exe: Path) -> None:
    out_dir = exe.parent / "out"
    out_dir.mkdir(exist_ok=True)
    r = subprocess.run([str(exe), str(GOLDEN), str(out_dir)], capture_output=True, text=True, timeout=600)
    assert r.returncode == 0, f"{r.stdout}{r.stderr}\n(diff images in {out_dir})"
    assert "ok checks" in r.stdout
    assert r.stdout.strip().endswith("ok")
    if os.environ.get("UPDATE_GOLDEN", "") not in ("", "0"):
        for png in GOLDEN.glob("pages_misc_*.png"):
            recompress(png)
