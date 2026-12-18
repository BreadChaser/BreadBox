"""Session memory for a core (core.mk: <id>_CORE_SESSION_MEMORY := 1; systems/common/gb_mem.h).

The core's relocatable object is linked from its own archive only, so its undefined symbols are exactly the calls it
makes outside itself. Every allocation and file call among them is renamed to the frontend's session functions
(bb_<id>_mem_*): the rest of the app keeps the system's. Then the object is checked against an allowlist: every other
undefined symbol must be on the reviewed list below, or the build fails (a C++ library function would be compiled outside
the core and allocate from the system heap; an unknown C call might allocate, open or end the process). Used by core-blob.py for the
3DS link and by the host tests for theirs, so both run the same rename."""
import re
import subprocess
import sys

# The core's call -> the session function (both 32-bit and 64-bit C++ manglings; only those present are renamed).
_CALLS = {
    'malloc': 'malloc', 'calloc': 'calloc', 'realloc': 'realloc', 'free': 'free', 'strdup': 'strdup',
    'fopen': 'fopen', 'fclose': 'fclose', 'open': 'open_fd', 'close': 'close_fd', 'opendir': 'opendir',
    'closedir': 'closedir', 'linearMemAlign': 'linear_align', 'linearFree': 'linear_free',
    '__cxa_pure_virtual': 'pure_virtual',
}
# One target per form (objcopy renames one-to-one): new, new[], their nothrow forms, delete, delete[], sized, nothrow.
for size in 'jm':   # size_t: unsigned int (3DS), unsigned long (64-bit host); only one is present
    for form, name in (('_Znw', 'new'), ('_Zna', 'new_array')):
        _CALLS[form + size] = name
        _CALLS[form + size + 'RKSt9nothrow_t'] = name + '_nothrow'
    for form, name in (('_ZdlPv', 'delete'), ('_ZdaPv', 'delete_array')):
        _CALLS[form + size] = name + '_sized'
for form, name in (('_ZdlPv', 'delete'), ('_ZdaPv', 'delete_array')):
    _CALLS[form] = name
    _CALLS[form + 'RKSt9nothrow_t'] = name + '_nothrow'

# The C++ library's error helpers (__throw_length_error, __throw_bad_alloc, __throw_out_of_range_fmt, ...): with no
# exceptions they would end the app; renamed, they end the session (bb_<id>_mem_throw_<what>; one the frontend does not
# define fails the link).
_THROW = re.compile(r'^_ZSt\d+__throw_([a-z_]+?)(v|PKc|PKcz)?$')

# 32-bit glibc (the ARM host leg of the arena test) compiles with 64-bit file offsets and time: the same calls arrive
# under these names. Each is the reviewed call it stands for, nothing more: a renamed call is renamed to the same session
# function, an allowed one is allowed only because its base name is (see _ALLOWED). Names outside this table get no
# such pass, so e.g. mmap64 or fopencookie stay unknown and fail the build.
GLIBC_ALIASES = {
    'fopen64': 'fopen', 'open64': 'open',
    'fseeko64': 'fseeko', 'ftello64': 'ftello', 'ftruncate64': 'ftruncate', 'lseek64': 'lseek', 'readdir64': 'readdir',
    'stat64': 'stat', '__stat64_time64': 'stat', '__time64': 'time', '__localtime64': 'localtime',
}
for alias, base in GLIBC_ALIASES.items():
    if base in _CALLS:
        _CALLS[alias] = _CALLS[base]

# Everything else the core's objects may import: an ALLOWLIST, reviewed name by name (none allocates, opens a file
# without the rename, ends the process or registers code for its exit). Any other undefined symbol fails the build, so a
# new libc or C++ library call is a decision, not an accident. Several names exist only for one toolchain (newlib on the
# 3DS, glibc in the host tests).
_ALLOWED = {
    # strings and memory (no allocation)
    'memchr', 'memcmp', 'memcpy', 'memmove', 'memset', 'strcat', 'strchr', 'strcmp', 'strcpy', 'strlen', 'strncmp',
    'strncpy', 'strrchr', 'strstr', 'strtoul', 'strtol', 'atoi', 'mbstowcs', 'wcstombs',
    # formatting into the caller's buffer
    'sscanf', 'vsnprintf', 'vsprintf', '__isoc23_sscanf', '__isoc23_strtol', '__isoc23_strtoul', '__isoc99_sscanf',
    # streams and files the core opened through the renamed (tracked) calls; stdio's own buffers are given by the core
    # (setvbuf) or are the process's stderr/stdout
    'fprintf', 'fread', 'fwrite', 'fflush', 'ferror', 'fileno', 'fseeko', 'ftello', 'ftruncate', 'setvbuf', 'stderr',
    'stdout', 'lseek', 'read', 'write', 'stat', 'mkdir', 'remove', 'rename', 'readdir',
    # time and maths (static results)
    'time', 'localtime', 'strftime', 'powf',
    # C library and compiler plumbing
    '_ctype_', '__ctype_b_loc', '__ctype_tolower_loc', '__ctype_toupper_loc', '__errno_location', '__getreent',
    '__stack_chk_fail', '__stack_chk_guard', '_GLOBAL_OFFSET_TABLE_',
    # the host hooks the core calls (systems/<id>/<id>_retro.c), C++ new's nothrow tag (data, no code)
    'bb_gb_core_head', 'bb_gb_core_body', '_ZSt7nothrow',
}
# ARM EABI run-time helpers (division, memcpy variants) and the host tests' sanitizer instrumentation.
_ALLOWED_PREFIXES = ('__aeabi_', '__asan_', '__ubsan_', '__sanitizer_')


def _allowed(name):
    # Exit handlers would outlive the unloaded image.
    name = GLIBC_ALIASES.get(name, name)
    return name != '__aeabi_atexit' and (name in _ALLOWED or name.startswith(_ALLOWED_PREFIXES))


def undefined(nm, obj):
    return sorted({line.split()[-1] for line in subprocess.check_output([nm, '-u', str(obj)], text=True).splitlines() if line.split()})


def redirects(system, names):
    """The --redefine-sym pairs for the calls this object makes."""
    return [(n, 'bb_%s_mem_%s' % (system, 'throw_' + _THROW.match(n)[1] if _THROW.match(n) else _CALLS[n]))
            for n in names if n in _CALLS or _THROW.match(n)]


def problems(names, system='gb'):
    """What may not remain once the calls are renamed: anything neither renamed nor on the allowlist."""
    renamed = {'bb_%s_mem_%s' % (system, t) for t in _CALLS.values()}
    bad = []
    for n in names:
        if n in _CALLS or _THROW.match(n) or n in renamed or n.startswith('bb_%s_mem_throw_' % system):
            continue
        if _allowed(n):
            continue
        what = 'a C++ library function compiled outside the core' if n.startswith('_Z') else 'not on the reviewed list'
        bad.append('%s: %s (tools/build/core_memory.py _ALLOWED)' % (n, what))
    return bad


def apply(system, obj, nm, objcopy, provider=None):
    """Rename in place and check; exits with the list of what is wrong."""
    names = undefined(nm, obj)
    provider = provider or system
    bad = problems(names, provider)
    if bad:
        sys.exit('core %s: calls outside its session memory:\n  ' % system + '\n  '.join(bad))
    pairs = redirects(provider, names)
    if pairs:
        subprocess.run([objcopy, *('--redefine-sym=%s=%s' % p for p in pairs), str(obj)], check=True)
    left = [n for n in undefined(nm, obj) if n in _CALLS or _THROW.match(n)]
    if left:
        sys.exit('core %s: renamed calls still present: %s' % (system, ' '.join(left)))
    return pairs


# A loadable core (core.mk <id>_CORE_LOADABLE_KIB, tools/build/core-loadable.py) is linked on its own: the calls above
# resolve to the app's own functions at their addresses. A library function the app does not have is linked into the
# core's image instead, only from these reviewed members (none keeps state of its own or allocates; they reach the C
# library's locale and reentrancy state in the app through STATIC_IMPORTS).
STATIC_MEMBERS = {
    'libc_a-mbstowcs.o', 'libc_a-mbstowcs_r.o', 'libc_a-wcstombs.o', 'libc_a-wcstombs_r.o',   # newlib, pure loops
    'new_handler.o',   # libsupc++: std::nothrow (a tag object) and set_new_handler (never called: new is renamed)
}
# What those members may import from the app besides the core's own list.
STATIC_IMPORTS = {
    '__global_locale', '__locale_mb_cur_max',   # the app's C locale, read by mbstowcs/wcstombs
}


def importable(name, system='gb'):
    """Whether the linked image of a loadable core may resolve this symbol to the app."""
    renamed = {'bb_%s_mem_%s' % (system, t) for t in _CALLS.values()}
    return (_allowed(name) or name in renamed or
            name.startswith('bb_%s_mem_throw_' % system) or name in STATIC_IMPORTS)
