// gens64: what gens-movietest gives the emulation core instead of the interface (docs/core-split.md):
// core_host.h for a console program, and empty stand-ins for the interface functions the core still
// calls through core_host.h (screen messages, menu, sound output and dumps, Lua, RAM search).
// Only what the core declares for its host: nothing of the interface. Threads and time, files without
// archives and the missing CD drive are in src/hostlib (shared with gens-fltk).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core_host.h"
#include "hashlog.h"
#include "sound_core.h"
#include "gens.h"
#include "core_state.h"
#include "Mem_M68k.h"
#include "ym2612.h"
#include "psg.h"
#include "pcm.h"
#include "pwm.h"
#include "paprium.h"	// Datenmeister_Enable
#include "Cd_sys.h"

// ---- core_host.h ----

extern "C" void Core_Message(const char *caption, const char *text)
{
	fprintf(stderr, "[batch] %s: %s\n", caption ? caption : "", text ? text : "");
	char note[300];
	snprintf(note, sizeof(note), "dialog: %s", caption ? caption : "");
	HashLog_Note(note);
}

extern "C" int Core_Ask(const char *caption, const char *text, int def_yes)
{
	Core_Message(caption, text);
	return def_yes;
}

extern "C" void Core_Info_L(const char *key, const char *def)
{
	extern char Str_Tmp[1024];
	strncpy(Str_Tmp, def, 1023);	// as MESSAGE_L: the text goes through Str_Tmp
	Str_Tmp[1023] = 0;
}

extern "C" void Core_Set_Title(const char *title) {}
extern "C" void Core_Frame_Timer_Reset(void) {}
extern "C" void Core_Sound_Restart(void) { Sound_Set_Tables(); }	// Init_Sound without the output
extern "C" void Core_Show_Screen(void) {}

// Change_Sound (G_main.cpp) without the output: always starts
extern "C" int Core_Change_Sound(void)
{
	if (Sound_Enable)
	{
		Sound_Enable = 0;
		YM2612_Enable = PSG_Enable = DAC_Enable = PWM_Enable = CDDA_Enable = Datenmeister_Enable = 0;	// not PCM_Enable
	}
	else
	{
		Sound_Set_Tables();	// Init_Sound
		Sound_Enable = 1;
		Z80_State |= 1;		// Change_Z80
		YM2612_Enable = PSG_Enable = DAC_Enable = PCM_Enable = PWM_Enable = CDDA_Enable = Datenmeister_Enable = 1;
	}
	return 1;
}
extern "C" int Core_Choose_CD_Image(char *name) { return 0; }
// gens64: a line at the end: frames played and the speed (stderr; the hash log is unchanged)
extern "C" unsigned int Movietest_Start_Ms;
extern "C" void Core_Exit(int code)
{
	extern unsigned int FrameCount;
	unsigned int ms = Core_Time_Ms() - Movietest_Start_Ms;
	fprintf(stderr, "gens-movietest: %u frames in %.1f s (%.0f frames/s)\n", FrameCount, ms / 1000.0,
		ms ? FrameCount * 1000.0 / ms : 0.0);
	fflush(NULL);
	exit(code);
}


// screen, menu, keys, sound output and dumps: nothing to show or play
extern "C" void Core_Info(const char *text) {}
extern "C" void Core_Info_For(const char *text, int ms) {}
extern "C" void Core_Info_Later(const char *text, int ms) {}
extern "C" void Core_Checksum_Fixed(unsigned int from, unsigned int to, int fixed) {}
extern "C" void Core_Movie_Warning(const char *title, const char *head, const char *reason, int a, int b)
{
	fprintf(stderr, "%s: %s\n", title, head);
	fprintf(stderr, reason, a, b);
	fprintf(stderr, "\n");
}
extern "C" void Core_Pause_Screen(void) {}
extern "C" void Core_Check_Hotkeys(void) {}
extern "C" void Core_Menu_Changed(void) {}
extern "C" void Core_Read_Controllers(void) {}	// no controllers: only the movie's input
extern "C" void Core_Sound_Clear(void) {}
// -wav: the frame's sound, raw 16-bit stereo at Sound_Rate (to check the sound without a window)
FILE *Movietest_Wav;
extern "C" int Seg_L[882], Seg_R[882], Seg_Length;
extern "C" void Core_Sound_Frame_Done(void)
{
	if (!Movietest_Wav)
	{
		memset(Seg_L, 0, sizeof(int) * 882);	// the sound made with -sndcore: dropped
		memset(Seg_R, 0, sizeof(int) * 882);
		return;
	}
	short out[882 * 2];
	for (int i = 0; i < Seg_Length && i < 882; i++)
	{
		int l = Seg_L[i], r = Seg_R[i];
		out[i * 2] = (short) (l > 32767 ? 32767 : l < -32768 ? -32768 : l);
		out[i * 2 + 1] = (short) (r > 32767 ? 32767 : r < -32768 ? -32768 : r);
	}
	fwrite(out, 4, Seg_Length, Movietest_Wav);
	memset(Seg_L, 0, sizeof(int) * 882);
	memset(Seg_R, 0, sizeof(int) * 882);
}
extern "C" void Core_Video_Frame_Done(int rendered) {}
extern "C" void Core_Dumps_Stop(void) {}
extern "C" void Core_CC_Close(void) {}

// tools: none (no Lua, RAM search, sprite boxes, GYM dump, tracer)
extern "C" void Core_Lua_Event(int calltype) {}
extern "C" void Core_Lua_Stop_All(void) {}
extern "C" void Core_Lua_Restart_All(void) {}
extern "C" void Core_Lua_Enable_Stop(int enable) {}
extern "C" void Core_Lua_Save_State(int stateNumber, const char *Name) {}
extern "C" void Core_Lua_Load_State(int stateNumber, const char *Name) {}
extern "C" void Core_Ram_Search_Update(void) {}
extern "C" void Core_Ram_Search_Reset(void) {}
extern "C" void Core_Draw_Sprite_Boxes(void) {}
extern "C" void Core_GYM_Write(char v0, char v1, char v2) {}
extern "C" void Core_Trace_Access(int what) {}
extern "C" void Core_Trace_Exec(int cd) {}
