/* gens64: the emulation core is compiled without the Windows API (docs/core-split.md, stage 3);
   this file stands first in its include path so that an include of <commctrl.h> fails here. */
#error "the emulation core must not include commctrl.h"
