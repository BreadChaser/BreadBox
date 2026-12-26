"""Compile complete production controller functions with fake platform boundaries."""
from pathlib import Path
import re
ROOT = Path(__file__).resolve().parents[2]
def function(source, name):
    annotation = (r'PSX3D_COLD(?:_FN\(\w+\))?|BB_MENU_CODE|BB_FRAME_CODE\(\w+\)'
                  r'|__attribute__\(\((?:[^()\n]|\([^()\n]*\))*\)\)')
    prefix = rf'(?:(?:static|{annotation})[ \t]+)*'
    pattern = rf'^[ \t]*{prefix}[\w \t*]+\b{re.escape(name)}\([^;{{}}]*\)\s*\{{'
    m = re.search(pattern, source, re.M)
    assert m, name
    start = m.start()
    # A blank/comment before the return type is not part of the declaration.
    declaration = source[start:source.index('{', m.start())]
    while declaration.startswith('\n'):
        start += 1
        declaration = declaration[1:]
    i = source.index('{', m.start()) + 1
    depth = 1
    while depth:
        depth += (source[i] == '{') - (source[i] == '}')
        i += 1
    return source[start:i]
def strip_image_guards(text):
    """Source cut out of a file that has home-image conditionals (BB_HOME_IMAGE_BUILD): these hosts build no image, so
    keep what the non-image build compiles and drop the guard lines, including an #endif whose #if the cut left out."""
    out, stack = [], []   # stack: what each open conditional is (True: an image guard being dropped)
    drop_else = False
    for line in text.splitlines(True):
        word = line.split(None, 1)[0] if line.startswith('#') else ''
        if word in ('#if', '#ifdef', '#ifndef'):
            guard = line.split()[0:2] == ['#ifndef', 'BB_HOME_IMAGE_BUILD']
            image = line.split()[0:2] == ['#ifdef', 'BB_HOME_IMAGE_BUILD']
            stack.append(('keep' if guard else 'image' if image else None, drop_else))
            drop_else = image
            if guard or image:
                continue
        elif word == '#else' and stack and stack[-1][0] == 'image':
            drop_else = False
            continue
        elif word == '#endif':
            if not stack:
                continue   # its #if is before the cut
            kind, drop_else = stack.pop()
            if kind:
                continue
        if not drop_else:
            out.append(line)
    return ''.join(out)

if __name__ == '__main__':
    import sys
    source = (ROOT/sys.argv[1]).read_text()
    print('\n'.join(function(source, name) for name in sys.argv[2:]))
