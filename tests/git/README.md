# tests/git

The pre-commit hook's own checks (`tools/git/`).

| File | What it checks |
|---|---|
| `test_shared_helpers.py` | `shared_helpers.py`: the rewrites of a shared helper it refuses (direct `gh api`, a file hashed block by block, `frames.tsv` read with `csv`, `build/run` spelled out), on added lines only and not in the helper's own module |
