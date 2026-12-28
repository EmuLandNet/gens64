/* gens64: state of the emulator that the core reads and the interface sets (docs/core-split.md).
   The variables used to be defined in the interface files (G_main.cpp, G_dsound.cpp, G_ddraw.cpp,
   tools); they are defined in core_state.cpp now, so the core links without the interface.
   The older headers (G_main.h, G_dsound.h, ...) still declare most of them. */
#ifndef GENS64_CORE_STATE_H
#define GENS64_CORE_STATE_H

#ifdef __cplusplus
extern "C" {
#endif
struct Rom;
extern char Str_Tmp[1024];		/* a scratch buffer for messages (the old code shares it) */
extern char Gens_Path[1024];		/* the program's folder, with a trailing separator */
extern struct Rom *Game;		/* the loaded game, NULL if none */
extern int Paused;
extern int Net_Play;
extern int Auto_Fix_CS;
extern int Country;			/* -1 auto, 0 Japan NTSC, 1 USA, 2 Europe, 3 Japan PAL */
extern int Country_Order[3];
extern int Magic_Key;			/* gens64 (28.12): CPU > Country > Magic Key (Gens.cpp) */
extern int MK_Game_Mode, MK_CPU_Mode;	/* the region the game asks for (its header) */
int Gens64_Magic_Key_On(void);		/* the setting, or the movie's while one plays or records */
extern int Kaillera_Client_Running;
extern int Intro_Style;
extern int SegaCD_Accurate;
extern int DialogsOpen;			/* a dialog is open: no emulation, no hotkeys */
extern int AutoBackupEnabled;
extern int MustUpdateMenu;		/* the menu has to be rebuilt */
extern int Sound_Enable;
extern int WAV_Dumping, GYM_Dumping;
extern int AVIRecording, AVISound, AVIWaitMovie;
extern int VideoLatencyCompensation, disableVideoLatencyCompensationCount;
extern int Sprite_Boxing;
extern int Debugger_Stopped;
extern unsigned int hook_address, hook_address_cd, hook_value, hook_value_cd, hook_pc, hook_pc_cd;
#ifdef __cplusplus
}
#endif

/* G_ddraw.h declares these without extern "C" (the same symbols: variables have no C++ names) */
extern int (*Update_Frame)();		/* the frame of the running system (Do_Genesis_Frame, ...) */
extern int (*Update_Frame_Fast)();	/* the same without rendering */
extern int Flag_Clr_Scr;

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
