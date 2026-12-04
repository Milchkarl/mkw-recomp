"""The start screen's update zips every player's saves before it swaps the program (launcher_update.cpp backup_saves).

Why: #1106 asked players to back up by hand before updating; the update now does it. This builds the launcher's
backup_saves on its own, with SDL and the launcher stubbed by POSIX processes, runs it against an invented profile
with the real tools/prepare/saves.py and checks the ZIP: the arguments it passes are saves.py's contract.
Usage: uv run pytest tests/launcher/test_update_backup.py
"""

import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

import probe_build
import pytest

ROOT = Path(__file__).resolve().parents[2]

STUBS = r"""
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <spawn.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
extern char **environ;
typedef uint64_t Uint64;
struct SDL_Process { pid_t pid; };
static const char *g_base, *g_game, *g_python, *g_saves;
static const char rt_port_version[] = "0.1.99";
void rt_log(const char *fmt, ...) { printf("log: %s\n", fmt); }
void launcher_profile_base(char *out, size_t cap) { snprintf(out, cap, "%s", g_base); }
const char *cfg_game_dir(void) { return g_game; }
int setup_tool(const char *, const char *rel, char *python, char *script, size_t cap) {
    if (strcmp(rel, "prepare/saves.py")) return 0;
    snprintf(python, cap, "%s", g_python);
    snprintf(script, cap, "%s", g_saves);
    return 1;
}
const char *SDL_GetError() { return "spawn failed"; }
SDL_Process *proc_spawn(const char *const *args, bool) {
    SDL_Process *p = new SDL_Process;
    if (posix_spawn(&p->pid, args[0], nullptr, nullptr, (char *const *)args, environ)) return delete p, nullptr;
    return p;
}
bool proc_wait(SDL_Process *p, bool, int *code) {
    int st;
    if (waitpid(p->pid, &st, WNOHANG) != p->pid) return false;
    *code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    return true;
}
void SDL_DestroyProcess(SDL_Process *p) { delete p; }
Uint64 SDL_GetTicks() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ull + t.tv_nsec / 1000000; }
void SDL_Delay(unsigned ms) { usleep(ms * 1000); }
"""

DRIVER = r"""
int main(int, char **argv) {
    g_base = argv[1], g_game = argv[2], g_python = argv[3], g_saves = argv[4];
    backup_saves(".", "before-update-from");
}
"""


@pytest.fixture(scope="module")
def probe(tmp_path_factory):
    if sys.platform == "win32":
        pytest.skip("the probe stubs SDL's processes with POSIX ones")
    cxx = shutil.which("g++") or shutil.which("c++") or shutil.which("clang++")
    if not cxx:
        pytest.skip("C++ compiler needed")
    path = tmp_path_factory.mktemp("update-backup")
    text = (ROOT / "runtime/ui/launcher/launcher_update.cpp").read_text(encoding="utf-8")
    body = text[text.index("static void backup_saves(") : text.index("int update_apply(")]
    source, exe = path / "backup.cpp", path / "backup"
    source.write_text(STUBS + body + DRIVER, encoding="utf-8")
    probe_build.build([cxx, str(source), "-o", str(exe)])
    return exe


def test_update_zips_every_player(probe, tmp_path):
    base, game = tmp_path / "profile", tmp_path / "game"
    (base / "save").mkdir(parents=True)
    (base / "save/first.bin").write_bytes(b"first player")
    (base / "players/2/save").mkdir(parents=True)
    (base / "players/2/save/second.bin").write_bytes(b"second player")
    game.mkdir()
    out = subprocess.run(
        [probe, base, game, sys.executable, ROOT / "tools/prepare/saves.py"], capture_output=True, text=True, timeout=60
    )
    assert out.returncode == 0, out.stderr
    zips = list((game / "backups").glob("before-update-from-0.1.99-*.zip"))
    assert len(zips) == 1, out.stdout
    with zipfile.ZipFile(zips[0]) as z:
        assert z.read("save/first.bin") == b"first player"
        assert z.read("players/2/save/second.bin") == b"second player"


def test_missing_profile_does_not_stop_the_update(probe, tmp_path):
    out = subprocess.run(
        [probe, tmp_path / "none", tmp_path, sys.executable, ROOT / "tools/prepare/saves.py"],
        capture_output=True,
        text=True,
        timeout=60,
    )
    assert out.returncode == 0
    assert "save backup of" in out.stdout and "backed up" not in out.stdout
    assert not (tmp_path / "backups").exists() or not list((tmp_path / "backups").glob("*.zip"))
