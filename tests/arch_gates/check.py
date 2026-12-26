#!/usr/bin/env python3
"""Controls for the size gate and the two ratchets, run against small throwaway source trees.

Each gate must pass on a clean tree and refuse the exact thing it exists for; --update must lower
a stored value and refuse to raise one. Also runs the three gates on the real tree.
"""
import contextlib
import hashlib
import importlib.util
import io
import sys
import tempfile
from pathlib import Path

REAL = Path(__file__).resolve().parents[2]
ARCH = REAL / 'tools/architecture'

_MODULES = {}


def _load_tool(script):
    """Import one architecture tool once; they read their options from sys.argv."""
    mod = _MODULES.get(script)
    if mod is None:
        if str(ARCH) not in sys.path:
            sys.path.insert(0, str(ARCH))
        spec = importlib.util.spec_from_file_location(script[:-3], ARCH / script)
        mod = importlib.util.module_from_spec(spec)
        sys.modules.setdefault(spec.name, mod)
        spec.loader.exec_module(mod)
        _MODULES[script] = mod
    return mod


def gate(script, root, *flags):
    """Run one architecture tool in this process; return (exit code, combined output).

    Running the tools in-process keeps the suite fast; every control still observes exactly what
    the tool prints and the exit code main() returns.
    """
    mod = _load_tool(script)
    out, err = io.StringIO(), io.StringIO()
    old_argv = sys.argv
    sys.argv = [str(ARCH / script), '--root', str(root), *flags]
    try:
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            try:
                rc = mod.main()
            except SystemExit as exc:
                rc = exc.code if exc.code is not None else 0
    finally:
        sys.argv = old_argv
    return (0 if rc is None else int(rc)), out.getvalue() + err.getvalue()


def put(root, rel, text):
    p = Path(root) / rel
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(text)


def body(n):
    return 'int v;\n' * n


def func(name, n):
    return f'int {name}(int a)\n{{\n' + '\ta++;\n' * (n - 3) + '}\n'


def expect(cond, what, out=''):
    if not cond:
        print(f'FAIL {what}\n{out}')
        sys.exit(1)
    print(f'ok   {what}')


def size_gate(root):
    put(root, 'app/big.c', body(1501))
    put(root, 'app/ok.c', body(1350) + func('fits', 150))
    put(root, 'app/inc_user.c', '#include "inc/part.inc"\n' + body(100))
    put(root, 'app/inc/part.inc', body(1450))
    put(root, 'app/long.c', '/* } { */\nstatic const char *s = "}{";\n' + func('long_one', 151) + 'struct t { int x; } y = { 1 };\n')
    put(root, 'systems/nes/core/vendor.c', body(9000))
    put(root, 'core/other/vendor.c', body(9000))
    put(root, 'gba-core/vendor.c', body(9000))
    put(root, 'core/plugins/gpu_pica/gpu.c', body(1600))
    put(root, 'include/breadbox/a.h', 'extern "C" {\n' + func('hdr', 160) + '}\n')
    rc, out = gate('size-gate.py', root, '--list')
    expect('app/big.c' in out and 'app/inc_user.c' in out, 'files over 1,500 are found, .inc counted into its includer', out)
    expect('app/ok.c' not in out and 'fits' not in out, 'exactly 1,500 lines and 150 lines pass', out)
    expect('app/long.c::long_one' in out and '151' in out and 'long.c' not in out.replace('long.c::long_one', ''), 'one long function, braces in strings and comments ignored', out)
    expect('include/breadbox/a.h::hdr' in out, 'a function inside extern "C" is found', out)
    expect('vendor.c' not in out and 'gpu_pica/gpu.c' in out, 'vendored trees are skipped, gpu_pica is scanned', out)
    expect('app/inc/part.inc' not in out, 'an included .inc is not a unit of its own', out)
    expect(gate('size-gate.py', root)[0] == 1, 'no exceptions file: fails')
    expect(gate('size-gate.py', root, '--update')[0] == 0, '--update creates the list')
    expect(gate('size-gate.py', root)[0] == 0, 'frozen offenders pass')
    put(root, 'app/big.c', body(1502))
    rc, out = gate('size-gate.py', root)
    expect(rc == 1 and 'GREW' in out, 'a grown exception fails', out)
    expect(gate('size-gate.py', root, '--update')[0] == 1, '--update refuses to raise an entry')
    put(root, 'app/big.c', body(1501))
    put(root, 'app/new.c', body(1700))
    rc, out = gate('size-gate.py', root)
    expect(rc == 1 and 'NEW' in out and 'app/new.c' in out, 'a new offender fails', out)
    expect(gate('size-gate.py', root, '--update')[0] == 1, '--update refuses to add an offender')
    (Path(root) / 'app/new.c').unlink()
    put(root, 'app/long.c', func('long_one', 160))
    rc, out = gate('size-gate.py', root)
    expect(rc == 1 and 'GREW' in out and 'long_one' in out, 'a function that grew fails', out)
    put(root, 'app/inc/part.inc', body(1420))
    put(root, 'app/long.c', func('long_one', 151))
    rc, out = gate('size-gate.py', root)
    expect(rc == 0 and 'smaller' in out, 'an exception that shrank but still offends passes with a note', out)
    put(root, 'app/long.c', func('long_one', 120))
    rc, out = gate('size-gate.py', root)
    expect(rc == 1 and 'STALE' in out, 'an exception that no longer offends fails (the list only shrinks)', out)
    expect(gate('size-gate.py', root, '--update')[0] == 0, '--update removes it')
    expect(gate('size-gate.py', root)[0] == 0, 'clean after --update')


def count_gates(root):
    m = 'UI_METRIC_'   # built here so no source line of the repo carries a numbered name
    put(root, 'app/a.c', f'int a = {m}12 + {m}3;\nint b = {m}NAME;\n')
    put(root, 'include/breadbox/ui_style.h', f'#define {m}12 12\n#define {m}3 3\n')
    expect(gate('ui-metric-ratchet.py', root)[0] == 1, 'no count file: fails')
    expect(gate('ui-metric-ratchet.py', root, '--update')[0] == 0, 'ui-metric --update creates the count')
    expect((Path(root) / 'tools/architecture/ui-metric.count').read_text() == '2\n', 'the style header is not counted')
    expect(gate('ui-metric-ratchet.py', root)[0] == 0, 'same count passes')
    put(root, 'app/b.c', f'int c = {m}7;\n')
    rc, out = gate('ui-metric-ratchet.py', root)
    expect(rc == 1 and 'app/a.c' in out, 'a new use fails', out)
    expect(gate('ui-metric-ratchet.py', root, '--update')[0] == 1, '--update refuses to raise the count')
    (Path(root) / 'app/b.c').unlink()
    put(root, 'app/a.c', 'int a;\n')
    expect(gate('ui-metric-ratchet.py', root)[0] == 0, 'a lower count passes')
    expect(gate('ui-metric-ratchet.py', root, '--update')[0] == 0, '--update lowers it')
    expect((Path(root) / 'tools/architecture/ui-metric.count').read_text() == '0\n', 'the lowered count is stored')

    reader = 'from pathlib import Path\ns = Path("app/x.c").read_text()\nbody = s[s.index("{"):s.index("}")]\n'
    put(root, 'tests/t1/check.py', reader)
    put(root, 'tests/t2/check.py', 'import subprocess\nsubprocess.run(["make"])\n')
    put(root, 'tests/t3/check.py', 'from pathlib import Path\nx = Path("tests/data.txt").read_text().count("a")\n')
    put(root, 'tests/arch_gates/check.py', reader)
    rc, out = gate('test-text-ratchet.py', root, '--list')
    expect(out.splitlines()[0] == 'tests/t1/check.py' and 'tests/t2' not in out and 'tests/t3' not in out
           and 'arch_gates' not in out, 'only tests that read production source and slice it are counted', out)
    expect(gate('test-text-ratchet.py', root, '--update')[0] == 0, 'text ratchet --update creates the count')
    expect(gate('test-text-ratchet.py', root)[0] == 0, 'same count passes')
    put(root, 'tests/t4/check.py', reader)
    expect(gate('test-text-ratchet.py', root)[0] == 1, 'another source-reading test fails')
    expect(gate('test-text-ratchet.py', root, '--update')[0] == 1, '--update refuses to raise the count')


def system_ui_guard(root):
    base = (
        'static const bb_pause_row pause_rows[] = {\n'
        '    {.label = "Fast forward"},\n'
        '};\n'
        'void run_x(char *error, size_t cap) {\n'
        '    /* bb_pause_notice("ignored comment"); */\n'
        '    // ui_confirm_ok("ignored line comment", "x", true);\n'
        '    log_printf("sys: diagnostic log message\\n");\n'
        '#ifdef BB_DEV_REMOTE\n'
        '    bb_pause_notice("dev only text");\n'
        '#endif\n'
        '#if 0\n'
        '    ui_confirm_ok("dead branch", "ignored", true);\n'
        '#endif\n'
        '    bb_pause_notice("Existing legacy notice.");\n'
        '}\n'
    )
    put(root, 'systems/foo/sys_foo.c', base)
    put(root, 'systems/foo/core/vendor.c', 'void v(void){ ui_confirm_ok("vendor", "ignored", true); }\n')
    expect(gate('system-ui-guard.py', root)[0] == 1, 'system-ui-guard: no baseline fails')
    expect(gate('system-ui-guard.py', root, '--update')[0] == 0, 'system-ui-guard: --update creates baseline')
    rc, out = gate('system-ui-guard.py', root, '--list')
    expect('ignored' not in out and 'dev only' not in out and 'vendor' not in out and 'diagnostic' not in out,
           'system-ui-guard: comments, logs, dev flags and vendored cores ignored', out)
    expect('pause-row:Fast forward' in out and 'ui-string:bb_pause_notice:Existing legacy notice.' in out,
           'system-ui-guard: existing pause row and notice recorded', out)
    # Line-number stability: adding unrelated lines must not break the baseline
    put(root, 'systems/foo/sys_foo.c', '\n\nstatic int helper(void){ return 1; }\n\n' + base)
    expect(gate('system-ui-guard.py', root)[0] == 0, 'system-ui-guard: line-number shift still passes')
    # Adding a new notice fails with the one-sentence fix hint and --update refuses growth
    put(root, 'systems/foo/sys_foo.c', base + 'void extra(void){ bb_pause_notice("Brand new drift."); }\n')
    rc, out = gate('system-ui-guard.py', root)
    expect(rc == 1 and 'put the words in the shared text file and declare the row in the descriptor' in out,
           'system-ui-guard: new notice fails with fix hint', out)
    expect(gate('system-ui-guard.py', root, '--update')[0] == 1, 'system-ui-guard: --update refuses growth')
    # Bypass via file-local const char array must also fail
    put(root, 'systems/foo/sys_foo.c', base + 'static const char s[] BB_MENU_CONST = "Hidden string."; void e(void){ bb_pause_notice(s); }\n')
    rc, out = gate('system-ui-guard.py', root)
    expect(rc == 1 and 'Hidden string.' in out, 'system-ui-guard: const char indirection caught', out)
    # Removing an item without shrinking the baseline fails as STALE; --update shrinks and passes
    put(root, 'systems/foo/sys_foo.c', 'static const bb_pause_row pause_rows[] = {{.label = "Fast forward"}};\n')
    rc, out = gate('system-ui-guard.py', root)
    expect(rc == 1 and 'STALE' in out, 'system-ui-guard: vanished item fails as STALE', out)
    expect(gate('system-ui-guard.py', root, '--update')[0] == 0, 'system-ui-guard: --update shrinks baseline')
    expect(gate('system-ui-guard.py', root)[0] == 0, 'system-ui-guard: clean after shrink')
    # Macro strings, string tables, sink-consumed returned strings and descriptor names are
    # recorded; a log-only macro and an unshown table are not.
    put(root, 'systems/foo/sys_foo.c',
        'static const bb_pause_row pause_rows[] = {\n'
        '    {.label = "Fast forward"},\n'
        '};\n'
        '#define FOO_MSG "Macro words here."\n'
        '#define FOO_LOG "Log only words."\n'
        'static const char *const foo_table[] = {"One table", "Two tables"};\n'
        'static const char *const foo_unused[] = {"Unused table words"};\n'
        'static const char *why_foo(void){ return "A returned reason."; }\n'
        'void f1(void){ bb_pause_notice(FOO_MSG); }\n'
        'void f2(void){ log_printf(FOO_LOG); }\n'
        'void f3(void){ bb_pause_notice(foo_table[0]); }\n'
        'void f4(void){ bb_pause_notice(why_foo()); }\n'
        'const bb_system_t bb_system_foo = {.id = "foo", .name = "Foo System", .short_name = "FS"};\n')
    (Path(root) / 'tools/architecture/system-ui-baseline.json').unlink()
    expect(gate('system-ui-guard.py', root, '--update')[0] == 0, 'system-ui-guard: --update records the new constructs')
    rc, out = gate('system-ui-guard.py', root, '--list')
    expect('ui-string:bb_pause_notice:Macro words here.' in out
           and 'ui-string:bb_pause_notice:One table' in out and 'ui-string:bb_pause_notice:Two tables' in out
           and 'return-string:why_foo:A returned reason.' in out
           and 'system-name:Foo System' in out and 'system-short_name:FS' in out,
           'system-ui-guard: macro string, table strings, returned string and descriptor names recorded', out)
    expect('Log only words.' not in out and 'Unused table words' not in out
           and 'system-name:foo' not in out,
           'system-ui-guard: log-only macro, unused table and .id not recorded', out)
    # A `const char *` helper keys its prose emissions without any same-file consumer; a
    # `char **` out-parameter write is keyed; internal keys, single words and empty writes are not.
    put(root, 'systems/foo/sys_foo.c',
        'static const char *why_helper(void){ return "An unseen helper reason."; }\n'
        'static const char *why_key(void){ return "internal_key_name"; }\n'
        'static const char *why_short(void){ return "Hidden"; }\n'
        'static bool why_out(const char **out){ *out = "An out reason."; return true; }\n'
        'static bool why_out_none(const char **out){ *out = NULL; return false; }\n')
    (Path(root) / 'tools/architecture/system-ui-baseline.json').unlink()
    expect(gate('system-ui-guard.py', root, '--update')[0] == 0, 'system-ui-guard: --update records the helper constructs')
    rc, out = gate('system-ui-guard.py', root, '--list')
    expect('return-string:why_helper:An unseen helper reason.' in out
           and 'return-string:why_out:An out reason.' in out,
           'system-ui-guard: unseen helper and char** out-parameter writes recorded', out)
    expect('internal_key_name' not in out and 'Hidden' not in out,
           'system-ui-guard: internal key and single-word helper emissions not recorded', out)
    # A same-file wrapper that passes its parameter to a tracked call keys the literals its call
    # sites hand to that parameter; text into a parameter the wrapper drops is not keyed, and a
    # re-worded or new call site fails even though the wrapper's own call is baselined.
    wrapper_src = (
        'static void say(const char *t){ bb_pause_notice(t); }\n'
        'static void mix(const char *shown, const char *dropped){ bb_pause_notice(shown); }\n'
        'static void err_new(const char *t){ snprintf(error, 64, "%s", t); }\n')
    put(root, 'systems/foo/sys_foo.c', wrapper_src
        + 'void f1(void){ say("Brand new words."); }\n'
          'void f2(void){ mix("Shown words", "Ignored words"); }\n'
          'void f3(void){ err_new("A failure happened"); }\n'
          'void f4(void){ err_new("Hidden"); }\n'
          'void f5(void){ err_new("sdmc:/data/file.bin"); }\n')
    (Path(root) / 'tools/architecture/system-ui-baseline.json').unlink()
    expect(gate('system-ui-guard.py', root, '--update')[0] == 0, 'system-ui-guard: --update records wrapper call-site text')
    rc, out = gate('system-ui-guard.py', root, '--list')
    expect('ui-string:say:Brand new words.' in out
           and 'ui-string:mix:Shown words' in out
           and 'ui-string:err_new:A failure happened' in out,
           'system-ui-guard: literals handed to a reached wrapper parameter are keyed', out)
    expect('Ignored words' not in out and 'Hidden' not in out and 'sdmc:/data/file.bin' not in out,
           'system-ui-guard: a dropped parameter, a single word and a path are not keyed', out)
    put(root, 'systems/foo/sys_foo.c', wrapper_src
        + 'void f1(void){ say("Brand new words."); }\n'
          'void f1b(void){ say("Totally different words."); }\n'
          'void f2(void){ mix("Shown words", "Ignored words"); }\n'
          'void f3(void){ err_new("A failure happened"); }\n'
          'void f4(void){ err_new("Hidden"); }\n'
          'void f5(void){ err_new("sdmc:/data/file.bin"); }\n')
    rc, out = gate('system-ui-guard.py', root)
    expect(rc == 1 and 'ui-string:say:Totally different words.' in out,
           'system-ui-guard: a new wrapper call site with new text fails', out)
    put(root, 'systems/foo/sys_foo.c', wrapper_src
        + 'void f1(void){ say("Completely different words."); }\n'
          'void f2(void){ mix("Shown words", "Ignored words"); }\n'
          'void f3(void){ err_new("A failure happened"); }\n'
          'void f4(void){ err_new("Hidden"); }\n'
          'void f5(void){ err_new("sdmc:/data/file.bin"); }\n')
    rc, out = gate('system-ui-guard.py', root)
    expect(rc == 1 and 'ui-string:say:Completely different words.' in out
           and 'ui-string:say:Brand new words.' in out,
           'system-ui-guard: re-wording a wrapper call site fails as new plus stale', out)
    # A backslash-continued string literal is spliced the way C splices it: the joined text is
    # keyed, both through a direct literal and through a #define body; a non-prose splice into an
    # error buffer is not keyed; a continued non-directive line does not confuse parsing.
    put(root, 'systems/foo/sys_foo.c',
        'int x = 1 \\\n+ 2;\n'
        '#define MSG "More words \\\ncontinued here"\n'
        'void f1(void){ bb_pause_notice("New words \\\ncontinued here"); }\n'
        'void f2(void){ bb_pause_notice(MSG); }\n'
        'void f3(void){ snprintf(error, 64, "sdmc:/long\\\npath/file.bin"); }\n')
    (Path(root) / 'tools/architecture/system-ui-baseline.json').unlink()
    expect(gate('system-ui-guard.py', root, '--update')[0] == 0, 'system-ui-guard: --update records spliced literals')
    rc, out = gate('system-ui-guard.py', root, '--list')
    expect('ui-string:bb_pause_notice:New words continued here' in out
           and 'ui-string:bb_pause_notice:More words continued here' in out,
           'system-ui-guard: backslash-continued literals are spliced and keyed', out)
    expect('sdmc:/long' not in out and 'path/file.bin' not in out,
           'system-ui-guard: a non-prose splice into an error buffer is not keyed', out)
    expect(gate('system-ui-guard.py', root)[0] == 0,
           'system-ui-guard: continued lines and spliced literals pass after recording', out)
    # A rename of a menu-model variable: the failure points at --rekey, --update refuses, --rekey accepts.
    put(root, 'systems/foo/sys_foo.c',
        'const bb_settings_ops foo_ops = {1};\n'
        'void f1(void){ bb_pause_notice("Keep this notice."); }\n')
    (Path(root) / 'tools/architecture/system-ui-baseline.json').unlink()
    expect(gate('system-ui-guard.py', root, '--update')[0] == 0, 'system-ui-guard: seed baseline for the rekey controls')
    put(root, 'systems/foo/sys_foo.c',
        'const bb_settings_ops foo_ops2 = {1};\n'
        'void f1(void){ bb_pause_notice("Keep this notice."); }\n')
    rc, out = gate('system-ui-guard.py', root)
    expect(rc == 1 and '--rekey' in out, 'system-ui-guard: a renamed menu-model fails pointing at --rekey', out)
    rc, out = gate('system-ui-guard.py', root, '--update')
    expect(rc == 1 and '--rekey' in out, 'system-ui-guard: --update refuses a rename and points at --rekey', out)
    expect(gate('system-ui-guard.py', root, '--rekey')[0] == 0, 'system-ui-guard: --rekey accepts the rename')
    expect(gate('system-ui-guard.py', root)[0] == 0, 'system-ui-guard: clean after the rename rekey')
    base_path = Path(root) / 'tools/architecture/system-ui-baseline.json'
    base_text = base_path.read_text()
    expect('foo_ops2' in base_text and 'foo_ops"' not in base_text,
           'system-ui-guard: --rekey rewrote the key in the baseline', base_text)
    # Moving the notice to another file is a rename for --rekey.
    put(root, 'systems/foo/sys_foo.c', 'const bb_settings_ops foo_ops2 = {1};\n')
    put(root, 'systems/foo/sys_foo2.c', 'void f9(void){ bb_pause_notice("Keep this notice."); }\n')
    expect(gate('system-ui-guard.py', root, '--rekey')[0] == 0, 'system-ui-guard: --rekey accepts a move between files')
    expect(gate('system-ui-guard.py', root)[0] == 0, 'system-ui-guard: clean after the move rekey')
    # An addition disguised as a rename: --rekey refuses and the baseline stays byte-identical.
    put(root, 'systems/foo/sys_foo.c',
        'const bb_settings_ops foo_ops3 = {1};\n'
        'void f9b(void){ bb_pause_notice("Brand new drift."); }\n')
    before = hashlib.sha256(base_path.read_bytes()).hexdigest()
    rc, out = gate('system-ui-guard.py', root, '--rekey')
    after = hashlib.sha256(base_path.read_bytes()).hexdigest()
    expect(rc == 1 and before == after,
           'system-ui-guard: --rekey refuses an addition disguised as a rename, baseline byte-identical', out)
    expect(gate('system-ui-guard.py', root)[0] == 1, 'system-ui-guard: the disguised addition still fails the check')
    (Path(root) / 'systems/foo/sys_foo2.c').unlink()


def menu_conformance(root):
    en_txt = (
        '# shared text\n'
        'foo.screen_size=Picture size.\n'
        'foo.screen_size.original=Original size.\n'
        'foo.screen_size.fit=Fit screen.\n'
        'foo.smoothing=Pixel smoothing.\n'
        'foo.show_fps=Speed counter.\n'
        'foo.rewind=Rewind history.\n'
        'foo.buttons=Button mappings.\n'
        'foo.cheats=Cheat codes.\n'
    )
    sys_clean = (
        'static const char *const sizes[] = {"Original", "Fit"};\n'
        'static const bb_setting_desc settings[] = {\n'
        '  {.key="screen_size",.label="Screen size",.values=sizes,.kind=BB_SET_CHOICE,.category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL,.nvalues=2,.desc_key="foo.screen_size"},\n'
        '  {.key="filter",.label="Smoothing",.kind=BB_SET_TOGGLE,.category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL,.desc_key="foo.smoothing"},\n'
        '  {.key="show_fps",.label="FPS counter",.kind=BB_SET_TOGGLE,.category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL,.desc_key="foo.show_fps"},\n'
        '  {.key="rewind",.label="Rewind",.kind=BB_SET_TOGGLE,.category=BB_CAT_SAVES,.models=BB_MODEL_ALL,.desc_key="foo.rewind"},\n'
        '  {.key="buttons",.label="Button mappings",.kind=BB_SET_ACTION,.category=BB_CAT_CONTROLS,.models=BB_MODEL_ALL,.desc_key="foo.buttons"},\n'
        '  {.key="cheats",.label="Cheats",.kind=BB_SET_ACTION,.category=BB_CAT_CHEATS,.models=BB_MODEL_ALL,.desc_key="foo.cheats"},\n'
        '};\n'
        'static const bb_package package = BB_PACKAGE_CARTON;\n'
        'const bb_system_t bb_system_foo = {\n'
        '  .abi=BB_SYSTEM_ABI,.id="foo",.name="Foo",.short_name="FOO",\n'
        '  .extensions=exts,.models=BB_MODEL_ALL,.budget={{1,1,1},{1,1,1}},\n'
        '  .package=&package,.save=&ops,.settings=settings,.nsettings=6,\n'
        '};\n'
    )
    put(root, 'assets/romfs/text/en.txt', en_txt)
    put(root, 'systems/foo/sys_foo.c', sys_clean)
    expect(gate('menu-conformance.py', root)[0] == 1, 'menu-conformance: missing baseline fails')
    expect(gate('menu-conformance.py', root, '--update')[0] == 0, 'menu-conformance: --update creates empty baseline')
    expect(gate('menu-conformance.py', root)[0] == 0, 'menu-conformance: clean system passes with 0 gaps')
    # Missing en.txt key is a hard error refused even by --update
    put(root, 'systems/foo/sys_foo.c', sys_clean.replace('foo.cheats', 'foo.missing_key'))
    rc, out = gate('menu-conformance.py', root)
    expect(rc == 1 and 'foo.missing_key' in out and 'put the words in the shared text file' in out,
           'menu-conformance: missing en.txt desc_key fails with fix hint', out)
    expect(gate('menu-conformance.py', root, '--update')[0] == 1, 'menu-conformance: --update refuses missing en.txt key')
    # Disallowed audio row fails and --update refuses growth
    put(root, 'systems/foo/sys_foo.c', sys_clean.replace(
        '{.key="cheats"', '{.key="audio",.label="Audio",.kind=BB_SET_TOGGLE,.category=BB_CAT_AUDIO,.models=BB_MODEL_ALL,.desc_key="foo.cheats"},\n  {.key="cheats"'
    ))
    rc, out = gate('menu-conformance.py', root)
    expect(rc == 1 and 'disallowed-row:audio' in out, 'menu-conformance: disallowed audio row fails', out)
    expect(gate('menu-conformance.py', root, '--update')[0] == 1, 'menu-conformance: --update refuses new gap')
    # Missing choice value slug fails
    put(root, 'systems/foo/sys_foo.c', sys_clean.replace('{"Original", "Fit"}', '{"Original", "Fit", "Stretch"}'))
    rc, out = gate('menu-conformance.py', root)
    expect(rc == 1 and 'foo.screen_size.stretch' in out, 'menu-conformance: missing choice slug fails', out)
    # Duplicate key in en.txt fails
    put(root, 'systems/foo/sys_foo.c', sys_clean)
    put(root, 'assets/romfs/text/en.txt', en_txt + 'foo.cheats=Duplicate.\n')
    rc, out = gate('menu-conformance.py', root)
    expect(rc == 1 and 'duplicate key' in out, 'menu-conformance: duplicate en.txt key fails', out)
    # Stale baseline check: record 1 gap, fix it, verify STALE then --update shrinks
    put(root, 'assets/romfs/text/en.txt', en_txt)
    (Path(root) / 'tools/architecture/menu-conformance-baseline.json').unlink()
    put(root, 'systems/foo/sys_foo.c', sys_clean.replace(',.desc_key="foo.cheats"', ''))
    expect(gate('menu-conformance.py', root, '--update')[0] == 0, 'menu-conformance: seed baseline with 1 gap')
    put(root, 'systems/foo/sys_foo.c', sys_clean)
    rc, out = gate('menu-conformance.py', root)
    expect(rc == 1 and 'STALE' in out, 'menu-conformance: fixed gap fails as STALE', out)
    expect(gate('menu-conformance.py', root, '--update')[0] == 0, 'menu-conformance: --update shrinks baseline')
    expect(gate('menu-conformance.py', root)[0] == 0, 'menu-conformance: clean after shrink')


with tempfile.TemporaryDirectory() as tmp:
    size_gate(Path(tmp) / 'size')
    count_gates(Path(tmp) / 'counts')
    system_ui_guard(Path(tmp) / 'sysui')
    menu_conformance(Path(tmp) / 'menuconf')
for s in ('size-gate.py', 'test-text-ratchet.py', 'ui-metric-ratchet.py', 'system-ui-guard.py', 'menu-conformance.py'):
    rc, out = gate(s, REAL)
    expect(rc == 0, f'{s} passes on the real tree', out)
print('architecture gate controls PASS')
