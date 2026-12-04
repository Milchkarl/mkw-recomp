"""ImGui's Vulkan back end survives a failed vertex buffer allocation (t_imgui_vk_alloc.cpp).

Why: in #950 and #1103 the AMD driver crashed in vkMapMemory when the menu opened: the back end freed the old buffer,
the new allocation could fail unchecked, and the freed handle was mapped. Built against fake Vulkan functions, no GPU.
Usage: uv run pytest tests/ui/overlay/test_imgui_vk_alloc.py (needs the Vulkan headers: VULKAN_SDK or the system's)
"""

import os
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
IMGUI = ROOT / "runtime/third_party/imgui"


def vulkan_include() -> Path | None:
    for base in (os.environ.get("VULKAN_SDK"), "/usr"):
        if base and (Path(base) / "include/vulkan/vulkan.h").is_file():
            return Path(base) / "include"
    return None


def test_failed_allocation_skips_the_frame(tmp_path: Path) -> None:
    cxx = os.environ.get("CXX") or shutil.which("clang++") or shutil.which("g++")
    inc = vulkan_include()
    if not cxx or not inc:
        pytest.skip("needs a C++ compiler and the Vulkan headers")
    out = tmp_path / ("t_imgui_vk_alloc.exe" if os.name == "nt" else "t_imgui_vk_alloc")
    srcs = [IMGUI / f for f in ("imgui.cpp", "imgui_draw.cpp", "imgui_tables.cpp", "imgui_widgets.cpp")]
    srcs += [IMGUI / "backends/imgui_impl_vulkan.cpp", Path(__file__).with_name("t_imgui_vk_alloc.cpp")]
    cmd = [cxx, "-std=c++17", "-O1", "-DIMGUI_IMPL_VULKAN_NO_PROTOTYPES", "-I", str(IMGUI), "-I", str(inc),
           *map(str, srcs), "-o", str(out)]  # fmt: skip
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
    assert r.returncode == 0, r.stdout + r.stderr
    run = subprocess.run([out], capture_output=True, text=True, timeout=60)
    assert run.returncode == 0 and "PASS" in run.stdout, run.stdout + run.stderr
