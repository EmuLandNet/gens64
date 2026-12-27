# Gens64

Gens64 is a Sega Mega Drive / Genesis, Sega CD / Mega CD and 32X emulator for Linux and Windows, built
on [Gens Re-Recording](https://github.com/TASEmulators/gens-rerecording) (v11c, SVN r341). It runs as a
native 64-bit program. Movies (.gmv) recorded with Gens Re-Recording r341 play back in sync: the test
suite of 19 movies (Mega Drive, Sega CD, 32X) matches the original build frame by frame.

Version: 2.32 WIP.

Forum topic: https://www.emu-land.net/forum/index.php?topic=93643

There are two programs:

- `gens-fltk` — the main program since 2.30: a new interface on FLTK for Linux (x86-64) and 64-bit
  Windows (7 to 11). It reads the same `gens.cfg` and has the menus, keys and tools of Gens.exe.
- `Gens.exe` — the classic WinAPI interface of Gens RR (Windows, 64-bit and 32-bit; the 32-bit build
  runs on Windows XP).

## What is new compared to Gens Re-Recording r341

- 64-bit builds. The assembly code of the CPU and video cores was translated to C, and each part was
  checked against the original code and the movie suite. The emulation core is a library without the
  Windows API and builds on Linux.
- Sega CD: mode 1 (a cartridge with the Sega CD, also the "Mode 1" CD music hacks), Sega CD + 32X from
  the disc (Night Trap 32X) and with a cartridge (Doom CD32X Fusion), the 32X RAM cartridge (OpenLara),
  audio tracks in WAV, MP3, Ogg Vorbis and FLAC (decoded as they play; CUE and ISO + NN.ext), cues with
  audio tracks only (music CDs play in the BIOS's CD player), CHD images, disc images in zip / 7z archives.
- Cartridge hardware: Paprium (high-level emulation of the cartridge's processor and its music), the SVP
  chip (SSP1601 DSP), the T-5740 mapper with SPI EEPROM saves, flash memory saves, Super Fighter Team
  boards, the MP3 music player of the KAISER WAVE board, the MegaSD (ROM write mode, and CD music of the
  "MD+" hacks), DMA from the
  cartridge's SRAM, ROMs up to 128 MB (Sega and Mega Everdrive mappers, also for the 32X), TMSS.
- 32X fixes: PWM fed by DMA (DREQ1 from the PWM timer), CMD interrupt flags readable until the SH2
  clears them, SH2 DMA lengths, the SH2 timers and the priority bit of the 32X layer.
- Sound: the YM2612 heard through ymfm (YM2612 or YM3438), PSG, Sega CD PCM and 32X PWM through
  band-limited steps, as in Genesis Plus GX; the old Gens sound stays as Sound > YM2612 core > Gens core.
  What the game reads, savestates and movies are the same with either.
- Picture: OpenGL output, RetroArch slang shaders through librashader (a chain of presets with their
  parameters; 42 presets come with the program), integer scaling, borderless full screen.
- Controllers: EA 4 Way Play next to the Team Player, a port with nothing plugged in ("none").
- 68000 speed setting and 2 MB of extra RAM, stored in movies and savestates.
- Netplay: gens-fltk uses the Mednafen netplay protocol and can run its own server; Gens.exe uses its
  own Kaillera client (`libkaillera/`).
- Video recording without system codecs: AVI (ZMBV or uncompressed, OpenDML, no size limit), PNG frames
  with WAV, MP4 and MKV through ffmpeg. VGM / VGZ playback.
- Debugger, RAM Dump (with editing, see below), VDP RAM / Sprites viewers, 32X layers, sprite boxes and
  Lua additions from the Gens r57shell mod.
- Interface in English and Russian, light, dark and system themes.
- Many smaller fixes and additions: see the commit history.

## Running gens-fltk

- **Linux:** the program looks for `gens.cfg` in `~/.config/gens64/`, next to the program and in the
  current folder. At the first start it asks where to keep its files: next to the program (portable)
  or in the home folder (`~/.config/gens64`, `~/.local/share/gens64`).
- **Windows:** `gens.cfg` and the data folders are next to `gens-fltk.exe`.
- **BIOS files** (Sega CD, 32X, TMSS): Options > BIOS Files. A field may name a folder: the right file is
  found there by itself.
- **Shaders** need the librashader library next to the program (`librashader.so` / `librashader.dll`)
  and OpenGL 3.3. Without it the picture is shown without shaders.
- **MP4 / MKV recording** needs ffmpeg (found in PATH, or set its path in Tools > Video > Recording
  Settings).
- File > Load Content opens ROMs and disc images; a disc image that is not a Sega CD game (a music CD,
  for example) starts the Sega CD BIOS with it. Saves (.srm, .brm) are kept next to the ROM or image.
- File > Load ROM + CD opens a cartridge with a disc image (a .cue or .chd). Add-on: **Sega CD** (mode 1:
  Pier Solar, Doom CD32X Fusion, the "Mode 1" CD music hacks such as Earthworm Jim 2 or Top Gear 2),
  **MegaSD** (the CD music of the "MD+" hacks: Streets of Rage, Comix Zone, Rocket Knight Adventures), or
  **Auto**: MegaSD if the .cue has the MegaSD's `REM LOOP` / `REM NOLOOP` lines, otherwise the Sega CD.
  The MegaSD needs no BIOS.

## Memory editor (Tools > RAM Dump)

RAM Dump shows memory as a hex dump and edits it like a hex editor.

- **Typing:** two hex digits replace the byte under the cursor; the first one shows as `5_`, and Esc or
  Backspace cancels it. After the byte is written the cursor moves on.
- **Characters:** Tab switches to the character column, where a printable character is written as ASCII.
- **Moving:** arrows, Page Up / Page Down, Home / End (with Ctrl: the start or end of the memory area);
  with Shift they select.
- **Paste:** Ctrl+V pastes from the cursor: hex numbers (spaces, other characters and `0x` are skipped),
  or in the character column the characters themselves.
- **Undo:** Ctrl+Z undoes an edit; a paste is undone in one step. Undo and Paste are also in the Edit
  menu.
- **Highlight:** edited bytes stay reddish until a savestate is loaded (from a file or in netplay) or
  another game is opened. The internal loads of rewinding and frame search keep the highlight.
- **Read only** in netplay and while a movie is being recorded (the window title says so). During movie
  playback editing works.
- **Memory menu:** 68000 RAM, Z80 RAM, SRAM, VRAM, CRAM, VSRAM, Sega CD PRG RAM and Word RAM (2M or 1M,
  by the current mode), 32X SDRAM. Areas the running system does not have are greyed out; if the area
  shown disappears when the system changes, the window switches to 68000 RAM.
- Editing VRAM, CRAM or VSRAM while paused redraws the game picture at once; RAM Watch is updated at
  once too.
- SRAM is there also for games without saves (Comix Zone, for one): Gens gives every game an SRAM area.

## Netplay (gens-fltk)

File > Netplay connects to any public Mednafen server, or to your own: "Start server" runs one inside
the emulator (port 4046) and tries to open the port on the router (UPnP IGD or NAT-PMP). The host
starts the game for everyone; players with the host's game take the host's settings automatically (a
line in the log says which), and they are restored when netplay ends. The emulators compare their
state every 120 frames and the host resends its state when someone differs. Windows and Linux play
together. Movies can be recorded during netplay.

## Building

The build runs on Linux and cross-compiles for Windows. It needs CMake 3.20 or newer, Ninja, clang and
Python 3. gens-fltk on Linux also needs the X11, Xft, Xinerama, Xfixes, Xcursor and fontconfig
development packages, and for the sound the ALSA, PulseAudio and PipeWire ones (e.g.
`libasound2-dev libpulse-dev libpipewire-0.3-dev`: SDL loads these libraries at run time).

Linux:

```
CC=clang CXX=clang++ cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build/linux gens-fltk
```

A Linux build that runs on systems with glibc 2.30 and newer is made with zig (`pip install ziglang`);
the C++ library is linked in, only X11, Xft and fontconfig come from the system:

```
CC=$PWD/tools/zig/zcc CXX=$PWD/tools/zig/zc++ cmake -S . -B build/zig -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_AR=$PWD/tools/zig/zar -DCMAKE_RANLIB=$PWD/tools/zig/zranlib \
  -DCMAKE_LIBRARY_PATH=/usr/lib/x86_64-linux-gnu -DCMAKE_INCLUDE_PATH=/usr/include \
  -DCMAKE_EXE_LINKER_FLAGS=-Wl,--allow-shlib-undefined
ninja -C build/zig gens-fltk && strip build/zig/gens-fltk
```

Windows, 64-bit (`gens-fltk.exe` and `Gens.exe`; needs the mingw-w64 headers, libraries and binutils,
on Ubuntu `g++-mingw-w64-x86-64`):

```
cmake -S . -B build/w64 -G Ninja --toolchain cmake/toolchain-x86_64-mingw-clang.cmake -DCMAKE_BUILD_TYPE=Release
ninja -C build/w64
```

Windows, 32-bit (`Gens.exe` only; needs `g++-mingw-w64-i686`, a host C compiler and Wine, which the
configure step requires: it runs the original NASMW assembler when original assembly modules are
selected for comparison builds):

```
cmake -S . -B build/ref -G Ninja --toolchain cmake/toolchain-i686-mingw-clang.cmake
ninja -C build/ref
```

`-DGENS64_FLTK=OFF` leaves `gens-fltk` out (the core and `gens-movietest` only).

The librashader library is not built here; how our `librashader.so` / `librashader.dll` are built
(OpenGL only, no Visual C++ runtime) is in `third_party/librashader-0.12.1/README.gens64.md`.

The Kaillera client of Gens.exe, `kailleraclient.dll`, builds on its own, once for each architecture;
put it next to `Gens.exe` of the same architecture:

```
cmake -S libkaillera -B build/kc64 -G Ninja --toolchain cmake/toolchain-x86_64-mingw-clang.cmake
ninja -C build/kc64
cmake -S libkaillera -B build/kc32 -G Ninja --toolchain cmake/toolchain-i686-mingw-clang.cmake
ninja -C build/kc32
```

`gens-movietest` plays movies without a window and writes per-frame state hashes;
`tools/movietest.py` runs the movie suite with it (the ROMs and movies are not included).

## Folders

- `gens64/` — the emulator source: `src/core` (the emulation core), `src/fltk` (gens-fltk),
  `src/win32` (Gens.exe), `src/movietest`;
- `libmnp/` — the Mednafen netplay client of gens-fltk (LGPL 2.1 or later);
- `libkaillera/` — the Kaillera netplay client of Gens.exe (LGPL 2.1 or later);
- `third_party/` — libraries used by the build (FLTK, SDL3, ymfm, libchdr, LZMA SDK, zlib, libpng,
  minimp3, mednafen-server, miniupnpc, libnatpmp, the librashader headers);
- `shaders/` — the slang shader presets that come with gens-fltk (from libretro/slang-shaders);
- `cmake/` — toolchain files;
- `tools/` — the 68000 core generator, build helpers and test scripts;
- `tests/` — the movie regression suite (frame hashes).

## Authors and license

Gens was written by Stéphane Dallongeville and the Gens development team. Gens Re-Recording is by
Jyzero, Nitsuja and Upthorn, with adelikat, gocha, feos and the TASVideos community (see the commit
history); the Gens r57shell mod is by r57shell. Gens64: 2026 by Iron (emu-land.net) with Claude
(Anthropic). The parts taken from Genesis Plus GX by Eke-Eke and the other libraries and code are
listed in Help > About.

Gens64 is distributed under the GNU General Public License, version 2 (see `COPYING`). `libmnp/` and
`libkaillera/` are under the GNU Lesser General Public License 2.1 or later (see their `LICENSE`
files). The libraries in `third_party/` and the shaders in `shaders/` keep their own licenses.
