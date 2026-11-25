// gens64: gens-movietest - plays a movie with the emulation core only (gens_core), no interface.
// docs/core-split.md. The same command line and hash log as "Gens.exe -batch" (tools/movietest.py):
//
//   gens-movietest -rom <rom> -play <movie.gmv> -hashlog <file> [-moviestate <gst>] [-stopframe <N>]
//
// The settings come from gens.cfg in the current folder, as for Gens.exe; only those that affect the
// emulation are read (movietest_cfg below). It proves that the core links without the interface,
// and it is the first program that can be built for Linux once the core compiles there.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <map>
#include <direct.h>

#include "gens.h"
#include "G_main.h"
#include "G_ddraw.h"
#include "G_dsound.h"
#include "Rom.h"
#include "save.h"
#include "movie.h"
#include "movie_play.h"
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
#include "wave.h"
#include "core_host.h"
#include "core_state.h"


// ---- gens.cfg: the reading of GetPrivateProfileInt / GetPrivateProfileString (sections and keys
// without case, values trimmed) ----

static std::map<std::string, std::string> cfg;

static std::string lower(std::string s)
{
	for (size_t i = 0; i < s.size(); i++) s[i] = (char) tolower((unsigned char) s[i]);
	return s;
}

static std::string trim(const std::string &s)
{
	size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
	return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

static void cfg_load(const char *name)
{
	FILE *f = fopen(name, "rb");
	char line[4096];
	std::string section;
	if (!f)
	{
		fprintf(stderr, "gens-movietest: no %s, using the defaults\n", name);
		return;
	}
	while (fgets(line, sizeof(line), f))
	{
		std::string l = trim(line);
		if (l.empty() || l[0] == ';') continue;
		if (l[0] == '[')
		{
			size_t e = l.find(']');
			section = lower(trim(l.substr(1, e == std::string::npos ? std::string::npos : e - 1)));
			continue;
		}
		size_t eq = l.find('=');
		if (eq == std::string::npos) continue;
		std::string key = section + "\n" + lower(trim(l.substr(0, eq)));
		if (!cfg.count(key))	// the first one counts
		{
			std::string v = trim(l.substr(eq + 1));
			if (v.size() >= 2 && (v[0] == '"' || v[0] == '\'') && v[v.size() - 1] == v[0])
				v = v.substr(1, v.size() - 2);
			cfg[key] = v;
		}
	}
	fclose(f);
}

static int cfg_int(const char *section, const char *key, int def)
{
	std::map<std::string, std::string>::iterator i = cfg.find(lower(section) + "\n" + lower(key));
	return i == cfg.end() ? def : (int) strtol(i->second.c_str(), NULL, 10);
}

static void cfg_str(const char *section, const char *key, const char *def, char *dst, int size)
{
	std::map<std::string, std::string>::iterator i = cfg.find(lower(section) + "\n" + lower(key));
	std::string v = i == cfg.end() ? std::string(def) : i->second;
	strncpy(dst, v.c_str(), size - 1);
	dst[size - 1] = 0;
}

// what Load_Config (win32_config.cpp) sets for the emulation, with the same keys and defaults
static void movietest_cfg(const char *name)
{
	cfg_load(name);

	cfg_str("General", "Rom path", ".\\", Rom_Dir, 1024);
	cfg_str("General", "Save path", Rom_Dir, State_Dir, 1024);
	cfg_str("General", "SRAM path", Rom_Dir, SRAM_Dir, 1024);
	cfg_str("General", "BRAM path", Rom_Dir, BRAM_Dir, 1024);
	cfg_str("General", "Movie path", Rom_Dir, Movie_Dir, 1024);
	cfg_str("General", "Genesis Bios", Rom_Dir, Genesis_Bios, 1024);
	cfg_str("General", "USA CD Bios", Rom_Dir, US_CD_Bios, 1024);
	cfg_str("General", "EUROPE CD Bios", Rom_Dir, EU_CD_Bios, 1024);
	cfg_str("General", "JAPAN CD Bios", Rom_Dir, JA_CD_Bios, 1024);
	cfg_str("General", "32X 68000 Bios", Rom_Dir, _32X_Genesis_Bios, 1024);
	cfg_str("General", "32X Master SH2 Bios", Rom_Dir, _32X_Master_Bios, 1024);
	cfg_str("General", "32X Slave SH2 Bios", Rom_Dir, _32X_Slave_Bios, 1024);
	Intro_Style = cfg_int("General", "Intro Style", 0);

	ScrollAOn = cfg_int("Graphics", "Scroll A layer", 1);
	ScrollBOn = cfg_int("Graphics", "Scroll B layer", 1);
	SpriteOn = cfg_int("Graphics", "Sprites layer", 1);
	Sprite_Over = cfg_int("Graphics", "Sprite limit", 1);
	Frame_Skip = cfg_int("Graphics", "Frame skip", -1);

	Sound_Rate = cfg_int("Sound", "Rate", 44100);
	if (cfg_int("Sound", "Z80 State", 1)) Z80_State |= 1;
	else Z80_State &= ~1;
	// Gens.exe: "State" on -> Change_Sound starts the output (Init_Sound: Sound_Set_Tables)
	Sound_Enable = cfg_int("Sound", "State", 1) ? 1 : 0;
	if (Sound_Enable)
	{
		Sound_Set_Tables();
		Z80_State |= 1;	// Change_Sound turns the Z80 on with the sound
	}
	YM2612_Enable = cfg_int("Sound", "YM2612 State", 1);
	PSG_Enable = cfg_int("Sound", "PSG State", 1);
	DAC_Enable = cfg_int("Sound", "DAC State", 1);
	PCM_Enable = cfg_int("Sound", "PCM State", 1);
	PWM_Enable = cfg_int("Sound", "PWM State", 1);
	CDDA_Enable = cfg_int("Sound", "CDDA State", 1);
	if (!Sound_Enable)	// Change_Sound failed or was off: chips off (Gens.exe keeps the old values)
		YM2612_Enable = PSG_Enable = DAC_Enable = PWM_Enable = CDDA_Enable = 0;
	YM2612_Improv = cfg_int("Sound", "YM2612 Improvement", 0);
	DAC_Improv = cfg_int("Sound", "DAC Improvement", 0);
	YM2612Vol = cfg_int("Sound", "YM2612 Volume", 256) & 0x1FF;
	DACVol = cfg_int("Sound", "DAC Volume", 256) & 0x1FF;
	PSGVol = cfg_int("Sound", "PSG Volume", 256) & 0x1FF;
	PCMVol = cfg_int("Sound", "PCM Volume", 256) & 0x1FF;
	CDDAVol = cfg_int("Sound", "CDDA Volume", 256) & 0x1FF;
	PWMVol = cfg_int("Sound", "PWM Volume", 256) & 0x1FF;

	Country = cfg_int("CPU", "Country", -1);
	Country_Order[0] = cfg_int("CPU", "Prefered Country 1", 0);
	Country_Order[1] = cfg_int("CPU", "Prefered Country 2", 1);
	Country_Order[2] = cfg_int("CPU", "Prefered Country 3", 2);
	SegaCD_Accurate = cfg_int("CPU", "Perfect synchro between main and sub CPU (Sega CD)", 1);
	M68K_Speed_Setting = cfg_int("CPU", "68000 Speed", 100);
	if (M68K_Speed_Setting < 100 || M68K_Speed_Setting > 1300) M68K_Speed_Setting = 100;
	Ram_2MB_Setting = cfg_int("CPU", "68000 RAM 2MB", 0) ? 1 : 0;
	MSH2_Speed = cfg_int("CPU", "Main SH2 Speed", 100);
	SSH2_Speed = cfg_int("CPU", "Slave SH2 Speed", 100);
	if (MSH2_Speed < 0) MSH2_Speed = 0;
	if (SSH2_Speed < 0) SSH2_Speed = 0;
	Check_Country_Order();

	Auto_Fix_CS = cfg_int("Options", "Auto Fix Checksum", 0);
	BRAM_Ex_Size = cfg_int("Options", "Ram Cart Size", 3);
	if (BRAM_Ex_Size == -1)
	{
		BRAM_Ex_State &= 1;
		BRAM_Ex_Size = 0;
	}
	else BRAM_Ex_State |= 0x100;
	AutoBackupEnabled = cfg_int("Options", "AutoBackupEnabled", 0);

	Controller_1_Type = cfg_int("Input", "P1.Type", 1);
	Controller_1B_Type = cfg_int("Input", "P1B.Type", 0);
	Controller_1C_Type = cfg_int("Input", "P1C.Type", 0);
	Controller_1D_Type = cfg_int("Input", "P1D.Type", 0);
	Controller_2_Type = cfg_int("Input", "P2.Type", 1);
	Controller_2B_Type = cfg_int("Input", "P2B.Type", 0);
	Controller_2C_Type = cfg_int("Input", "P2C.Type", 0);
	Controller_2D_Type = cfg_int("Input", "P2D.Type", 0);

	Make_IO_Table();
}

// ---- command line: the options of ParseCmdLine.cpp that -batch playback uses ----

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
	if (!rom || !movie)
	{
		fprintf(stderr, "usage: gens-movietest -rom <rom> -play <movie.gmv> [-hashlog <file>] [-moviestate <gst>] [-stopframe <N>]\n");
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
	_getcwd(Gens_Path, 1000);
	strcat(Gens_Path, "\\");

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
	movietest_cfg(cfgname);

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

	// Update_Emulation (G_ddraw.cpp) with -batch: Frame_Skip 0, every frame rendered;
	// Gens64_AfterFrame ends the program (Core_Exit) when the movie ends or at -stopframe
	for (;;)
	{
		if (MainMovie.Status == MOVIE_PLAYING)
			MoviePlayingStuff();
		FrameCount++;
		Lag_Frame = 1;
		Update_Frame();
		Gens64_AfterFrame(1);
		if (Lag_Frame)
		{
			LagCount++;
			LagCountPersistent++;
		}
	}
}
