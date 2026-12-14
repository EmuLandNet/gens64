// gens64: the main window of gens-fltk: the menu and the picture of the emulated system (MD_Screen32),
// messages over it, the keyboard as the controllers. Stage 1 of the interface (docs/architecture.md):
// the picture is scaled in software (nearest pixel); the OpenGL output and the filters come later.
#include <stdio.h>
#include <ctype.h>
#include <string>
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
#include "Mem_M68k.h"
#include "ym2612.h"
#include "psg.h"
#include "pcm.h"
#include "pwm.h"
#include "Cpu_Z80.h"
#include "Cd_sys.h"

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
extern unsigned int LED_Status;	// Mem_S68k.h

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
					if (Fast_Blur)	// Half_Blur32 of Gens.exe: each pixel averaged with the next one
						c = ((c & 0xFEFEFE) >> 1) + ((line[xmap[i] + 1] & 0xFEFEFE) >> 1);
					p[0] = (unsigned char) (c >> 16);
					p[1] = (unsigned char) (c >> 8);
					p[2] = (unsigned char) c;
				}
			}
			fl_draw_image(&rgb[0], dst_x, dst_y, dst_w, dst_h, 3);
		}
		if (Game && Show_LED && SegaCD_Started)
			draw_led(dst_x, dst_y, k);
		Gui_Draw_Movie_Overlay(dst_x, dst_y, dst_w, dst_h, k);
		if (info_shown)
			draw_info(dst_x, dst_y, dst_w, dst_h, k);
		else if (Game && Show_FPS)
			draw_fps(dst_x, dst_y, dst_w, dst_h, k);
		fl_pop_clip();
	}

private:
	std::vector<unsigned char> rgb;
	std::vector<int> xmap;

	// the Sega CD LEDs (Draw_SegaCD_LED): green (ready) and red (access) at the bottom left
	void draw_led(int X, int Y, double k)
	{
		int w = (int) (4 * k + 0.5), h = (int) (3 * k + 0.5);
		if (LED_Status & 2)
			fl_rectf(X + (int) (4 * k), Y + (int) (220 * k), w, h, fl_rgb_color(0, 255, 0));
		if (LED_Status & 1)
			fl_rectf(X + (int) (12 * k), Y + (int) (220 * k), w, h, fl_rgb_color(255, 0, 0));
	}

	// a text at the bottom left of the picture with an outline (Print_Text of Gens.exe with the style of
	// the General Options: colour, double size, transparency)
	void draw_styled(const char *text, int style, int X, int Y, int W, int H, double k)
	{
		static const unsigned char colors[4][3] = { { 255, 255, 255 }, { 64, 96, 255 }, { 0, 255, 0 }, { 255, 0, 0 } };
		int ci = (style >> 1) & 3;
		int size = (int) ((style & 0x10 ? 7 : 4.5) * k);
		if (size < 8)
			size = 8;
		fl_font(FL_HELVETICA_BOLD, size);
		int tx = X + (int) (6 * k), ty = Y + H - (int) (6 * k) - fl_descent();
		Fl_Color fg = fl_rgb_color(colors[ci][0], colors[ci][1], colors[ci][2]);
		Fl_Color bg = ci == 1 ? fl_rgb_color(128, 0, 0) : FL_BLACK;
		if (style & 0x8)	// transparency: the colour mixed with the picture is not possible here; lighter
		{
			fg = fl_color_average(fg, FL_BLACK, 0.6f);
			bg = fl_color_average(bg, FL_BLACK, 0.5f);
		}
		fl_color(bg);
		for (int dx = -1; dx <= 1; dx++)
			for (int dy = -1; dy <= 1; dy++)
				if (dx || dy)
					fl_draw(text, tx + dx, ty + dy);
		fl_color(fg);
		fl_draw(text, tx, ty);
	}

	// the message of Put_Info
	void draw_info(int X, int Y, int W, int H, double k)
	{
		if ((int) (info_until - Core_Time_Ms()) <= 0)
		{
			info_shown = false;
			return;
		}
		if (Show_Message)
			draw_styled(info_text, Message_Style, X, Y, W, H, k);
	}

	// the frame rate (Show_FPS): frames emulated a second, measured over half a second
	void draw_fps(int X, int Y, int W, int H, double k)
	{
		static unsigned int last_ms, last_frames;
		static char text[32] = "";
		unsigned int now = Core_Time_Ms();
		if (now - last_ms >= 500)
		{
			if (last_ms)
				snprintf(text, sizeof(text), "%.1f", (FrameCount - last_frames) * 1000.0 / (now - last_ms));
			last_ms = now;
			last_frames = FrameCount;
		}
		draw_styled(text, FPS_Style, X, Y, W, H, k);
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
static void cb_country(Fl_Widget *, void *v) { Gui_Change_Country((int) (intptr_t) v); }
static void cb_country_order(Fl_Widget *, void *v) { Gui_Change_Country_Order((int) (intptr_t) v); }
static void cb_m68k_speed(Fl_Widget *, void *v) { if (v) Gui_M68K_Speed((int) (intptr_t) v); else Gui_M68K_Speed_Custom(); }
static void cb_m68k_ram(Fl_Widget *, void *) { Gui_M68K_Ram_2MB(); }
static void cb_reset(Fl_Widget *, void *v) { Gui_Reset_CPU((int) (intptr_t) v); }
static void cb_segacd_synchro(Fl_Widget *, void *) { Gui_SegaCD_Synchro(); }
static void cb_chip(Fl_Widget *, void *v) { Gui_Sound_Chip((int) (intptr_t) v); }
static void cb_volume(Fl_Widget *, void *) { Gui_Volume_Control(); }
static void cb_sram(Fl_Widget *, void *v) { Gui_SegaCD_SRAM_Size((int) (intptr_t) v); }
static void cb_options(Fl_Widget *, void *v)
{
	switch ((int) (intptr_t) v)
	{
	case 0: Gui_Input_Options(); break;
	case 1: Gui_General_Options(); break;
	case 2: Gui_Directories(); break;
	case 3: Gui_Bios_Files(); break;
	case 4: Gui_Load_Config_As(); break;
	case 5: Gui_Save_Config_As(); break;
	}
}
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

// the name of a file of a history in the menu: without the folders; a file in an archive
// ("games/Sonic.zip|Sonic.gen") is shown by the archive's name, with the file's name after it only when it
// is not the same name ("Pack.7z > Sonic.gen"); long names are cut in the middle, the end kept
static std::string base_name(const std::string &p)
{
	size_t s = p.find_last_of("/\\");
	return s == std::string::npos ? p : p.substr(s + 1);
}

static std::string stem(const std::string &n)
{
	size_t d = n.find_last_of('.');
	std::string s = d == std::string::npos ? n : n.substr(0, d);
	for (char &c : s)
		c = (char) tolower((unsigned char) c);
	return s;
}

static std::string history_label(const char *path)
{
	const size_t MAX = 56;
	std::string p = path, text;
	size_t bar = p.find('|');
	if (bar == std::string::npos)
		text = base_name(p);
	else
	{
		std::string arc = base_name(p.substr(0, bar)), inner = base_name(p.substr(p.find_last_of('|') + 1));
		text = stem(arc) == stem(inner) ? arc : arc + " \xE2\x80\xBA " + inner;
	}
	if (text.size() > MAX)
	{
		size_t head = MAX * 2 / 3, tail = MAX - head - 1;
		while (head > 0 && (text[head] & 0xC0) == 0x80)	// not inside a character of UTF-8
			head--;
		size_t from = text.size() - tail;
		while (from < text.size() && (text[from] & 0xC0) == 0x80)
			from++;
		text = text.substr(0, head) + "\xE2\x80\xA6" + text.substr(from);
	}
	return text;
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
	// the ROM history: short names (history_label)
	int n = 0, last = -1;
	for (int i = 0; i < MAX_RECENT_ROMS; i++)
	{
		if (!Recent_Rom[i][0])
			continue;
		menu_label(label, "&File/ROM &History/", history_label(Recent_Rom[i]).c_str());
		last = item(label, i == 0 ? "OpenMostRecentROM" : NULL, cb_recent, i);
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

	// CPU (as Gens.exe, without Debug and netplay)
	static const char *countries[] = { "&Auto detect", "&Japan (NTSC)", "&USA (NTSC)", "&Europe (PAL)", "Japan (&PAL)" };
	for (int c = -1; c <= 3; c++)
	{
		sprintf(label, "&CPU/&Country/%s", countries[c + 1]);
		item(label, NULL, cb_country, c, R | (Country == c ? FL_MENU_VALUE : 0) | (c == 3 ? D : 0));
	}
	static const char *order_names[3] = { "&USA (NTSC)", "&Japan (NTSC)", "&Europe (PAL)" };
	for (int i = 0; i < 3; i++)
	{
		sprintf(label, "&CPU/&Country/&Auto detection order/%d. %s", i + 1, order_names[Country_Order[i] % 3]);
		item(label, NULL, cb_country_order, i);
	}
	bool preset = false;
	for (int k = 0; k < 7; k++)
	{
		int pc = M68K_Speed_Presets[k];
		if (pc == M68K_Speed_Setting)
			preset = true;
		sprintf(label, pc == 100 ? "&CPU/68000 &Speed/%d%% (%.2f MHz, normal)" : "&CPU/68000 &Speed/%d%% (%.2f MHz)", pc, M68K_MHz(pc));
		item(label, NULL, cb_m68k_speed, pc, R | (pc == M68K_Speed_Setting ? FL_MENU_VALUE : 0) | (k == 6 ? D : 0));
	}
	if (preset)
		strcpy(label, "&CPU/68000 &Speed/&Custom...");
	else
		sprintf(label, "&CPU/68000 &Speed/&Custom: %d%% (%.2f MHz)...", M68K_Speed_Setting, M68K_MHz(M68K_Speed_Setting));
	item(label, NULL, cb_m68k_speed, 0, R | (!preset ? FL_MENU_VALUE : 0));
	item("&CPU/68000 RAM &2 MB (debug)", NULL, cb_m68k_ram, 0, T | (Ram_2MB_Setting ? FL_MENU_VALUE : 0) | D);
	item("&CPU/&Hard Reset", "ResetKey", cb_cmd, GUI_HARD_RESET, game);
	if (SegaCD_Started)
	{
		item("&CPU/Reset &main 68000", NULL, cb_reset, GUI_RESET_68K, game);
		item("&CPU/Reset &sub 68000", NULL, cb_reset, GUI_RESET_SUB68K, game);
	}
	else if (_32X_Started)
	{
		item("&CPU/Reset &68000", NULL, cb_reset, GUI_RESET_68K, game);
		item("&CPU/Reset master SH2", NULL, cb_reset, GUI_RESET_MSH2, game);
		item("&CPU/Reset slave SH2", NULL, cb_reset, GUI_RESET_SSH2, game);
	}
	else
		item("&CPU/Reset &68000", NULL, cb_reset, GUI_RESET_68K, game);
	bool cd_menu = !Genesis_Started && !_32X_Started;
	item("&CPU/Reset &Z80", NULL, cb_reset, GUI_RESET_Z80, game | (cd_menu ? D : 0));
	if (cd_menu)
		item("&CPU/&Perfect SegaCD Synchro", NULL, cb_segacd_synchro, 0, T | (SegaCD_Accurate ? FL_MENU_VALUE : 0) | D);
	else
		menubar->mode(menubar->find_index("&CPU/Reset &Z80"), menubar->mode(menubar->find_index("&CPU/Reset &Z80")) | D);
	item("&CPU/&Pause", "PauseKey0", cb_cmd, GUI_PAUSE, game | T | (Gui_Paused() ? FL_MENU_VALUE : 0));

	item("&Sound/&Enable", NULL, cb_cmd, GUI_SOUND_ENABLE, T | (Sound_Enable ? FL_MENU_VALUE : 0) | D);
	static const int rates[] = { 11025, 22050, 44100 };
	for (int r : rates)
	{
		sprintf(label, "&Sound/&Rate/%d", r);
		item(label, NULL, cb_rate, r, R | (Sound_Rate == r ? FL_MENU_VALUE : 0));
	}
	item("&Sound/&Stereo", NULL, cb_cmd, GUI_SOUND_STEREO, T | (Sound_Stereo ? FL_MENU_VALUE : 0));
	item("&Sound/S&often Filter", NULL, cb_cmd, GUI_SOUND_SOFTEN, T | (Sound_Soften ? FL_MENU_VALUE : 0) | D);
	item("&Sound/&Volume Control...", NULL, cb_volume, 0, D);
	item("&Sound/&Z80", NULL, cb_chip, GUI_SOUND_Z80, T | ((Z80_State & 1) ? FL_MENU_VALUE : 0));
	item("&Sound/&YM2612", NULL, cb_chip, GUI_SOUND_YM2612, T | (YM2612_Enable ? FL_MENU_VALUE : 0));
	item("&Sound/&PSG", NULL, cb_chip, GUI_SOUND_PSG, T | (PSG_Enable ? FL_MENU_VALUE : 0));
	int last_chip = item("&Sound/&DAC", NULL, cb_chip, GUI_SOUND_DAC, T | (DAC_Enable ? FL_MENU_VALUE : 0));
	if (!Genesis_Started && !_32X_Started)
	{
		item("&Sound/P&CM", NULL, cb_chip, GUI_SOUND_PCM, T | (PCM_Enable ? FL_MENU_VALUE : 0));
		last_chip = item("&Sound/CDD&A", NULL, cb_chip, GUI_SOUND_CDDA, T | (CDDA_Enable ? FL_MENU_VALUE : 0));
	}
	if (!Genesis_Started && !SegaCD_Started)
		last_chip = item("&Sound/P&WM", NULL, cb_chip, GUI_SOUND_PWM, T | (PWM_Enable ? FL_MENU_VALUE : 0));
	menubar->mode(last_chip, menubar->mode(last_chip) | D);
	item("&Sound/YM2612 High &Quality", NULL, cb_chip, GUI_SOUND_YM2612_HQ, T | (YM2612_Improv ? FL_MENU_VALUE : 0));
	item("&Sound/DAC &High Quality", NULL, cb_chip, GUI_SOUND_DAC_HQ, T | (DAC_Improv ? FL_MENU_VALUE : 0));

	// Tools > Movie (Tools_Movies of Gens.exe) and the counters over the picture
	const int M = FL_MENU_INACTIVE;
	int movie = MainMovie.Status ? 0 : M, file = MainMovie.File ? 0 : M;
	n = 0;
	last = -1;
	for (int i = 0; i < MAX_RECENT_MOVIES; i++)
	{
		if (!Recent_Movie[i][0])
			break;
		menu_label(label, "&Tools/&Movie/&Movie History/", history_label(Recent_Movie[i]).c_str());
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

	// Options (Options menu of Gens.exe; Current CD Drive: gens-fltk reads no CD drive)
	item("&Options/&Input...", NULL, cb_options, 0);
	item("&Options/&General...", NULL, cb_options, 1);
	item("&Options/&Directories...", NULL, cb_options, 2);
	item("&Options/&BIOS Files...", NULL, cb_options, 3, D);
	static const char *sram[] = { "&None", "&8 KB", "&16 KB", "&32 KB", "&64 KB" };
	int sram_now = (BRAM_Ex_State & 0x100) ? BRAM_Ex_Size : -1;
	for (int i = 0; i < 5; i++)
	{
		sprintf(label, "&Options/Sega CD &SRAM Size/%s", sram[i]);
		item(label, NULL, cb_sram, i - 1, R | (sram_now == i - 1 ? FL_MENU_VALUE : 0));
	}
	menubar->mode(menubar->find_index("&Options/Sega CD &SRAM Size"), FL_SUBMENU | D);
	item("&Options/&Load Config...", NULL, cb_options, 4);
	item("&Options/Save Config &As...", NULL, cb_options, 5, D);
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

static void open_dropped(void *v)
{
	std::string *text = (std::string *) v;
	Gui_Open_Dropped(text->data(), (int) text->size());
	delete text;
}

class Gens_Window : public Fl_Double_Window
{
	bool dropping = false;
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
		// files dropped on the window (WM_DROPFILES of Gens.exe): FLTK gives them as text in FL_PASTE
		if (e == FL_DND_ENTER || e == FL_DND_DRAG || e == FL_DND_LEAVE)
			return 1;
		if (e == FL_DND_RELEASE)
		{
			dropping = true;
			return 1;
		}
		if (e == FL_PASTE && dropping)
		{
			dropping = false;
			// opened after the drop is over (a dialog of a movie must not run inside the drop)
			std::string *text = new std::string(Fl::event_text(), Fl::event_length());
			Fl::add_timeout(0.0, open_dropped, text);
			return 1;
		}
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
