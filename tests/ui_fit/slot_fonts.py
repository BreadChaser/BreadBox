"""Read the shipped faces' advances and reproduce ui_font.c's cap normalization."""
from struct import unpack_from

def advances(path):
    b = path.read_bytes()
    t, c, m = unpack_from('<III', b, 36)
    w, h = b[t:t+2]
    _, sheets, fmt, cols, _, width, _, data = unpack_from('<I6HI', b, t+4)
    assert sheets == 1 and fmt == 11  # A4
    glyph = {}
    while m:
        first, last, kind, _, link, offset = unpack_from('<HHHHIH', b, m)
        if not kind:
            glyph.update((chr(cp), offset + cp-first) for cp in range(first, last+1))
        m = link
    rows = []
    for ch in 'HEILTxz':
        x0 = (glyph[ch] % cols)*(w+1)+1
        y0 = (glyph[ch] // cols)*(h+1)+1
        for y in range(h):
            for x in range(b[c+8+3*glyph[ch]+1]):
                a, d = x+x0, y+y0
                pos = (d//8*(width//8)+a//8)*64
                for bit in range(3):
                    pos += ((a & (1<<bit)) + 2*(d & (1<<bit))) << bit
                if (b[data+pos//2] >> (4*(pos%2))) & 8:
                    rows.append(y)
                    break
    scale = min(1.55, max(.75, 20.2*h/(30*(max(rows)-min(rows)+1))))
    return {ch:b[c+8+3*i+2]*scale*30/h for ch,i in glyph.items()}

def check(exe, root, clean):
    import subprocess
    for face in ('hand','clean','title','mono','pixel','rounded'):
        a = clean if face == 'clean' else advances(root/'assets/romfs/font'/(face+'.bcfnt'))
        advances_line = ' '.join(str(a.get(chr(c), a['M'])) for c in range(32,127))
        advances_line += ' ' + str(a.get('·', a['M']))
        values = ['< 1 min','59 min','Empty','999h 59m','1193046h 28m']
        subprocess.run([exe,*('Active · '+v for v in values)],input=advances_line,text=True,check=True)
