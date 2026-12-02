"""A mod installed from GameBanana keeps what GameBanana said of it: gamebanana.py's download writes it beside the
archive (<archive>.gamebanana.json and its first picture), import.py copies it into the mod's .gamebanana/ folder, and
the Mods page shows it (runtime/ui/pages/mods/mods_meta.h reads it).

Why: the mod's details drawer had nothing to say about a mod but its folder; the player could not tell what exactly was
installed. The folder is a dot folder so that the mods' scan, merge.py and the game's RomFS overlay never take it for
part of the mod. No network: GameBanana's answer is stubbed.

Usage: uv run pytest tests/launcher/test_mod_gamebanana_meta.py
"""

import json
import subprocess
import sys
import zipfile
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / "tools/mod"
PNG = bytes.fromhex("89504e470d0a1a0a0000000d4948445200000001000000010806000000")  # enough of one for a copy


def make_zip(folder: Path, name: str = "Rainbow Road.zip") -> Path:
    archive = folder / name
    with zipfile.ZipFile(archive, "w") as z:
        z.writestr("Rainbow Road/romfs/invented.txt", b"invented mod payload")
    return archive


def run_import(tmp_path: Path, archive: Path) -> Path:
    game, vanilla = tmp_path / "game", tmp_path / "vanilla"
    vanilla.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-I", "-X", "utf8", str(TOOLS / "import.py"), "--game", str(game), "--romfs", str(vanilla),
                    "--zip", str(archive), "--build-id", "0123456789abcdef"], capture_output=True, check=True, timeout=60)
    return game / "mods" / "Rainbow Road"


def test_the_details_and_picture_go_into_the_mods_dot_folder(tmp_path: Path) -> None:
    downloads = tmp_path / "downloads"
    downloads.mkdir()
    archive = make_zip(downloads)
    (downloads / (archive.name + ".gamebanana.png")).write_bytes(PNG)
    side = {"source": "gamebanana", "id": 600123, "name": "Rainbow Road Remix", "author": "mkfan", "version": "1.2",
            "category": "Tracks", "license": "CC BY 4.0", "url": "https://gamebanana.com/mods/600123",
            "text": "A new road.\n• Night sky\n• Café lights", "file_id": 99, "file_name": archive.name, "file_size": 1234,
            "likes": 12, "downloads": 3400, "views": 9000, "thumb": archive.name + ".gamebanana.png",
            "nested": {"no": 1}, "flag": True, "unknown": "dropped"}
    (downloads / (archive.name + ".gamebanana.json")).write_text(json.dumps(side, ensure_ascii=False), encoding="utf-8")
    mod = run_import(tmp_path, archive)
    info = json.loads((mod / ".gamebanana/info.json").read_text(encoding="utf-8"))
    assert info["name"] == "Rainbow Road Remix" and info["author"] == "mkfan" and info["text"].endswith("• Café lights")
    assert info["likes"] == 12 and info["downloads"] == 3400 and info["file_name"] == archive.name
    assert info["thumb"] == "thumb.png" and (mod / ".gamebanana/thumb.png").read_bytes() == PNG
    assert isinstance(info["installed"], int) and info["installed"] > 1_700_000_000
    assert "nested" not in info and "flag" not in info and "unknown" not in info
    # the mod itself is as without the details: the manifest lists its romfs only
    manifest = (mod / "romfs/manifest.tsv").read_text(encoding="utf-8")
    assert "gamebanana" not in manifest and "invented.txt" in manifest
    assert json.loads((mod / "mod.json").read_text(encoding="utf-8"))["romfs_files"] == 1


def test_a_mod_imported_by_hand_has_no_details(tmp_path: Path) -> None:
    mod = run_import(tmp_path, make_zip(tmp_path))
    assert (mod / "mod.json").is_file() and not (mod / ".gamebanana").exists()


@pytest.mark.parametrize("side", ['{"source": "elsewhere", "name": "x"}', "not json", '["a list"]'])
def test_a_side_file_that_is_not_gamebananas_is_ignored(tmp_path: Path, side: str) -> None:
    archive = make_zip(tmp_path)
    (tmp_path / (archive.name + ".gamebanana.json")).write_text(side, encoding="utf-8")
    assert not (run_import(tmp_path, archive) / ".gamebanana").exists()


def test_a_picture_named_outside_the_download_is_not_copied(tmp_path: Path) -> None:
    archive = make_zip(tmp_path)
    (tmp_path / "secret.png").write_bytes(PNG)
    side = {"source": "gamebanana", "name": "x", "thumb": "../secret.png"}
    (tmp_path / (archive.name + ".gamebanana.json")).write_text(json.dumps(side), encoding="utf-8")
    info = json.loads((run_import(tmp_path, archive) / ".gamebanana/info.json").read_text(encoding="utf-8"))
    assert "thumb" not in info


# gamebanana.py is written for the package's Python (3.14: "except A, B:")
needs_314 = pytest.mark.skipif(sys.version_info < (3, 14), reason="gamebanana.py needs Python 3.14")

DOWNLOAD = """
import io, json, sys
tools, cache, dest = sys.argv[1:4]
sys.path.insert(0, tools)
import gamebanana
gamebanana.info = lambda cache, mod_id: {
    "id": mod_id, "name": "Rainbow Road Remix", "author": "mkfan", "license": "CC BY 4.0", "version": "1.2",
    "url": "https://gamebanana.com/mods/7", "vis": "show", "ratings": "", "text": "short", "text_long": "A long text",
    "category": "Tracks", "likes": 12, "downloads": None, "views": 9000, "date_added": 1700000000,
    "images": [("https://images.gamebanana.com/img/ss/mods/530-90_a.png", "https://images.gamebanana.com/img/ss/mods/a.png")],
    "files": [{"id": 99, "name": "Rainbow Road.zip", "size": 5, "md5": "", "scan": "clean", "note": "", "url": "https://gamebanana.com/dl/99"}],
}
class Answer(io.BytesIO):
    def __init__(self, data, url):
        super().__init__(data)
        self.url = url
    def geturl(self):
        return self.url
    def __enter__(self):
        return self
def urlopen(req, timeout=0):
    url = req.full_url
    if "images.gamebanana.com" in url:
        return Answer(b"PICTURE", url)
    return Answer(b"PK\\x05\\x06" + bytes(18), "https://files.gamebanana.com/mods/x.zip")
gamebanana.urllib.request.urlopen = urlopen
gamebanana.throttle = lambda cache: None
sys.argv = ["gamebanana.py", "--cache", cache, "download", "7", "99", dest]
sys.exit(gamebanana.main())
"""


@needs_314
def test_the_download_writes_the_details_beside_the_archive(tmp_path: Path) -> None:
    dest = tmp_path / "downloads"
    r = subprocess.run([sys.executable, "-I", "-c", DOWNLOAD, str(TOOLS), str(tmp_path / "cache"), str(dest)], capture_output=True, timeout=60)
    assert r.returncode == 0, r.stdout + r.stderr
    side = json.loads((dest / "Rainbow Road.zip.gamebanana.json").read_text(encoding="utf-8"))
    assert side["source"] == "gamebanana" and side["id"] == 7 and side["text"] == "A long text" and side["category"] == "Tracks"
    assert side["likes"] == 12 and "downloads" not in side and side["file_id"] == 99 and side["file_name"] == "Rainbow Road.zip"
    assert side["thumb"] == "Rainbow Road.zip.gamebanana.png"
    assert (dest / side["thumb"]).read_bytes() == b"PICTURE"


@needs_314
def test_a_list_reads_as_items() -> None:
    code = f"import sys; sys.path.insert(0, {str(TOOLS)!r}); import gamebanana; print(repr(gamebanana.plain('<p>Adds:</p><ul><li>a road</li><li>a kart</li></ul>Enjoy')))"
    r = subprocess.run([sys.executable, "-I", "-c", code], capture_output=True, text=True, timeout=60)
    assert r.returncode == 0, r.stderr
    assert eval(r.stdout) == "Adds:\n• a road\n• a kart\nEnjoy"
