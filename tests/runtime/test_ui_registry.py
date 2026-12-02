"""The UI registry (runtime/ui/shell/registry/registry.c) and the plugins' "ui" extension (runtime/plugin/ui_ext.c, mkw_ui.h),
built alone with t_ui_registry.c, which stubs the rest of the runtime: limits and validation, registrations coming and
going, the build pass and its events, a canvas's checked triangles, the extension's lookup from an old-size plugin API
table, the start screen's load point (enabled mods only, only libraries whose file names mkw_ui_init), and a mod's
catalogs (runtime/plugin/mod_text.c: i18n/<lang>.json read from a temporary mod folder, the chain of languages, a change
of language, broken files, the limits, MkwUiApi.text / format, the builder's tr / trf, registrations with a *_key).

Why the platform's own guard is linked in: a plugin's callback that faults must cost only that plugin's pages, also in
the start screen's process, which never calls mem_init. With the real plat_guard_run (win32_mem.c + win32_jmp.c on
Windows, linux_mem.c + linux_share.c on Linux) and only plat_crash_hook installed, as main.c's run_launcher does, the test faults in a
build, a canvas's draw, an activate and a mkw_ui_init and goes on. Where that platform file does not build alone
(another OS, a compiler without its headers) the guard is a stub and the fault cases are left out.

Compiler: $CC, else clang, cc, gcc, else `zig cc` (MKW_ZIG or zig on PATH).

Usage: uv run pytest tests/runtime/test_ui_registry.py
"""

import os
import shlex
import shutil
import subprocess
import sys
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

ROOT = Path(__file__).resolve().parents[2]
RT = ROOT / "runtime"
SOURCES = [ROOT / "tests/runtime/t_ui_registry.c", RT / "ui/shell/registry/registry.c", RT / "ui/shell/registry/registry_tex.c",
           RT / "plugin/ui_ext.c", RT / "plugin/mod_text.c"]  # fmt: skip
INCLUDES = [RT, RT / "plugin", RT / "ui/shell/registry", RT / "core/base", RT / "platform"]
if os.name == "nt":
    GUARD, GUARD_LIBS = [RT / "platform/win32_mem.c", RT / "platform/win32_jmp.c"], ["-lpsapi", "-lbcrypt", "-lpdh"]
elif sys.platform.startswith("linux"):
    GUARD, GUARD_LIBS = [RT / "platform/linux_mem.c", RT / "platform/linux_share.c"], []
else:
    GUARD, GUARD_LIBS = [], []


def find_cc() -> list[str] | None:
    """The C compiler command: $CC, clang, cc, gcc, then zig cc."""
    if os.environ.get("CC"):
        return shlex.split(os.environ["CC"], posix=os.name != "nt")
    for name in ("clang", "cc", "gcc"):
        if shutil.which(name):
            return [name]
    zig = os.environ.get("MKW_ZIG") or shutil.which("zig")
    return [zig, "cc"] if zig else None


def build(cc: list[str], work: Path, real_guard: bool) -> tuple[Path | None, str]:
    exe = work / ("t_ui_registry.exe" if os.name == "nt" else "t_ui_registry")
    env = dict(os.environ)
    if cc[0].lower().endswith(("zig", "zig.exe")):  # keep its cache out of the user's profile and the repo
        env.setdefault("ZIG_GLOBAL_CACHE_DIR", str(work / "zig-global"))
        env.setdefault("ZIG_LOCAL_CACHE_DIR", str(work / "zig-local"))
    cmd = [*cc, "-std=gnu11", "-O1", "-D_GNU_SOURCE", "-Wall", "-Wextra", *WINDOWS, *(f"-I{d}" for d in INCLUDES)]
    cmd += [*map(str, SOURCES), "-o", str(exe)]
    if real_guard:
        cmd += ["-DT_REAL_GUARD", *map(str, GUARD), *GUARD_LIBS]
    r = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=600)
    return (exe if r.returncode == 0 else None), r.stdout + r.stderr


@pytest.fixture(scope="module")
def built(tmp_path_factory: pytest.TempPathFactory) -> tuple[Path, bool]:
    cc = find_cc()
    if not cc:
        pytest.skip("no C compiler (set CC, or install clang or zig)")
    work = tmp_path_factory.mktemp("ui_registry")
    exe, log, real = None, "", False
    if GUARD:
        exe, log = build(cc, work, True)
        real = exe is not None
    if not exe:
        exe, log = build(cc, work, False)
    assert exe, log
    # Our own files build warning-free (the platform file is the runtime build's to keep so).
    mine = ("t_ui_registry.c", "registry.c", "registry_tex.c", "ui_ext.c", "mod_text.c", "registry.h", "registry_tex.h",
            "mkw_ui.h", "ui_ext.h", "mod_text.h")
    ours = [ln for ln in log.splitlines() if "warning:" in ln and any(m in ln for m in mine)]
    assert not ours, "\n".join(ours)
    return exe, real


@pytest.mark.parametrize("host", ["game", "launcher"])
def test_ui_registry(built: tuple[Path, bool], host: str, tmp_path: Path) -> None:
    exe, _ = built
    args = [str(exe), host]
    if host == "game":  # a made-up mod's folder: the test writes its catalogs into i18n/ and reads them back
        (tmp_path / "mod" / "i18n").mkdir(parents=True)
        args.append((tmp_path / "mod").as_posix())
    r = subprocess.run(args, capture_output=True, text=True, timeout=60)
    assert r.returncode == 0 and r.stdout.strip() == "ok", r.stdout + r.stderr


def test_faults_are_guarded_without_mem_init(built: tuple[Path, bool]) -> None:
    """The fault cases ran in the two runs above only if the platform's own guard was linked: say so when not."""
    _, real = built
    if not real:
        pytest.skip("the platform's plat_guard_run did not build alone here: the fault cases were left out")
