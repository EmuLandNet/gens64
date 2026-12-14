// gens64: the controllers of gens-fltk: the keys of the 8 joypads (2 ports, 4 with a team player) as Keys_Def
// and Update_Controllers of Gens.exe (G_dinput.cpp), with its codes in gens.cfg ([Input] P1.Up ... P2D.Z):
// a key of the keyboard is a DirectInput scan code (DIK_*, < 0x100), a joypad is 0x1000 + 0x100 * pad +
// an axis (1-0xA), a button (0x10 + n) or a hat (0x80 + 0x10 * hat + 1-4), as Check_Key_Pressed reads it.
// The keys set in Gens.exe work here and back. Joypads through SDL3 (joystick API: the buttons and axes
// in the order of the device, as DirectInput gives them).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <FL/Fl.H>
#include <FL/Enumerations.H>

#include <SDL3/SDL.h>

#include "fltk_gui.h"
#include "core_config.h"
#include "io.h"

int LeftRightEnabled = 0;	// [Input] LeftRightEnabled: Left+Right / Up+Down allowed
int BackgroundInput = 0;	// [Input] Allow Background Input: joypads (and their hotkeys) without the focus

// ---------------------------------------------------------------------------------------------------
// the keyboard: DirectInput scan codes and FLTK keys

struct Dik_Key { int dik; int fl; const char *name; };
static const Dik_Key dik_keys[] =
{
	{ 0x01, FL_Escape, "Escape" }, { 0x02, '1', "1" }, { 0x03, '2', "2" }, { 0x04, '3', "3" }, { 0x05, '4', "4" },
	{ 0x06, '5', "5" }, { 0x07, '6', "6" }, { 0x08, '7', "7" }, { 0x09, '8', "8" }, { 0x0A, '9', "9" },
	{ 0x0B, '0', "0" }, { 0x0C, '-', "-" }, { 0x0D, '=', "=" }, { 0x0E, FL_BackSpace, "Backspace" },
	{ 0x0F, FL_Tab, "Tab" }, { 0x10, 'q', "Q" }, { 0x11, 'w', "W" }, { 0x12, 'e', "E" }, { 0x13, 'r', "R" },
	{ 0x14, 't', "T" }, { 0x15, 'y', "Y" }, { 0x16, 'u', "U" }, { 0x17, 'i', "I" }, { 0x18, 'o', "O" },
	{ 0x19, 'p', "P" }, { 0x1A, '[', "[" }, { 0x1B, ']', "]" }, { 0x1C, FL_Enter, "Enter" },
	{ 0x1D, FL_Control_L, "Left Ctrl" }, { 0x1E, 'a', "A" }, { 0x1F, 's', "S" }, { 0x20, 'd', "D" },
	{ 0x21, 'f', "F" }, { 0x22, 'g', "G" }, { 0x23, 'h', "H" }, { 0x24, 'j', "J" }, { 0x25, 'k', "K" },
	{ 0x26, 'l', "L" }, { 0x27, ';', ";" }, { 0x28, '\'', "'" }, { 0x29, '`', "`" }, { 0x2A, FL_Shift_L, "Left Shift" },
	{ 0x2B, '\\', "\\" }, { 0x2C, 'z', "Z" }, { 0x2D, 'x', "X" }, { 0x2E, 'c', "C" }, { 0x2F, 'v', "V" },
	{ 0x30, 'b', "B" }, { 0x31, 'n', "N" }, { 0x32, 'm', "M" }, { 0x33, ',', "," }, { 0x34, '.', "." },
	{ 0x35, '/', "/" }, { 0x36, FL_Shift_R, "Right Shift" }, { 0x37, FL_KP + '*', "Num *" }, { 0x38, FL_Alt_L, "Left Alt" },
	{ 0x39, ' ', "Space" }, { 0x3A, FL_Caps_Lock, "Caps Lock" }, { 0x3B, FL_F + 1, "F1" }, { 0x3C, FL_F + 2, "F2" },
	{ 0x3D, FL_F + 3, "F3" }, { 0x3E, FL_F + 4, "F4" }, { 0x3F, FL_F + 5, "F5" }, { 0x40, FL_F + 6, "F6" },
	{ 0x41, FL_F + 7, "F7" }, { 0x42, FL_F + 8, "F8" }, { 0x43, FL_F + 9, "F9" }, { 0x44, FL_F + 10, "F10" },
	{ 0x45, FL_Num_Lock, "Num Lock" }, { 0x46, FL_Scroll_Lock, "Scroll Lock" }, { 0x47, FL_KP + '7', "Num 7" },
	{ 0x48, FL_KP + '8', "Num 8" }, { 0x49, FL_KP + '9', "Num 9" }, { 0x4A, FL_KP + '-', "Num -" },
	{ 0x4B, FL_KP + '4', "Num 4" }, { 0x4C, FL_KP + '5', "Num 5" }, { 0x4D, FL_KP + '6', "Num 6" },
	{ 0x4E, FL_KP + '+', "Num +" }, { 0x4F, FL_KP + '1', "Num 1" }, { 0x50, FL_KP + '2', "Num 2" },
	{ 0x51, FL_KP + '3', "Num 3" }, { 0x52, FL_KP + '0', "Num 0" }, { 0x53, FL_KP + '.', "Num ." },
	{ 0x56, '<', "<" }, { 0x57, FL_F + 11, "F11" }, { 0x58, FL_F + 12, "F12" }, { 0x9C, FL_KP_Enter, "Num Enter" },
	{ 0x9D, FL_Control_R, "Right Ctrl" }, { 0xB5, FL_KP + '/', "Num /" }, { 0xB7, FL_Print, "Print Screen" },
	{ 0xB8, FL_Alt_R, "Right Alt" }, { 0xC5, FL_Pause, "Pause" }, { 0xC7, FL_Home, "Home" }, { 0xC8, FL_Up, "Up" },
	{ 0xC9, FL_Page_Up, "Page Up" }, { 0xCB, FL_Left, "Left" }, { 0xCD, FL_Right, "Right" }, { 0xCF, FL_End, "End" },
	{ 0xD0, FL_Down, "Down" }, { 0xD1, FL_Page_Down, "Page Down" }, { 0xD2, FL_Insert, "Insert" },
	{ 0xD3, FL_Delete, "Delete" }, { 0xDB, FL_Meta_L, "Left Win" }, { 0xDC, FL_Meta_R, "Right Win" },
	{ 0xDD, FL_Menu, "Menu" },
};

int Input_Dik_To_Fl(int dik)
{
	for (const Dik_Key &k : dik_keys)
		if (k.dik == dik)
			return k.fl;
	return 0;
}

int Input_Fl_To_Dik(int fl)
{
	if (fl >= 'A' && fl <= 'Z')
		fl += 'a' - 'A';
	for (const Dik_Key &k : dik_keys)
		if (k.fl == fl)
			return k.dik;
	return 0;
}

// ---------------------------------------------------------------------------------------------------
// joypads

#define MAX_PADS 16	// the number of the pad is 4 bits of the code

static SDL_Joystick *joys[MAX_PADS];
static bool sdl_joy = false;

static void open_joysticks(void)
{
	int n = 0;
	SDL_JoystickID *ids = SDL_GetJoysticks(&n);
	if (!ids)
		return;
	for (int i = 0; i < n; i++)
	{
		bool open = false;
		for (int j = 0; j < MAX_PADS; j++)
			if (joys[j] && SDL_GetJoystickID(joys[j]) == ids[i])
				open = true;
		if (open)
			continue;
		for (int j = 0; j < MAX_PADS; j++)
			if (!joys[j])
			{
				joys[j] = SDL_OpenJoystick(ids[i]);
				break;
			}
	}
	SDL_free(ids);
}

void Input_Init(void)
{
	SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
	SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");	// the focus is FLTK's: checked here
	if (!SDL_InitSubSystem(SDL_INIT_JOYSTICK))
	{
		fprintf(stderr, "gens-fltk: no joypads: %s\n", SDL_GetError());
		return;
	}
	sdl_joy = true;
	open_joysticks();
}

void Input_Quit(void)
{
	if (!sdl_joy)
		return;
	for (SDL_Joystick *&j : joys)
		if (j)
		{
			SDL_CloseJoystick(j);
			j = NULL;
		}
	SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
	sdl_joy = false;
}

// the state of the joypads now; a pad plugged in or out keeps the numbers of the others (as long as it runs)
void Input_Update(void)
{
	if (!sdl_joy)
		return;
	SDL_Event ev;
	bool changed = false;
	while (SDL_PollEvent(&ev))
	{
		if (ev.type == SDL_EVENT_JOYSTICK_ADDED)
			changed = true;
		else if (ev.type == SDL_EVENT_JOYSTICK_REMOVED)
			for (SDL_Joystick *&j : joys)
				if (j && SDL_GetJoystickID(j) == ev.jdevice.which)
				{
					SDL_CloseJoystick(j);
					j = NULL;
				}
	}
	if (changed)
		open_joysticks();
	SDL_UpdateJoysticks();
}

int Input_Pad_Count(void)
{
	int n = 0;
	for (SDL_Joystick *j : joys)
		n += j != NULL;
	return n;
}

// Check_Key_Pressed of G_dinput.cpp for the codes of joypads; DirectInput gave X / Y in -1000..1000
// (pressed beyond 500) and Rx / Ry / Z in 0..65535 (pressed below 0x3FFF or above 0xBFFF): half way
// in both cases, so -16384 / 16384 of SDL
static bool pad_pressed(int key)
{
	SDL_Joystick *j = joys[(key >> 8) & 0xF];
	if (!j)
		return false;
	if (key & 0x80)	// a hat
	{
		int hat = (key >> 4) & 3;
		if (hat >= SDL_GetNumJoystickHats(j))
			return false;
		Uint8 v = SDL_GetJoystickHat(j, hat);
		switch (key & 0xF)
		{
		case 1: return (v & SDL_HAT_UP) != 0;
		case 2: return (v & SDL_HAT_RIGHT) != 0;
		case 3: return (v & SDL_HAT_DOWN) != 0;
		case 4: return (v & SDL_HAT_LEFT) != 0;
		}
		return false;
	}
	if (key & 0x70)	// a button
	{
		int b = (key & 0xFF) - 0x10;
		return b < SDL_GetNumJoystickButtons(j) && SDL_GetJoystickButton(j, b);
	}
	static const struct { int axis, sign; } axes[11] =
	{
		{ -1, 0 }, { 1, -1 }, { 1, 1 }, { 0, -1 }, { 0, 1 }, { 3, -1 }, { 3, 1 }, { 4, -1 }, { 4, 1 }, { 2, -1 }, { 2, 1 },
	};
	int a = key & 0xF;
	if (a < 1 || a > 0xA || axes[a].axis >= SDL_GetNumJoystickAxes(j))
		return false;
	int v = SDL_GetJoystickAxis(j, axes[a].axis);
	return axes[a].sign < 0 ? v < -16384 : v > 16384;
}

bool Input_Key_Pressed(int key)
{
	if (key <= 0)
		return false;
	if (key < 0x100)
	{
		if (!Gui_Window_Active())
			return false;	// another window has the keyboard
		int fl = Input_Dik_To_Fl(key);
		return fl && Fl::event_key(fl);
	}
	if (!BackgroundInput && !Gui_Window_Active())
		return false;
	return pad_pressed(key);
}

// a joypad control newly pressed since the last call (the key settings); 0: none
int Input_Pad_Pressed_New(void)
{
	static bool was[MAX_PADS][0x100];
	Input_Update();
	int found = 0;
	for (int p = 0; p < MAX_PADS; p++)
	{
		if (!joys[p])
			continue;
		for (int c = 1; c < 0x100; c++)
		{
			if ((c & 0x80) && (c & 0xF) > 4)
				continue;
			if (!(c & 0xF0) && c > 0xA)
				continue;
			int key = 0x1000 + 0x100 * p + c;
			bool now = pad_pressed(key);
			if (now && !was[p][c] && !found)
				found = key;
			was[p][c] = now;
		}
	}
	return found;
}

void Input_Pad_Reset_New(void)
{
	while (Input_Pad_Pressed_New())
		;
}

// the name of a code: "Up", "Pad1Button3", "Pad2Povhat1Left" (as Gens.exe)
const char *Input_Key_Name(int key)
{
	static char name[64];
	if (key <= 0)
		return "";
	if (key < 0x100)
	{
		for (const Dik_Key &k : dik_keys)
			if (k.dik == key)
				return k.name;
		snprintf(name, sizeof(name), "Key 0x%02X", key);
		return name;
	}
	int pad = ((key >> 8) & 0xF) + 1;
	if (key & 0x80)
	{
		static const char *dirs[] = { "?", "Up", "Right", "Down", "Left" };
		int d = key & 0xF;
		snprintf(name, sizeof(name), "Pad%dPovhat%d%s", pad, ((key >> 4) & 3) + 1, d <= 4 ? dirs[d] : "?");
	}
	else if (key & 0x70)
		snprintf(name, sizeof(name), "Pad%dButton%d", pad, (key & 0xFF) - 0xF);
	else
	{
		static const char *axes[] = { "?", "Up", "Down", "Left", "Right", "RLeft", "RRight", "RUp", "RDown", "ZRight", "ZLeft" };
		int a = key & 0xF;
		snprintf(name, sizeof(name), "Pad%d%s", pad, a <= 0xA ? axes[a] : "?");
	}
	return name;
}

// ---------------------------------------------------------------------------------------------------
// the 8 joypads (Keys_Def, Update_Controllers)

Pad_Def Keys_Def[8];

const char *const Pad_Cfg_Names[8] = { "P1", "P2", "P1B", "P1C", "P1D", "P2B", "P2C", "P2D" };
const char *const Pad_Button_Names[12] = { "Start", "Mode", "A", "B", "C", "X", "Y", "Z", "Up", "Down", "Left", "Right" };

static const Pad_Def default_keys[2] =
{
	{ { 0x1C, 0x36, 0x1E, 0x1F, 0x20, 0x2C, 0x2D, 0x2E, 0xC8, 0xD0, 0xCB, 0xCD } },	// Enter, Right Shift, ASD, ZXC, arrows
	{ { 0x16, 0x14, 0x25, 0x26, 0x32, 0x17, 0x18, 0x19, 0x15, 0x23, 0x22, 0x24 } },	// U T, K L M, I O P, Y H G J
};

void Input_Default_Keys(int pad, Pad_Def &def)
{
	if (pad < 2)
		def = default_keys[pad];
	else
		memset(&def, 0, sizeof(def));
}

void Input_Load_Config(void)
{
	for (int p = 0; p < 8; p++)
	{
		Pad_Def def;
		Input_Default_Keys(p, def);
		for (int b = 0; b < 12; b++)
		{
			char key[16];
			snprintf(key, sizeof(key), "%s.%s", Pad_Cfg_Names[p], Pad_Button_Names[b]);
			Keys_Def[p].key[b] = Ini_Get_Int("Input", key, def.key[b]);
		}
	}
	LeftRightEnabled = Ini_Get_Int("Input", "LeftRightEnabled", 0);
	BackgroundInput = Ini_Get_Int("Input", "Allow Background Input", 0) != 0;
}

struct Pad_Vars
{
	unsigned int &Type, &Up, &Down, &Left, &Right, &Start, &Mode, &A, &B, &C, &X, &Y, &Z;
	unsigned int UpReally, DownReally, LeftReally, RightReally;	// the keys held (for Up+Down, Left+Right)
};
#define PAD_VARS(n) { Controller_##n##_Type, Controller_##n##_Up, Controller_##n##_Down, Controller_##n##_Left, \
	Controller_##n##_Right, Controller_##n##_Start, Controller_##n##_Mode, Controller_##n##_A, Controller_##n##_B, \
	Controller_##n##_C, Controller_##n##_X, Controller_##n##_Y, Controller_##n##_Z, 1, 1, 1, 1 }
static Pad_Vars pads[8] = { PAD_VARS(1), PAD_VARS(2), PAD_VARS(1B), PAD_VARS(1C), PAD_VARS(1D), PAD_VARS(2B),
	PAD_VARS(2C), PAD_VARS(2D) };

static unsigned int up(int key) { return Input_Key_Pressed(key) ? 0 : 1; }	// active low

// Update_Controllers of G_dinput.cpp (without the auto fire / auto hold: they come with their hotkeys)
void Gui_Read_Keyboard(void)
{
	Input_Update();
	for (int i = 0; i < 8; i++)
	{
		if ((i == 2 || i == 3 || i == 4) && !(Controller_1_Type & 0x10))
			continue;	// no team player on port 1
		if ((i == 5 || i == 6 || i == 7) && !(Controller_2_Type & 0x10))
			continue;
		const int *k = Keys_Def[i].key;
		Pad_Vars &v = pads[i];
		v.Start = up(k[PAD_START]);
		v.A = up(k[PAD_A]);
		v.B = up(k[PAD_B]);
		v.C = up(k[PAD_C]);
		int three_buttons = !(v.Type & 1);
		v.Mode = three_buttons || up(k[PAD_MODE]);
		v.X = three_buttons || up(k[PAD_X]);
		v.Y = three_buttons || up(k[PAD_Y]);
		v.Z = three_buttons || up(k[PAD_Z]);
		unsigned int u = up(k[PAD_UP]), d = up(k[PAD_DOWN]), l = up(k[PAD_LEFT]), r = up(k[PAD_RIGHT]);
		if (LeftRightEnabled)
		{
			v.Up = u;
			v.Down = d;
			v.Left = l;
			v.Right = r;
		}
		else
		{
			// no Left+Right or Up+Down together; the key held last stays pressed
			unsigned int upNext = u, downNext = d, leftNext = l, rightNext = r;
			if (!upNext && !downNext)
				upNext = v.DownReally, downNext = v.UpReally;
			if (!leftNext && !rightNext)
				leftNext = v.RightReally, rightNext = v.LeftReally;
			if (upNext || downNext)
				v.Up = upNext, v.Down = downNext;
			if (leftNext || rightNext)
				v.Left = leftNext, v.Right = rightNext;
			v.UpReally = u;
			v.DownReally = d;
			v.LeftReally = l;
			v.RightReally = r;
		}
	}
}
