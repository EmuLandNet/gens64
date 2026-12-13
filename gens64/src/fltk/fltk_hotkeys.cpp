// gens64: the hotkeys of gens-fltk: the commands of Gens.exe with its default keys (s_inputButtons of
// G_dinput.cpp) and its names in gens.cfg ([Input], "<joypad>,<modifiers>,<virtual key>": the keys set in
// Gens.exe work here too). The commands of the emulation, the savestates and the movies;
// the key settings dialog comes with the settings (stage 5). Keys of joypads (the first number) later.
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
	int mod, vk;		// the default (Gens.exe)
	void (*run)(int arg);	// NULL: a key that is held (fast forward, frame advance)
	int arg;
	int fl_key, fl_mod;	// in FLTK terms, from the configuration
	bool down;		// pressed (the auto repeat of the keyboard does not run the command again)
};

static void slot_load(int n) { Gui_Load_State(n); }
static void slot_save(int n) { Gui_Save_State(n); }
static void slot_set(int n) { Gui_Set_State_Slot(n, true); }
static void cmd(int c) { Gui_Command(c); }

static Hotkey hotkeys[] =
{
	{ "OpenROMKey", HK_CTRL, 'O', cmd, GUI_OPEN_ROM },
	{ "CloseROMKey", HK_CTRL, 'C', cmd, GUI_CLOSE_ROM },
	{ "PauseKey0", HK_NONE, 0x1B, cmd, GUI_PAUSE },	// VK_ESCAPE
	{ "PauseKey", HK_NONE, 0x13, cmd, GUI_PAUSE },	// VK_PAUSE
	{ "ResetKey", HK_CTRL | HK_SHIFT, 'R', cmd, GUI_HARD_RESET },
	{ "OpenMostRecentROM", HK_NONE, 0, cmd, GUI_OPEN_RECENT_ROM },
	{ "FastForwardKey", HK_NONE, 0x09, NULL, HOTKEY_FAST_FORWARD },	// VK_TAB
	{ "SkipFrameKey", HK_NONE, 0xDC, NULL, HOTKEY_FRAME_ADVANCE },	// VK_OEM_5 (\)
	{ "ToggleFastForwardKey", HK_SHIFT, 0x09, cmd, GUI_TOGGLE_FAST_FORWARD },
	{ "Load1Key", HK_NONE, '1', slot_load, 1 }, { "Load2Key", HK_NONE, '2', slot_load, 2 },
	{ "Load3Key", HK_NONE, '3', slot_load, 3 }, { "Load4Key", HK_NONE, '4', slot_load, 4 },
	{ "Load5Key", HK_NONE, '5', slot_load, 5 }, { "Load6Key", HK_NONE, '6', slot_load, 6 },
	{ "Load7Key", HK_NONE, '7', slot_load, 7 }, { "Load8Key", HK_NONE, '8', slot_load, 8 },
	{ "Load9Key", HK_NONE, '9', slot_load, 9 }, { "Load0Key", HK_NONE, '0', slot_load, 0 },
	{ "Save1Key", HK_SHIFT, '1', slot_save, 1 }, { "Save2Key", HK_SHIFT, '2', slot_save, 2 },
	{ "Save3Key", HK_SHIFT, '3', slot_save, 3 }, { "Save4Key", HK_SHIFT, '4', slot_save, 4 },
	{ "Save5Key", HK_SHIFT, '5', slot_save, 5 }, { "Save6Key", HK_SHIFT, '6', slot_save, 6 },
	{ "Save7Key", HK_SHIFT, '7', slot_save, 7 }, { "Save8Key", HK_SHIFT, '8', slot_save, 8 },
	{ "Save9Key", HK_SHIFT, '9', slot_save, 9 }, { "Save0Key", HK_SHIFT, '0', slot_save, 0 },
	{ "Set1Key", HK_CTRL, '1', slot_set, 1 }, { "Set2Key", HK_CTRL, '2', slot_set, 2 },
	{ "Set3Key", HK_CTRL, '3', slot_set, 3 }, { "Set4Key", HK_CTRL, '4', slot_set, 4 },
	{ "Set5Key", HK_CTRL, '5', slot_set, 5 }, { "Set6Key", HK_CTRL, '6', slot_set, 6 },
	{ "Set7Key", HK_CTRL, '7', slot_set, 7 }, { "Set8Key", HK_CTRL, '8', slot_set, 8 },
	{ "Set9Key", HK_CTRL, '9', slot_set, 9 }, { "Set0Key", HK_CTRL, '0', slot_set, 0 },
	{ "SetNextKey", HK_NONE, 0x76, cmd, GUI_NEXT_SLOT },		// VK_F7
	{ "SetPrevKey", HK_NONE, 0x75, cmd, GUI_PREVIOUS_SLOT },	// VK_F6
	// the names of these two are crossed in Gens.exe: F8 loads, F5 saves
	{ "SaveCurrentKey", HK_NONE, 0x77, slot_load, -1 },		// VK_F8
	{ "QuickLoadKey", HK_NONE, 0, slot_load, -1 },
	{ "LoadCurrentKey", HK_NONE, 0x74, slot_save, -1 },		// VK_F5
	{ "QuickSaveKey", HK_NONE, 0, slot_save, -1 },
	{ "LoadFromKey", HK_SHIFT, 0x77, cmd, GUI_LOAD_STATE_AS },	// Shift+F8
	{ "SaveAsKey", HK_SHIFT, 0x74, cmd, GUI_SAVE_STATE_AS },	// Shift+F5
	// the movies
	{ "OpenMostRecentMovie", HK_NONE, 0, cmd, GUI_OPEN_RECENT_MOVIE },
	{ "PlayMovieKey", HK_NONE, 0, cmd, GUI_PLAY_MOVIE },
	{ "RecordMovieKey", HK_NONE, 0, cmd, GUI_RECORD_MOVIE },
	{ "WatchFromBeginningKey", HK_NONE, 0, cmd, GUI_WATCH_FROM_BEGINNING },
	{ "Resume RecordMovieKey", HK_NONE, 0, cmd, GUI_RESUME_RECORD },
	{ "StopMovieKey", HK_NONE, 0, cmd, GUI_STOP_MOVIE },
	{ "ToggleReadOnlyKey", HK_CTRL, 'T', cmd, GUI_TOGGLE_READ_ONLY },
	{ "LagResetKey", HK_CTRL, 'R', cmd, GUI_LAG_RESET },
	{ "ShowInputKey", HK_NONE, 0xBC, cmd, GUI_SHOW_INPUT },			// VK_OEM_COMMA
	{ "ShowFrameAndLagCounterKey", HK_NONE, 0xBE, cmd, GUI_SHOW_FRAME_LAG_COUNTER },	// VK_OEM_PERIOD
	{ "ToggleCounterTimeUnitKey", HK_NONE, 0, cmd, GUI_TOGGLE_TIME_UNIT },
	{ "ShowFrameCounterKey", HK_NONE, 0, cmd, GUI_SHOW_FRAME_COUNTER },
	{ "ShowLagCounterKey", HK_NONE, 0, cmd, GUI_SHOW_LAG_COUNTER },
	{ "AllTracksKey", HK_CTRL | HK_SHIFT, '0', cmd, GUI_TRACK_ALL },
	{ "Track1Key", HK_CTRL | HK_SHIFT, '1', cmd, GUI_TRACK_1 },
	{ "Track2Key", HK_CTRL | HK_SHIFT, '2', cmd, GUI_TRACK_2 },
	{ "Track3Key", HK_CTRL | HK_SHIFT, '3', cmd, GUI_TRACK_3 },
	{ "PrevTrackKey", HK_SHIFT, 0xBC, cmd, GUI_PREV_TRACK },		// Shift+,
	{ "NextTrackKey", HK_SHIFT, 0xBE, cmd, GUI_NEXT_TRACK },		// Shift+.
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

static int mod_to_fl(int mod)
{
	return (mod & HK_ALT ? FL_ALT : 0) | (mod & HK_CTRL ? FL_CTRL : 0) | (mod & HK_SHIFT ? FL_SHIFT : 0);
}

void Hotkeys_Load(void)
{
	for (int i = 0; i < NUM_HOTKEYS; i++)
	{
		Hotkey &h = hotkeys[i];
		char def[32], val[64];
		snprintf(def, sizeof(def), "0,%d,%d", h.mod, h.vk);
		Ini_Get_String("Input", h.cfg, def, val, sizeof(val));
		int joy = 0, mod = 0, vk = 0;
		if (sscanf(val, "%d,%d,%d", &joy, &mod, &vk) != 3 || joy != 0)
			mod = vk = 0;	// a key of a joypad: not yet
		h.fl_key = vk_to_fl(vk);
		h.fl_mod = mod_to_fl(mod);
		h.down = false;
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

bool Hotkeys_Held(int which)
{
	for (int i = 0; i < NUM_HOTKEYS; i++)
		if (hotkeys[i].run == NULL && hotkeys[i].arg == which && hotkeys[i].fl_key)
			return Fl::event_key(hotkeys[i].fl_key) != 0;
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
