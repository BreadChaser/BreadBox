#!/usr/bin/env python3
"""Create a test-only I/O trace overlay; never modifies the release core."""
import argparse
from pathlib import Path
root = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('output', type=Path)
args = parser.parse_args()
out = args.output.resolve()
out.mkdir(parents=True, exist_ok=True)
source = (root/'gba-core/gba_memory.c').read_text()
hook = '''
static void (*io_trace_cb)(unsigned,unsigned,unsigned,unsigned,unsigned,unsigned);
void retro_test_set_io_trace(void (*cb)(unsigned,unsigned,unsigned,unsigned,unsigned,unsigned)) { io_trace_cb=cb; }
static void trace_io(unsigned op,unsigned address,unsigned value) {
 if(io_trace_cb) io_trace_cb(op,address&0xffffff,value,reg[REG_PC],cpu_ticks,read_ioreg(REG_VCOUNT));
}
'''
pos = source.index('u32 function_cc read_io_register16(')
source = source[:pos] + hook + source[pos:]
source = source.replace('u32 value = readaddress16(io_registers, offset & 0x3FF);',
                        'u32 value = readaddress16(io_registers, offset & 0x3FF);\n  trace_io(0, offset, value);')
source = source.replace('value &= 0xffff;\n  gba_journal_write',
                        'value &= 0xffff;\n  trace_io(1,address,value);\n  gba_journal_write')
(out/'gba_memory_trace.c').write_text(source)
(out/'trace.mk').write_text(f'''{out}/gba_memory.o: {out}/gba_memory_trace.c
\t$(CC) $(INCFLAGS) -I$(CORE_DIR) $(CFLAGS) $(OPTIMIZE) -c -o $@ $<
''')

cpu = (root/'gba-core/cpu.cc').read_text().replace(
    'io_read_requires_handler(_address)',
    '(io_read_requires_handler(_address) || ((_address & 0xffffff) >= 0x120 && (_address & 0xffffff) <= 0x15a))')
(out/'cpu_trace.cc').write_text(cpu)
with (out/'trace.mk').open('a') as f:
    f.write(f"""{out}/cpu.o: {out}/cpu_trace.cc
	$(CXX) $(INCFLAGS) -I$(CORE_DIR) $(CXXFLAGS) $(OPTIMIZE) -c -o $@ $<
""")

sound = (root/'gba-core/sound.c').read_text()
pos = sound.index('u32 sound_read_samples(')
sound = sound[:pos] + """
static unsigned long long clip_positive, clip_negative, clip_total;
void retro_test_get_audio_clips(unsigned long long *positive,unsigned long long *negative,unsigned long long *total) {
 *positive=clip_positive;*negative=clip_negative;*total=clip_total;
}
""" + sound[pos:]
sound = sound.replace('s32 current_sample = sound_buffer[source_index];',
    's32 current_sample = sound_buffer[source_index];\n      clip_total++; clip_positive += current_sample>32767; clip_negative += current_sample < -32768;')
(out/'sound_trace.c').write_text(sound)
with (out/'trace.mk').open('a') as f:
    f.write(f"""{out}/sound.o: {out}/sound_trace.c
	$(CC) $(INCFLAGS) -I$(CORE_DIR) $(CFLAGS) $(OPTIMIZE) -c -o $@ $<
""")
