"""The headless rasteriser of Dear ImGui draw data (tests/ui/harness/raster.cpp, golden.cpp) that the UI kit's
golden-image tests stand on: built with ImGui's four .cpp files and t_ui_raster.cpp, it draws shapes, text, a clipped
rectangle and the fill rule's shared edge on a context with no back end and compares each with a PNG in
tests/ui/golden/. A failed comparison leaves <name>.actual.png and <name>.diff.png in the test's temporary
folder (printed on failure).

Compiler: $CXX, else clang++, else g++, else `zig c++` (MKW_ZIG or zig on PATH). Regenerate the goldens with
UPDATE_GOLDEN=1 (they are rewritten in place; review the PNGs before committing).

Usage: uv run pytest tests/ui/raster/test_ui_raster.py
"""

import os
import shlex
import shutil
import subprocess
from pathlib import Path

import pytest


# Windows runners pair LLVM's clang with MSVC's STL and CRT: the STL may demand a newer Clang than the image installs
# (STL1000 on MSVC 14.52) and the CRT deprecates fopen, strcpy and getenv, warnings the build must not have (as
# tests/translator/test_warp32.py and tests/runtime/test_nup.py).
WINDOWS = (
    ["-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH", "-D_CRT_SECURE_NO_WARNINGS", "-D_CRT_NONSTDC_NO_DEPRECATE"]
    if os.name == "nt"
    else []
)

ROOT = Path(__file__).resolve().parents[3]
GOLDEN = ROOT / "tests/ui/golden/raster"
KIT_TEST = ROOT / "tests/ui/harness"
IMGUI = ROOT / "runtime/third_party/imgui"


def find_cxx() -> list[str] | None:
    """The C++ compiler command: $CXX, clang++, g++, then zig c++."""
    if os.environ.get("CXX"):
        return shlex.split(os.environ["CXX"], posix=os.name != "nt")
    for name in ("clang++", "g++"):
        if shutil.which(name):
            return [name]
    zig = os.environ.get("MKW_ZIG") or shutil.which("zig")
    return [zig, "c++"] if zig else None


@pytest.fixture(scope="module")
def exe(tmp_path_factory: pytest.TempPathFactory) -> Path:
    cxx = find_cxx()
    if not cxx:
        pytest.skip("no C++ compiler (set CXX, or install clang++ or zig)")
    work = tmp_path_factory.mktemp("ui_raster")
    out = work / ("t_ui_raster.exe" if os.name == "nt" else "t_ui_raster")
    srcs = [IMGUI / f for f in ("imgui.cpp", "imgui_draw.cpp", "imgui_tables.cpp", "imgui_widgets.cpp")]
    srcs += [KIT_TEST / "raster.cpp", KIT_TEST / "golden.cpp", ROOT / "tests/ui/raster/t_ui_raster.cpp"]
    env = dict(os.environ)
    if cxx[-1] == "c++":  # zig: keep its cache out of the user's profile and the repo
        env.setdefault("ZIG_GLOBAL_CACHE_DIR", str(work / "zig-global"))
        env.setdefault("ZIG_LOCAL_CACHE_DIR", str(work / "zig-local"))
    # -ffp-contract=off: no fused multiply-add, so the same bytes on every compiler and CPU.
    cmd = [*cxx, "-std=c++17", "-O1", "-ffp-contract=off", "-Wall", "-Wextra", *WINDOWS, "-I", str(IMGUI),
           "-I", str(KIT_TEST), "-I", str(ROOT / "runtime/third_party/stb"),
           *map(str, srcs), "-o", str(out)]  # fmt: skip
    r = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=600)
    assert r.returncode == 0, r.stdout + r.stderr
    # Our own files build warning-free (ImGui's own warnings are not ours to chase).
    mine = (str(KIT_TEST), "t_ui_raster.cpp")
    ours = [ln for ln in r.stderr.splitlines() if "warning:" in ln and any(m in ln for m in mine)]
    assert not ours, "\n".join(ours)
    return out


def test_ui_raster(exe: Path) -> None:
    out_dir = exe.parent / "out"
    r = subprocess.run([str(exe), str(GOLDEN), str(out_dir)], capture_output=True, text=True, timeout=120)
    assert r.returncode == 0, f"{r.stdout}{r.stderr}\n(diff images in {out_dir})"
    assert r.stdout.strip().endswith("ok")
