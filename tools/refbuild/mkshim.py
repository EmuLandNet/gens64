#!/usr/bin/env python3
"""Generate the include shim for building the Windows-era sources on Linux:
case-insensitive aliases for quoted #includes, svnrev.h, StdAfx.h and MyAES.h for 7z, BaseTsd.h.
Usage: mkshim.py <gens64 dir> <out dir> <svn rev> <mingw include dir> [<folders of src> [<gens64_version.h>]]
<folders of src>: comma-separated, default core,win32,movietest; the emulation core gets a shim of
src/core alone (docs/core-split.md), so that it cannot include a header of the interface by another case.
<gens64_version.h>: where svnrev.h finds it (default: gens64_version.h next to it)."""
import os, re, glob, sys, shutil
root, ci, rev, mingw_inc = sys.argv[1:5]
srcdirs = [root + '/src/' + d for d in (sys.argv[5] if len(sys.argv) > 5 else 'core,win32,movietest').split(',')]
version_h = sys.argv[6] if len(sys.argv) > 6 else 'gens64_version.h'
os.makedirs(ci, exist_ok=True)
def write(name, text):
    p = os.path.join(ci, name)
    if not os.path.exists(p) or open(p).read() != text:
        open(p, 'w').write(text)
write('svnrev.h', '#define SVN_REV "%s"\n#include "%s"\n' % (rev, version_h))
write('StdAfx.h', '#ifndef __STDAFX_H\n#define __STDAFX_H\n#include "%s/7z/CPP/Common/MyWindows.h"\n#include "%s/7z/CPP/Common/NewHandler.h"\n#endif\n' % (root, root))
write('MyAES.h', '#include "%s/7z/CPP/7zip/Crypto/MyAes.h"\n' % root)
links = {'BaseTsd.h': os.path.join(mingw_inc, 'basetsd.h')}
dirs = srcdirs + [root+'/dependencies', root+'/7z/CPP', root+'/7z', root]
index = {}
for d in srcdirs + [root+'/dependencies', root+'/dependencies/DirectX', root+'/dependencies/lua/src', root+'/dependencies/mp3_dec']:
    if not os.path.isdir(d): continue  # mp3_dec: only in the old revisions
    for f in sorted(os.listdir(d)): index.setdefault(f.lower(), os.path.join(d, f))
for s in sorted(sum([glob.glob(d+'/*.[ch]') + glob.glob(d+'/*.cpp') for d in srcdirs], []) + glob.glob(root+'/dependencies/mp3_dec/*')):
    for inc in re.findall(r'#\s*include\s*"([^"]+)"', open(s, errors='replace').read()):
        if os.path.exists(os.path.join(os.path.dirname(s), inc)) or any(os.path.exists(os.path.join(d, inc)) for d in dirs): continue
        key = inc.replace('\\', '/').split('/')[-1].lower()
        if key in index: links[inc] = index[key]
for name, target in links.items():
    p = os.path.join(ci, name)
    if os.path.lexists(p):
        if os.path.islink(p) and os.readlink(p) == target: continue
        os.remove(p)
    os.symlink(target, p)
shutil.copyfile(os.path.join(os.path.dirname(__file__), 'msvc_compat.h'), os.path.join(ci, 'msvc_compat.h'))
