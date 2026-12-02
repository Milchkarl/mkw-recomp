"""The native start screen's shell (runtime/ui/shell) and its home (runtime/ui/pages/home/home.cpp) without a window, GPU,
SDL or runtime: t_ui_shell.cpp is built with the shell's stack, view and mod-page renderer, the home, the real UI
registry (registry.c, compiled as C), the page titles, the UI kit, ImGui's four .cpp files and the rasteriser of
tests/ui/harness; the other core pages and the runtime's state are stubs inside the test. It checks the routing of
page ids, the page stack and its transition, the view (pages opened and left, the focus given back, Back, Play, Quit)
and a fake mod in the registry (home items, its [sidebar | content] page, events answered by the next build, its
toast, its pages closed under the player; a mod whose texts are catalogs, plugin/mod_text.c reading i18n/<lang>.json
from the test's folder: its page's title by key in English and in Brazilian Portuguese), then compares the home, the
mod's page (also the one from catalogs, in pt-BR) and a core page's frame with golden
PNGs in tests/ui/golden/ (shell_*.png). A failed comparison leaves <name>.actual.png and <name>.diff.png in the test's
temporary folder (printed on failure).

menu_text is the English of i18n/ui/mkw.pot, written into stub_text.cpp: a changed English text is a changed golden.
Regenerate the goldens with UPDATE_GOLDEN=1 (rewritten in place, then compressed) and look at the PNGs before
committing them.

Compilers: $CXX, else clang++, g++, `zig c++` (MKW_ZIG or zig on PATH); for registry.c $CC, else the C compiler
beside it (clang, gcc, `zig cc`). The shell's files must build without a warning under -Wall -Wextra.

Usage: uv run pytest tests/ui/shell/test_ui_shell.py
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
RT = ROOT / "runtime"
GOLDEN = ROOT / "tests/ui/golden/shell"
HARNESS = ROOT / "tests/ui/harness"
IMGUI = RT / "third_party/imgui"
KIT = RT / "ui/kit"
SHELL = RT / "ui/shell"
PAGES = RT / "ui/pages"
POT = ROOT / "i18n/ui/mkw.pot"
SOURCES = [src(SHELL, "shell_stack.cpp"), src(SHELL, "shell_view.cpp"), src(SHELL, "shell_modpage.cpp"), src(SHELL, "shell_feed.cpp"),
           src(PAGES, "home.cpp"), src(PAGES, "pages_titles.cpp")]  # fmt: skip
INCLUDES = [IMGUI, HARNESS, *tree(KIT), *tree(SHELL), *tree(PAGES), RT, RT / "third_party/stb", RT / "plugin", RT / "gfx/nvn/host",
            RT / "core/base", RT / "core/boot", RT / "cpu"]  # fmt: skip


def find_compilers() -> tuple[list[str], list[str]] | None:
    """The C++ and C compiler commands: $CXX / $CC, clang++ / clang, g++ / gcc, then zig c++ / zig cc."""
    cxx = cc = None
    if os.environ.get("CXX"):
        cxx = shlex.split(os.environ["CXX"], posix=os.name != "nt")
    if os.environ.get("CC"):
        cc = shlex.split(os.environ["CC"], posix=os.name != "nt")
    zig = os.environ.get("MKW_ZIG") or shutil.which("zig")
    for xx, c in (("clang++", "clang"), ("g++", "gcc")):
        if shutil.which(xx) and shutil.which(c):
            cxx, cc = cxx or [xx], cc or [c]
    if zig:
        cxx, cc = cxx or [zig, "c++"], cc or [zig, "cc"]
    return (cxx, cc) if cxx and cc else None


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
    return (
        'extern "C" {\n#include "ui_text.h"\n}\nextern "C" const char *menu_text(UiTextId id) {\n'
        f'  switch (id) {{\n{body}\n  default: return "";\n  }}\n}}\n'
    )


@pytest.fixture(scope="module")
def exe(tmp_path_factory: pytest.TempPathFactory) -> Path:
    found = find_compilers()
    if not found:
        pytest.skip("no C and C++ compiler (set CC and CXX, or install clang or zig)")
    cxx, cc = found
    work = tmp_path_factory.mktemp("ui_shell")
    out = work / ("t_ui_shell.exe" if os.name == "nt" else "t_ui_shell")
    env = dict(os.environ)
    if "zig" in Path(cxx[0]).name.lower() or "zig" in Path(cc[0]).name.lower():  # keep its cache out of the profile
        env.setdefault("ZIG_GLOBAL_CACHE_DIR", str(work / "zig-global"))
        env.setdefault("ZIG_LOCAL_CACHE_DIR", str(work / "zig-local"))
    incs = [f"-I{i}" for i in INCLUDES]
    # the registry is C (compound literals, designated initialisers): its own object, with the C compiler
    registry, log = [], ""
    for name in ("registry", "registry_tex"):  # with whose each mod's texture is
        registry.append(work / f"{name}.o")
        cmd = [*cc, "-std=gnu11", "-O1", "-D_GNU_SOURCE", "-Wall", "-Wextra", *WINDOWS, *incs, "-c",
               str(src(SHELL, f"{name}.c")), "-o", str(registry[-1])]  # fmt: skip
        r = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=600)
        assert r.returncode == 0, r.stdout + r.stderr
        log += r.stderr
    # a mod's catalogs (plugin/mod_text.c), C too: the fake mod's page in another language reads real files
    mod_text = work / "mod_text.o"
    cmd = [*cc, "-std=gnu11", "-O1", "-D_GNU_SOURCE", "-Wall", "-Wextra", *WINDOWS, *incs, "-c", str(RT / "plugin/mod_text.c"),
           "-o", str(mod_text)]  # fmt: skip
    r = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=600)
    assert r.returncode == 0, r.stdout + r.stderr
    log += r.stderr
    stub = work / "stub_text.cpp"
    stub.write_text(stub_text(), encoding="utf-8")
    srcs = [IMGUI / f for f in ("imgui.cpp", "imgui_draw.cpp", "imgui_tables.cpp", "imgui_widgets.cpp")]
    srcs += [HARNESS / "raster.cpp", HARNESS / "golden.cpp", *sorted(KIT.rglob("*.cpp")), *SOURCES, stub]
    srcs += [ROOT / "tests/ui/shell/t_ui_shell.cpp"]
    # -ffp-contract=off: no fused multiply-add, so the same bytes on every compiler and CPU.
    cmd = [*cxx, "-std=c++17", "-O1", "-ffp-contract=off", "-D_GNU_SOURCE", "-Wall", "-Wextra", *WINDOWS, *incs,
           *map(str, srcs), *map(str, registry), str(mod_text), "-o", str(out)]  # fmt: skip
    r = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=1200)
    assert r.returncode == 0, r.stdout + r.stderr
    log += r.stderr
    # Our own files build warning-free (ImGui's and the kit's own warnings are not the shell's to chase).
    mine = (str(SHELL), "home.cpp", "t_ui_shell.cpp", "mod_text.c")
    ours = [ln for ln in log.splitlines() if "warning:" in ln and any(m in ln for m in mine)]
    assert not ours, "\n".join(ours)
    return out


def test_ui_shell(exe: Path) -> None:
    out_dir = exe.parent / "out"
    out_dir.mkdir(exist_ok=True)
    r = subprocess.run([str(exe), str(GOLDEN), str(out_dir)], capture_output=True, text=True, timeout=600)
    assert r.returncode == 0, f"{r.stdout}{r.stderr}\n(diff images in {out_dir})"
    assert "ok checks" in r.stdout
    assert r.stdout.strip().endswith("ok")
    if os.environ.get("UPDATE_GOLDEN", "") not in ("", "0"):
        for png in GOLDEN.glob("shell_*.png"):
            recompress(png)
