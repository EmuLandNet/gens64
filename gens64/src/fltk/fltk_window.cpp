// gens64: the main window of gens-fltk: the menu and the picture of the emulated system (MD_Screen32),
// messages over it, the keyboard as the controllers. Stage 1 of the interface (docs/architecture.md):
// the picture is scaled in software (nearest pixel); the OpenGL output and the filters come later.
#include <stdio.h>
#include <string.h>
#include <vector>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Widget.H>
#include <FL/fl_draw.H>
#include <FL/fl_ask.H>

#include "fltk_gui.h"
#include "gens.h"
#include "core_state.h"
#include "vdp_io.h"
#include "vdp_rend.h"
#include "io.h"
#include "Rom.h"
#include "movie.h"
#include "sound_core.h"

extern char track;	// movie.cpp: the players being recorded

extern unsigned int FrameCount;

static const int MENU_H = 25;
static const int SCREEN_W = 320, SCREEN_H = 240;	// the area of the picture at 1x (as Gens.exe)

// ---------------------------------------------------------------------------------------------------
// the picture

static char info_text[1024];
static unsigned int info_until;	// Core_Time_Ms() when the message goes away
static bool info_shown;

extern "C" unsigned int Core_Time_Ms(void);

class Gens_Screen : public Fl_Widget
{
public:
	Gens_Screen(int X, int Y, int W, int H) : Fl_Widget(X, Y, W, H) {}

	void draw() override
	{
		fl_push_clip(x(), y(), w(), h());
		fl_rectf(x(), y(), w(), h(), FL_BLACK);
		// as Show_Genesis_Screen of Gens.exe: the lines of the picture, 256 pixels wide stretched to the
		// width of 320 (Correct_256_Aspect_Ratio), centred in the area of 320x240 times the scale
		int src_w = IS_FULL_X_RESOLUTION ? 320 : 256;
		int src_h = VDP_Num_Vis_Lines;
		double k = w() / (double) SCREEN_W < h() / (double) SCREEN_H ? w() / (double) SCREEN_W : h() / (double) SCREEN_H;
		int dst_w = (int) (SCREEN_W * k), dst_h = (int) (src_h * k);
		int dst_x = x() + (w() - dst_w) / 2, dst_y = y() + (h() - dst_h) / 2;
		if (Game && dst_w > 0 && dst_h > 0)
		{
			rgb.resize((size_t) dst_w * dst_h * 3);
			xmap.resize(dst_w);
			for (int i = 0; i < dst_w; i++)
				xmap[i] = 8 + i * src_w / dst_w;	// MD_Screen32: 336 pixels a line, the picture from 8
			unsigned char *p = &rgb[0];
			for (int j = 0; j < dst_h; j++)
			{
				const unsigned int *line = &MD_Screen32[336 * (j * src_h / dst_h)];
				for (int i = 0; i < dst_w; i++, p += 3)
				{
					unsigned int c = line[xmap[i]];	// 0x00RRGGBB
					p[0] = (unsigned char) (c >> 16);
					p[1] = (unsigned char) (c >> 8);
					p[2] = (unsigned char) c;
				}
			}
			fl_draw_image(&rgb[0], dst_x, dst_y, dst_w, dst_h, 3);
		}
		else if (!Game)
		{
			fl_color(fl_rgb_color(0x60, 0x60, 0x68));
			fl_font(FL_HELVETICA_BOLD, (int) (28 * k));
			fl_draw(GENS_NAME, x(), y(), w(), h(), FL_ALIGN_CENTER);
		}
		Gui_Draw_Movie_Overlay(dst_x, dst_y, dst_w, dst_h, k);
		draw_info(dst_x, dst_y, dst_w, dst_h, k);
		fl_pop_clip();
	}

private:
	std::vector<unsigned char> rgb;
	std::vector<int> xmap;

	// the message of Put_Info: at the bottom left of the picture, white with a dark outline
	void draw_info(int X, int Y, int W, int H, double k)
	{
		if (!info_shown)
			return;
		if ((int) (info_until - Core_Time_Ms()) <= 0)
		{
			info_shown = false;
			return;
		}
		int size = (int) (11 * k);
		if (size < 10)
			size = 10;
		fl_font(FL_HELVETICA_BOLD, size);
		int tx = X + (int) (6 * k), ty = Y + H - (int) (6 * k) - fl_descent();
		fl_color(FL_BLACK);
		for (int dx = -1; dx <= 1; dx++)
			for (int dy = -1; dy <= 1; dy++)
				if (dx || dy)
					fl_draw(info_text, tx + dx, ty + dy);
		fl_color(FL_WHITE);
		fl_draw(info_text, tx, ty);
	}
};

static Gens_Screen *screen;
static Fl_Double_Window *main_win;

static void info_expired(void *)
{
	if (screen)
		screen->redraw();
}

void Gui_Info(const char *text, int ms, bool immediate)
{
	strncpy(info_text, text, sizeof(info_text) - 1);
	info_until = Core_Time_Ms() + ms;
	info_shown = true;
	Fl::remove_timeout(info_expired);
	Fl::add_timeout(ms / 1000.0 + 0.05, info_expired);	// the picture without it when paused
	if (immediate && screen)
	{
		screen->redraw();
		Fl::flush();
	}
}

void Gui_Redraw_Screen(void)
{
	if (screen)
		screen->redraw();
}

// ---------------------------------------------------------------------------------------------------
// the keyboard as the controllers: the default keys of Gens.exe (Keys_Def of G_dinput.cpp); the
// key configuration comes with the settings (stage 5)

struct Pad_Keys { int Start, Mode, A, B, C, X, Y, Z, Up, Down, Left, Right; };
static const Pad_Keys pad_keys[2] =
{
	{ FL_Enter, FL_Shift_R, 'a', 's', 'd', 'z', 'x', 'c', FL_Up, FL_Down, FL_Left, FL_Right },
	{ 'u', 't', 'k', 'l', 'm', 'i', 'o', 'p', 'y', 'h', 'g', 'j' },
};

struct Pad_Vars
{
	unsigned int &Type, &Up, &Down, &Left, &Right, &Start, &Mode, &A, &B, &C, &X, &Y, &Z;
	unsigned int UpReally, DownReally, LeftReally, RightReally;	// the keys held (for Up+Down, Left+Right)
};
static Pad_Vars pads[2] =
{
	{ Controller_1_Type, Controller_1_Up, Controller_1_Down, Controller_1_Left, Controller_1_Right, Controller_1_Start,
	  Controller_1_Mode, Controller_1_A, Controller_1_B, Controller_1_C, Controller_1_X, Controller_1_Y, Controller_1_Z, 1, 1, 1, 1 },
	{ Controller_2_Type, Controller_2_Up, Controller_2_Down, Controller_2_Left, Controller_2_Right, Controller_2_Start,
	  Controller_2_Mode, Controller_2_A, Controller_2_B, Controller_2_C, Controller_2_X, Controller_2_Y, Controller_2_Z, 1, 1, 1, 1 },
};

extern int LeftRightEnabled;	// fltk_host.cpp (Gens.exe: an option of the input settings)

// 1: released (the controller variables are active low, as in Update_Controllers)
static unsigned int key_up(int key)
{
	if (!Gui_Window_Active())
		return 1;	// another window has the keyboard
	return Fl::event_key(key) ? 0 : 1;
}

void Gui_Read_Keyboard(void)
{
	for (int i = 0; i < 2; i++)
	{
		const Pad_Keys &k = pad_keys[i];
		Pad_Vars &v = pads[i];
		v.Start = key_up(k.Start);
		v.A = key_up(k.A);
		v.B = key_up(k.B);
		v.C = key_up(k.C);
		int three_buttons = !(v.Type & 1);
		v.Mode = three_buttons || key_up(k.Mode);
		v.X = three_buttons || key_up(k.X);
		v.Y = three_buttons || key_up(k.Y);
		v.Z = three_buttons || key_up(k.Z);
		unsigned int up = key_up(k.Up), down = key_up(k.Down), left = key_up(k.Left), right = key_up(k.Right);
		if (LeftRightEnabled)
		{
			v.Up = up;
			v.Down = down;
			v.Left = left;
			v.Right = right;
		}
		else
		{
			// as Update_Controllers: no Left+Right or Up+Down together; the key held last stays pressed
			unsigned int upNext = up, downNext = down, leftNext = left, rightNext = right;
			if (!upNext && !downNext)
				upNext = v.DownReally, downNext = v.UpReally;
			if (!leftNext && !rightNext)
				leftNext = v.RightReally, rightNext = v.LeftReally;
			if (upNext || downNext)
				v.Up = upNext, v.Down = downNext;
			if (leftNext || rightNext)
				v.Left = leftNext, v.Right = rightNext;
			v.UpReally = up;
			v.DownReally = down;
			v.LeftReally = left;
			v.RightReally = right;
		}
	}
}

// ---------------------------------------------------------------------------------------------------
// the menu (the items of Gens.exe come stage by stage). It is built again by Gui_Update_Menu, with the
// ROM history, the checked items and the shortcuts of the hotkeys (labels only: the hotkeys run them).

static void cb_cmd(Fl_Widget *, void *v) { Gui_Command((int) (intptr_t) v); }
static void cb_recent(Fl_Widget *, void *v) { Gui_Open_Recent_Rom((int) (intptr_t) v); }
static void cb_recent_movie(Fl_Widget *, void *v) { Gui_Open_Recent_Movie((int) (intptr_t) v); }
static void cb_counter_pos(Fl_Widget *, void *v) { FrameCounterPosition = (int) (intptr_t) v; Gui_Update_Menu(); Gui_Redraw_Screen(); }
static void cb_slot(Fl_Widget *, void *v) { Gui_Set_State_Slot((int) (intptr_t) v, false); }
static void cb_save(Fl_Widget *, void *) { Gui_Save_State(-1); }
static void cb_load(Fl_Widget *, void *) { Gui_Load_State(-1); }
static void cb_size(Fl_Widget *, void *v) { Gui_Set_Scale((int) (intptr_t) v); Gui_Update_Menu(); }
static void cb_rate(Fl_Widget *, void *v) { Gui_Set_Sound_Rate((int) (intptr_t) v); }
static void cb_theme(Fl_Widget *, void *v) { Theme_Set_Dark(v != NULL); Gui_Update_Menu(); }
static void cb_scheme(Fl_Widget *, void *v) { Theme_Set_Scheme((const char *) v); Gui_Update_Menu(); }

static void cb_about(Fl_Widget *, void *)
{
	fl_message_title("About gens-fltk");
	fl_message("%s",
#ifdef GENS64_REV
		GENS_NAME ", build " GENS64_REV ", FLTK interface\n\n"
#endif
		"Original version (c) 1999/2002 by St\xc3\xa9phane Dallongeville\n"
		"and the Gens development team\n\n"
		"Based on Gens Re-Recording v11c (svn341)\n"
		"by Jyzero, Nitsuja, Upthorn,\n"
		"with adelikat, gocha, feos and the TASVideos community\n\n"
		"Includes features of Gens r57shell mod (c) 2011-2014 r57shell\n\n"
		"From Genesis Plus GX by Eke-Eke: YX5200 MP3 player, CFI flash save,\n"
		"ROM mappers over 6 MB, T-5740 board, Super Fighter Team boards,\n"
		"Sega CD WAV and CHD images, SVP (c) 2008 Grazvydas \"notaz\" Ignotas\n\n"
		"Paprium cartridge processor: \"Project Little Man\"\n"
		"high-level emulation from a Genesis Plus GX fork\n\n"
		"libchdr (c) Romain Tisserand (BSD), zstd (c) Meta (BSD),\n"
		"LZMA SDK by Igor Pavlov (public domain),\n"
		"zlib (c) Jean-loup Gailly and Mark Adler,\n"
		"dr_flac by David Reid (public domain), minimp3 by lieff (public domain)\n\n"
		"Interface: FLTK 1.4 (c) Bill Spitzak and others (LGPL 2 with the FLTK exceptions);\n"
		"the boxes of the dark theme are FLTK's Gleam, GTK+, Plastic and Oxy schemes\n"
		"(Oxy (c) 2011 Dmitrij K. \"kdiman\", Gleam (c) Michael Sweet, Colin Jones)");
}

static Fl_Menu_Bar *menubar;
static int window_scale = 2;

// one item: label, hotkey name (or NULL), callback, data, flags
static int item(const char *label, const char *hotkey, Fl_Callback *cb, intptr_t data, int flags = 0)
{
	return menubar->add(label, hotkey ? Hotkeys_Shortcut(hotkey) : 0, cb, (void *) data, flags);
}

// a label for Fl_Menu_::add: '/', '\\' and a leading '_' are escaped with '\\'; '&' (the underlined
// key of a label) is doubled
static void menu_label(char *dst, const char *path, const char *text)
{
	strcpy(dst, path);
	char *d = dst + strlen(dst);
	for (; *text && d < dst + 900; text++)
	{
		if (*text == '/' || *text == '\\' || *text == '_')
			*d++ = '\\';
		else if (*text == '&')
			*d++ = '&';
		*d++ = *text;
	}
	*d = 0;
}

static void build_menu(void)
{
	char label[1024];
	const int R = FL_MENU_RADIO, T = FL_MENU_TOGGLE, D = FL_MENU_DIVIDER, I = FL_MENU_INACTIVE;
	int game = Game ? 0 : I;
	menubar->clear();

	item("&File/&Open ROM...", "OpenROMKey", cb_cmd, GUI_OPEN_ROM);
	// the ROM history: the file names (as Gens.exe); archives ("file.zip|name") cannot be opened yet
	int n = 0, last = -1;
	for (int i = 0; i < MAX_RECENT_ROMS; i++)
	{
		if (!Recent_Rom[i][0])
			continue;
		const char *name = Recent_Rom[i];
		const char *base = name;
		for (const char *p = name; *p; p++)
			if (*p == '/' || *p == '\\')
				base = p + 1;
		menu_label(label, "&File/ROM &History/", base);
		last = item(label, i == 0 ? "OpenMostRecentROM" : NULL, cb_recent, i, strchr(name, '|') ? I : 0);
		n++;
	}
	if (n)
	{
		menubar->mode(last, menubar->mode(last) | D);
		item("&File/ROM &History/&Clear History", NULL, cb_cmd, GUI_CLEAR_ROM_HISTORY);
	}
	else
		item("&File/ROM &History", NULL, NULL, 0, I);
	item("&File/&Close ROM", "CloseROMKey", cb_cmd, GUI_CLOSE_ROM, game | D);
	item("&File/&Save State", "LoadCurrentKey", cb_save, 0, game);
	item("&File/&Load State", "SaveCurrentKey", cb_load, 0, game);
	item("&File/Save State &As...", "SaveAsKey", cb_cmd, GUI_SAVE_STATE_AS, game);
	item("&File/Load State &From...", "LoadFromKey", cb_cmd, GUI_LOAD_STATE_AS, game);
	for (int i = 0; i < 10; i++)
	{
		char key[16];
		sprintf(label, "&File/Change S&tate/&%d", i);
		sprintf(key, "Set%dKey", i);
		item(label, key, cb_slot, i, R | (Current_State == i ? FL_MENU_VALUE : 0) | (i == 9 ? D : 0));
	}
	item("&File/Change S&tate/&Previous", "SetPrevKey", cb_cmd, GUI_PREVIOUS_SLOT);
	item("&File/Change S&tate/&Next", "SetNextKey", cb_cmd, GUI_NEXT_SLOT, D);
	item("&File/&Quit", NULL, cb_cmd, GUI_QUIT);

	for (int i = 1; i <= 4; i++)
	{
		sprintf(label, "&Graphics/Window &Size/&%dx", i);
		item(label, NULL, cb_size, i, R | (window_scale == i ? FL_MENU_VALUE : 0));
	}

	item("&CPU/&Hard Reset", "ResetKey", cb_cmd, GUI_HARD_RESET, game);
	item("&CPU/&Pause", "PauseKey0", cb_cmd, GUI_PAUSE, game | T | (Gui_Paused() ? FL_MENU_VALUE : 0));

	item("&Sound/&Enable", NULL, cb_cmd, GUI_SOUND_ENABLE, T | (Sound_Enable ? FL_MENU_VALUE : 0) | D);
	static const int rates[] = { 11025, 22050, 44100 };
	for (int r : rates)
	{
		sprintf(label, "&Sound/&Rate/%d", r);
		item(label, NULL, cb_rate, r, R | (Sound_Rate == r ? FL_MENU_VALUE : 0));
	}
	item("&Sound/&Stereo", NULL, cb_cmd, GUI_SOUND_STEREO, T | (Sound_Stereo ? FL_MENU_VALUE : 0));
	item("&Sound/S&often Filter", NULL, cb_cmd, GUI_SOUND_SOFTEN, T | (Sound_Soften ? FL_MENU_VALUE : 0));

	// Tools > Movie (Tools_Movies of Gens.exe) and the counters over the picture
	const int M = FL_MENU_INACTIVE;
	int movie = MainMovie.Status ? 0 : M, file = MainMovie.File ? 0 : M;
	n = 0;
	last = -1;
	for (int i = 0; i < MAX_RECENT_MOVIES; i++)
	{
		if (!Recent_Movie[i][0])
			break;
		const char *base = Recent_Movie[i];
		for (const char *p = Recent_Movie[i]; *p; p++)
			if (*p == '/' || *p == '\\')
				base = p + 1;
		menu_label(label, "&Tools/&Movie/&Movie History/", base);
		last = item(label, i == 0 ? "OpenMostRecentMovie" : NULL, cb_recent_movie, i);
		n++;
	}
	if (!n)
		item("&Tools/&Movie/&Movie History", NULL, NULL, 0, I);
	menubar->mode(menubar->find_index("&Tools/&Movie/&Movie History"),
		menubar->mode(menubar->find_index("&Tools/&Movie/&Movie History")) | D);
	item("&Tools/&Movie/&Play Movie...", "PlayMovieKey", cb_cmd, GUI_PLAY_MOVIE, T | (MainMovie.Status == MOVIE_PLAYING ? FL_MENU_VALUE : 0));
	item("&Tools/&Movie/&Watch From Beginning", "WatchFromBeginningKey", cb_cmd, GUI_WATCH_FROM_BEGINNING, movie | D);
	item("&Tools/&Movie/Record &New Movie...", "RecordMovieKey", cb_cmd, GUI_RECORD_MOVIE, T | (MainMovie.Status == MOVIE_RECORDING ? FL_MENU_VALUE : 0));
	item("&Tools/&Movie/&Resume Record from Now", "Resume RecordMovieKey", cb_cmd, GUI_RESUME_RECORD, movie | D);
	item("&Tools/&Movie/Read-&Only", "ToggleReadOnlyKey", cb_cmd, GUI_TOGGLE_READ_ONLY, file | T | (MainMovie.File && MainMovie.ReadOnly ? FL_MENU_VALUE : 0));
	item("&Tools/&Movie/&Tracks/&All Players", "AllTracksKey", cb_cmd, GUI_TRACK_ALL);
	item("&Tools/&Movie/&Tracks/Player &1", "Track1Key", cb_cmd, GUI_TRACK_1, T | ((track & 1) ? FL_MENU_VALUE : 0));
	item("&Tools/&Movie/&Tracks/Player &2", "Track2Key", cb_cmd, GUI_TRACK_2, T | ((track & 2) ? FL_MENU_VALUE : 0));
	item("&Tools/&Movie/&Tracks/Player &3", "Track3Key", cb_cmd, GUI_TRACK_3,
		T | ((track & 4) ? FL_MENU_VALUE : 0) | (MainMovie.TriplePlayerHack ? 0 : M));
	menubar->mode(menubar->find_index("&Tools/&Movie/&Tracks"), FL_SUBMENU | movie | D);
	item("&Tools/&Movie/&Stop Movie", "StopMovieKey", cb_cmd, GUI_STOP_MOVIE, file);
	item("&Tools/&Frame Counter", "ShowFrameCounterKey", cb_cmd, GUI_SHOW_FRAME_COUNTER, T | (FrameCounterEnabled ? FL_MENU_VALUE : 0));
	item("&Tools/&Lag Counter", "ShowLagCounterKey", cb_cmd, GUI_SHOW_LAG_COUNTER, T | (LagCounterEnabled ? FL_MENU_VALUE : 0));
	item("&Tools/Counters in &Frames", "ToggleCounterTimeUnitKey", cb_cmd, GUI_TOGGLE_TIME_UNIT, T | (FrameCounterFrames ? FL_MENU_VALUE : 0));
	static const struct { const char *name; int pos; } places[] = { { "Top &Left", FRAME_COUNTER_TOP_LEFT },
		{ "Top &Right", FRAME_COUNTER_TOP_RIGHT }, { "&Bottom Left", FRAME_COUNTER_BOTTOM_LEFT },
		{ "Bottom R&ight", FRAME_COUNTER_BOTTOM_RIGHT } };
	for (auto &pl : places)
	{
		sprintf(label, "&Tools/Counter &Position/%s", pl.name);
		item(label, NULL, cb_counter_pos, pl.pos, R | (FrameCounterPosition == pl.pos ? FL_MENU_VALUE : 0));
	}
	item("&Tools/Show &Input", "ShowInputKey", cb_cmd, GUI_SHOW_INPUT, T | (ShowInputEnabled ? FL_MENU_VALUE : 0));
	item("&Tools/&Reset Lag Counter", "LagResetKey", cb_cmd, GUI_LAG_RESET, game);

	item("&Options/&Theme/&Light", NULL, cb_theme, 0, R | (!Theme_Dark() ? FL_MENU_VALUE : 0));
	item("&Options/&Theme/&Dark", NULL, cb_theme, 1, R | (Theme_Dark() ? FL_MENU_VALUE : 0));
	static const char *schemes[][2] = { { "Gleam", "gleam" }, { "GTK+", "gtk+" }, { "Plastic", "plastic" },
		{ "Oxy", "oxy" }, { "Classic FLTK", "none" } };
	for (auto &sc : schemes)
	{
		sprintf(label, "&Options/Interface &Style/%s", sc[0]);
		menubar->add(label, 0, cb_scheme, (void *) sc[1], R | (!strcmp(sc[1], Theme_Scheme()) ? FL_MENU_VALUE : 0));
	}

	item("&Help/&About", NULL, cb_about, 0);
}

void Gui_Update_Menu(void)
{
	if (!menubar)
		return;
	build_menu();
	menubar->redraw();
}

// ---------------------------------------------------------------------------------------------------
// the window

class Gens_Window : public Fl_Double_Window
{
public:
	Gens_Window(int W, int H, const char *L) : Fl_Double_Window(W, H, L) {}

	int handle(int e) override
	{
		// the window takes the keyboard focus itself (the keys of the controllers are read through
		// Fl::event_key, which keeps their state); the keys go on to the menu as shortcuts
		if (e == FL_FOCUS || e == FL_UNFOCUS)
			return 1;
		if (e == FL_KEYDOWN || e == FL_KEYUP)
			return Hotkeys_Handle(e);	// the rest goes on to the menu as shortcuts
		int used = Fl_Double_Window::handle(e);
		if (e == FL_SHORTCUT && !used && Fl::event_key() == FL_Escape)
			return 1;	// FLTK closes a window on Escape: here it is a key of the emulator
		return used;
	}
};

static void window_close(Fl_Widget *, void *) { Gui_Command(GUI_QUIT); }

void Gui_Create_Window(int scale)
{
	window_scale = scale;
	int W = SCREEN_W * scale, H = SCREEN_H * scale;
	main_win = new Gens_Window(W, H + MENU_H, GENS_NAME " - Idle");
	main_win->callback(window_close);
	menubar = new Fl_Menu_Bar(0, 0, W, MENU_H);
	menubar->box(FL_FLAT_BOX);
	screen = new Gens_Screen(0, MENU_H, W, H);
	main_win->resizable(screen);
	main_win->size_range(SCREEN_W / 2, SCREEN_H / 2 + MENU_H);
	main_win->end();
	Gui_Update_Menu();	// builds the menu
}

void Gui_Show_Window(int argc, char **argv)
{
	main_win->show(argc, argv);
	Theme_Init();	// after the first show: FLTK has read the system colours, the theme overrides them
	Theme_Window_Shown(main_win);
}

bool Gui_Window_Shown(void) { return main_win && main_win->shown(); }

bool Gui_Window_Active(void)
{
	Fl_Widget *f = Fl::focus();
	return main_win && main_win->shown() && f && (f == main_win || f->top_window() == main_win);
}

void Gui_Set_Scale(int scale)
{
	window_scale = Gui_Window_Scale = scale;
	main_win->size(SCREEN_W * scale, SCREEN_H * scale + MENU_H);
}

void Gui_Set_Title(const char *title)
{
	static char label[1100];
	strncpy(label, title, sizeof(label) - 1);
	main_win->label(label);
}
