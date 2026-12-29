// gens64: the Windows side of core_host.h (what the emulation core needs from the interface) and
// Gens64_MessageBox (gens64_msgbox.h). docs/core-split.md.
#include <windows.h>
#include <stdio.h>
#include "core_host.h"
#include "hashlog.h"
#include "G_ddraw.h"
#include "G_dsound.h"
#include "G_main.h"
#include "G_Input.h"
#include "wave.h"
#include "CCnet.h"
#include "scrshot.h"
#include "movie.h"
#include "Rom.h"
#include "luascript.h"
#include "tracer.h"
#include "ram_search.h"
#include "OpenArchive.h"
#include "7zip.h"
#include <string.h>
#include "gens.h"
#include "save.h"

// MessageBox for the interface: a plain MessageBoxA; in -batch the text goes to stderr and the
// default button is returned, so batch playback never blocks on a modal dialog
extern "C" int WINAPI Gens64_MessageBox(HWND hWnd, LPCSTR text, LPCSTR caption, UINT type)
{
	if (!Gens64_Batch())
		return MessageBoxA(hWnd, text, caption, type);
	fprintf(stderr, "[batch] %s: %s\n", caption ? caption : "", text ? text : "");
	char note[300];
	_snprintf(note, sizeof(note), "dialog: %s", caption ? caption : "");
	note[sizeof(note) - 1] = 0;
	HashLog_Note(note);
	// what pressing Enter on the dialog would do
	int second = (type & MB_DEFMASK) == MB_DEFBUTTON2, third = (type & MB_DEFMASK) == MB_DEFBUTTON3;
	switch (type & MB_TYPEMASK)
	{
		case MB_OKCANCEL:       return second ? IDCANCEL : IDOK;
		case MB_YESNO:          return second ? IDNO : IDYES;
		case MB_YESNOCANCEL:    return third ? IDCANCEL : second ? IDNO : IDYES;
		case MB_RETRYCANCEL:    return second ? IDCANCEL : IDRETRY;
		case MB_ABORTRETRYIGNORE: return third ? IDIGNORE : second ? IDRETRY : IDABORT;
		default:                return IDOK;
	}
}

extern int DialogsOpen;	// G_main.cpp: a dialog is open (no emulation, no hotkeys)
extern HWND HWnd;

extern "C" void Core_Message(const char *caption, const char *text)
{
	DialogsOpen++;
	Gens64_MessageBox(GetActiveWindow(), text, caption, MB_OK | MB_ICONWARNING);
	DialogsOpen--;
}

extern "C" int Core_Ask(const char *caption, const char *text, int def_yes)
{
	DialogsOpen++;
	int r = Gens64_MessageBox(HWnd, text, caption, MB_YESNO | MB_ICONQUESTION | (def_yes ? 0 : MB_DEFBUTTON2));
	DialogsOpen--;
	return r == IDYES;
}

extern char **language_name;	// G_main.cpp
extern int Language;
extern char Language_Path[1024];

extern "C" void Core_Info_L(const char *key, const char *def)
{
	extern char Str_Tmp[1024];
	// as MESSAGE_L did: the text goes through Str_Tmp
	GetPrivateProfileString(language_name[Language], key, def, Str_Tmp, 1024, Language_Path);
	Put_Info(Str_Tmp);
}

extern "C" void Core_Info(const char *text) { Put_Info((char *) text); }
extern "C" void Core_Info_For(const char *text, int ms) { Put_Info((char *) text, ms); }
extern "C" void Core_Info_Later(const char *text, int ms) { Put_Info_NonImmediate((char *) text, ms); }
extern "C" void Core_Checksum_Fixed(unsigned int from, unsigned int to, int fixed) {}
extern "C" void Core_Movie_Warning(const char *title, const char *head, const char *reason, int a, int b)
{
	char t[1500], r[300];
	snprintf(r, sizeof(r), reason, a, b);
	snprintf(t, sizeof(t), "%s\n\n%s", head, r);
	Core_Sound_Clear();
	Core_Message(title, t);
}
extern "C" void Core_Pause_Screen(void) { Pause_Screen(); }
extern "C" void Core_Check_Hotkeys(void) { Check_Misc_Key(); }
extern "C" void Core_Menu_Changed(void) { Build_Main_Menu(); }
extern "C" void Core_Read_Controllers(void) { Update_Controllers(); }
extern "C" void Core_Sound_Clear(void) { Clear_Sound_Buffer(); }
extern "C" void Core_CC_Close(void) { CC_Close(); }

extern "C" void Core_Lua_Event(int calltype) { CallRegisteredLuaFunctions((LuaCallID) calltype); }
extern "C" void Core_Lua_Stop_All(void) { StopAllLuaScripts(); }
extern "C" void Core_Lua_Restart_All(void) { RestartAllLuaScripts(); }
extern "C" void Core_Lua_Enable_Stop(int enable) { EnableStopAllLuaScripts(enable != 0); }

// moved from save.cpp (Load_State, Save_State)
extern "C" void Core_Lua_Load_State(int stateNumber, const char *Name)
{
	LuaSaveData saveData;

	char luaSaveFilename [512];
	strncpy(luaSaveFilename, Name, 512);
	luaSaveFilename[512-(1+7/*strlen(".luasav")*/)] = '\0';
	strcat(luaSaveFilename, ".luasav");
	FILE* luaSaveFile = fopen(luaSaveFilename, "rb");
	if(luaSaveFile)
	{
		saveData.ImportRecords(luaSaveFile);
		fclose(luaSaveFile);
	}

	CallRegisteredLuaLoadFunctions(stateNumber, saveData);
}

extern "C" void Core_Lua_Save_State(int stateNumber, const char *Name)
{
	LuaSaveData saveData;
	CallRegisteredLuaSaveFunctions(stateNumber, saveData);

	char luaSaveFilename [512];
	strncpy(luaSaveFilename, Name, 512);
	luaSaveFilename[512-(1+7/*strlen(".luasav")*/)] = '\0';
	strcat(luaSaveFilename, ".luasav");
	if(saveData.recordList)
	{
		FILE* luaSaveFile = fopen(luaSaveFilename, "wb");
		if(luaSaveFile)
		{
			saveData.ExportRecords(luaSaveFile);
			fclose(luaSaveFile);
		}
	}
	else
	{
		remove(luaSaveFilename);	// unlink in save.cpp
	}
}

extern "C" void Core_Ram_Search_Update(void) { Update_RAM_Search(); }
extern "C" void Core_Ram_Search_Reset(void) { reset_address_info(); }
extern "C" void Core_Draw_Sprite_Boxes(void) { Draw_Sprite_Boxes(); }
extern "C" void Core_GYM_Write(char v0, char v1, char v2) { Update_GYM_Dump(v0, v1, (unsigned char) v2); }

extern "C" int Core_Obtain_File(const char *Name, char *LogicalName, char *PhysicalName, const char *category, const char **ignoreExtensions, int numIgnoreExtensions)
{
	return ObtainFile(Name, LogicalName, PhysicalName, category, ignoreExtensions, numIgnoreExtensions) ? 1 : 0;
}

extern "C" void Core_Release_Temp_Files(const char *category, const char *exceptName)
{
	ReleaseTempFileCategory(category, exceptName);
}

extern "C" int Core_File_Is_Archive(const char *Name)
{
	ArchiveFile archive (Name);
	return archive.IsCompressed() ? 1 : 0;
}

// gens64: files beside the ROM in an archive (.srm, .gmv ...): gens-fltk only
extern "C" int Core_Obtain_Archive_Member(const char *, const char *, char *, const char *) { return 0; }

// the tracer (tracer.cpp, tracer_cd.cpp), as corehooks.cpp called it
extern "C" void Core_Trace_Access(int what)
{
	switch (what)
	{
		case CORE_TRACE_read_byte: trace_read_byte(); break;
		case CORE_TRACE_write_byte: trace_write_byte(); break;
		case CORE_TRACE_read_byte_cd: trace_read_byte_cd(); break;
		case CORE_TRACE_write_byte_cd: trace_write_byte_cd(); break;
		case CORE_TRACE_read_word: trace_read_word(); break;
		case CORE_TRACE_write_word: trace_write_word(); break;
		case CORE_TRACE_read_word_cd: trace_read_word_cd(); break;
		case CORE_TRACE_write_word_cd: trace_write_word_cd(); break;
		case CORE_TRACE_read_dword: trace_read_dword(); break;
		case CORE_TRACE_write_dword: trace_write_dword(); break;
		case CORE_TRACE_read_dword_cd: trace_read_dword_cd(); break;
		case CORE_TRACE_write_dword_cd: trace_write_dword_cd(); break;
		case CORE_TRACE_read_vram_byte: trace_read_vram_byte(); break;
		case CORE_TRACE_write_vram_byte: trace_write_vram_byte(); break;
		case CORE_TRACE_read_vram_word: trace_read_vram_word(); break;
		case CORE_TRACE_write_vram_word: trace_write_vram_word(); break;
	}
}

extern "C" void Core_Trace_Exec(int cd)
{
	if (cd) GensTrace_cd();
	else GensTrace();
}

extern "C" void Core_Sound_Frame_Done(void)
{
	if (WAV_Dumping) Update_WAV_Dump();
	if (AVISound!=0 && AVIRecording!=0 && (AVIWaitMovie==0 || MainMovie.Status == MOVIE_PLAYING || MainMovie.Status == MOVIE_FINISHED)) Update_WAV_Dump_AVI();
}

extern "C" void Core_Video_Frame_Done(int rendered) {}	// Gens.exe records its AVI when the frame is shown (G_ddraw.cpp)

extern "C" void Core_Dumps_Stop(void)
{
	if (WAV_Dumping) Stop_WAV_Dump();
	if (GYM_Dumping) Stop_GYM_Dump();
}

extern "C" void Core_Set_Title(const char *title)
{
	SetWindowText(HWnd, title);
}

extern "C" void Core_Frame_Timer_Reset(void)
{
	Last_Time = GetTickCount();
	New_Time = 0;
	Used_Time = 0;
}

extern "C" void Core_Sound_Restart(void)
{
	End_Sound();
	if (!Init_Sound(HWnd)) Sound_Enable = 0;
	else Play_Sound();
}

extern "C" int Core_Change_Sound(void)
{
	return Change_Sound(HWnd);	// G_main.cpp: Init_Sound / End_Sound, menu, message
}

extern "C" void Core_Show_Screen(void)
{
	Show_Genesis_Screen(HWnd);
}

extern "C" int Core_Choose_CD_Image(char *name)
{
	return Change_File_L(name, Rom_Dir, (char *) "Load SegaCD image file",
		(char *) "SegaCD image file\0*.bin;*.cue;*.iso;*.raw\0All files\0*.*\0\0", (char *) "", HWnd);
}

extern "C" void Core_Exit(int code)
{
	ExitProcess(code); // skips WM_CLOSE handling, so the configuration is not saved
}

// threads and time for the core (cdda_mp3.cpp)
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

struct Core_Thread_Arg { void (*fn)(void *); void *arg; };

static DWORD WINAPI Core_Thread_Main(LPVOID p)
{
	Core_Thread_Arg a = *(Core_Thread_Arg *) p;
	delete (Core_Thread_Arg *) p;
	a.fn(a.arg);
	return 0;
}

extern "C" int Core_Thread_Start_Low(void (*fn)(void *), void *arg)
{
	Core_Thread_Arg *a = new Core_Thread_Arg;
	a->fn = fn;
	a->arg = arg;
	HANDLE h = CreateThread(NULL, 0, Core_Thread_Main, a, CREATE_SUSPENDED, NULL);
	if (!h)
	{
		delete a;
		return 0;
	}
	SetThreadPriority(h, THREAD_PRIORITY_LOWEST);
	ResumeThread(h);
	CloseHandle(h);	// the thread runs on; the core never waits for it
	return 1;
}

extern "C" void Core_Sleep(unsigned int ms) { Sleep(ms); }
extern "C" unsigned int Core_Time_Ms(void) { return timeGetTime(); }
