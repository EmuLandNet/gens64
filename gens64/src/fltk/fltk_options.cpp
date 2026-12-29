// gens64: the Options menu of gens-fltk, as in Gens.exe (G_main.cpp): General Options (OptionProc),
// Input (ControllerProc, Setting_Keys and the hotkeys of G_dinput.cpp), Directories (DirectoriesProc),
// BIOS files (FilesProc, without the help files: gens-fltk has no built-in help), Load Config / Save
// Config As, the size of the SRAM cart of the Sega CD. The same keys of gens.cfg as Gens.exe.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <FL/fl_utf8.h>
#include <vector>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Round_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Int_Input.H>
#include <FL/Fl_Slider.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Multi_Browser.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/fl_ask.H>
#include <FL/fl_draw.H>

#include "fltk_gui.h"
#include "gens.h"
#include "core_state.h"
#include <FL/filename.H>
#include "core_config.h"
#include "core_host.h"
#include "io.h"
#include "paprium.h"	// 27.12: the Little-Man Firmware
#include "Rom.h"
#include "save.h"
#include "movie.h"
#include "ggenie.h"
#include "Mem_M68k.h"

// [Options] of Gens.exe shown by gens-fltk (G_main.cpp: the same defaults)
int Gens64_Checksum_Messages = 1;	// 29.12: [Options] Checksum Messages (Core_Checksum_Fixed)
int Fast_Blur = 0, Show_FPS = 0, FPS_Style = 0, Show_Message = 1, Message_Style = 0, Show_LED = 1, Auto_Pause = 0;
// the paths of the dumps and of other tools
char Dump_Dir[1024];	// also the WAV dump (fltk_record.cpp)
char VGM_Dir[1024];	// [FLTK] VGM path: Sound > Play VGM starts there (fltk_vgm.cpp; 24.12, in place of the GYM dumps)
char Lua_Dir[1024];	// [General] Lua path (the scripts: fltk_lua.cpp)
char Watch_Dir[1024];	// also RAM Watch (fltk_ram_tools.cpp)
char ScrShot_Dir[1024];	// fltk_graphics.cpp: screenshots
char Video_Dir[1024];	// fltk_record.cpp: the video recordings ([General] Video path, 20.12)
static bool paths_changed = false;	// the directories / BIOS dialogs were confirmed: their keys are written
void Options_Paths_Changed(void) { paths_changed = true; }	// Gui_Find_Bios too (20.12)
extern "C" char Cache_Dir[1024];	// 28.12: [General] Cache path (paprium_lm.c: the sound bank image)
char Data_Dir[1024];	// [FLTK] Data path: the folder of the data made with a new gens.cfg (20.12; BIOS files open there)

// a new gens.cfg (20.12): a folder for everything of Options > Directories in data (relative to the folder
// of gens.cfg beside the program, absolute in ~/.local/share/gens64), the paths written at once
// fl_make_path wants an absolute path ("data/x": it cannot make "data") and no separator at the end
static void make_dir(const char *dir)
{
	char abs[2048];
	fl_filename_absolute(abs, sizeof(abs), dir);
	std::string mk = abs;
	while (mk.size() > 1 && (mk.back() == '/' || mk.back() == '\\'))
		mk.pop_back();
	fl_make_path(mk.c_str());
}

// 28.12: the cache folder by default: "cache" in a portable data folder (Windows too), ~/.cache/gens64/ by XDG for a
// configuration in the home folder, else "cache" beside gens.cfg
static void cache_default(void)
{
#ifndef _WIN32
	const char *x = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
	if (Data_Dir[0] == '/' && x && *x == '/')
	{
		snprintf(Cache_Dir, sizeof(Cache_Dir), "%s/gens64/", x);
		return;
	}
	if (Data_Dir[0] == '/' && h && *h)
	{
		snprintf(Cache_Dir, sizeof(Cache_Dir), "%s/.cache/gens64/", h);
		return;
	}
#endif
	snprintf(Cache_Dir, sizeof(Cache_Dir), "%scache/", Data_Dir[0] ? Data_Dir : "");
}

void Options_Default_Dirs(const char *data)
{
	struct { char *dir; const char *sub; } dirs[] = {
		{ State_Dir, "states" }, { SRAM_Dir, "sram" }, { BRAM_Dir, "bram" }, { Movie_Dir, "movies" },
		{ Video_Dir, "video" }, { ScrShot_Dir, "screenshots" }, { Dump_Dir, "wav" }, { VGM_Dir, "vgm" },
		{ Patch_Dir, "patches" }, { IPS_Dir, "ips" }, { Watch_Dir, "watches" }, { Lua_Dir, "lua" },
		{ Shader_Dir, "shaders" }, { Data_Dir, "" } };
	for (auto &d : dirs)
	{
		snprintf(d.dir, 1024, "%s%s%s", data, d.sub, *d.sub ? "/" : "");
		make_dir(d.dir);
	}
	cache_default();	// 28.12 (made when first written)
	make_dir((std::string(data) + "bios").c_str());
	// the BIOS files: the folder for now (the file chooser opens there)
	char *bios[] = { Genesis_Bios, _32X_Genesis_Bios, _32X_Master_Bios, _32X_Slave_Bios, US_CD_Bios, EU_CD_Bios, JA_CD_Bios, Paprium_Firmware };
	for (char *b : bios)
		snprintf(b, 1024, "%sbios/", data);
	paths_changed = true;
}

void Options_Load_Config(void)
{
	Fast_Blur = Ini_Get_Int("Options", "Fast Blur", 0);
	Gens64_Checksum_Messages = Ini_Get_Int("Options", "Checksum Messages", 1) ? 1 : 0;
	// 25.12: the ports with nothing plugged in (io_asm.c), on request: a game seeing a second pad may take its
	// buttons instead of the first's (Corpse Killer: set port 2 to none)
	Gens64_Port_Unplugged[0] = Ini_Get_Int("Input", "P1.Connected", 1) == 0;
	Gens64_Port_Unplugged[1] = Ini_Get_Int("Input", "P2.Connected", 1) == 0;	// 25.12: port 2 a joypad by default again (netplay: a host with "none" left player 2 without input)
	Show_FPS = Ini_Get_Int("Options", "FPS", 0);
	FPS_Style = Ini_Get_Int("Options", "FPS Style", 0);
	Show_Message = Ini_Get_Int("Options", "Message", 1);
	Message_Style = Ini_Get_Int("Options", "Message Style", 0);	// gens64: not double sized by default
	Show_LED = Ini_Get_Int("Options", "LED", 1);
	Auto_Pause = Ini_Get_Int("Options", "Auto Pause", 0);
	Movie_Beside_Rom = Ini_Get_Int("Options", "Movie Beside ROM", 2);	// gens64: 0 off, 1 play, 2 read-only
	Gens64_Desync_Warnings = Ini_Get_Int("Options", "Movie Desync Warnings", 1) != 0;	// 28.12 (save.cpp)
	Gens64_State_Pads_Always = Ini_Get_Int("Options", "State Pad Types", 0) != 0;	// 27.12: 0 only with a movie, 1 always (save.cpp)
	Ini_Get_String("General", "Dump path", Rom_Dir, Dump_Dir, sizeof(Dump_Dir));
	Ini_Get_String("General", "Screen Shot path", Rom_Dir, ScrShot_Dir, sizeof(ScrShot_Dir));
	Ini_Get_String("General", "Video path", ScrShot_Dir, Video_Dir, sizeof(Video_Dir));	// gens64: as the screenshots by default
	Ini_Get_String("General", "Patch path", Rom_Dir, Patch_Dir, sizeof(Patch_Dir));
	Ini_Get_String("General", "IPS Patch path", Rom_Dir, IPS_Dir, sizeof(IPS_Dir));
	Ini_Get_String("General", "Watch path", Rom_Dir, Watch_Dir, sizeof(Watch_Dir));
	Ini_Get_String("General", "Lua path", Rom_Dir, Lua_Dir, sizeof(Lua_Dir));
	Ini_Get_String("FLTK", "Data path", "", Data_Dir, sizeof(Data_Dir));
	// [FLTK] VGM path (24.12): none yet — "vgm" in the data folder (made now), else the ROM folder
	Ini_Get_String("FLTK", "VGM path", "", VGM_Dir, sizeof(VGM_Dir));
	if (!VGM_Dir[0])
	{
		if (Data_Dir[0])
		{
			snprintf(VGM_Dir, sizeof(VGM_Dir), "%svgm/", Data_Dir);
			make_dir(VGM_Dir);
		}
		else
			snprintf(VGM_Dir, sizeof(VGM_Dir), "%s", Rom_Dir);
	}
	// 28.12: [General] Cache path (core_config.cpp read it): none yet - "cache" in a portable data folder (Windows
	// too), ~/.cache/gens64/ by XDG for a configuration in the home folder, else "cache" beside gens.cfg
	bool cache_new = !Cache_Dir[0];
	if (cache_new)
		cache_default();
	char *dirs[] = { Dump_Dir, VGM_Dir, ScrShot_Dir, Video_Dir, Patch_Dir, IPS_Dir, Watch_Dir, Lua_Dir, Cache_Dir };
	for (char *p : dirs)
		Gui_Unix_Path(p, true);
	paths_changed = cache_new;	// a new default is written
}

void Options_Save_Config(void (*set)(const char *section, const char *key, const char *value))
{
	char v[32];
#define SET_INT(s, k, x) (snprintf(v, sizeof(v), "%d", (int) (x)), set(s, k, v))
	SET_INT("Options", "Fast Blur", Fast_Blur);
	SET_INT("Options", "FPS", Show_FPS);
	SET_INT("Options", "FPS Style", FPS_Style);
	SET_INT("Options", "Message", Show_Message);
	SET_INT("Options", "Message Style", Message_Style);
	SET_INT("Options", "LED", Show_LED);
	SET_INT("Options", "Auto Pause", Auto_Pause);
	SET_INT("Options", "Movie Beside ROM", Movie_Beside_Rom);
	SET_INT("Options", "State Pad Types", Gens64_State_Pads_Always);
	SET_INT("Options", "Movie Desync Warnings", Gens64_Desync_Warnings);
	SET_INT("Options", "Auto Fix Checksum", Auto_Fix_CS);
	SET_INT("Options", "Checksum Messages", Gens64_Checksum_Messages);
	SET_INT("Options", "AutoBackupEnabled", AutoBackupEnabled);
	SET_INT("Options", "Disable Blue Screen", Disable_Blue_Screen);
	SET_INT("Options", "Ram Cart Size", (BRAM_Ex_State & 0x100) ? BRAM_Ex_Size : -1);
	SET_INT("General", "Movie Default Read Only", Def_Read_Only);
	SET_INT("General", "Movie Close At End", AutoCloseMovie);
	SET_INT("General", "Movie Close On Reset", AutoCloseMovieReset);
	SET_INT("General", "Movie Based State Names", UseMovieStates);
	SET_INT("General", "Frame Advance Delay Factor", Frame_Advance_Delay);

	// [Input]: the joypads (Save_Config of win32_config.cpp)
	SET_INT("Input", "P1.Type", Controller_1_Type);
	SET_INT("Input", "P1B.Type", Controller_1B_Type);
	SET_INT("Input", "P1C.Type", Controller_1C_Type);
	SET_INT("Input", "P1D.Type", Controller_1D_Type);
	SET_INT("Input", "P2.Type", Controller_2_Type);
	SET_INT("Input", "P2B.Type", Controller_2B_Type);
	SET_INT("Input", "P2C.Type", Controller_2C_Type);
	SET_INT("Input", "P2D.Type", Controller_2D_Type);
	SET_INT("Input", "P1.Connected", !Gens64_Port_Unplugged[0]);
	SET_INT("Input", "P2.Connected", !Gens64_Port_Unplugged[1]);
	for (int p = 0; p < 8; p++)
		for (int b = 0; b < 12; b++)
		{
			char key[16];
			snprintf(key, sizeof(key), "%s.%s", Pad_Cfg_Names[p], Pad_Button_Names[b]);
			SET_INT("Input", key, Keys_Def[p].key[b]);
		}
	SET_INT("Input", "LeftRightEnabled", LeftRightEnabled);
	SET_INT("Input", "Allow Background Input", BackgroundInput ? 1 : 0);
#undef SET_INT

	if (paths_changed)
	{
		set("General", "Save path", State_Dir);
		set("General", "SRAM path", SRAM_Dir);
		set("General", "BRAM path", BRAM_Dir);
		set("General", "Dump path", Dump_Dir);
		set("FLTK", "VGM path", VGM_Dir);	// 24.12 (Dump GYM path: Gens.exe's, not written)
		set("General", "Screen Shot path", ScrShot_Dir);
		set("General", "Video path", Video_Dir);
		set("General", "Patch path", Patch_Dir);
		set("General", "IPS Patch path", IPS_Dir);
		set("General", "Movie path", Movie_Dir);
		set("General", "Watch path", Watch_Dir);
		set("General", "Lua path", Lua_Dir);
		set("FLTK", "Data path", Data_Dir);
		set("General", "Cache path", Cache_Dir);	// 28.12
		set("General", "Genesis Bios", Genesis_Bios);
		set("General", "USA CD Bios", US_CD_Bios);
		set("General", "EUROPE CD Bios", EU_CD_Bios);
		set("General", "JAPAN CD Bios", JA_CD_Bios);
		set("General", "32X 68000 Bios", _32X_Genesis_Bios);
		set("General", "32X Master SH2 Bios", _32X_Master_Bios);
		set("General", "32X Slave SH2 Bios", _32X_Slave_Bios);
		set("General", "Paprium Firmware", Paprium_Firmware);	// 27.12
	}
}

// ---------------------------------------------------------------------------------------------------
// helpers

static int run_dialog(Fl_Window *w)	// modal until hidden
{
	w->set_modal();
	w->show();
	Theme_Window_Shown(w);
	while (w->shown())
		Fl::wait();
	return 0;
}

static Fl_Group *frame(int x, int y, int w, int h, const char *label)
{
	Fl_Group *g = new Fl_Group(x, y, w, h, label);
	g->box(FL_ENGRAVED_FRAME);
	g->align(FL_ALIGN_TOP_LEFT | FL_ALIGN_INSIDE);
	g->labelsize(13);
	return g;
}

struct Dialog_Result
{
	Fl_Window *win;
	bool ok;
};
static void cb_ok(Fl_Widget *, void *v) { ((Dialog_Result *) v)->ok = true; ((Dialog_Result *) v)->win->hide(); }
static void cb_cancel(Fl_Widget *, void *v) { ((Dialog_Result *) v)->ok = false; ((Dialog_Result *) v)->win->hide(); }

static void ok_cancel(Dialog_Result &r, int W, int H)
{
	Fl_Return_Button *ok = new Fl_Return_Button(W - 190, H - 40, 85, 28, "OK");
	ok->callback(cb_ok, &r);
	Fl_Button *cancel = new Fl_Button(W - 95, H - 40, 85, 28, tr("Cancel"));
	cancel->callback(cb_cancel, &r);
	r.win->callback(cb_cancel, &r);
}

static Fl_Check_Button *check(int x, int y, int w, const char *label, int value)
{
	Fl_Check_Button *b = new Fl_Check_Button(x, y, w, 22, label);
	b->value(value ? 1 : 0);
	return b;
}

// ---------------------------------------------------------------------------------------------------
// General Options (OptionProc)

static Fl_Slider *color_slider(int x, int y, int value)
{
	Fl_Slider *s = new Fl_Slider(x, y, 150, 18);
	s->type(FL_HOR_NICE_SLIDER);
	s->bounds(0, 3);
	s->step(1);
	s->value(value);
	static const Fl_Color c[4] = { FL_WHITE, fl_rgb_color(0, 0, 255), fl_rgb_color(0, 255, 0), fl_rgb_color(255, 0, 0) };
	for (int i = 0; i < 4; i++)
	{
		Fl_Box *b = new Fl_Box(x + 4 + i * 38, y + 22, 22, 18);
		b->box(FL_FLAT_BOX);
		b->color(c[i]);
	}
	return s;
}

void Gui_General_Options(void)
{
	const int W = 540, H = 700;	// room for the Russian texts
	Dialog_Result r;
	r.win = new Fl_Double_Window(W, H, tr("General Options"));

	frame(10, 10, W - 20, 70, tr("System"));
	// 29.12: the checksum's messages and Auto Fix Checksum (Fast Blur: in the Graphics menu only)
	Fl_Check_Button *cs_msg = check(20, 30, 260, tr("Checksum messages"), Gens64_Checksum_Messages);
	Fl_Check_Button *fix_cs = check(20, 52, 260, tr("Auto Fix Checksum"), Auto_Fix_CS);
	if (Netplay_Settings_Locked())
		fix_cs->deactivate();	// changes the ROM: not in netplay
	Fl_Check_Button *auto_pause = check(290, 30, 230, tr("Pause in background"), Auto_Pause);
	Fl_Check_Button *led = check(290, 52, 230, tr("Show Sega-CD LED"), Show_LED);
	Fl_Group::current()->end();

	frame(10, 88, W - 20, 90, "FPS");
	Fl_Check_Button *fps = check(20, 108, 200, tr("Enable"), Show_FPS);
	Fl_Check_Button *fps_x2 = check(290, 108, 230, tr("Double Sized"), FPS_Style & 0x10);
	Fl_Slider *fps_color = color_slider(290, 130, (FPS_Style >> 1) & 3);
	Fl_Group::current()->end();

	frame(10, 186, W - 20, 90, tr("Message"));
	Fl_Check_Button *msg = check(20, 206, 200, tr("Enable"), Show_Message);
	Fl_Check_Button *msg_x2 = check(290, 206, 230, tr("Double Sized"), Message_Style & 0x10);
	Fl_Slider *msg_color = color_slider(290, 228, (Message_Style >> 1) & 3);
	Fl_Group::current()->end();

	frame(10, 284, W - 20, 94, tr("Misc"));
	Fl_Check_Button *blue = check(20, 304, 400, tr("Disable Pause Blue Screen Effect"), Disable_Blue_Screen);
	// the intro effect when no game runs (28.12: a choice): none, Gens' own (Intro Style 2, OpenGL), a TV's white noise (4)
	Fl_Choice *intro = new Fl_Choice(130, 328, 150, 22, tr("Intro effect:"));
	intro->add(tr("None|Gens Classic|TV Effect"));
	intro->value(Intro_Style == INTRO_CLASSIC ? 1 : (Intro_Style == INTRO_TV ? 2 : 0));
	Fl_Choice *intro_color = new Fl_Choice(370, 328, 150, 22, tr("Colour:"));
	intro_color->add(tr("Coloured|Blue|Green|Cyan|Red|Magenta|Yellow|White"));	// Effect_Color: 1-7 = the mask B, G, R
	intro_color->value(Effect_Color >= 0 && Effect_Color <= 7 ? Effect_Color : 0);
	Fl_Check_Button *intro_shaders = check(20, 352, 500, tr("Intro effect through the shaders"), Intro_Shaders);
	Fl_Group::current()->end();

	frame(10, 386, W - 20, 256, tr("Movie"));
	Fl_Check_Button *fc = check(20, 406, 210, tr("Show frame counter"), FrameCounterEnabled);
	Fl_Check_Button *fc_frames = check(240, 406, 110, tr("in frames"), FrameCounterFrames);
	Fl_Check_Button *lc = check(20, 428, 210, tr("Show lag frame counter"), LagCounterEnabled);
	Fl_Check_Button *lc_frames = check(240, 428, 110, tr("in frames"), LagCounterFrames);
	Fl_Check_Button *input = check(20, 450, 190, tr("Show Input"), ShowInputEnabled);
	Fl_Check_Button *backup = check(20, 472, 190, tr("Automatic backup"), AutoBackupEnabled);
	// 28.12: the movie's desync warnings (save.cpp; "Do not show again" in the window turns them off)
	Fl_Check_Button *desync = check(240, 472, 280, tr("Desync warnings"), Gens64_Desync_Warnings);
	Fl_Check_Button *ro = check(20, 494, 190, tr("Default Read Only"), Def_Read_Only);
	Fl_Check_Button *close = check(20, 516, 210, tr("Close the movie at its end"), AutoCloseMovie);
	Fl_Check_Button *close_reset = check(240, 516, 210, tr("Close the movie on reset"), AutoCloseMovieReset);
	Fl_Check_Button *bind = check(20, 538, 250, tr("Bind QuickSave to Movie"), UseMovieStates);
	// a movie beside the ROM (fltk_main.cpp, autoplay_movie)
	Fl_Choice *beside = new Fl_Choice(300, 564, 220, 22, tr("Movie beside the ROM:"));
	beside->add(tr("Don't play|Play|Play read-only"));
	beside->value(Movie_Beside_Rom >= 0 && Movie_Beside_Rom <= 2 ? Movie_Beside_Rom : 2);
	// the pad types of ports 1 and 2 kept in a savestate (save.cpp; netplay keeps the host's in any case)
	Fl_Choice *state_pads = new Fl_Choice(20, 612, 500, 22, tr("Controllers from a savestate:"));
	state_pads->align(FL_ALIGN_TOP_LEFT);	// the Russian text is long: above the choice
	state_pads->add(tr("Only when recording or playing|Always"));
	state_pads->value(Gens64_State_Pads_Always ? 1 : 0);
	state_pads->tooltip(tr("A savestate keeps the types of the pads on ports 1 and 2 (3 or 6 buttons, Team Player,\n"
		"4 Way Play). Gens Re-Recording always took them from the savestate."));
	Fl_Int_Input *delay = new Fl_Int_Input(470, 494, 50, 22, tr("Frame Advance Delay:"));
	char text[16];
	snprintf(text, sizeof(text), "%d", Frame_Advance_Delay);
	delay->value(text);
	Fl_Box *pos_label = new Fl_Box(360, 406, 90, 22, tr("Position:"));
	pos_label->align(FL_ALIGN_RIGHT | FL_ALIGN_INSIDE);
	Fl_Group *pos = new Fl_Group(456, 406, 64, 64);
	pos->box(FL_DOWN_FRAME);
	static const int places[4] = { FRAME_COUNTER_TOP_LEFT, FRAME_COUNTER_TOP_RIGHT, FRAME_COUNTER_BOTTOM_LEFT, FRAME_COUNTER_BOTTOM_RIGHT };
	Fl_Round_Button *pb[4];
	for (int i = 0; i < 4; i++)
	{
		pb[i] = new Fl_Round_Button(458 + (i & 1) * 40, 408 + (i >> 1) * 40, 20, 20);
		pb[i]->type(FL_RADIO_BUTTON);
		pb[i]->value(FrameCounterPosition == places[i]);
	}
	pos->end();
	Fl_Group::current()->end();

	ok_cancel(r, W, H);
	r.win->end();
	r.ok = false;
	run_dialog(r.win);
	if (r.ok)
	{
		Auto_Fix_CS = fix_cs->value();
		Auto_Pause = auto_pause->value();
		Gens64_Checksum_Messages = cs_msg->value();
		Show_LED = led->value();
		Show_FPS = fps->value();
		FPS_Style = (fps_x2->value() ? 0x10 : 0) | (FPS_Style & 0x8) | (((int) fps_color->value() << 1) & 6);
		Show_Message = msg->value();
		Message_Style = (msg_x2->value() ? 0x10 : 0) | (Message_Style & 0x8) | (((int) msg_color->value() << 1) & 6);
		Disable_Blue_Screen = blue->value();
		Intro_Style = intro->value() == 1 ? INTRO_CLASSIC : (intro->value() == 2 ? INTRO_TV : INTRO_NONE);
		Intro_Shaders = intro_shaders->value();
		Effect_Color = intro_color->value();
		Video_Start_Intro();
		FrameCounterEnabled = fc->value();
		FrameCounterFrames = fc_frames->value();
		LagCounterEnabled = lc->value();
		LagCounterFrames = lc_frames->value();
		ShowInputEnabled = input->value();
		AutoBackupEnabled = backup->value();
		Gens64_Desync_Warnings = desync->value() != 0;
		Def_Read_Only = ro->value() != 0;
		AutoCloseMovie = close->value() != 0;
		AutoCloseMovieReset = close_reset->value() != 0;
		UseMovieStates = bind->value() != 0;
		Movie_Beside_Rom = beside->value();
		Gens64_State_Pads_Always = state_pads->value() == 1;
		int d = atoi(delay->value());
		Frame_Advance_Delay = d > 0 ? d : 1;
		for (int i = 0; i < 4; i++)
			if (pb[i]->value())
				FrameCounterPosition = places[i];
		Gui_Update_Menu();
		Gui_Redraw_Screen();
	}
	delete r.win;
}

// ---------------------------------------------------------------------------------------------------
// waiting for a key or a joypad control (Setting_Keys, ModifyHotkeyFromListbox)

class Capture_Window : public Fl_Double_Window
{
public:
	int code = 0, mod = 0, vk = 0;	// the result: a code of Keys_Def, or for a hotkey "di,mod,vk"
	bool done = false, cancelled = false, hotkey;

	Capture_Window(const char *what, bool hk) : Fl_Double_Window(360, 110, tr("Set key")), hotkey(hk)
	{
		Fl_Box *b = new Fl_Box(10, 10, 340, 60);
		b->copy_label(what);
		b->align(FL_ALIGN_WRAP | FL_ALIGN_CENTER | FL_ALIGN_INSIDE);
		Fl_Box *n = new Fl_Box(10, 74, 340, 26, tr("Press a key or a gamepad button. Escape: cancel"));
		n->labelsize(12);
		end();
		set_modal();
	}

	int pending_modifier = 0;	// a hotkey: a modifier pressed alone so far (it is the key if released alone)

	static bool is_modifier(int key)
	{
		return key == FL_Shift_L || key == FL_Shift_R || key == FL_Control_L || key == FL_Control_R
			|| key == FL_Alt_L || key == FL_Alt_R;
	}

	void finish() { done = true; hide(); }

	int handle(int e) override
	{
		if (e == FL_KEYDOWN || e == FL_SHORTCUT)
		{
			int key = Fl::event_key();
			if (key == FL_Escape)
			{
				cancelled = done = true;
				hide();
				return 1;
			}
			if (!hotkey)
			{
				code = Input_Fl_To_Dik(key);
				if (code)
					finish();
				return 1;	// a key unknown to Gens.exe: wait for another
			}
			if (is_modifier(key))
			{
				if (!pending_modifier)
					pending_modifier = key;
				return 1;
			}
			int mods = Fl::event_state();
			mod = ((mods & FL_ALT) ? 1 : 0) | ((mods & FL_CTRL) ? 2 : 0) | ((mods & FL_SHIFT) ? 4 : 0);
			vk = Hotkeys_Fl_To_Vk(key);
			code = vk ? 0 : Input_Fl_To_Dik(key);
			if (vk || code)
				finish();
			return 1;
		}
		if (e == FL_KEYUP)
		{
			if (hotkey && pending_modifier && Fl::event_key() == pending_modifier)
			{
				// a modifier alone: Gens.exe keeps it as a DirectInput code
				code = Input_Fl_To_Dik(pending_modifier);
				mod = vk = 0;
				finish();
			}
			return 1;
		}
		return Fl_Double_Window::handle(e);
	}
};

static void capture_poll(void *v)
{
	Capture_Window *w = (Capture_Window *) v;
	if (w->done)
		return;
	int pad = Input_Pad_Pressed_New();
	if (pad)
	{
		w->code = pad;
		if (w->hotkey)
		{
			int mods = Fl::event_state();
			w->mod = ((mods & FL_ALT) ? 1 : 0) | ((mods & FL_CTRL) ? 2 : 0) | ((mods & FL_SHIFT) ? 4 : 0);
			w->vk = 0;
		}
		w->done = true;
		w->hide();
		return;
	}
	Fl::repeat_timeout(0.02, capture_poll, v);
}

// true: a key was pressed (code / mod / vk set)
static bool capture(const char *what, bool hotkey, int &code, int &mod, int &vk)
{
	Capture_Window *w = new Capture_Window(what, hotkey);
	Input_Pad_Reset_New();	// the controls held now do not count
	w->show();
	Theme_Window_Shown(w);
	Fl::add_timeout(0.02, capture_poll, w);
	while (w->shown())
		Fl::wait();
	Fl::remove_timeout(capture_poll, w);
	bool ok = w->done && !w->cancelled;
	code = w->code;
	mod = w->mod;
	vk = w->vk;
	delete w;
	return ok;
}

// ---------------------------------------------------------------------------------------------------
// the keys of a joypad (IDD_SETJOYKEYS_3 / _6)

struct Keys_Dialog
{
	Pad_Def keys;
	Fl_Box *names[12];
	int pad;
};

static void keys_refresh(Keys_Dialog *d)
{
	for (int b = 0; b < 12; b++)
		if (d->names[b])
			d->names[b]->copy_label(Input_Key_Name(d->keys.key[b]));
}

struct Key_Button { Keys_Dialog *d; int b; };

static void cb_set_key(Fl_Widget *, void *v)
{
	Key_Button *k = (Key_Button *) v;
	char what[96];
	snprintf(what, sizeof(what), "Player %s: %s", Pad_Cfg_Names[k->d->pad] + 1, Pad_Button_Names[k->b]);
	int code, mod, vk;
	if (capture(what, false, code, mod, vk))
	{
		k->d->keys.key[k->b] = code;
		keys_refresh(k->d);
	}
}

// "Clear" as a cross drawn with lines (20.12: not every font has the sign)
class Clear_Button : public Fl_Button
{
public:
	Clear_Button(int x, int y, int w, int h) : Fl_Button(x, y, w, h) {}
	void draw() override
	{
		Fl_Button::draw();
		int c = h() < w() ? h() : w(), r = c / 4;
		int cx = x() + w() / 2, cy = y() + h() / 2;
		fl_color(active_r() ? labelcolor() : fl_inactive(labelcolor()));
		fl_line_style(FL_SOLID, 2);
		fl_line(cx - r, cy - r, cx + r, cy + r);
		fl_line(cx - r, cy + r, cx + r, cy - r);
		fl_line_style(0);
	}
};

static void cb_clear_key(Fl_Widget *, void *v)
{
	Key_Button *k = (Key_Button *) v;
	k->d->keys.key[k->b] = 0;
	keys_refresh(k->d);
}

static const int key_order[12] = { PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_START, PAD_A, PAD_B, PAD_C,
	PAD_MODE, PAD_X, PAD_Y, PAD_Z };

struct Keys_All { Keys_Dialog *d; int count; };

static void cb_set_all(Fl_Widget *, void *v)
{
	Keys_All *a = (Keys_All *) v;
	for (int i = 0; i < a->count; i++)
	{
		int b = key_order[i];
		char what[96];
		snprintf(what, sizeof(what), "Player %s: %s", Pad_Cfg_Names[a->d->pad] + 1, Pad_Button_Names[b]);
		int code, mod, vk;
		if (!capture(what, false, code, mod, vk))
			break;
		a->d->keys.key[b] = code;
		keys_refresh(a->d);
		Fl::check();
	}
}

static void cb_default_keys(Fl_Widget *, void *v)
{
	Keys_Dialog *d = (Keys_Dialog *) v;
	Input_Default_Keys(d->pad, d->keys);
	keys_refresh(d);
}

static void redefine_keys(int pad, bool six)
{
	int count = six ? 12 : 8;
	const int W = 420, H = 70 + count * 28 + 50;
	Dialog_Result r;
	char title[64];
	snprintf(title, sizeof(title), tr("Player %s keys"), Pad_Cfg_Names[pad] + 1);
	r.win = new Fl_Double_Window(W, H);
	r.win->copy_label(title);
	Keys_Dialog d;
	d.pad = pad;
	d.keys = Keys_Def[pad];
	memset(d.names, 0, sizeof(d.names));
	Key_Button kb[12];
	for (int i = 0; i < count; i++)
	{
		int b = key_order[i];
		int y = 10 + i * 28;
		Fl_Box *l = new Fl_Box(10, y, 70, 24, Pad_Button_Names[b]);
		l->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
		d.names[b] = new Fl_Box(80, y, 170, 24);
		d.names[b]->box(FL_DOWN_BOX);
		d.names[b]->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
		kb[i].d = &d;
		kb[i].b = b;
		Fl_Button *set = new Fl_Button(258, y, 116, 24, tr("Set..."));
		set->callback(cb_set_key, &kb[i]);
		Fl_Button *clr = new Clear_Button(380, y, 30, 24);
		clr->tooltip(tr("Clear"));
		clr->callback(cb_clear_key, &kb[i]);
	}
	keys_refresh(&d);
	Keys_All all = { &d, count };
	int y = 16 + count * 28;
	(new Fl_Button(10, y, 120, 26, tr("Set All...")))->callback(cb_set_all, &all);
	(new Fl_Button(140, y, 120, 26, tr("Default")))->callback(cb_default_keys, &d);
	char pads[64];
	snprintf(pads, sizeof(pads), tr("Gamepads connected: %d"), Input_Pad_Count());
	Fl_Box *np = new Fl_Box(10, H - 40, 200, 28);
	np->copy_label(pads);
	np->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	ok_cancel(r, W, H);
	r.win->end();
	r.ok = false;
	run_dialog(r.win);
	if (r.ok)
		Keys_Def[pad] = d.keys;
	delete r.win;
}

// ---------------------------------------------------------------------------------------------------
// Input (ControllerProc)

struct Input_Dialog
{
	Fl_Choice *port[2], *type[8];
	Fl_Button *keys[8];
	Fl_Multi_Browser *list;
	Fl_Button *reassign, *revert, *def, *disable;
	std::vector<int> start;	// the hotkeys when the dialog opened (Revert): di, mod, vk
};

static const int ui_pad[8] = { 0, 2, 3, 4, 1, 5, 6, 7 };	// the rows: P1, P1B..D, P2, P2B..D -> Keys_Def

static void input_refresh_ports(Input_Dialog *d)
{
	int port1 = d->port[0]->value();	// 0 pad, 1 4 way play, 2 teamplayer, 3 not connected
	bool team1 = port1 == 1 || port1 == 2, port2_free = port1 != 1;
	bool team2 = port2_free && d->port[1]->value() == 1;	// port 2: 0 pad, 1 teamplayer, 2 not connected
	bool none2 = d->port[1]->value() == 2;
	for (int i = 0; i < 8; i++)
	{
		bool on;
		if (i == 0)
			on = port1 != 3;
		else if (i == 4)
			on = port2_free && !none2;
		else if (i < 4)
			on = team1;
		else
			on = team2;
		if (on) { d->type[i]->activate(); d->keys[i]->activate(); }
		else { d->type[i]->deactivate(); d->keys[i]->deactivate(); }
	}
	if (port2_free) d->port[1]->activate(); else d->port[1]->deactivate();
	if (Netplay_Settings_Locked())	// the pads change the emulation: not in netplay (the keys may)
	{
		d->port[0]->deactivate();
		d->port[1]->deactivate();
		for (int i = 0; i < 8; i++)
			d->type[i]->deactivate();
	}
}

static void cb_port(Fl_Widget *, void *v) { input_refresh_ports((Input_Dialog *) v); }

struct Pad_Button { Input_Dialog *d; int row; };
static void cb_keys(Fl_Widget *, void *v)
{
	Pad_Button *p = (Pad_Button *) v;
	redefine_keys(ui_pad[p->row], p->d->type[p->row]->value() == 1);
}

static void list_fill(Input_Dialog *d)
{
	int top = d->list->topline();
	std::vector<bool> sel(Hotkeys_Count());
	for (int i = 0; i < Hotkeys_Count(); i++)
		sel[i] = d->list->size() > i && d->list->selected(i + 1);
	d->list->clear();
	for (int i = 0; i < Hotkeys_Count(); i++)
	{
		int di, mod, vk;
		Hotkeys_Get(i, di, mod, vk);
		std::string line = std::string(Hotkeys_Name(i)) + "\t" + Hotkeys_Text(di, mod, vk);
		d->list->add(line.c_str());
		if (sel[i])
			d->list->select(i + 1);
	}
	d->list->topline(top);
}

static void list_buttons(Input_Dialog *d)
{
	int n = 0;
	for (int i = 1; i <= d->list->size(); i++)
		n += d->list->selected(i);
	if (n == 1) d->reassign->activate(); else d->reassign->deactivate();
	if (n >= 1) { d->revert->activate(); d->def->activate(); d->disable->activate(); }
	else { d->revert->deactivate(); d->def->deactivate(); d->disable->deactivate(); }
}

static void cb_list(Fl_Widget *, void *v)
{
	Input_Dialog *d = (Input_Dialog *) v;
	list_buttons(d);
	if (Fl::event_clicks() && d->reassign->active())	// a double click: reassign
	{
		Fl::event_clicks(0);
		d->reassign->do_callback();
	}
}

static void cb_reassign(Fl_Widget *, void *v)
{
	Input_Dialog *d = (Input_Dialog *) v;
	for (int i = 1; i <= d->list->size(); i++)
		if (d->list->selected(i))
		{
			int di, mod, vk;
			if (capture(Hotkeys_Name(i - 1), true, di, mod, vk))
				Hotkeys_Set(i - 1, di, mod, vk);
			break;
		}
	list_fill(d);
}

static void modify_selected(Input_Dialog *d, int how)	// 0 revert, 1 default, 2 disable
{
	for (int i = 1; i <= d->list->size(); i++)
		if (d->list->selected(i))
		{
			int di = 0, mod = 0, vk = 0;
			if (how == 0)
				di = d->start[3 * (i - 1)], mod = d->start[3 * (i - 1) + 1], vk = d->start[3 * (i - 1) + 2];
			else if (how == 1)
				Hotkeys_Get_Default(i - 1, di, mod, vk);
			Hotkeys_Set(i - 1, di, mod, vk);
		}
	list_fill(d);
}
static void cb_revert(Fl_Widget *, void *v) { modify_selected((Input_Dialog *) v, 0); }
static void cb_default(Fl_Widget *, void *v) { modify_selected((Input_Dialog *) v, 1); }
static void cb_disable(Fl_Widget *, void *v) { modify_selected((Input_Dialog *) v, 2); }

void Gui_Input_Options(void)
{
	const int W = 820, H = 560;	// the list of the hotkeys: room for the Russian names
	Dialog_Result r;
	r.win = new Fl_Double_Window(W, H, tr("Input Settings"));
	Input_Dialog d;
	Pad_Button pb[8];
	Pad_Def keys_before[8];
	memcpy(keys_before, Keys_Def, sizeof(keys_before));
	unsigned int *types[8] = { &Controller_1_Type, &Controller_1B_Type, &Controller_1C_Type, &Controller_1D_Type,
		&Controller_2_Type, &Controller_2B_Type, &Controller_2C_Type, &Controller_2D_Type };
	static const char *rows[8] = { "Player 1", "Player 1-B", "Player 1-C", "Player 1-D", "Player 2", "Player 2-B",
		"Player 2-C", "Player 2-D" };
	for (int port = 0; port < 2; port++)
	{
		int y0 = 10 + port * 190;
		frame(10, y0, 300, 180, port ? tr("Port 2") : tr("Port 1"));
		d.port[port] = new Fl_Choice(160, y0 + 22, 140, 24, tr("Controller connected:"));	// 25.12: wider
		d.port[port]->add("joypad");	// the emulated device: not translated (as 4 way play, teamplayer)
		if (port == 0)
			d.port[port]->add(tr("4 way play"));	// before the teamplayer (port 1: pad, 4 way play, teamplayer)
		d.port[port]->add(tr("teamplayer"));
		d.port[port]->add(tr("none"));	// 25.12: nothing plugged in (io_asm.c)
		d.port[port]->callback(cb_port, &d);
		for (int j = 0; j < 4; j++)
		{
			int i = port * 4 + j, y = y0 + 56 + j * 30;
			d.type[i] = new Fl_Choice(100, y, 100, 24, tr(rows[i]));
			d.type[i]->add(tr("3 buttons"));
			d.type[i]->add(tr("6 buttons"));
			d.type[i]->value((*types[i] & 1) ? 1 : 0);
			pb[i].d = &d;
			pb[i].row = i;
			d.keys[i] = new Fl_Button(206, y, 94, 24, tr("Redefine Keys"));
			d.keys[i]->labelsize(12);
			d.keys[i]->callback(cb_keys, &pb[i]);
		}
		Fl_Group::current()->end();
	}
	d.port[0]->value(Gens64_Port_Unplugged[0] ? 3 : (Controller_1_Type & 0x30) == 0x30 ? 1 : (Controller_1_Type & 0x10) ? 2 : 0);
	d.port[1]->value(Gens64_Port_Unplugged[1] ? 2 : (Controller_2_Type & 0x10) ? 1 : 0);

	frame(10, 390, 300, 104, tr("Options"));
	Fl_Check_Button *bg = check(20, 406, 280, tr("Allow Background Input (gamepads)"), BackgroundInput);
	Fl_Check_Button *lr = check(20, 428, 280, tr("Allow L+R/U+D"), LeftRightEnabled);
	Fl_Check_Button *sl = check(20, 450, 280, tr("Frame Advance skips lag frames"), frameadvSkipLag);
	char pads[64];
	snprintf(pads, sizeof(pads), tr("Gamepads connected: %d"), Input_Pad_Count());
	Fl_Box *np = new Fl_Box(20, 470, 280, 22);
	np->copy_label(pads);
	np->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	Fl_Group::current()->end();

	frame(320, 10, W - 330, 484, tr("Hotkeys"));
	d.list = new Fl_Multi_Browser(330, 32, W - 350, 418);
	static int widths[] = { 300, 0 };
	d.list->column_widths(widths);
	d.list->column_char('\t');
	d.list->callback(cb_list, &d);
	d.list->when(FL_WHEN_CHANGED | FL_WHEN_NOT_CHANGED);
	int bw = (W - 350 - 18) / 4;
	d.reassign = new Fl_Button(330, 456, bw, 28, tr("Reassign..."));
	d.revert = new Fl_Button(330 + (bw + 6), 456, bw, 28, tr("Revert"));
	d.def = new Fl_Button(330 + 2 * (bw + 6), 456, bw, 28, tr("Use Default"));
	d.disable = new Fl_Button(330 + 3 * (bw + 6), 456, bw, 28, tr("Disable"));
	d.reassign->labelsize(12);	// the Russian texts fit
	d.revert->labelsize(12);
	d.def->labelsize(12);
	d.disable->labelsize(12);
	d.reassign->callback(cb_reassign, &d);
	d.revert->callback(cb_revert, &d);
	d.def->callback(cb_default, &d);
	d.disable->callback(cb_disable, &d);
	Fl_Group::current()->end();
	for (int i = 0; i < Hotkeys_Count(); i++)
	{
		int di, mod, vk;
		Hotkeys_Get(i, di, mod, vk);
		d.start.push_back(di);
		d.start.push_back(mod);
		d.start.push_back(vk);
	}
	list_fill(&d);
	list_buttons(&d);
	input_refresh_ports(&d);

	ok_cancel(r, W, H);
	r.win->end();
	r.ok = false;
	run_dialog(r.win);
	if (r.ok)
	{
		switch (d.port[0]->value())
		{
		case 1: Controller_1_Type = 0x30; break;	// 4 way play
		case 2: Controller_1_Type = 0x10; break;	// teamplayer
		default: Controller_1_Type = 0; break;
		}
		Gens64_Port_Unplugged[0] = d.port[0]->value() == 3;
		Gens64_Port_Unplugged[1] = d.port[1]->value() == 2 && (Controller_1_Type & 0x30) != 0x30;
		Controller_1_Type |= d.type[0]->value() & 1;
		Controller_1B_Type = d.type[1]->value() & 1;
		Controller_1C_Type = d.type[2]->value() & 1;
		Controller_1D_Type = d.type[3]->value() & 1;
		Controller_2_Type = d.port[1]->value() == 1 ? 0x10 : 0;
		if ((Controller_1_Type & 0x30) == 0x30)
			Controller_2_Type = 0;	// the 4 way play takes port 2
		Controller_2_Type |= d.type[4]->value() & 1;
		Controller_2B_Type = d.type[5]->value() & 1;
		Controller_2C_Type = d.type[6]->value() & 1;
		Controller_2D_Type = d.type[7]->value() & 1;
		LeftRightEnabled = lr->value();
		BackgroundInput = bg->value();
		frameadvSkipLag = sl->value() != 0;
		Make_IO_Table();
	}
	else
	{
		memcpy(Keys_Def, keys_before, sizeof(keys_before));
		for (int i = 0; i < Hotkeys_Count(); i++)
			Hotkeys_Set(i, d.start[3 * i], d.start[3 * i + 1], d.start[3 * i + 2]);
	}
	Gui_Update_Menu();	// the shortcuts shown in the menu
	delete r.win;
}

// ---------------------------------------------------------------------------------------------------
// Directories and BIOS files

struct Path_Row { Fl_Input *in; bool dir; const char *title; };

static void cb_change_path(Fl_Widget *, void *v)
{
	Path_Row *p = (Path_Row *) v;
	Fl_Native_File_Chooser fc;
	fc.title(p->title);
	fc.type(p->dir ? Fl_Native_File_Chooser::BROWSE_DIRECTORY : Fl_Native_File_Chooser::BROWSE_FILE);
	if (!p->dir)
		fc.filter(tr_filter("BIOS files\t*.{bin,md,gen,smd,rom}\nAll files\t*").c_str());
	// the chooser gets an absolute folder (20.12: a relative one opened the current folder, KDE took
	// "data/bios" for http://data/); the relative paths of gens.cfg are from its folder (Gens_Path)
	auto absolute = [](std::string v) {
		bool abs = !v.empty() && (v[0] == '/' || v[0] == '\\' || (v.size() > 1 && v[1] == ':'));
		if (!abs)
			v = std::string(Gens_Path) + (v.compare(0, 2, "./") == 0 ? v.substr(2) : v);
		while (v.size() > 1 && (v.back() == '/' || v.back() == '\\'))
			v.pop_back();
		return v;
	};
	std::string cur = p->in->value();
	if (cur.empty() && !p->dir && Data_Dir[0])
		cur = std::string(Data_Dir) + "bios/";	// a new configuration: its bios folder
	if (!cur.empty())
	{
		std::string a = absolute(cur);
		bool folder = p->dir || cur.back() == '/' || cur.back() == '\\' || fl_filename_isdir(a.c_str());
		size_t s = a.find_last_of("/\\");
		std::string d = folder ? a : s != std::string::npos ? a.substr(0, s) : std::string();
		if (!d.empty() && fl_filename_isdir(d.c_str()))
			fc.directory(d.c_str());
	}
	if (fc.show() != 0)
		return;
	std::string chosen = fc.filename();
	// inside the folder of gens.cfg: kept relative (a portable folder moves whole)
	size_t gl = strlen(Gens_Path);
	if (gl > 1 && chosen.size() > gl && chosen.compare(0, gl, Gens_Path) == 0)
		chosen = chosen.substr(gl);
	if (p->dir && !chosen.empty() && chosen.back() != '/' && chosen.back() != '\\')
		chosen += PATH_SEP;
	p->in->value(chosen.c_str());
}

static bool path_dialog(const char *title, const char *const *labels, char **values, int n, bool dir,
	const char *const *groups = NULL, const int *group_start = NULL, int ngroups = 0)
{
	const int W = 600, row = 32, LW = 170;	// LW: the names (room for the Russian ones)
	int H = 20 + n * row + ngroups * 30 + 60;
	Dialog_Result r;
	r.win = new Fl_Double_Window(W, H);
	r.win->copy_label(title);
	std::vector<Path_Row> rows(n);
	int y = 10, g = 0;
	for (int i = 0; i < n; i++)
	{
		if (g < ngroups && group_start[g] == i)
		{
			Fl_Box *gb = new Fl_Box(10, y, W - 20, 24);
			gb->copy_label(tr(groups[g]));
			gb->labelfont(FL_HELVETICA_BOLD);
			gb->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
			y += 30;
			g++;
		}
		Fl_Box *l = new Fl_Box(10, y, LW, 26, tr(labels[i]));
		l->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
		rows[i].in = new Fl_Input(10 + LW, y, W - LW - 110, 26);
		rows[i].in->value(values[i]);
		rows[i].dir = dir;
		rows[i].title = tr(labels[i]);
		(new Fl_Button(W - 92, y, 82, 26, tr("Change")))->callback(cb_change_path, &rows[i]);
		y += row;
	}
	ok_cancel(r, W, H);
	r.win->end();
	r.ok = false;
	run_dialog(r.win);
	if (r.ok)
	{
		for (int i = 0; i < n; i++)
		{
			std::string v = rows[i].in->value();
			if (dir && !v.empty() && v.back() != '/' && v.back() != '\\')
				v += PATH_SEP;
			strncpy(values[i], v.c_str(), 1023);
			values[i][1023] = 0;
		}
		paths_changed = true;
	}
	delete r.win;
	return r.ok;
}

void Gui_Directories(void)
{
	static const char *labels[] = { "SAVE STATE", "SRAM BACKUP", "BRAM BACKUP", "WAV DUMP", "VGM", "SCREEN SHOT",
		"VIDEO", "PAT PATCH", "IPS PATCH", "MOVIE", "WATCHES", "LUA SCRIPT", "SHADERS", "CACHE" };
	// SHADERS: [FLTK] Shaders path, shown as the folder used ("shaders" beside the program when empty)
	static char shaders[1024];
	snprintf(shaders, sizeof(shaders), "%s", Shader_Dir[0] ? Shader_Dir : Shader_Folder().c_str());
	char *values[] = { State_Dir, SRAM_Dir, BRAM_Dir, Dump_Dir, VGM_Dir, ScrShot_Dir, Video_Dir, Patch_Dir, IPS_Dir,
		Movie_Dir, Watch_Dir, Lua_Dir, shaders, Cache_Dir };	// 28.12: CACHE (made when first written)
	if (path_dialog(tr("Directories Configuration"), labels, values, 14, true))
	{
		// as written (a relative path stays relative); empty or the built-in folder: none of the user's
		Shader_Dir[0] = 0;
		if (shaders[0] && Shader_Folder() != shaders)
			snprintf(Shader_Dir, sizeof(Shader_Dir), "%s", shaders);
	}
}

void Gui_Bios_Files(void)
{
	static const char *labels[] = { "TMSS", "M68000", "Master SH2", "Slave SH2", "USA", "Europe", "Japan", "Little-Man Firmware" };
	char *values[] = { Genesis_Bios, _32X_Genesis_Bios, _32X_Master_Bios, _32X_Slave_Bios, US_CD_Bios, EU_CD_Bios, JA_CD_Bios, Paprium_Firmware };
	static const char *groups[] = { "Mega Drive / Genesis", "32X BIOS files", "SEGA CD BIOS files", "Paprium" };
	static const int starts[] = { 0, 1, 4, 7 };
	if (path_dialog(tr("BIOS files configuration"), labels, values, 8, false, groups, starts, 4))
	{
		Gui_Find_Bios();	// a folder given: the files in it (20.12)
		// 28.12: Init_Genesis_Bios (Gens.exe's BIOS intro) put the BIOS over a running game's ROM and reset the
		// CPUs; with a game the new files are taken at the next power-on
		if (!Game)
			Init_Genesis_Bios();
	}
}

// ---------------------------------------------------------------------------------------------------
// Load Config / Save Config As (Load_As_Config / Save_As_Config of win32_config.cpp)

void Gui_Load_Config_As(void)
{
	Fl_Native_File_Chooser fc;
	fc.title(tr("Load Config"));
	fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
	fc.filter(tr_filter("Config files\t*.cfg\nAll files\t*").c_str());
	fc.directory(Gens_Path);
	if (fc.show() != 0)
		return;
	if (Gui_Load_Config(fc.filename()))
	{
		std::string text = tr_fmt("config loaded from %s", fc.filename());
		Core_Info(text.c_str());
	}
	else
		Core_Info("config not loaded");
}

void Gui_Save_Config_As(void)
{
	Fl_Native_File_Chooser fc;
	fc.title(tr("Save Config As"));
	fc.type(Fl_Native_File_Chooser::BROWSE_SAVE_FILE);
	fc.options(Fl_Native_File_Chooser::SAVEAS_CONFIRM | Fl_Native_File_Chooser::USE_FILTER_EXT);
	fc.filter(tr_filter("Config files\t*.cfg\nAll files\t*").c_str());
	fc.directory(Gens_Path);
	if (fc.show() != 0)
		return;
	std::string name = fc.filename();
	if (name.find('.', name.find_last_of("/\\") == std::string::npos ? 0 : name.find_last_of("/\\")) == std::string::npos)
		name += ".cfg";
	// the whole configuration: gens.cfg as it is (the keys of the emulation, of Gens.exe), then ours
	if (Gui_Copy_Config_To(name.c_str()))
	{
		std::string text = tr_fmt("config saved in %s", name.c_str());
		Core_Info(text.c_str());
	}
	else
		fl_alert(tr("Cannot write %s"), name.c_str());
}

// ---------------------------------------------------------------------------------------------------
// Sega CD SRAM Size (Change_SegaCD_SRAM_Size)

void Gui_SegaCD_SRAM_Size(int num)
{
	if (num == ((BRAM_Ex_State & 0x100) ? BRAM_Ex_Size : -1))
		return;
	Save_BRAM();
	if (num == -1)
	{
		BRAM_Ex_State &= 1;
		Core_Info("SegaCD SRAM cart removed");
	}
	else
	{
		char text[64];
		BRAM_Ex_State |= 0x100;
		BRAM_Ex_Size = num;
		snprintf(text, sizeof(text), tr("SegaCD SRAM cart plugged (%d Kb)"), 8 << num);
		Core_Info(text);
	}
	Load_BRAM();
	Gui_Update_Menu();
}
