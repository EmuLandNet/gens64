# shaders

A subset of the slang shaders of RetroArch (https://github.com/libretro/slang-shaders, commit 3f4b8a3 of
13.12.2026) for gens-fltk: the presets of `tools/shaders/subset.txt` with every file they need, in the
same folders (`tools/shaders/collect.py <slang-shaders> shaders` makes it again). Each shader keeps the
licence in its own header (many are GPL, some MIT / public domain); see also README-slang-shaders.md.
gens-fltk loads them at run time (Graphics > Shaders, through librashader): the folder goes beside the
program, or Options > Directories > SHADERS points to it (also to a full copy of slang-shaders).
