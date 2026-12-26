#!/usr/bin/env python3
"""Generate the multi-system profile; fail closed if the PS1 template changes."""
from pathlib import Path
import argparse, json, re, sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from coremk import ROOT, loadable_kib, resets_data, session_extent, session_slots

def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'linker template expected one occurrence of {old!r}, got {text.count(old)}')
    return text.replace(old, new, 1)

GTE_TABLE_OFFSET = 0x4727c8 - 0x471df8  # from __psx3d_core_rodata_start


def frame_sections(systems):
    ps1 = (ROOT/'systems/ps1/frame-text.ld').read_text()
    gba = ''
    if 'gba' in systems:
        gba = '''
    .bb_hot_gba.text ALIGN(0x1000) :
    {
        __bb_gba_host_frame_start = ABSOLUTE(.);
        __bb_gba_core_frame_start = ABSOLUTE(.);
        INCLUDE ../../../systems/gba/core-text.ld
        /* Keep the frame adapter at its previous instruction-cache page offset. */
        . = ALIGN(ABSOLUTE(.) - 0x268, 0x1000) + 0x268;
        sys_gba.o(.sys.gba.text .sys.gba.text.*)
        INCLUDE ../../../systems/gba/frame-text.ld
        __bb_gba_hot_end = ABSOLUTE(.);
        ASSERT(__bb_gba_hot_end <= __bb_gba_core_frame_start + 0x242e0,
               "GBA app and core frame code outgrew their slot");
        . = MAX(ABSOLUTE(.), __bb_gba_core_frame_start + 0x242e0);
    } : code
    .bb_gba_cold.text ALIGN(4) :
    {
        INCLUDE ../../../systems/gba/core-cold.ld
        /* The relayout ends its cold GBA code here in both profiles. Leave
           any reclaimed bytes in place so the following adapters stay put. */
        . = MAX(ABSOLUTE(.), __bb_gba_core_frame_start + 0xa85d0);
        __bb_gba_frame_end = ABSOLUTE(.);
    } : code
'''
    return f'''
    }} : code
    .bb_hot_ps1.text ALIGN(32) :
    {{
        __bb_ps1_helpers_start = ABSOLUTE(.);
{ps1}        __bb_ps1_helpers_used = ABSOLUTE(.);
        ASSERT(__bb_ps1_helpers_used <= __bb_ps1_helpers_start + 0x2c20,
               "PlayStation frame helpers outgrew their slot");
        . = MAX(ABSOLUTE(.), __bb_ps1_helpers_start + 0x2c20);
    }} : code
{gba}
    .bb_adapter_frames.text ALIGN(32) :
    {{
        __bb_retro_frame_start = ABSOLUTE(.);
        *(.bb_frame.text.retro)
        __bb_retro_frame_used = ABSOLUTE(.);
        ASSERT(__bb_retro_frame_used <= __bb_retro_frame_start + 0x3000,
               "GB/NES/SNES app frame routines outgrew their shared slot");
        . = MAX(ABSOLUTE(.), __bb_retro_frame_start + 0x3000);
        __bb_nds_frame_start = ABSOLUTE(.);
        *(.bb_frame.text.nds)
        __bb_nds_frame_used = ABSOLUTE(.);
        ASSERT(__bb_nds_frame_used <= __bb_nds_frame_start + 0x2000,
               "DS app frame routines outgrew their slot");
        . = MAX(ABSOLUTE(.), __bb_nds_frame_start + 0x2000);
    }} : code

    .bb_app_tail.text ALIGN(0x1000) :
    {{
'''


def generate(script, libraries, systems=("gba", "ps1"), cores=("gba",), reset=()):
    """systems: every system of the app; cores: those with systems/<id>/core.mk;
    reset: cores whose mutable data is restored on every load (RESTORE_DATA)."""
    script = replace_once(script, 'video.o(.text .text.*)',
        'video.o(.text.present_on_gpu_thread .text.video_snapshot '
        '.text.video_display_changed .text.video_hold .text.video_game_end '
        '.text.hold_on_gpu_thread .text.video_present_vsync)')
    script = replace_once(script, '__psx3d_frontend_text_end = .;',
        'video.o(.text .text.*)\n\t\t__psx3d_frontend_text_end = .;')
    script = replace_once(script, '/* System frame blocks are inserted here by system-linker.py. */',
                          frame_sections(systems))
    if 'gba' in systems:
        # UI draws and the GBA save questions remain adjacent. Padding keeps the
        # questions at their qualified cache sets as other cold code changes.
        gba_cold = ('\t\t. = . + ((0xf4c - .) & 0xfff);\n'
                    '\t\tgba.o(.psx3d_cold.text .psx3d_cold.text.*)')
        script = replace_once(script, gba_cold,
            '\t\tui.o(.psx3d_cold.text .psx3d_cold.text.*)\n' + gba_cold)
    # The PlayStation core's GTE colour table (gte.c) sits where it was measured, read by the pinned hot GTE
    # code: a fixed offset from the core's pinned constants (data-pins.json "hot").
    script = replace_once(script, '\t\t. = . + ((0x45c - .) & 0xfff);\n\t\t__psx3d_core_tables_start = .;',
        f'\t\t. = MAX(., __psx3d_core_rodata_start + {GTE_TABLE_OFFSET:#x});\n\t\t__bb_hot_gte_table_start = ABSOLUTE(.);\n'
        '\t\t*pcsx_rearmed_libretro_ctr.a:(.bb_hot.rodata.gte)\n\t\t__bb_hot_gte_table_end = ABSOLUTE(.);\n'
        '\t\t. = . + ((0x45c - .) & 0xfff);\n\t\t__psx3d_core_tables_start = .;')
    start = '\t\t/* Libraries: compiler/libc assembly, then the rest in link order. */'
    end = '\t\t/* Frontend: may grow freely. */'
    if script.count(start) != 1 or script.count(end) != 1:
        raise ValueError('linker library boundary changed')
    a, b = script.index(start), script.index(end)
    # Keep the template's established first library pin; do not duplicate its value.
    prefix = script[a:script.index('__psx3d_libs_text_start = .;', a)]
    script = script[:a] + prefix + '__psx3d_libs_text_start = .;\n' + libraries + '\n\t\t__psx3d_libs_text_end = .;\n\n' + script[b:]
    for anchor, sections in [('*(.roda)', 'rodata'), ('*(.gnu.linkonce.d*)', 'data'), ]:
        extra=''
        if sections=='rodata':
            for sid in cores:
                for kind in ('init','fini'):
                    extra+=f'\n        . = ALIGN(4); __bb_{sid}_{kind}_start = .;\n        KEEP(*(.sys.{sid}.{kind}_array .sys.{sid}.{kind}_array.*))\n        __bb_{sid}_{kind}_end = .;'
        else:
            # Behind the shared wildcard, so other systems' data keeps its place.
            for sid in reset:
                extra+=f'\n        . = ALIGN(8); __bb_{sid}_data_start = .;\n        *(.sysdata.{sid} .sysdata.{sid}.*)\n        . = ALIGN(8); __bb_{sid}_data_end = .;'
        # The system cores' constants (the GBA core's memory-region, cycle and DMA tables, its colour table) sit at
        # their measured page offset, so frontend constants growing before them never move their cache sets.
        pin = '\n\t\t. = . + ((0x9b0 - .) & 0xfff);' if sections == 'rodata' else ''
        script = replace_once(script, anchor, anchor + pin + f'\n\t\t*(.sys.*.{sections} .sys.*.{sections}.*)' + extra)
    overlays=[]
    for system in sorted(systems):
        jit = f'__bb_{system}_jit_bytes' if system in cores else '0'
        if not re.fullmatch(r'[a-z][a-z0-9]{1,7}',system):raise ValueError('invalid overlay id')
        overlays.append(f"""
    .sys.exec.{system} ndrc_bss (INFO) :
    {{
        __bb_{system}_bss_start = .;
        *(.sys.{system}.bss .sys.{system}.bss.*)
        . = ALIGN(0x1000);
        __bb_{system}_bss_end = .;
    }} :NONE
    ASSERT(SIZEOF(.sys.exec.{system}) + {jit} + 0x2000 <= __bb_exec_size,
        "system statics and JIT exceed executable arena")
""")
    script = replace_once(script, '__bss_end__ = .;', """__bss_end__ = .;
    INCLUDE ../../../build/systems/arena-size.ld
""" + ''.join(f'    INCLUDE ../../../build/systems/{c}/jit-size.ld\n' for c in sorted(cores)) + """    __bb_image_end = .;
""" + ''.join(overlays) + """
    .sys.unclaimed __bb_image_end (INFO) : { *(.sys.*.bss .sys.*.bss.*) } :NONE
    ASSERT(SIZEOF(.sys.unclaimed) == 0, "unregistered system BSS overlay")
    /* Hot code (.bb_hot.text.*) is only ever placed by a pinned rule (tools/layout/data-pins.json "hot"). */
    .bb_hot_unplaced __bb_image_end (INFO) : { *(.bb_hot.*) } :NONE
    ASSERT(SIZEOF(.bb_hot_unplaced) == 0, "hot code (.bb_hot.text.*) without a pinned placement: give it a slot and a data-pins.json hot entry")
    .bb_frame_unplaced __bb_image_end (INFO) : { *(.bb_frame.text.*) } :NONE
    ASSERT(SIZEOF(.bb_frame_unplaced) == 0, "frame code (.bb_frame.text.*) without a fixed slot")
    . = __bb_image_end;""")
    return script

# Fixed layout windows (docs/building.md). Every block of the shipping profile that grows freely ends at a
# fixed address (tools/layout/data-pins.json "windows") instead of at an offset within a page: a block that
# shrinks leaves padding and never pulls later code, constants or data down a page, and one that outgrows its
# room fails the link (menu-layout.py names what to mark) instead of moving the pinned core data.
#   slot: an existing page-offset pin becomes the same address, written `. = ABSOLUTE(0x...)` so that
#         menu-layout.py still packs marked code into what is left;
#   before: the same, added right before a block that had no pin of its own (the cores' cold code);
#   end:  the code segment is padded up to the read-only segment's fixed start;
#   section: the read-only and data segments are padded to their fixed ends by a section of their own (the
#         word it holds keeps the padding in the file, so the segment's file size stays fixed too);
#   tls:  the frontend's zeroed variables end where the main thread's TLS block must start so that it ends at
#         the window's address: TLS symbols and everything after them (pica_rtt_bss) never move.
WINDOWS = (  # name, form, kind, template text, what grows into the window
    ('frontend', 'slot', 'text', '\t\t. = . + ((0xea8 - .) & 0xfff);\n\t\t*(.pica_rtt.text)', 'frontend code'),
    ('render', 'slot', 'text', '\t\t. = . + ((0xf4c - .) & 0xfff);\n\t\tgba.o(.psx3d_cold.text',
     'render-to-texture and UI cold code'),
    # The frontend's PSX3D_COLD code ends where the cores' cold code (pinned) begins.
    ('cold', 'before', 'text', '\t\t*pcsx_rearmed_libretro_ctr.a:(.psx3d_cold.text .psx3d_cold.text.*)', 'PSX3D_COLD code'),
    ('text', 'end', 'text', '\t\t/* End of the fixed text window. */\n', 'late cold code'),
    ('sysconst', 'slot', 'rodata', '\t\t. = . + ((0x9b0 - .) & 0xfff);\n\t\t*(.sys.*.rodata', 'frontend constants'),
    ('rodata', 'section', 'rodata', '\t__exidx_end = .;\n', 'frontend strings and constants'),
    ('data', 'section', 'data', '\t__bss_start__ = .;\n', 'frontend data'),
    # The main thread's TLS block and then pica_rtt_bss (native_tex, decode_tex) follow the frontend's zeroed
    # variables. The pad goes before the TLS block, so __tls_start and __tls_end stay put as well.
    ('bss', 'tls', 'bss', '\t\t/* Reserve space for the TLS segment of the main thread.', 'frontend zeroed variables'),
)

def window_check(name, kind, address, what, limit=None):
    return (f'__bb_window_{name}_end = ABSOLUTE({address:#x});\n'
            f'\t\t__bb_window_{name}_used = ABSOLUTE(.);\n'
            f'\t\tASSERT(ABSOLUTE(.) <= {limit or address:#x}, "fixed layout window {name} ({kind}: {what}) ends at {address:#x}: '
            f'mark new definitions BB_MENU_CODE / BB_MENU_CONST / BB_MENU_DATA / BB_LATE_BSS (cold_code.h)");\n')

def fix_windows(script, windows, image_end=None, system_data_start=None):
    """windows: {name: address} from data-pins.json; every window of WINDOWS must be given. image_end: the
    pinned end of the data segment's mapped memory, which late zeroed state (BB_LATE_BSS) must not pass."""
    if set(windows) != {name for name, *_ in WINDOWS}:
        raise ValueError(f'fixed windows {sorted(windows)} do not match {[name for name, *_ in WINDOWS]}')
    script = replace_once(script, '\t\t*(.pica_clip.text)\n\t\t. = . + ((0x318 - .) & 0xfff);',
                          '\t\t. = ABSOLUTE(0x2a7ecc);\n\t\t*(.pica_clip.text)\n'
                          '\t\t. = ABSOLUTE(0x2a8318);')
    script = replace_once(script, '\t\t/* The rest of the frontend, in link order. */',
                          '\t\t__bb_window_frontend_start = ABSOLUTE(.);\n\t\t/* The rest of the frontend, in link order. */')
    if system_data_start is not None:
        anchor = '\t\t*(.sys.*.data .sys.*.data.*)'
        # The first GBA data item already has a measured address. Leave usable room
        # before it when an app service shrinks, just like the frontend string window.
        check = window_check('sysdata', 'data', system_data_start, 'frontend initialized variables')
        script = replace_once(script, anchor, f'\t\t{check}\t\t. = ABSOLUTE({system_data_start:#x});\n{anchor}')
    for name, form, kind, old, what in WINDOWS:
        address = int(windows[name], 16)
        check = window_check(name, kind, address, what)
        if form == 'slot':
            pad, rest = old.split('\n', 1)
            if f'(({address & 0xfff:#05x} - .)' not in pad:
                raise ValueError(f'window {name} {address:#x} is not at the page offset of {pad.strip()!r}')
            new = f'\t\t{check}\t\t. = ABSOLUTE({address:#x});\n{rest}'
        elif form == 'before':  # a new fixed address right before the block that must not move
            new = f'\t\t{check}\t\t. = ABSOLUTE({address:#x});\n{old}'
        elif form == 'end':
            new = f'{old}\t\t{check}\t\t. = MAX(ABSOLUTE(.), ABSOLUTE({address:#x}));\n'
        elif form == 'tls':
            # The TLS block's size as the reservation below lays it out; its start is 4-aligned like the window.
            span = '__bb_window_tls_span'  # __bb_window_ names never name a pointer target (compare.py)
            # Defined between sections: a symbol assigned inside .bss would be relative to it.
            script = replace_once(script, '\t.preinit_array ALIGN(4) :',
                                  f'\t{span} = ALIGN(SIZEOF(.tdata), ALIGNOF(.tbss)) + SIZEOF(.tbss);\n\t.preinit_array ALIGN(4) :')
            new = (f'\t\t__bb_window_{name}_end = ABSOLUTE({address:#x});\n'
                   f'\t\t__bb_window_{name}_used = ABSOLUTE(.) + {span};\n'
                   f'\t\tASSERT(ABSOLUTE(.) + {span} <= {address:#x}, "fixed layout window {name} ({kind}: {what}) ends at '
                   f'{address:#x}: mark new definitions BB_MENU_CODE / BB_MENU_CONST / BB_MENU_DATA / BB_LATE_BSS (cold_code.h)");\n'
                   f'\t\t. = MAX(ABSOLUTE(.), ABSOLUTE({address:#x}) - {span});\n{old}')
            script = replace_once(script, '\t\t__tls_end = .;\n', '\t\t__tls_end = .;\n'
                f'\t\tASSERT(ABSOLUTE(__tls_end) == {address:#x} || __bb_window_{name}_used > {address:#x}, "the main thread\'s TLS '
                f'block must end at {address:#x}: {span} does not match the TLS reservation (system-linker.py)");\n')
        else:
            check = window_check(name, kind, address, what, address - 4)
            new = (f'{old}\t.{name}.window_end :\n\t{{\n\t\t{check}'
                   f'\t\t. = MAX(ABSOLUTE(.), ABSOLUTE({address - 4:#x}));\n\t\tLONG(0)\n'
                   f'\t}} : {kind}\n')
        script = replace_once(script, old, new)
    if image_end is not None:
        # Leave the same late-BSS extent inside the last mapped page.
        script = replace_once(script, 'MAX(ABSOLUTE(0x1245ed0), ABSOLUTE(.))',
                              f'MAX(ABSOLUTE({image_end - 0x130:#x}), ABSOLUTE(.))')
        script = replace_once(script, '__bss_end__ = .;\n', '__bss_end__ = .;\n'
            f'\tASSERT(__bss_end__ <= {image_end:#x} || __bb_window_bss_used > {int(windows["bss"], 16):#x}, "late zeroed state (BB_LATE_BSS, BB_MENU_OBJECT files) is past '
            f'the last mapped page at {image_end:#x}: allocate large buffers instead of making them static")\n')
    return script

def session_state(script, loadable):
    """Place the shared runner's zeroed state after every core image, in the executable arena."""
    if not any(size for _, _, size in loadable):
        return script
    if any(not re.fullmatch(r'[a-z][a-z0-9]{1,7}', system) for system, _, _ in loadable):
        raise ValueError('invalid loadable id')
    system = loadable[0][0] if len(loadable) == 1 else 'shared'
    room, size = session_extent(loadable)
    return replace_once(script, '    .sys.unclaimed __bb_image_end (INFO)', f"""    .bb_session.{system} ALIGN(ndrc_bss, 0x1000) + {room:#x} (INFO) :
    {{
        __bb_{system}_session_start = .;
        *(.bb_session.bss .bb_session.bss.*)
        __bb_{system}_session_end = .;
    }} :NONE
    ASSERT(SIZEOF(.bb_session.{system}) <= {size:#x}, "{system} session state (BB_SESSION_BSS) exceeds its slot")
    ASSERT(ALIGN(ndrc_bss, 0x1000) - ndrc_bss + {room + size:#x} <= __bb_exec_size,
        "loadable core images and session state exceed executable arena")
    .sys.unclaimed __bb_image_end (INFO)""")


if __name__ == '__main__':
    # system-linker.py ID...: the app's SYSTEMS list (apps/<app>.mk)
    # A loadable core (core.mk <id>_CORE_LOADABLE_KIB) is linked on its own (core-loadable.py): the app's profile
    # is the one without it, so a build with it has the shipping layout.
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--link-layout', type=Path, default=ROOT/'tools/layout/data-pins.json')
    parser.add_argument('systems', nargs='+')
    args = parser.parse_args()
    systems = [s for s in args.systems if not ((ROOT/'systems'/s/'core.mk').exists() and loadable_kib(s))]
    cores = [s for s in systems if (ROOT/'systems'/s/'core.mk').exists()]
    result = generate((ROOT/'build/3ds/core-first.ld').read_text(), (ROOT/'build/3ds/breadbox-library-text.ld').read_text(), systems, cores,
                      [s for s in cores if resets_data(s)])
    if sorted(systems) == ['gba', 'ps1']:  # the shipping profile; other system sets are experiments
        pins = json.loads(args.link_layout.read_text())
        start, _, mapped = (int(value, 16) for value in pins['load']['RW'])
        system_data_start = int(pins['symbols']['gpsp_open_gba_bios_rom'], 16)
        result = fix_windows(result, pins['windows'], start + mapped, system_data_start)
    loadable = session_slots(s for s in args.systems if (ROOT/'systems'/s/'core.mk').exists())
    result = session_state(result, loadable)
    out = ROOT/'build/3ds/core-first-breadbox.ld'
    if not out.exists() or out.read_text() != result:
        out.write_text(result)
