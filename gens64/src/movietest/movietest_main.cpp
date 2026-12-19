// gens64: gens-movietest - plays a movie with the emulation core only (gens_core), no interface.
// docs/core-split.md. The same command line and hash log as "Gens.exe -batch" (tools/movietest.py):
//
//   gens-movietest -rom <rom> -play <movie.gmv> -hashlog <file> [-moviestate <gst>] [-stopframe <N>]
//
// The settings come from gens.cfg in the current folder, as for Gens.exe: the emulation settings, read
// by the core (core_config.cpp: Load_Config_Core). It proves that the core links without the interface,
// and it is the first program that can be built for Linux once the core compiles there.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define getcwd _getcwd
#define PATH_SEP "\\"
#else
#include <unistd.h>
#define PATH_SEP "/"
#endif

#include "gens.h"
#include "ym_audio.h"
#include "Rom.h"
#include "save.h"
#include "movie.h"
#include "movie_play.h"
#include "core_frame.h"
#include "core_config.h"
#include "hashlog.h"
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


// ---- command line: the options of ParseCmdLine.cpp that -batch playback uses ----

extern "C" unsigned int Movietest_Start_Ms;
unsigned int Movietest_Start_Ms;

static const char *arg_value(int argc, char **argv, const char *name)
{
	for (int i = 1; i + 1 < argc; i++)
		if (!strcmp(argv[i], name))
			return argv[i + 1];
	return NULL;
}

int main(int argc, char **argv)
{
	const char *rom = arg_value(argc, argv, "-rom"), *movie = arg_value(argc, argv, "-play");
	const char *hashlog = arg_value(argc, argv, "-hashlog"), *state = arg_value(argc, argv, "-moviestate");
	const char *stop = arg_value(argc, argv, "-stopframe");
	const char *wav = arg_value(argc, argv, "-wav"), *sndcore = arg_value(argc, argv, "-sndcore");
	if (!rom || !movie)
	{
		fprintf(stderr, "usage: gens-movietest -rom <rom> -play <movie.gmv> [-hashlog <file>] [-moviestate <gst>] [-stopframe <N>] [-wav <out.raw>] [-sndcore <0-2>]\n");
		return 2;
	}

	// G_main.cpp: WinMain and Init, without the window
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

	Identify_CPU();
	if (!getcwd(Gens_Path, 1000)) strcpy(Gens_Path, ".");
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
	if (wav)
		Sound_Enable = 1;	// -wav: the sound's switches from gens.cfg ([Sound] State and the chips' States)
	Load_Config_Core(cfgname);
	YM_Audio_Set_Core(YM_AUDIO_GENS);	// gens64: no sound is heard here; ymfm would only take time
	if (wav)	// -wav: the sound as raw 16-bit stereo at 44100 Hz; -sndcore: [Sound] YM2612 Core (1 by default)
	{
		extern FILE *Movietest_Wav;
		Movietest_Wav = fopen(wav, "wb");
		YM_Audio_Set_Core(sndcore ? atoi(sndcore) : YM_AUDIO_YMFM);
	}
	else if (sndcore || getenv("GENS64_SNDCORE"))
		// the sound is made (not kept) with this core: to run the movies through the new sound
		// (tools/movietest.py has no option for it: the environment variable)
		YM_Audio_Set_Core(atoi(sndcore ? sndcore : getenv("GENS64_SNDCORE")));

	Init_CD_Driver();
	Init_Tab();
	Init_Genesis_Bios();

	// ParseCmdLine.cpp
	if (hashlog && !HashLog_Open(hashlog))
		fprintf(stderr, "failed to open hash log \"%s\"\n", hashlog);
	if (state) Gens64_SetMovieState(state);
	if (stop) Gens64_SetStopFrame(atol(stop));
	Gens64_SetBatch(1);

	// GensLoadRom (G_main.cpp)
	if (Pre_Load_Rom(NULL, rom) <= 0)
	{
		fprintf(stderr, "gens-movietest: cannot load the ROM \"%s\"\n", rom);
		return 1;
	}
	FrameCount = 0;
	LagCount = 0;
	LagCountPersistent = 0;
	frameSearchFrames = -1;
	frameSearchInitialized = false;

	// GensPlayMovie(movie, silent) (G_main.cpp)
	const char *error = Core_Play_Movie(movie);
	if (error)
	{
		fprintf(stderr, "gens-movietest: %s\n", error);
		return 1;
	}
	BeginMoviePlayback();
	Movietest_Start_Ms = Core_Time_Ms();

	// Update_Emulation (G_ddraw.cpp) with -batch: Frame_Skip 0, every frame rendered (core_frame.cpp);
	// Gens64_AfterFrame ends the program (Core_Exit) when the movie ends or at -stopframe
	for (;;)
		Core_Emulate_Frame(1);
}
