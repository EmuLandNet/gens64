#!/usr/bin/env python3
# gens64: the pictures of gens-fltk (the Sonic icon of Gens.exe's window, the logo of its About box) as PNG
# data in gens64/src/fltk/fltk_images.h, from gens64/resource/ (needs Pillow; the header is in the repository,
# so the build does not run this). Usage: python3 tools/fltk/embed_images.py
import io, os
from PIL import Image

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'gens64')
res = os.path.join(root, 'resource')
out = []

def png(im):
    b = io.BytesIO()
    im.save(b, 'PNG', optimize=True)
    return b.getvalue()

def array(name, data):
    lines = ['static const unsigned char %s[%d] = {' % (name, len(data))]
    for i in range(0, len(data), 20):
        lines.append('\t' + ', '.join('0x%02X' % c for c in data[i:i + 20]) + ',')
    lines.append('};')
    out.append('\n'.join(lines))

ico = Image.open(os.path.join(res, 'sonic.ico'))
for size in (32, 16):
    ico.size = (size, size)
    array('icon_sonic_%d' % size, png(ico.convert('RGBA')))
array('logo_gens', png(Image.open(os.path.join(res, 'gens_small.bmp')).convert('RGB')))

with open(os.path.join(root, 'src', 'fltk', 'fltk_images.h'), 'w') as f:
    f.write('// gens64: made by tools/fltk/embed_images.py from resource/sonic.ico (the window icon of Gens.exe)\n'
            '// and resource/gens_small.bmp (the logo of its About box): PNG data\n\n')
    f.write('\n\n'.join(out) + '\n')
