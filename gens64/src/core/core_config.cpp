// gens64: the emulation settings of gens.cfg, read by the core (docs/core-split.md).
//
// Load_Config_Core reads the keys that change how the emulation runs (folders of saves and BIOS,
// sound chips and rate, regions, CPU speeds, Sega CD options, controller types) with the same keys,
// defaults and order as Load_Config did. The interface (win32_config.cpp: Load_Config) calls it first
// and then reads its own keys; gens-movietest calls it alone. Writing the file (Save_Config) stays in
// the interface.
//
// Ini_*: GetPrivateProfileInt / GetPrivateProfileString without Windows: sections and keys without
// case, the first of repeated keys, values trimmed of spaces and of one pair of enclosing quotes,
// ';' at the start of a line is a comment; an empty number is the default (checked against Wine's
// GetPrivateProfile* with a test file: the same results).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <map>

#include "gens.h"
#include "ym_audio.h"	// gens64
#include "Rom.h"
#include "save.h"
#include "movie.h"
#include "io.h"
#include "vdp_rend.h"
#include "Mem_M68k.h"
#include "Cpu_SH2.h"
#include "ym2612.h"
#include "psg.h"
#include "pcm.h"
#include "pwm.h"
#include "Cd_sys.h"
#include "core_config.h"
#include "paprium.h"	// gens64 (27.12): the Little-Man Firmware
#include "core_host.h"
#include "core_state.h"
#include "sound_core.h"
extern "C" char Cache_Dir[1024];	// paprium_lm.c (28.12)

static std::map<std::string, std::string> ini;

static std::string ini_lower(std::string s)
{
	for (size_t i = 0; i < s.size(); i++) s[i] = (char) tolower((unsigned char) s[i]);
	return s;
}

static std::string ini_trim(const std::string &s)
{
	size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
	return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

int Ini_Load(const char *name)
{
	FILE *f = fopen(name, "rb");
	char line[4096];
	std::string section;
	ini.clear();
	if (!f)
		return 0;
	while (fgets(line, sizeof(line), f))
	{
		std::string l = ini_trim(line);
		if (l.empty() || l[0] == ';') continue;
		if (l[0] == '[')
		{
			size_t e = l.find(']');
			section = ini_lower(ini_trim(l.substr(1, e == std::string::npos ? std::string::npos : e - 1)));
			continue;
		}
		size_t eq = l.find('=');
		if (eq == std::string::npos) continue;
		std::string key = section + "\n" + ini_lower(ini_trim(l.substr(0, eq)));
		if (!ini.count(key))
		{
			std::string v = ini_trim(l.substr(eq + 1));
			if (v.size() >= 2 && (v[0] == '"' || v[0] == '\'') && v[v.size() - 1] == v[0])
				v = v.substr(1, v.size() - 2);
			ini[key] = v;
		}
	}
	fclose(f);
	return 1;
}

int Ini_Get_Int(const char *section, const char *key, int def)
{
	std::map<std::string, std::string>::iterator i = ini.find(ini_lower(section) + "\n" + ini_lower(key));
	if (i == ini.end() || i->second.empty())
		return def;
	// RtlUnicodeStringToInteger with base 0, as Windows (Wine) reads it: a sign, then 0x (hex),
	// 0o (octal), 0b (binary) or decimal digits up to the first other character
	const char *p = i->second.c_str();
	int neg = 0, base = 10;
	unsigned int v = 0;
	if (*p == '-' || *p == '+') neg = *p++ == '-';
	if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) base = 16, p += 2;
	else if (p[0] == '0' && (p[1] == 'o' || p[1] == 'O')) base = 8, p += 2;
	else if (p[0] == '0' && (p[1] == 'b' || p[1] == 'B')) base = 2, p += 2;
	for (;; p++)
	{
		int d = *p >= '0' && *p <= '9' ? *p - '0' : *p >= 'a' && *p <= 'f' ? *p - 'a' + 10 : *p >= 'A' && *p <= 'F' ? *p - 'A' + 10 : 99;
		if (d >= base) break;
		v = v * base + d;
	}
	return neg ? -(int) v : (int) v;
}

void Ini_Get_String(const char *section, const char *key, const char *def, char *dst, int size)
{
	std::map<std::string, std::string>::iterator i = ini.find(ini_lower(section) + "\n" + ini_lower(key));
	std::string v = i == ini.end() ? std::string(def) : i->second;	// def may be dst itself: copied first
	strncpy(dst, v.c_str(), size - 1);
	dst[size - 1] = 0;
}

int Load_Config_Core(const char *Conf_File)
{
	int new_val;

	if (!Ini_Load(Conf_File))
		fprintf(stderr, "no configuration file %s, the defaults are used\n", Conf_File);

	Ini_Get_String("General", "Rom path", ".\\", &Rom_Dir[0], 1024);
	Ini_Get_String("General", "Save path", Rom_Dir, &State_Dir[0], 1024);
	Ini_Get_String("General", "SRAM path", Rom_Dir, &SRAM_Dir[0], 1024);
	Ini_Get_String("General", "BRAM path", Rom_Dir, &BRAM_Dir[0], 1024);
	Ini_Get_String("General", "Movie path", Rom_Dir, &Movie_Dir[0], 1024);

	Ini_Get_String("General", "Genesis Bios", Rom_Dir, &Genesis_Bios[0], 1024);

	Ini_Get_String("General", "USA CD Bios", Rom_Dir, &US_CD_Bios[0], 1024);
	Ini_Get_String("General", "EUROPE CD Bios", Rom_Dir, &EU_CD_Bios[0], 1024);
	Ini_Get_String("General", "JAPAN CD Bios", Rom_Dir, &JA_CD_Bios[0], 1024);

	Ini_Get_String("General", "32X 68000 Bios", Rom_Dir, &_32X_Genesis_Bios[0], 1024);
	Ini_Get_String("General", "32X Master SH2 Bios", Rom_Dir, &_32X_Master_Bios[0], 1024);
	Ini_Get_String("General", "32X Slave SH2 Bios", Rom_Dir, &_32X_Slave_Bios[0], 1024);
	{
		// gens64 (27.12); 28.12: a gens.cfg without the key: the folder of the Genesis BIOS field as written (a
		// relative one stays relative), not Rom_Dir (the last ROM folder, a full path)
		char def[1024];
		const char *s = strrchr(Genesis_Bios, '/'), *t = strrchr(Genesis_Bios, '\\');
		if (t > s)
			s = t;
		if (s)
			snprintf(def, sizeof(def), "%.*s", (int)(s - Genesis_Bios + 1), Genesis_Bios);
		else
			snprintf(def, sizeof(def), "%s", Rom_Dir);
		Ini_Get_String("General", "Paprium Firmware", def, &Paprium_Firmware[0], 1024);
	}

	Intro_Style = Ini_Get_Int("General", "Intro Style", 0); //Modif N. - default to not using the "crazy" intro effect, which used to guzzle more CPU than the actual emulation

	VideoLatencyCompensation = Ini_Get_Int("Graphics", "Video Latency Compensation", 0);
	ScrollAOn = Ini_Get_Int("Graphics", "Scroll A layer", 1);
	ScrollBOn = Ini_Get_Int("Graphics", "Scroll B layer", 1);
	SpriteOn = Ini_Get_Int("Graphics", "Sprites layer", 1);
	Sprite_Over = Ini_Get_Int("Graphics", "Sprite limit", 1);
	Frame_Skip = Ini_Get_Int("Graphics", "Frame skip", -1);

	Sound_Rate = Ini_Get_Int("Sound", "Rate", 44100);

	if (Ini_Get_Int("Sound", "Z80 State", 1)) Z80_State |= 1;
	else Z80_State &= ~1;

	new_val = Ini_Get_Int("Sound", "State", 1);
	if (new_val != Sound_Enable)
	{
		if (Core_Change_Sound())
		{
			YM2612_Enable = Ini_Get_Int("Sound", "YM2612 State", 1);
			PSG_Enable = Ini_Get_Int("Sound", "PSG State", 1);
			DAC_Enable = Ini_Get_Int("Sound", "DAC State", 1);
			PCM_Enable = Ini_Get_Int("Sound", "PCM State", 1);
			PWM_Enable = Ini_Get_Int("Sound", "PWM State", 1);
			CDDA_Enable = Ini_Get_Int("Sound", "CDDA State", 1);
			Datenmeister_Enable = Ini_Get_Int("Sound", "Datenmeister State", 1);
		}
	}
	else
	{
		YM2612_Enable = Ini_Get_Int("Sound", "YM2612 State", 1);
		PSG_Enable = Ini_Get_Int("Sound", "PSG State", 1);
		DAC_Enable = Ini_Get_Int("Sound", "DAC State", 1);
		PCM_Enable = Ini_Get_Int("Sound", "PCM State", 1);
		PWM_Enable = Ini_Get_Int("Sound", "PWM State", 1);
		CDDA_Enable = Ini_Get_Int("Sound", "CDDA State", 1);
		Datenmeister_Enable = Ini_Get_Int("Sound", "Datenmeister State", 1);
	}

	// gens64: YM2612 / DAC High Quality removed (the better sound: another chip, ym_audio.h): always off,
	// so that the YM2612 of Gens in the savestates is the same for everyone
	YM2612_Improv = 0;
	DAC_Improv = 0;
	YM_Audio_Set_Core(Ini_Get_Int("Sound", "YM2612 Core", YM_AUDIO_YMFM));	// the chip heard
	YM2612Vol = (Ini_Get_Int("Sound", "YM2612 Volume", 256) & 0x1FF);
	DACVol = (Ini_Get_Int("Sound", "DAC Volume", 256) & 0x1FF);
	PSGVol = (Ini_Get_Int("Sound", "PSG Volume", 256) & 0x1FF);
	PCMVol = (Ini_Get_Int("Sound", "PCM Volume", 256) & 0x1FF);
	CDDAVol = (Ini_Get_Int("Sound", "CDDA Volume", 256) & 0x1FF);
	PWMVol = (Ini_Get_Int("Sound", "PWM Volume", 256) & 0x1FF);
	DatenmeisterVol = (Ini_Get_Int("Sound", "Datenmeister Volume", 256) & 0x1FF);
	Ini_Get_String("General", "Cache path", "", Cache_Dir, 1024);	// 28.12: the cache folder (paprium_lm.c); gens-fltk fills a default
	Sound_Console_Filter = Ini_Get_Int("Sound", "Console Filter", 0);	// 27.12: 0 off, 1 Mega Drive, 2 Mega Drive 2; 28.12: 3 Minimal
	if (Sound_Console_Filter < 0 || Sound_Console_Filter > 3) Sound_Console_Filter = 0;

	Country = Ini_Get_Int("CPU", "Country", -1);
	Country_Order[0] = Ini_Get_Int("CPU", "Prefered Country 1", 0);
	Country_Order[1] = Ini_Get_Int("CPU", "Prefered Country 2", 1);
	Country_Order[2] = Ini_Get_Int("CPU", "Prefered Country 3", 2);

	SegaCD_Accurate = Ini_Get_Int("CPU", "Perfect synchro between main and sub CPU (Sega CD)", 1);

	M68K_Speed_Setting = Ini_Get_Int("CPU", "68000 Speed", 100); // gens64
	if (M68K_Speed_Setting < 100 || M68K_Speed_Setting > 1300) M68K_Speed_Setting = 100;
	Ram_2MB_Setting = Ini_Get_Int("CPU", "68000 RAM 2MB", 0) ? 1 : 0;
	Gens64_TMSS = Ini_Get_Int("CPU", "TMSS", 0) ? 1 : 0;	// gens64: CPU > TMSS (24.12)
	Paprium_Use_Firmware = Ini_Get_Int("CPU", "Paprium Firmware", 1) ? 1 : 0;	// gens64 (27.12): CPU > Paprium: Little-Man Firmware

	MSH2_Speed = Ini_Get_Int("CPU", "Main SH2 Speed", 100);
	SSH2_Speed = Ini_Get_Int("CPU", "Slave SH2 Speed", 100);

	if (MSH2_Speed < 0) MSH2_Speed = 0;
	if (SSH2_Speed < 0) SSH2_Speed = 0;

	Check_Country_Order();

	Auto_Fix_CS = Ini_Get_Int("Options", "Auto Fix Checksum", 0);
	BRAM_Ex_Size = Ini_Get_Int("Options", "Ram Cart Size", 3);

	if (BRAM_Ex_Size == -1)
	{
		BRAM_Ex_State &= 1;
		BRAM_Ex_Size = 0;
	}
	else BRAM_Ex_State |= 0x100;

	AutoBackupEnabled = Ini_Get_Int("Options", "AutoBackupEnabled", 0);

	Controller_1_Type = Ini_Get_Int("Input", "P1.Type", 1);
	Controller_1B_Type = Ini_Get_Int("Input", "P1B.Type", 0);
	Controller_1C_Type = Ini_Get_Int("Input", "P1C.Type", 0);
	Controller_1D_Type = Ini_Get_Int("Input", "P1D.Type", 0);
	Controller_2_Type = Ini_Get_Int("Input", "P2.Type", 1);
	Controller_2B_Type = Ini_Get_Int("Input", "P2B.Type", 0);
	Controller_2C_Type = Ini_Get_Int("Input", "P2C.Type", 0);
	Controller_2D_Type = Ini_Get_Int("Input", "P2D.Type", 0);

	Make_IO_Table();
	return 1;
}
