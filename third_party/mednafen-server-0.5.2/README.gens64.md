# mednafen-server 0.5.2 in Gens64

The netplay server of Mednafen (https://mednafen.github.io/, GPL-2.0-or-later, see COPYING), from
`mednafen-server-0.5.2.tar.xz`: only the files needed (`src/`, COPYING, AUTHORS, README, ChangeLog,
NEWS, standard.conf). gens-fltk can start it in a thread ("start my own server") and connect to it
like to any Mednafen server (libmnp).

Changes (all marked "gens64"):
- `src/gens64_compat.h` (new): Winsock on Windows (socket type, non-blocking, errors, casts of
  buffers), the same names on POSIX.
- `src/gens64_embed.h` (new): `mednafen_server_run(config)` - port, clients, password, timeouts,
  a stop flag, a log callback.
- `src/mednafen-server.cpp`: includes through the compat header; `TCPSocket` / listen sockets of
  the socket type; `close` / `fcntl` / `errno` of sockets through the compat header; with
  `GENS64_EMBED`: `main` is `server_main`, the configuration comes from the config structure instead
  of the file, `printf` / `puts` go to the log callback, `exit(-1)` returns, the big loop ends on the
  stop flag, everything is freed afterwards (`server_cleanup`), WSAStartup on Windows. Without
  `GENS64_EMBED` it builds the standalone server as before.
- `src/time64.cpp`: QueryPerformanceCounter and Sleep on Windows.
- The protocol is not changed.
