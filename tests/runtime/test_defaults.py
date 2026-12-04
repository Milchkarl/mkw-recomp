"""The memory caps a player gets with nothing set (runtime/gfx/vk/device/vk_defaults.c), built alone with the C
compiler at hand and checked on the GPUs players have reported. A cap measured on our Radeon 660M must not reach every
GPU: 768 MiB of tile slots everywhere left an RTX 4070 SUPER's ground flat (issue #31), and half a 16 GB card's VRAM
for the texture pool was 92% of the runtime's own budget there (issue #43).

Usage: uv run pytest tests
"""

import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "runtime/gfx/vk/device/vk_defaults.c"

# (name, discrete, VRAM MiB as the driver reports the largest device-local heap, RAM MiB) from players' logs and ours
GPUS = [
    ("Radeon 660M, 16 GB (ours)", 0, 1365, 15300),
    ("integrated, 32 GB", 0, 2048, 31000),
    ("integrated, 8 GB", 0, 512, 7600),
    ("Iris Xe, 16 GB (#174)", 0, 7765, 15531),
    ("GTX 750 Ti 2 GB (#215)", 1, 1999, 8000),
    ("GTX 1050 Ti 4 GB (our Windows PC)", 1, 4035, 16300),
    ("RTX 2060 6 GB", 1, 6144, 16000),
    ("RX 580 8 GB (7,168 MiB heap)", 1, 7168, 32038),
    ("RX 580 8 GB (7,885 MiB heap)", 1, 7885, 32038),
    ("RTX 2070 SUPER 8 GB (#28)", 1, 7989, 40922),
    ("RTX 4070 SUPER 12 GB (#31)", 1, 12011, 32000),
    ("RX 9070 XT 16 GB (#43)", 1, 16304, 48000),
    ("RTX 4090 24 GB", 1, 24156, 65000),
]

MAIN = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vk_defaults.h"
int main(int argc, char **argv) {
    if (argc == 6 && !strcmp(argv[1], "early")) {
        uint32_t lines = (uint32_t)atoi(argv[2]), aw = (uint32_t)atoi(argv[3]), ah = (uint32_t)atoi(argv[4]);
        return printf("%llu\n", (unsigned long long)vk_default_rt_early_mib(lines, aw, ah, strtoull(argv[5], 0, 10))) < 0;
    }
    if (argc == 3 && !strcmp(argv[1], "block"))
        return printf("%llu\n", (unsigned long long)vk_default_rt_block_mib(atoi(argv[2]))) < 0;
    if (argc == 5 && !strcmp(argv[1], "poolfit"))
        return printf("%u\n", vk_tex_pool_fit_blocks((uint32_t)atoi(argv[2]), strtoull(argv[3], 0, 10),
                                                     strtoull(argv[4], 0, 10))) < 0;
    if (argc == 2) return printf("%llu\n", (unsigned long long)vk_default_rt_reserve_mib(strtoull(argv[1], 0, 10))) < 0;
    int amd = argc > 5 ? atoi(argv[5]) : 1;
    uint64_t cap = argc > 6 ? strtoull(argv[6], 0, 10) : 0;
    printf("%llu %llu %u\n", (unsigned long long)vk_default_sparse_mib(atoi(argv[1]), amd, strtoull(argv[2], 0, 10), cap),
           (unsigned long long)vk_default_mem_limit_mib(strtoull(argv[3], 0, 10), argc > 4 ? strtoull(argv[4], 0, 10) : 0),
           vk_default_tex_pool_blocks(atoi(argv[1]), strtoull(argv[2], 0, 10)));
    return 0;
}
"""


@pytest.fixture(scope="module")
def defaults(tmp_path_factory: pytest.TempPathFactory) -> Path:
    cc = shutil.which("clang") or shutil.which("cc") or shutil.which("gcc")
    if not cc:
        pytest.skip("no C compiler")
    d = tmp_path_factory.mktemp("defaults")
    (d / "main.c").write_text(MAIN)
    exe = d / "defaults.exe"
    subprocess.run([cc, "-O1", f"-I{SRC.parent}", str(SRC), str(d / "main.c"), "-o", str(exe)], check=True)
    return exe


def caps(
    exe: Path, discrete: int, vram: int, ram: int, carveout: int = 0, amd: int = 1, cap: int = 0
) -> tuple[int, int, int]:
    args = [str(exe), str(discrete), str(vram), str(ram), str(carveout), str(amd), str(cap)]
    out = subprocess.run(args, capture_output=True, text=True, check=True)
    sparse, limit, pool = out.stdout.split()
    return int(sparse), int(limit), int(pool)


@pytest.mark.parametrize(("name", "discrete", "vram", "ram"), GPUS)
def test_caps_follow_the_gpu(defaults: Path, name: str, discrete: int, vram: int, ram: int) -> None:
    sparse, limit, pool = caps(defaults, discrete, vram, ram)
    # the 660M's figure is the floor, measured with the arrays' coarse levels resident; below 3 GB of VRAM it took most
    # of the budget and the device was lost (#215), so a quarter there
    assert sparse >= (768 if not discrete or vram >= 3072 else 256), name
    assert limit >= 4096, name  # 3072 makes the race black (sp-v0)
    if discrete:
        if vram >= 7000:
            # five fourteenths: the six 8192x8192x68 arrays bind ~2.16 GiB, more than the old quarter allowed; the rest
            # of the VRAM holds render targets and mirrors
            assert sparse <= max(768, vram * 5 // 14), name
            assert sparse >= 1472, name  # what the title binds uncapped (run-sp3): nothing left non-resident
        else:
            # a quarter: nothing measured on 4-6 GB, and the 4 GB GTX 1050 Ti already runs out of VRAM late in a race
            assert sparse <= max(768, vram // 4), name
        assert 0 < pool <= 8, name  # half the VRAM, capped at 8 blocks (2 GiB): issue #43's 31 were 92% of the budget
    else:
        assert sparse == 768, name  # AMD integrated: 1024 hung the 660M with MKW_ASTC_BC1 (run-race41)
        assert pool == 0, name  # the pool is a discrete-GPU path (vk_tex_image.c)
        assert limit <= max(4096, ram * 2 // 5), name  # system RAM, outside the process's cgroup


def test_the_660m_keeps_its_measured_caps(defaults: Path) -> None:
    # the tile slots stay as measured; the memory cap is 40% of the RAM now (our runs set 4096 themselves)
    assert caps(defaults, 0, 1365, 15300) == (768, 5888, 0)


def test_an_intel_integrated_gpu_s_tile_slots_follow_its_memory_cap(defaults: Path) -> None:
    # #925 (Arc 140V) and the MSI Claw: a fixed 768 left 32768 tiles (2 GiB) and more non-resident, 12544 MiB cap
    assert caps(defaults, 0, 18467, 31000, 0, amd=0, cap=12544)[0] == 3072
    assert caps(defaults, 0, 18467, 31000, 0, amd=1, cap=12544)[0] == 768  # AMD integrated keeps the 660M's
    assert caps(defaults, 0, 7765, 15531, 0, amd=0, cap=6144)[0] == 1536  # a 16 GB Iris Xe (#174)
    assert caps(defaults, 0, 7765, 15531, 0, amd=0, cap=2048)[0] == 768  # the floor
    assert caps(defaults, 0, 7765, 15531, 0, amd=0, cap=0)[0] == 768  # no cap known
    assert caps(defaults, 0, 30000, 64000, 0, amd=0, cap=25600)[0] == 3072  # the discrete GPUs' ceiling


def test_a_16_gb_integrated_gpu_gets_room_for_a_time_trial(defaults: Path) -> None:
    # #174: a 16 GB Iris Xe ran out of memory at 4096 when a time trial loaded three ~8K textures; 6144 went through
    assert caps(defaults, 0, 7765, 15531)[1] >= 6144


def test_an_integrated_gpu_s_carveout_adds_to_its_cap(defaults: Path) -> None:
    # ROG Ally X (#50): 8 GB carved out, ~16 GB of RAM left; capped at 4096 over both heaps it got 2 730 MiB of its
    # 10 923 MiB device-local heap and hung once it was full
    _, limit, _ = caps(defaults, 0, 10923, 15800, 8192)
    assert limit == 6144 + 8192
    assert caps(defaults, 0, 5940, 13724, 2048)[1] == 5376 + 2048  # our 660M with its 2 GB carve-out


def rt_reserve(exe: Path, heap: int) -> int:
    return int(subprocess.run([str(exe), str(heap)], capture_output=True, text=True, check=True).stdout)


def test_the_render_target_reserve_holds_the_660m_s_targets(defaults: Path) -> None:
    # mem7 / replay at 2048: 166-168 MiB of GPU-pool targets in own memory; the 660M's heap is 2 730 MiB at 4096
    assert rt_reserve(defaults, 2730) == 192
    assert rt_reserve(defaults, 2048) == 128 and rt_reserve(defaults, 1000) == 64  # a sixteenth, no floor
    assert rt_reserve(defaults, 145) == 0 and rt_reserve(defaults, 209) == 0  # AMD APUs on Windows (#201, #786)
    assert rt_reserve(defaults, 7700) == 512 and rt_reserve(defaults, 22000) == 512  # 8 GB and up: the cap


def rt_early(exe: Path, lines: int, aspect: tuple[int, int], heap: int) -> int:
    args = [str(exe), "early", str(lines), str(aspect[0]), str(aspect[1]), str(heap)]
    return int(subprocess.run(args, capture_output=True, text=True, check=True).stdout)


def rt_block(exe: Path, discrete: int) -> int:
    return int(subprocess.run([str(exe), "block", str(discrete)], capture_output=True, text=True, check=True).stdout)


def test_a_discrete_gpu_s_reserve_blocks_hold_the_race_s_shadow_map(defaults: Path) -> None:
    # the race's shadow map, 3 cascades of 3072x3072 D16, is 54 MiB: in 32 MiB blocks it took memory of its own, made at
    # the race's load with the card full, and went to system memory (p-sim-prio-a, 03/12/2026: 0.78x, its passes 6-12 ms)
    assert rt_block(defaults, 1) == 64
    # an integrated GPU keeps 32: its reserve is a sixteenth of the heap, and rounded up to 64 the 660M's 1536 cap would
    # take 128 MiB, which pushed textures into heap0 and left a staging buffer no room (r1536, 29/11/2026)
    assert rt_block(defaults, 0) == 32


def test_a_discrete_gpu_s_reserve_at_start_follows_the_resolution(defaults: Path) -> None:
    # The reserve's peak in a race on our RTX 3080 Ti in 64 MiB blocks, the shadow map in them (c-12g-*, 03/12/2026):
    # 195 MiB in 4 blocks at 720 lines, 303 in 6 at 1080, 507 in 9 at 1440 (500 at original), i.e. 82 + 202 MiB per
    # million lines squared; 25 % over it for the blocks' gaps (14-31 % measured) and AMD's larger images.
    four_gb = 3328  # a real 4 GB card's heap budget
    assert rt_early(defaults, 720, (16, 9), four_gb) == 256
    assert rt_early(defaults, 1080, (16, 9), four_gb) == 448
    assert rt_early(defaults, 1440, (16, 9), four_gb) == 640
    assert rt_early(defaults, 540, (16, 9), four_gb) == 192
    assert rt_early(defaults, 1080, (21, 9), four_gb) == 512  # wider: more pixels a line
    assert rt_early(defaults, 1080, (0, 0), four_gb) == 448  # no aspect: 16:9
    assert rt_early(defaults, 1080, (4, 3), four_gb) == 512  # a narrower window adds lines (Vert+, patches.c)


def test_the_early_reserve_keeps_to_a_quarter_of_the_heap(defaults: Path) -> None:
    assert rt_early(defaults, 2160, (16, 9), 3328) == 832  # 1 281 wanted
    assert rt_early(defaults, 1440, (16, 9), 2516) == 576  # this PC as a 3.5 GB card: the 9 blocks measured
    assert rt_early(defaults, 1080, (16, 9), 1000) == 192
    assert rt_early(defaults, 0, (16, 9), 3328) == 0  # no lines: the reserve grows as targets ask


def pool_fit(exe: Path, want: int, budget: int, usage: int) -> int:
    args = [str(exe), "poolfit", str(want), str(budget), str(usage)]
    return int(subprocess.run(args, capture_output=True, text=True, check=True).stdout)


def test_the_texture_pool_takes_the_blocks_the_budget_still_holds(defaults: Path) -> None:
    # the render target reserve goes first: at 1440 lines on a 3.5 GB card (budget 2516 MiB) the default 7 blocks did
    # not fit beside its 576 MiB and the pool failed whole (g-sim-1440, 03/12/2026)
    assert pool_fit(defaults, 7, 2516, 900) == 6
    assert pool_fit(defaults, 7, 2516, 600) == 7  # 1080 lines: the default still fits
    assert pool_fit(defaults, 8, 11016, 900) == 8  # a 12 GB card: never more than asked
    assert pool_fit(defaults, 7, 2516, 2400) == 0 and pool_fit(defaults, 7, 2516, 2600) == 0  # no room: no pool
    assert pool_fit(defaults, 0, 2516, 0) == 0


def test_a_16_gb_card_reserves_2_gib_not_half(defaults: Path) -> None:
    _, _, pool = caps(defaults, 1, 16304, 48000)
    assert pool == 8  # 2 GiB; 31 blocks (7 750 MiB) were 92% of the runtime's budget (issue #43)
