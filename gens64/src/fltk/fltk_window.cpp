// gens64: the main window of gens-fltk: the menu and the picture of the emulated system (MD_Screen32),
// messages over it, the keyboard as the controllers. Stage 1 of the interface (docs/architecture.md):
// the picture is scaled in software (nearest pixel); the OpenGL output and the filters come later.
#include <stdio.h>
#include <ctype.h>
#include <string>
#include <algorithm>
#include <string.h>
#include <vector>
#include <math.h>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Widget.H>
#include <FL/fl_draw.H>
#include <FL/fl_ask.H>
#include <FL/fl_utf8.h>
#ifdef _WIN32
#include <FL/platform.H>
#include <windows.h>
#include <shellapi.h>
#include <ole2.h>
#endif

#include "fltk_gui.h"
#include "gens.h"
#include "core_state.h"
#include "vdp_io.h"
#include "vdp_rend.h"
#include "io.h"
#include "Rom.h"
#include "paprium.h"	// 27.12: CPU > Paprium: Little-Man Firmware
#include "movie.h"
#include "sound_core.h"
#include "Mem_M68k.h"
#include "ym2612.h"
#include "psg.h"
#include "pcm.h"
#include "pwm.h"
#include "Cpu_Z80.h"
#include "Cd_sys.h"
#include "core_state.h"
#include "ym_audio.h"

extern char track;	// movie.cpp: the players being recorded

extern unsigned int FrameCount;

static const int MENU_H = 25;
static const int SCREEN_W = 320, SCREEN_H = 240;	// the area of the picture at 1x (as Gens.exe)

static Fl_Double_Window *main_win;

// ---------------------------------------------------------------------------------------------------
// the menu (the items of Gens.exe come stage by stage). It is built again by Gui_Update_Menu, with the
// ROM history, the checked items and the shortcuts of the hotkeys (labels only: the hotkeys run them).

static void cb_cmd(Fl_Widget *, void *v) { Gui_Command((int) (intptr_t) v); }
static void cb_recent(Fl_Widget *, void *v) { History_Open((int) (intptr_t) v); }
static void cb_recent_movie(Fl_Widget *, void *v) { Gui_Open_Recent_Movie((int) (intptr_t) v); }
static void cb_counter_pos(Fl_Widget *, void *v) { FrameCounterPosition = (int) (intptr_t) v; Gui_Update_Menu(); Gui_Redraw_Screen(); }
static void cb_slot(Fl_Widget *, void *v) { Gui_Set_State_Slot((int) (intptr_t) v, false); }
static void cb_save(Fl_Widget *, void *) { Gui_Save_State(-1); }
static void cb_load(Fl_Widget *, void *) { Gui_Load_State(-1); }
static void cb_size(Fl_Widget *, void *v) { Gui_Set_Scale((int) (intptr_t) v); Gui_Update_Menu(); }
static void cb_fs_custom(Fl_Widget *, void *) { Gui_FS_Custom_Size(); }
static void cb_fs_size(Fl_Widget *, void *v)	// 28.12: Graphics > Full Screen Size
{
	Video_FS_Size = (int) (intptr_t) v;
	Gui_Update_Menu();
	Video_Redraw();
}
static void cb_rate(Fl_Widget *, void *v) { Gui_Set_Sound_Rate((int) (intptr_t) v); }
static void cb_sound_latency(Fl_Widget *, void *v) { Gui_Set_Sound_Latency((int) (intptr_t) v); }
static void cb_theme(Fl_Widget *, void *v) { Theme_Set_Mode((int) (intptr_t) v); Gui_Update_Menu(); }
static void cb_lang(Fl_Widget *, void *v)
{
	bool was = Lang_Russian();
	Lang_Set((int) (intptr_t) v);
	char val[8];
	snprintf(val, sizeof(val), "%d", Lang_Setting());
	Gui_Config_Set_Now("FLTK", "Language", val);
	if (Lang_Russian() != was)
		Gui_Lang_Changed();
	Gui_Update_Menu();
}
static void cb_country(Fl_Widget *, void *v) { Gui_Change_Country((int) (intptr_t) v); }
static void cb_country_order(Fl_Widget *, void *v) { Gui_Change_Country_Order((int) (intptr_t) v); }
static void cb_magic_key(Fl_Widget *, void *)
{
	// 28.12: the version register tells the region the game asks for, the console keeps its frequency (Gens.cpp)
	Magic_Key = !Magic_Key;
	Gui_Info(Magic_Key ? tr("Magic Key on") : tr("Magic Key off"), 2000, true);
	Gui_Update_Menu();
}
static void cb_m68k_speed(Fl_Widget *, void *v) { if (v) Gui_M68K_Speed((int) (intptr_t) v); else Gui_M68K_Speed_Custom(); }
static void cb_m68k_ram(Fl_Widget *, void *) { Gui_M68K_Ram_2MB(); }
static void cb_tmss(Fl_Widget *, void *)
{
	// TMSS (24.12): the BIOS at a hard reset, from the next one on (off in a movie and in netplay)
	Gens64_TMSS = !Gens64_TMSS;
	Gui_Info(Gens64_TMSS ? tr("TMSS on (at the next hard reset)") : tr("TMSS off"), 2000, true);
	Gui_Update_Menu();
}
static void cb_reset(Fl_Widget *, void *v)
{
	Gui_Reset_CPU((int) (intptr_t) v);	// 28.12: netplay's reset for all is CPU > Reset now
}
static void cb_romcd(Fl_Widget *, void *) { Gui_Open_Rom_CD(); }
static void cb_vgm(Fl_Widget *, void *) { if (Gui_Vgm_Playing()) Gui_Stop_Vgm(false); else Gui_Choose_Vgm(); }
static void cb_chip(Fl_Widget *, void *v) { Gui_Sound_Chip((int) (intptr_t) v); }
static void cb_volume(Fl_Widget *, void *) { Gui_Volume_Control(); }
static void cb_color(Fl_Widget *, void *) { Gui_Color_Adjust(); }
static void cb_frameskip(Fl_Widget *, void *v) { Gui_Set_Frame_Skip((int) (intptr_t) v); }
static void cb_latency(Fl_Widget *, void *v) { Gui_Set_Latency((int) (intptr_t) v); }
static void cb_layer(Fl_Widget *, void *v) { Gui_Layer_Toggle((int) (intptr_t) v); }
static void cb_ripping(Fl_Widget *, void *v) { Gui_Ripping_Command((int) (intptr_t) v); }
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

static void cb_about(Fl_Widget *, void *) { Gui_About(); }	// fltk_about.cpp

static Fl_Menu_Bar *menubar;
static Fl_Double_Window *top_win;	// full screen: the menu bar at the top edge (Gui_Full_Screen_Top_Edge)
static Fl_Menu_Bar *top_bar;
static int window_scale = 2;

// one item: label, hotkey name (or NULL), callback, data, flags
static int item(const char *label, const char *hotkey, Fl_Callback *cb, intptr_t data, int flags = 0)
{
	return Lang_Menu_Add(menubar, label, hotkey ? Hotkeys_Shortcut(hotkey) : 0, cb, (void *) data, flags);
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

std::string Gui_History_Label(const char *path, bool full)
{
	const size_t MAX = full ? (size_t) -1 / 2 : 56;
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
	// netplay: the settings that change the emulation greyed (the host's after "Stop game" excepted)
	const int NL = Netplay_Settings_Locked() ? I : 0;
	menubar->clear();

	item("&File/&Load Content...", "OpenROMKey", cb_cmd, GUI_OPEN_ROM);	// 24.12: ROMs and disc images (as RetroArch)
	item("&File/Load ROM + &CD...", NULL, cb_romcd, 0, Netplay_Active() ? FL_MENU_INACTIVE : 0);	// 24.12 (fltk_romcd.cpp)
	// the history (fltk_history.cpp): ROMs, images, ROM + CD pairs, short names (Gui_History_Label)
	int n = 0, last = -1;
	for (int i = 0; i < History_Count() && i < HISTORY_MENU; i++)
	{
		menu_label(label, "&File/&History/", History_Label(i).c_str());
		int pair_off = History_Get(i).kind == 'P' && Netplay_Active() ? I : 0;	// a pair: not in netplay yet
		last = item(label, i == 0 ? "OpenMostRecentROM" : NULL, cb_recent, i, pair_off);
		n++;
	}
	if (n)
	{
		menubar->mode(last, menubar->mode(last) | D);
		item("&File/&History/&Clear History", NULL, cb_cmd, GUI_CLEAR_ROM_HISTORY);
	}
	else
		item("&File/&History", NULL, NULL, 0, I);
	item("&File/&Boot Sega CD", "BootCDKey", cb_cmd, GUI_BOOT_SEGACD, NL);
	// 25.12: the tray of the Sega CD (Change_CD); the label says what it does now
	bool tray_on = Game && SegaCD_Started && !Netplay_Active();
	item(tray_on && SCD.Status_CDD == TRAY_OPEN ? "&File/Close CD &Tray..." : "&File/Open CD &Tray", "OpenCloseCDKey",
		cb_cmd, GUI_CD_TRAY, tray_on ? 0 : I);
	// 28.12: the current content opened again from the disk (as from the history)
	item("&File/Re&load Content", "ReloadContentKey", cb_cmd, GUI_RELOAD_CONTENT, Game && !Netplay_Active() ? 0 : I);
	item("&File/&Close Content", "CloseROMKey", cb_cmd, GUI_CLOSE_ROM, game | D);
	// the Backup RAM of the Sega CD (20.12): in the BIOS's menu (Boot Sega CD) the saves of any game
	int scd = (Game && SegaCD_Started) ? 0 : I;
	item("&File/Load &BRAM...", NULL, cb_cmd, GUI_LOAD_BRAM, scd);
	item("&File/Save BRAM &As...", NULL, cb_cmd, GUI_SAVE_BRAM_AS, scd | D);
	item("&File/&Netplay...", NULL, cb_cmd, GUI_NETPLAY, 0);	// fltk_netplay.cpp (Mednafen protocol)
	item("&File/&Game Genie", "GameGenieKey", cb_cmd, GUI_GAME_GENIE, D | NL);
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

	// Graphics (as Gens.exe; Render: the shaders, stage 4 part 2)
	item("&Graphics/&Full Screen", "FullscreenKey", cb_cmd, GUI_FULL_SCREEN, T | (Gui_Full_Screen() ? FL_MENU_VALUE : 0));
	item("&Graphics/&VSync", "VSyncKey", cb_cmd, GUI_VSYNC, T | (W_VSync ? FL_MENU_VALUE : 0) | (Video_Uses_OpenGL() ? 0 : I));
	item("&Graphics/&Hard GPU Sync", NULL, cb_cmd, GUI_HARD_GPU_SYNC,
		T | (Hard_GPU_Sync ? FL_MENU_VALUE : 0) | (Video_Uses_OpenGL() ? 0 : I));	// 28.12
	// 28.12: not in full screen at a size of its own (2x, 3x..., Custom): off and grey there, the setting kept
	bool fs_fixed = Gui_Full_Screen() && Video_FS_Size != 0;
	item("&Graphics/&Integer Scaling", "StretchKey", cb_cmd, GUI_INTEGER_SCALE,
		T | (Integer_Scale && !fs_fixed ? FL_MENU_VALUE : 0) | (fs_fixed ? I : 0));
	// 28.12: Graphics > Aspect Ratio (fltk_video.cpp, picture_rect)
	// the menu's order: the square ones first, the TV with its three standards (one radio group of 7)
	static const struct { const char *name; int aspect, tv; } aspects[7] = {
		{ "&Square Pixels", VIDEO_ASPECT_SQUARE, -1 },
		{ "Square Pixels, &Low-Res Stretched", VIDEO_ASPECT_LOWRES, -1 },
		{ "As on a &TV (by the Region)", VIDEO_ASPECT_TV, VIDEO_TV_AUTO },
		{ "As on a TV (&NTSC)", VIDEO_ASPECT_TV, VIDEO_TV_NTSC },
		{ "As on a TV (&PAL)", VIDEO_ASPECT_TV, VIDEO_TV_PAL },
		{ "&4:3", VIDEO_ASPECT_4_3, -1 },
		{ "S&tretched to the Window", VIDEO_ASPECT_STRETCH, -1 } };
	for (auto &a : aspects)
	{
		snprintf(label, sizeof(label), "&Graphics/&Aspect Ratio/%s", a.name);
		bool on = Video_Aspect == a.aspect && (a.tv < 0 || a.tv == Video_TV_Standard);
		item(label, NULL, cb_cmd, a.tv < 0 ? GUI_ASPECT_FIRST + a.aspect : GUI_TV_FIRST + a.tv, R | (on ? FL_MENU_VALUE : 0));
	}
	menubar->mode(Lang_Menu_Find(menubar, "&Graphics/&Aspect Ratio"), FL_SUBMENU);
	// 28.12: Graphics > Borders (fltk_video.cpp: the backdrop's colour around the picture, as Genesis Plus GX)
	static const char *borders[4] = { "&Off", "&Top and Bottom", "&Left and Right", "&All" };
	for (int i = 0; i < 4; i++)
	{
		snprintf(label, sizeof(label), "&Graphics/&Borders/%s", borders[i]);
		item(label, NULL, cb_cmd, GUI_BORDERS_FIRST + i, R | (Video_Borders == i ? FL_MENU_VALUE : 0) | (i == 3 ? D : 0));
	}
	item("&Graphics/&Borders/Always &Black", NULL, cb_cmd, GUI_BORDERS_BLACK,
		FL_MENU_TOGGLE | (Video_Borders_Black ? FL_MENU_VALUE : 0));	// 28.12
	item("&Graphics/&Borders/TV &Crop...", NULL, cb_cmd, GUI_TV_CROP, 0);	// 28.12
	menubar->mode(Lang_Menu_Find(menubar, "&Graphics/&Borders"), FL_SUBMENU | D);
	// 28.12: Graphics > Window Size: presets up to the most that fits the monitor, Full Screen Size; each with the size of
	// the picture in the screen's pixels (the system's scale included), for what is shown (border, crop, aspect)
	{
		int max_w = Window_Max_Scale(), max_fs = Full_Screen_Max_Scale();
		int win_on = window_scale < max_w ? window_scale : max_w;
		for (int i = 1; i <= max_w; i++)
		{
			int w, h;
			Window_Picture_Size(i, w, h, true);
			snprintf(label, sizeof(label), i < 10 ? "&Graphics/Window &Size/&%dx (%d\303\227%d)" : "&Graphics/Window &Size/%dx (%d\303\227%d)", i, w, h);
			item(label, NULL, cb_size, i, R | (win_on == i ? FL_MENU_VALUE : 0));
		}
		int fs_on = Video_FS_Size < 2 ? 0 : (Video_FS_Size < max_fs ? Video_FS_Size : max_fs);
		item("&Graphics/F&ull Screen Size/&Fit", NULL, cb_fs_size, 0, R | (fs_on < 2 ? FL_MENU_VALUE : 0) | (max_fs >= 2 ? D : 0));
		for (int i = 2; i <= max_fs; i++)
		{
			int w, h;
			Window_Picture_Size(i, w, h, true);
			snprintf(label, sizeof(label), i < 10 ? "&Graphics/F&ull Screen Size/&%dx (%d\303\227%d)" : "&Graphics/F&ull Screen Size/%dx (%d\303\227%d)", i, w, h);
			item(label, NULL, cb_fs_size, i, R | (fs_on == i ? FL_MENU_VALUE : 0) | (i == max_fs ? D : 0));
		}
		// 28.12: its own size (Gui_FS_Custom_Size), the height by the aspect ratio
		bool custom = Video_FS_Size < 0 && Video_FS_Custom_W > 0;
		if (custom)
		{
			double aw, ah;
			Video_Area(aw, ah);
			snprintf(label, sizeof(label), "&Graphics/F&ull Screen Size/%s (%d\303\227%d)", tr("&Custom Size..."), Video_FS_Custom_W,
				(int) (Video_FS_Custom_W * ah / aw + 0.5));
		}
		else
			snprintf(label, sizeof(label), "&Graphics/F&ull Screen Size/&Custom Size...");
		item(label, NULL, cb_fs_custom, 0, R | (custom ? FL_MENU_VALUE : 0));
	}
	item("&Graphics/S&haders...", NULL, cb_cmd, GUI_SHADERS, Video_Uses_OpenGL() ? 0 : I);
	item("&Graphics/&Color Adjust...", NULL, cb_color, 0);
	item("&Graphics/Fast &Blur", "MotionBlurKey", cb_cmd, GUI_FAST_BLUR, T | (Fast_Blur ? FL_MENU_VALUE : 0) | (Video_Uses_OpenGL() ? 0 : I));
	item("&Graphics/Sprite &Limit", NULL, cb_cmd, GUI_SPRITE_LIMIT, T | ((Sprite_Over & 1) ? FL_MENU_VALUE : 0) | D | NL);
	item("&Graphics/Frame S&kip/&Auto", "AutoFrameskipKey", cb_frameskip, -1, R | (Frame_Skip < 0 ? FL_MENU_VALUE : 0) | D);
	for (int f = 0; f <= 8; f++)
	{
		sprintf(label, "&Graphics/Frame S&kip/&%d", f);
		item(label, NULL, cb_frameskip, f, R | (Frame_Skip == f ? FL_MENU_VALUE : 0));
	}
	static const char *latency_names[5] = { "lightest\\/cheap\\/default", "best Lua GUI sync in some games",
		"responsive, recommended", "over-responsive", "heaviest\\/expensive" };	// as Gens.exe
	for (int n = 0; n <= 4; n++)
	{
		char key[16];
		sprintf(key, "LatencyComp%d", n);
		sprintf(label, "&Graphics/Latency &Compensation/&%d (%s)", n, latency_names[n]);
		item(label, key, cb_latency, n, R | (VideoLatencyCompensation == n || (n == 0 && VideoLatencyCompensation < 0) ? FL_MENU_VALUE : 0));
	}
	menubar->mode(Lang_Menu_Find(menubar, "&Graphics/Latency &Compensation"), FL_SUBMENU | D);
	item("&Graphics/Screen Shot To &File", "ScreenshotFileKey", cb_cmd, GUI_SCREENSHOT, game);
	item("&Graphics/Screen Shot To Clip&board", "ScreenshotClipboardKey", cb_cmd, GUI_SCREENSHOT_CLIPBOARD, game);
	// 28.12: the picture as shown (shaders, border, aspect ratio), "<ROM>_filtered_0000.png"
	item("&Graphics/Screen Shot with Filters To Fil&e", "ScreenshotFilteredFileKey", cb_cmd, GUI_SCREENSHOT_FILTERED, game);
	item("&Graphics/Screen Shot with Filters To Cli&pboard", "ScreenshotFilteredClipboardKey", cb_cmd,
		GUI_SCREENSHOT_FILTERED_CLIPBOARD, game | D);
	// Debug / Ripping: the switches of the renderer (the picture only); marked when one is not normal
	const char *rip = Gui_Ripping_Changed() ? "&Graphics/&Debug && Ripping \xE2\x97\x8F/" : "&Graphics/&Debug && Ripping/";
	static const char *layer_keys[] = { NULL, NULL, NULL, "ScrollAKey", NULL, NULL, NULL, "ScrollBKey", NULL, NULL, NULL,
		"SpritesKey", "SpritesOnTopKey", NULL, NULL, NULL, NULL, "LockPaletteKey" };
	static const char *layer_menu[] = { "Scroll &A/&Low", "Scroll &A/&High", "Scroll &A/&Swap Priority", "Scroll &A/&Enable",
		"Scroll &B/&Low", "Scroll &B/&High", "Scroll &B/&Swap Priority", "Scroll &B/&Enable",
		"&Sprites/&Low", "&Sprites/&High", "&Sprites/&Swap Priority", "&Sprites/&Enable", "&Sprites/Always On &Top",
		"&32X/Plane &Low", "&32X/Plane &High", "&32X/&Swap Priority", "&32X/&Enable", "Lock &Palette" };
	for (int i = 0; i < Gui_Layer_Count(); i++)
	{
		sprintf(label, "%s%s", rip, layer_menu[i]);
		int idx = item(label, layer_keys[i], cb_layer, i, T | (Gui_Layer_Value(i) ? FL_MENU_VALUE : 0));
		if (i == 12)	// Sprites Boxing after the sprites
		{
			sprintf(label, "%s&Sprites/&Boxing", rip);
			item(label, NULL, cb_ripping, GUI_SPRITE_BOXING, T | (Sprite_Boxing ? FL_MENU_VALUE : 0));
		}
		if (i == 16)	// the 32X planes: always there, as in Gens.exe
			menubar->mode(Lang_Menu_Find(menubar, (std::string(rip) + "&32X").c_str()), FL_SUBMENU | D);
		(void) idx;
	}
	sprintf(label, "%sPink &Background", rip);
	item(label, "PinkBGKey", cb_ripping, GUI_PINK_BG, T | (PinkBG ? FL_MENU_VALUE : 0) | D);
	sprintf(label, "%s&Reset All", rip);
	item(label, NULL, cb_ripping, GUI_RIPPING_RESET);

	// CPU (as Gens.exe, without Debug and netplay)
	static const char *countries[] = { "&Auto detect", "&Japan (NTSC)", "&USA (NTSC)", "&Europe (PAL)", "Japan (&PAL)" };
	for (int c = -1; c <= 3; c++)
	{
		sprintf(label, "&CPU/&Country/%s", countries[c + 1]);
		item(label, NULL, cb_country, c, R | (Country == c ? FL_MENU_VALUE : 0) | (c == 3 ? D : 0) | NL);
	}
	static const char *order_names[3] = { "&USA (NTSC)", "&Japan (NTSC)", "&Europe (PAL)" };
	for (int i = 0; i < 3; i++)
	{
		sprintf(label, "&CPU/&Country/&Auto detection order/%d. %s", i + 1, order_names[Country_Order[i] % 3]);
		item(label, NULL, cb_country_order, i, NL | (i == 2 ? D : 0));
	}
	// 28.12: as a Mega Key region converter; off by default; a movie keeps its own, netplay takes the host's
	item("&CPU/&Country/&Magic Key", NULL, cb_magic_key, 0, T | (Magic_Key ? FL_MENU_VALUE : 0) | (MainMovie.Status ? I : 0) | NL);
	bool preset = false;
	for (int k = 0; k < 7; k++)
	{
		int pc = M68K_Speed_Presets[k];
		if (pc == M68K_Speed_Setting)
			preset = true;
		sprintf(label, pc == 100 ? "&CPU/68000 &Speed/%d%% (%.2f MHz, normal)" : "&CPU/68000 &Speed/%d%% (%.2f MHz)", pc, M68K_MHz(pc));
		item(label, NULL, cb_m68k_speed, pc, R | (pc == M68K_Speed_Setting ? FL_MENU_VALUE : 0) | (k == 6 ? D : 0) | NL);
	}
	if (preset)
		strcpy(label, "&CPU/68000 &Speed/&Custom...");
	else
		sprintf(label, "&CPU/68000 &Speed/&Custom: %d%% (%.2f MHz)...", M68K_Speed_Setting, M68K_MHz(M68K_Speed_Setting));
	item(label, NULL, cb_m68k_speed, 0, R | (!preset ? FL_MENU_VALUE : 0) | NL);
	{
		FILE *bf = Genesis_Bios[0] ? fl_fopen(Genesis_Bios, "rb") : NULL;	// TMSS: the BIOS file is needed
		if (bf)
			fclose(bf);
		// inactive without the BIOS, in netplay and in a movie (it does nothing there; 24.12)
		item("&CPU/&TMSS", NULL, cb_tmss, 0, T | (Gens64_TMSS ? FL_MENU_VALUE : 0) | (bf && !Netplay_Active() && !MainMovie.Status ? 0 : I));
	}
	item("&CPU/68000 RAM &2 MB (debug)", NULL, cb_m68k_ram, 0, T | (Ram_2MB_Setting ? FL_MENU_VALUE : 0) | D | NL);
	// 28.12: Reset = the console's Reset button; Hard Reset = a power-on (the ROM as loaded); the resets of one CPU
	// below are for debugging (they close a movie; not in netplay)
	item("&CPU/&Reset", "SoftResetKey", cb_cmd, GUI_SOFT_RESET, game);
	item("&CPU/&Hard Reset", "ResetKey", cb_cmd, GUI_HARD_RESET, game);
	if (SegaCD_Started)
	{
		item("&CPU/Reset &main 68000", NULL, cb_reset, GUI_RESET_68K, game);
		item("&CPU/Reset &sub 68000", NULL, cb_reset, GUI_RESET_SUB68K, game | NL);
		if (_32X_Started)	// 24.12: Sega CD + 32X
		{
			item("&CPU/Reset master SH2", NULL, cb_reset, GUI_RESET_MSH2, game | NL);
			item("&CPU/Reset slave SH2", NULL, cb_reset, GUI_RESET_SSH2, game | NL);
		}
	}
	else if (_32X_Started)
	{
		item("&CPU/Reset &68000", NULL, cb_reset, GUI_RESET_68K, game);
		item("&CPU/Reset master SH2", NULL, cb_reset, GUI_RESET_MSH2, game | NL);
		item("&CPU/Reset slave SH2", NULL, cb_reset, GUI_RESET_SSH2, game | NL);
	}
	else
		item("&CPU/Reset &68000", NULL, cb_reset, GUI_RESET_68K, game);
	// 24.12: no Perfect SegaCD Synchro item: always on ([CPU] in gens.cfg can turn it off; on in netplay)
	item("&CPU/Reset &Z80", NULL, cb_reset, GUI_RESET_Z80, game | D | NL);
	item("&CPU/&Pause", "PauseKey0", cb_cmd, GUI_PAUSE, game | T | (Gui_Paused() ? FL_MENU_VALUE : 0) | (Netplay_Active() ? I : 0));

	item("&Sound/&Enable", NULL, cb_cmd, GUI_SOUND_ENABLE, T | (Sound_Enable ? FL_MENU_VALUE : 0) | D | NL);
	static const int rates[] = { 11025, 22050, 44100 };
	for (int r : rates)
	{
		sprintf(label, "&Sound/&Rate/%d", r);
		item(label, NULL, cb_rate, r, R | (Sound_Rate == r ? FL_MENU_VALUE : 0) | NL);
	}
	// 28.12: Sound > Latency (fltk_sound.cpp)
	static const char *latencies[3] = { "&Sound/La&tency/&1 frame (~17 ms)", "&Sound/La&tency/&2 frames (~33 ms)",
		"&Sound/La&tency/&3 frames (~50 ms)" };
	for (int n = 1; n <= 3; n++)
		item(latencies[n - 1], NULL, cb_sound_latency, n, R | (Sound_Latency == n ? FL_MENU_VALUE : 0));
	item("&Sound/&Stereo", NULL, cb_cmd, GUI_SOUND_STEREO, T | (Sound_Stereo ? FL_MENU_VALUE : 0));
	item("&Sound/&Mute", "MuteKey", cb_cmd, GUI_SOUND_MUTE, T | (Sound_Mute ? FL_MENU_VALUE : 0));	// 24.12
	item("&Sound/&Volume Control...", NULL, cb_volume, 0, D);
	item("&Sound/&Z80", NULL, cb_chip, GUI_SOUND_Z80, T | ((Z80_State & 1) ? FL_MENU_VALUE : 0) | NL);
	item("&Sound/&YM2612", NULL, cb_chip, GUI_SOUND_YM2612, T | (YM2612_Enable ? FL_MENU_VALUE : 0) | NL);
	item("&Sound/&PSG", NULL, cb_chip, GUI_SOUND_PSG, T | (PSG_Enable ? FL_MENU_VALUE : 0) | NL);
	int last_chip = item("&Sound/&DAC", NULL, cb_chip, GUI_SOUND_DAC, T | (DAC_Enable ? FL_MENU_VALUE : 0) | NL);
	if (!Genesis_Started && (!_32X_Started || SegaCD_Started))
	{
		item("&Sound/P&CM", NULL, cb_chip, GUI_SOUND_PCM, T | (PCM_Enable ? FL_MENU_VALUE : 0) | NL);
		last_chip = item("&Sound/CDD&A", NULL, cb_chip, GUI_SOUND_CDDA, T | (CDDA_Enable ? FL_MENU_VALUE : 0) | NL);
	}
	if ((!Genesis_Started && !SegaCD_Started) || _32X_Started)
		last_chip = item("&Sound/P&WM", NULL, cb_chip, GUI_SOUND_PWM, T | (PWM_Enable ? FL_MENU_VALUE : 0) | NL);
	if ((!Genesis_Started && !SegaCD_Started && !_32X_Started) || Rom_Mapper == ROM_MAPPER_PAPRIUM)	// 27.12
		last_chip = item("&Sound/D&T (Paprium)", NULL, cb_chip, GUI_SOUND_DATENMEISTER, T | (Datenmeister_Enable ? FL_MENU_VALUE : 0) | NL);
	menubar->mode(last_chip, menubar->mode(last_chip) | D);
	// 27.12: the console's analogue low-pass on all the sound heard (sound_core.c)
	int filt = item("&Sound/&Low-Pass Filter/&Off", NULL, cb_chip, GUI_SOUND_CONSOLE_FILTER, R | (!Sound_Console_Filter ? FL_MENU_VALUE : 0));
	item("&Sound/&Low-Pass Filter/&Mega Drive", NULL, cb_chip, GUI_SOUND_FILTER_MD, R | (Sound_Console_Filter == 1 ? FL_MENU_VALUE : 0));
	item("&Sound/&Low-Pass Filter/Mega Drive &2", NULL, cb_chip, GUI_SOUND_FILTER_MD2, R | (Sound_Console_Filter == 2 ? FL_MENU_VALUE : 0));
	item("&Sound/&Low-Pass Filter/M&inimal", NULL, cb_chip, GUI_SOUND_FILTER_MIN, R | (Sound_Console_Filter == 3 ? FL_MENU_VALUE : 0));	// 28.12 (MiSTer's filters)
	menubar->mode(filt - 1, menubar->mode(filt - 1) | D);	// the submenu's own entry (just before its first item): a divider under it
	// the YM2612 heard (ym_audio.h): not the emulation, free in netplay
	item("&Sound/YM2612 c&ore/&ymfm: YM2612 (Mega Drive 1)", NULL, cb_chip, GUI_SOUND_YM_YMFM, R | (YM_Audio_Core == YM_AUDIO_YMFM ? FL_MENU_VALUE : 0));
	item("&Sound/YM2612 c&ore/ymfm: YM&3438 (Mega Drive 2)", NULL, cb_chip, GUI_SOUND_YM_YMFM_3438, R | (YM_Audio_Core == YM_AUDIO_YMFM_3438 ? FL_MENU_VALUE : 0));
	item("&Sound/YM2612 c&ore/&Gens core", NULL, cb_chip, GUI_SOUND_YM_GENS, R | (YM_Audio_Core == YM_AUDIO_GENS ? FL_MENU_VALUE : 0));
	menubar->mode(Lang_Menu_Find(menubar, "&Sound/YM2612 c&ore"), FL_SUBMENU | D);
	item(WAV_Dumping ? "&Sound/Stop &WAV Dump" : "&Sound/Start &WAV Dump", "WAVKey", cb_cmd, GUI_WAV_DUMP, WAV_Dumping ? 0 : game);
	// VGM playback (24.12; GYM removed): a game open is closed; not in netplay
	item(Gui_Vgm_Playing() ? "&Sound/Stop V&GM" : "&Sound/Play V&GM...", NULL, cb_vgm, 0, Netplay_Active() ? I : 0);

	// Tools > Movie (Tools_Movies of Gens.exe) and the counters over the picture
	const int M = FL_MENU_INACTIVE;
	int movie = MainMovie.Status ? 0 : M, file = MainMovie.File ? 0 : M;
	n = 0;
	last = -1;
	for (int i = 0; i < MAX_RECENT_MOVIES; i++)
	{
		if (!Recent_Movie[i][0])
			break;
		menu_label(label, "&Tools/&Movie/&Movie History/", Gui_History_Label(Recent_Movie[i]).c_str());
		last = item(label, i == 0 ? "OpenMostRecentMovie" : NULL, cb_recent_movie, i);
		n++;
	}
	if (!n)
		item("&Tools/&Movie/&Movie History", NULL, NULL, 0, I);
	menubar->mode(Lang_Menu_Find(menubar, "&Tools/&Movie/&Movie History"),
		menubar->mode(Lang_Menu_Find(menubar, "&Tools/&Movie/&Movie History")) | D);
	item("&Tools/&Movie/&Play Movie...", "PlayMovieKey", cb_cmd, GUI_PLAY_MOVIE, T | (MainMovie.Status == MOVIE_PLAYING ? FL_MENU_VALUE : 0) | NL);
	item("&Tools/&Movie/&Watch From Beginning", "WatchFromBeginningKey", cb_cmd, GUI_WATCH_FROM_BEGINNING, movie | D | NL);
	item("&Tools/&Movie/Record &New Movie...", "RecordMovieKey", cb_cmd, GUI_RECORD_MOVIE, T | (MainMovie.Status == MOVIE_RECORDING ? FL_MENU_VALUE : 0)
		| (Netplay_Active() ? (Netplay_Playing() && Game ? 0 : I) : NL));	// 20.12: recorded in netplay too
	item("&Tools/&Movie/&Resume Record from Now", "Resume RecordMovieKey", cb_cmd, GUI_RESUME_RECORD, movie | D | NL);
	item("&Tools/&Movie/&Input Splice", "SpliceInputKey", cb_cmd, GUI_SPLICE, file | T | (SpliceFrame ? FL_MENU_VALUE : 0));
	// 27.12: without a movie too, not in netplay; 28.12: the check mark again while a seek runs (choosing it then
	// cancels the seek)
	item("&Tools/&Movie/Seek to &Frame...", "SeekToFrameKey", cb_cmd, GUI_SEEK_FRAME,
		(Game && !Netplay_Active() ? 0 : I) | T | (SeekFrame ? FL_MENU_VALUE : 0));
	item("&Tools/&Movie/Read-&Only", "ToggleReadOnlyKey", cb_cmd, GUI_TOGGLE_READ_ONLY, file | T | (MainMovie.File && MainMovie.ReadOnly ? FL_MENU_VALUE : 0));
	item("&Tools/&Movie/&Tracks/&All Players", "AllTracksKey", cb_cmd, GUI_TRACK_ALL);
	item("&Tools/&Movie/&Tracks/Player &1", "Track1Key", cb_cmd, GUI_TRACK_1, T | ((track & 1) ? FL_MENU_VALUE : 0));
	item("&Tools/&Movie/&Tracks/Player &2", "Track2Key", cb_cmd, GUI_TRACK_2, T | ((track & 2) ? FL_MENU_VALUE : 0));
	item("&Tools/&Movie/&Tracks/Player &3", "Track3Key", cb_cmd, GUI_TRACK_3,
		T | ((track & 4) ? FL_MENU_VALUE : 0) | (MainMovie.TriplePlayerHack ? 0 : M));
	menubar->mode(Lang_Menu_Find(menubar, "&Tools/&Movie/&Tracks"), FL_SUBMENU | movie | D);
	// 24.12: by the state: the recording stopped, or the playback (also after the end)
	item(MainMovie.Status == MOVIE_RECORDING ? "&Tools/&Movie/&Stop Movie Recording" : "&Tools/&Movie/&Stop Movie Playback",
		"StopMovieKey", cb_cmd, GUI_STOP_MOVIE, file);
	menubar->mode(Lang_Menu_Find(menubar, "&Tools/&Movie"), FL_SUBMENU);
	// Tools > AVI (Tools_AVI of Gens.exe): the video recording (fltk_record.cpp)
	item(Record_Active() ? "&Tools/&Video/&Stop Recording" : "&Tools/&Video/&Start Recording...", "AVIKey", cb_cmd,
		GUI_RECORD_TOGGLE, (Record_Active() ? 0 : game) | D);
	item("&Tools/&Video/Recording S&ettings...", NULL, cb_cmd, GUI_RECORD_SETTINGS, Record_Active() ? I : 0);
	menubar->mode(Lang_Menu_Find(menubar, "&Tools/&Video"), FL_SUBMENU | D);
	// Lua Scripting, Tracer tools, Slow Mode (TAS_Tools of Gens.exe)
	item("&Tools/&Lua Scripting/&New Lua Script Window...", "OpenNewLuaScriptWindow", cb_cmd, GUI_LUA_NEW);
	int last_lua = item("&Tools/&Lua Scripting/&Close All Lua Windows", "CloseLuaScriptWindows", cb_cmd, GUI_LUA_CLOSE_ALL,
		Lua_Window_Count() ? 0 : I);
	if (Lua_Window_Count())
	{
		menubar->mode(last_lua, menubar->mode(last_lua) | D);
		for (int i = 0; i < Lua_Window_Count(); i++)
		{
			menu_label(label, "&Tools/&Lua Scripting/", Lua_Window_Title(i));
			last_lua = item(label, NULL, cb_cmd, GUI_LUA_WINDOW_FIRST + i);
		}
	}
	bool lua_divider = false;
	for (int i = 0; i < MAX_RECENT_SCRIPTS; i++)
	{
		const char *path = Recent_Scripts[i];
		if (!*path || Lua_Script_Open(path))
			continue;
		// only the end of the path: the last two folders and the file
		const char *p = path + strlen(path);
		int slashes = 0;
		while (p > path && slashes < 3)
		{
			p--;
			if (*p == '/' || *p == '\\')
				slashes++;
		}
		if (slashes == 3)
			p++;
		if (!lua_divider)
		{
			menubar->mode(last_lua, menubar->mode(last_lua) | D);
			lua_divider = true;
		}
		menu_label(label, "&Tools/&Lua Scripting/", p);
		item(label, i == 0 ? "OpenMostRecentLua" : NULL, cb_cmd, GUI_LUA_RECENT_FIRST + i);
	}
	// 28.12: Tools > Debug in the place of Tracer tools: the viewers, the debuggers and the tracer
	item("&Tools/&Debug/RAM &Search", "RamSearchKey", cb_cmd, GUI_RAM_SEARCH, game);
	item("&Tools/&Debug/RAM &Watch", "RamWatchKey", cb_cmd, GUI_RAM_WATCH);
	item("&Tools/&Debug/RAM &Dump", NULL, cb_cmd, GUI_RAM_DUMP, game);
	item("&Tools/&Debug/&VDP RAM", NULL, cb_cmd, GUI_VDP_RAM, game);
	item("&Tools/&Debug/VDP S&prites", NULL, cb_cmd, GUI_VDP_SPRITES, game);
	item("&Tools/&Debug/M&68k Debug", NULL, cb_cmd, GUI_M68K_DEBUG, game);
	item("&Tools/&Debug/&Z80 Debug", NULL, cb_cmd, GUI_Z80_DEBUG, game | D);
	item("&Tools/&Debug/&Trace", "TraceKey", cb_cmd, GUI_TRACE, T | (trace_map ? FL_MENU_VALUE : 0));
	item("&Tools/&Debug/&Hook RAM", "HookKey", cb_cmd, GUI_HOOK_RAM, T | (hook_trace ? FL_MENU_VALUE : 0));
	item("&Tools/S&low Mode/Speed &Up", "SpeedUpKey", cb_cmd, GUI_SLOW_SPEED_UP, SlowDownMode ? 0 : I);
	item("&Tools/S&low Mode/Slow &Down", "SlowDownKey", cb_cmd, GUI_SLOW_SPEED_DOWN,
		((SlowDownMode == 0 || SlowDownSpeed < 31) ? 0 : I) | D);
	item("&Tools/S&low Mode/&Slow Mode Enabled", "ToggleSlowKey", cb_cmd, GUI_SLOW_MODE, T | (SlowDownMode ? FL_MENU_VALUE : 0));
	static const int slow_speeds[] = { 1, 2, 3, 4, 5, 9, 15, 31 };
	for (int s : slow_speeds)
	{
		sprintf(label, "&Tools/S&low Mode/%d%%", Tas_Slow_Percent(s));
		item(label, NULL, cb_cmd, GUI_SLOW_SPEED_FIRST + s, R | (SlowDownSpeed == s ? FL_MENU_VALUE : 0));
	}
	menubar->mode(Lang_Menu_Find(menubar, "&Tools/S&low Mode"), FL_SUBMENU | D);
	item("&Tools/FPS &Counter", "ShowFPSKey", cb_cmd, GUI_SHOW_FPS, T | (Show_FPS ? FL_MENU_VALUE : 0));	// 27.12: as Settings > FPS > Enable
	item("&Tools/&Frame Counter", "ShowFrameCounterKey", cb_cmd, GUI_SHOW_FRAME_COUNTER, T | (FrameCounterEnabled ? FL_MENU_VALUE : 0));
	item("&Tools/&Lag Counter", "ShowLagCounterKey", cb_cmd, GUI_SHOW_LAG_COUNTER, T | (LagCounterEnabled ? FL_MENU_VALUE : 0));
	item("&Tools/Counters in &Frames", "ToggleCounterTimeUnitKey", cb_cmd, GUI_TOGGLE_TIME_UNIT, T | (FrameCounterFrames ? FL_MENU_VALUE : 0));
	item("&Tools/Show &Input", "ShowInputKey", cb_cmd, GUI_SHOW_INPUT, T | (ShowInputEnabled ? FL_MENU_VALUE : 0));
	static const struct { const char *name; int pos; } places[] = { { "Top &Left", FRAME_COUNTER_TOP_LEFT },
		{ "Top &Right", FRAME_COUNTER_TOP_RIGHT }, { "&Bottom Left", FRAME_COUNTER_BOTTOM_LEFT },
		{ "Bottom R&ight", FRAME_COUNTER_BOTTOM_RIGHT } };
	for (auto &pl : places)
	{
		sprintf(label, "&Tools/Counter &Position/%s", pl.name);
		item(label, NULL, cb_counter_pos, pl.pos, R | (FrameCounterPosition == pl.pos ? FL_MENU_VALUE : 0));
	}
	item("&Tools/&Reset Lag Counter", "LagResetKey", cb_cmd, GUI_LAG_RESET, game | D);
	// 28.12: the game's save files deleted and a power-on (not in a movie or netplay; asks first)
	item("&Tools/Clear SRAM and B&RAM...", NULL, cb_cmd, GUI_CLEAR_SAVES, Game && !Netplay_Active() && !MainMovie.Status ? 0 : I);

	// Options (Options menu of Gens.exe; Current CD Drive: gens-fltk reads no CD drive)
	item("&Options/&Input...", NULL, cb_options, 0);
	item("&Options/&General...", NULL, cb_options, 1);
	item("&Options/&Directories...", NULL, cb_options, 2);
	item("&Options/&BIOS Files...", NULL, cb_options, 3, D | NL);
	static const char *sram[] = { "&None", "&8 KB", "&16 KB", "&32 KB", "&64 KB" };
	int sram_now = (BRAM_Ex_State & 0x100) ? BRAM_Ex_Size : -1;
	for (int i = 0; i < 5; i++)
	{
		sprintf(label, "&Options/Sega CD &SRAM Size/%s", sram[i]);
		item(label, NULL, cb_sram, i - 1, R | (sram_now == i - 1 ? FL_MENU_VALUE : 0) | NL);
	}
	menubar->mode(Lang_Menu_Find(menubar, "&Options/Sega CD &SRAM Size"), FL_SUBMENU | D);
	item("&Options/&Load Config...", NULL, cb_options, 4, NL);
	item("&Options/Save Config &As...", NULL, cb_options, 5, D);
	// the language: the names of the languages in their own language
	item("&Options/&Language/&System", NULL, cb_lang, LANG_SYSTEM, R | (Lang_Setting() == LANG_SYSTEM ? FL_MENU_VALUE : 0));
	std::string lang_menu = tr_path("&Options/&Language");
	menubar->add((lang_menu + "/&English").c_str(), 0, cb_lang, (void *) (intptr_t) LANG_EN,
		R | (Lang_Setting() == LANG_EN ? FL_MENU_VALUE : 0));
	menubar->add((lang_menu + "/&\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9").c_str(), 0, cb_lang,	// "Russian" in Russian
		(void *) (intptr_t) LANG_RU, R | (Lang_Setting() == LANG_RU ? FL_MENU_VALUE : 0));
	item("&Options/&Theme/&Light", NULL, cb_theme, THEME_LIGHT, R | (Theme_Mode() == THEME_LIGHT ? FL_MENU_VALUE : 0));
	item("&Options/&Theme/&Dark", NULL, cb_theme, THEME_DARK, R | (Theme_Mode() == THEME_DARK ? FL_MENU_VALUE : 0));
	item("&Options/&Theme/&System", NULL, cb_theme, THEME_SYSTEM, R | (Theme_Mode() == THEME_SYSTEM ? FL_MENU_VALUE : 0));
	static const char *schemes[][2] = { { "Gleam", "gleam" }, { "GTK+", "gtk+" }, { "Plastic", "plastic" },
		{ "Oxy", "oxy" }, { "Classic FLTK", "none" } };
	for (auto &sc : schemes)
	{
		sprintf(label, "&Options/Interface &Style/%s", sc[0]);
		Lang_Menu_Add(menubar, label, 0, cb_scheme, (void *) sc[1], R | (!strcmp(sc[1], Theme_Scheme()) ? FL_MENU_VALUE : 0));
	}

	item("&Help/&About", NULL, cb_about, 0);
}

void Gui_Debugger_Stopped(bool stopped)
{
	if (!menubar)
		return;
	if (stopped)
		menubar->deactivate();
	else
		menubar->activate();
}

static void update_menu_later(void *)
{
	Gui_Update_Menu();
}

void Gui_Update_Menu(void)
{
	if (!menubar)
		return;
	if (Fl::grab())	// a menu is open (netplay runs inside it): not under its feet
	{
		Fl::remove_timeout(update_menu_later);
		Fl::add_timeout(0.2, update_menu_later);
		return;
	}
	build_menu();
	menubar->redraw();
	if (top_bar)
	{
		top_bar->menu(menubar->menu());	// the items were made again
		top_bar->redraw();
	}
}

// ---------------------------------------------------------------------------------------------------
// the window

static void open_dropped(void *v)
{
	std::string *text = (std::string *) v;
	Gui_Open_Dropped(text->data(), (int) text->size());
	delete text;
}

static bool full_screen = false;

class Gens_Window : public Fl_Double_Window
{
	bool dropping = false;
public:
	Gens_Window(int W, int H, const char *L) : Fl_Double_Window(W, H, L) {}

	// the menu at the top (none in full screen), the picture below it
	void resize(int X, int Y, int W, int H) override
	{
		Fl_Double_Window::resize(X, Y, W, H);
		int top = full_screen ? 0 : MENU_H;
		if (menubar)
			menubar->resize(0, 0, W, MENU_H);
		Video_Layout(0, top, W, H - top);
	}

	int handle(int e) override
	{
		// the window takes the keyboard focus itself (the keys of the controllers are read through
		// Fl::event_key, which keeps their state); the keys go on to the menu as shortcuts
		if (e == FL_FOCUS || e == FL_UNFOCUS)
			return 1;
		// stopped at a debugger breakpoint (in the middle of an instruction): no commands
		if (Debugger_Stopped && (e == FL_KEYDOWN || e == FL_SHORTCUT || e == FL_DND_RELEASE || e == FL_PASTE))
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
		{
			// FLTK closes a window on Escape: here it leaves the full screen (24.12; the pause is F1 now)
			if (Gui_Full_Screen())
				Gui_Command(GUI_FULL_SCREEN);
			return 1;
		}
		return used;
	}
};

static void window_close(Fl_Widget *, void *) { Gui_Command(GUI_QUIT); }

// a tool window opened the first time: beside the main window, to its right if the screen has room,
// else to its left (as RamSearchProc / RamWatchProc of Gens.exe); a window placed there before moves
// the next one further out, or below the main window when the screen ends
void Gui_Place_Tool_Window(Fl_Window *w)
{
	static std::vector<Fl_Window *> placed;
	if (!main_win)
		return;
	int sx, sy, sw, sh;
	Fl::screen_work_area(sx, sy, sw, sh, main_win->x(), main_win->y());
	auto free_at = [&](int x, int y) -> bool {
		if (x < sx || x + w->w() > sx + sw || y < sy)
			return false;
		if (x < main_win->x() + main_win->w() && main_win->x() < x + w->w() && y < main_win->y() + main_win->h()
			&& main_win->y() < y + w->h())
			return false;
		for (Fl_Window *o : placed)
			if (o != w && o->shown() && x < o->x() + o->w() && o->x() < x + w->w() && y < o->y() + o->h() && o->y() < y + w->h())
				return false;
		return true;
	};
	int y = main_win->y();
	std::vector<std::pair<int, int>> tries;
	tries.push_back(std::make_pair(main_win->x() + main_win->w() + 12, y));
	for (Fl_Window *o : placed)
		if (o->shown())
		{
			tries.push_back(std::make_pair(o->x() + o->w() + 12, o->y()));
			tries.push_back(std::make_pair(o->x() - w->w() - 12, o->y()));
		}
	tries.push_back(std::make_pair(main_win->x() - w->w() - 12, y));
	tries.push_back(std::make_pair(main_win->x(), main_win->y() + main_win->h() + 40));
	int x = tries[0].first;
	bool found = false;
	for (auto &t : tries)
		if (free_at(t.first, t.second))
		{
			x = t.first;
			y = t.second;
			found = true;
			break;
		}
	if (!found)	// no free room: over the others, a little lower each time
	{
		x = x > sx + sw - w->w() ? sx + sw - w->w() : x;
		x = x < sx ? sx : x;
		y = main_win->y() + 40 * (int) placed.size();
	}
	if (y + w->h() > sy + sh)
		y = sy + sh - w->h() > sy ? sy + sh - w->h() : sy;
	w->position(x, y);
	if (std::find(placed.begin(), placed.end(), w) == placed.end())
		placed.push_back(w);
}

// 28.12: the size of the picture at n x (FLTK's units; pixels: in the screen's pixels, with the system's scale)
static int window_screen(void)
{
	if (main_win && main_win->shown())
		return main_win->screen_num();
	int mx, my;
	Fl::get_mouse(mx, my);
	return Fl::screen_num(mx, my);
}

void Window_Picture_Size(int n, int &w, int &h, bool pixels)
{
	double aw, ah;
	Video_Area(aw, ah);
	double s = pixels ? Fl::screen_scale(window_screen()) : 1.0;
	w = (int) ceil(aw * n * s - 1e-6);
	h = (int) ceil(ah * n * s - 1e-6);
}

// the most n x for a window on its monitor: the work area (no task bar) less the window's frame and the menu
int Window_Max_Scale(void)
{
	int sx, sy, sw, sh;
	Fl::screen_work_area(sx, sy, sw, sh, window_screen());
	int dw = 8, dh = 36;	// the frame of a window not shown yet: a guess
	if (main_win && main_win->shown() && !full_screen)
	{
		dw = main_win->decorated_w() - main_win->w();
		dh = main_win->decorated_h() - main_win->h();
	}
	int n = 1;
	for (int i = 2; i <= 16; i++)
	{
		int w, h;
		Window_Picture_Size(i, w, h, false);
		if (w + dw > sw || h + MENU_H + dh > sh)
			break;
		n = i;
	}
	return n;
}

void Full_Screen_Pixels(int &w, int &h)
{
	int sx, sy, n = window_screen();
	Fl::screen_xywh(sx, sy, w, h, n);
	float s = Fl::screen_scale(n);
	w = (int) (w * s + 0.5);
	h = (int) (h * s + 0.5);
}

// the most n x in full screen: the whole monitor
int Full_Screen_Max_Scale(void)
{
	int sx, sy, sw, sh;
	Fl::screen_xywh(sx, sy, sw, sh, window_screen());
	int n = 1;
	for (int i = 2; i <= 16; i++)
	{
		int w, h;
		Window_Picture_Size(i, w, h, false);
		if (w > sw || h > sh)
			break;
		n = i;
	}
	return n;
}

// the monitor of the window or its scale changed: the sizes in the menu again
static void screen_check(void *)
{
	static int last_screen = -1;
	static float last_scale = 0;
	if (main_win && main_win->shown())
	{
		int n = main_win->screen_num();
		float sc = Fl::screen_scale(n);
		if (n != last_screen || sc != last_scale)
		{
			bool first = last_screen < 0;
			last_screen = n;
			last_scale = sc;
			if (!first)
				Gui_Update_Menu();
		}
	}
	Fl::repeat_timeout(1.0, screen_check);
}

void Gui_Create_Window(int scale)
{
	window_scale = scale;
	Gui_Set_Icons();	// the Sonic icon of Gens.exe for every window (fltk_about.cpp)
	// 28.12: the size of the picture shown at that scale, at most what fits the monitor (gens.cfg keeps the choice)
	int fit = Window_Max_Scale();
	int W, H;
	Window_Picture_Size(scale < fit ? scale : fit, W, H, false);
	Fl::add_timeout(1.0, screen_check);
	main_win = new Gens_Window(W, H + MENU_H, "");
	Gui_Set_Title(GENS_NAME " - Idle");
	main_win->callback(window_close);
	menubar = new Fl_Menu_Bar(0, 0, W, MENU_H);
	menubar->box(FL_FLAT_BOX);
	Video_Create(main_win, 0, MENU_H, W, H);	// the picture: OpenGL or the processor (fltk_video.cpp)
	main_win->resizable(main_win);	// Gens_Window::resize places the menu and the picture
	main_win->size_range(SCREEN_W / 2, SCREEN_H / 2 + MENU_H);
	main_win->end();
	Video_Start_Intro();
	Gui_Update_Menu();	// builds the menu
}

#ifdef _WIN32
// Windows: files dropped on the window through WM_DROPFILES (as Gens.exe), not FLTK's OLE drop target,
// which took nothing on Windows 11 (COM of the thread, or an elevated program under a normal Explorer).
// FLTK registers its drop target on each window (the OpenGL picture is a window of its own): revoked,
// and the windows accept files; WM_DROPFILES let through to an elevated program too.
static void allow_drop_messages(HWND h)
{
	typedef BOOL (WINAPI *Filter_Fn)(HWND, UINT, DWORD, void *);
	static Filter_Fn filter = (Filter_Fn) (void *) GetProcAddress(GetModuleHandleA("user32.dll"), "ChangeWindowMessageFilterEx");
	if (filter)
	{
		filter(h, WM_DROPFILES, 1 /* MSGFLT_ALLOW */, NULL);
		filter(h, WM_COPYDATA, 1, NULL);
		filter(h, 0x0049 /* WM_COPYGLOBALDATA */, 1, NULL);
	}
}

static void accept_files(HWND h)
{
	RevokeDragDrop(h);
	DragAcceptFiles(h, TRUE);
	allow_drop_messages(h);
}

static BOOL CALLBACK accept_child(HWND h, LPARAM)
{
	accept_files(h);
	return TRUE;
}

static void accept_drops(void *)
{
	if (main_win && main_win->shown())
	{
		HWND h = fl_xid(main_win);
		accept_files(h);
		EnumChildWindows(h, accept_child, 0);
	}
	Fl::repeat_timeout(1.0, accept_drops);	// the OpenGL window can be made again (and registered by FLTK)
}

static int drop_files(void *event, void *)
{
	MSG *m = (MSG *) event;
	if (m->message != WM_DROPFILES)
		return 0;
	HDROP drop = (HDROP) m->wParam;
	UINT n = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
	std::string *text = new std::string;
	for (UINT i = 0; i < n; i++)
	{
		UINT len = DragQueryFileW(drop, i, NULL, 0);
		std::vector<wchar_t> w(len + 1);
		DragQueryFileW(drop, i, &w[0], len + 1);
		std::vector<char> u(len * 4 + 1);
		fl_utf8fromwc(&u[0], (unsigned) u.size(), &w[0], len);
		*text += &u[0];
		*text += "\n";
	}
	DragFinish(drop);
	if (main_win)
		main_win->show();	// to the front, as after FLTK's drop
	Fl::add_timeout(0.0, open_dropped, text);
	return 1;
}
#endif

void Gui_Show_Window(int argc, char **argv)
{
	main_win->show(argc, argv);
#ifdef _WIN32
	Fl::add_system_handler(drop_files, NULL);
	accept_drops(NULL);
#endif
	Theme_Init();	// after the first show: FLTK has read the system colours, the theme overrides them
	Theme_Window_Shown(main_win);
}

bool Gui_Window_Shown(void) { return main_win && main_win->shown(); }

Fl_Window *Gui_Main_Window(void) { return main_win; }

void Gui_Main_Window_Focus(void)
{
	if (main_win && main_win->shown())
		main_win->show();	// raises it and gives it the focus
}

bool Gui_Window_Active(void)
{
	Fl_Widget *f = Fl::focus();
	return main_win && main_win->shown() && f && (f == main_win || f->top_window() == main_win);
}

// any window of gens-fltk is active (tools, Volume Control, Shaders...): the gamepads play then
bool Gui_App_Active(void)
{
	Fl_Widget *f = Fl::focus();
	Fl_Window *w = f ? (f->as_window() ? f->as_window() : f->top_window()) : NULL;
	return main_win && main_win->shown() && w && w->shown();
}

void Gui_Set_Scale(int scale)
{
	window_scale = Gui_Window_Scale = scale;
	if (full_screen)
		Gui_Toggle_Full_Screen();
	// 28.12: the picture shown (border, crop, aspect) at that scale, at most what fits the monitor
	int fit = Window_Max_Scale(), w, h;
	Window_Picture_Size(scale < fit ? scale : fit, w, h, false);
	main_win->size(w, h + MENU_H);
}

bool Gui_Full_Screen(void) { return full_screen; }

// Full Screen (ID_GRAPHICS_SWITCH_MODE): the window over the whole monitor, without the menu (the right
// button opens it); the picture keeps its proportions
// full screen: the menu bar shows at the top of the screen when the mouse comes to its top edge (as the
// menu of Gens64's Windows version), over the picture: a window of its own (the OpenGL picture is a
// window, which a widget of the main window cannot cover), with the menu bar's items; hidden when the
// mouse goes away and no menu of it is open
static void top_menu_check(void *)
{
	if (!top_win || !top_win->shown())
		return;
	int mx, my;
	Fl::get_mouse(mx, my);
	bool close_by = mx >= top_win->x() && mx < top_win->x() + top_win->w() && my >= top_win->y() - 2 &&
		my < top_win->y() + top_win->h() + 6;
	if (!full_screen || (!close_by && !Fl::grab()))
	{
		top_win->hide();
		Gui_Menu_Pause(false);
		Gui_Pointer_Menu(false);	// the pointer hides again after 2 seconds
		return;
	}
	Fl::repeat_timeout(0.2, top_menu_check);
}

void Gui_Full_Screen_Top_Edge(void)
{
	if (!full_screen || !main_win)
		return;
	if (!top_win)
	{
		Fl_Group *cur = Fl_Group::current();
		Fl_Group::current(NULL);
		top_win = new Fl_Double_Window(0, 0, 100, MENU_H);
		top_bar = new Fl_Menu_Bar(0, 0, 100, MENU_H);
		top_win->end();
		top_win->border(0);
		top_win->set_override();	// over the full screen window, no frame, not in the taskbar
		Fl_Group::current(cur);
	}
	if (top_win->shown())
		return;
	top_bar->menu(menubar->menu());	// the same items (Gui_Update_Menu points it again)
	top_bar->box(menubar->box());
	top_bar->color(menubar->color());
	top_bar->textcolor(menubar->textcolor());
	top_win->resize(main_win->x(), main_win->y(), main_win->w(), MENU_H);
	top_bar->resize(0, 0, main_win->w(), MENU_H);
	top_win->show();
	Gui_Menu_Pause(true);	// paused while the menu is shown (user's decision 18.12)
	Gui_Pointer_Menu(true);	// 28.12: the pointer stays while the menu bar is shown (it hid in an open menu, Linux)
	Fl::remove_timeout(top_menu_check);
	Fl::add_timeout(0.2, top_menu_check);
}

// 28.12, X11: in full screen the window manager keeps the full screen window over the other windows of Gens64 (Volume
// Control, TV Crop, the tools...) when it has the focus: they went under it. Made "transient for" it while in full
// screen (as FLTK makes its modal and non-modal windows), they stay over it; back as they were after it.
#if !defined(_WIN32) && !defined(__APPLE__)
unsigned long X11_Window_Id(Fl_Window *w);	// fltk_idle.cpp (with Xlib)
void X11_Set_Transient(Fl_Window *w, Fl_Window *owner);
struct Fs_Transient { Fl_Window *w; unsigned long xid; };
static std::vector<Fs_Transient> fs_transient;

static void fs_windows_check(void *)
{
	if (!full_screen || !main_win || !main_win->shown())
		return;
	for (Fl_Window *w = Fl::first_window(); w; w = Fl::next_window(w))
	{
		if (w == main_win || w == top_win || w->parent() || w->override() || !w->shown())
			continue;
		unsigned long x = X11_Window_Id(w);
		bool known = false;
		for (const Fs_Transient &t : fs_transient)
			known |= t.w == w && t.xid == x;	// a window hidden and shown again has a new X window
		if (known || !x)
			continue;
		X11_Set_Transient(w, main_win);
		fs_transient.push_back({ w, x });
		w->show();	// over the full screen window now
	}
	Fl::repeat_timeout(0.2, fs_windows_check);
}

static void fs_windows(bool on)
{
	Fl::remove_timeout(fs_windows_check);
	if (on)
	{
		Fl::add_timeout(0.0, fs_windows_check);
		return;
	}
	for (Fl_Window *w = Fl::first_window(); w; w = Fl::next_window(w))
		for (const Fs_Transient &t : fs_transient)
			if (t.w == w && w->shown() && t.xid == X11_Window_Id(w))
				X11_Set_Transient(w, NULL);
	fs_transient.clear();
}
#else
static void fs_windows(bool) {}
#endif

void Gui_Toggle_Full_Screen(void)
{
	full_screen = !full_screen;
	fs_windows(full_screen);
	if (full_screen)
	{
		menubar->hide();
		main_win->fullscreen();
#ifdef _WIN32
		// 20.12, Windows 11: a window exactly the size of the monitor gets "fullscreen optimizations" (the
		// picture goes to the screen past DWM); every menu (a window over it) switches that off and on:
		// the screen flickers, and the first one showed the old frame. One pixel taller (below the
		// screen) is not "fullscreen" for that, and still hides the taskbar (a window smaller would not).
		if (HWND h = fl_xid(main_win))
		{
			Fl::flush();
			RECT r;
			GetWindowRect(h, &r);
			SetWindowPos(h, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top + 1,
				SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
		}
#endif
	}
	else
	{
		if (top_win)
			top_win->hide();
		Gui_Menu_Pause(false);
		Gui_Pointer_Menu(false);
		main_win->fullscreen_off();
		menubar->show();
		main_win->cursor(FL_CURSOR_DEFAULT);
	}
	main_win->resize(main_win->x(), main_win->y(), main_win->w(), main_win->h());
	Gui_Update_Menu();
	Gui_Redraw_Screen();
}

// the context menu of the window (right button; Build_Context_Menu of Gens.exe, without AVI yet)
void Gui_Context_Menu(void)
{
	std::vector<Fl_Menu_Item> m;
	auto add = [&](const char *text, int cmd, int flags = 0) {
		Fl_Menu_Item it = { tr(text), 0, NULL, (void *) (intptr_t) cmd, flags, 0, 0, 0, 0 };
		m.push_back(it);
	};
	auto divider = [&]() { if (!m.empty()) m.back().flags |= FL_MENU_DIVIDER; };
	if (!Game)
	{
		add("&Last Content", GUI_OPEN_RECENT_ROM, History_Count() ? 0 : FL_MENU_INACTIVE);
		add("&Load Content...", GUI_OPEN_ROM);
		divider();
		// 28.12: the intro effect
		add("&Intro Effect", 0, FL_SUBMENU);
		add("&None", GUI_INTRO_NONE, FL_MENU_RADIO | (Intro_Style == INTRO_NONE ? FL_MENU_VALUE : 0));
		add("&Gens Classic", GUI_INTRO_CLASSIC, FL_MENU_RADIO | (Intro_Style == INTRO_CLASSIC ? FL_MENU_VALUE : 0));
		add("&TV Effect", GUI_INTRO_TV, FL_MENU_RADIO | (Intro_Style == INTRO_TV ? FL_MENU_VALUE : 0) | FL_MENU_DIVIDER);
		add("Through the &Shaders", GUI_INTRO_SHADERS, FL_MENU_TOGGLE | (Intro_Shaders ? FL_MENU_VALUE : 0));
		m.push_back(Fl_Menu_Item { 0 });
	}
	else
	{
		if (!MainMovie.Status)
		{
			add("&Load Last Movie", GUI_OPEN_RECENT_MOVIE, Recent_Movie[0][0] ? 0 : FL_MENU_INACTIVE);
			add("&Open Movie...", GUI_PLAY_MOVIE);
			add("Record &New Movie...", GUI_RECORD_MOVIE);
			divider();
			add("&Load Content...", GUI_OPEN_ROM);
		}
		else
		{
			add("&Watch Movie From Beginning", GUI_WATCH_FROM_BEGINNING);
			add("&Resume Record from Now", GUI_RESUME_RECORD);
			add(MainMovie.Status == MOVIE_RECORDING ? "&Stop Movie Recording" : "&Stop Movie Playback", GUI_STOP_MOVIE,
				MainMovie.File ? 0 : FL_MENU_INACTIVE);
			add("Record &New Movie...", GUI_RECORD_MOVIE,
				FL_MENU_TOGGLE | (MainMovie.Status == MOVIE_RECORDING ? FL_MENU_VALUE : 0));
			divider();
			add("&Load Content...", GUI_OPEN_ROM);
			add("&Open Movie...", GUI_PLAY_MOVIE);
		}
		divider();
		add("&Load Last Lua", GUI_LUA_RECENT_FIRST, Recent_Scripts[0][0] ? 0 : FL_MENU_INACTIVE);
		add("&Open Lua...", GUI_LUA_NEW);
		divider();
		add(Paused ? "&Unpause Emulation" : "&Pause Emulation", GUI_PAUSE);
		add("&Reset", GUI_SOFT_RESET);
		add("&Hard Reset", GUI_HARD_RESET);
	}
	Fl_Menu_Item end = { 0 };
	m.push_back(end);
	Sound_Out_Clear();
	Gui_Pointer_Menu(true);
	const Fl_Menu_Item *r = m[0].popup(Fl::event_x(), Fl::event_y());
	Gui_Pointer_Menu(false);
	if (r)
		Gui_Command((int) (intptr_t) r->user_data());
}

// the menu as a popup (full screen, right button)
void Gui_Popup_Menu(void)
{
	Gui_Pointer_Menu(true);
	const Fl_Menu_Item *m = menubar->menu()->popup(Fl::event_x(), Fl::event_y());
	Gui_Pointer_Menu(false);
	if (m)
		menubar->picked(m);
}

static std::string title_raw;	// as the core gave it (" - Idle" in English)

void Gui_Set_Title(const char *title)
{
	static char label[1100];
	if (title != title_raw.c_str())
		title_raw = title;
	// " - Idle" of the core in the language of the interface
	const char *idle = " - Idle";
	size_t n = title_raw.size(), ni = strlen(idle);
	if (n >= ni && !strcmp(title_raw.c_str() + n - ni, idle))
		snprintf(label, sizeof(label), "%.*s%s", (int) (n - ni), title_raw.c_str(), tr(idle));
	else
		snprintf(label, sizeof(label), "%s", title_raw.c_str());
	main_win->label(label);
}

void Gui_Lang_Changed(void)
{
	Gui_Set_Title(title_raw.c_str());
	Gui_Info(tr("The windows opened before change the language after a restart"), 4000, true);
}
