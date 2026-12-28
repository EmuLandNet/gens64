// gens64: gens-fltk - Gens on the emulation core gens_core with an interface on FLTK, for Linux and
// Windows (docs/architecture.md). This file: starting the program (Init and WinMain of G_main.cpp, as
// gens-movietest does it), the commands of the menu that act on the emulator, and the emulation loop.
//
//   gens-fltk [rom]
//
// The emulation runs in the main thread, as in Gens.exe: the events of FLTK, one frame, the picture and
// the sound, the wait for the next frame: until the sound queue (fltk_sound.cpp) is short enough, or by
// the clock when the sound is off. gens.cfg is in the current folder (as Gens.exe); gens-fltk writes
// only its own keys into it when it quits (fltk_config.cpp).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#include <ole2.h>	// OleInitialize
#include <direct.h>
#define getcwd(b, n) fl_getcwd(b, n)	// UTF-8 (24.12)
#define PATH_SEP "\\"
#else
#include <unistd.h>
#include <time.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>	// _NSGetExecutablePath (25.12, docs/macos-build.md)
#endif
#define PATH_SEP "/"
#endif

#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#include <FL/fl_ask.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/fl_draw.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/fl_utf8.h>
#include <FL/filename.H>

#include "fltk_gui.h"
#include "host_temp.h"
#include "host_win_utf8.h"
#include "host_archives.h"
#include "ym_audio.h"
#include "gens.h"
#include "Rom.h"
#include "paprium.h"	// 27.12: Paprium_Firmware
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
#include "core_config.h"


static bool running = true;

// ---------------------------------------------------------------------------------------------------
// the commands

// GensLoadRom (G_main.cpp)
// ---- the ROM history and the BIOS files (19.12) ----

// the file of a ROM history entry or a name to open is there ("archive|member": the archive)
static bool rom_file_exists(const char *name)
{
	char path[1024];
	strncpy(path, name, sizeof(path) - 1);
	path[sizeof(path) - 1] = 0;
	char *bar = strchr(path, '|');
	if (bar)
		*bar = 0;
	return path[0] && fl_access(path, 0) == 0;
}

static const char *cfg_file_name(void);

// at the start: the entries whose file was deleted or moved leave the history, and gens.cfg is saved
void Gui_Prune_Rom_History(void)
{
	bool changed = History_Prune();	// fltk_history.cpp
	if (changed && !Gui_Batch)
		Save_Config_Gui(cfg_file_name());
}

// ---- the file choosers (20.12): absolute folders

std::string Gui_Abs_Path(const char *path)
{
	if (!path || !path[0])
		return "";
	std::string p = path;
	bool abs = p[0] == '/' || p[0] == '\\' || (p.size() > 1 && p[1] == ':');
	if (!abs)
	{
		while (p.compare(0, 2, "./") == 0 || p.compare(0, 2, ".\\") == 0)
			p.erase(0, 2);
		p = std::string(Gens_Path) + p;
	}
	std::string out;
	for (size_t i = 0; i < p.size(); i++)
	{
		char c = p[i];
		bool sep = c == '/' || c == '\\';
		// doubled separators out (a UNC path's first two kept)
		if (sep && !out.empty() && (out.back() == '/' || out.back() == '\\') && out.size() > 1)
			continue;
		out += c;
	}
	while (out.size() > 1 && (out.back() == '/' || out.back() == '\\') && !(out.size() == 3 && out[1] == ':'))
		out.pop_back();
	return out;
}

void Gui_Chooser_Start(Fl_Native_File_Chooser &fc, const char *dir, const char *preset)
{
	std::string d = Gui_Abs_Path(dir), name = preset ? preset : "";
	size_t s = name.find_last_of("/\\");
	if (s != std::string::npos)
	{
		d = Gui_Abs_Path(name.substr(0, s + 1).c_str());
		name.erase(0, s + 1);
	}
	if (!d.empty() && fl_filename_isdir(d.c_str()))
		fc.directory(d.c_str());
	if (!name.empty())
		fc.preset_file(name.c_str());
}

// ---- the BIOS files in a folder (20.12): a BIOS field that names a folder (a new configuration:
// data/bios/) takes the file found there, by its CRC32 (32X, TMSS) or its header (Sega CD: "SEGA" at
// 0x100, the region at 0x1F0); the field then names the file (saved in gens.cfg)

static uint32_t crc32_of(const unsigned char *d, size_t n)
{
	static uint32_t t[256];
	if (!t[1])
		for (uint32_t i = 0; i < 256; i++)
		{
			uint32_t c = i;
			for (int k = 0; k < 8; k++)
				c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			t[i] = c;
		}
	uint32_t c = 0xFFFFFFFFu;
	for (size_t i = 0; i < n; i++)
		c = t[(c ^ d[i]) & 0xFF] ^ (c >> 8);
	return c ^ 0xFFFFFFFFu;
}

static bool is_folder(const char *path)
{
	size_t l = strlen(path);
	return l && (path[l - 1] == '/' || path[l - 1] == '\\' || fl_filename_isdir(path));
}

void Gui_Find_Bios(void)
{
	enum { B_TMSS, B_32G, B_32M, B_32S, B_US, B_EU, B_JA, B_PAP, B_N };
	char *field[B_N] = { Genesis_Bios, _32X_Genesis_Bios, _32X_Master_Bios, _32X_Slave_Bios, US_CD_Bios, EU_CD_Bios, JA_CD_Bios, Paprium_Firmware };
	bool changed = false;
	for (int b = 0; b < B_N; b++)
	{
		if (!is_folder(field[b]))
			continue;
		std::string dir = field[b];
		if (dir.back() != '/' && dir.back() != '\\')
			dir += '/';
		dirent **list = NULL;
		int n = fl_filename_list(dir.c_str(), &list, fl_casealphasort);
		for (int i = 0; i < n; i++)
		{
			std::string name = list[i]->d_name;
			if (name.empty() || name.back() == '/' || name[0] == '.')
				continue;
			std::string path = dir + name;
			FILE *f = fl_fopen(path.c_str(), "rb");
			if (!f)
				continue;
			static unsigned char buf[0x40000];
			size_t len = fread(buf, 1, sizeof(buf), f);
			bool more = fgetc(f) != EOF;
			fclose(f);
			if (more || !len)
				continue;
			uint32_t crc = crc32_of(buf, len);
			int kind = -1;
			if (len == 256 && crc == 0x5C12EAE8u) kind = B_32G;
			else if (len == 2048 && crc == 0xDD9C46B8u) kind = B_32M;
			else if (len == 1024 && crc == 0xBFDA1FE5u) kind = B_32S;
			else if (len == 2048 && crc == 0x3F888CF4u) kind = B_TMSS;
			else if (len == 0x40000 && !memcmp(buf, "AFRF", 4))
				kind = B_PAP;	// 27.12: Paprium's Little-Man Firmware (FAFR, 16-bit pairs swapped)
			else if ((len == 0x20000 || len == 0x40000) && !memcmp(buf + 0x100, "SEGA", 4))
				kind = buf[0x1F0] == 'U' ? B_US : buf[0x1F0] == 'E' ? B_EU : buf[0x1F0] == 'J' ? B_JA : -1;
			if (kind == b)
			{
				snprintf(field[b], 1024, "%s", path.c_str());
				changed = true;
				break;
			}
		}
		fl_filename_free_list(&list, n);
	}
	if (changed)
	{
		Options_Paths_Changed();
		if (!Game)	// 28.12: not over a running game (see Gui_Bios_Files)
			Init_Genesis_Bios();
		if (!Gui_Batch)
			Save_Config_Gui(cfg_file_name());
	}
}

// the BIOS files a ROM needs (by its header / extension, without loading it): a missing one is named
// before anything changes (the game running stays); Yes opens Options > BIOS Files
static bool bios_missing(const char *what, const char *path)
{
	if (path[0] && fl_access(path, 0) == 0 && !is_folder(path))
		return false;
	std::string text = tr_fmt("%s not found:\n%s\n\nOpen the BIOS files settings?", tr(what), path[0] ? path : tr("(not set)"));
	if (Core_Ask("Gens", text.c_str(), 1))
		Gui_Bios_Files();
	return true;
}

static bool segacd_bios_ok(void)
{
	// the BIOS used: Country (CPU > Country), auto: the disc's region (Detect_Country_SegaCD); without
	// knowing it here, auto needs at least one of the three (Gens names the missing one when loading)
	switch (Country)
	{
	case 0: case 3: return !bios_missing("Sega CD BIOS (Japan)", JA_CD_Bios);
	case 1: return !bios_missing("Sega CD BIOS (USA)", US_CD_Bios);
	case 2: return !bios_missing("Sega CD BIOS (Europe)", EU_CD_Bios);
	default:
		if ((US_CD_Bios[0] && fl_access(US_CD_Bios, 0) == 0) || (EU_CD_Bios[0] && fl_access(EU_CD_Bios, 0) == 0) ||
			(JA_CD_Bios[0] && fl_access(JA_CD_Bios, 0) == 0))
			return true;
		return !bios_missing("Sega CD BIOS (USA)", US_CD_Bios);
	}
}

bool Gui_Segacd_Bios_Ok(void)
{
	Gui_Find_Bios();
	return segacd_bios_ok();
}

static bool bios_ok_for(const char *name)
{
	Gui_Find_Bios();	// files put in the BIOS folder since
	char path[1024];
	strncpy(path, name, sizeof(path) - 1);
	path[sizeof(path) - 1] = 0;
	if (strchr(path, '|'))
		return true;	// a file in an archive: checked when loading
	const char *dot = strrchr(path, '.');
	if (dot && (!strcasecmp(dot, ".zip") || !strcasecmp(dot, ".7z")))
		return true;
	int sys = Detect_Format(path);
	if (sys < 1)
		return true;
	if ((sys >> 1) == 2)	// 32X
		return !bios_missing("32X 68000 BIOS", _32X_Genesis_Bios) && !bios_missing("32X Master SH2 BIOS", _32X_Master_Bios) &&
			!bios_missing("32X Slave SH2 BIOS", _32X_Slave_Bios);
	if ((sys >> 1) == 3)	// Sega CD
		return segacd_bios_ok();
	return true;
}

// Sega CD without a disc (G_main.cpp: ID_FILES_BOOTCD, there from a CD drive): the BIOS's screen
static void boot_segacd(void)
{
	Gui_Find_Bios();
	if (!segacd_bios_ok())
		return;
	if (MainMovie.File)
		CloseMovieFile(&MainMovie);
	Free_Rom(Game);
	SegaCD_Started = Init_SegaCD(NULL);
	FrameCount = 0;
	LagCount = 0;
	LagCountPersistent = 0;
	frameSearchFrames = -1;
	frameSearchInitialized = false;
	Paused = 0;
	Core_Menu_Changed();
	Gui_Update_Menu();
	Gui_Redraw_Screen();
	if (SegaCD_Started)
	{
		Ram_Tools_Rom_Loaded();
		Netplay_Rom_Opened();
	}
	Debugger_New_Game();
}

// a movie beside the ROM / image (20.12): "<ROM>.gmv" in its folder, or in the same archive, plays at
// once (Options > General: Movie beside the ROM: off / play / read-only, by default read-only); a movie
// recorded from a savestate takes "<ROM>.gst" beside it. Not in netplay, -batch or with -play.
int Movie_Beside_Rom = 2;	// [Options] Movie Beside ROM: 0 off, 1 play, 2 read-only
bool Gui_No_Autoplay = false;

static bool file_there(const std::string &n)
{
	FILE *f = fl_fopen(n.c_str(), "rb");
	if (f)
		fclose(f);
	return f != NULL;
}

static int strcasecmp_ascii(const std::string &a, const std::string &b)
{
	if (a.size() != b.size())
		return 1;
	for (size_t i = 0; i < a.size(); i++)
		if (tolower((unsigned char) a[i]) != tolower((unsigned char) b[i]))
			return 1;
	return 0;
}

// a movie in an archive ("archive|folder/name.gmv") unpacked with its savestate (name.gst, name[GMV].gst) into
// a folder of their own, their names kept (Core_Play_Movie finds the state beside it); "" if not there
std::string Gui_Movie_From_Archive(const char *logical)
{
	std::string l = logical;
	size_t bar = l.find('|');
	if (bar == std::string::npos)
		return "";
	std::string inner = l.substr(bar + 1);
	size_t s = inner.find_last_of("/\\");
	std::string base = s == std::string::npos ? inner : inner.substr(s + 1);
	std::string stem = base.size() > 4 ? base.substr(0, base.size() - 4) : base;
	char physical[1024];
	if (!Core_Obtain_Archive_Member(logical, base.c_str(), physical, "movie-beside"))
		return "";
	std::string folder = Host_Temp_Dir("movie");
	std::string movie = folder + base;
	remove(movie.c_str());
	rename(physical, movie.c_str());
	for (const char *suffix : { ".gst", "[GMV].gst" })
		if (Core_Obtain_Archive_Member(logical, (stem + suffix).c_str(), physical, "movie-beside"))
		{
			std::string state = folder + stem + suffix;
			remove(state.c_str());
			rename(physical, state.c_str());
		}
	Core_Release_Temp_Files("movie-beside", NULL);	// moved: only the records go
	return movie;
}

static void autoplay_movie(void)
{
	if (!Movie_Beside_Rom || Gui_No_Autoplay || Gui_Batch || Netplay_Active() || !Game || !Rom_Logical_Name[0])
		return;
	std::string logical = Rom_Logical_Name, dir = logical.substr(0, logical.find('|'));
	size_t slash = dir.find_last_of("/\\");
	dir = slash == std::string::npos ? "" : dir.substr(0, slash + 1);
	std::string movie = dir + Rom_Name + ".gmv";
	bool from_archive = false;
	if (!file_there(movie))
	{
		// in the archive of the ROM: <ROM>.gmv, or the only .gmv there whatever its name (24.12)
		size_t bar = logical.find('|');
		if (bar == std::string::npos)
			return;
		std::string archive = logical.substr(0, bar), inner = logical.substr(bar + 1), found;
		size_t is = inner.find_last_of("/\\");
		std::string folder = is == std::string::npos ? "" : inner.substr(0, is + 1);
		std::vector<std::string> names;
		Host_Archive_List(archive.c_str(), names);
		int gmvs = 0;
		std::string want = folder + Rom_Name + ".gmv";
		for (const std::string &n : names)
		{
			if (n.size() < 4 || strcasecmp_ascii(n.substr(n.size() - 4), ".gmv"))
				continue;
			gmvs++;
			if (!strcasecmp_ascii(n, want))
			{
				found = n;
				gmvs = 1;
				break;
			}
			found = n;
		}
		if (gmvs != 1)
			return;
		movie = Gui_Movie_From_Archive((archive + "|" + found).c_str());
		if (movie.empty())
			return;
		from_archive = true;
	}
	const char *error = Core_Play_Movie(movie.c_str());
	if (error)
	{
		Gui_Info(error, 4000, false);
		return;
	}
	BeginMoviePlayback();
	if (Movie_Beside_Rom == 1 && !from_archive && MainMovie.ReadOnly != 2)
		MainMovie.ReadOnly = 0;	// "play": read + write (an archive's movie: read-only anyway)
	size_t ms = movie.find_last_of("/\\");
	Gui_Info(tr_fmt("Movie beside the ROM: %s", (ms == std::string::npos ? movie : movie.substr(ms + 1)).c_str()).c_str(), 3000, false);
	Gui_Update_Menu();
}

int Gui_Open_Rom(const char *name)
{
	char chosen[1024];
	if (!name)
	{
		Fl_Native_File_Chooser fc;
		// File > Load Content (24.12, as RetroArch): ROMs and disc images in one chooser
		fc.title(tr("Load Content"));
		fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
		fc.filter(tr_filter("Genesis / 32X / Sega CD\t*.{bin,smd,gen,md,32x,iso,cue,chd,raw,zip,7z}\nAll files\t*").c_str());
		Gui_Chooser_Start(fc, Rom_Dir, NULL);
		if (fc.show() != 0)
			return 0;
		strncpy(chosen, fc.filename(), sizeof(chosen) - 1);
		chosen[sizeof(chosen) - 1] = 0;
		name = chosen;
	}
	if (!rom_file_exists(name))
	{
		// gens64: a deleted / moved file (the history, a script, a dropped name): said, and out of the history
		Gui_Info(tr_fmt("File not found: %s", name).c_str(), 5000, true);
		if (History_Remove(name))
		{
			if (!Gui_Batch)
				Save_Config_Gui(cfg_file_name());
			Gui_Update_Menu();
		}
		return 0;
	}
	if (!bios_ok_for(name))
		return 0;
	return Gui_Rom_Opened(Pre_Load_Rom(NULL, name), true);
}

// after a ROM / CD was loaded (Open ROM, Open ROM + CD): the counters, the menu, the tools
int Gui_Rom_Opened(int loaded, bool autoplay)
{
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
	if (loaded > 0)
	{
		Ram_Tools_Rom_Loaded();
		History_Add_Current();	// before Netplay_Rom_Opened: the netplay window shows it
		Netplay_Rom_Opened();
	}
	Debugger_New_Game();
	if (loaded > 0 && autoplay)
		autoplay_movie();
	return loaded;
}

// ID_FILES_CLOSEROM (G_main.cpp)
void Gui_Close_Rom(void)
{
	if (!Game)
		return;
	if (MainMovie.File)
		CloseMovieFile(&MainMovie);
	Debug = 0;
	Video_Intro_Seed();	// the last frame fades into the intro effect, as in Gens.exe
	memset(MD_Screen32, 0, sizeof(MD_Screen32));	// 20.12: no ghost of it before the first frame of the next game
	Free_Rom(Game);
	Core_Release_Temp_Files("rom", NULL);
	Core_Release_Temp_Files("bios", NULL);
	Paused = 0;
	Sound_Out_Clear();
	Gui_Update_Menu();
	Gui_Redraw_Screen();
}

// ID_FILES_OPENCLOSECD (G_main.cpp, Change_CD of cd_sys.c): the tray of the Sega CD opens (the disc taken
// out) or closes (a disc chosen: Core_Choose_CD_Image; none: it stays open). 25.12: not in netplay (the other
// side has no such disc); a movie does not record the swap, so it is stopped first (asked; Gens.exe closed it)
void Gui_CD_Tray(void)
{
	if (!Game || !SegaCD_Started || Netplay_Active())
		return;
	if (MainMovie.File)
	{
		if (fl_choice("%s", tr("Cancel"), tr("Stop the movie"), NULL,
			tr("Disc swaps are not recorded in movies: the movie will be stopped.")) != 1)
			return;
		CloseMovieFile(&MainMovie);
		MainMovie.Status = 0;
	}
	bool was_open = SCD.Status_CDD == TRAY_OPEN;
	Change_CD();
	FrameCount = 0;	// as Gens.exe
	LagCount = 0;
	LagCountPersistent = 0;
	frameSearchFrames = -1;
	frameSearchInitialized = false;
	Sound_Out_Clear();
	if (SCD.Status_CDD == TRAY_OPEN)
		Core_Info(tr(was_open ? "No disc: the tray stays open" : "CD tray opened"));
	else
		Core_Info(tr("Disc changed: tray closed"));
	Gui_Update_Menu();
}

// ID_CPU_RESET (G_main.cpp)
void TruncateMovieToFrameCount();	// save.cpp

// 28.12: CPU > Hard Reset, a power-on (Reset_Genesis: the RAM cleared, the ROM as loaded, the cartridge's chips on
// again). With a movie (option "Close the movie on reset" off): the movie from its beginning, as Gens RR (the frame
// counter 0, the frames written from 0 on); now honestly: recording, the movie is cut to 0 frames (the old take's
// tail went on), and a movie that starts from a savestate loads it (a power-on did not give its start)
void Gui_Hard_Reset(void)
{
	if (!Game)
		return;
	if (MainMovie.File && AutoCloseMovieReset)	// 24.12: its own option (was AutoCloseMovie, also at the end)
	{
		CloseMovieFile(&MainMovie);
		MainMovie.Status = 0;
	}
	if (MainMovie.Status == MOVIE_RECORDING && !AutoCloseMovieReset && MainMovie.ReadOnly)
		MainMovie.Status = MOVIE_PLAYING;
	bool recording = MainMovie.Status == MOVIE_RECORDING;
	if (MainMovie.Status && MainMovie.StateRequired && MainMovie.StateName[0])
	{
		// the movie's savestate is its beginning (Load_State cuts a recording to the state's frame, 0)
		extern bool g_disableStatestateWarnings;
		g_disableStatestateWarnings = true;	// 28.12: the movie's own start state: no desync warning
		int loaded = Load_State(MainMovie.StateName);
		g_disableStatestateWarnings = false;
		if (loaded)
		{
			Gui_Info(recording ? tr("Recording started over") : tr("The movie from its beginning"), 2500, true);
			Core_Lua_Event(0);
			return;
		}
	}
	if (Genesis_Started)
		Reset_Genesis();
	else if (_32X_Started && !SegaCD_Started)
		Reset_32X();
	else if (SegaCD_Started)
		Reset_SegaCD();
	FrameCount = 0;
	LagCount = 0;
	LagCountPersistent = 0;
	frameSearchFrames = -1;
	frameSearchInitialized = false;
	if (recording && MainMovie.File)
	{
		Track1_FrameCount = Track2_FrameCount = Track3_FrameCount = 0;
		TruncateMovieToFrameCount();	// save.cpp: the movie's frames from 0 (the old take's tail gone)
		Gui_Info(tr("Recording started over"), 2500, true);
	}
	else if (Genesis_Started)
		Core_Info_L("Genesis reseted", "Genesis reset");
	else if (_32X_Started && !SegaCD_Started)
		Core_Info_L("32X reseted", "32X reset");
	else if (SegaCD_Started)
		Core_Info_L("SegaCD reseted", "SegaCD reset");
	Core_Lua_Event(0);	// LUACALL_ONSTART: no Lua yet
}

// 28.12: CPU > Reset, the console's Reset button (Soft_Reset_Console, Gens.cpp): the 68000, the Z80 and the YM2612;
// the RAM and the VDP stay. A movie is closed (GMV holds no reset), as with the resets of one CPU. Netplay: for all
void Gui_Soft_Reset(bool from_net)
{
	if (!Game)
		return;
	if (!from_net && Netplay_Reset(false))
		return;
	if (MainMovie.File)
		CloseMovieFile(&MainMovie);
	MainMovie.Status = 0;
	Soft_Reset_Console();
	Core_Info_L("Reset", "Reset");
	Gui_Update_Menu();
}

// 28.12: Tools > Clear SRAM and BRAM...: the game's save files deleted (save.cpp) and a power-on (the ROM in memory,
// not read from the disk)
void Gui_Clear_Saves(void)
{
	if (!Game || Netplay_Active() || MainMovie.Status)
		return;
	const char *what = SegaCD_Started ? tr("Delete the save files of this game (SRAM and the Sega CD's Backup RAM) and "
		"start it again?\nThe saves are lost.") : tr("Delete the save file of this game (SRAM) and start it again?\n"
		"The saves are lost.");
	if (fl_choice("%s", tr("Cancel"), tr("Delete"), NULL, what) != 1)
		return;
	int n = Clear_Game_Saves();
	Gui_Hard_Reset();
	Gui_Info(n < 0 ? tr("A save file could not be deleted") : tr("Saves cleared, the game started again"), 3000, n < 0);
}

// full screen: paused while its menu is shown (Gui_Menu_Pause); the pause of the user is kept
static bool menu_paused = false;

// ID_EMULATION_PAUSED (G_main.cpp)
static void toggle_pause(void)
{
	if (!Game)
		return;
	if (menu_paused)
	{
		menu_paused = false;	// Pause chosen in the menu that paused it: stays paused
		Core_Info_L("Emulation paused", "Emulation paused");
		Gui_Update_Menu();
		return;
	}
	if (Paused)
	{
		Paused = 0;
		Core_Info_L("Emulation resumed", "Emulation resumed");
	}
	else
	{
		Paused = 1;
		Core_Info_L("Emulation paused", "Emulation paused");
		Core_Pause_Screen();
		Sound_Out_Clear();
	}
	Gui_Update_Menu();
}

bool Gui_Paused(void) { return Paused != 0; }

void Gui_Menu_Pause(bool on)
{
	if (on)
	{
		if (!Game || Paused || Netplay_Active())	// netplay: no pause
			return;
		Paused = 1;
		menu_paused = true;
		Sound_Out_Clear();
	}
	else if (menu_paused)
	{
		menu_paused = false;
		if (Paused)
			Paused = 0;
	}
}

static bool fast_forward_toggle;	// Shift+Tab (TurboToggle)
bool Gui_Fast_Forward_Toggled(void) { return fast_forward_toggle; }

// ---- savestates (G_main.cpp: Set_Current_State, ID_FILES_SAVESTATE / LOADSTATE ...) ----

void Gui_Set_State_Slot(int slot, bool message)
{
	Current_State = slot;
	if (message)
	{
		char text[64];
		FILE *f = Get_State_File();
		if (f)
		{
			fclose(f);
			sprintf(text, tr("SLOT %d [OCCUPIED]"), Current_State);
		}
		else
			sprintf(text, tr("SLOT %d [EMPTY]"), Current_State);
		Core_Info(text);
	}
	Gui_Update_Menu();
}

void Gui_Save_State(int slot)
{
	if (!Game)
		return;
	if (slot >= 0)
		Current_State = slot;	// Set_Current_State(.., false, false)
	char name[1024] = { 0 };
	Get_State_File_Name(name);
	Save_State(name);
	Gui_Update_Menu();
}

void Gui_Load_State(int slot)
{
	if (!Game)
		return;
	if (slot >= 0)
		Current_State = slot;
	char name[1024] = { 0 };
	Get_State_File_Name(name);
	if (Netplay_Load_State_File(name))	// netplay: for all
		return;
	Load_State(name);
	Gui_Update_Menu();
	Gui_Redraw_Screen();
}

// File > Load BRAM... / Save BRAM As... (20.12): the Backup RAM of the Sega CD (the 8 KB of the system
// and the cart, if on) from / to a .brm; after a load the game's own file is still the one written
static void bram_file(bool save)
{
	if (!Game || !SegaCD_Started)
		return;
	if (!save && (Netplay_Active() || MainMovie.Status == MOVIE_RECORDING || MainMovie.Status == MOVIE_PLAYING))
	{
		Gui_Info(tr("Not with a movie or in netplay"), 2500, false);
		return;
	}
	Fl_Native_File_Chooser fc;
	fc.title(save ? tr("Save BRAM As") : tr("Load BRAM"));
	fc.type(save ? Fl_Native_File_Chooser::BROWSE_SAVE_FILE : Fl_Native_File_Chooser::BROWSE_FILE);
	fc.filter(tr_filter("Backup RAM\t*.brm\nAll Files\t*").c_str());
	if (save)
		fc.options(Fl_Native_File_Chooser::SAVEAS_CONFIRM | Fl_Native_File_Chooser::USE_FILTER_EXT);
	Gui_Chooser_Start(fc, BRAM_Dir, save ? (std::string(Rom_Name) + ".brm").c_str() : NULL);
	Sound_Out_Clear();
	if (fc.show() != 0)
		return;
	if (save)
		Save_BRAM_File(fc.filename());
	else
	{
		Format_Backup_Ram();
		Load_BRAM_File(fc.filename());
	}
}

static void state_as(bool save)
{
	if (!Game)
		return;
	Fl_Native_File_Chooser fc;
	fc.title(save ? tr("Save state") : tr("Load state"));
	fc.type(save ? Fl_Native_File_Chooser::BROWSE_SAVE_FILE : Fl_Native_File_Chooser::BROWSE_FILE);
	fc.filter(tr_filter("State Files\t*.{gs0,gs1,gs2,gs3,gs4,gs5,gs6,gs7,gs8,gs9,gst}\nAll Files\t*").c_str());
	if (save)
		fc.options(Fl_Native_File_Chooser::SAVEAS_CONFIRM);
	Gui_Chooser_Start(fc, State_Dir, NULL);
	Sound_Out_Clear();
	if (fc.show() != 0)
		return;
	char name[1024];
	strncpy(name, fc.filename(), sizeof(name) - 1);
	name[sizeof(name) - 1] = 0;
	if (save)
		Save_State(name);
	else if (!Netplay_Load_State_File(name))
	{
		Load_State(name);
		Gui_Redraw_Screen();
	}
}

// ---- sound (G_main.cpp: Change_Sample_Rate, Change_Sound_Stereo) ----

void Gui_Set_Sound_Rate(int rate)
{
	Sound_Rate = rate;
	char text[64];
	sprintf(text, tr("Sound rate set to %d"), rate);
	Core_Info(text);
	if (Sound_Enable)
	{
		unsigned char Reg_1[0x200];
		PSG_Save_State();
		YM2612_Save(Reg_1);
		Sound_Out_Close();
		Sound_Enable = 0;
		YM_Audio_Hold(1);	// the YM2612 heard goes on
		YM2612_Init((CPU_Mode ? CLOCK_PAL : CLOCK_NTSC) / 7, Sound_Rate, YM2612_Improv);
		PSG_Init((CPU_Mode ? CLOCK_PAL : CLOCK_NTSC) / 15, Sound_Rate);
		if (SegaCD_Started)
			Set_Rate_PCM(Sound_Rate);
		YM2612_Restore(Reg_1);
		YM_Audio_Hold(0);
		PSG_Restore_State();
		Sound_Set_Tables();	// Init_Sound
		if (!Sound_Out_Open())
			if (!Gui_Batch) fprintf(stderr, "gens-fltk: no sound output: %s\n", Sound_Out_Error());
		Sound_Enable = 1;
	}
	Gui_Update_Menu();
}

// 28.12: Sound > Latency: the queue at once, the device's buffer with the output opened again
void Gui_Set_Sound_Latency(int n)
{
	Sound_Latency = n >= 1 && n <= 3 ? n : 2;
	if (Sound_Enable && Sound_Out_Active())
		Sound_Out_Open();
	Gui_Info(tr_fmt(Sound_Latency == 1 ? "Sound latency: %d frame" : "Sound latency: %d frames", Sound_Latency).c_str(), 2000, true);
	Gui_Update_Menu();
}

static void sound_stereo(void)
{
	Sound_Stereo = !Sound_Stereo;
	Core_Info_L(Sound_Stereo ? "Stereo sound" : "Mono sound", Sound_Stereo ? "Stereo sound" : "Mono sound");
	if (Sound_Enable && Sound_Out_Active())
		Sound_Out_Open();	// the output with the new number of channels (the chips do not change)
	Gui_Update_Menu();
}

bool Gui_Running(void) { return running; }

void Gui_Command(int command)
{
	if (command == GUI_HARD_RESET && Netplay_Reset(true))
		return;	// netplay: for all
	if (command == GUI_PAUSE && Netplay_Active())
	{
		// 20.12: the host pauses netplay for all
		if (!Netplay_Toggle_Pause())
			Gui_Info("Only the host pauses netplay", 2500, false);
		return;
	}
	if (Netplay_Active() && ((Netplay_Settings_Locked() && (command == GUI_GAME_GENIE || command == GUI_SOUND_ENABLE ||
		command == GUI_SPRITE_LIMIT || command == GUI_PLAY_MOVIE ||	/* recording: fltk_movie.cpp (20.12) */
		command == GUI_WATCH_FROM_BEGINNING || command == GUI_RESUME_RECORD))))
	{
		Gui_Info("Not in netplay", 2500, false);
		return;
	}
	if (command == GUI_OPEN_RECENT_MOVIE)
	{
		Gui_Open_Recent_Movie(0);
		return;
	}
	if (command >= GUI_MOVIE_FIRST && command <= GUI_MOVIE_LAST)
	{
		Gui_Movie_Command(command);
		return;
	}
	if (command == GUI_NETPLAY)
	{
		Gui_Netplay_Window();
		return;
	}
	if (command >= GUI_RECORD_TOGGLE && command <= GUI_WAV_DUMP)
	{
		Gui_Record_Command(command);
		return;
	}
	if (command == GUI_TRACE || command == GUI_HOOK_RAM)
	{
		Gui_Tracer_Command(command);
		return;
	}
	if (command >= GUI_LUA_NEW && command <= GUI_LUA_LAST)
	{
		Gui_Lua_Command(command);
		return;
	}
	if (command >= GUI_SLOW_MODE && command <= GUI_TAS_LAST)
	{
		Gui_Tas_Command(command);
		return;
	}
	if (command >= GUI_FULL_SCREEN && command <= GUI_GRAPHICS_LAST)
	{
		Gui_Graphics_Command(command);
		return;
	}
	if (command >= GUI_PINK_BG && command <= GUI_RIPPING_RESET)
	{
		Gui_Ripping_Command(command);
		return;
	}
	if (command >= GUI_LAYER_FIRST && command < GUI_LAYER_FIRST + 50)
	{
		Gui_Layer_Toggle(command - GUI_LAYER_FIRST);
		return;
	}
	if (command >= GUI_LATENCY_FIRST && command < GUI_LATENCY_FIRST + 5)
	{
		Gui_Set_Latency(command - GUI_LATENCY_FIRST);
		return;
	}
	switch (command)
	{
	case GUI_OPEN_ROM: Gui_Open_Rom(NULL); break;
	case GUI_CLOSE_ROM: Gui_Close_Rom(); break;
	case GUI_BOOT_SEGACD: boot_segacd(); break;
	case GUI_CD_TRAY: Gui_CD_Tray(); break;
	case GUI_LOAD_BRAM: bram_file(false); break;
	case GUI_SAVE_BRAM_AS: bram_file(true); break;
	case GUI_OPEN_RECENT_ROM: History_Open(0); break;
	case GUI_CLEAR_ROM_HISTORY:
		History_Clear();	// netplay's ids too
		Gui_Update_Menu();
		break;
	case GUI_QUIT:
		if (Ram_Tools_Ask_Save())	// the watches changed: save them? (Cancel: no quitting)
		{
			running = false;
			Lua_Quit();	// the scripts end (their frame advance loops too)
		}
		break;
	case GUI_RAM_SEARCH: Gui_Ram_Search(); break;
	case GUI_RAM_WATCH: Gui_Ram_Watch(); break;
	case GUI_RAM_DUMP: Gui_Ram_Dump(); break;
	case GUI_VDP_RAM: Gui_Vdp_Ram(); break;
	case GUI_VDP_SPRITES: Gui_Vdp_Sprites(); break;
	case GUI_M68K_DEBUG: Gui_M68k_Debug(); break;
	case GUI_GAME_GENIE: Gui_Game_Genie(); break;
	case GUI_Z80_DEBUG: Gui_Z80_Debug(); break;
	case GUI_HARD_RESET: Gui_Hard_Reset(); break;
	case GUI_SOFT_RESET: Gui_Soft_Reset(false); break;
	case GUI_CLEAR_SAVES: Gui_Clear_Saves(); break;
	case GUI_RELOAD_CONTENT:
		if (Game && !Netplay_Active())
			History_Open(0);	// 28.12: the current content is the history's first
		break;
	case GUI_PAUSE: toggle_pause(); break;
	case GUI_TOGGLE_FAST_FORWARD: fast_forward_toggle = !fast_forward_toggle; break;
	case GUI_SAVE_STATE_AS: state_as(true); break;
	case GUI_LOAD_STATE_AS: state_as(false); break;
	case GUI_NEXT_SLOT: Gui_Set_State_Slot((Current_State + 1) % 10, true); break;
	case GUI_PREVIOUS_SLOT: Gui_Set_State_Slot((Current_State + 9) % 10, true); break;
	case GUI_SOUND_ENABLE: Core_Change_Sound(); Gui_Update_Menu(); break;
	case GUI_SOUND_STEREO: sound_stereo(); break;
	case GUI_SOUND_MUTE:
		// 24.12: only the speakers (netplay too: the emulation is the same)
		Sound_Mute = !Sound_Mute;
		Core_Info_L(Sound_Mute ? "Sound muted" : "Sound unmuted", Sound_Mute ? "Sound muted" : "Sound unmuted");
		Gui_Update_Menu();
		break;
	}
}

// ---------------------------------------------------------------------------------------------------
// starting

// the paths of gens.cfg are written for Windows (".\\", "C:\\..."): on other systems the backslashes
// become slashes, so the files land where Gens.exe would put them; a path on a drive of Windows ("G:\\...",
// a gens.cfg brought from Windows) becomes the default: the current folder for a folder, none for a file
void Gui_Unix_Path(char *p, bool dir)
{
#ifndef _WIN32
	if (((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':')
	{
		strcpy(p, dir ? "./" : "");
		return;
	}
	for (; *p; p++)
		if (*p == '\\')
			*p = '/';
#endif
}

static char cfg_name[1100];
const char *Gui_Config_Name(void) { return cfg_name; }
static const char *cfg_file_name(void) { return cfg_name; }

// a configuration file: gens.cfg at the start, Options > Load Config, a dropped .cfg (Load_Config of
// win32_config.cpp); false if the file cannot be read
bool Gui_Load_Config(const char *name)
{
	if (FILE *f = fopen(name, "rb"))
		fclose(f);
	else if (strcmp(name, cfg_name))
		return false;	// gens.cfg itself may be missing: the defaults
	// the sound output first: Load_Config_Core turns the sound on (Core_Change_Sound) with them
	Ini_Load(name);
	Sound_Stereo = Ini_Get_Int("Sound", "Stereo", 1);
	Load_Config_Core(name);
	char *dirs[] = { Rom_Dir, State_Dir, SRAM_Dir, BRAM_Dir, Movie_Dir };
	char *files[] = { Genesis_Bios, US_CD_Bios, EU_CD_Bios, JA_CD_Bios, _32X_Genesis_Bios, _32X_Master_Bios,
		_32X_Slave_Bios };
	for (char *p : dirs)
		Gui_Unix_Path(p, true);
	for (char *p : files)
		Gui_Unix_Path(p, false);
	Load_Config_Gui(name);	// the colours of the picture, sound output, slot, ROM history, hotkeys, look
	Gui_Update_Menu();
	Gui_Redraw_Screen();
	return true;
}

// ---------------------------------------------------------------------------------------------------
// where gens.cfg is (20.12). Linux: ~/.config/gens64/gens.cfg, then beside the program, then in the
// current folder (as before); none: beside the program if it can be written there (a question: there or
// ~/.config/gens64), otherwise ~/.config/gens64 — the data then in ~/.local/share/gens64 (XDG). Windows:
// beside the program (then the current folder). A new gens.cfg gets the folders of the data. -batch (the
// tests): the current folder, as before. The program works in the folder of gens.cfg (relative paths).

std::string Gui_Program_Dir(void)
{
	char path[2048] = "";
#ifdef _WIN32
	wchar_t wpath[2048] = L"";
	GetModuleFileNameW(NULL, wpath, 2047);
	Host_Wide_To_Utf8(wpath, path, sizeof(path));	// UTF-8: a folder with Cyrillic letters (24.12)
	for (char *p = path; *p; p++)
		if (*p == '\\')
			*p = '/';
#elif defined(__APPLE__)
	// macOS: the executable (Gens64.app/Contents/MacOS/... in the application bundle), links resolved
	char raw[2048];
	uint32_t size = sizeof(raw);
	if (_NSGetExecutablePath(raw, &size) != 0 || !realpath(raw, path))
		path[0] = 0;
#else
	ssize_t n = readlink("/proc/self/exe", path, sizeof(path) - 1);
	path[n > 0 ? n : 0] = 0;
#endif
	std::string s = path;
	size_t p = s.find_last_of('/');
	return p == std::string::npos ? std::string("./") : s.substr(0, p + 1);
}

static std::string new_data_dir;	// a new gens.cfg: the data folder ("data/" beside, or ~/.local/share/gens64/)

static bool cfg_there(const std::string &dir)
{
	return fl_access((dir + "gens.cfg").c_str(), 0) == 0;
}

static bool dir_writable(const std::string &dir)
{
	std::string probe = dir + ".gens64-write-test";
	FILE *f = fl_fopen(probe.c_str(), "wb");
	if (!f)
		return false;
	fclose(f);
	remove(probe.c_str());
	return true;
}

static void use_config_dir(const std::string &dir)
{
	snprintf(Gens_Path, sizeof(Gens_Path), "%s", dir.c_str());
	snprintf(cfg_name, sizeof(cfg_name), "%sgens.cfg", Gens_Path);
	Core_Chdir(Gens_Path);	// the relative paths of gens.cfg ("data/states/") from there
}

#ifndef _WIN32
// The first start (20.12): where to keep gens.cfg and the data. 0 beside the program (portable),
// 1 the home folder (XDG), -1 nothing (the window closed, Exit).
static std::string home_short(const std::string &path, const std::string &home)
{
	if (home.size() > 1 && path.compare(0, home.size() + 1, home + "/") == 0)
		return "~" + path.substr(home.size());
	return path;
}

static int place_result;
static void place_cb(Fl_Widget *w, void *v)
{
	place_result = (int)(intptr_t)v;
	w->window()->hide();
}

static int config_place_dialog(const std::string &exe, const std::string &cfg, const std::string &data,
	const std::string &home)
{
	static std::string q, t1, t2;
	q = tr("Where to keep the settings and data of the emulator?");
	t1 = tr_fmt("Everything in the folder of the program:\n%s\ngens.cfg and data/ (saves, movies, videos...)",
		home_short(exe, home).c_str());
	t2 = tr_fmt("%s - settings\n%s - saves, movies, videos...",
		home_short(cfg, home).c_str(), home_short(data, home).c_str());
	const int bw = 170, tx = 15 + bw + 15;
	int w1 = 0, h1 = 0, w2 = 0, h2 = 0, wq = 0, hq = 0;
	fl_font(FL_HELVETICA, 14);
	fl_measure(t1.c_str(), w1, h1, 0);
	fl_measure(t2.c_str(), w2, h2, 0);
	fl_font(FL_HELVETICA_BOLD, 15);
	fl_measure(q.c_str(), wq, hq, 0);
	int W = tx + (w1 > w2 ? w1 : w2) + 40;
	if (W < wq + 40) W = wq + 40;
	if (W < 520) W = 520;
	int y1 = 55, y2 = y1 + h1 + 25, H = y2 + h2 + 70;

	Fl_Window win(W, H, "Gens64");
	Fl_Box *bq = new Fl_Box(15, 12, W - 30, 28, q.c_str());
	bq->labelfont(FL_HELVETICA_BOLD);
	bq->labelsize(15);
	bq->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	Fl_Button *b1 = new Fl_Button(15, y1 + (h1 - 34) / 2, bw, 34, tr("Portable"));
	b1->callback(place_cb, (void *)0);
	Fl_Box *d1 = new Fl_Box(tx, y1, W - tx - 15, h1, t1.c_str());
	d1->labelsize(14);
	d1->align(FL_ALIGN_LEFT | FL_ALIGN_TOP | FL_ALIGN_INSIDE);
	Fl_Return_Button *b2 = new Fl_Return_Button(15, y2 + (h2 - 34) / 2, bw, 34, tr("Home folder"));
	b2->callback(place_cb, (void *)1);
	Fl_Box *d2 = new Fl_Box(tx, y2, W - tx - 15, h2, t2.c_str());
	d2->labelsize(14);
	d2->align(FL_ALIGN_LEFT | FL_ALIGN_TOP | FL_ALIGN_INSIDE);
	Fl_Button *bx = new Fl_Button(W - 15 - 100, H - 15 - 30, 100, 30, tr("Exit"));
	bx->callback(place_cb, (void *)-1);
	win.callback(place_cb, (void *)-1);	// the close box, Escape
	win.end();
	win.set_modal();
	place_result = -1;
	win.show();
	b2->take_focus();
	while (win.shown())
		Fl::wait();
	return place_result;
}
#endif

static bool choose_config(void)
{
	char cwd_buf[1000];
	if (!getcwd(cwd_buf, sizeof(cwd_buf)))
		strcpy(cwd_buf, ".");
	std::string cwd = std::string(cwd_buf) + PATH_SEP;
	if (Gui_Batch)
	{
		use_config_dir(cwd);
		return false;
	}
	std::string exe = Gui_Program_Dir();
#ifdef __APPLE__
	// macOS (25.12): ~/Library/Application Support/Gens64 (gens.cfg and the data folders), as the programs of
	// the Mac; portable: a gens.cfg beside the program (a build outside a bundle) or beside Gens64.app (the
	// application bundle is read-only and signed: nothing is written into it). No question at the first start.
	{
		const char *home = getenv("HOME");
		std::string user = std::string(home && *home ? home : ".") + "/Library/Application Support/Gens64/";
		std::string app;	// the folder of Gens64.app
		size_t b = exe.find(".app/Contents/MacOS/");
		if (b != std::string::npos)
		{
			size_t s = exe.rfind('/', b);
			app = s == std::string::npos ? std::string("./") : exe.substr(0, s + 1);
		}
		std::string portable = app.empty() ? exe : app;
		if (cfg_there(portable))
		{
			use_config_dir(portable);
			return false;
		}
		if (cfg_there(user))
		{
			use_config_dir(user);
			return false;
		}
		fl_make_path(user.c_str());
		use_config_dir(user);
		new_data_dir = user;
		return true;
	}
#endif
#ifndef _WIN32
	const char *xc = getenv("XDG_CONFIG_HOME"), *xd = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
	std::string home_s = home && *home ? home : ".";
	std::string user_cfg = (xc && *xc ? std::string(xc) : home_s + "/.config") + "/gens64/";
	std::string user_data = (xd && *xd ? std::string(xd) : home_s + "/.local/share") + "/gens64/";
	if (cfg_there(user_cfg))
	{
		use_config_dir(user_cfg);
		return false;
	}
#endif
	if (cfg_there(exe))
	{
		use_config_dir(exe);
		return false;
	}
	if (cfg_there(cwd))
	{
		use_config_dir(cwd);
		return false;
	}
#ifndef _WIN32
	bool beside = false;
	if (dir_writable(exe))
	{
		// gens.cfg not read yet: the system's language and theme for the question (the defaults of a new gens.cfg)
		Lang_Set(LANG_SYSTEM);
		Theme_Set_Scheme("gtk+");
		Theme_Set_Mode(THEME_SYSTEM);
		int r = config_place_dialog(exe, user_cfg, user_data, home_s);
		if (r < 0)
			exit(0);
		beside = r == 0;
	}
	if (!beside)
	{
		fl_make_path(user_cfg.c_str());
		use_config_dir(user_cfg);
		new_data_dir = user_data;
		return true;
	}
#endif
	use_config_dir(exe);
	new_data_dir = "data/";
	return true;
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
	bool new_config = choose_config();	// Gens_Path (the folder of gens.cfg), cfg_name

	MSH2_Init();
	SSH2_Init();
	M68K_Init();
	S68K_Init();
	Z80_Init();
	YM2612_Init(CLOCK_NTSC / 7, Sound_Rate, YM2612_Improv);
	PSG_Init(CLOCK_NTSC / 15, Sound_Rate);
	PWM_Init();

	Gui_Load_Config(cfg_name);
	if (new_config)
	{
		// a new gens.cfg: the folders of the data and their paths (20.12), saved at once
		Options_Default_Dirs(new_data_dir.c_str());
		Save_Config_Gui(cfg_name);
	}

	Init_CD_Driver();
	Init_Tab();
	Gui_Find_Bios();
	Init_Genesis_Bios();
	Gui_Prune_Rom_History();	// gens64: deleted / moved ROMs leave the history (gens.cfg saved)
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

// the frame advance key (Check_Skip_Key of G_dinput.cpp): a press, then held: again after 0.3 s, then
// every Frame Advance Delay Factor * 5 ms. The first press while running only pauses.
static bool frame_advance_due(void)
{
	static bool pressed;
	static double first, last;
	bool held = Game && Hotkeys_Held(HOTKEY_FRAME_ADVANCE);
	if (!held)
	{
		pressed = false;
		return false;
	}
	double t = now_s();
	if (!pressed)
	{
		pressed = true;
		first = last = t;
		return true;
	}
	if (t - first >= 0.3 && t - last >= Frame_Advance_Delay * 0.005)
	{
		last = t;
		return true;
	}
	return false;
}

bool Gui_Batch = false;

// one pass of the main loop (Step_Gens_MainLoop of Gens.exe): the events, the keys, then a frame when it
// is due. Lua runs it from inside its scripts (gens.frameadvance, gens.wait): allow_emulate false only
// says when a frame would be due (the script emulates it itself), allow_sleep false does not wait.
// true: a frame was emulated (or was due).
static double main_next;	// the time of the next frame without sound output
static int main_skipped;	// fast forward: frames since the last one drawn

bool Gui_Main_Loop_Step(bool allow_sleep, bool allow_emulate)
{
	double &next = main_next;
	if (MustUpdateMenu)	// the core changed something the menu shows (a movie ended, ...)
	{
		MustUpdateMenu = 0;
		Gui_Update_Menu();
	}
	Idle_Inhibit_Update(Game && !Paused);	// the screen does not go dark with a joypad (fltk_idle.cpp)
	if (Netplay_Active())	// netplay: the server sets the pace (fltk_netplay.cpp)
	{
		Netplay_Step(allow_sleep);
		return true;
	}
	if (Gui_Batch && Game && !Paused)
	{
		// -batch: every frame drawn, no waiting, no sound output; the core ends the program at the
		// end of the movie or at -stopframe (hashlog.cpp)
		Fl::check();
		if (!allow_emulate)
			return true;
		Core_Emulate_Frame(1);
		Sound_Out_Frame(false);
		Gui_Redraw_Screen();
		return true;
	}
	if (Game && Gui_Vgm_Playing())
		Gui_Stop_Vgm(true);	// a ROM opened: the VGM stops
	if (!Game && Gui_Vgm_Playing())
	{
		// a VGM plays (fltk_vgm.cpp): the sound card sets the pace
		Fl::wait(allow_sleep ? 0.005 : 0.0);
		Input_Update();
		Hotkeys_Poll();
		Gui_Vgm_Step();
		return true;
	}
	if (!Game)
	{
		// nothing to emulate: sleep until an event (or poll the hotkeys of joypads)
		if (Input_Pad_Count() || !allow_sleep)
		{
			Fl::wait(allow_sleep ? 0.02 : 0.0);
			Input_Update();
			Hotkeys_Poll();
		}
		else
			Fl::wait();
		return true;
	}
	Fl::check();	// the events (menu, keys) before the frame
	Input_Update();
	Hotkeys_Poll();
	Input_Check_Autos();	// Check_Misc_Key
	// Pause in background (Auto_Pause): paused while another program has the focus (not a window of
	// gens-fltk: tools, Volume Control, Shaders... play on; dialogs are modal and wait anyway)
	{
		static bool auto_paused = false;
		bool away = Auto_Pause && !Gui_App_Active() && !Fl::modal();
		if (away && !Paused)
		{
			Paused = 1;
			auto_paused = true;
			Sound_Out_Clear();
			Gui_Update_Menu();
		}
		else if (!away && auto_paused)
		{
			auto_paused = false;
			if (Paused)
			{
				Paused = 0;
				Gui_Update_Menu();
			}
		}
	}
	if (!running || !Game)
		return true;

	bool reached = false;
	// the frame advance key; with "Frame Adv. - Skip Lag" the lag frames after a frame advanced are
	// run too, up to the frame that takes input (G_main.cpp, WinMain)
	{
		static bool released_was, pressed_was, just_pressed, last_paused;
		bool held = Game && Hotkeys_Held(HOTKEY_FRAME_ADVANCE);
		bool released = released_was && !held;	// Check_Skip_Key_Released
		released_was = held;
		bool skip_lag = Tas_Skip_Lag_Enabled();
		bool skipping = skip_lag && skipLagNow && !Paused;
		if (skipping)
			Tas_Skip_Lag_Step();
		else
		{
			skipLagNow = false;
			if (skip_lag && (released || just_pressed) && !last_paused && frameadvSkipLag_Rewind_State_Buffer_Valid)
			{
				skipLagNow = true;	// lag skip checking from the next pass
				Paused = 0;		// so that the pause key can pause it again
			}
			else if (frame_advance_due())
			{
				if (Paused)
				{
					if (allow_emulate)
					{
						if (skip_lag)
							Tas_Skip_Lag_Save();
						// Update_Emulation_One: one frame, drawn, with its sound
						Core_Emulate_Frame(1);
						Sound_Out_Frame(Sound_Out_Active());
						Gui_Redraw_Screen();
					}
					reached = true;
					last_paused = false;
				}
				else
				{
					Paused = 1;
					Sound_Out_Clear();
					Gui_Update_Menu();
					last_paused = true;
				}
			}
		}
		just_pressed = !pressed_was && held;	// Check_Skip_Key_Pressed
		pressed_was = held;
		if (skipping || skipLagNow)
		{
			next = now_s();
			return reached;
		}
	}
	if (Paused)
	{
		if (allow_sleep)
			Fl::wait(0.005);	// polls the frame advance key while it is held
		next = now_s();
		return reached;
	}
	if (!allow_emulate)
		return true;

	// Seek to Frame (Update_Emulation): far from the frame no waiting and 1 frame of 11 drawn, nearer
	// no waiting and all drawn, the last 100 frames as usual; paused after the frame sought
	int seek = Tas_Seek_Mode();
	if (seek == SEEK_NEAR)
	{
		Core_Emulate_Frame(1);
		Sound_Out_Frame(false);
		Sound_Out_Clear();
		Gui_Redraw_Screen();
		next = now_s();
		return true;
	}
	bool fast = fast_forward_toggle || Hotkeys_Held(HOTKEY_FAST_FORWARD) || seek == SEEK_FAR;
	TurboMode = fast;
	if (fast)
	{
		// TurboMode of Gens.exe: no waiting, one frame of 9 drawn (of 11 seeking), no sound
		bool draw = ++main_skipped > (seek == SEEK_FAR ? 10 : 8) || Record_Active();	// recording: all drawn
		if (draw)
			main_skipped = 0;
		Core_Emulate_Frame(draw ? 1 : 0);
		Sound_Out_Frame(false);
		Sound_Out_Clear();
		if (draw)
			Gui_Redraw_Screen();
		next = now_s();
		return true;
	}

	if (Sound_Out_Active())
	{
		// the sound card sets the speed: emulate when less than 3 frames of sound wait in the queue
		while (running && !Paused && Sound_Out_Queued_Frames() > (double) Sound_Latency)	// 28.12: Sound > Latency
			Fl::wait(0.001);
		if (!running || Paused || !Game)
			return false;
		// Slow Mode: one frame emulated in SlowDownSpeed + 1, its sound repeated meanwhile
		static int slow_wait = 0;
		if (!SlowDownMode)
			slow_wait = 0;
		else if (slow_wait > 0)
		{
			slow_wait--;
			Sound_Out_Repeat();
			return false;
		}
		slow_wait = SlowDownMode ? SlowDownSpeed : 0;
		// Frame Skip: fixed, or auto: frames not drawn while the sound runs short (behind: 28.12, less than half the
		// latency queued; at 1 frame "less than one" was nearly always so after the wait)
		bool draw = Gui_Frame_Render(Sound_Out_Queued_Frames() < Sound_Latency * 0.5);
		Core_Emulate_Frame(draw ? 1 : 0);
		Sound_Out_Frame(true);
		if (draw)
			Gui_Redraw_Screen();
		next = now_s();
		return true;
	}

	bool draw = Gui_Frame_Render(now_s() - next > (CPU_Mode ? 1.0 / 50 : 1.0 / 60));
	Core_Emulate_Frame(draw ? 1 : 0);
	Sound_Out_Frame(false);
	if (draw)
		Gui_Redraw_Screen();
	// no sound output: the clock (60 Hz NTSC, 50 Hz PAL); events are handled while waiting
	next += (CPU_Mode ? 1.0 / 50 : 1.0 / 60) * (SlowDownMode ? SlowDownSpeed + 1 : 1);	// Slow Mode
	double t = now_s();
	if (t - next > 0.1)
		next = t;	// far behind (a dialog, a slow machine): start again from now
	while ((t = now_s()) < next && running)
		Fl::wait(next - t);
	return true;
}

// the command line of Gens.exe (ParseCmdLine.cpp): -rom, -play, -readwrite, -loadstate, -pause, -lua, and for
// the sync tests (tools/movietest.py) -hashlog, -moviestate, -stopframe, -batch; a lone name is a ROM
// (28.12) "--": the options end, the rest are files
static const char *arg_value(int argc, char **argv, const char *name)
{
	for (int i = 1; i + 1 < argc && strcmp(argv[i], "--"); i++)
		if (!strcmp(argv[i], name))
			return argv[i + 1];
	return NULL;
}

static bool arg_flag(int argc, char **argv, const char *name)
{
	for (int i = 1; i < argc && strcmp(argv[i], "--"); i++)
		if (!strcmp(argv[i], name))
			return true;
	return false;
}

// 28.12: the content to open without -rom: the first argument that is neither an option nor an option's value —
// a name beginning with '-' too, when such a file exists ("-Pong Kombat.gen"); after "--" the next argument
static const char *lone_file(int argc, char **argv)
{
	static const char *with_value[] = { "-rom", "-play", "-hashlog", "-moviestate", "-stopframe", "-loadstate", "-lua",
		"-cd", "-netplay", "-nick", "-netkey", "-netserver" };
	for (int i = 1; i < argc; i++)
	{
		const char *a = argv[i];
		if (!strcmp(a, "--"))
			return i + 1 < argc ? argv[i + 1] : NULL;
		bool value = false;
		for (const char *o : with_value)
			if (!strcmp(a, o))
				value = true;
		if (value)
		{
			i++;
			continue;
		}
		if (a[0] != '-' || fl_access(a, 0) == 0)
			return a;
	}
	return NULL;
}

int main(int argc, char **argv)
{
#ifdef _WIN32
	timeBeginPeriod(1);	// the waits of 1 ms below (Fl::wait): the timer of Windows ticks every 15.6 ms otherwise
	// no power throttling (24.12): Windows 11 may put a process in its efficiency mode (EcoQoS: slower
	// cores) and ignore its timer resolution while its windows look hidden (another window in front,
	// captured by OBS...). SetProcessInformation from Windows 8 on: looked up, Windows 7 has none
	{
		struct { ULONG Version, ControlMask, StateMask; } pt = { 1, 0x1 | 0x4, 0 };	// EXECUTION_SPEED | IGNORE_TIMER_RESOLUTION: off
		typedef BOOL (WINAPI *Spi)(HANDLE, int, LPVOID, DWORD);
		Spi spi = (Spi) (void *) GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation");
		if (spi && !spi(GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &pt, sizeof(pt)))
		{
			pt.ControlMask = 0x1;	// Windows 10 before 2004: no IGNORE_TIMER_RESOLUTION
			spi(GetCurrentProcess(), 4, &pt, sizeof(pt));
		}
	}
	// COM of this thread as OLE wants it (single-threaded apartment), before SDL: its joystick code
	// (Windows.Gaming.Input) would make it multithreaded first, OleInitialize of FLTK then failed and
	// the windows took no dropped files
	OleInitialize(NULL);
	// 28.12: the arguments in UTF-8 from the wide command line: MinGW's main gets them in the ANSI code page
	// (Windows 7, and Windows 10 before 1903, which ignore the manifest's UTF-8 code page: names in Cyrillic
	// were not found)
	{
		int n = 0;
		LPWSTR *w = CommandLineToArgvW(GetCommandLineW(), &n);
		if (w && n > 0)
		{
			static std::vector<std::string> keep;
			static std::vector<char *> ptrs;
			for (int i = 0; i < n; i++)
			{
				int len = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, NULL, 0, NULL, NULL);
				std::string u(len > 0 ? len : 1, '\0');
				if (len > 0)
					WideCharToMultiByte(CP_UTF8, 0, w[i], -1, &u[0], len, NULL, NULL);
				u.resize(strlen(u.c_str()));
				keep.push_back(u);
			}
			for (std::string &k : keep)
				ptrs.push_back(&k[0]);
			ptrs.push_back(NULL);
			argc = n;
			argv = ptrs.data();
		}
		if (w)
			LocalFree(w);
	}
#endif
	const char *rom = arg_value(argc, argv, "-rom"), *movie = arg_value(argc, argv, "-play");
	const char *hashlog = arg_value(argc, argv, "-hashlog"), *movie_state = arg_value(argc, argv, "-moviestate");
	const char *stop = arg_value(argc, argv, "-stopframe"), *state = arg_value(argc, argv, "-loadstate");
	const char *lua = arg_value(argc, argv, "-lua");
	const char *cd = arg_value(argc, argv, "-cd");	// 24.12: -rom <cartridge> -cd <image>: mode 1 (Open ROM + CD)
	if (!rom)
		rom = lone_file(argc, argv);
	// the program works in the folder of gens.cfg (choose_config): the names of the command line from
	// the current folder, made absolute first
	static std::string abs_names[8];
	const char **named[] = { &rom, &movie, &hashlog, &movie_state, &stop, &state, &lua, &cd };
	for (int i = 0; i < 8; i++)
		if (*named[i] && named[i] != &stop)
		{
			char out[2048];
			fl_filename_absolute(out, sizeof(out), *named[i]);
			abs_names[i] = out;
			*named[i] = abs_names[i].c_str();
		}
	Gui_Batch = arg_flag(argc, argv, "-batch");

	Host_Temp_Cleanup();	// the temporary folders of programs that crashed or were killed
	Input_Init();
	Gui_Init_Archives();
	init_core();
	Gui_Create_Window(Gui_Window_Scale);
	Gui_Show_Window(1, argv);	// FLTK's own options (-display, -geometry, ...) are not taken
	if (!Gui_Batch)
		Gui_Info(GENS_NAME, 3000, true);	// in place of "Gens Initialized" of Gens.exe
	if (Sound_Enable && !Sound_Out_Active() && !Gui_Batch)
		Gui_Info("No sound output", 4000, true);
	if (!Gui_Batch)
		Tas_Startup();

	// as ParseCmdLine: the hash log first, so that it covers every emulated frame
	if (hashlog && !HashLog_Open(hashlog))
		fprintf(stderr, "failed to open hash log \"%s\"\n", hashlog);
	if (movie_state)
		Gens64_SetMovieState(movie_state);
	if (stop)
		Gens64_SetStopFrame(atol(stop));
	if (Gui_Batch)
		Gens64_SetBatch(1);
	Gui_No_Autoplay = movie != NULL;	// -play: that movie, not the one beside the ROM
	size_t rl = rom ? strlen(rom) : 0;
	if (rom && argc == 2 && rl > 4 && (!strcasecmp_ascii(rom + rl - 4, ".vgm") || !strcasecmp_ascii(rom + rl - 4, ".vgz") || !strcasecmp_ascii(rom + rl - 4, ".gym")))
		Gui_Open_File(rom);	// a .vgm / .vgz given alone (a file association): played (24.12; .gym: a message)
	else if (rom && cd)
		Gui_Rom_Opened(Open_Rom_CD(rom, cd, -1), false);	// a 32X ROM: with the 32X
	else if (rom)
		Gui_Open_Rom(rom);
	Gui_No_Autoplay = false;
	if (movie)
	{
		const char *error = Gui_Play_Movie(movie, true);
		if (error)
			fprintf(stderr, "gens-fltk: the movie \"%s\": %s\n", movie, error);
	}
	if (arg_flag(argc, argv, "-readwrite") && MainMovie.ReadOnly != 2)
		MainMovie.ReadOnly = 0;
	if (state)
		Load_State((char *) state);
	if (lua)	// a script window that runs it, as -lua of Gens.exe
	{
		const char *error = GensOpenScript(lua, NULL, false);
		if (error)
			fprintf(stderr, "gens-fltk: the Lua script \"%s\": %s\n", lua, error);
	}
	if (arg_flag(argc, argv, "-pause"))
		Paused = 1;
	Gui_Update_Menu();
	// -netplay HOST[:PORT] / -netserver PORT, -nick NICK, -netkey KEY (fltk_netplay.cpp)
	{
		const char *np = arg_value(argc, argv, "-netplay"), *ns = arg_value(argc, argv, "-netserver");
		if (np || ns)
			Netplay_Command_Line(np, arg_value(argc, argv, "-nick"), arg_value(argc, argv, "-netkey"), ns ? atoi(ns) : 0);
	}

	main_next = now_s();
	while (running && Gui_Window_Shown())
		Gui_Main_Loop_Step(true, true);

	// the windows go first: closing the game below (SRAM, netplay, sound) would otherwise show the idle
	// intro effect for a moment, and the program is gone at once for the user
	while (Fl_Window *w = Fl::first_window())
		w->hide();
	Fl::flush();
	if (!Gui_Batch)
		Save_Config_Gui(cfg_name);
	if (Game)
		Free_Rom(Game);	// writes the SRAM / BRAM of the game, as when closing it
	Tracer_Close();
	Netplay_Quit();
	Record_Stop_All();
	Idle_Inhibit_Quit();
	Sound_Out_Close();
	Input_Quit();
#ifdef _WIN32
	timeEndPeriod(1);
#endif
	return 0;
}
