"""tools/git/shared_helpers.py: which added lines of a tool it refuses, and that the helpers' own homes and the lines
a commit does not add are left alone.

Usage: uv run pytest tests/git/test_shared_helpers.py
"""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/git"))
import shared_helpers  # noqa: E402

HASH_LOOP = """import hashlib
def digest(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        while chunk := f.read(1 << 20):
            h.update(chunk)
    return h.hexdigest()
"""

DOWNLOAD = """import hashlib
def fetch(r, out):
    h = hashlib.sha256()
    while chunk := r.read(1 << 20):
        out.write(chunk)
        h.update(chunk)
"""

ITER_LOOP = """def digest(f, h):
    for b in iter(lambda: f.read(65536), b""):
        h.update(b)
"""


def every(text: str) -> set[int]:
    return set(range(1, len(text.splitlines()) + 1))


def test_gh_api_outside_ghapi_is_refused() -> None:
    text = 'run(["gh", "api", "user"])\n'
    assert "ghapi.py" in shared_helpers.check("tools/run/x.py", text, every(text))[0]
    assert shared_helpers.check("tools/github/ghapi.py", text, every(text)) == []


def test_only_added_lines_count() -> None:
    text = 'run(["gh", "api", "user"])\nprint(1)\n'
    assert shared_helpers.check("tools/y.py", text, {2}) == []


def test_hash_loop_is_refused_and_a_download_is_not() -> None:
    assert "file_digest" in shared_helpers.check("tools/a.py", HASH_LOOP, every(HASH_LOOP))[0]
    assert "file_digest" in shared_helpers.check("tools/a.py", ITER_LOOP, every(ITER_LOOP))[0]
    assert shared_helpers.check("tools/a.py", DOWNLOAD, every(DOWNLOAD)) == []


def test_frames_tsv_reader_outside_abstat_is_refused() -> None:
    text = 'rows = csv.DictReader(open("x.frames.tsv"), delimiter="\\t")\n'
    assert "abstat" in shared_helpers.check("tools/run/a.py", text, every(text))[0]
    assert shared_helpers.check("tools/runner/abstat.py", text, every(text)) == []
    other = 'rows = csv.DictReader(open("index.tsv"), delimiter="\\t")\n'
    assert shared_helpers.check("tools/run/a.py", other, every(other)) == []


def test_build_run_outside_paths_is_refused() -> None:
    for text in ('out = ROOT / "build/run"\n', 'out = ROOT / "build" / "run"\n'):
        assert "paths.py" in shared_helpers.check("tools/run/a.py", text, every(text))[0]
    text = 'out = ROOT / "build/run"\n'
    assert shared_helpers.check("tools/runner/paths.py", text, every(text)) == []


def test_a_marked_line_and_another_tsv_are_left_alone() -> None:
    text = '# shared-helpers: ok, needs the raw errors\nrun(["gh", "api", "graphql"])\n'
    assert shared_helpers.check("tools/y.py", text, every(text)) == []
    dump = 'rows = csv.DictReader(open(d / "frames.tsv"), delimiter="\\t")\n'  # a dump's own table, not NAME.frames.tsv
    assert shared_helpers.check("tools/imagen/x.py", dump, every(dump)) == []
