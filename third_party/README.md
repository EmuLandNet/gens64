# third_party

Sources of libraries that the legacy 32-bit build links as prebuilt MSVC `.lib` files
(`gens64/dependencies/libs`), for builds that cannot use those (x86-64). Same versions as the
headers in `gens64/src` (identical files), taken from the upstream git tags:

- `zlib-1.1.3/` — https://github.com/madler/zlib tag `v1.1.3` (library sources only).
- `libpng-1.2.0/` — https://github.com/pnggroup/libpng tag `v1.2.0` (library sources only; the
  MMX assembler readers `pnggccrd.c`/`pngvcrd.c` are not used, `PNG_NO_ASSEMBLER_CODE`).
- `minimp3/` — https://github.com/lieff/minimp3 (`minimp3.h`, `minimp3_ex.h`; public domain, CC0),
  the copy shipped with Genesis Plus GX (`core/sound/minimp3`). MP3 music of the YX5200 player
  (Death & Lead, The Secret Of The Four Winds). Also the MP3 audio tracks of Sega CD discs (`src/core/cdda_dec.c`, 25.12).
- `stb_vorbis-1.25/` — `stb_vorbis.c` v1.25 of https://github.com/nothings/stb (commit 21866938, public
  domain or MIT, Sean Barrett). Ogg Vorbis audio tracks of Sega CD discs (`src/core/cdda_dec.c`); FLAC tracks
  use the `dr_flac.h` of `libchdr/` below.
- `libchdr/` — https://github.com/rtissera/libchdr (BSD 3-clause, Romain Tisserand), the copy shipped
  with Genesis Plus GX (`libretro/deps/libchdr`), with its dependencies from the same place:
  `deps/zstd` (Zstandard, BSD, Meta), `deps/lzma-19.00` (LZMA SDK, public domain, Igor Pavlov),
  `deps/zlib-1.2.11` (zlib license, Jean-loup Gailly and Mark Adler), `include/dr_libs/dr_flac.h`
  (public domain / MIT-0, David Reid). Built as `gens_chd` (gens64/CMakeLists.txt): zlib with
  `Z_PREFIX` and the LZMA symbols renamed (`compat/lzma_rename.h`) so they do not clash with the zlib
  and 7-Zip sources of Gens; `compat/retro_inline.h` replaces the libretro-common header. CHD images
  for Sega CD.
- `mednafen-server-0.5.2/` — the netplay server of Mednafen (https://mednafen.github.io/,
  GPL-2.0-or-later, `mednafen-server-0.5.2.tar.xz`), patched to run inside gens-fltk ("start my own
  server") and on Windows; see its `README.gens64.md`.
- `miniupnpc-2.3.5/` — https://github.com/miniupnp/miniupnp tag `miniupnpc_2_3_5`, the library sources of
  `miniupnpc/` (BSD 3-clause, Thomas Bernard). `libnatpmp-20120821/` — https://github.com/miniupnp/libnatpmp
  (BSD 3-clause, Thomas Bernard), master at b410f06 (17.12.2026; the last release, 20120821, is in
  `VERSION`), the library sources. Static libraries `gens_miniupnpc` / `gens_natpmp`
  (`CMakeLists.gens64.cmake`): gens-fltk netplay opens the port of its own server on the router (UPnP
  IGD, else NAT-PMP).
