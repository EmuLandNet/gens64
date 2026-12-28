// gens64: the settings of gens-fltk in gens.cfg that are not the emulation's (core_config.cpp reads
// those): the colours of the picture, the sound output, the savestate slot, the ROM and movie histories,
// the frame / lag counters and the input display (as
// Load_Config / Save_Config of win32_config.cpp, the same keys) and, in the section [FLTK], the look of
// the interface. gens.cfg may be shared with Gens.exe: Save_Config_Gui writes only these keys and keeps
// the rest of the file as it is (as WritePrivateProfileString), the keys of [Input] included.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <string>
#include <vector>

#include "fltk_gui.h"
#include "gens.h"
#include "core_config.h"
#include "core_state.h"
#include "vdp_rend.h"
#include "save.h"
#include "movie.h"
#include "Rom.h"
#include "sound_core.h"

int Gui_Window_Scale = 2;
int Disable_Blue_Screen = 0;
int Frame_Advance_Delay = 5;

void Load_Config_Gui(const char *Conf_File)
{
	Ini_Load(Conf_File);	// a missing file: the defaults
	RMax_Level = Ini_Get_Int("Graphics", "Red Max", 255);
	GMax_Level = Ini_Get_Int("Graphics", "Green Max", 255);
	BMax_Level = Ini_Get_Int("Graphics", "Blue Max", 255);
	Contrast_Level = Ini_Get_Int("Graphics", "Contrast", 100);
	Brightness_Level = Ini_Get_Int("Graphics", "Brightness", 100);
	Greyscale = Ini_Get_Int("Graphics", "Greyscale", 0);
	Invert_Color = Ini_Get_Int("Graphics", "Invert", 0);
	PinkBG = !!Ini_Get_Int("Graphics", "Pink Background", 0);
	Recalculate_Palettes();

	Sound_Stereo = Ini_Get_Int("Sound", "Stereo", 1);
	Sound_Mute = Ini_Get_Int("Sound", "Mute", 0) ? 1 : 0;
	Sound_Latency = Ini_Get_Int("Sound", "Latency", 2);	// 28.12
	if (Sound_Latency < 1 || Sound_Latency > 3)
		Sound_Latency = 2;
	MastVol = (unsigned short) (Ini_Get_Int("Sound", "Master Volume", 128) & 0x1FF);

	Current_State = Ini_Get_Int("General", "State Number", 0);
	if (Current_State < 0 || Current_State > 9)
		Current_State = 0;
	UseMovieStates = Ini_Get_Int("General", "Movie Based State Names", 1) > 0;
	Frame_Advance_Delay = Ini_Get_Int("General", "Frame Advance Delay Factor", 5);
	if (Frame_Advance_Delay < 1)
		Frame_Advance_Delay = 1;
	Disable_Blue_Screen = Ini_Get_Int("Options", "Disable Blue Screen", 0);	// gens64: the blue screen of the pause by default
	Intro_Style = Ini_Get_Int("General", "Intro Style", 2);	// gens64: gens-fltk with the intro effect by default (Gens.exe: none)
	if (Intro_Style != INTRO_NONE && Intro_Style != INTRO_CLASSIC && Intro_Style != INTRO_TV)
		Intro_Style = INTRO_CLASSIC;	// 28.12: 1 (the logo) and 3 (the BIOS) of Gens.exe are not here
	Intro_Shaders = Ini_Get_Int("General", "Intro Shaders", 1) ? 1 : 0;
	Intro_TV_Fade = Ini_Get_Int("General", "Intro TV Fade", 0);	// 28.12: ms, the closed game into the noise (off: the frame jumps)
	if (Intro_TV_Fade < 0)
		Intro_TV_Fade = 0;
	// 24.12: [General] Rom N (Gens.exe's ROM history) is not read nor written: File > History is [History]

	// the movies (Load_Config of win32_config.cpp)
	for (int i = 0; i < MAX_RECENT_MOVIES; i++)
	{
		char key[16];
		sprintf(key, "Movie %d", i + 1);
		Ini_Get_String("General", key, "", Recent_Movie[i], 1024);
	}
	Def_Read_Only = Ini_Get_Int("General", "Movie Default Read Only", 1) > 0;
	// 24.12: two options (the old "Movie Auto Close", both at once, is not read)
	AutoCloseMovie = Ini_Get_Int("General", "Movie Close At End", 1) > 0;
	AutoCloseMovieReset = Ini_Get_Int("General", "Movie Close On Reset", 0) > 0;
	FrameCounterEnabled = Ini_Get_Int("Options", "FrameCounterEnabled", 0);
	FrameCounterFrames = Ini_Get_Int("Options", "FrameCounterFrames", 1);
	FrameCounterPosition = Ini_Get_Int("Options", "FrameCounterPosition", FRAME_COUNTER_TOP_LEFT);
	if (FrameCounterPosition != FRAME_COUNTER_TOP_LEFT && FrameCounterPosition != FRAME_COUNTER_TOP_RIGHT
		&& FrameCounterPosition != FRAME_COUNTER_BOTTOM_LEFT && FrameCounterPosition != FRAME_COUNTER_BOTTOM_RIGHT)
		FrameCounterPosition = FRAME_COUNTER_TOP_LEFT;
	LagCounterEnabled = Ini_Get_Int("Options", "LagCounterEnabled", 0);
	LagCounterFrames = Ini_Get_Int("Options", "LagCounterFrames", 1);
	ShowInputEnabled = Ini_Get_Int("Options", "ShowInputEnabled", 0);

	Lang_Set(Ini_Get_Int("FLTK", "Language", LANG_SYSTEM));	// 0 the system's (Russian or English), 1 English, 2 Russian
	char scheme[16];
	Ini_Get_String("FLTK", "Scheme", "gtk+", scheme, sizeof(scheme));	// a new gens.cfg: GTK+ (20.12)
	Theme_Set_Scheme(scheme);
	// Theme: 0 light, 1 dark, 2 the system's ("Dark" of the older versions: 0/1)
	int dark = Ini_Get_Int("FLTK", "Dark", -1);	// none (a new gens.cfg, 20.12): the system's
	int theme = Ini_Get_Int("FLTK", "Theme", dark < 0 ? THEME_SYSTEM : dark ? THEME_DARK : THEME_LIGHT);
	Theme_Set_Mode(theme >= THEME_LIGHT && theme <= THEME_SYSTEM ? theme : THEME_DARK);
	Gui_Window_Scale = Ini_Get_Int("FLTK", "Window Scale", 2);
	if (Gui_Window_Scale < 1 || Gui_Window_Scale > 16)	// 28.12: up to what fits the monitor
		Gui_Window_Scale = 2;

	Hotkeys_Load();
	Input_Load_Config();
	Options_Load_Config();
	Graphics_Load_Config();
	Shaders_Load_Config();
	Ram_Tools_Load_Config();
	Tas_Load_Config();
	Lua_Load_Config();
	Record_Load_Config();
	History_Load_Config();
}

// ---------------------------------------------------------------------------------------------------
// writing keys into an INI file as WritePrivateProfileString: sections and keys without regard to case,
// the first of a repeated key is replaced, a new key goes at the end of its section, a new section at
// the end of the file; everything else stays (the line ends of the file too)

struct Ini_File
{
	std::vector<std::string> lines;
	std::string eol = "\r\n";

	static std::string trim(const std::string &s)
	{
		size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
		return a == std::string::npos ? "" : s.substr(a, b - a + 1);
	}
	static bool same(const std::string &a, const std::string &b)
	{
		if (a.size() != b.size())
			return false;
		for (size_t i = 0; i < a.size(); i++)
			if (tolower((unsigned char) a[i]) != tolower((unsigned char) b[i]))
				return false;
		return true;
	}
	static bool section_of(const std::string &line, std::string &name)
	{
		std::string t = trim(line);
		if (t.size() < 2 || t[0] != '[')
			return false;
		size_t e = t.find(']');
		if (e == std::string::npos)
			return false;
		name = trim(t.substr(1, e - 1));
		return true;
	}

	void load(const char *name)
	{
		FILE *f = fopen(name, "rb");
		if (!f)
			return;
		std::string all;
		char buf[4096];
		size_t n;
		while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
			all.append(buf, n);
		fclose(f);
		if (all.find("\r\n") == std::string::npos && all.find('\n') != std::string::npos)
			eol = "\n";
		size_t p = 0;
		while (p < all.size())
		{
			size_t e = all.find('\n', p);
			std::string line = all.substr(p, e == std::string::npos ? std::string::npos : e - p);
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			lines.push_back(line);
			if (e == std::string::npos)
				break;
			p = e + 1;
		}
	}

	void set(const char *section, const char *key, const std::string &value)
	{
		std::string cur;
		int sec_start = -1, sec_last = -1;	// the header line, the last non-empty line of the section
		for (int i = 0; i < (int) lines.size(); i++)
		{
			std::string s;
			if (section_of(lines[i], s))
			{
				if (sec_start >= 0)
					break;
				if (same(s, section))
					sec_start = sec_last = i;
				continue;
			}
			if (sec_start < 0)
				continue;
			if (!trim(lines[i]).empty())
				sec_last = i;
			size_t eq = lines[i].find('=');
			if (eq != std::string::npos && same(trim(lines[i].substr(0, eq)), key))
			{
				lines[i] = std::string(key) + "=" + value;
				return;
			}
		}
		if (sec_start < 0)
		{
			lines.push_back(std::string("[") + section + "]");
			lines.push_back(std::string(key) + "=" + value);
			return;
		}
		lines.insert(lines.begin() + sec_last + 1, std::string(key) + "=" + value);
	}

	void set(const char *section, const char *key, int value) { set(section, key, std::to_string(value)); }

	bool save(const char *name)
	{
		FILE *f = fopen(name, "wb");
		if (!f)
			return false;
		for (const std::string &l : lines)
		{
			fwrite(l.data(), 1, l.size(), f);
			fwrite(eol.data(), 1, eol.size(), f);
		}
		fclose(f);
		return true;
	}
};

static Ini_File *ini_now;	// for the writers of the other files (a plain function pointer)
static void ini_set(const char *section, const char *key, const char *value) { ini_now->set(section, key, value); }

void Save_Config_Gui(const char *Conf_File)
{
	Ini_File ini;
	ini.load(Conf_File);
	ini_now = &ini;
	Options_Save_Config(ini_set);
	Cpu_Sound_Save_Config(ini_set);
	Graphics_Save_Config(ini_set);
	Shaders_Save_Config(ini_set);
	Ram_Tools_Save_Config(ini_set);
	Tas_Save_Config(ini_set);
	Lua_Save_Config(ini_set);
	Record_Save_Config(ini_set);
	History_Save_Config(ini_set);
	Hotkeys_Save(ini_set);

#ifdef GENS64_REV
	ini.set("General", "Gens64 Version", GENS_NAME ", build " GENS64_REV ", gens-fltk");	// which program wrote this file
#endif
	ini.set("General", "Rom path", Rom_Dir);
	ini.set("General", "State Number", Current_State);
	for (int i = 0; i < MAX_RECENT_MOVIES; i++)
	{
		char key[16];
		sprintf(key, "Movie %d", i + 1);
		ini.set("General", key, Recent_Movie[i]);
	}
	ini.set("Options", "FrameCounterEnabled", FrameCounterEnabled);
	ini.set("Options", "FrameCounterFrames", FrameCounterFrames);
	ini.set("Options", "FrameCounterPosition", FrameCounterPosition);
	ini.set("Options", "LagCounterEnabled", LagCounterEnabled);
	ini.set("Options", "LagCounterFrames", LagCounterFrames);
	ini.set("Options", "ShowInputEnabled", ShowInputEnabled);

	ini.set("Sound", "State", Sound_Enable);
	ini.set("Sound", "Rate", Sound_Rate);
	ini.set("Sound", "Stereo", Sound_Stereo);
	ini.set("Sound", "Mute", Sound_Mute);
	ini.set("Sound", "Latency", Sound_Latency);

	ini.set("FLTK", "Scheme", Theme_Scheme());
	ini.set("FLTK", "Theme", Theme_Mode());
	ini.set("FLTK", "Language", Lang_Setting());
	ini.set("FLTK", "Window Scale", Gui_Window_Scale);

	if (!ini.save(Conf_File))
		fprintf(stderr, "gens-fltk: cannot write %s\n", Conf_File);
}

// one key written now (an Input Splice in progress survives a crash, as in Gens.exe)
const char *Gui_Config_Name(void);
void Gui_Config_Set_Now(const char *section, const char *key, const char *value)
{
	if (Gui_Batch || !Gui_Config_Name()[0])
		return;
	Ini_File ini;
	ini.load(Gui_Config_Name());
	ini.set(section, key, value);
	ini.save(Gui_Config_Name());
}

// Save Config As: gens.cfg as it is (the keys of the emulation and of Gens.exe), with the settings of now
bool Gui_Copy_Config_To(const char *name)
{
	Ini_File ini;
	std::string cfg = std::string(Gens_Path) + "gens.cfg";
	ini.load(cfg.c_str());
	if (!ini.save(name))
		return false;
	Save_Config_Gui(name);
	return true;
}
