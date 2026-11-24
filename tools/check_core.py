#!/usr/bin/env python3
"""Checks that the emulation core (libgens, a static library) does not use the Windows API.

Usage: check_core.py <nm> <libgens.a> <mingw lib dir>

An object of the core that calls a Windows function has an undefined import symbol __imp_<name>
(__imp__<name>@<n> in 32 bits). The C runtime is imported the same way, so the names are checked
against the Windows import libraries of the toolchain (kernel32, user32, gdi32 ...). Prints the
Windows functions by object and exits 1 if there is any.
"""
import os
import subprocess
import sys

WINDOWS_LIBS = ['kernel32', 'user32', 'gdi32', 'advapi32', 'shell32', 'ole32', 'oleaut32', 'comdlg32',
                'comctl32', 'winmm', 'wsock32', 'ws2_32', 'ddraw', 'dsound', 'dinput', 'dinput8', 'vfw32',
                'htmlhelp', 'shlwapi', 'version', 'imm32']


def symbols(nm, path, undefined):
    args = [nm, '-u' if undefined else '--defined-only', path]
    out = subprocess.run(args, capture_output=True, text=True).stdout
    return out.splitlines()


def main():
    nm, lib, libdir = sys.argv[1:4]
    windows = set()
    for name in WINDOWS_LIBS:
        p = os.path.join(libdir, 'lib%s.a' % name)
        if os.path.exists(p):
            for line in symbols(nm, p, False):
                s = line.split()[-1] if line.strip() else ''
                if s.startswith('__imp_'):
                    windows.add(s)
    obj = None
    bad = {}
    for line in symbols(nm, lib, True):
        line = line.strip()
        if line.endswith(':'):
            obj = line[:-1]
            continue
        s = line.split()[-1] if line else ''
        if s in windows:
            bad.setdefault(obj, set()).add(s)
    if bad:
        print('%s: the core uses the Windows API:' % lib)
        for o in sorted(bad):
            print('  %s: %s' % (o, ' '.join(sorted(bad[o]))))
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
