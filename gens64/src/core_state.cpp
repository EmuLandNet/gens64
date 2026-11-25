// gens64: state of the emulator that the core reads and the interface sets (core_state.h,
// docs/core-split.md). Moved here unchanged from the interface files named below.
#include "gens.h"
#include "G_main.h"
#include "G_ddraw.h"
#include "G_dsound.h"
#include "Rom.h"
#include "wave.h"
#include "scrshot.h"
#include "debugwindow.h"
#include "core_state.h"

// G_main.cpp
char Str_Tmp[1024];
char Gens_Path[1024];
struct Rom *Game = NULL;
int Paused = 0;
int Net_Play = 0;
int Auto_Fix_CS = 0;
int Country = -1;
int Country_Order[3];
int Kaillera_Client_Running = 0;
int Intro_Style = 0;
int SegaCD_Accurate = 1;
int DialogsOpen = 0;		// a dialog is open: no emulation, no hotkeys
int AutoBackupEnabled = 0;
int MustUpdateMenu = 0;		// the menu has to be rebuilt
bool skipLagNow = false;
bool frameadvSkipLag_Rewind_State_Buffer_Valid = false;
int frameSearchFrames = -1;
bool frameSearchInitialized = false;

// G_dsound.cpp, wave.c, scrshot.cpp: sound output and dumps
int Sound_Enable;
int WAV_Dumping = 0;
int GYM_Dumping = 0;
int AVIRecording = 0;
int AVISound = 1;
int AVIWaitMovie = 0;

// G_ddraw.cpp: the frame functions of the running system (Do_Genesis_Frame, ...)
int (*Update_Frame)();
int (*Update_Frame_Fast)();
int Flag_Clr_Scr = 0;

// G_main.cpp: video latency compensation, sound clearing while paused
int VideoLatencyCompensation = 0;
int disableVideoLatencyCompensationCount = 0;
bool soundCleared = false;

// corehooks.cpp: the address, value and PC of the last memory access, for the tracer and Lua
extern "C" {
	unsigned int hook_address;
	unsigned int hook_address_cd;
	unsigned int hook_value;
	unsigned int hook_value_cd;
	unsigned int hook_pc;
	unsigned int hook_pc_cd;
}

// tools
bool s_nextInputCondensedSet = false;	// G_dinput.cpp
int Sprite_Boxing = 0;			// sprite_boxing.cpp
bool g_anyScriptsHighSpeed = false;	// luascript.cpp
int Debugger_Stopped = 0;		// debugwindow.cpp
