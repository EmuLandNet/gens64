// gens64: what gens-movietest gives the emulation core instead of the interface (docs/core-split.md):
// core_host.h for a console program, and empty stand-ins for the interface functions the core still
// calls through core_host.h (screen messages, menu, sound output and dumps, Lua, RAM search, archives)
// and the CD drive of cd_aspi.h. Only what the core declares for its host: nothing of the interface.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <time.h>
#endif

#include "core_host.h"
#include "hashlog.h"
#include "sound_core.h"
#include "cd_drive.h"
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

#ifdef _WIN32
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
#else
// POSIX threads (the MP3 preloading of cdda_mp3.cpp)
struct Core_Mutex { pthread_mutex_t m; };

extern "C" Core_Mutex *Core_Mutex_Create(void)
{
	Core_Mutex *m = new Core_Mutex;
	pthread_mutexattr_t a;
	pthread_mutexattr_init(&a);
	pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);	// as a CRITICAL_SECTION
	pthread_mutex_init(&m->m, &a);
	pthread_mutexattr_destroy(&a);
	return m;
}

extern "C" void Core_Mutex_Destroy(Core_Mutex *m)
{
	pthread_mutex_destroy(&m->m);
	delete m;
}

extern "C" void Core_Mutex_Lock(Core_Mutex *m) { pthread_mutex_lock(&m->m); }
extern "C" void Core_Mutex_Unlock(Core_Mutex *m) { pthread_mutex_unlock(&m->m); }

struct Thread_Arg { void (*fn)(void *); void *arg; };

static void *Thread_Main(void *p)
{
	Thread_Arg a = *(Thread_Arg *) p;
	delete (Thread_Arg *) p;
	a.fn(a.arg);
	return NULL;
}

extern "C" int Core_Thread_Start_Low(void (*fn)(void *), void *arg)
{
	Thread_Arg *a = new Thread_Arg;
	a->fn = fn;
	a->arg = arg;
	pthread_t t;
	if (pthread_create(&t, NULL, Thread_Main, a))
	{
		delete a;
		return 0;
	}
	pthread_detach(t);
	return 1;
}

extern "C" void Core_Sleep(unsigned int ms)
{
	struct timespec ts = { (time_t) (ms / 1000), (long) (ms % 1000) * 1000000L };
	nanosleep(&ts, NULL);
}

extern "C" unsigned int Core_Time_Ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (unsigned int) (ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}
#endif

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

// files: no archives, a file is itself (what ObtainFile does for a file that is not an archive)
extern "C" int Core_Obtain_File(const char *Name, char *LogicalName, char *PhysicalName, const char *category, const char **ignoreExtensions, int numIgnoreExtensions)
{
	strcpy(LogicalName, Name);
	strcpy(PhysicalName, Name);
	FILE *f = fopen(Name, "rb");
	if (!f) return 0;
	fclose(f);
	return 1;
}

extern "C" void Core_Release_Temp_Files(const char *category, const char *exceptName) {}
extern "C" int Core_File_Is_Archive(const char *Name) { return 0; }

// ---- the platform's CD drive: cd_aspi.h (cd_sys.c calls it for a physical disc) ----

// a physical CD drive (ASPI): none
extern "C" {
int ASPI_Init(void) { return 0; }
int ASPI_End(void) { return 0; }
void ASPI_Reset_Drive(char *buf) {}
int ASPI_Lock(int flock) { return 0; }
int ASPI_Star_Stop_Unit(int op, int imm, int async, int (*PostProc) (struct tagSRB32_ExecSCSICmd *)) { return 0; }
int ASPI_Stop_Play_Scan(int async, int (*PostProc) (struct tagSRB32_ExecSCSICmd *)) { return 0; }
int ASPI_Seek(int pos, int async, int (*PostProc) (struct tagSRB32_ExecSCSICmd *)) { return 0; }
int ASPI_Stop_CDD_c1_COMP(struct tagSRB32_ExecSCSICmd *s) { return 0; }
int ASPI_Fast_Seek_COMP(struct tagSRB32_ExecSCSICmd *s) { return 0; }
int ASPI_Seek_CDD_c4_COMP(struct tagSRB32_ExecSCSICmd *s) { return 0; }
int ASPI_Close_Tray_CDD_cC_COMP(struct tagSRB32_ExecSCSICmd *s) { return 0; }
int ASPI_Open_Tray_CDD_cD_COMP(struct tagSRB32_ExecSCSICmd *s) { return 0; }
void ASPI_Flush_Cache_CDC(void) {}
void ASPI_Read_One_LBA_CDC(void) {}
void Wait_Read_Complete(void) {}
}
