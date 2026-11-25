// gens64: what gens-movietest gives the emulation core instead of the interface (docs/core-split.md):
// core_host.h for a console program, and empty stand-ins for the interface functions the core still
// calls (screen messages, menu, sound output and dumps, Lua, RAM search, tracer, archives, CD drive).
// The list is the boundary of stage 2: each function here is a place where the core calls the
// interface; it shrinks as they become core_host.h calls.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "core_host.h"
#include "hashlog.h"
#include "sound_core.h"
#include "G_ddraw.h"
#include "G_dsound.h"
#include "G_Input.h"
#include "G_main.h"
#include "wave.h"
#include "CCnet.h"
#include "cd_aspi.h"
#include "tracer.h"
#include "luascript.h"
#include "ram_search.h"
#include "OpenArchive.h"
#include "7zip.h"
#include "gens.h"
#include "core_state.h"
#include "Mem_M68k.h"
#include "ym2612.h"
#include "psg.h"
#include "pcm.h"
#include "pwm.h"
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
		YM2612_Enable = PSG_Enable = DAC_Enable = PWM_Enable = CDDA_Enable = 0;	// not PCM_Enable
	}
	else
	{
		Sound_Set_Tables();	// Init_Sound
		Sound_Enable = 1;
		Z80_State |= 1;		// Change_Z80
		YM2612_Enable = PSG_Enable = DAC_Enable = PCM_Enable = PWM_Enable = CDDA_Enable = 1;
	}
	return 1;
}
extern "C" int Core_Choose_CD_Image(char *name) { return 0; }
extern "C" void Core_Exit(int code) { fflush(NULL); exit(code); }

struct Core_Mutex { CRITICAL_SECTION cs; };

extern "C" Core_Mutex *Core_Mutex_Create(void)
{
	Core_Mutex *m = new Core_Mutex;
	InitializeCriticalSection(&m->cs);
	return m;
}

extern "C" void Core_Mutex_Destroy(Core_Mutex *m)
{
	DeleteCriticalSection(&m->cs);
	delete m;
}

extern "C" void Core_Mutex_Lock(Core_Mutex *m) { EnterCriticalSection(&m->cs); }
extern "C" void Core_Mutex_Unlock(Core_Mutex *m) { LeaveCriticalSection(&m->cs); }

struct Thread_Arg { void (*fn)(void *); void *arg; };

static DWORD WINAPI Thread_Main(LPVOID p)
{
	Thread_Arg a = *(Thread_Arg *) p;
	delete (Thread_Arg *) p;
	a.fn(a.arg);
	return 0;
}

extern "C" int Core_Thread_Start_Low(void (*fn)(void *), void *arg)
{
	Thread_Arg *a = new Thread_Arg;
	a->fn = fn;
	a->arg = arg;
	HANDLE h = CreateThread(NULL, 0, Thread_Main, a, 0, NULL);
	if (!h)
	{
		delete a;
		return 0;
	}
	SetThreadPriority(h, THREAD_PRIORITY_LOWEST);
	CloseHandle(h);
	return 1;
}

extern "C" void Core_Sleep(unsigned int ms) { Sleep(ms); }
extern "C" unsigned int Core_Time_Ms(void) { return GetTickCount(); }

// screen, menu, keys, sound output and dumps: nothing to show or play
extern "C" void Core_Info(const char *text) {}
extern "C" void Core_Info_For(const char *text, int ms) {}
extern "C" void Core_Info_Later(const char *text, int ms) {}
extern "C" void Core_Pause_Screen(void) {}
extern "C" void Core_Check_Hotkeys(void) {}
extern "C" void Core_Menu_Changed(void) {}
extern "C" void Core_Read_Controllers(void) {}	// no controllers: only the movie's input
extern "C" void Core_Sound_Clear(void) {}
extern "C" void Core_Sound_Frame_Done(void) {}
extern "C" void Core_Dumps_Stop(void) {}
extern "C" void Core_CC_Close(void) {}

// ---- interface functions the core still calls (tools and the GYM dump) ----

int Update_GYM_Dump(int v0, int v1, unsigned char v2) { return 1; }	// GYM_Dumping stays 0

// Lua, RAM search, sprite boxes, tracer
void CallRegisteredLuaFunctions(LuaCallID calltype) {}
void CallRegisteredLuaSaveFunctions(int savestateNumber, LuaSaveData &saveData) {}
void CallRegisteredLuaLoadFunctions(int savestateNumber, const LuaSaveData &saveData) {}
void LuaSaveData::ExportRecords(void *file) const {}
void LuaSaveData::ImportRecords(void *file) {}
void LuaSaveData::ClearRecords() {}
void StopAllLuaScripts() {}
void RestartAllLuaScripts() {}
void EnableStopAllLuaScripts(bool enable) {}
void Update_RAM_Search() {}
void reset_address_info() {}
void Draw_Sprite_Boxes(void) {}
extern "C" {
void trace_read_byte() {}
void trace_read_byte_cd() {}
void trace_read_word() {}
void trace_read_word_cd() {}
void trace_read_dword() {}
void trace_read_dword_cd() {}
void trace_write_byte() {}
void trace_write_byte_cd() {}
void trace_write_word() {}
void trace_write_word_cd() {}
void trace_write_dword() {}
void trace_write_dword_cd() {}
void trace_write_vram_byte() {}
void trace_write_vram_word() {}
void trace_read_vram_byte() {}
void trace_read_vram_word() {}
void GensTrace() {}
void GensTrace_cd() {}
}

// files: no archives, a file is itself (what ObtainFile does for a file that is not an archive)
bool ObtainFile(const char *Name, char *const &LogicalName, char *const &PhysicalName, const char *category, const char **ignoreExtensions, int numIgnoreExtensions)
{
	strcpy(LogicalName, Name);
	strcpy(PhysicalName, Name);
	FILE *f = fopen(Name, "rb");
	if (!f) return false;
	fclose(f);
	return true;
}

void ReleaseTempFileCategory(const char *category, const char *exceptionFilename) {}

ArchiveFile::ArchiveFile(const char *filename)
{
	m_items = NULL;
	m_numItems = 0;
	m_typeIndex = -1;
	m_filename = NULL;
}

ArchiveFile::~ArchiveFile() {}
bool ArchiveFile::IsCompressed() { return false; }

// a physical CD drive (ASPI): none
extern "C" {
int ASPI_Init(void) { return 0; }
int ASPI_End(void) { return 0; }
void ASPI_Reset_Drive(char *buf) {}
int ASPI_Lock(int flock) { return 0; }
int ASPI_Star_Stop_Unit(int op, int imm, int async, int (*PostProc) (struct tagSRB32_ExecSCSICmd *)) { return 0; }
int ASPI_Stop_Play_Scan(int async, int (*PostProc) (struct tagSRB32_ExecSCSICmd *)) { return 0; }
int ASPI_Seek(int pos, int async, int (*PostProc) (struct tagSRB32_ExecSCSICmd *)) { return 0; }
int ASPI_Stop_CDD_c1_COMP(SRB_ExecSCSICmd *s) { return 0; }
int ASPI_Fast_Seek_COMP(SRB_ExecSCSICmd *s) { return 0; }
int ASPI_Seek_CDD_c4_COMP(SRB_ExecSCSICmd *s) { return 0; }
int ASPI_Close_Tray_CDD_cC_COMP(SRB_ExecSCSICmd *s) { return 0; }
int ASPI_Open_Tray_CDD_cD_COMP(SRB_ExecSCSICmd *s) { return 0; }
void ASPI_Flush_Cache_CDC(void) {}
void ASPI_Read_One_LBA_CDC(void) {}
void Wait_Read_Complete(void) {}
}
