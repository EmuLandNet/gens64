// gens64: the hotkeys of gens-fltk: the commands of Gens.exe with its default keys (s_inputButtons of
// G_dinput.cpp) and its names in gens.cfg ([Input], "<joypad>,<modifiers>,<virtual key>": the keys set in
// Gens.exe work here too, and back; the first number is a DirectInput code: a key that has no virtual key
// in Gens.exe, or a control of a joypad, fltk_input.cpp). The commands of the emulation, the savestates
// and the movies; Options > Input sets them (fltk_options.cpp).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <FL/Fl.H>
#include <FL/Enumerations.H>

#include "fltk_gui.h"
#include "core_config.h"

enum { HK_NONE = 0, HK_ALT = 1, HK_CTRL = 2, HK_SHIFT = 4 };	// as RegisterHotKey of Windows

struct Hotkey
{
	const char *cfg;	// the key in [Input]
	const char *name;	// in the key settings (as Gens.exe)
	int mod, vk;		// the default (Gens.exe)
	void (*run)(int arg);	// NULL: a key that is held (fast forward, frame advance)
	int arg;
	int di, cmod, cvk;	// the configuration: "<DirectInput code>,<modifiers>,<virtual key>"
	int fl_key, fl_mod;	// in FLTK terms
	bool down;		// pressed (the auto repeat of the keyboard does not run the command again)
};

static void slot_load(int n) { Gui_Load_State(n); }
static void slot_save(int n) { Gui_Save_State(n); }
static void slot_set(int n) { Gui_Set_State_Slot(n, true); }
static void cmd(int c) { Gui_Command(c); }

static Hotkey hotkeys[] =
{
	{ "OpenROMKey", "Load Content", HK_CTRL, 'O', cmd, GUI_OPEN_ROM },
	{ "CloseROMKey", "Close Content", HK_CTRL, 'C', cmd, GUI_CLOSE_ROM },
	{ "GameGenieKey", "Game Genie Setup", HK_CTRL, 'G', cmd, GUI_GAME_GENIE },
	{ "PauseKey0", "Pause/Unpause", HK_NONE, 0x70, cmd, GUI_PAUSE },	// VK_F1 (24.12; Gens.exe: Escape, which leaves the full screen here)
	{ "PauseKey", "Pause/Unpause (key 2)", HK_NONE, 0x13, cmd, GUI_PAUSE },	// VK_PAUSE
	{ "ResetKey", "Reset Game", HK_CTRL | HK_SHIFT, 'R', cmd, GUI_HARD_RESET },
	{ "SoftResetKey", "Reset (the Reset button)", HK_NONE, 0, cmd, GUI_SOFT_RESET },	// 28.12
	{ "ReloadContentKey", "Reload Content", HK_NONE, 0, cmd, GUI_RELOAD_CONTENT },	// 28.12
	{ "OpenMostRecentROM", "Last Content", HK_NONE, 0, cmd, GUI_OPEN_RECENT_ROM },
	{ "BootCDKey", "Boot Sega CD", HK_NONE, 0, cmd, GUI_BOOT_SEGACD },
	{ "OpenCloseCDKey", "Open/Close CD Tray", HK_CTRL, 'V', cmd, GUI_CD_TRAY },	// Gens.exe: Ctrl+V	// gens64: Gens.exe has Ctrl+B for its Boot CD
	{ "FastForwardKey", "Fast Forward", HK_NONE, 0x09, NULL, HOTKEY_FAST_FORWARD },	// VK_TAB
	{ "SkipFrameKey", "Frame Advance", HK_NONE, 0xDC, NULL, HOTKEY_FRAME_ADVANCE },	// VK_OEM_5 (\)
	{ "ToggleFastForwardKey", "Toggle Fast Forward", HK_SHIFT, 0x09, cmd, GUI_TOGGLE_FAST_FORWARD },
	{ "Load1Key", "Load State 1", HK_NONE, '1', slot_load, 1 }, { "Load2Key", "Load State 2", HK_NONE, '2', slot_load, 2 },
	{ "Load3Key", "Load State 3", HK_NONE, '3', slot_load, 3 }, { "Load4Key", "Load State 4", HK_NONE, '4', slot_load, 4 },
	{ "Load5Key", "Load State 5", HK_NONE, '5', slot_load, 5 }, { "Load6Key", "Load State 6", HK_NONE, '6', slot_load, 6 },
	{ "Load7Key", "Load State 7", HK_NONE, '7', slot_load, 7 }, { "Load8Key", "Load State 8", HK_NONE, '8', slot_load, 8 },
	{ "Load9Key", "Load State 9", HK_NONE, '9', slot_load, 9 }, { "Load0Key", "Load State 0", HK_NONE, '0', slot_load, 0 },
	{ "Save1Key", "Save State 1", HK_SHIFT, '1', slot_save, 1 }, { "Save2Key", "Save State 2", HK_SHIFT, '2', slot_save, 2 },
	{ "Save3Key", "Save State 3", HK_SHIFT, '3', slot_save, 3 }, { "Save4Key", "Save State 4", HK_SHIFT, '4', slot_save, 4 },
	{ "Save5Key", "Save State 5", HK_SHIFT, '5', slot_save, 5 }, { "Save6Key", "Save State 6", HK_SHIFT, '6', slot_save, 6 },
	{ "Save7Key", "Save State 7", HK_SHIFT, '7', slot_save, 7 }, { "Save8Key", "Save State 8", HK_SHIFT, '8', slot_save, 8 },
	{ "Save9Key", "Save State 9", HK_SHIFT, '9', slot_save, 9 }, { "Save0Key", "Save State 0", HK_SHIFT, '0', slot_save, 0 },
	{ "Set1Key", "Set State 1", HK_CTRL, '1', slot_set, 1 }, { "Set2Key", "Set State 2", HK_CTRL, '2', slot_set, 2 },
	{ "Set3Key", "Set State 3", HK_CTRL, '3', slot_set, 3 }, { "Set4Key", "Set State 4", HK_CTRL, '4', slot_set, 4 },
	{ "Set5Key", "Set State 5", HK_CTRL, '5', slot_set, 5 }, { "Set6Key", "Set State 6", HK_CTRL, '6', slot_set, 6 },
	{ "Set7Key", "Set State 7", HK_CTRL, '7', slot_set, 7 }, { "Set8Key", "Set State 8", HK_CTRL, '8', slot_set, 8 },
	{ "Set9Key", "Set State 9", HK_CTRL, '9', slot_set, 9 }, { "Set0Key", "Set State 0", HK_CTRL, '0', slot_set, 0 },
	{ "SetNextKey", "Set Next State", HK_NONE, 0x76, cmd, GUI_NEXT_SLOT },		// VK_F7
	{ "SetPrevKey", "Set Previous State", HK_NONE, 0x75, cmd, GUI_PREVIOUS_SLOT },	// VK_F6
	// the names of these two are crossed in Gens.exe: F8 loads, F5 saves
	{ "SaveCurrentKey", "Load Current Savestate", HK_NONE, 0x77, slot_load, -1 },		// VK_F8
	{ "QuickLoadKey", "Load Current Savestate (key2)", HK_NONE, 0, slot_load, -1 },
	{ "LoadCurrentKey", "Save Current Savestate", HK_NONE, 0x74, slot_save, -1 },		// VK_F5
	{ "QuickSaveKey", "Save Current Savestate (key2)", HK_NONE, 0, slot_save, -1 },
	{ "LoadFromKey", "Load State From...", HK_SHIFT, 0x77, cmd, GUI_LOAD_STATE_AS },	// Shift+F8
	{ "SaveAsKey", "Save State As...", HK_SHIFT, 0x74, cmd, GUI_SAVE_STATE_AS },	// Shift+F5
	// the movies
	{ "OpenMostRecentMovie", "Open Most Recent Movie", HK_NONE, 0, cmd, GUI_OPEN_RECENT_MOVIE },
	{ "PlayMovieKey", "Play Movie", HK_NONE, 0, cmd, GUI_PLAY_MOVIE },
	{ "RecordMovieKey", "Record Movie", HK_NONE, 0, cmd, GUI_RECORD_MOVIE },
	{ "WatchFromBeginningKey", "Watch Movie From Beginning", HK_NONE, 0, cmd, GUI_WATCH_FROM_BEGINNING },
	{ "Resume RecordMovieKey", "Resume Record Movie", HK_NONE, 0, cmd, GUI_RESUME_RECORD },
	{ "StopMovieKey", "Stop Movie", HK_NONE, 0, cmd, GUI_STOP_MOVIE },
	{ "ToggleReadOnlyKey", "Toggle Movie Read-Only", HK_CTRL, 'T', cmd, GUI_TOGGLE_READ_ONLY },
	{ "LagResetKey", "Reset Lag Counter", HK_CTRL, 'R', cmd, GUI_LAG_RESET },
	{ "ShowInputKey", "Show Input", HK_NONE, 0xBC, cmd, GUI_SHOW_INPUT },			// VK_OEM_COMMA
	{ "ShowFrameAndLagCounterKey", "Show Frame/Lag Counter", HK_NONE, 0xBE, cmd, GUI_SHOW_FRAME_LAG_COUNTER },	// VK_OEM_PERIOD
	{ "ToggleCounterTimeUnitKey", "Toggle Counter Time Unit", HK_NONE, 0, cmd, GUI_TOGGLE_TIME_UNIT },
	{ "ShowFrameCounterKey", "Show Frame Counter", HK_NONE, 0, cmd, GUI_SHOW_FRAME_COUNTER },
	{ "ShowLagCounterKey", "Show Lag Counter", HK_NONE, 0, cmd, GUI_SHOW_LAG_COUNTER },
	{ "AllTracksKey", "Enable All Tracks", HK_CTRL | HK_SHIFT, '0', cmd, GUI_TRACK_ALL },
	{ "Track1Key", "Toggle Player Track 1", HK_CTRL | HK_SHIFT, '1', cmd, GUI_TRACK_1 },
	{ "Track2Key", "Toggle Player Track 2", HK_CTRL | HK_SHIFT, '2', cmd, GUI_TRACK_2 },
	{ "Track3Key", "Toggle Player Track 3", HK_CTRL | HK_SHIFT, '3', cmd, GUI_TRACK_3 },
	{ "PrevTrackKey", "Previous Player Track", HK_SHIFT, 0xBC, cmd, GUI_PREV_TRACK },		// Shift+,
	{ "NextTrackKey", "Next Player Track", HK_SHIFT, 0xBE, cmd, GUI_NEXT_TRACK },		// Shift+.
	{ "SpliceInputKey", "Splice Input", HK_SHIFT, 'S', cmd, GUI_SPLICE },
	{ "SeekToFrameKey", "Seek To Frame", HK_NONE, 0, cmd, GUI_SEEK_FRAME },
	{ "Save11Key", "Save Backup State", HK_NONE, 0, slot_save, 10 },
	// TAS (Slow Mode, frame search, auto fire / auto hold, tracer)
	{ "SlowDownKey", "Decrease Speed", HK_NONE, 0xBD, cmd, GUI_SLOW_SPEED_DOWN },		// VK_OEM_MINUS
	{ "SpeedUpKey", "Increase Speed", HK_NONE, 0xBB, cmd, GUI_SLOW_SPEED_UP },		// VK_OEM_PLUS
	{ "ToggleSlowKey", "Toggle Slow Mode", HK_NONE, 0, cmd, GUI_SLOW_MODE },
	{ "FrameSearchNextKey", "Frame Search", HK_NONE, 0, cmd, GUI_FRAME_SEARCH_NEXT },
	{ "FrameSearchPrevKey", "Frame Search Prev", HK_NONE, 0, cmd, GUI_FRAME_SEARCH_PREV },
	{ "FrameSearchEndKey", "Frame Search Result", HK_NONE, 0, cmd, GUI_FRAME_SEARCH_END },
	{ "AutoFireKey", "Auto-Fire Modifier", HK_NONE, 0, NULL, HOTKEY_AUTO_FIRE },
	{ "AutoHoldKey", "Auto-Hold Modifier", HK_NONE, 0, NULL, HOTKEY_AUTO_HOLD },
	{ "AutoClearKey", "Clear Auto-Fire and Auto-Hold", HK_NONE, 0xC0, NULL, HOTKEY_AUTO_CLEAR },	// VK_OEM_3
	// Lua
	{ "OpenNewLuaScriptWindow", "New Lua Script Window", HK_NONE, 0, cmd, GUI_LUA_NEW },
	{ "CloseLuaScriptWindows", "Close Lua Script Windows", HK_NONE, 0, cmd, GUI_LUA_CLOSE_ALL },
	{ "OpenMostRecentLua", "Open Most Recent Lua Script", HK_NONE, 0, cmd, GUI_LUA_RECENT_FIRST },
	{ "LuaHotkey1", "Lua Custom Hotkey 1", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 0 },
	{ "LuaHotkey2", "Lua Custom Hotkey 2", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 1 },
	{ "LuaHotkey3", "Lua Custom Hotkey 3", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 2 },
	{ "LuaHotkey4", "Lua Custom Hotkey 4", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 3 },
	{ "LuaHotkey5", "Lua Custom Hotkey 5", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 4 },
	{ "LuaHotkey6", "Lua Custom Hotkey 6", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 5 },
	{ "LuaHotkey7", "Lua Custom Hotkey 7", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 6 },
	{ "LuaHotkey8", "Lua Custom Hotkey 8", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 7 },
	{ "LuaHotkey9", "Lua Custom Hotkey 9", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 8 },
	{ "LuaHotkey10", "Lua Custom Hotkey 10", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 9 },
	{ "LuaHotkey11", "Lua Custom Hotkey 11", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 10 },
	{ "LuaHotkey12", "Lua Custom Hotkey 12", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 11 },
	{ "LuaHotkey13", "Lua Custom Hotkey 13", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 12 },
	{ "LuaHotkey14", "Lua Custom Hotkey 14", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 13 },
	{ "LuaHotkey15", "Lua Custom Hotkey 15", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 14 },
	{ "LuaHotkey16", "Lua Custom Hotkey 16", HK_NONE, 0, cmd, GUI_LUA_HOTKEY_FIRST + 15 },
	// recording (Gens.exe: WAVKey; no key for the AVI)
	{ "AVIKey", "Start/Stop Video Recording", HK_NONE, 0, cmd, GUI_RECORD_TOGGLE },
	{ "WAVKey", "Dump WAV", HK_NONE, 0, cmd, GUI_WAV_DUMP },
	{ "MuteKey", "Mute Sound", HK_CTRL, 'M', cmd, GUI_SOUND_MUTE },	// gens64 (24.12): only the speakers
	{ "TraceKey", "Instruction Tracing On/Off", HK_CTRL | HK_SHIFT, 0xBF, cmd, GUI_TRACE },	// VK_OEM_2
	{ "HookKey", "Memory Hooking On/Off", HK_CTRL | HK_SHIFT, 0xBE, cmd, GUI_HOOK_RAM },	// VK_OEM_PERIOD
	// Graphics
	{ "FullscreenKey", "Fullscreen Mode On/Off", HK_NONE, 0x7A, cmd, GUI_FULL_SCREEN },		// F11
	{ "FullscreenKey2", "Fullscreen Mode On/Off (key 2)", HK_ALT, 0x0D, cmd, GUI_FULL_SCREEN },	// Alt+Enter
	{ "StretchKey", "Integer Scaling On/Off", HK_NONE, 0, cmd, GUI_INTEGER_SCALE },	// gens64: no key by default (Gens.exe: Shift+F2)
	{ "VSyncKey", "VSync On/Off", HK_SHIFT, 0x72, cmd, GUI_VSYNC },				// Shift+F3
	{ "MotionBlurKey", "Fast Blur On/Off", HK_SHIFT, 0x78, cmd, GUI_FAST_BLUR },			// Shift+F9
	{ "RamSearchKey", "Ram Search", HK_NONE, 0, cmd, GUI_RAM_SEARCH },
	{ "RamWatchKey", "Ram Watch", HK_NONE, 0, cmd, GUI_RAM_WATCH },
	{ "PrevRenderKey", "Previous Shader Preset", HK_NONE, 0x78, cmd, GUI_SHADER_PREV },		// F9
	{ "NextRenderKey", "Next Shader Preset", HK_NONE, 0x79, cmd, GUI_SHADER_NEXT },		// F10
	{ "ShowFPSKey", "Show Framerate On/Off", HK_SHIFT, 0x79, cmd, GUI_SHOW_FPS },			// Shift+F10
	{ "AutoFrameskipKey", "Set Auto Frameskip", HK_NONE, 0x71, cmd, GUI_FRAMESKIP_AUTO },		// F2
	{ "PrevFrameskipKey", "Decrease Frameskip", HK_NONE, 0x72, cmd, GUI_FRAMESKIP_DEC },		// F3
	{ "NextFrameskipKey", "Increase Frameskip", HK_NONE, 0x73, cmd, GUI_FRAMESKIP_INC },		// F4
	{ "ScreenshotFileKey", "Screenshot To File", HK_NONE, 0x7B, cmd, GUI_SCREENSHOT },		// F12
	{ "ScreenshotClipboardKey", "Screenshot To Clipboard", HK_SHIFT, 0x7B, cmd, GUI_SCREENSHOT_CLIPBOARD },	// Shift+F12
	{ "ScreenshotFilteredFileKey", "Screenshot with Filters To File", HK_NONE, 0, cmd, GUI_SCREENSHOT_FILTERED },	// 28.12
	{ "ScreenshotFilteredClipboardKey", "Screenshot with Filters To Clipboard", HK_NONE, 0, cmd, GUI_SCREENSHOT_FILTERED_CLIPBOARD },
	{ "ScrollAKey", "Toggle Scroll A", HK_CTRL, 0x70, cmd, GUI_LAYER_FIRST + 3 },			// Ctrl+F1
	{ "ScrollBKey", "Toggle Scroll B", HK_CTRL, 0x71, cmd, GUI_LAYER_FIRST + 7 },			// Ctrl+F2
	{ "SpritesKey", "Toggle Sprites", HK_CTRL, 0x72, cmd, GUI_LAYER_FIRST + 11 },			// Ctrl+F3
	{ "PinkBGKey", "Toggle Pink BG", HK_CTRL, 0x73, cmd, GUI_PINK_BG },				// Ctrl+F4
	{ "SpritesOnTopKey", "Sprites On Top On/Off", HK_NONE, 0, cmd, GUI_LAYER_FIRST + 12 },
	{ "LockPaletteKey", "Lock/Unlock Palette", HK_NONE, 0, cmd, GUI_LAYER_FIRST + 17 },
	{ "LatencyComp0", "Latency Compensation 0", HK_NONE, 0, cmd, GUI_LATENCY_FIRST + 0 },
	{ "LatencyComp1", "Latency Compensation 1", HK_NONE, 0, cmd, GUI_LATENCY_FIRST + 1 },
	{ "LatencyComp2", "Latency Compensation 2", HK_NONE, 0, cmd, GUI_LATENCY_FIRST + 2 },
	{ "LatencyComp3", "Latency Compensation 3", HK_NONE, 0, cmd, GUI_LATENCY_FIRST + 3 },
	{ "LatencyComp4", "Latency Compensation 4", HK_NONE, 0, cmd, GUI_LATENCY_FIRST + 4 },
};
static const int NUM_HOTKEYS = sizeof(hotkeys) / sizeof(hotkeys[0]);

// the virtual keys of Windows -> the keys of FLTK (0: none)
static int vk_to_fl(int vk)
{
	if (vk >= 'A' && vk <= 'Z')
		return vk - 'A' + 'a';
	if (vk >= '0' && vk <= '9')
		return vk;
	if (vk >= 0x70 && vk <= 0x87)	// VK_F1 .. VK_F24
		return FL_F + 1 + (vk - 0x70);
	if (vk >= 0x60 && vk <= 0x69)	// VK_NUMPAD0 .. 9
		return FL_KP + '0' + (vk - 0x60);
	switch (vk)
	{
	case 0x08: return FL_BackSpace;
	case 0x09: return FL_Tab;
	case 0x0D: return FL_Enter;
	case 0x10: return FL_Shift_L;
	case 0x11: return FL_Control_L;
	case 0x12: return FL_Alt_L;
	case 0x13: return FL_Pause;
	case 0x14: return FL_Caps_Lock;
	case 0x1B: return FL_Escape;
	case 0x20: return ' ';
	case 0x21: return FL_Page_Up;
	case 0x22: return FL_Page_Down;
	case 0x23: return FL_End;
	case 0x24: return FL_Home;
	case 0x25: return FL_Left;
	case 0x26: return FL_Up;
	case 0x27: return FL_Right;
	case 0x28: return FL_Down;
	case 0x2C: return FL_Print;
	case 0x2D: return FL_Insert;
	case 0x2E: return FL_Delete;
	case 0x6A: return FL_KP + '*';
	case 0x6B: return FL_KP + '+';
	case 0x6D: return FL_KP + '-';
	case 0x6E: return FL_KP + '.';
	case 0x6F: return FL_KP + '/';
	case 0x90: return FL_Num_Lock;
	case 0x91: return FL_Scroll_Lock;
	case 0xBA: return ';';
	case 0xBB: return '=';
	case 0xBC: return ',';
	case 0xBD: return '-';
	case 0xBE: return '.';
	case 0xBF: return '/';
	case 0xC0: return '`';
	case 0xDB: return '[';
	case 0xDC: return '\\';
	case 0xDD: return ']';
	case 0xDE: return '\'';
	}
	return 0;
}

int Hotkeys_Vk_To_Fl(int vk) { return vk_to_fl(vk); }

static int mod_to_fl(int mod)
{
	return (mod & HK_ALT ? FL_ALT : 0) | (mod & HK_CTRL ? FL_CTRL : 0) | (mod & HK_SHIFT ? FL_SHIFT : 0);
}

// the key of FLTK -> a virtual key of Windows (0: none), for the keys set in gens-fltk
int Hotkeys_Fl_To_Vk(int fl)
{
	if (fl >= 'A' && fl <= 'Z')
		fl += 'a' - 'A';
	for (int vk = 1; vk < 0x100; vk++)
		if (vk_to_fl(vk) == fl && !(vk >= 'a' && vk <= 'z'))
			return vk;
	return 0;
}

static void apply(Hotkey &h)
{
	h.fl_key = 0;
	h.fl_mod = mod_to_fl(h.cmod);
	if (h.cvk)
		h.fl_key = vk_to_fl(h.cvk);
	else if (h.di > 0 && h.di < 0x100)	// a key that Gens.exe keeps as a DirectInput code (Alt, Ctrl, Shift...)
		h.fl_key = Input_Dik_To_Fl(h.di);
	h.down = false;
}

void Hotkeys_Load(void)
{
	for (int i = 0; i < NUM_HOTKEYS; i++)
	{
		Hotkey &h = hotkeys[i];
		char def[32], val[64];
		snprintf(def, sizeof(def), "0,%d,%d", h.mod, h.vk);
		Ini_Get_String("Input", h.cfg, def, val, sizeof(val));
		int di = 0, mod = 0, vk = 0;
		if (sscanf(val, "%d,%d,%d", &di, &mod, &vk) != 3)
			di = 0, mod = h.mod, vk = h.vk;
		h.di = di;
		h.cmod = mod;
		h.cvk = vk;
		apply(h);
	}
}

// for the key settings
int Hotkeys_Count(void) { return NUM_HOTKEYS; }
const char *Hotkeys_Name(int i) { return tr(hotkeys[i].name); }
const char *Hotkeys_Cfg(int i) { return hotkeys[i].cfg; }
void Hotkeys_Get(int i, int &di, int &mod, int &vk) { di = hotkeys[i].di; mod = hotkeys[i].cmod; vk = hotkeys[i].cvk; }
void Hotkeys_Get_Default(int i, int &di, int &mod, int &vk) { di = 0; mod = hotkeys[i].mod; vk = hotkeys[i].vk; }
void Hotkeys_Set(int i, int di, int mod, int vk)
{
	hotkeys[i].di = di;
	hotkeys[i].cmod = mod;
	hotkeys[i].cvk = vk;
	apply(hotkeys[i]);
}

// "Ctrl Shift R", "Pad1Button3" (the list of the key settings, as Gens.exe)
const char *Hotkeys_Text(int di, int mod, int vk)
{
	static char text[96];
	text[0] = 0;
	if (mod & HK_CTRL) strcat(text, "Ctrl ");
	if (mod & HK_ALT) strcat(text, "Alt ");
	if (mod & HK_SHIFT) strcat(text, "Shift ");
	if (vk)
	{
		int fl = vk_to_fl(vk);
		int dik = Input_Fl_To_Dik(fl);
		if (dik)
			strcat(text, Input_Key_Name(dik));
		else
		{
			char n[16];
			snprintf(n, sizeof(n), "VK 0x%02X", vk);
			strcat(text, n);
		}
	}
	else if (di)
		strcat(text, Input_Key_Name(di));
	else if (!mod)
		return "";
	size_t n = strlen(text);
	if (n && text[n - 1] == ' ')
		text[n - 1] = 0;
	return text;
}

void Hotkeys_Save(void (*set)(const char *section, const char *key, const char *value))
{
	for (int i = 0; i < NUM_HOTKEYS; i++)
	{
		char val[64];
		snprintf(val, sizeof(val), "%d,%d,%d", hotkeys[i].di, hotkeys[i].cmod, hotkeys[i].cvk);
		set("Input", hotkeys[i].cfg, val);
	}
}

// FL_KEYDOWN / FL_KEYUP of the main window: 1 if a hotkey took it
int Hotkeys_Handle(int event)
{
	int key = Fl::event_key();
	if (key >= 'A' && key <= 'Z')
		key += 'a' - 'A';
	int mods = Fl::event_state() & (FL_SHIFT | FL_CTRL | FL_ALT);
	int used = 0;
	for (int i = 0; i < NUM_HOTKEYS; i++)
	{
		Hotkey &h = hotkeys[i];
		if (!h.fl_key || h.fl_key != key)
			continue;
		if (event == FL_KEYUP)
		{
			h.down = false;
			continue;
		}
		if (h.run == NULL)	// held keys: the emulation loop polls them (any modifiers)
		{
			used = 1;
			continue;
		}
		if (h.fl_mod != mods)
			continue;
		used = 1;
		if (!h.down)
		{
			h.down = true;
			h.run(h.arg);
		}
	}
	return used;
}

// the hotkeys set to a joypad: polled by the main loop (with the focus, or always with Allow Background
// Input); the modifiers are those of the keyboard, as in Gens.exe
void Hotkeys_Poll(void)
{
	int mods = Fl::event_state() & (FL_SHIFT | FL_CTRL | FL_ALT);
	for (int i = 0; i < NUM_HOTKEYS; i++)
	{
		Hotkey &h = hotkeys[i];
		if (h.di < 0x100 || h.run == NULL)
			continue;
		bool now = Input_Key_Pressed(h.di);
		if (now && !h.down && (h.fl_mod == mods || !Gui_Window_Active()))
			h.run(h.arg);
		h.down = now;
	}
}

bool Hotkeys_Held(int which)
{
	for (int i = 0; i < NUM_HOTKEYS; i++)
	{
		Hotkey &h = hotkeys[i];
		if (h.run != NULL || h.arg != which)
			continue;
		if (h.di >= 0x100)
			return Input_Key_Pressed(h.di);
		return h.fl_key && Gui_Window_Active() && Fl::event_key(h.fl_key) != 0;
	}
	return false;
}

// the FLTK shortcut of a command, for the labels of the menu (0: none)
int Hotkeys_Shortcut(const char *cfg)
{
	for (int i = 0; i < NUM_HOTKEYS; i++)
		if (!strcmp(hotkeys[i].cfg, cfg))
			return hotkeys[i].fl_key ? hotkeys[i].fl_mod | hotkeys[i].fl_key : 0;
	return 0;
}
