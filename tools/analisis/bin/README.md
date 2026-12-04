# tools/analisis/bin

The game's executable as a database (`build/bindb.sqlite`) and the queries, disassembly and searches over it.

| Command | Answers |
|---|---|
| `bindb.py` | Builds `build/bindb.sqlite` from `main`, `sdk` and `subsdk0`: functions, symbols (with their readable C++ name), PLT stubs resolved to the import, `BL`/`B` calls, `ADRP`+`ADD`/load-store references, strings, `SVC` instructions (table `svc`) and data words that point to a function (table `fptr`: 219 757, in 21 382 vtable columns; 109 475 functions are only reached that way); the NVN2 driver functions of `sdk` with their name (`tools/gpu/nvn2_procs.py`). Addresses from `recomp/layout.py`, the same as in the generated C | `uv run tools/analisis/bin/bindb.py` (~6 s) |
| `q.py` | Short queries over that database | `uv run tools/analisis/bin/q.py <command> <arg>` |
| `seq_nodes.py` | MKW's global sequence nodes (`AIGlobalSeq*`, the game's phases: 233 in 1.0.0, 285 in 1.8.0): name method and vtable slot, to `build/seq_nodes.tsv` (1.0.0) or `build/seq_nodes-180.tsv` (1.8.0) for `MKW_SEQ_WATCH` (`runtime/core/diag/seqwatch.c`); `--shared` lists the base's methods | `uv run tools/analisis/bin/seq_nodes.py`; 1.8.0: `--game ~/Juegos/mkw-copias/1.8.0 --db build/bindb-180.sqlite --out build/seq_nodes-180.tsv` |
| `findf.py` | float32 constants (±1e-4) in `main`'s image | `python3 tools/analisis/bin/findf.py VALUE...` |
| `fields.py` | Who reads or writes a field, per function, from the binary: direct `[R, #OFF]`, the fields of a pointer loaded from `[R, #VIA]` or returned by a virtual call through a vtable slot, followed inside each function; the static census of a value's consumers (censuses are static, never from a run) | `uv run tools/analisis/bin/fields.py --off 0x50c --list`, `--via 0x58 --field 8`, `--vcall 0x1a8 --field 8`, `--ret main+0xc9588c --field 0x500`, `--arg 1 --funcs FILE --field 8` (an argument register from each entry); `--funcs FILE` limits it to a list of functions (a class's methods) |
| `consts.py` | Where a float32 constant is used in the code: built with `MOVZ`/`MOVK`, an `FMOV` immediate or loaded from a data word, counted per function (`--list` every site); the census of a constant such as 1/60 s before changing what it means | `uv run tools/analisis/bin/consts.py 1/60 60 0x3c888889 [--list]` |
| `decomp.py` | Pseudo-C of single functions (Ghidra headless, `pacman -S ghidra`): the functions asked for and, with `--callers N`, their callers; NVN calls named (`(*pfnc_nvnSyncWait)(…)`), callees as `f_<address>`. The Ghidra project stays in `build/ghidra/` | `uv run tools/analisis/bin/decomp.py f_7000457da0 [--callers 1] [--out DIR]` |
| `port_check.py` | A port of the code patches and `version.c`'s addresses to a new game version, checked off the game against the old one: each site's original word and the code around it and its twin, the host each `bl` calls, the code fields, the race events' name getters, `frame_slot`, the seed calls each patches file leaves alone, and the SDK functions the new `main` imports that no string of `runtime/` replaces (needs both versions' `bindb-<n>.sqlite`) | `uv run tools/analisis/bin/port_check.py --old ~/Juegos/mkw-copias/1.8.0 --new ~/Juegos/mkw-copias/1.9.0 --old-number 180 --new-number 190` |
| `disasm.py` | Disassembly of a single function (the one containing the address) with calls and imports named from the database; the last resort when `q.py` is not enough | `uv run tools/analisis/bin/disasm.py main+0x19e5860 [--count N]` |

`q.py` commands (addresses can be `0x7000…`, `main+0x19e5860`, a symbol name or an NVN2 function name):

| Command | Answers |
|---|---|
| `at ADDR` | Which function an address falls in |
| `fn ADDR` | Summary: who calls it, what it calls (named first), which strings it uses |
| `callers ADDR` / `callees ADDR` | Who calls it (also from other modules through their PLT) / what it calls |
| `str TEXT` | Strings containing it and which functions use them |
| `sym PATTERN` | Symbols (exported, imported, objects) by name |
| `imports PATTERN` | Imports of `main` with how many calls each has |
| `refs ADDR` | Functions that reference a datum |
| `vptrs ADDR` | Which data words point to the function (indirect calls): vtable column, index and who loads the column (constructors) |
| `vtable ADDR` | The pointers of the vtable column containing that datum |

Limits: functions end where the next one starts; a `BLR` does not say what it calls: `vptrs` gives the candidates
(pointers in data), not the call site.
