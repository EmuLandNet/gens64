/* gens64: what the emulation core needs from its surroundings, without the Windows API
   (docs/core-split.md). The core is built as gens_core and must not call Windows functions
   (tools/check_core.py); the C runtime is fine. */
#ifndef GENS64_CORE_HOST_H
#define GENS64_CORE_HOST_H

#ifdef _WIN32
#include <direct.h>
/* <io.h> of the C runtime is shadowed by Gens's own io.h (controllers): declared here */
#ifdef __cplusplus
extern "C"
#endif
int _access(const char *path, int mode);
#define Core_Chdir(path) _chdir(path)	/* SetCurrentDirectory: the paths of the old code are relative */
#define Core_File_Writable(name) (_access(name, 2) == 0)	/* exists and is not read-only */
#else
#include <unistd.h>
#define Core_Chdir(path) chdir(path)
#define Core_File_Writable(name) (access(name, W_OK) == 0)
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
/* the game is closed: stop the WAV and GYM dumps */
void Core_Dumps_Stop(void);
/* the game is closed: close a Console Classix online game (CC_Close) */
void Core_CC_Close(void);
/* a short message on the screen, in the user's language: key in language.dat, def if missing */
void Core_Info_L(const char *key, const char *def);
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
