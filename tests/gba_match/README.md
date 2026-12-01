# GBA differential recorder

Runs the actual vendored BreadBox gpSP core and an external mGBA libretro core,
headlessly, in separate processes. No display, sound device, console or device
build is involved. `build.json` records source commit/core tree, compiler, engine
and binary hashes; the upstream version label alone does not identify local changes. Requires a C/C++ host compiler, make, Python 3 and libdl.

```sh
bash tests/gba_match/build.sh /absolute/private/build
python3 tests/gba_match/fetch.py tests/gba_match/public-tests.json /new/empty/public-tests
python3 tests/gba_match/compare.py \
  --runner /absolute/private/build/runner \
  --gpsp /absolute/private/build/gpsp_libretro.so \
  --mgba /absolute/private/mgba_libretro.so \
  --rom /private/cartridge.gba --script /private/input.txt \
  --frames 1200 --captures 299,599,1199 --output /new/private/result
python3 tests/gba_match/check.py
```

Use the workstation's heavy-job wrapper and resource limits when building or
running batches. Set TMPDIR to private storage. `build.sh` uses two compilers
and builds gpSP out of tree. Do not put cores, cartridges or results in git.
`compare.py` refuses to start a core below 5 GiB free. Use a fresh output path.
For downloaded tests, inspect the license first; the pinned manifest includes
Smolka's MIT license and fetches only data, without extracting or running host
programs. Fetch destinations must be new directories.

Input lines: `first_frame end_frame hexadecimal_libretro_button_mask`.
Intervals include first and exclude end, with zero-based frames. Unspecified
frames release all buttons; later intervals replace earlier ones. Bits are
libretro joypad IDs: B=0, Select=2, Start=3, Up=4, Down=5, Left=6,
Right=7, A=8, X=9, L=10, R=11. Example: `300 302 8` presses Start.
The checkpoint is taken after that frame's `retro_run` returns.

The default gpSP options mirror `systems/gba/gba.c`: automatic BIOS, game boot,
32768 Hz audio, automatic RTC using system time, serial and rumble disabled,
no color correction, frame mixing or frame skipping. The native build forces
the interpreter. Chip detection and overrides are the actual `gba_memory.c`
implementation used on 3DS. `gba_saveid.c` names player save files; it does not
detect the cartridge's save chip. The recorder starts with an erased battery;
it never opens a player's save. `--system-dir` optionally supplies a private
`gba_bios.bin` for both cores. Default: no external BIOS, each core's replacement.
RTC uses wall time as in production, so RTC-dependent runs are not deterministic.

Outputs: RGB888 PPM pictures expanded from the core's negotiated pixel format,
little-endian signed 16-bit stereo PCM (up to the preceding 32768 sample pairs),
AV timing, per-frame picture hash/input/callback/sample trace, full libretro
battery view, version strings, core/ROM/script SHA256 and `result.json`.
RGB565 comparisons preserve its quantization, including gpSP's green expansion;
standalone mGBA can use higher-precision RGB555 expansion. Pixel mismatch at the
same frame can mean boot/scene timing drift, not incorrect rendering. There is
no cross-engine save-state synchronization or automatic game pass/fail oracle.

Audio: resample to 8192 Hz by nearest sample, average stereo to mono, search
+/-20 ms over a fixed overlap, report RMS level ratio, residual and eight
normalized FFT bands (8–16–32–64–128–256–512–1024–4104 Hz boundaries).
This is a low-frequency diagnostic, not a perceptual quality verdict or a
high-frequency/phase/stereo fidelity test. Original stereo PCM is retained.
Silence and short recordings are explicitly handled. Ties prefer zero shift;
`alignment_at_limit` flags a search-boundary result that may need a wider window. Spectrum is Hann-windowed
1024-point FFT of the final aligned window. Different output rates and buffer
lengths are accounted for, but buffering beyond 20 ms and scene drift remain
confounders. A static picture for 120 frames with held input is a **suspect**,
not proof of a freeze; confirm input responsiveness and reference progress.

Save equality includes lengths; common-prefix equality is reported separately
because gpSP exports a padded 128 KiB battery. Neither proves successful save
and reload without a game-specific write/reload test. RTC metadata is not part
of this battery export. Suite pass/fail requires reading its on-screen result.
Timeouts kill the isolated process and are recorded separately from mismatches.

Host results describe the interpreter path. Rendering, sound, chip detection
and peripheral code are shared with 3DS, but ARM instruction translation, SMC,
cache invalidation, memory mapping, event scheduling and idle-loop behavior may
produce different console results. Host speed is never a 3DS performance claim.

For bounded serial I/O diagnostics, run
`GBA_MATCH_TRACE=1 bash tests/gba_match/build.sh OUTPUT_DIRECTORY`.
`trace-core.py` creates native-only memory/interpreter overlays and `trace.mk`
outside the source tree. The recorder detects
`retro_test_set_io_trace` when present and writes `io.csv` with frame, direction,
register offset, value, PC, cycle counter and scanline. Only 0x120–0x15A is
recorded, with a 250000-event cap and an explicit total event count. The gpSP
read trace routes serial reads through the existing I/O handler and reports
the stored value before read masks; serial registers use
that value unchanged. This overlay is never part of a device build.
Set `GBA_MATCH_TRACE_TIMING=1` to also record writes to display control/status,
timers and interrupt control. Cycle counters are engine-local, not directly
comparable across engines. The trace is diagnostic evidence, not a shared
CPU-state representation.

`audio-stats.json` counts output samples exactly at either signed 16-bit rail
per channel over the entire run, sample pairs and peak magnitude. A rail value
alone does not prove a clamp. The optional native overlay additionally exports
`mixer-clips.json`: actual positive/negative overflow events before gpSP's final
saturation and the total number of scalar samples checked. These counters do
not change sound scaling or the emitted samples.
When the diagnostic core exports mixer counters, `clipping.csv` records their
cumulative values each frame so buffering/scene alignment can be examined.

`timeline.py RUN_DIRECTORY` summarizes first recorded writes and pressed-key
reads from paired I/O traces. It also reports the first **captured** picture
mismatch after reducing RGB888 channels to five bits. This removes expansion
rounding differences for startup diagnosis; the normal comparison retains
all raw pixel differences. Captures must include every frame to claim an exact
first visible mismatch. Neither timeline is a cross-engine CPU-state diff.

Build the standalone save-bus cartridge with `bash tests/gba_match/save-cart.sh
/private/output`. Its first boot is solid green after sixteen ARM/Thumb wide
store cases; reopening its battery is solid blue after checking persistence
without rewriting the test cells. Red indicates failure. The recorder accepts
`GBA_MATCH_BATTERY=/private/battery.sav` to seed exactly the core's save memory
size after cartridge loading. Only explicitly supplied files are opened.

For a Classic NES Series stereo phase check, run the `gba-alternation` host
suite and pass its compiled test two aligned raw 240×160 RGB565 streams,
gpSP first and mGBA second. Use an
unfiltered stereo-off capture for each core and a fresh title or gameplay
window of at least 32 frames. The test compares every pixel and then feeds the
scene through the same phase selection used during 60-picture stereo. Run
the fixture separately for each scene so each one must acquire its own lock.
