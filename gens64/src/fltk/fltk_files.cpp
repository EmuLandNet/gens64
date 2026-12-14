// gens64: files dropped on the window of gens-fltk (WM_DROPFILES of Gens.exe): the type is guessed as
// GuessFileType of G_main.cpp (the signature of the file, then its extension) and the file is opened as
// GensOpenFile does: a ROM, a movie, a savestate, SRAM, BRAM, a configuration. Lua scripts, RAM watches
// and GYM come with those tools. Archives (zip, 7z) are not opened yet (Gui_Open_Rom neither).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <string>
#include <vector>

#include <FL/Fl.H>

#include "fltk_gui.h"
#include "gens.h"
#include "core_state.h"
#include "core_host.h"
#include "core_config.h"
#include "save.h"
#include "Mem_M68k.h"
#include "Mem_S68k.h"
#include "vdp_io.h"

enum File_Type
{
	FILETYPE_UNKNOWN, FILETYPE_MOVIE, FILETYPE_ROM, FILETYPE_SAVESTATE, FILETYPE_SRAM, FILETYPE_BRAM,
	FILETYPE_GYM, FILETYPE_SCRIPT, FILETYPE_WATCH, FILETYPE_CONFIG,
};

static const char *drop_ignore[] = { "txt", "nfo", "htm", "html", "jpg", "jpeg", "png", "bmp", "gif", "mp3",
	"wav", "lnk", "exe", "bat", "luasav", "sav" };

static bool same(const char *a, const char *b)
{
	for (; *a && *b; a++, b++)
		if (tolower((unsigned char) *a) != tolower((unsigned char) *b))
			return false;
	return *a == *b;
}

static File_Type guess_type(const char *filename, const char *ext)
{
	File_Type rv = FILETYPE_UNKNOWN;
	long filesize = 0;
	if (FILE *file = fopen(filename, "rb"))
	{
		unsigned char sig[11] = { 0 };
		size_t n = fread(sig, 1, 10, file);
		(void) n;
		if (sig[1] == 'S' && sig[2] == 'T' && sig[3] == 0x40 && sig[4] == 0xE0)	// "GST" (some old Gens wrote no 'G')
			rv = FILETYPE_SAVESTATE;
		else if (!strncmp((const char *) sig, "Gens Movie", 10))
			rv = FILETYPE_MOVIE;
		else if (!strncmp((const char *) sig, "\033Lua", 4))
			rv = FILETYPE_SCRIPT;
		fseek(file, 0, SEEK_END);
		filesize = ftell(file);
		fclose(file);
	}
	if (rv != FILETYPE_UNKNOWN)
		return rv;
	if (same(ext, "wch") || same(ext, "watch"))
		return FILETYPE_WATCH;
	if (same(ext, "cfg") || same(ext, "config"))
		return FILETYPE_CONFIG;
	if (same(ext, "gym"))
		return FILETYPE_GYM;
	if (same(ext, "lua"))
		return FILETYPE_SCRIPT;
	if (same(ext, "srm") || same(ext, "sram"))
		return FILETYPE_SRAM;
	if (same(ext, "brm") || same(ext, "bram"))
		return FILETYPE_BRAM;
	if (same(ext, "gmv") || same(ext, "gm2"))
		return FILETYPE_MOVIE;
	if (tolower((unsigned char) ext[0]) == 'g' && tolower((unsigned char) ext[1]) == 's'
		&& (ext[2] == 't' || ext[2] == '-' || isdigit((unsigned char) ext[2])))
		return FILETYPE_SAVESTATE;
	static const char *roms[] = { "cue", "iso", "raw", "smd", "gen", "md", "32x", "bin", "chd" };
	for (const char *r : roms)
		if (same(ext, r))
			return FILETYPE_ROM;
	if (filesize >= 1024)	// no reliable way to tell a ROM from other files
		return FILETYPE_ROM;
	return FILETYPE_UNKNOWN;
}

// GensOpenFile (G_main.cpp)
void Gui_Open_File(const char *filename)
{
	const char *slash = strrchr(filename, '/');
#ifdef _WIN32
	const char *bslash = strrchr(filename, '\\');
	if (bslash > slash)
		slash = bslash;
#endif
	const char *ext = strrchr(slash ? slash : filename, '.');
	ext = ext ? ext + 1 : "";
	for (const char *ig : drop_ignore)
		if (same(ext, ig))
			return;
	char text[1100];
	const char *base = slash ? slash + 1 : filename;
	switch (guess_type(filename, ext))
	{
	case FILETYPE_MOVIE:
		Gui_Play_Movie(filename, false);
		break;
	case FILETYPE_ROM:
		Gui_Open_Rom(filename);
		break;
	case FILETYPE_SAVESTATE:
		if (Game)
		{
			char name[1024];
			strncpy(name, filename, sizeof(name) - 1);
			name[sizeof(name) - 1] = 0;
			Load_State(name);
			Gui_Redraw_Screen();
		}
		break;
	case FILETYPE_CONFIG:
		if (Gui_Load_Config(filename))
		{
			snprintf(text, sizeof(text), "config loaded from %s", base);
			Core_Info(text);
		}
		break;
	case FILETYPE_SRAM:
		if (Game)
			if (FILE *file = fopen(filename, "rb"))
			{
				size_t n = fread(SRAM, 1, 64 * 1024, file);
				(void) n;
				fclose(file);
				snprintf(text, sizeof(text), "SRAM loaded from %s", base);
				Core_Info(text);
			}
		break;
	case FILETYPE_BRAM:
		if (SegaCD_Started)
			if (FILE *file = fopen(filename, "rb"))
			{
				size_t n = fread(Ram_Backup, 1, 8 * 1024, file);
				if (BRAM_Ex_State & 0x100)
					n = fread(Ram_Backup_Ex, 1, (8 << BRAM_Ex_Size) * 1024, file);
				(void) n;
				fclose(file);
				snprintf(text, sizeof(text), "BRAM loaded from %s", base);
				Core_Info(text);
			}
		break;
	case FILETYPE_SCRIPT:
	case FILETYPE_WATCH:
	case FILETYPE_GYM:
		snprintf(text, sizeof(text), "%s: not supported by gens-fltk yet", base);
		Core_Info(text);
		break;
	default:
		break;
	}
}

// the text of FL_PASTE after a drop: one file a line, as URIs ("file:///home/a%20b.gen", X11) or paths
// (Windows, some X11 programs)
static int hex(int c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

static std::string uri_to_path(std::string s)
{
	if (s.compare(0, 7, "file://") != 0)
		return s;
	s = s.substr(7);
	if (!s.empty() && s[0] != '/')	// file://host/path
	{
		size_t p = s.find('/');
		s = p == std::string::npos ? "" : s.substr(p);
	}
	std::string out;
	for (size_t i = 0; i < s.size(); i++)
	{
		int a, b;
		if (s[i] == '%' && i + 2 < s.size() && (a = hex(s[i + 1])) >= 0 && (b = hex(s[i + 2])) >= 0)
		{
			out += (char) (a * 16 + b);
			i += 2;
		}
		else
			out += s[i];
	}
	return out;
}

void Gui_Open_Dropped(const char *text, int len)
{
	std::vector<std::string> files;
	std::string all(text, len), line;
	for (size_t p = 0; p <= all.size(); p++)
	{
		if (p == all.size() || all[p] == '\n' || all[p] == '\r')
		{
			if (!line.empty())
				files.push_back(uri_to_path(line));
			line.clear();
		}
		else
			line += all[p];
	}
	// the ROM before a movie or a state dropped with it (the TODO of Gens.exe)
	std::vector<std::string> later;
	for (const std::string &f : files)
	{
		const char *ext = strrchr(f.c_str(), '.');
		bool rom = !ext || !(same(ext + 1, "gmv") || same(ext + 1, "gm2") || (tolower((unsigned char) ext[1]) == 'g'
			&& tolower((unsigned char) ext[2]) == 's'));
		if (rom)
			Gui_Open_File(f.c_str());
		else
			later.push_back(f);
	}
	for (const std::string &f : later)
		Gui_Open_File(f.c_str());
}
