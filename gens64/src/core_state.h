/* gens64: state of the emulator that the core reads and the interface sets (docs/core-split.md).
   The variables used to be defined in the interface files (G_main.cpp, G_dsound.cpp, G_ddraw.cpp,
   tools); they are defined in core_state.cpp now, so the core links without the interface.
   The older headers (G_main.h, G_dsound.h, ...) still declare most of them. */
#ifndef GENS64_CORE_STATE_H
#define GENS64_CORE_STATE_H

#ifdef __cplusplus
/* rewinding and frame search of the frame advance (G_main.cpp); a loaded state invalidates them */
extern bool skipLagNow, frameadvSkipLag_Rewind_State_Buffer_Valid;
extern int frameSearchFrames;
extern bool frameSearchInitialized;
extern bool s_nextInputCondensedSet;	/* G_dinput.cpp: input of the next frame already taken */
extern bool g_anyScriptsHighSpeed;
extern bool soundCleared;		/* G_main.cpp: the sound buffer was cleared while paused */	/* luascript.cpp: a Lua script runs the emulation at full speed */
#endif

#endif
