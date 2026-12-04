"""spec.py's clear_stray: the byte after each 9988 bytes of nvdisasm's instruction text is zeroed, so a printable one no
longer lands in a name (Windows' captures rejected 5 of 6, 03/12/2026), and nothing else in the capture changes.

Usage: uv run pytest tests/launcher/test_spec_capture.py
"""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "sm86/spec"))
import spec  # noqa: E402


def record(dst: int, src: int, body: bytes) -> bytes:
    return f"\n<0x{dst:x} 0x{src:x} {len(body)}>\n".encode() + body


def test_stray_byte_of_the_text_buffer_zeroed() -> None:
    text, other = 0x4D67CFBF30, 0x1E3145400C8
    dump = (
        record(0x10, text, b'\n\nARCHITECTURE "Volta"\n  { "R_CUDA_IM')  # the last byte, 'M', is the stray one
        + record(0x20, other, b'  { "R_CUDA_IM')  # another buffer's copy keeps its bytes
        + record(0x10, text, b'NSTRUCTION64", 17 }\n}')
    )
    out = spec.strings(spec.clear_stray(dump))
    assert '"R_CUDA_I\n' in out and '"R_CUDA_IM' in out  # the text buffer's 'M' gone, the other's kept
    assert out.count("<0x") == 3


def test_capture_without_the_text_left_alone() -> None:
    dump = record(0x10, 0x20, b"OPERATION SETS\nx;")
    assert spec.clear_stray(dump) == dump
