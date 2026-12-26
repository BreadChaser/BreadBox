#!/usr/bin/env python3
"""Compiler cache wrapper for pinned builds (uses ccache when installed, else content-hashed fallback).

Usage: ccache-shim.py COMPILER [ARGS...]
Active only when CCACHE_DIR is set and BB_CCACHE != 0. Never changes compiler output:
hashes compiler binary content, exact compiler flags, preprocessed source (-E), and SOURCE_DATE_EPOCH.
Caches only single-object (-c ... -o OUT.o) invocations and preserves -MF/-MT/-MD/-MMD depfiles.
"""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def file_sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 16), b''):
            h.update(chunk)
    return h.hexdigest()


def parse_compile(args):
    """Return (obj_path, dep_path, pp_args) if single-object -c compilation, else None."""
    if '-c' not in args:
        return None
    for bad in ('-E', '-S', '-M', '-MM', '-fsyntax-only', '--version', '-dumpmachine', '-dumpversion', '-'):
        if bad in args:
            return None
    obj = None
    dep = None
    pp_args = []
    skip_next = False
    i = 0
    while i < len(args):
        a = args[i]
        if a == '-o' and i + 1 < len(args):
            obj = args[i + 1]
            i += 2
            continue
        if a.startswith('-o') and len(a) > 2:
            obj = a[2:]
            i += 1
            continue
        if a == '-MF' and i + 1 < len(args):
            dep = args[i + 1]
            i += 2
            continue
        if a.startswith('-MF') and len(a) > 3:
            dep = a[3:]
            i += 1
            continue
        if a in ('-MT', '-MQ') and i + 1 < len(args):
            i += 2
            continue
        if a in ('-c', '-MD', '-MMD', '-MP'):
            i += 1
            continue
        pp_args.append(a)
        i += 1
    if not obj:
        return None
    if dep is None and ('-MD' in args or '-MMD' in args):
        dep = str(Path(obj).with_suffix('.d'))
    return obj, dep, pp_args


def atomic_copy(src, dst):
    dst = Path(dst)
    dst.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix='.ccache-', dir=dst.parent)
    os.close(fd)
    try:
        shutil.copyfile(src, tmp)
        os.replace(tmp, dst)
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)


def main():
    if len(sys.argv) < 2:
        sys.exit('usage: ccache-shim.py COMPILER [ARGS...]')
    compiler, args = sys.argv[1], sys.argv[2:]
    cache_dir = os.environ.get('CCACHE_DIR', '')
    if os.environ.get('BB_CCACHE', '1') == '0' or not cache_dir:
        os.execvp(compiler, [compiler, *args])
    real_ccache = shutil.which('ccache')
    if real_ccache:
        os.execv(real_ccache, [real_ccache, compiler, *args])

    parsed = parse_compile(args)
    if not parsed:
        os.execvp(compiler, [compiler, *args])
    obj, dep, pp_args = parsed

    # Preprocess to get exact transitive header/macro input; if preprocessing fails, run compiler directly.
    pp = subprocess.run([compiler, '-E', *pp_args], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    if pp.returncode != 0:
        os.execvp(compiler, [compiler, *args])

    real_comp = shutil.which(compiler) or compiler
    h = hashlib.sha256()
    h.update(b'bb-ccache-v1\0')
    h.update(file_sha256(real_comp).encode() if os.path.isfile(real_comp) else compiler.encode())
    h.update(b'\0')
    h.update(os.getcwd().encode())
    h.update(b'\0')
    h.update(os.environ.get('SOURCE_DATE_EPOCH', '').encode())
    h.update(b'\0')
    for a in args:
        h.update(a.encode())
        h.update(b'\0')
    h.update(pp.stdout)
    key = h.hexdigest()

    bucket = Path(cache_dir) / 'py-v1' / key[:2]
    c_obj = bucket / (key + '.o')
    c_dep = bucket / (key + '.d')
    if c_obj.is_file() and (dep is None or c_dep.is_file()):
        atomic_copy(c_obj, obj)
        if dep is not None:
            atomic_copy(c_dep, dep)
        return 0

    res = subprocess.run([compiler, *args])
    if res.returncode == 0 and os.path.isfile(obj):
        bucket.mkdir(parents=True, exist_ok=True)
        atomic_copy(obj, c_obj)
        if dep is not None and os.path.isfile(dep):
            atomic_copy(dep, c_dep)
    return res.returncode


if __name__ == '__main__':
    sys.exit(main())
