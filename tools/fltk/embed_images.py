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

# each size from its entry with the most colours (Pillow takes the first one: the 16-colour image)
import struct
ico = open(os.path.join(res, 'sonic.ico'), 'rb').read()
best = {}
for i in range(struct.unpack_from('<H', ico, 4)[0]):
    e = 6 + 16 * i
    w = ico[e] or 256
    size, off = struct.unpack_from('<II', ico, e + 8)
    bits = struct.unpack_from('<H', ico, off + 14)[0]
    if w not in best or bits > best[w][0]:
        best[w] = (bits, ico[e:e + 16], ico[off:off + size])
for size in (32, 16):
    bits, entry, data = best[size]
    one = struct.pack('<HHH', 0, 1, 1) + entry[:12] + struct.pack('<I', 22) + data
    array('icon_sonic_%d' % size, png(Image.open(io.BytesIO(one)).convert('RGBA')))
array('logo_gens', png(Image.open(os.path.join(res, 'gens_small.bmp')).convert('RGB')))

with open(os.path.join(root, 'src', 'fltk', 'fltk_images.h'), 'w') as f:
    f.write('// gens64: made by tools/fltk/embed_images.py from resource/sonic.ico (the window icon of Gens.exe)\n'
            '// and resource/gens_small.bmp (the logo of its About box): PNG data\n\n')
    f.write('\n\n'.join(out) + '\n')
