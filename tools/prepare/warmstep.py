"""prepare.py's warm step: mkw --prewarm, the shader libraries and recorded pipelines of the copy built into the
driver's caches before the first start (runtime/gfx/vk/pipe/vk_pipe_pairs.c). Split from prepare.py, past its size.
Not run on its own.
"""

import os
import re
import subprocess
import sys
from pathlib import Path

from machine import emit

WARM_TIMEOUT = 1800  # mkw --prewarm: ~10 000 shader libraries compiled cold on every core


def gpu_key(game: Path, runtime: Path | None = None) -> str:
    """mkw --gpu-key: the GPU and driver the game would run on (vendor:device:pipelineCacheUUID, vk_gpu_check.c), as the
    game folder's mkw.ini picks it. The warm step fills caches only that driver reads: in its key, a new driver warms
    again, from the start screen (launcher_setup.cpp setup_gpu_changed) instead of the next start compiling every
    pipeline before its window opens (#1034, #1051: 133 s on an RTX 5060). "" when it cannot say (no device, an old
    runtime): the key is then the version's only."""
    exe = (runtime or game) / ("mkw.exe" if os.name == "nt" else "mkw")
    try:
        p = subprocess.run([str(exe), "--gpu-key"], env=dict(os.environ, MKW_GAME_DIR=str(game)), capture_output=True,
                           text=True, timeout=60, check=False)  # fmt: skip
    except (OSError, subprocess.TimeoutExpired):
        return ""
    key = (p.stdout or "").strip()
    return key if p.returncode == 0 and re.fullmatch(r"[0-9a-f]+:[0-9a-f]+:[0-9a-f]{32}", key) else ""


def warm(game: Path, work: Path, runtime: Path | None = None, out: Path | None = None) -> None:
    """mkw --prewarm, without the game: the shader libraries of every program pair of the copy (pipeline-pairs.bin,
    from the shaders step) compiled into the driver's caches and pipeline-cache.bin, so the first start only loads
    them (runtime/gfx/vk/pipe/vk_pipe_pairs.c). Until 17/11/2026 this ran the game for a minute and kept the keys of
    what its title drew; a new place still drew with libraries compiling. Its log is logs/warm.log (#437: in mkw.log
    it pushed the player's last run out of the file reports attach). A driver that crashes or hangs here does not fail
    the setup: the prewarm's mark (pipeline-keys.prewarm) then skips it at every start on that GPU and driver, and the
    game builds its pipelines as it draws, as before. out: an update's setup-next/ (--next), whose SPIR-V it reads
    and where its caches go; the game folder's mkw.ini still picks the GPU."""
    exe = (runtime or game) / ("mkw.exe" if os.name == "nt" else "mkw")
    env = dict(os.environ, MKW_LOG_NAME="warm", MKW_GAME_DIR=str(game))
    if out:  # its own spirv/ when the update translated (nextsetup.seed)
        spirv = out / "spirv" if (out / "spirv").is_dir() else game / "spirv"
        env |= {"MKW_SPIRV": str(spirv), "MKW_PIPELINE_CACHE": str(out / "pipeline-cache.bin")}
    emit("progress", 0, 1)
    try:
        p = subprocess.run([str(exe), "--prewarm"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                           timeout=WARM_TIMEOUT, check=False)  # fmt: skip
    except subprocess.TimeoutExpired:
        print(f"warm: the pipeline prewarm took over {WARM_TIMEOUT} s; left to the game", file=sys.stderr)
    else:
        if p.returncode:
            print(f"warm: the pipeline prewarm failed (exit {p.returncode}, {game / 'logs/warm.log'}); left to the game",
                  file=sys.stderr)  # fmt: skip
    emit("progress", 1, 1)
