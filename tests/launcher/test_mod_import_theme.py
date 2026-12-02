"""A mod that is only a theme of the new interface (theme.ini, or a Base16 theme.yaml) imports like any other.

Why: the importer took a mod only with romfs/, exefs/ or plugin/ inside, so a theme from GameBanana was refused as
"layout". Runs the real tools/mod/import.py on a folder; no game or SDL. Usage: uv run pytest tests/launcher/test_mod_import_theme.py
"""

import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]


def run_import(tmp_path: Path, source: Path) -> subprocess.CompletedProcess:
    vanilla = tmp_path / "vanilla"
    vanilla.mkdir(exist_ok=True)
    return subprocess.run([sys.executable, "-I", "-X", "utf8", str(ROOT / "tools/mod/import.py"),
                           "--game", str(tmp_path / "game"), "--romfs", str(vanilla), "--folder", str(source),
                           "--build-id", "0123456789abcdef"],
                          capture_output=True, text=True, timeout=30)  # fmt: skip


@pytest.mark.parametrize("file", ["theme.ini", "Theme.INI", "theme.yaml"])
def test_a_theme_alone_is_a_mod(tmp_path, file):
    source = tmp_path / "pack" / "Midnight"
    source.mkdir(parents=True)
    (source / file).write_text("[colors]\naccent = #FF5C7A\n", encoding="utf-8")
    r = run_import(tmp_path, tmp_path / "pack")
    assert r.returncode == 0, r.stdout + r.stderr
    assert (tmp_path / "game/mods/Midnight" / file.lower()).is_file()   # under the name the runtime reads


def test_a_folder_with_nothing_is_still_refused(tmp_path):
    source = tmp_path / "empty"
    (source / "notes").mkdir(parents=True)
    r = run_import(tmp_path, source)
    assert r.returncode != 0 and "theme" in r.stdout + r.stderr
