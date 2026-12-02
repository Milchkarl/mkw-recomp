"""Where the native UI's sources are, for the UI tests that build them (tests/ui/*/test_*.py): runtime/ui/kit, pages and
shell are split into subfolders by responsibility, and a test names a file without knowing which subfolder holds it.

Usage: sys.path.insert(0, str(ROOT / "tests/ui/harness")); from ui_sources import src, tree
"""

from pathlib import Path


def tree(top: Path) -> list[Path]:
    """top and every folder under it: the include paths of a folder split into subfolders."""
    return [top, *sorted(p for p in top.rglob("*") if p.is_dir() and "__pycache__" not in p.parts)]


def src(top: Path, name: str) -> Path:
    """The file called name in top or one of its subfolders (exactly one)."""
    found = sorted(top.rglob(name))
    if len(found) != 1:
        raise FileNotFoundError(f"{name}: {len(found)} files of that name under {top}")
    return found[0]
