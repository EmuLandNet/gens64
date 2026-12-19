#!/usr/bin/env python3
# gens64: copy a subset of libretro/slang-shaders (the presets listed in subset.txt) with every file they
# need: #reference'd presets, the passes, their #include's and the textures (LUTs), keeping the paths
# relative to the root of slang-shaders, so the presets work unchanged.
#   tools/shaders/collect.py <slang-shaders checkout> <output dir>
import os, re, shutil, sys

src, dst = sys.argv[1], sys.argv[2]
here = os.path.dirname(os.path.abspath(__file__))
todo, done = [], set()

def add(path):
    path = os.path.normpath(path)
    if path in done:
        return
    if not os.path.isfile(path):
        print("missing:", os.path.relpath(path, src))
        return
    done.add(path)
    todo.append(path)

def unq(v):
    v = v.strip()
    if v.startswith('"'):
        v = v[1:v.index('"', 1)] if '"' in v[1:] else v[1:]
    else:
        v = v.split('#')[0].strip()
    return v

def preset(path):
    d = os.path.dirname(path)
    keys = {}
    for line in open(path, encoding='utf-8', errors='replace'):
        s = line.strip()
        m = re.match(r'#reference\s+"?([^"]+)"?', s)
        if m:
            add(os.path.join(d, m.group(1)))
            continue
        if s.startswith('#') or '=' not in s:
            continue
        k, v = s.split('=', 1)
        keys[k.strip()] = unq(v)
    for k, v in keys.items():
        if re.fullmatch(r'shader\d+', k):
            add(os.path.join(d, v))
    for t in keys.get('textures', '').split(';'):
        t = t.strip()
        if t and t in keys:
            add(os.path.join(d, keys[t]))

def shader(path):
    d = os.path.dirname(path)
    for line in open(path, encoding='utf-8', errors='replace'):
        m = re.match(r'\s*#include\s+"([^"]+)"', line)
        if m:
            add(os.path.join(d, m.group(1)))

for name in open(os.path.join(here, 'subset.txt')):
    name = name.split('#')[0].strip()
    if name:
        add(os.path.join(src, name))
i = 0
while i < len(todo):
    p = todo[i]
    i += 1
    if p.endswith('.slangp'):
        preset(p)
    elif p.endswith(('.slang', '.inc', '.h', '.glsl', '.hlsl')) or '.' not in os.path.basename(p):
        shader(p)
# fixes of the shaders for OpenGL (librashader makes GLSL 3.30: the interpolation of a varying must be the
# same in both stages, Vulkan / D3D let it pass)
FIXES = {
    # integer varyings: flat in the fragment stage, nothing in the vertex stage -> link error
    'ntsc/shaders/ntsc-blastem.slang': [
        ('layout(location = 2) out int curfield;', 'layout(location = 2) flat out int curfield;'),
        ('layout(location = 3) out int scanlines;', 'layout(location = 3) flat out int scanlines;'),
    ],
}

def fix(rel, out):
    rel = rel.replace(os.sep, '/')
    if rel not in FIXES:
        return
    with open(out, 'rb') as f:
        data = f.read()
    for a, b in FIXES[rel]:
        if a.encode() not in data:
            print("fix not applied:", rel, a)
        data = data.replace(a.encode(), b.encode())
    with open(out, 'wb') as f:
        f.write(data)

total = 0
for p in sorted(done):
    rel = os.path.relpath(p, src)
    if rel.startswith('..'):
        print("outside:", p)
        continue
    out = os.path.join(dst, rel)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    shutil.copy2(p, out)
    fix(rel, out)
    total += os.path.getsize(out)
for lic in ('README.md',):
    if os.path.isfile(os.path.join(src, lic)):
        shutil.copy2(os.path.join(src, lic), os.path.join(dst, 'README-slang-shaders.md'))
print(len(done), "files,", total // 1024, "KB")
