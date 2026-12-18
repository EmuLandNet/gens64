# libmnp

A client of the Mednafen netplay protocol (protocol 3, as Mednafen 1.32 and mednafen-server 0.5.2 use
it), in C, without threads: TCP, login, the frame stream, the commands (states, chat, controllers,
reset / power, integrity, ping). For Gens64 (gens-fltk); LGPL-2.1-or-later, see LICENSE. Written
from the protocol; no code taken from Mednafen.

- `include/mnp/mnp.h` - the interface and how the protocol works.
- `tools/mnp_test.c` - console client: two of them against a server write the frames they get
  (with a state counter and hash) to `NICK.frames`; the files must match. Tested against
  mednafen-server 0.5.2: a player joining late (the server asks another for the state), a state
  loaded by one for all, take / swap of controllers, integrity, Linux and Windows (wine) together.
- `tools/mnp_server.c` - runs the embedded server (`third_party/mednafen-server-0.5.2`, GPL) in a
  thread, twice, as gens-fltk does.

Build the tests: `cmake -S libmnp -B build/mnp -DMNP_TEST_CLIENT=ON
-DMNP_SERVER_DIR=$PWD/third_party/mednafen-server-0.5.2 && ninja -C build/mnp`.
