from pathlib import Path
import os

GROUPS = (
    "blargg_nes_cpu_test5", "instr_test-v5", "branch_timing_tests",
    "cpu_interrupts_v2", "blargg_ppu_tests_2005.09.15b", "ppu_vbl_nmi",
    "sprite_hit_tests_2005.10.05", "sprite_overflow_tests", "mmc3_test", "mmc3_test_2", "apu_test",
    "blargg_apu_2005.07.30", "dmc_tests", "dmc_dma_during_read4",
)

def selected(root):
    groups=os.environ.get("NES_TEST_GROUPS")
    if groups:
        names=groups.split(",")
    else:
        names=GROUPS
    paths=[]
    for name in names:
        found=sorted((Path(root)/name).rglob("*.nes"))
        if not found:
            raise SystemExit(f"test ROM group {name!r} has no ROMs under {root}: wrong name or revision")
        paths.extend(found)
    paths=sorted(set(paths))
    filters=[x for x in os.environ.get("NES_TEST_FILTER","").split(",") if x]
    return [p for p in paths if not filters or any(x in p.relative_to(root).as_posix() for x in filters)]
