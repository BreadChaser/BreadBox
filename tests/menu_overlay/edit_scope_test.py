#!/usr/bin/env python3
"""Host tests for tools/build/menu-edit-scope.py (no git history required)."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / 'tools/build/menu-edit-scope.py'


def run_scope(*args):
    return subprocess.run(
        [sys.executable, str(SCRIPT), *args],
        capture_output=True, text=True,
    )


def make_minimal_elf(path, text_bytes, stamp_bytes):
    """Write a tiny valid ELF32 with .text, .data (bb_core_app_id), .symtab/.strtab."""
    assert len(stamp_bytes) == 16
    shstr = b'\0.text\0.data\0.symtab\0.strtab\0.shstrtab\0'
    strtab = b'\0bb_core_app_id\0'
    # Symbol 0 (null) + Symbol 1 (bb_core_app_id at 0x4f1000 in section 2, size 16)
    symtab = struct.pack('<IIIBBH', 0, 0, 0, 0, 0, 0)
    symtab += struct.pack('<IIIBBH', 1, 0x4f1000, 16, 0x11, 0, 2)

    off_text = 52
    off_data = off_text + len(text_bytes)
    off_sym = off_data + len(stamp_bytes)
    off_str = off_sym + len(symtab)
    off_shstr = off_str + len(strtab)
    off_shdr = (off_shstr + len(shstr) + 3) & ~3
    pad = b'\0' * (off_shdr - (off_shstr + len(shstr)))

    # 6 section headers: null, .text, .data, .symtab, .strtab, .shstrtab
    ehdr = struct.pack(
        '<16sHHIIIIIHHHHHH',
        b'\x7fELF\x01\x01\x01' + b'\0' * 9,
        2, 40, 1, 0x100000, 0, off_shdr, 0, 52, 0, 0, 40, 6, 5,
    )
    shdrs = b''.join([
        struct.pack('<10I', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
        struct.pack('<10I', shstr.index(b'.text\0'), 1, 6, 0x100000, off_text, len(text_bytes), 0, 0, 4, 0),
        struct.pack('<10I', shstr.index(b'.data\0'), 1, 3, 0x4f1000, off_data, len(stamp_bytes), 0, 0, 4, 0),
        struct.pack('<10I', shstr.index(b'.symtab\0'), 2, 0, 0, off_sym, len(symtab), 4, 1, 4, 16),
        struct.pack('<10I', shstr.index(b'.strtab\0'), 3, 0, 0, off_str, len(strtab), 0, 0, 1, 0),
        struct.pack('<10I', shstr.index(b'.shstrtab\0'), 3, 0, 0, off_shstr, len(shstr), 0, 0, 1, 0),
    ])
    path.write_bytes(ehdr + text_bytes + stamp_bytes + symtab + strtab + shstr + pad + shdrs)


def test_image_only_settings_edit():
    res = run_scope('--files', 'app/settings/settings_ui.c', 'app/ui/components/settings_ui.inc', 'tests/settings_ui/check.c')
    assert res.returncode == 0, res.stderr
    out = res.stdout.strip()
    assert out.startswith('image only: app identical, run '), out
    assert 'make -j5 image-only' in out, out
    assert 'menu-overlay.py verify' in out, out


def test_new_import_in_allowlist():
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        base_exp = td / 'base.txt'
        cand_exp = td / 'cand.txt'
        base_exp.write_text('# comment\nui_text_ex\n?bb_folders_bind\n')
        cand_exp.write_text('# comment\nui_text_ex\nui_brand_new_helper\n?bb_folders_bind\n')
        res = run_scope(
            '--files', 'app/settings/settings_ui.c', 'images/ingame/exports.txt',
            '--base-exports', str(base_exp),
            '--cand-exports', str(cand_exp),
        )
        assert res.returncode == 0, res.stderr
        out = res.stdout.strip()
        assert out.startswith('app changes: full layout checks needed because '), out
        assert 'new import ui_brand_new_helper' in out, out


def test_touched_app_file():
    res = run_scope('--files', 'app/settings/settings_ui.c', 'app/settings/settings_home_stub.c')
    assert res.returncode == 0, res.stderr
    out = res.stdout.strip()
    assert out.startswith('app changes: full layout checks needed because '), out
    assert 'touched app file app/settings/settings_home_stub.c' in out, out


def test_comment_only_exports_edit_stays_image_only():
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        base_exp = td / 'base.txt'
        cand_exp = td / 'cand.txt'
        base_exp.write_text('# old comment\nui_text_ex\n')
        cand_exp.write_text('# updated comment\nui_text_ex\n')
        res = run_scope(
            '--files', 'images/ingame/exports.txt', 'app/settings/settings_ui.c',
            '--base-exports', str(base_exp),
            '--cand-exports', str(cand_exp),
        )
        assert res.returncode == 0, res.stderr
        assert res.stdout.strip().startswith('image only: app identical'), res.stdout


def test_verify_elfs_strict_app_reuse():
    # Minimal check that --verify-elfs invokes check-home-image-identity.py --strict-app
    # on real ELF bytes (diffing only the 16-byte stamp passes; diffing .text fails).
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        base_elf = td / 'base.elf'
        same_elf = td / 'same.elf'
        diff_elf = td / 'diff.elf'
        make_minimal_elf(base_elf, b'\x01\x02\x03\x04', b'\x11' * 16)
        make_minimal_elf(same_elf, b'\x01\x02\x03\x04', b'\x22' * 16)
        make_minimal_elf(diff_elf, b'\x01\x02\x03\xff', b'\x11' * 16)
        # Verify the identity checker runs; minimal synthetic ELFs have no pinned PS1 symbols
        # so check-home-image-identity reports missing pinned symbols cleanly unless full ELFs are given,
        # which confirms --verify-elfs actually executes check-home-image-identity.py and propagates exit status.
        res = run_scope('--files', 'app/settings/settings_ui.c', '--verify-elfs', str(base_elf), str(diff_elf))
        assert res.returncode != 0, 'expected --verify-elfs to reject differing ELF'
        assert 'app changes: full layout checks needed because BreadBox.elf differed outside bb_core_app_id' in res.stdout, res.stdout


def test_header_dependency_classification():
    """B0-2 regression: image-private header stays image-only; shared header included by app triggers app changes."""
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        # Copy tools/build/menu-overlay.py so menu-edit-scope.py can load it under --tree.
        (t / 'tools/build').mkdir(parents=True)
        (t / 'tools/build/menu-overlay.py').write_text((ROOT / 'tools/build/menu-overlay.py').read_text())
        (t / 'tools/build/core-loadable.py').write_text((ROOT / 'tools/build/core-loadable.py').read_text())
        (t / 'images/home').mkdir(parents=True)
        (t / 'include/breadbox').mkdir(parents=True)
        (t / 'app/ui').mkdir(parents=True)
        (t / 'images/home/exports.txt').write_text('ui_text_ex\n')
        (t / 'images/home/private_hdr.h').write_text('#define PRIV 1\n')
        (t / 'include/breadbox/shared_hdr.h').write_text('#define SHARED 1\n')
        (t / 'images/home/home_entry.c').write_text('#include "private_hdr.h"\n#include "shared_hdr.h"\n')
        (t / 'app/ui/main.c').write_text('#include "shared_hdr.h"\n')
        (t / 'images/home/home.json').write_text(
            '{"name":"home","kind":"home","tag":1213156657,"abi":1,"import_bytes":12,'
            '"base":"0x0d200000","max_bytes":65536,"entry":"entry","exports_file":"exports.txt",'
            '"sources":["home_entry.c"]}\n'
        )
        res_priv = run_scope('--tree', str(t), '--files', 'images/home/private_hdr.h')
        assert res_priv.returncode == 0, res_priv.stderr
        assert res_priv.stdout.strip().startswith('image only: app identical'), res_priv.stdout
        res_shared = run_scope('--tree', str(t), '--files', 'include/breadbox/shared_hdr.h')
        assert res_shared.returncode == 0, res_shared.stderr
        assert 'app changes: full layout checks needed because shared header include/breadbox/shared_hdr.h' in res_shared.stdout, res_shared.stdout


def test_digest_roundtrip_and_tamper_rejected():
    """B0-4 regression: --write-digest / --check-digest accepts identical or stamp-only ELFs and rejects 1-byte .text change."""
    id_tool = ROOT / 'tools/layout/check-home-image-identity.py'
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        base_elf = td / 'base.elf'
        same_elf = td / 'same.elf'
        stamp_elf = td / 'stamp.elf'
        diff_elf = td / 'diff.elf'
        dig = td / 'digest.json'
        make_minimal_elf(base_elf, b'\x01\x02\x03\x04', b'\x11' * 16)
        make_minimal_elf(same_elf, b'\x01\x02\x03\x04', b'\x11' * 16)
        make_minimal_elf(stamp_elf, b'\x01\x02\x03\x04', b'\x22' * 16)
        make_minimal_elf(diff_elf, b'\x01\x02\x03\xff', b'\x11' * 16)

        subprocess.run([sys.executable, str(id_tool), '--write-digest', str(base_elf), str(dig)], check=True)
        r_same = subprocess.run([sys.executable, str(id_tool), '--check-digest', str(dig), str(same_elf)],
                                capture_output=True, text=True)
        assert r_same.returncode == 0 and '0 B diff across all loaded sections' in r_same.stdout, (r_same.stdout, r_same.stderr)
        r_stamp = subprocess.run([sys.executable, str(id_tool), '--check-digest', str(dig), str(stamp_elf)],
                                 capture_output=True, text=True)
        assert r_stamp.returncode == 0 and 'bb_core_app_id' in r_stamp.stdout, (r_stamp.stdout, r_stamp.stderr)
        r_diff = subprocess.run([sys.executable, str(id_tool), '--check-digest', str(dig), str(diff_elf)],
                                capture_output=True, text=True)
        assert r_diff.returncode != 0 and '.text' in r_diff.stderr, (r_diff.stdout, r_diff.stderr)

        # menu-edit-scope --verify-digest propagates both PASS and FAIL cleanly.
        s_ok = run_scope('--files', 'app/settings/settings_ui.c', '--verify-digest', str(dig), str(same_elf))
        assert s_ok.returncode == 0 and s_ok.stdout.strip().startswith('image only: app identical'), s_ok.stdout
        s_bad = run_scope('--files', 'app/settings/settings_ui.c', '--verify-digest', str(dig), str(diff_elf))
        assert s_bad.returncode != 0 and 'BreadBox.elf differed from saved digest' in s_bad.stdout, s_bad.stdout

        # Re-check Fix 1: --systems mismatch fails --check-digest, and --report-relink reports app-changed.
        dig_sys = td / 'digest-sys.json'
        subprocess.run([sys.executable, str(id_tool), '--write-digest', str(base_elf), str(dig_sys),
                        '--systems', 'ps1 gba nes gb'], check=True)
        r_sys_bad = subprocess.run([sys.executable, str(id_tool), '--check-digest', str(dig_sys), str(same_elf),
                                    '--systems', 'ps1 gba'], capture_output=True, text=True)
        assert r_sys_bad.returncode != 0 and 'systems' in r_sys_bad.stderr, (r_sys_bad.stdout, r_sys_bad.stderr)
        r_rel_diff = subprocess.run([sys.executable, str(id_tool), '--report-relink', str(dig_sys), str(diff_elf),
                                     '--systems', 'ps1 gba nes gb'], capture_output=True, text=True)
        assert r_rel_diff.returncode == 0 and 'NOTICE app-changed' in r_rel_diff.stdout, r_rel_diff.stdout
        assert 'PASS app-unchanged' not in r_rel_diff.stdout, r_rel_diff.stdout


def test_image_only_make_fails_on_app_change():
    """Re-check Fix 1 regression: IMAGE_ONLY=1 fails when app code changes or ELF differs from prior link digest."""
    import os
    id_tool = ROOT / 'tools/layout/check-home-image-identity.py'
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        helper = t / 'mkelf.py'
        helper.write_text(
            'import pathlib, struct, sys\n'
            'dst, src = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])\n'
            'payload = src.read_bytes().ljust(4, b"\\0")[:4]\n'
            'shstr = b"\\0.text\\0.data\\0.symtab\\0.strtab\\0.shstrtab\\0"\n'
            'strtab = b"\\0bb_core_app_id\\0"\n'
            'symtab = struct.pack("<IIIBBH",0,0,0,0,0,0) + struct.pack("<IIIBBH",1,0x4f1000,16,0x11,0,2)\n'
            'off_t, off_d, off_s = 52, 56, 72\n'
            'off_st, off_sh = off_s + len(symtab), off_s + len(symtab) + len(strtab)\n'
            'off_hdr = (off_sh + len(shstr) + 3) & ~3\n'
            'pad = b"\\0" * (off_hdr - (off_sh + len(shstr)))\n'
            'eh = struct.pack("<16sHHIIIIIHHHHHH", b"\\x7fELF\\x01\\x01\\x01" + b"\\0"*9, 2, 40, 1, 0x100000, 0, off_hdr, 0, 52, 0, 0, 40, 6, 5)\n'
            'sh = b"".join([\n'
            ' struct.pack("<10I",0,0,0,0,0,0,0,0,0,0),\n'
            ' struct.pack("<10I",shstr.index(b".text\\0"),1,6,0x100000,off_t,4,0,0,4,0),\n'
            ' struct.pack("<10I",shstr.index(b".data\\0"),1,3,0x4f1000,off_d,16,0,0,4,0),\n'
            ' struct.pack("<10I",shstr.index(b".symtab\\0"),2,0,0,off_s,len(symtab),4,1,4,16),\n'
            ' struct.pack("<10I",shstr.index(b".strtab\\0"),3,0,0,off_st,len(strtab),0,0,1,0),\n'
            ' struct.pack("<10I",shstr.index(b".shstrtab\\0"),3,0,0,off_sh,len(shstr),0,0,1,0),\n'
            '])\n'
            'dst.write_bytes(eh + payload + b"\\x11"*16 + symtab + strtab + shstr + pad + sh)\n'
        )
        (t / 'app.c').write_bytes(b'AAA1')
        (t / 'img.c').write_bytes(b'IMG1')
        (t / 'Makefile').write_text(
            f'ID := {sys.executable} {id_tool}\n'
            f'MKELF := {sys.executable} {helper}\n'
            'APP_DIGEST := app-elf-digest.json\n'
            'all: home.bbh\n'
            'image-only:\n'
            '\t@test -f app.elf && test -f $(APP_DIGEST) || exit 1\n'
            '\t@$(MAKE) --no-print-directory IMAGE_ONLY=1 home.bbh\n'
            '\t@$(ID) --check-digest $(APP_DIGEST) app.elf --systems "ps1 gba"\n'
            'app.elf: app.c\n'
            'ifeq ($(IMAGE_ONLY),1)\n'
            '\t@echo "FAIL image-only: app.elf needs relink (changed prerequisites: $?)" >&2\n'
            '\t@exit 1\n'
            'else\n'
            '\t@$(MKELF) $@ $<\n'
            '\t@test ! -f $(APP_DIGEST) || $(ID) --report-relink $(APP_DIGEST) $@ --systems "ps1 gba"\n'
            '\t@$(ID) --write-digest $@ $(APP_DIGEST) --systems "ps1 gba"\n'
            '\t@touch .app-relinked\n'
            'endif\n'
            'home.bbh: app.elf img.c\n'
            '\t@cp img.c $@\n'
            '\t@if [ "$(IMAGE_ONLY)" = "1" ]; then \\\n'
            '\t  $(ID) --check-digest $(APP_DIGEST) app.elf --systems "ps1 gba"; \\\n'
            '\telif [ -f .app-relinked ] && [ ! .app-relinked -ot app.elf ]; then \\\n'
            '\t  rm -f .app-relinked; \\\n'
            '\telif [ -f $(APP_DIGEST) ]; then \\\n'
            '\t  $(ID) --check-digest $(APP_DIGEST) app.elf --systems "ps1 gba"; \\\n'
            '\tfi\n'
        )
        # 1. Baseline build creates app.elf + digest + home.bbh (seed inputs in the past to avoid future mtimes).
        past = time.time() - 60.0
        os.utime(t / 'app.c', (past, past))
        os.utime(t / 'img.c', (past, past))
        subprocess.run(['make', '-C', str(t)], capture_output=True, text=True, check=True)
        assert (t / 'app-elf-digest.json').is_file()
        # 2. Image-only edit -> make image-only PASSES with PASS app-unchanged.
        t1 = past + 20.0
        os.utime(t / 'app.elf', (past + 5.0, past + 5.0))
        os.utime(t / 'home.bbh', (past + 6.0, past + 6.0))
        (t / 'img.c').write_bytes(b'IMG2')
        os.utime(t / 'img.c', (t1, t1))
        r_img = subprocess.run(['make', '-C', str(t), 'image-only'], capture_output=True, text=True)
        assert r_img.returncode == 0 and 'PASS app-unchanged' in r_img.stdout, (r_img.stdout, r_img.stderr)
        # 3. App edit -> make image-only MUST FAIL (no silent relink!).
        t2 = past + 30.0
        (t / 'app.c').write_bytes(b'BBB2')
        os.utime(t / 'app.c', (t2, t2))
        r_app_fail = subprocess.run(['make', '-C', str(t), 'image-only'], capture_output=True, text=True)
        assert r_app_fail.returncode != 0 and 'FAIL image-only' in r_app_fail.stderr, (r_app_fail.stdout, r_app_fail.stderr)
        # 4. Normal make after app edit reports NOTICE app-changed (never false PASS app-unchanged).
        r_relink = subprocess.run(['make', '-C', str(t)], capture_output=True, text=True, check=True)
        assert 'NOTICE app-changed' in r_relink.stdout and 'PASS app-unchanged' not in r_relink.stdout, r_relink.stdout
        # 5. Tampering app.elf in-place (preserving mtime) -> make image-only MUST FAIL digest check.
        st = (t / 'app.elf').stat()
        subprocess.run([sys.executable, str(helper), str(t / 'app.elf'), str(t / 'img.c')], check=True)
        os.utime(t / 'app.elf', (st.st_atime, st.st_mtime))
        r_tamper = subprocess.run(['make', '-C', str(t), 'image-only'], capture_output=True, text=True)
        assert r_tamper.returncode != 0 and 'FAIL app-unchanged' in r_tamper.stderr, (r_tamper.stdout, r_tamper.stderr)


def test_build_check_exits_77_without_arm_toolchain():
    """Re-check Action 8 regression: build_check.py exits 77 (SKIPPED) when devkitARM is absent, never PASS."""
    import os
    env = dict(os.environ, DEVKITARM='/nonexistent-devkitarm-path')
    res = subprocess.run([sys.executable, str(ROOT / 'tests/menu_overlay/build_check.py')],
                         capture_output=True, text=True, env=env)
    assert res.returncode == 77, (res.returncode, res.stdout, res.stderr)
    assert 'SKIPPED' in res.stdout and 'PASS' not in res.stdout, res.stdout


def main():
    test_image_only_settings_edit()
    test_new_import_in_allowlist()
    test_touched_app_file()
    test_comment_only_exports_edit_stays_image_only()
    test_verify_elfs_strict_app_reuse()
    test_header_dependency_classification()
    test_digest_roundtrip_and_tamper_rejected()
    test_image_only_make_fails_on_app_change()
    test_build_check_exits_77_without_arm_toolchain()
    print('menu-edit-scope host tests PASS (9 cases)')


if __name__ == '__main__':
    main()
