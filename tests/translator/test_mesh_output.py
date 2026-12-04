"""Check the mesh compute wrapper against synthetic multi-tile vertex and primitive attributes.
Run with uv run pytest tests/translator/test_mesh_output.py.
"""

from pathlib import Path
import shutil
import struct
import subprocess
import sys

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "sm86/translate"), str(ROOT / "sm86/translate/frontend"), str(ROOT / "tools/shaders")]
from extract import mesh_primitive_header  # noqa: E402
from glsl.head import mesh_output_cs  # noqa: E402


def test_mesh_vertex_and_primitive_tiles(tmp_path):
    ctl = bytearray(216)
    ctl[0x56], ctl[0x58], ctl[0x5F] = 7, 32, 3
    struct.pack_into("<HHI", ctl, 0x60, 96, 73, 256)
    blob = bytearray(384)
    struct.pack_into("<I", blob, 256 + 52, 1 << 20)  # primitive generic 1.x
    primitive = mesh_primitive_header(ctl, blob)
    assert len(primitive) == 128
    assert not mesh_primitive_header(ctl, blob[:300])
    sph = [0] * 20
    sph[13], sph[14] = 0xF000, 2  # position and vertex generic 4.y
    _, tail, layout = mesh_output_cs(["#version 460"], tuple(sph), ctl, primitive)
    assert layout == "219,73,24"
    # Execute the generated gather. Each tile contains 32 lanes of each active component.
    # Vertex 65 lives in the third tile. Primitive 34 lives in the second tile after all three vertex tiles.
    cc = shutil.which("clang++") or shutil.which("c++")
    if not cc:
        pytest.skip("no C++ compiler")
    source, exe = tmp_path / "mesh.cpp", tmp_path / "mesh.exe"
    source.write_text(
        "using uint = unsigned; uint mv[576]; struct {uint d[48];} mvo;\n"
        + tail.split("void main()", 1)[0]
        + """
int main() {
    for (uint i = 0; i < 576; ++i) mv[i] = i + 1;
    store_vertex(24, 65, 34);
    uint *out = mvo.d + 24;
    return !(out[0] == 322 && out[3] == 418 && out[21] == 450 &&
             out[8] == 515 && out[4] == 0 && out[23] == 0 && mvo.d[0] == 0);
}
"""
    )
    subprocess.run([cc, str(source), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
