// gens64: what gens-fltk gives the emulation core through core_host.h (docs/architecture.md): messages,
// questions and the window title; the picture; the keyboard; the sound output (fltk_sound.cpp). The tools
// of Gens.exe (Lua, RAM search, dumps, tracer) are not here yet.
// Threads and time, files without archives and the missing CD drive: src/hostlib.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#include <FL/Fl.H>
#include <FL/fl_ask.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/fl_draw.H>

#include "fltk_gui.h"
#include "core_host.h"
#include "hashlog.h"
#include "sound_core.h"
#include "gens.h"
#include "core_state.h"
#include "vdp_rend.h"
#include "Rom.h"
#include "save.h"
#include "Mem_M68k.h"
#include "ym2612.h"
#include "psg.h"
#include "pcm.h"
#include "pwm.h"
#include "paprium.h"	// Datenmeister_Enable
#include "Cd_sys.h"
#include "luascript.h"
#include "host_archives.h"


// ---- messages and questions ----

// -batch: the text goes to stderr and to the hash log, the default answer is taken (Gens64_MessageBox of
// win32_host.cpp), so a test run never waits for a dialog
static bool batch_message(const char *caption, const char *text)
{
	if (!Gens64_Batch())
		return false;
	fprintf(stderr, "[batch] %s: %s\n", caption ? caption : "", text ? text : "");
	char note[300];
	snprintf(note, sizeof(note), "dialog: %s", caption ? caption : "");
	HashLog_Note(note);
	return true;
}

extern "C" void Core_Message(const char *caption, const char *text)
{
	if (batch_message(caption, text))
		return;
	fl_message_title(caption ? tr(caption) : "Gens");
	fl_alert("%s", text ? tr(text) : "");
}

extern "C" int Core_Ask(const char *caption, const char *text, int def_yes)
{
	if (batch_message(caption, text))
		return def_yes != 0;
	fl_message_title(caption ? tr(caption) : "Gens");
	// fl_choice: the second button is the default (Enter), the first one is Escape
	if (def_yes)
		return fl_choice("%s", tr("No"), tr("Yes"), NULL, tr(text)) == 1;
	return fl_choice("%s", tr("Yes"), tr("No"), NULL, tr(text)) == 0;
}

extern "C" void Core_Info(const char *text) { Gui_Info(text, 4000, true); }
extern "C" void Core_Info_For(const char *text, int ms) { Gui_Info(text, 4000, true); }	// as Put_Info: 4 s
extern "C" void Core_Info_Later(const char *text, int ms) { Gui_Info(text, ms, false); }

// as MESSAGE_L: the text goes through Str_Tmp; no language file yet (language.dat): the default text
extern "C" void Core_Info_L(const char *key, const char *def)
{
	extern char Str_Tmp[1024];
	strncpy(Str_Tmp, tr(def), 1023);
	Str_Tmp[1023] = 0;
	Gui_Info(Str_Tmp, 4000, true);
}

// 28.12: a wrong checksum, fixed by Auto Fix Checksum or only said (29.12; shown with the game's first frames);
// Options > General > Checksum messages ([Options] Checksum Messages)
extern "C" void Core_Checksum_Fixed(unsigned int from, unsigned int to, int fixed)
{
	extern int Gens64_Checksum_Messages;
	if (!Gens64_Checksum_Messages)
		return;
	char t[256];
	if (fixed)
		snprintf(t, sizeof(t), tr("ROM checksum fixed (%04X -> %04X)"), from, to);
	else
		snprintf(t, sizeof(t), "%s", tr("Wrong ROM checksum"));	// 29.12: without the numbers
	Gui_Info(t, 4000, false);
}

// 28.12: a movie's desync warning (save.cpp): translated part by part, the same window on every system, with
// "Do not show again" ([Options] Movie Desync Warnings; Options > General > Desync warnings turns them on again)
extern "C" void Core_Movie_Warning(const char *title, const char *head, const char *reason, int a, int b)
{
	// the table keys texts with their line breaks as spaces (tools/l10n/gen_lang.py)
	auto trn = [](const char *en) -> std::string {
		std::string k(en);
		for (char &c : k)
			if (c == '\n')
				c = ' ';
		const char *t = tr(k.c_str());
		return t == k.c_str() || !strcmp(t, k.c_str()) ? std::string(en) : std::string(t);
	};
	char r[400];
	snprintf(r, sizeof(r), trn(reason).c_str(), a, b);
	std::string text = trn(head) + "\n\n" + r;
	if (batch_message(title, text.c_str()))
		return;
	Core_Sound_Clear();
	const int tw = 460;
	int w = tw, h = 0;
	fl_font(FL_HELVETICA, FL_NORMAL_SIZE);
	fl_measure(text.c_str(), w, h, 0);
	if (w < tw)
		w = tw;
	Fl_Double_Window win(w + 30, h + 90, tr(title));
	Fl_Box *msg = new Fl_Box(15, 15, w, h);
	msg->copy_label(text.c_str());
	msg->align(FL_ALIGN_LEFT | FL_ALIGN_TOP | FL_ALIGN_INSIDE | FL_ALIGN_WRAP);
	Fl_Check_Button *never = new Fl_Check_Button(15, h + 30, w - 120, 22, tr("Do not show again"));
	Fl_Return_Button *close = new Fl_Return_Button(w + 15 - 100, h + 52, 100, 28, tr("Close"));
	close->callback([](Fl_Widget *b, void *) { b->window()->hide(); });
	win.end();
	win.set_modal();
	win.show();
	Theme_Window_Shown(&win);
	while (win.shown())
		Fl::wait();
	if (never->value())
	{
		Gens64_Desync_Warnings = 0;
		Gui_Info(tr("Desync warnings off (Options > General)"), 3000, true);
	}
}

extern "C" void Core_Set_Title(const char *title) { Gui_Set_Title(title); }
extern "C" void Core_Menu_Changed(void) { Gui_Update_Menu(); }
extern "C" void Core_Show_Screen(void) { Gui_Redraw_Screen(); }

// Pause_Screen of Gens.exe (G_ddraw.cpp), the 32-bit part: the picture in gray and blue while paused
extern "C" void Core_Pause_Screen(void)
{
	if (Disable_Blue_Screen)	// [Options] Disable Blue Screen (gens64: off by default)
		return;
	Gui_Pause_Tint();	// 24.12: on the screen only, MD_Screen32 (screenshots) stays
	Gui_Redraw_Screen();
}

// the hotkeys are the shortcuts of the menu: FLTK delivers them in its event loop
extern "C" void Core_Check_Hotkeys(void) { Input_Check_Autos(); }	// Check_Misc_Key
extern "C" void Core_Read_Controllers(void)
{
	if (!Netplay_Read_Controllers())	// netplay: the input of the frame from the server
		Gui_Read_Keyboard();
}

// the FPS counter of the status: none yet
extern "C" void Core_Frame_Timer_Reset(void) {}

// the disc put in when the tray closes (Close_Tray_CDD_cC: File > Open/Close CD Tray, or the game's command).
// 25.12: in the folder of the last disc; an archive: the image chosen in it, unpacked with its tracks
// (category "disc": kept while it is in the drive, deleted at the next swap or with the game, Free_Rom)
static std::string last_disc_dir;

extern "C" int Core_Choose_CD_Image(char *name)
{
	Fl_Native_File_Chooser fc;
	fc.title(tr("Load SegaCD image file"));
	fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
	fc.filter(tr_filter("Sega CD\t*.{cue,chd,iso,bin,raw,zip,7z}\nAll files\t*").c_str());
	Gui_Chooser_Start(fc, last_disc_dir.empty() ? Rom_Dir : last_disc_dir.c_str(), NULL);
	if (fc.show() != 0)
		return 0;
	std::string chosen = fc.filename();
	size_t sl = chosen.find_last_of("/\\");
	if (sl != std::string::npos)
		last_disc_dir = chosen.substr(0, sl + 1);
	int nskip = 0;
	const char **skip = Gui_CD_Skip(&nskip);
	if (Core_File_Is_Archive(chosen.c_str()))
	{
		char logical[1024];
		int r = Host_Archive_Member(chosen.c_str(), logical, sizeof(logical), skip, nskip);
		if (r < 0)
			return 0;
		if (r > 0)
			chosen = logical;
	}
	Core_Release_Temp_Files("disc", NULL);	// the disc taken out (Open_Tray_CDD_cD closed its files)
	char lg[1024], ph[1024];
	if (!Core_Obtain_File(chosen.c_str(), lg, ph, "disc", skip, nskip))
		return 0;
	strncpy(name, ph, 1023);
	name[1023] = 0;
	return 1;
}

// the configuration is not saved (as ExitProcess in Gens.exe)
extern "C" void Core_Exit(int code)
{
	fflush(NULL);
	exit(code);
}

// ---- sound (fltk_sound.cpp) ----

// End_Sound / Init_Sound / Play_Sound when a system starts (Gens.cpp)
extern "C" void Core_Sound_Restart(void)
{
	Sound_Set_Tables();	// Init_Sound: Seg_Length and the tables for Sound_Rate and CPU_Mode
	if (Sound_Enable && !Sound_Out_Open())
		if (!Gui_Batch) fprintf(stderr, "gens-fltk: no sound output: %s\n", Sound_Out_Error());
}

// Change_Sound (G_main.cpp). One difference: without a sound device the chips stay on (silent, as
// gens-movietest) instead of off, so the emulation is the same with and without a sound card.
extern "C" int Core_Change_Sound(void)
{
	if (Sound_Enable)
	{
		Sound_Out_Close();
		Sound_Enable = 0;
		YM2612_Enable = PSG_Enable = DAC_Enable = PWM_Enable = CDDA_Enable = Datenmeister_Enable = 0;	// not PCM_Enable (as Gens.exe)
		Core_Info_L("Sound Disabled", "Sound Disabled");
	}
	else
	{
		Sound_Set_Tables();	// Init_Sound
		if (!Sound_Out_Open())
			if (!Gui_Batch) fprintf(stderr, "gens-fltk: no sound output: %s\n", Sound_Out_Error());
		Sound_Enable = 1;
		Z80_State |= 1;		// Change_Z80
		YM2612_Enable = PSG_Enable = DAC_Enable = PCM_Enable = PWM_Enable = CDDA_Enable = Datenmeister_Enable = 1;
		Core_Info_L("Sound Enabled", "Sound Enabled");
	}
	Gui_Update_Menu();
	return 1;
}
extern "C" void Core_Sound_Clear(void) { Sound_Out_Clear(); }
extern "C" void Core_Sound_Frame_Done(void) { Record_Sound_Frame(); }	// the WAV dump, the video (fltk_record.cpp)
extern "C" void Core_Video_Frame_Done(int rendered) { Record_Video_Frame(rendered); }

// ---- not yet: dumps, netplay, the tools ----
extern "C" void Core_Dumps_Stop(void) { Record_Stop_All(); }
extern "C" void Core_CC_Close(void) {}
// Lua (fltk_lua.cpp; the Lua of Gens.exe, win32/luascript.cpp), as win32_host.cpp
extern "C" void Core_Lua_Event(int calltype) { CallRegisteredLuaFunctions((LuaCallID) calltype); }
extern "C" void Core_Lua_Stop_All(void) { StopAllLuaScripts(); }
extern "C" void Core_Lua_Restart_All(void) { RestartAllLuaScripts(); }
extern "C" void Core_Lua_Enable_Stop(int enable) { EnableStopAllLuaScripts(enable != 0); }

// the data the scripts keep with a savestate: <state>.luasav
extern "C" void Core_Lua_Save_State(int stateNumber, const char *Name)
{
	LuaSaveData saveData;
	CallRegisteredLuaSaveFunctions(stateNumber, saveData);
	char luaSaveFilename[512];
	strncpy(luaSaveFilename, Name, 512);
	luaSaveFilename[512 - (1 + 7)] = '\0';
	strcat(luaSaveFilename, ".luasav");
	if (saveData.recordList)
	{
		FILE *f = fopen(luaSaveFilename, "wb");
		if (f)
		{
			saveData.ExportRecords(f);
			fclose(f);
		}
	}
	else
		remove(luaSaveFilename);
}

extern "C" void Core_Lua_Load_State(int stateNumber, const char *Name)
{
	LuaSaveData saveData;
	char luaSaveFilename[512];
	strncpy(luaSaveFilename, Name, 512);
	luaSaveFilename[512 - (1 + 7)] = '\0';
	strcat(luaSaveFilename, ".luasav");
	FILE *f = fopen(luaSaveFilename, "rb");
	if (f)
	{
		saveData.ImportRecords(f);
		fclose(f);
	}
	CallRegisteredLuaLoadFunctions(stateNumber, saveData);
}
extern "C" void Core_Ram_Search_Update(void) { Ram_Tools_Frame(); }
extern "C" void Core_Ram_Search_Reset(void) { Ram_Tools_Reset(); }
void Draw_Sprite_Boxes(void);	// win32/sprite_boxing.cpp (portable)
extern "C" void Core_Draw_Sprite_Boxes(void) { Draw_Sprite_Boxes(); }
extern "C" void Core_GYM_Write(char, char, char) {}	// no GYM in gens-fltk (24.12)
// the debuggers (fltk_debugger.cpp): every instruction and access of the 68000 comes here
// and to Trace / Hook RAM (fltk_tracer.cpp)
extern "C" void Core_Trace_Access(int what)
{
	if (Tracer_Active() || Lua_Window_Count())	// the tracers call the memory hooks of Lua too
		Tracer_Access(what);
	if (Debugger_M68k_Active)
		Debugger_Trace_Access(what);
}
extern "C" void Core_Trace_Exec(int cd)
{
	if (Tracer_Active() || Lua_Window_Count())
		Tracer_Exec(cd);
	if (!cd && Debugger_M68k_Active)
		Debugger_Trace_Exec();
}
