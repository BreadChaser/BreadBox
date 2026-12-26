#!/usr/bin/env python3
"""System UI guard: systems declare facts and capabilities; they do not define menus, dialogs or player text.

Scans authored C sources under systems/<id>/ (.c, .h, .inc; excluding vendored cores, tests and data)
and tracks existing system-owned UI exceptions in tools/architecture/system-ui-baseline.json.

Parsed constructs (every hit is keyed by file + stable semantic key, never line numbers):
  1. dialog:<fn>
     Calls to modal dialog, confirmation or system-owned presentation functions:
       ui_confirm_ok, ui_confirm_choice, ui_confirm_destructive, ui_confirm_destructive_action,
       ui_confirm_action, ui_confirm_yes_no, ui_confirm_pick_n, bb_pause_confirm,
       ui_page_present, video_present_vsync, ui_list_draw, ui_help_panel,
       ui_progress_draw, r15_draw_progress_screen, r15_bar_card_draw_cb
  2. ui-string:<fn>:<text>
      Player-visible string literals passed to any dialog function above, any notice/OSD function:
        bb_pause_notice, bb_pause_continue_note_set, emu_osd, emu_osd_alert,
        osd_push, menu_note, speed_say, message
      or formatted as player-facing prose into an error/notice buffer (snprintf/vsnprintf targeting
      error, err, err_buf, error_text, msg, notice, speed_note, fault_message).
      String literals behind file-local indirection are resolved to their text: `const char`
      bindings, and object-like `#define NAME "..."` string macros whose body is only string
      literal(s) (backslash-continued directive lines are joined, adjacent literals are
      concatenated, and a backslash followed by a newline inside a string literal is spliced the
      way C splices it: the backslash and the newline are deleted, so the joined text is what
      gets keyed).
      Macros are collected from the scanned file itself and from headers under
      the same systems/<id>/ directory that the file includes with #include "..." (recursively).
      A function-like `#define NAME(x) ...` macro passed to a tracked call keys the string
      literals in its body (prose only when the target is an snprintf error buffer); a macro
      whose body holds no literal is treated as a call whose result may be the text. A
      file-local `const char *const table[] = { "A", ... };` string table passed by index (or
      whole) to a tracked call keys every entry of the table.
      Call sites of a same-file wrapper
      — a function that passes one of its parameters to a tracked call — key the literals they
      hand to that parameter, keyed under the wrapper's own name, so text passed to the wrapper
      cannot drift from what the wrapper shows. Limits: a wrapper is resolved within the file
      that defines it, so a wrapper defined in one file and called from another (a shared .inc
      component) is not resolved, and a `#define` alias of a tracked call is not a wrapper.
  3. pause-row:<label>
     Entries declared in a bb_pause_row table inside systems/.
  4. setting-row:<key>:<label>
     Entries declared in a bb_setting_desc table inside systems/.
  5. menu-model:<type>:<name>
     System-owned menu/model definitions (bb_settings_ops, bb_cheat_ops).
  6. row-string:<field>:<text>
      Direct string literals (or file-local const char bindings) assigned to bb_settings_row fields
      (->label, ->section, ->notice).
  7. return-string:<fn>:<text>
      Strings a function defined in the same file emits to the player: the ternary branches of
      its `return` statements, literals written to its `*param` out-parameters, and the entries
      of a compound-literal table it returns. Keyed when the function is a `const char *`
      helper (under systems/ that return type is the convention for text a system shows, so its
      prose-like emissions are keyed without any same-file consumer), when a `char **` parameter
      of the function receives a literal, or when the function's result reaches a tracked
      player-facing call in the same file (a sink keys every emission). Emissions that are a
      single word, an internal key (hotkey_ff), an en.txt key name (ps1.bindings) or a data line
      (two or more '=') are not prose and stay unkeyed.
      Limits: a function-like macro template kept in a shared .inc is keyed only when the macro
      is defined in a file that includes the .inc (one level, no transitive chains); a literal
      stored through several variables or across several files still needs a real C parser.
  8. system-name:<text> and system-short-name:<text>
      .name / .short_name display names of a bb_system_t system descriptor.

Ignored constructs:
  - C/C++ comments (// and /* ... */)
  - Developer/test-only #if/#ifdef branches (#if 0, BB_DEV_REMOTE, BB_DEBUG_ARENA, BB_*_TEST,
    BB_UI_FIXTURES, BB_GBA_LUT_PROBE, BB_DISC_TIMING, BB_MOVE_TIMING, PSX3D_SIM)
  - Log, trace and debug output (log_printf, log_kept, printf, fprintf, dev_*, ui_trace*)
  - File paths, format-only templates, INI/JSON/config keys, #include lines, vendored cores and tests

Baseline rules (shrinking only; never reads git history):
  - Any new item or increased count fails with a one-sentence fix hint.
  - Any vanished item or lowered count also fails until removed with --update, so the baseline stays true.
  - --update rewrites the baseline ONLY when every item count is <= the stored baseline (refuses growth).
  - --rekey handles renames and moves: it rewrites the baseline ONLY when the multiset of item
    kinds and player-visible texts is unchanged per system — every new item pairs with exactly
    one vanished item of the same kind and the same player-visible text or row label (items
    whose key carries no text, menu-model and dialog, pair by kind). Anything else refuses and
    leaves the baseline byte-identical.

Usage:
  python3 tools/architecture/system-ui-guard.py             check against baseline
  python3 tools/architecture/system-ui-guard.py --summary   print per-system counts
  python3 tools/architecture/system-ui-guard.py --list      print every counted item
  python3 tools/architecture/system-ui-guard.py --update    shrink baseline (refuses any addition/increase)
  python3 tools/architecture/system-ui-guard.py --rekey     rekey baseline after a rename or move
"""
import argparse
import collections
import json
import multiprocessing
import os
import re
import sys
import types
from pathlib import Path

_SCAN_JOBS = ()

BASELINE_REL = 'tools/architecture/system-ui-baseline.json'
FIX_HINT = 'put the words in the shared text file and declare the row in the descriptor'

SKIP_DIRS = frozenset({'core', 'tests', 'data'})
SCAN_EXTS = frozenset({'.c', '.h', '.inc'})

# Developer/test-only preprocessor flags whose guarded code is never player-facing UI.
DEV_ONLY_FLAGS = frozenset({
    'BB_DEV_REMOTE',
    'BB_DEBUG_ARENA',
    'BB_QUICK_TEST',
    'BB_UI_FIXTURES',
    'BB_TEST_BIOS_LOAD',
    'BB_GBA_LUT_PROBE',
    'BB_DISC_TIMING',
    'BB_MOVE_TIMING',
    'BB_GB_MEM_TEST',
    'BB_BACKUP_RESTORE_TEST',
    'BB_CARD_POSTCARD_TEST',
    'BB_PS1_CARD_CLOSE_TEST',
    'BB_REWIND_CLOSE_TEST',
    'BB_GB_EMULATOR_TEST',
    'BB_NES_EMULATOR_TEST',
    'BB_SNES_EMULATOR_TEST',
    'BB_LOADER_EMULATOR_TEST',
    'BB_AUTOSAVE_TEST',
    'PSX3D_SIM',
})

DIALOG_FUNCS = frozenset({
    'ui_confirm_ok',
    'ui_confirm_choice',
    'ui_confirm_destructive',
    'ui_confirm_destructive_action',
    'ui_confirm_action',
    'ui_confirm_yes_no',
    'ui_confirm_pick_n',
    'bb_pause_confirm',
    'ui_page_present',
    'video_present_vsync',
    'ui_list_draw',
    'ui_help_panel',
    'ui_progress_draw',
    'r15_draw_progress_screen',
    'r15_bar_card_draw_cb',
})

NOTICE_FUNCS = frozenset({
    'bb_pause_notice',
    'bb_pause_continue_note_set',
    'emu_osd',
    'emu_osd_alert',
    'osd_push',
    'menu_note',
    'speed_say',
    'message',
})

UI_STRING_FUNCS = DIALOG_FUNCS | NOTICE_FUNCS

ERROR_FORMAT_FUNCS = frozenset({'snprintf', 'vsnprintf'})
ERROR_TARGET_VARS = frozenset({
    'error',
    'err',
    'err_buf',
    'error_text',
    'msg',
    'notice',
    'speed_note',
    'fault_message',
})

MENU_MODEL_TYPES = frozenset({'bb_settings_ops', 'bb_cheat_ops'})
ROW_STRING_FIELDS = frozenset({'label', 'section', 'notice'})

# C declaration keywords that indicate a prototype/definition rather than a call.
C_DECL_PREFIX = frozenset({
    'void', 'bool', 'int', 'unsigned', 'signed', 'char', 'short', 'long',
    'float', 'double', 'size_t', 'ssize_t', 'const', 'static', 'extern',
    'inline', 'struct', 'enum', 'typedef', 'PSX3D_COLD', 'BB_MENU_CODE',
    'u8', 'u16', 'u32', 'u64', 's8', 's16', 's32', 's64', 'uint32_t', 'int32_t',
})

TOKEN_RE = re.compile(
    r'(?P<str>"(?:\\(?:\r\n|\r|\n)|\\.|[^"\\])*")'
    r"|(?P<chr>'(?:\\(?:\r\n|\r|\n)|\\.|[^'\\\n])*')"
    r'|(?P<arrow>->)'
    r'|(?P<id>[A-Za-z_]\w*)'
    r'|(?P<num>0[xX][0-9a-fA-F]+[uUlL]*|\d+(?:\.\d*)?[fFuUlL]*)'
    r'|(?P<op>[{}()\[\].,;:=?&|!<>+\-*/%^~])'
)

DEV_FLAG_EXPR_RE = re.compile(r'\b([A-Za-z_]\w*)\b')

DEFINE_LINE_RE = re.compile(r'^#\s*define\s+([A-Za-z_]\w*)\s*(.*)$')
STR_LITERAL_RE = re.compile(r'"(?:\\(?:\r\n|\r|\n)|\\.|[^"\\])*"')
STRING_MACRO_BODY_RE = re.compile(r'(?:\s*"(?:\\.|[^"\\])*"\s*)+')
INCLUDE_LINE_RE = re.compile(r'^\s*#\s*include\s*"([^"]+)"\s*$')


_COMMENT_OR_STRING_RE = re.compile(
    r'//[^\n]*'                      # a line comment
    r'|/\*.*?(?:\*/|\Z)'             # a block comment; unterminated runs to the end
    r'|"(?:\\[\s\S]|[^"\\\n])*"?'    # a string literal; a backslash-newline splice crosses lines
    r"|'(?:\\[\s\S]|[^'\\\n])*'?",   # a character literal
    re.DOTALL)


def strip_comments(text):
    """Replace // and /* ... */ comments with spaces while keeping line breaks and strings.

    Comments are blanked in place; strings and character literals (including an unterminated one
    and a backslash-spliced multi-line one) are left exactly as they are, which is what the
    tokenizer downstream relies on.
    """
    out = []
    pos = 0
    for m in _COMMENT_OR_STRING_RE.finditer(text):
        s = m.group(0)
        if s[0] == '/':
            out.append(text[pos:m.start()])
            out.append(re.sub(r'[^\n]', ' ', s))
            pos = m.end()
    out.append(text[pos:])
    return ''.join(out)


def is_dev_only_condition(directive, expr):
    """True when a preprocessor #if/#ifdef/#elif branch is exclusively developer/test-only."""
    clean = expr.strip()
    if directive == 'ifdef':
        m = re.match(r'^([A-Za-z_]\w*)\b', clean)
        return bool(m and m.group(1) in DEV_ONLY_FLAGS)
    if directive in ('if', 'elif'):
        if clean == '0':
            return True
        if '!' in clean or '==' in clean and re.search(r'==\s*0\b', clean):
            return False
        if '||' in clean:
            parts = [p.strip() for p in clean.split('||')]
            return bool(parts) and all(is_dev_only_condition('if', p) for p in parts)
        ids = [tok for tok in DEV_FLAG_EXPR_RE.findall(clean) if tok != 'defined']
        return bool(ids) and any(tok in DEV_ONLY_FLAGS for tok in ids)
    return False


def filter_preprocessor(text):
    """Drop preprocessor directive lines and skip exclusively developer/test-only #if branches."""
    if '#' not in text:
        # No directives at all: every line is active. The loop below would only normalize line
        # endings, which the tokenizer ignores.
        return text
    out = []
    # Stack entries: [parent_active, branch_active, is_dev_branch]
    stack = []
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        line = lines[i]
        # Join backslash-continued preprocessor lines cleanly.
        stripped = line.lstrip()
        if stripped.startswith('#'):
            full = stripped
            while full.endswith('\\') and i + 1 < len(lines):
                i += 1
                full = full[:-1] + ' ' + lines[i].lstrip()
            m = re.match(r'^#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)$', full)
            if m:
                kind, expr = m.group(1), m.group(2)
                parent_active = all(frame[1] for frame in stack)
                if kind in ('ifdef', 'ifndef', 'if'):
                    dev = (kind != 'ifndef') and is_dev_only_condition(kind, expr)
                    stack.append([parent_active, parent_active and not dev, dev])
                elif kind == 'elif' and stack:
                    p_act, _, _ = stack[-1]
                    dev = is_dev_only_condition('elif', expr)
                    stack[-1] = [p_act, p_act and not dev, dev]
                elif kind == 'else' and stack:
                    p_act, _, prev_dev = stack[-1]
                    # If the #if branch was dev-only (skipped), its #else is production code (active).
                    stack[-1] = [p_act, p_act if prev_dev else p_act, False]
                elif kind == 'endif' and stack:
                    stack.pop()
            out.append('')
        else:
            active = all(frame[1] for frame in stack)
            out.append(line if active else '')
        i += 1
    return '\n'.join(out)


def decode_c_string(raw):
    """Unquote a C string literal into normalized display text."""
    body = raw[1:-1]
    # A backslash immediately followed by a newline is a line splice: C deletes both, so
    # "abc \\<newline>def" is the text "abc def".
    body = body.replace('\\\r\n', '').replace('\\\r', '').replace('\\\n', '')
    body = (body.replace('\\n', ' ')
                .replace('\\t', ' ')
                .replace('\\"', '"')
                .replace('\\\\', '\\'))
    return ' '.join(body.split())


def iter_defines(text):
    """Yield (name, body, function_like) for every #define in cleaned source text.

    Backslash-continued directive lines are joined exactly as the C preprocessor splices them;
    a body starting with '(' marks a function-like macro.
    """
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        stripped = lines[i].lstrip()
        if not stripped.startswith('#'):
            i += 1
            continue
        full = stripped
        while full.endswith('\\') and i + 1 < len(lines):
            i += 1
            full = full[:-1] + ' ' + lines[i].lstrip()
        i += 1
        m = DEFINE_LINE_RE.match(full)
        if not m:
            continue
        name, rest = m.group(1), m.group(2)
        if rest.lstrip().startswith('('):
            yield name, rest.lstrip(), True
        else:
            yield name, rest.strip(), False


def collect_macro_strings(text):
    """Map object-like `#define NAME "..."` string macros in preprocessed-cleaned source text.

    Only macros whose body is one or more string literals are collected; backslash-continued
    directive lines are joined and adjacent literals concatenated exactly as the C preprocessor
    and the tokenizer treat them. Function-like macros and code bodies are skipped.
    """
    macros = {}
    for name, body, is_func in iter_defines(text):
        if is_func or not STRING_MACRO_BODY_RE.fullmatch(body):
            continue
        parts = [decode_c_string(lit) for lit in STR_LITERAL_RE.findall(body)]
        macros[name] = ' '.join(p for p in parts if p)
    return macros


def collect_func_macro_strings(text):
    """Map function-like `#define NAME(x) ...` macros to the literal texts in their bodies.

    Parameter substitution is not followed: every string literal in the body is a candidate the
    call site keys (prose-filtered). Macros whose body holds no string literal are not collected.
    """
    macros = {}
    for name, body, is_func in iter_defines(text):
        if not is_func:
            continue
        parts = [decode_c_string(lit) for lit in STR_LITERAL_RE.findall(body)]
        parts = [p for p in parts if p]
        if parts:
            macros.setdefault(name, []).extend(parts)
    return macros


def header_macro_index(sys_dir):
    """Map {header basename: [resolved paths]} for every .h/.inc under sys_dir."""
    index = {}
    for p in sys_dir.rglob('*'):
        if p.is_file() and p.suffix in ('.h', '.inc'):
            index.setdefault(p.name, []).append(p.resolve())
    return index


def _resolve_quoted_include(cur, inc, sys_dir, index):
    """Candidate header paths for a quoted include, restricted to sys_dir."""
    targets = []
    direct = cur.parent / inc
    try:
        if direct.is_file():
            direct = direct.resolve()
            if sys_dir in direct.parents:
                targets.append(direct)
    except OSError:
        pass
    if not targets:
        targets = list(index.get(Path(inc).name, ()))
    return targets


def header_macros(target, sys_dir, index, cache, active):
    """String macros a file sees through `#include "target"`: target's own definitions win over
    those of the headers target includes (recursively, inside sys_dir). Cycle-safe and cached.
    """
    cached = cache.get(target)
    if cached is not None:
        return cached
    if target in active:
        return {}
    active.add(target)
    header_text = strip_comments(target.read_text(errors='replace'))
    merged = {}
    for line in header_text.splitlines():
        m = INCLUDE_LINE_RE.match(line)
        if m:
            for inc_target in _resolve_quoted_include(target, m.group(1), sys_dir, index):
                merged.update(header_macros(inc_target, sys_dir, index, cache, active))
    merged.update(collect_macro_strings(header_text))
    active.discard(target)
    cache[target] = merged
    return merged


def collect_included_macros(path, sys_dir, text, macros, index, cache):
    """Add string macros from headers under sys_dir that `path` includes with #include "...".

    Quoted includes are followed recursively inside sys_dir only; angle-bracket includes and
    includes resolving outside sys_dir are ignored. Names already in `macros` (the scanned
    file's own definitions) win on a clash, mirroring later-in-file redefinition. `cache` maps
    each header path to its merged macro set and is shared across files of one system.
    """
    sys_dir = sys_dir.resolve()
    for line in text.splitlines():
        m = INCLUDE_LINE_RE.match(line)
        if not m:
            continue
        for target in _resolve_quoted_include(path, m.group(1), sys_dir, index):
            for name, value in header_macros(target, sys_dir, index, cache, set()).items():
                macros.setdefault(name, value)


def tokenize(text):
    """Lex C code into [(kind, value)] with adjacent string literals concatenated."""
    tokens = []
    for m in TOKEN_RE.finditer(text):
        kind = m.lastgroup
        val = m.group(0)
        if kind == 'str':
            decoded = decode_c_string(val)
            if tokens and tokens[-1][0] == 'str':
                # Adjacent literals concatenate; empty parts contribute nothing (as before).
                if decoded:
                    prev = tokens[-1][1]
                    tokens[-1] = ('str', prev + ' ' + decoded if prev else decoded)
            else:
                tokens.append(('str', decoded))
        else:
            tokens.append((kind, val))
    return tokens


def find_matching(tokens, idx, open_tok, close_tok):
    """Return index of matching close_tok for tokens[idx] == open_tok, or -1."""
    depth = 0
    for j in range(idx, len(tokens)):
        val = tokens[j][1]
        if val == open_tok:
            depth += 1
        elif val == close_tok:
            depth -= 1
            if depth == 0:
                return j
    return -1


def split_top_level_commas(tokens):
    """Split a token slice by top-level commas (respecting (), {}, [])."""
    parts, cur, depth = [], [], 0
    for tok in tokens:
        v = tok[1]
        if v in '({[':
            depth += 1
            cur.append(tok)
        elif v in ')}]':
            depth -= 1
            cur.append(tok)
        elif v == ',' and depth == 0:
            parts.append(cur)
            cur = []
        else:
            cur.append(tok)
    if cur:
        parts.append(cur)
    return parts


def is_player_prose(s):
    """True when a formatted string literal looks like player-facing prose, not a path/format/key."""
    if not s or len(s) < 3:
        return False
    # Strip printf format specifiers like %s, %.200s, %d, %u, %.*s, %%
    stripped = re.sub(r'%[-+0 #]*(?:\*|\d+)?(?:\.(?:\*|\d+))?(?:hh|h|ll|l|z|t)?[diuoxXfFeEgGaAcspn%]', ' ', s)
    stripped = ' '.join(stripped.split())
    if not stripped:
        return False
    # Ignore paths, URLs, INI/JSON fragments, hex/key prefixes
    if any(tok in s for tok in ('sdmc:/', 'romfs:/', 'http://', 'https://', '":', '{"', '"}')):
        return False
    if '/' in stripped and ' ' not in stripped:
        return False
    # Require at least one alphabetic word of length >= 2 and either multiple words or sentence punctuation.
    words = re.findall(r'[A-Za-z]{2,}', stripped)
    if len(words) >= 2:
        # Filter out pure telemetry/config key-value prefixes like "CD-ROM ID:" or "gba: ..."
        if re.match(r'^[a-z0-9_]+:\s', s):
            return False
        if re.match(r'^[A-Z0-9_-]+\s+[A-Z0-9_-]+:$', stripped):
            return False
        return True
    return False


INTERNAL_TEXT_RE = re.compile(r'^[a-z0-9_]+(?:\.[a-z0-9_]+)*$')


def is_helper_prose(s):
    """True when a string helper's emitted text is player-facing prose: not a single word, not
    an internal key or en.txt key name (hotkey_ff, ps1.bindings), not a data line (two or more
    '=' as in a color table)."""
    if not is_player_prose(s) or INTERNAL_TEXT_RE.match(s):
        return False
    return s.count('=') < 2


def is_call_not_decl(tokens, id_idx, close_idx):
    """Distinguish a function call from a C function declaration/definition."""
    if id_idx > 0:
        pk, pv = tokens[id_idx - 1]
        if pk == 'id' and pv in C_DECL_PREFIX:
            return False
        if pv == '*' and id_idx > 1 and tokens[id_idx - 2][1] in C_DECL_PREFIX:
            return False
    # Followed immediately by '{' => function definition
    if close_idx + 1 < len(tokens) and tokens[close_idx + 1][1] == '{':
        return False
    # Parameter list starting with a type keyword (e.g. `void ui_confirm_ok(const char *...)`)
    inner = tokens[id_idx + 2:close_idx]
    if inner and inner[0][0] == 'id' and inner[0][1] in C_DECL_PREFIX:
        return False
    return True


def extract_brace_elements(tokens, open_brace, close_brace):
    """Extract top-level elements inside `{ ... }`."""
    return split_top_level_commas(tokens[open_brace + 1:close_brace])


def collect_const_strings(tokens):
    """Map simple file-local `const char name[] = "..."` / `const char *name = "..."` bindings.

    Prevents bypassing the guard by placing player-visible text in a BB_MENU_CONST array before
    passing it to ui_confirm_*, bb_pause_notice, bb_setting_desc, or bb_settings_row.
    """
    consts = {}
    n = len(tokens)
    i = 0
    while i < n:
        if tokens[i][0] == 'id' and tokens[i][1] == 'char':
            # Scan one or more comma-separated declarators up to ';'
            j = i + 1
            while j < n and tokens[j][1] != ';':
                # Optional '*' or pointer qualifiers
                while j < n and tokens[j][1] in ('*', 'const', 'restrict'):
                    j += 1
                if j >= n or tokens[j][0] != 'id':
                    break
                name = tokens[j][1]
                j += 1
                # Optional array brackets [...] and attributes like BB_MENU_CONST / __attribute__((...))
                while j < n and tokens[j][1] not in ('=', ',', ';'):
                    if tokens[j][1] == '(':
                        close = find_matching(tokens, j, '(', ')')
                        j = close + 1 if close > j else j + 1
                    elif tokens[j][1] == '[':
                        close = find_matching(tokens, j, '[', ']')
                        j = close + 1 if close > j else j + 1
                    else:
                        j += 1
                if j < n and tokens[j][1] == '=':
                    j += 1
                    if j < n and tokens[j][0] == 'str':
                        consts[name] = tokens[j][1]
                        j += 1
                    # Advance to next ',' or ';' at top level
                    depth = 0
                    while j < n:
                        v = tokens[j][1]
                        if v in '({[':
                            depth += 1
                        elif v in ')}]':
                            depth -= 1
                        elif depth == 0 and v in (',', ';'):
                            break
                        j += 1
                if j < n and tokens[j][1] == ',':
                    j += 1
            i = j + 1
            continue
        i += 1
    return consts


def find_function_bodies(tokens):
    """Return [(name, open_brace, close_brace)] for every function definition in the token stream.

    A definition is `name ( params ) {` at any brace depth; control keywords and calls followed
    by a block are excluded. Nested bodies are not expected (C has none).
    """
    bodies = []
    n = len(tokens)
    i = 0
    while i < n:
        kind, val = tokens[i]
        if kind == 'id' and val not in ('if', 'for', 'while', 'switch', 'return', 'sizeof') \
                and i + 1 < n and tokens[i + 1][1] == '(':
            close = find_matching(tokens, i + 1, '(', ')')
            if close > i + 1 and close + 1 < n and tokens[close + 1][1] == '{':
                b_close = find_matching(tokens, close + 1, '{', '}')
                if b_close > close + 1:
                    bodies.append((val, close + 1, b_close))
                    i = b_close + 1
                    continue
        i += 1
    return bodies


def _run_text(seg, bindings):
    """The texts one statement fragment emits.

    The leading run of string literals and file-local bindings (what C concatenates into the
    returned value; anything else ends the run), plus the entries of any braced initializer
    list the fragment holds — a compound-literal table like `(const char *[]){"A","B"}[i]`
    keys every entry, exactly like a named string table passed by index.
    """
    texts = []
    i = 0
    while i < len(seg) and seg[i] == ('op', '('):
        i += 1
    parts = []
    while i < len(seg):
        kind, val = seg[i]
        if kind == 'str':
            parts.append(val)
        elif kind == 'id' and val in bindings:
            parts.append(bindings[val])
        else:
            break
        i += 1
    run = ' '.join(p for p in parts if p)
    if run:
        texts.append(run)
    for j, tok in enumerate(seg):
        if tok == ('op', '{'):
            close = find_matching(seg, j, '{', '}')
            if close > j:
                for elem in split_top_level_commas(seg[j + 1:close]):
                    if len(elem) == 1 and elem[0][0] == 'str':
                        texts.append(elem[0][1])
    return texts


def _statement_texts(tokens, j, close_b, bindings):
    """Split one statement (from j up to its ';' or the body end) at top-level '?' and ':' into
    ternary branches; return (stop index, [branch texts]). Each branch's literals and bindings
    concatenate as C does; branches that emit no string yield nothing."""
    texts = []
    seg = []
    depth = 0
    while j < close_b:
        kind, val = tokens[j]
        if kind == 'op' and depth == 0 and val in (';', '?', ':'):
            if val == ';':
                texts.extend(_run_text(seg, bindings))
                seg = []
                j += 1
                break
            texts.extend(_run_text(seg, bindings))
            seg = []
        elif kind == 'op' and val in '([{':
            depth += 1
            seg.append((kind, val))
        elif kind == 'op' and val in ')]}':
            depth -= 1
            seg.append((kind, val))
        else:
            seg.append((kind, val))
        j += 1
    texts.extend(_run_text(seg, bindings))
    return j, [t for t in texts if t]


def collect_returned_strings(tokens, bodies, bindings):
    """Map function name -> list of (text, source) of the strings the function emits.

    Emitted means: the literal/binding text of any `return` statement's ternary branches, the
    same for a `*name` out-parameter write, and the entries of a compound-literal table a
    statement returns (`(const char *[]){"A","B"}[i]` keys every entry). `source` is the
    variable written after `*`, or None for a return statement. Expressions that are not
    string runs (`return f("a")`) yield nothing.
    """
    emitted = collections.defaultdict(list)
    for name, open_b, close_b in bodies:
        i = open_b + 1
        while i < close_b:
            kind, val = tokens[i]
            if kind == 'id' and val == 'return':
                j, texts = _statement_texts(tokens, i + 1, close_b, bindings)
                for text in texts:
                    emitted[name].append((text, None))
                i = max(j, i + 1)
            elif kind == 'op' and val == '*' and i + 2 < close_b \
                    and tokens[i + 1][0] == 'id' and tokens[i + 2][1] == '=':
                j, texts = _statement_texts(tokens, i + 3, close_b, bindings)
                for text in texts:
                    emitted[name].append((text, tokens[i + 1][1]))
                i = max(j, i + 3)
            else:
                i += 1
    return emitted


def find_string_helpers(tokens):
    """Names of functions defined in this file with a `const char *` return type.

    Under systems/ such a helper is the convention for text a system shows; its prose-like
    emissions are keyed without needing a same-file consumer. Prototypes (ending in ';') and
    `const char *const table[]` bindings are not helpers.
    """
    helpers = set()
    n = len(tokens)
    i = 0
    while i + 4 < n:
        if tokens[i] == ('id', 'const') and tokens[i + 1] == ('id', 'char') \
                and tokens[i + 2] == ('op', '*') and tokens[i + 3][0] == 'id' \
                and tokens[i + 4] == ('op', '('):
            close = find_matching(tokens, i + 4, '(', ')')
            if close > i + 4 and close + 1 < n and tokens[close + 1] == ('op', '{'):
                helpers.add(tokens[i + 3][1])
            i = close + 1 if close > i else i + 1
            continue
        i += 1
    return helpers


def find_charpp_params(tokens, bodies):
    """Map function name -> parameter names declared `char **` / `const char **` in its definition."""
    out = {}
    for name, open_b, _ in bodies:
        depth = 0
        j = open_b - 1
        while j >= 0:
            v = tokens[j][1]
            if v == ')':
                depth += 1
            elif v == '(':
                depth -= 1
                if depth == 0:
                    break
            j -= 1
        if j < 0:
            continue
        close_p = find_matching(tokens, j, '(', ')')
        if close_p <= j:
            continue
        params = set()
        k = j + 1
        while k < close_p:
            if tokens[k] == ('id', 'char'):
                m = k + 1
                stars = 0
                while m < close_p and tokens[m][1] in ('*', 'const', 'restrict'):
                    stars += tokens[m][1] == '*'
                    m += 1
                if stars >= 2 and m < close_p and tokens[m][0] == 'id':
                    params.add(tokens[m][1])
                k = m if m > k else k + 1
                continue
            k += 1
        if params:
            out[name] = params
    return out


def _param_names(tokens, open_p, close_p):
    """One parameter name per top-level parameter segment, in order.

    The name is the identifier that ends a parameter's type (`const flist_t *list` -> `list`);
    for a function-pointer parameter `void (*name)(...)` it is the identifier after `(*`.
    Segments without a name (`void`, `...`) are skipped. Type keywords are not names: a
    parameter list is positional, so a call site maps argument k to names[k].
    """
    names = []
    for seg in split_top_level_commas(tokens[open_p + 1:close_p]):
        fp = -1
        for k in range(len(seg) - 3):
            if seg[k][1] == '(' and seg[k + 1][1] == '*' and seg[k + 2][0] == 'id' \
                    and seg[k + 3][1] == ')':
                fp = k + 2
                break
        if fp >= 0:
            if seg[fp][1] not in names:
                names.append(seg[fp][1])
            continue
        name = None
        for k, (kind, val) in enumerate(seg):
            if kind != 'id':
                continue
            if k + 1 < len(seg) and seg[k + 1][1] == '(':
                continue  # an id followed by '(' is a nested call or attribute, not the name
            if len(seg) == 1 and val == 'void':
                continue  # the empty parameter list `(void)`
            name = val
        if name and name not in names:
            names.append(name)
    return names


def find_wrappers(tokens, bodies):
    """Map same-file wrapper name -> (reached parameter names, unfiltered, parameter order).

    A wrapper is a function definition that calls a tracked UI function (or snprintf into an
    error buffer) with one of its own parameters at a text position. `unfiltered` is True when a
    UI_STRING_FUNCS target is among them: then the literals handed to such a parameter at a call
    site are keyed unfiltered, exactly like a direct call; with only error-buffer targets, prose
    only. Parameter order lets a call site map each argument to the parameter it fills, so text
    handed to a wrapper cannot drift once the wrapper's own call is in the baseline.
    """
    wrappers = {}
    for name, open_b, close_b in bodies:
        j = open_b - 1
        depth = 0
        while j >= 0:
            v = tokens[j][1]
            if v == ')':
                depth += 1
            elif v == '(':
                depth -= 1
                if depth == 0:
                    break
            j -= 1
        if j < 0:
            continue
        close_p = find_matching(tokens, j, '(', ')')
        if close_p <= j:
            continue
        params = _param_names(tokens, j, close_p)
        if not params:
            continue
        reached = set()
        unfiltered = False
        i = open_b + 1
        while i < close_b:
            kind, val = tokens[i]
            if kind == 'id' and i + 1 < close_b and tokens[i + 1][1] == '(' \
                    and (val in UI_STRING_FUNCS or val in ERROR_FORMAT_FUNCS):
                close = find_matching(tokens, i + 1, '(', ')')
                if 0 < close < close_b and is_call_not_decl(tokens, i, close):
                    if val in UI_STRING_FUNCS:
                        unfiltered = True
                        for tok in tokens[i + 2:close]:
                            if tok[0] == 'id' and tok[1] in params:
                                reached.add(tok[1])
                    else:
                        args = split_top_level_commas(tokens[i + 2:close])
                        first_ids = [tv for tk, tv in args[0] if tk == 'id'] if args else []
                        if len(args) >= 3 and first_ids and first_ids[0] in ERROR_TARGET_VARS:
                            for arg in args[2:]:
                                for tok in arg:
                                    if tok[0] == 'id' and tok[1] in params:
                                        reached.add(tok[1])
                    i = close + 1
                    continue
            i += 1
        if reached:
            wrappers[name] = (reached, unfiltered, params)
    return wrappers


def collect_assigned_from_calls(tokens):
    """Map variable -> function name for simple `var = F(...)` / `*var = F(...)` assignments."""
    assigned = {}
    for i in range(len(tokens) - 3):
        if tokens[i][0] == 'id' and tokens[i + 1][1] == '=' \
                and tokens[i + 2][0] == 'id' and tokens[i + 3][1] == '(':
            assigned[tokens[i][1]] = tokens[i + 2][1]
    return assigned


def parse_string_arrays(tokens):
    """Collect file-local `const char *const name[] = { "A", "B", ... };` string tables.

    Only tables whose elements are pure string literals (or NULL) are collected; a table with
    any other element is skipped. Shared with menu-conformance.py, which loads this module.
    """
    arrays = {}
    n = len(tokens)
    i = 0
    while i < n:
        if tokens[i] == ('id', 'char'):
            j = i + 1
            while j < n and tokens[j][1] in ('*', 'const', 'restrict'):
                j += 1
            if j < n and tokens[j][0] == 'id':
                name = tokens[j][1]
                k = j + 1
                is_arr = False
                while k < n and tokens[k][1] not in ('=', ';'):
                    if tokens[k][1] == '[':
                        is_arr = True
                        close = find_matching(tokens, k, '[', ']')
                        k = close + 1 if close > k else k + 1
                    elif tokens[k][1] == '(':
                        close = find_matching(tokens, k, '(', ')')
                        k = close + 1 if close > k else k + 1
                    else:
                        k += 1
                if is_arr and k < n and tokens[k][1] == '=' and k + 1 < n and tokens[k + 1][1] == '{':
                    close = find_matching(tokens, k + 1, '{', '}')
                    if close > k + 1:
                        vals = []
                        for elem in extract_brace_elements(tokens, k + 1, close):
                            if len(elem) == 1 and elem[0][0] == 'str':
                                vals.append(elem[0][1])
                            elif len(elem) == 1 and elem[0] == ('id', 'NULL'):
                                continue
                            else:
                                vals = None
                                break
                        if vals is not None:
                            arrays[name] = vals
                        i = close + 1
                        continue
        i += 1
    return arrays


def resolve_str_token(tok, consts):
    """Return string value for a string literal or known file-local const char binding."""
    kind, val = tok
    if kind == 'str':
        return val
    if kind == 'id' and val in consts:
        return consts[val]
    return None


def parse_pause_rows(tokens, open_brace, close_brace, consts):
    """Return list of stable keys for each element in a bb_pause_row initializer."""
    keys = []
    for elem in extract_brace_elements(tokens, open_brace, close_brace):
        if not elem:
            continue
        label = None
        for i in range(len(elem) - 3):
            if elem[i][1] == '.' and elem[i + 1][1] == 'label' and elem[i + 2][1] == '=':
                label = resolve_str_token(elem[i + 3], consts)
                break
        keys.append(f'pause-row:{label if label else "<dynamic>"}')
    return keys


def parse_setting_rows(tokens, open_brace, close_brace, consts):
    """Return list of stable keys for each element in a bb_setting_desc initializer."""
    keys = []
    for elem in extract_brace_elements(tokens, open_brace, close_brace):
        if not elem:
            continue
        key_val = None
        label_val = None
        # Designated initializer form: {.key = "...", .label = "...", ...}
        for i in range(len(elem) - 3):
            if elem[i][1] == '.' and elem[i + 2][1] == '=':
                resolved = resolve_str_token(elem[i + 3], consts)
                if resolved is not None:
                    if elem[i + 1][1] == 'key':
                        key_val = resolved
                    elif elem[i + 1][1] == 'label':
                        label_val = resolved
        # Macro helper form: e.g. TOGGLE("frame_blend", "LCD ghosting", BB_CAT_DISPLAY)
        if key_val is None and len(elem) >= 4 and elem[0][0] == 'id' and elem[1][1] == '(':
            strs = [v for k, v in elem if k == 'str']
            if len(strs) >= 2:
                key_val, label_val = strs[0], strs[1]
            elif len(strs) == 1:
                key_val = strs[0]
        if key_val is not None or label_val is not None:
            keys.append(f'setting-row:{key_val or "<dynamic>"}:{label_val or "<dynamic>"}')
        elif any(k == 'op' and v == '{' for k, v in elem):
            keys.append('setting-row:<dynamic>:<dynamic>')
    return keys


def scan_file(path, sys_dir=None, header_index=None, header_cache=None, extra_texts=()):
    """Scan one C/H/INC file and return a Counter of stable exception keys.

    `extra_texts` holds comment-stripped texts of files that include this one (shared .inc
    templates): their string macros are visible where the template is preprocessed.
    """
    raw = path.read_text(errors='replace')
    stripped = strip_comments(raw)
    macros = collect_macro_strings(stripped)
    func_macros = collect_func_macro_strings(stripped)
    for text in extra_texts:
        for name, lits in collect_func_macro_strings(text).items():
            func_macros.setdefault(name, []).extend(lits)
        for name, value in collect_macro_strings(text).items():
            macros.setdefault(name, value)
    if sys_dir is not None:
        if header_index is None:
            header_index = header_macro_index(sys_dir)
        if header_cache is None:
            header_cache = {}
        collect_included_macros(path, sys_dir, stripped, macros, header_index, header_cache)
    cleaned = filter_preprocessor(stripped)
    tokens = tokenize(cleaned)
    consts = collect_const_strings(tokens)
    # String macros resolve like file-local const char bindings; a real binding wins on a name clash.
    for name, value in macros.items():
        consts.setdefault(name, value)
    string_arrays = parse_string_arrays(tokens)
    assigned = collect_assigned_from_calls(tokens)
    bodies = find_function_bodies(tokens)
    emitted = collect_returned_strings(tokens, bodies, consts)
    helpers = find_string_helpers(tokens)
    charpp = find_charpp_params(tokens, bodies)
    wrappers = find_wrappers(tokens, bodies)
    sinks = set()
    counts = collections.Counter()
    n = len(tokens)
    i = 0
    while i < n:
        kind, val = tokens[i]

        # 1. bb_pause_row / bb_setting_desc tables
        if kind == 'id' and val in ('bb_pause_row', 'bb_setting_desc'):
            # Look ahead up to '=' followed by '{' before ';'
            j = i + 1
            eq = -1
            while j < n and tokens[j][1] != ';':
                if tokens[j][1] == '=':
                    eq = j
                    break
                j += 1
            if eq > 0 and eq + 1 < n and tokens[eq + 1][1] == '{':
                close = find_matching(tokens, eq + 1, '{', '}')
                if close > eq + 1:
                    if val == 'bb_pause_row':
                        for k in parse_pause_rows(tokens, eq + 1, close, consts):
                            counts[k] += 1
                    else:
                        for k in parse_setting_rows(tokens, eq + 1, close, consts):
                            counts[k] += 1
                    i = close + 1
                    continue

        # 2. System-owned menu models: bb_settings_ops, bb_cheat_ops
        if kind == 'id' and val in MENU_MODEL_TYPES:
            # Skip extern declarations and pointer parameters; match `<type> <name> ... = {`
            is_extern = (i > 0 and tokens[i - 1][1] == 'extern') or (i > 1 and tokens[i - 2][1] == 'extern')
            if not is_extern and i + 1 < n and tokens[i + 1][0] == 'id':
                var_name = tokens[i + 1][1]
                j = i + 2
                found_eq = False
                while j < n and tokens[j][1] not in (';', ')', '{'):
                    if tokens[j][1] == '=':
                        found_eq = True
                        break
                    j += 1
                if found_eq:
                    counts[f'menu-model:{val}:{var_name}'] += 1

        # 3. System descriptor display names: const bb_system_t x = { ... .name = "...", .short_name = "..." }
        if kind == 'id' and val == 'bb_system_t' and i + 1 < n and tokens[i + 1][0] == 'id':
            j = i + 2
            eq = -1
            while j < n and tokens[j][1] not in (';', ')', '{'):
                if tokens[j][1] == '=':
                    eq = j
                    break
                j += 1
            if eq > 0 and eq + 1 < n and tokens[eq + 1][1] == '{':
                close = find_matching(tokens, eq + 1, '{', '}')
                if close > eq + 1:
                    for elem in extract_brace_elements(tokens, eq + 1, close):
                        for e in range(len(elem) - 3):
                            if elem[e][1] == '.' and elem[e + 1][0] == 'id' \
                                    and elem[e + 1][1] in ('name', 'short_name') and elem[e + 2][1] == '=':
                                field = elem[e + 1][1]
                                for resolved in (resolve_str_token(t, consts) for t in elem[e + 3:]):
                                    if resolved:
                                        counts[f'system-{field}:{resolved}'] += 1

        # 4. Direct row-string assignments: out->label = "...", out->section = "...", out->notice = "..."
        if kind == 'arrow' and i + 3 < n:
            field_k, field_v = tokens[i + 1]
            if field_k == 'id' and field_v in ROW_STRING_FIELDS and tokens[i + 2][1] == '=':
                # Handle direct string literal, const char binding, or ternary `cond ? "A" : "B"`
                j = i + 3
                while j < n and tokens[j][1] not in (';', ',', ')'):
                    # Skip function call names like `gba_setting_label(...)`
                    if tokens[j][0] == 'id' and j + 1 < n and tokens[j + 1][1] == '(':
                        close = find_matching(tokens, j + 1, '(', ')')
                        j = close + 1 if close > j + 1 else j + 1
                        continue
                    resolved = resolve_str_token(tokens[j], consts)
                    if resolved:
                        counts[f'row-string:{field_v}:{resolved}'] += 1
                    j += 1

        # 5. Function calls: DIALOG_FUNCS, NOTICE_FUNCS, ERROR_FORMAT_FUNCS
        if kind == 'id' and i + 1 < n and tokens[i + 1][1] == '(':
            if val in UI_STRING_FUNCS or val in ERROR_FORMAT_FUNCS:
                close = find_matching(tokens, i + 1, '(', ')')
                if close > i + 1 and is_call_not_decl(tokens, i, close):
                    arg_tokens = tokens[i + 2:close]
                    if val in DIALOG_FUNCS:
                        counts[f'dialog:{val}'] += 1
                    if val in UI_STRING_FUNCS:
                        for idx_a, tok in enumerate(arg_tokens):
                            if tok[0] == 'id' and idx_a + 1 < len(arg_tokens) and arg_tokens[idx_a + 1][1] == '(':
                                # A function-like string macro's literals are the argument's text;
                                # anything else is a call whose result may be the text (a sink).
                                lits = func_macros.get(tok[1])
                                if lits:
                                    for text in lits:
                                        counts[f'ui-string:{val}:{text}'] += 1
                                    continue
                                sinks.add(tok[1])
                                continue
                            if tok[0] == 'id' and tok[1] in string_arrays:
                                # A file-local string table passed by index (or whole): key every entry.
                                for entry in string_arrays[tok[1]]:
                                    counts[f'ui-string:{val}:{entry}'] += 1
                                continue
                            if tok[0] == 'id' and tok[1] in assigned:
                                sinks.add(assigned[tok[1]])
                            resolved = resolve_str_token(tok, consts)
                            if resolved:
                                counts[f'ui-string:{val}:{resolved}'] += 1
                    elif val in ERROR_FORMAT_FUNCS:
                        args = split_top_level_commas(arg_tokens)
                        if args and len(args) >= 3:
                            first_ids = [tv for tk, tv in args[0] if tk == 'id']
                            if first_ids and first_ids[0] in ERROR_TARGET_VARS:
                                for arg in args[2:]:
                                    for idx_a, tok in enumerate(arg):
                                        if tok[0] == 'id' and idx_a + 1 < len(arg) and arg[idx_a + 1][1] == '(':
                                            lits = func_macros.get(tok[1])
                                            if lits:
                                                for text in lits:
                                                    if is_player_prose(text):
                                                        counts[f'ui-string:{val}({first_ids[0]}):{text}'] += 1
                                                continue
                                            sinks.add(tok[1])
                                            continue
                                        if tok[0] == 'id' and tok[1] in string_arrays:
                                            for entry in string_arrays[tok[1]]:
                                                if is_player_prose(entry):
                                                    counts[f'ui-string:{val}({first_ids[0]}):{entry}'] += 1
                                            continue
                                        if tok[0] == 'id' and tok[1] in assigned:
                                            sinks.add(assigned[tok[1]])
                                        resolved = resolve_str_token(tok, consts)
                                        if resolved and is_player_prose(resolved):
                                            counts[f'ui-string:{val}({first_ids[0]}):{resolved}'] += 1

        # 5b. Call sites of a same-file wrapper: text handed to a parameter that the wrapper
        # passes on to a tracked player-facing call is keyed like a direct call, so re-wording
        # at the call site shows up even though the wrapper's own call is baselined.
        if wrappers and kind == 'id' and i + 1 < n and tokens[i + 1][1] == '(' \
                and val in wrappers and val not in UI_STRING_FUNCS and val not in ERROR_FORMAT_FUNCS:
            close = find_matching(tokens, i + 1, '(', ')')
            if close > i + 1 and is_call_not_decl(tokens, i, close):
                reached, unfiltered, order = wrappers[val]
                for pos, arg in enumerate(split_top_level_commas(tokens[i + 2:close])):
                    if pos >= len(order) or order[pos] not in reached:
                        continue
                    for idx_a, tok in enumerate(arg):
                        if tok[0] == 'id' and idx_a + 1 < len(arg) and arg[idx_a + 1][1] == '(':
                            continue  # a nested call's result: not resolvable here
                        if tok[0] == 'id' and tok[1] in string_arrays:
                            texts = string_arrays[tok[1]]
                        else:
                            resolved = resolve_str_token(tok, consts)
                            texts = (resolved,) if resolved else ()
                        for text in texts:
                            if text and (unfiltered or is_player_prose(text)):
                                counts[f'ui-string:{val}:{text}'] += 1

        i += 1

    # 6. Strings a function emits to the player: return statements and `*param` writes. Keyed when
    # the function is a `const char *` helper (prose-like emissions — the systems/ convention for
    # text a system shows), when one of its `char **` parameters receives a prose-like literal, or
    # when its result reaches a tracked player-facing call in this file (a sink keys every
    # emission). Limit: only same-file definitions are seen; cross-file flows are covered when the
    # emitting file itself is under systems/.
    for fname in sorted(emitted):
        per_text = collections.Counter()
        for text, source in emitted[fname]:
            if fname in sinks \
                    or (fname in helpers and is_helper_prose(text)) \
                    or (source is not None and source in charpp.get(fname, frozenset())
                        and is_helper_prose(text)):
                per_text[text] += 1
        for text, count in sorted(per_text.items()):
            counts[f'return-string:{fname}:{text}'] += count

    return counts


def system_files(root):
    """Yield (system_dir, path) for every authored source file under systems/."""
    systems_dir = Path(root) / 'systems'
    if not systems_dir.is_dir():
        return
    for sys_dir in sorted(p for p in systems_dir.iterdir() if p.is_dir()):
        for p in sorted(sys_dir.rglob('*')):
            if not p.is_file() or p.suffix not in SCAN_EXTS:
                continue
            rel_parts = p.relative_to(sys_dir).parts
            if any(part in SKIP_DIRS for part in rel_parts):
                continue
            yield sys_dir, p


def includer_map(paths):
    """Map resolved path -> the files that #include "..." it, one level deep.

    Used for shared .inc templates: a template is preprocessed inside every includer, so the
    includers' string macros are visible at the template's call sites.
    """
    by_name = {}
    for path in paths:
        by_name.setdefault(path.name, []).append(path)
    rev = {}
    for path in paths:
        try:
            text = path.read_text(errors='replace')
        except OSError:
            continue
        for line in text.splitlines():
            m = INCLUDE_LINE_RE.match(line)
            if not m:
                continue
            inc = m.group(1)
            try:
                direct = path.parent / inc
                targets = [direct.resolve()] if direct.is_file() else []
            except OSError:
                targets = []
            if not targets:
                targets = [t.resolve() for t in by_name.get(Path(inc).name, [])]
            for target in targets:
                rev.setdefault(target, []).append(path)
    return rev


def scan_tree(root):
    """Return {system_id: {rel_path: {key: count}}} for the whole systems/ tree."""
    root = Path(root)
    result = {}
    file_count = 0
def _scan_job(idx):
    path, sys_dir, header_index, header_cache, extra = _SCAN_JOBS[idx]
    return idx, scan_file(path, sys_dir, header_index, header_cache, extra)


def scan_tree(root, workers=None):
    """Return {system_id: {rel_path: {key: count}}} for the whole systems/ tree.

    The per-file scans are independent, so they run in a pool of forked worker processes;
    results are merged in path order, which makes the output independent of the worker count.
    A failing fork falls back to scanning serially in this process.
    """
    root = Path(root)
    result = {}
    file_count = 0
    indexes = {}
    caches = {}
    pairs = list(system_files(root))
    rev = includer_map([p for _, p in pairs])
    extra_cache = {}
    jobs = []
    for sys_dir, path in pairs:
        file_count += 1
        sys_dir = sys_dir.resolve()
        if sys_dir not in indexes:
            indexes[sys_dir] = header_macro_index(sys_dir)
            caches[sys_dir] = {}
        extra = ()
        includers = rev.get(path.resolve())
        if includers:
            extra = []
            for inc_path in includers:
                if inc_path not in extra_cache:
                    try:
                        extra_cache[inc_path] = strip_comments(inc_path.read_text(errors='replace'))
                    except OSError:
                        continue
                extra.append(extra_cache[inc_path])
        jobs.append((path, sys_dir, indexes[sys_dir], caches[sys_dir], extra))
    global _SCAN_JOBS
    _SCAN_JOBS = tuple(jobs)
    if workers is None:
        workers = min(4, os.cpu_count() or 1)
    counted = None
    if workers > 1 and len(jobs) > 8:
        try:
            ctx = multiprocessing.get_context('fork')
            with ctx.Pool(workers) as pool:
                counted = pool.map(_scan_job, range(len(jobs)))
        except (OSError, ValueError, RuntimeError):
            counted = None
    if counted is None:
        counted = [_scan_job(i) for i in range(len(jobs))]
    for idx, counts in counted:
        if counts:
            path, sys_dir = jobs[idx][0], jobs[idx][1]
            rel = path.relative_to(root).as_posix()
            result.setdefault(sys_dir.name, {})[rel] = dict(sorted(counts.items()))
    return result, file_count


def flatten(tree_data):
    """Flatten {sid: {rel: {key: count}}} -> {(sid, rel, key): count}."""
    flat = {}
    for sid, files in tree_data.items():
        for rel, items in files.items():
            for key, count in items.items():
                flat[(sid, rel, key)] = int(count)
    return flat


def per_system_totals(tree_data):
    """Return {sid: total_count}."""
    return {
        sid: sum(count for items in files.values() for count in items.values())
        for sid, files in sorted(tree_data.items())
    }


def load_baseline(path):
    """Load baseline JSON, failing closed on malformed structure."""
    data = json.loads(Path(path).read_text())
    if not isinstance(data, dict) or not isinstance(data.get('systems'), dict):
        raise ValueError('baseline JSON must contain a "systems" object')
    for sid, files in data['systems'].items():
        if not isinstance(files, dict):
            raise ValueError(f'system {sid!r} must map files to item counts')
        for rel, items in files.items():
            if not isinstance(items, dict):
                raise ValueError(f'{rel} must map keys to positive integer counts')
            for k, v in items.items():
                if not isinstance(v, int) or v <= 0:
                    raise ValueError(f'{rel} key {k!r} must have a positive integer count')
    return data['systems']


def key_parts(key):
    """Split an item key into (kind, player-visible text or None) for --rekey pairing.

    kind carries the semantic middle of the key (the callee, the model type, the row field);
    keys without a player-visible text (dialog:<fn>, menu-model:<type>:<name>) pair by kind.
    """
    for prefix in ('ui-string:', 'row-string:', 'return-string:'):
        if key.startswith(prefix):
            middle, _, text = key[len(prefix):].partition(':')
            return ((prefix[:-1], middle), text)
    if key.startswith('dialog:'):
        return (('dialog', key[len('dialog:'):]), None)
    if key.startswith('menu-model:'):
        return (('menu-model', key[len('menu-model:'):].partition(':')[0]), None)
    if key.startswith('pause-row:'):
        return (('pause-row',), key[len('pause-row:'):])
    if key.startswith('setting-row:'):
        row_key, _, label = key[len('setting-row:'):].partition(':')
        return (('setting-row', row_key), label)
    if key.startswith('system-name:'):
        return (('system-name',), key[len('system-name:'):])
    if key.startswith('system-short_name:'):
        return (('system-short_name',), key[len('system-short_name:'):])
    return ((), key)


def group_label(group):
    """Readable system/kind/text label for a (sid, kind, text) pairing group."""
    sid, kind, text = group
    label = f'{sid}: {" ".join(kind)}'
    return f'{label} "{text}"' if text else label


def rekey_imbalances(actual_tree, baseline_tree):
    """Per-system groups whose new and vanished item counts differ.

    An empty list means every new item pairs with exactly one vanished item of the same kind
    and the same player-visible text or row label, i.e. the multiset of texts and kinds is
    unchanged and --rekey may rewrite the baseline.
    """
    actual = flatten(actual_tree)
    stored = flatten(baseline_tree)
    new_delta = collections.Counter()
    stale_delta = collections.Counter()
    for (sid, rel, key), cur in actual.items():
        want = stored.get((sid, rel, key), 0)
        if cur > want:
            new_delta[(sid,) + key_parts(key)] += cur - want
    for (sid, rel, key), want in stored.items():
        cur = actual.get((sid, rel, key), 0)
        if cur < want:
            stale_delta[(sid,) + key_parts(key)] += want - cur
    out = []
    for group in sorted(set(new_delta) | set(stale_delta), key=str):
        n_new, n_stale = new_delta[group], stale_delta[group]
        if n_new != n_stale:
            label = group_label(group)
            if n_new > n_stale:
                out.append(f'{label}: {n_new} new vs {n_stale} stale — '
                           f'{n_new - n_stale} real addition(s): {FIX_HINT}')
            else:
                out.append(f'{label}: {n_new} new vs {n_stale} stale — '
                           f'{n_stale - n_new} pure removal(s): remove with '
                           'python3 tools/architecture/system-ui-guard.py --update')
    return out


def compare(actual_tree, baseline_tree):
    """Return (additions, stale) lists of human-readable violation strings.

    Every message names the command that applies: --rekey when the item's kind and text also
    appear as a vanished item (a rename or a move), --update for a pure removal, and the
    shared-text-file hint for a real addition.
    """
    actual = flatten(actual_tree)
    stored = flatten(baseline_tree)
    new_delta = collections.Counter()
    stale_delta = collections.Counter()
    for (sid, rel, key), cur in actual.items():
        want = stored.get((sid, rel, key), 0)
        if cur > want:
            new_delta[(sid,) + key_parts(key)] += cur - want
    for (sid, rel, key), want in stored.items():
        cur = actual.get((sid, rel, key), 0)
        if cur < want:
            stale_delta[(sid,) + key_parts(key)] += want - cur

    rekey_hint = 'renamed or moved — rekey it with: python3 tools/architecture/system-ui-guard.py --rekey'
    additions, stale = [], []
    for (sid, rel, key), cur in sorted(actual.items()):
        want = stored.get((sid, rel, key), 0)
        if cur > want:
            remedy = rekey_hint if stale_delta[(sid,) + key_parts(key)] else FIX_HINT
            additions.append(
                f'{rel}: +{cur - want} {key} (now {cur}, baseline {want}) — {remedy}'
            )
    for (sid, rel, key), want in sorted(stored.items()):
        cur = actual.get((sid, rel, key), 0)
        if cur < want:
            remedy = rekey_hint if new_delta[(sid,) + key_parts(key)] else \
                'remove it with: python3 tools/architecture/system-ui-guard.py --update'
            stale.append(
                f'{rel}: stale baseline entry {key} (now {cur}, baseline {want}) — {remedy}'
            )
    return additions, stale


def write_baseline(path, tree_data):
    payload = {
        'version': 1,
        'note': (
            'Shrinking baseline of legacy menu, dialog and player-string exceptions under systems/. '
            'Items are keyed by file and semantic key (never line numbers). '
            'The baseline may only shrink: remove cleaned items with system-ui-guard.py --update.'
        ),
        'systems': {
            sid: {rel: dict(sorted(items.items())) for rel, items in sorted(files.items())}
            for sid, files in sorted(tree_data.items())
            if files
        },
    }
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    Path(path).write_text(json.dumps(payload, indent=2, sort_keys=False) + '\n')


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--root', default=str(Path(__file__).resolve().parents[2]),
                    help='repository root to scan')
    ap.add_argument('--baseline', default=None,
                    help='baseline JSON path (default: <root>/tools/architecture/system-ui-baseline.json)')
    ap.add_argument('--update', action='store_true',
                    help='shrink baseline to match current tree (refuses any new item or higher count)')
    ap.add_argument('--rekey', action='store_true',
                    help='rewrite the baseline after a rename or move (refuses unless every new item '
                         'pairs with one stale item of the same kind and text)')
    ap.add_argument('--list', action='store_true',
                    help='list every counted exception')
    ap.add_argument('--summary', action='store_true',
                    help='print per-system totals')
    args = ap.parse_args(argv)

    root = Path(args.root).resolve()
    baseline_path = Path(args.baseline) if args.baseline else root / BASELINE_REL

    actual_tree, file_count = scan_tree(root)
    if file_count == 0:
        print(f'system-ui-guard: FAIL empty scan under {root}/systems', file=sys.stderr)
        return 1

    totals = per_system_totals(actual_tree)
    grand_total = sum(totals.values())

    if args.list:
        for sid, files in sorted(actual_tree.items()):
            for rel, items in sorted(files.items()):
                for key, count in sorted(items.items()):
                    print(f'{sid}\t{rel}\t{count}\t{key}')

    if args.summary:
        for sid, total in sorted(totals.items()):
            print(f'  {sid:<10s} {total:4d}')
        print(f'  {"TOTAL":<10s} {grand_total:4d}')

    if args.rekey:
        if not baseline_path.exists():
            print(f'system-ui-guard: FAIL baseline missing ({baseline_path}); run with --update to create it',
                  file=sys.stderr)
            return 1
        try:
            stored_tree = load_baseline(baseline_path)
        except Exception as exc:
            print(f'system-ui-guard: FAIL unusable baseline {baseline_path}: {exc}', file=sys.stderr)
            return 1
        imbalances = rekey_imbalances(actual_tree, stored_tree)
        if imbalances:
            for line in imbalances:
                print('FAIL ' + line, file=sys.stderr)
            print('system-ui-guard: --rekey refuses: every new item must pair with one stale item '
                  'of the same kind and text; the baseline is unchanged', file=sys.stderr)
            return 1
        write_baseline(baseline_path, actual_tree)
        print(f'system-ui-guard: rekeyed baseline ({grand_total} items across {len(totals)} system dirs) '
              f'to {baseline_path}')
        return 0

    if args.update:
        if baseline_path.exists():
            try:
                stored_tree = load_baseline(baseline_path)
            except Exception as exc:
                print(f'system-ui-guard: FAIL unusable baseline {baseline_path}: {exc}', file=sys.stderr)
                return 1
            additions, _ = compare(actual_tree, stored_tree)
            if additions:
                for line in additions:
                    print('FAIL ' + line, file=sys.stderr)
                if any('--rekey' in line for line in additions):
                    print('system-ui-guard: --update only shrinks the baseline; run --rekey for the '
                          'renamed or moved items and move the words into the shared text file for the rest',
                          file=sys.stderr)
                else:
                    print('system-ui-guard: --update only shrinks the baseline; fix additions instead',
                          file=sys.stderr)
                return 1
        write_baseline(baseline_path, actual_tree)
        print(f'system-ui-guard: wrote baseline ({grand_total} items across {len(totals)} system dirs) to {baseline_path}')
        return 0

    if not baseline_path.exists():
        print(f'system-ui-guard: FAIL baseline missing ({baseline_path}); run with --update to create it', file=sys.stderr)
        return 1

    try:
        stored_tree = load_baseline(baseline_path)
    except Exception as exc:
        print(f'system-ui-guard: FAIL unusable baseline {baseline_path}: {exc}', file=sys.stderr)
        return 1

    additions, stale = compare(actual_tree, stored_tree)
    for line in additions:
        print('NEW  ' + line)
    for line in stale:
        print('STALE ' + line)

    summary_str = ', '.join(f'{sid}={n}' for sid, n in sorted(totals.items()))
    if additions or stale:
        print(
            f'system-ui-guard: FAIL ({len(additions)} new, {len(stale)} stale; '
            f'{grand_total} items: {summary_str})',
            file=sys.stderr,
        )
        return 1

    print(f'system-ui-guard: PASS ({file_count} files, {grand_total} baseline items: {summary_str})')
    return 0


# When this module is loaded through importlib (menu-conformance and the arch-gate harness do),
# register it under its own name so the forked scan workers can pickle this module's functions
# by reference. Running it as a script is already registered as __main__.
if __name__ not in sys.modules:
    _self = types.ModuleType(__name__)
    _self.__dict__.update(globals())
    sys.modules[__name__] = _self

if __name__ == '__main__':
    sys.exit(main())
