"""The UI kit (runtime/ui/kit) without a window, GPU or back end: t_ui_kit.cpp is built with the kit's sources, ImGui's
four .cpp files and the rasteriser of tests/ui/harness, then checks the kit's logic (theme contrast, stage fit, wrap
and trim, toast timing, focus and navigation, pointer taps and drags, the modal stack, the on-screen keyboard, the
controllers' families and glyphs) and compares every page of the kit's gallery with a golden PNG in tests/ui/golden/
(kit_*.png). A failed comparison leaves <name>.actual.png and <name>.diff.png in the test's temporary folder (printed
on failure).

Compiler: $CXX, else clang++, else g++, else `zig c++` (MKW_ZIG or zig on PATH). The kit's own files must build
without a warning under -Wall -Wextra. Regenerate the goldens with UPDATE_GOLDEN=1 (rewritten in place, then
compressed here: the harness writes PNGs uncompressed, 2 MB a page); look at the PNGs before committing them.
MKW_UI_KIT_FULL=<folder> also writes every page at 1920 x 1080 there, to look at.

Usage: uv run pytest tests/ui/kit/test_ui_kit.py
"""

import os
import shlex
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "harness"))
from ui_sources import tree  # noqa: E402

# Windows runners pair LLVM's clang with MSVC's STL and CRT: the STL may demand a newer Clang than the image installs
# (STL1000 on MSVC 14.52) and the CRT deprecates fopen, strcpy and getenv, warnings the build must not have (as
# tests/translator/test_warp32.py and tests/runtime/test_nup.py).
WINDOWS = (
    ["-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH", "-D_CRT_SECURE_NO_WARNINGS", "-D_CRT_NONSTDC_NO_DEPRECATE"]
    if os.name == "nt"
    else []
)

ROOT = Path(__file__).resolve().parents[3]
GOLDEN = ROOT / "tests/ui/golden/kit"
HARNESS = ROOT / "tests/ui/harness"
IMGUI = ROOT / "runtime/third_party/imgui"
KIT = ROOT / "runtime/ui/kit"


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


@pytest.fixture(scope="module")
def exe(tmp_path_factory: pytest.TempPathFactory) -> Path:
    cxx = find_cxx()
    if not cxx:
        pytest.skip("no C++ compiler (set CXX, or install clang++ or zig)")
    work = tmp_path_factory.mktemp("ui_kit")
    out = work / ("t_ui_kit.exe" if os.name == "nt" else "t_ui_kit")
    srcs = [IMGUI / f for f in ("imgui.cpp", "imgui_draw.cpp", "imgui_tables.cpp", "imgui_widgets.cpp")]
    srcs += [
        HARNESS / "raster.cpp",
        HARNESS / "golden.cpp",
        *sorted(KIT.rglob("*.cpp")),
        ROOT / "tests/ui/kit/t_ui_kit.cpp",
    ]
    env = dict(os.environ)
    if cxx[-1] == "c++":  # zig: keep its cache out of the user's profile and the repo
        env.setdefault("ZIG_GLOBAL_CACHE_DIR", str(work / "zig-global"))
        env.setdefault("ZIG_LOCAL_CACHE_DIR", str(work / "zig-local"))
    # -ffp-contract=off: no fused multiply-add, so the same bytes on every compiler and CPU.
    cmd = [*cxx, "-std=c++17", "-O1", "-ffp-contract=off", "-Wall", "-Wextra", *WINDOWS, "-I", str(IMGUI), "-I", str(HARNESS),
           *(f"-I{d}" for d in tree(KIT)), "-I", str(ROOT / "runtime/third_party/stb"), *map(str, srcs), "-o", str(out)]  # fmt: skip
    r = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=900)
    assert r.returncode == 0, r.stdout + r.stderr
    # Our own files build warning-free (ImGui's own warnings are not ours to chase).
    mine = (str(KIT), str(HARNESS), "t_ui_kit.cpp")
    ours = [ln for ln in r.stderr.splitlines() if "warning:" in ln and any(m in ln for m in mine)]
    assert not ours, "\n".join(ours)
    return out


def test_ui_kit(exe: Path) -> None:
    out_dir = exe.parent / "out"
    out_dir.mkdir(exist_ok=True)
    args = [str(exe), str(GOLDEN), str(out_dir)]
    full = os.environ.get("MKW_UI_KIT_FULL")
    if full:
        Path(full).mkdir(parents=True, exist_ok=True)
        args = [str(exe), str(GOLDEN), full, "--full"]
    r = subprocess.run(args, capture_output=True, text=True, timeout=600)
    assert r.returncode == 0, f"{r.stdout}{r.stderr}\n(diff images in {full or out_dir})"
    assert "ok checks" in r.stdout
    assert r.stdout.strip().endswith("ok")
    if os.environ.get("UPDATE_GOLDEN", "") not in ("", "0"):
        for png in GOLDEN.glob("kit_*.png"):
            recompress(png)
