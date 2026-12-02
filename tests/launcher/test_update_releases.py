"""tools/prepare/update.py releases: the What's new page's cache of the newest releases' notes (runtime/ui/pages
whats_new_notes.cpp ParseReleaseCache reads it, tests/ui/pages t_pages_misc.cpp checks that reading). GitHub's answer
is stubbed: drafts left out, a prerelease marked, the date cut to the day, the notes one "|" line each with Windows line
ends and a body that is null handled, the file written whole (no .part left) and the event line in UTF-8.
Usage: uv run pytest tests/launcher/test_update_releases.py
"""

import subprocess
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[2] / "tools/prepare"
DRIVER = """
import contextlib, io, json, sys
sys.stdout.reconfigure(encoding="cp1252")  # a legacy Windows pipe, as -I leaves it
tools, out = sys.argv[1:3]
sys.path.insert(0, tools)
import update
rels = [
    {"tag_name": "v0.2.0-rc.1", "published_at": "2026-12-01T10:00:00Z", "prerelease": True, "draft": False,
     "body": "Test build.\\r\\n\\r\\n- **Zoë's fix**: works\\r\\n"},
    {"tag_name": "v0.1.99", "draft": True, "body": "never shown"},
    {"tag_name": "v0.1.20", "published_at": "2026-11-29T14:38:44Z", "prerelease": False, "body": None},
]
seen = []
def fake_get(url, timeout):
    seen.append(url)
    return contextlib.closing(io.BytesIO(json.dumps(rels).encode()))
update.get = fake_get
sys.argv = ["update.py", "releases", "--out", out]
update.main()
print("asked", seen[0])
"""


def test_releases_cache(tmp_path: Path) -> None:
    out = tmp_path / "Zoë" / "release-notes.txt"
    result = subprocess.run([sys.executable, "-I", "-c", DRIVER, str(TOOLS), str(out)], capture_output=True, timeout=60)
    assert result.returncode == 0, result.stdout + result.stderr
    lines = result.stdout.decode("utf-8").splitlines()
    assert lines[0] == "releases 2"
    assert lines[1].startswith("asked https://api.github.com/repos/") and lines[1].endswith("/releases?per_page=20")
    text = out.read_bytes().decode("utf-8")
    assert text.splitlines()[1:] == [
        "release\tv0.2.0-rc.1\t2026-12-01\t1",
        "|Test build.",
        "|",
        "|- **Zoë's fix**: works",
        "release\tv0.1.20\t2026-11-29\t0",
    ]
    assert text.startswith("# ") and "\r" not in text
    assert not list(out.parent.glob("*.part"))


def test_releases_failure_leaves_the_cache(tmp_path: Path) -> None:
    out = tmp_path / "release-notes.txt"
    out.write_text("old\n", encoding="utf-8")
    driver = DRIVER.replace("json.dumps(rels)", '"{not json"')
    result = subprocess.run([sys.executable, "-I", "-c", driver, str(TOOLS), str(out)], capture_output=True, timeout=60)
    assert result.returncode == 1
    assert result.stdout.decode("utf-8").startswith("error releases ")
    assert out.read_text(encoding="utf-8") == "old\n"
