/* gens64: what the emulation core needs from its surroundings, without the Windows API
   (docs/core-split.md). The core is built as gens_core and must not call Windows functions
   (tools/check_core.py); the C runtime is fine. */
#ifndef GENS64_CORE_HOST_H
#define GENS64_CORE_HOST_H

#ifdef _WIN32
/* the C runtime's <direct.h> and <io.h> (the latter is shadowed by Gens's own io.h, the controllers):
   the functions are declared here, so the core includes no Windows header */
#ifdef __cplusplus
extern "C" {
#endif
int _access(const char *path, int mode);
int _chdir(const char *path);
int _mkdir(const char *path);
int _rmdir(const char *path);
#ifdef __cplusplus
}
#endif
#define Core_Chdir(path) _chdir(path)	/* SetCurrentDirectory: the paths of the old code are relative */
#define Core_Mkdir(path) _mkdir(path)
#define Core_Rmdir(path) _rmdir(path)
#define Core_File_Writable(name) (_access(name, 2) == 0)	/* exists and is not read-only */
#define CORE_PATH_ABSOLUTE(p) ((p)[0] && (p)[1] == ':')	/* C:\... (as the old code tested) */
#else
#include <unistd.h>
#include <sys/stat.h>
#define Core_Chdir(path) chdir(path)
#define Core_Mkdir(path) mkdir(path, 0777)
#define Core_Rmdir(path) rmdir(path)
#define Core_File_Writable(name) (access(name, W_OK) == 0)
#define CORE_PATH_ABSOLUTE(p) ((p)[0] == '/')
#endif

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Provided by the interface (win32_host.cpp for Gens.exe): */
/* a warning for the user (MessageBox with OK in Gens.exe; printed in -batch) */
void Core_Message(const char *caption, const char *text);
/* messages on the screen (Put_Info): for 4 s; for ms; shown with the next frame, not now */
void Core_Info(const char *text);
void Core_Info_For(const char *text, int ms);
void Core_Info_Later(const char *text, int ms);
/* the movie paused the emulation: show the paused screen (Pause_Screen) */
void Core_Pause_Screen(void);
/* the hotkeys while a movie plays and the emulation is paused at its end (Check_Misc_Key) */
void Core_Check_Hotkeys(void);
/* the state shown in the menu changed (system, movie, settings): rebuild it (Build_Main_Menu) */
void Core_Menu_Changed(void);
/* the input of the next frame from the controllers, when no movie plays (Update_Controllers) */
void Core_Read_Controllers(void);
/* silence the sound output (Clear_Sound_Buffer): a pause, a dialog, a CD seek */
void Core_Sound_Clear(void);
/* the sound of the frame is in Seg_L/Seg_R (sound_core.h): the WAV and AVI dumps take it */
void Core_Sound_Frame_Done(void);
/* the frame is over, after the Lua drawing of LUACALL_AFTEREMULATIONGUI (rendered: MD_Screen32 holds
   it; 0: a frame not rendered, the picture is the last one): the video recording takes it */
void Core_Video_Frame_Done(int rendered);
/* the game is closed: stop the WAV and GYM dumps */
void Core_Dumps_Stop(void);
/* the game is closed: close a Console Classix online game (CC_Close) */
void Core_CC_Close(void);
/* ---- tools of the interface (they may be missing: a program without them does nothing here) ---- */
/* Lua: the registered functions of an event (LuaCallID, luascript.h); stop / restart all scripts;
   allow or forbid stopping them (while a movie starts); the Lua data of a savestate (<state>.luasav
   next to the state Name, and the save / load callbacks of the state stateNumber) */
void Core_Lua_Event(int calltype);
void Core_Lua_Stop_All(void);
void Core_Lua_Restart_All(void);
void Core_Lua_Enable_Stop(int enable);
void Core_Lua_Save_State(int stateNumber, const char *Name);
void Core_Lua_Load_State(int stateNumber, const char *Name);
/* RAM Search / RAM Watch: the values changed (a frame, a state loaded); a new game started */
void Core_Ram_Search_Update(void);
void Core_Ram_Search_Reset(void);
/* the sprite boxes over the rendered frame (Sprite_Boxing) */
void Core_Draw_Sprite_Boxes(void);
/* a register write for the GYM dump (GYM_Dumping): v0 = 1/2 YM2612 part, 3 PSG, 0 end of frame */
void Core_GYM_Write(char v0, char v1, char v2);
/* files in archives (7z, zip, rar): Name as an archive or a file -> LogicalName (the name to show),
   PhysicalName (a file to read: the file itself or an unpacked temporary one); nonzero if it exists.
   Core_Release_Temp_Files deletes the temporary files of the category, except exceptName (may be NULL).
   Core_File_Is_Archive: Name is an archive (Detect_Format guesses the system by its name). */
int Core_Obtain_File(const char *Name, char *LogicalName, char *PhysicalName, const char *category, const char **ignoreExtensions, int numIgnoreExtensions);
void Core_Release_Temp_Files(const char *category, const char *exceptName);
int Core_File_Is_Archive(const char *Name);
/* gens64: Member (a file name, e.g. "Sonic.srm") beside the file inside Archive ("games.zip|Sonic.bin"):
   unpacked to PhysicalName (category), nonzero; 0 without a question if there is none (or no archives) */
int Core_Obtain_Archive_Member(const char *Archive, const char *Member, char *PhysicalName, const char *category);

/* the tracer: a memory access (hook_address, hook_value, hook_pc of corehooks.h) or an instruction
   of the 68000 (cd = 0) or of the Sega CD 68000 (cd = 1); called only while tracing is on */
enum
{
	CORE_TRACE_read_byte, CORE_TRACE_write_byte, CORE_TRACE_read_byte_cd, CORE_TRACE_write_byte_cd,
	CORE_TRACE_read_word, CORE_TRACE_write_word, CORE_TRACE_read_word_cd, CORE_TRACE_write_word_cd,
	CORE_TRACE_read_dword, CORE_TRACE_write_dword, CORE_TRACE_read_dword_cd, CORE_TRACE_write_dword_cd,
	CORE_TRACE_read_vram_byte, CORE_TRACE_write_vram_byte, CORE_TRACE_read_vram_word, CORE_TRACE_write_vram_word
};
void Core_Trace_Access(int what);
void Core_Trace_Exec(int cd);

/* a short message on the screen, in the user's language: key in language.dat, def if missing */
void Core_Info_L(const char *key, const char *def);
/* gens64 (28.12): a wrong checksum in the header (from; to: the right one), rewritten if fixed (Auto Fix Checksum) */
void Core_Checksum_Fixed(unsigned int from, unsigned int to, int fixed);
/* gens64 (28.12): a movie's desync warning: head and reason are English texts for the host to translate; reason may
   hold up to two %d (a, b) */
void Core_Movie_Warning(const char *title, const char *head, const char *reason, int a, int b);
/* the window title (the game's name, "Idle") */
void Core_Set_Title(const char *title);
// restart the frame-time / FPS counter (after a ROM is started or reset)
void Core_Frame_Timer_Reset(void);
/* a yes/no question; returns 1 for yes. def_yes: the default answer (Enter; -batch takes it) */
int Core_Ask(const char *caption, const char *text, int def_yes);
/* (re)start the sound output after a system is started; it calls Sound_Set_Tables (sound_core.h).
   Called when Sound_Enable is set; the interface clears Sound_Enable if there is no sound output. */
void Core_Sound_Restart(void);
/* turn the sound on or off (Sound > Enable): on also turns the sound chips and the Z80 on, off turns
   them off; returns 0 if the sound output cannot start. Load_Config_Core calls it. */
int Core_Change_Sound(void);
/* draw the current frame again (after a state is loaded while paused) */
void Core_Show_Screen(void);
/* the Sega CD tray was opened: ask for another disc image; name gets it, returns nonzero if chosen */
int Core_Choose_CD_Image(char *name);
/* end the program now, without the interface's shutdown (no configuration saved) */
void Core_Exit(int code);

/* threads and time (cdda_mp3.cpp: MP3 tracks are decoded ahead in a background thread) */
typedef struct Core_Mutex Core_Mutex;
Core_Mutex *Core_Mutex_Create(void);
void Core_Mutex_Destroy(Core_Mutex *m);
void Core_Mutex_Lock(Core_Mutex *m);
void Core_Mutex_Unlock(Core_Mutex *m);
/* starts fn(arg) in a thread of the lowest priority; returns nonzero if started */
int Core_Thread_Start_Low(void (*fn)(void *), void *arg);
void Core_Sleep(unsigned int ms);
/* milliseconds, wrapping (timeGetTime) */
unsigned int Core_Time_Ms(void);

#ifdef __cplusplus
}
#endif

/* size of a file in bytes; 0xFFFFFFFF if it cannot be opened (what GetFileSize gave on
   INVALID_HANDLE_VALUE, which the old code relied on) */
static inline unsigned long Core_File_Size(const char *name)
{
	FILE *f = fopen(name, "rb");
	long n;
	if (!f)
		return 0xFFFFFFFFUL;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fclose(f);
	return (unsigned long) n;
}

#endif
