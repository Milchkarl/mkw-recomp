"""The first-invocation store split (sm86/translate/glsl/first_store.py) on the preamble shapes MKW's programs have.

Usage: uv run pytest tests/translator/test_first_store.py
"""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "sm86/translate"), str(ROOT / "sm86/translate/frontend")]
from glsl import first_store  # noqa: E402

PRE_1D = [  # 0fde431b...'s preamble (32x1)
    "        r1 = gl_WorkGroupID.x;",
    "        ur4 = cb1.d[0][0]; ur5 = cb1.d[0][1];",
    "        r0 = gl_LocalInvocationID.x;",
    "        r1 = (r1 * 0x20u + r0);",
    "        p0 = ((r1) != (0u)) && true;",
    "        p1 = ((r1) >= (cb6.d[4][0])) && true;",
    "        if (!p0) { sb60.d[((ur4 - cb0.d[6][0] + 0x0u) >> 2) + 0u] = 0u; }",
    "        if (p1) { return; }",
    "        r2 = atomicAdd(sb60.d[0], 1u);",
]

PRE_2D = [  # ded3fdf9...'s preamble (8x4)
    "        r12 = gl_WorkGroupID.x;",
    "        r1 = gl_LocalInvocationID.x;",
    "        r13 = gl_WorkGroupID.y;",
    "        r2 = gl_LocalInvocationID.y;",
    "        r4 = (r12 * 0x8u + r1);",
    "        r5 = ((r13 << 2u) + r2);",
    "        { uint lr416 = ((r4) | (r5)); p0 = (lr416 != 0u) || !true; }",
    "        if (!p0) { r1 = cb0.d[2][1]; }",
    "        if (!p0) { sb20.d[((r0 - cb0.d[2][0] + 0x0u) >> 2) + 0u] = 0u; }",
    "        r3 = atomicAdd(sb20.d[1], 1u);",
]


def test_one_dimension() -> None:
    out, form = first_store.split(PRE_1D, (32, 1, 1, 0))
    assert form == 1
    assert "cb0.d[0].y != 0u && cb0.d[0].z == 1u && cb0.d[0].w == 1u" in out[0]
    assert out[1].strip() == "if (FIRST_STORE == 1u && !split_shape) return;"
    assert "FIRST_STORE == 2u && split_shape" in out[8]
    assert out[9].strip() == "if (FIRST_STORE == 1u) return;"
    assert out[10:] == PRE_1D[7:]


def test_two_dimensions() -> None:
    out, form = first_store.split(PRE_2D, (8, 4, 1, 0))
    assert form == 2
    assert "cb0.d[0].z != 0u" in out[0]
    assert out[9] == PRE_2D[7]  # a guarded assignment stays in every variant
    assert "FIRST_STORE == 2u && split_shape" in out[10] and out[11].strip() == "if (FIRST_STORE == 1u) return;"


def test_other_workgroup_size_is_left_alone() -> None:
    assert first_store.split(PRE_1D, (64, 1, 1, 0)) == (PRE_1D, 0)  # 0x20 is not the workgroup's width


def test_index_rewritten_before_the_test_is_left_alone() -> None:
    lines = PRE_1D[:4] + ["        r1 = (r1 + 0x1u);"] + PRE_1D[4:]
    assert first_store.split(lines, (32, 1, 1, 0)) == (lines, 0)


PRE_EXITED = [  # 196b4d80...'s preamble (64x1): several stores in one block, inside the exit wrapper
    "        r4 = gl_WorkGroupID.x;",
    "        ur4 = cb0.d[3][0]; ur5 = cb0.d[3][1];",
    "        r1 = gl_LocalInvocationID.x;",
    "        r4 = (r4 * 0x40u + r1);",
    "        p0 = ((r4) != (0u)) && true;",
    "        p1 = ((r4) >= (cb3.d[0][1])) && true;",
    "        if (!p0) { if (!exited) { sb30.d[(0x0u >> 2) + 0u] = 0u; sb30.d[(0x0u >> 2) + 1u] = 0u; } }",
    "        barrier();",
    "        if (p1) { exited = true; }",
    "        r21 = atomicAdd(sb30.d[0x0u >> 2], r1);",
]

PRE_SHIFTED = [  # bf489067...'s preamble (64x1): -lx != wg.x << 6, a register stored
    "        ur4 = gl_WorkGroupID.x;",
    "        r0 = gl_LocalInvocationID.x;",
    "        ur6 = cb0.d[4][0]; ur7 = cb0.d[4][1];",
    "        ur4 = uint((((uint64_t(0u) << 32) | uint64_t(ur4)) << min(0x6u, 32u)));",
    "        r1 = (((0u - r0)) + (0u) + (0u));",
    "        p0 = ((r1) != (ur4)) && true;",
    "        if (!p0) { r1 = 0x1u; }",
    "        if (!p0) { if (!exited) { sb40.d[(0x0u >> 2) + 0u] = 0u; } }",
    "        if (!p0) { if (!exited) { sb40.d[(0x8u >> 2) + 0u] = r1; } }",
    "        barrier();",
    "        r17 = atomicAdd(sb40.d[0x0u >> 2], r26);",
]


def test_stores_in_the_exit_wrapper() -> None:
    out, form = first_store.split(PRE_EXITED, (64, 1, 1, 0))
    assert form == 1
    assert out[8].startswith("        if (!p0 && !(FIRST_STORE == 2u && split_shape)) { if (!exited) { sb30.d[")
    assert out[9] == "        if (FIRST_STORE == 1u) return;"


def test_after_an_exit_is_left_alone() -> None:
    lines = PRE_EXITED[:6] + ["        if (p1) { exited = true; }"] + PRE_EXITED[6:]
    assert first_store.split(lines, (64, 1, 1, 0)) == (lines, 0)


def test_shifted_first_invocation_test() -> None:
    out, form = first_store.split(PRE_SHIFTED, (64, 1, 1, 0))
    assert form == 1
    assert out[8] == PRE_SHIFTED[6]  # the guarded assignment runs in every variant
    assert "FIRST_STORE == 2u && split_shape" in out[9] and "FIRST_STORE == 2u && split_shape" in out[10]
    assert out[11] == "        if (FIRST_STORE == 1u) return;"
    assert first_store.split(PRE_SHIFTED, (32, 1, 1, 0)) == (PRE_SHIFTED, 0)  # << 6 is not a 32-wide workgroup


def test_indirect_scenery_header_resets_before_the_barrier() -> None:
    # Synthetic counter and indirect dimensions. All four stores must move together, even
    # when the translator keeps exited lanes alive for a later workgroup barrier.
    lines = ["        " + text for text in (
        "ur2 = gl_WorkGroupID.x;",
        "r3 = gl_LocalInvocationID.x;",
        "ur2 = uint((((uint64_t(0u) << 32) | uint64_t(ur2)) << min(0x5u, 32u)));",
        "r4 = (((0u - r3)) + (0u) + (0u));",
        "p2 = ((r4) != (ur2)) && true;",
        "if (!p2) { r4 = 1u; }",
        *(f"if (!p2) {{ if (!exited) {{ sb10.d[{i}] = {v}; }} }}" for i, v in enumerate(("0u", "0u", "r4", "r4"))),
        "barrier();",
        "r2 = atomicAdd(sb10.d[0], 1u);",
    )]
    out, form = first_store.split(lines, (32, 1, 1, 0))
    assert form == 1
    assert sum("FIRST_STORE == 2u && split_shape" in line for line in out) == 4
    assert out[-3].strip() == "if (FIRST_STORE == 1u) return;"
    assert out[-2:] == lines[-2:]
    assert first_store.split(lines, (64, 1, 1, 0)) == (lines, 0)
    assert first_store.split(lines, (32, 2, 1, 0)) == (lines, 0)
