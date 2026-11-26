// gens64: gens-fltk - Gens on the emulation core gens_core with an interface on FLTK, for Linux and
// Windows (docs/architecture.md). This file: starting the program (Init and WinMain of G_main.cpp, as
// gens-movietest does it), the commands of the menu that act on the emulator, and the emulation loop.
//
//   gens-fltk [rom]
//
// The emulation runs in the main thread, as in Gens.exe: the events of FLTK, one frame, the picture,
// the wait for the time of the next frame. Stage 1: no sound output (the frames are timed by the clock),
// the settings of the emulation are read from gens.cfg in the current folder and not saved yet.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#define getcwd _getcwd
#define PATH_SEP "\\"
#else
#include <unistd.h>
#include <time.h>
#define PATH_SEP "/"
#endif

#include <FL/Fl.H>
#include <FL/fl_ask.H>
#include <FL/Fl_Native_File_Chooser.H>

#include "fltk_gui.h"
#include "gens.h"
#include "Rom.h"
#include "save.h"
#include "movie.h"
#include "movie_play.h"
#include "core_frame.h"
#include "core_config.h"
#include "io.h"
#include "vdp_io.h"
#include "vdp_rend.h"
#include "Mem_M68k.h"
#include "Cpu_68k.h"
#include "Cpu_Z80.h"
#include "Cpu_SH2.h"
#include "ym2612.h"
#include "psg.h"
#include "pcm.h"
#include "pwm.h"
#include "Cd_sys.h"
#include "misc.h"
#include "sound_core.h"
#include "core_host.h"
#include "core_state.h"


static bool running = true;

// ---------------------------------------------------------------------------------------------------
// the commands

// GensLoadRom (G_main.cpp)
int Gui_Open_Rom(const char *name)
{
	char chosen[1024];
	if (!name)
	{
		Fl_Native_File_Chooser fc;
		fc.title("Open ROM");
		fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
		fc.filter("Genesis / 32X / Sega CD\t*.{bin,smd,gen,md,32x,iso,cue,chd,raw}\nAll files\t*");
		if (Rom_Dir[0])
			fc.directory(Rom_Dir);
		if (fc.show() != 0)
			return 0;
		strncpy(chosen, fc.filename(), sizeof(chosen) - 1);
		chosen[sizeof(chosen) - 1] = 0;
		name = chosen;
	}
	int loaded = Pre_Load_Rom(NULL, name);
	if (loaded == 0)
		return 0;	// cancelled safely: nothing changed
	if (MainMovie.File)
		CloseMovieFile(&MainMovie);
	FrameCount = 0;
	LagCount = 0;
	LagCountPersistent = 0;
	frameSearchFrames = -1;
	frameSearchInitialized = false;
	Paused = 0;
	Gui_Update_Menu();
	Gui_Redraw_Screen();
	return loaded;
}

// ID_FILES_CLOSEROM (G_main.cpp)
void Gui_Close_Rom(void)
{
	if (MainMovie.File)
		CloseMovieFile(&MainMovie);
	Debug = 0;
	Free_Rom(Game);
	Core_Release_Temp_Files("rom", NULL);
	Core_Release_Temp_Files("bios", NULL);
	Paused = 0;
	Gui_Update_Menu();
	Gui_Redraw_Screen();
}

// ID_CPU_RESET (G_main.cpp)
void Gui_Hard_Reset(void)
{
	if (!Game)
		return;
	if (MainMovie.File && AutoCloseMovie)
	{
		CloseMovieFile(&MainMovie);
		MainMovie.Status = 0;
	}
	if (MainMovie.Status == MOVIE_RECORDING && !AutoCloseMovie && MainMovie.ReadOnly)
		MainMovie.Status = MOVIE_PLAYING;
	if (Genesis_Started)
		Reset_Genesis();
	else if (_32X_Started)
		Reset_32X();
	else if (SegaCD_Started)
		Reset_SegaCD();
	FrameCount = 0;
	LagCount = 0;
	LagCountPersistent = 0;
	frameSearchFrames = -1;
	frameSearchInitialized = false;
	if (Genesis_Started)
		Core_Info_L("Genesis reseted", "Genesis reset");
	else if (_32X_Started)
		Core_Info_L("32X reseted", "32X reset");
	else if (SegaCD_Started)
		Core_Info_L("SegaCD reseted", "SegaCD reset");
	Core_Lua_Event(0);	// LUACALL_ONSTART: no Lua yet
}

void Gui_Toggle_Pause(void)
{
	if (!Game)
		return;
	Paused = !Paused;
	if (Paused)
		Core_Pause_Screen();
	Gui_Update_Menu();
}

bool Gui_Paused(void) { return Paused != 0; }

void Gui_Quit(void) { running = false; }

// ---------------------------------------------------------------------------------------------------
// starting

// the paths of gens.cfg are written for Windows (".\\", "C:\\..."): on other systems the backslashes
// become slashes, so the files land where Gens.exe would put them
static void unix_path(char *p)
{
#ifndef _WIN32
	for (; *p; p++)
		if (*p == '\\')
			*p = '/';
#endif
}

static void init_core(void)
{
	// G_main.cpp: WinMain and Init, as gens-movietest (src/movietest/movietest_main.cpp)
	InitMovie(&MainMovie);
	Net_Play = 0;
	VDP_Num_Vis_Lines = 224;
	Sprite_Over = 1;
	VScrollAl = VScrollBl = VScrollAh = VScrollBh = 1;
	VSpritel = VSpriteh = 1;
	ScrollAOn = ScrollBOn = SpriteOn = 1;
	Sprite_Always_Top = 0;
	_32X_Plane_On = _32X_Plane_High_On = _32X_Plane_Low_On = 1;
	Swap_32X_Plane_Priority = 0;
	Sprite_Boxing = 0;
	PinkBG = 0;
	Sound_Enable = 0;
	WAV_Dumping = 0;
	GYM_Dumping = 0;
	Game = NULL;
	Genesis_Started = SegaCD_Started = _32X_Started = 0;
	Debug = 0;
	CPU_Mode = 0;
	FrameCount = 0;
	LagCount = 0;
	LagCountPersistent = 0;
	frameSearchFrames = -1;
	frameSearchInitialized = false;
	Bits32 = 1;	// the picture: MD_Screen32 (0x00RRGGBB)

	Identify_CPU();
	if (!getcwd(Gens_Path, 1000))
		strcpy(Gens_Path, ".");
	strcat(Gens_Path, PATH_SEP);

	MSH2_Init();
	SSH2_Init();
	M68K_Init();
	S68K_Init();
	Z80_Init();
	YM2612_Init(CLOCK_NTSC / 7, Sound_Rate, YM2612_Improv);
	PSG_Init(CLOCK_NTSC / 15, Sound_Rate);
	PWM_Init();

	char cfgname[1100];
	sprintf(cfgname, "%sgens.cfg", Gens_Path);
	Load_Config_Core(cfgname);
	char *paths[] = { Rom_Dir, State_Dir, SRAM_Dir, BRAM_Dir, Movie_Dir, Genesis_Bios, US_CD_Bios, EU_CD_Bios,
		JA_CD_Bios, _32X_Genesis_Bios, _32X_Master_Bios, _32X_Slave_Bios };
	for (char *p : paths)
		unix_path(p);
	Load_Config_Gui(cfgname);	// the colours of the picture, the look of the interface

	Init_CD_Driver();
	Init_Tab();
	Init_Genesis_Bios();
}

// ---------------------------------------------------------------------------------------------------
// the emulation loop

// seconds of a monotonic clock (not <chrono>: the min / max macros of the old code's headers)
static double now_s(void)
{
#ifdef _WIN32
	static LARGE_INTEGER freq;
	LARGE_INTEGER t;
	if (!freq.QuadPart)
		QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&t);
	return (double) t.QuadPart / (double) freq.QuadPart;
#else
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
#endif
}

int main(int argc, char **argv)
{
	init_core();
	Gui_Create_Window(Gui_Window_Scale);
	Gui_Show_Window(1, argv);	// FLTK's own options (-display, -geometry, ...) are not taken
	if (argc > 1)
		Gui_Open_Rom(argv[1]);

	double next = now_s();
	while (running && Gui_Window_Shown())
	{
		if (!Game || Paused)
		{
			Fl::wait();	// nothing to emulate: sleep until an event
			next = now_s();
			continue;
		}
		Fl::check();	// the events (menu, keys) before the frame
		if (!running || !Game || Paused)
			continue;
		Core_Emulate_Frame(1);
		Gui_Redraw_Screen();

		// the time of the next frame: 60 Hz NTSC, 50 Hz PAL (CPU_Mode); events are handled while waiting
		next += CPU_Mode ? 1.0 / 50 : 1.0 / 60;
		double t = now_s();
		if (t - next > 0.1)
			next = t;	// far behind (a dialog, a slow machine): start again from now
		while ((t = now_s()) < next && running)
			Fl::wait(next - t);
	}

	if (Game)
		Free_Rom(Game);	// writes the SRAM / BRAM of the game, as when closing it
	return 0;
}
