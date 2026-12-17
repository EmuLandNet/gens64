// gens64: what the Lua of Gens.exe (win32/luascript.cpp, built into gens-fltk with GENS64_FLTK) takes
// from the Windows interface, given by gens-fltk (fltk_lua.cpp): the main loop, the windows of the
// scripts, the dialogs, the keys and the mouse, the debuggers.
#ifndef GENS64_LUA_HOST_H
#define GENS64_LUA_HOST_H

#include <string>
#include "core_state.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <stdint.h>
typedef void *HWND;
typedef int BOOL;
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef int16_t INT16;
typedef int32_t INT32;
#endif
#define HWnd ((HWND) 0)		// the main window

extern int VideoLatencyCompensation, disableVideoLatencyCompensationCount;
extern int Frame_Skip;
extern bool TurboMode;
extern char Lua_Dir[1024];
#ifndef MAX_RECENT_SCRIPTS
#define MAX_RECENT_SCRIPTS 15
#endif
extern char Recent_Scripts[MAX_RECENT_SCRIPTS][1024];

// the frames (G_ddraw.cpp of Gens.exe)
int Update_Emulation_One(HWND);
void Update_Emulation_One_Before(HWND);
void Update_Emulation_After_Fast(HWND);
void Update_Emulation_After_Controlled(HWND, bool flip);
void Prevent_Next_Frame_Skipping(void);
int Show_Genesis_Screen(void);
bool Step_Gens_MainLoop(bool allowSleep, bool allowEmulate);
int Set_Current_State(int Num, bool showOccupiedMessage, bool showEmptyMessage);
void GensReplayMovie(void);
int GensLoadRom(const char *filename);
const char *GensOpenScript(const char *filename, const char *extraDirToCheck = 0, bool makeSubservient = false);	// NULL: done
const char *GensPlayMovie(const char *filename, bool silent = false);	// NULL: playing
const char *MakeRomPathAbsolute(const char *filename, const char *extraDirToCheck = 0);
long long GetCurrentInputCondensed(void);
long long PeekInputCondensed(void);
void SetNextInputCondensed(long long input, long long mask);
extern "C" int Clear_Sound_Buffer(void);
extern "C" void Put_Info_NonImmediate(char *Message, int Duration);
extern "C" int disableSound2;

// dialogs: gui.popup / input.popup (the answer: "ok", "yes", ...), input.prompt
const char *Lua_Host_Popup(int uid, const char *text, const char *title, int type, int icon);
bool Lua_Host_Prompt(int uid, const char *text, const char *def, int maxlength, std::string &result);
void Lua_Host_Busy(int uid, bool busy);	// "<BUSY>" in the title of its window
// input.get: a virtual key of Windows pressed (1-254, the mouse buttons too); the mouse in game pixels
bool Lua_Host_Key(int vk);
void Lua_Host_Mouse(int &x, int &y);
// gens.breakpoint, z80.breakpoint, gens.hardreset
void Lua_Host_Breakpoint(bool z80, const char *why);
void Lua_Host_Hard_Reset(void);

#endif
