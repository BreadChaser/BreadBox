# NES ROM accuracy runner

The runner drives the production QuickNES libretro core without a window. It reads the test-ROM convention documented by christopherpow/nes-test-roms: `$6000` is status (`$80` running, `$81` delayed reset request, `0..$7f` result), and `$6001..$6003 = DE B0 61` confirms that the bytes are a test result. It reports text at `$6004` and a final picture hash for legacy tests without that signature.

`runner.c CORE.so ROM.nes FRAMES` prints one JSON record, including audio activity and hash. `NES_RUNNER_NO_HASH=1` disables the picture loop for instruction-count runs. The generic `retro_*` core API keeps this tool separate from the BreadBox shell and has no product test hooks.

Public test ROMs are fetched and executed only in the test job's temporary work directory. The checked-in source contains no ROMs. `test_runner.py` generates mapper-0 and sprite+DMC homebrew cartridges in a temporary directory and checks video, audio, state size and distinct output. The job runner selects the CPU, instruction, PPU, vblank/NMI, sprite-hit, MMC3 and APU/DMC families and writes text results only to its output directory.
