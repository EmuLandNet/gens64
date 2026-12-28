// gens64: files dropped on the window of gens-fltk (WM_DROPFILES of Gens.exe): the type is guessed as
// GuessFileType of G_main.cpp (the signature of the file, then its extension) and the file is opened as
// GensOpenFile does: a ROM, a movie, a savestate, SRAM, BRAM, a configuration. Lua scripts, RAM watches
// come with those tools; VGM is played (fltk_vgm.cpp). Files in zip / 7z archives too (hostlib/host_archives.cpp).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <string>
#include <vector>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Progress.H>
#include <FL/Fl_Box.H>

#include "fltk_gui.h"
#include "gens.h"
#include "core_state.h"
#include "core_host.h"
#include "core_config.h"
#include "save.h"
#include "Mem_M68k.h"
#include "Mem_S68k.h"
#include "vdp_io.h"
#include "hashlog.h"
#include "host_archives.h"
#include "movie.h"
#include "movie_play.h"

enum File_Type
{
	FILETYPE_UNKNOWN, FILETYPE_MOVIE, FILETYPE_ROM, FILETYPE_SAVESTATE, FILETYPE_SRAM, FILETYPE_BRAM,
	FILETYPE_GYM, FILETYPE_VGM, FILETYPE_SCRIPT, FILETYPE_WATCH, FILETYPE_CONFIG,
};

static const char *drop_ignore[] = { "txt", "nfo", "htm", "html", "jpg", "jpeg", "png", "bmp", "gif", "mp3",
	"wav", "lnk", "exe", "bat", "luasav", "sav", "m3u" };	// m3u: the playlist of a VGM pack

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
		else if (!strncmp((const char *) sig, "Vgm ", 4) || (sig[0] == 0x1F && sig[1] == 0x8B && same(ext, "vgz")))
			rv = FILETYPE_VGM;	// 24.12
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
	if (same(ext, "vgm") || same(ext, "vgz"))
		return FILETYPE_VGM;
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

// GensOpenFile (G_main.cpp): a file in an archive is unpacked first (Core_Obtain_File, the category "drop")
// 28.12: a dropped movie: played; its savestate not found - the Play Movie window with it, to choose one; another
// error - said (it was silent)
static void play_dropped_movie(const char *name)
{
	const char *err = Gui_Play_Movie(name, false);
	if (!err || !strcmp(err, "user cancelled") || !strcmp(err, "no ROM"))
		return;
	if (SubMovie.Ok && SubMovie.UseState && !SubMovie.StateOk)
		Gui_Play_Movie_Dialog(name);
	else
		Core_Message("Play Movie", err);
}

void Gui_Open_File(const char *dropped)
{
	char logical[1024], physical[1024];
	// an archive: its file chosen first, without unpacking; a ROM (or a disc image) opens by that name, so the
	// archive is unpacked once, by the loading (20.12: it was unpacked here to guess the type, then again)
	char member[1024];
	int am = Host_Archive_Member(dropped, member, sizeof(member), drop_ignore, sizeof(drop_ignore) / sizeof(*drop_ignore));
	if (am < 0)
		return;
	if (am > 0)
	{
		const char *mb = strrchr(member, '|') + 1;
		const char *ms = strrchr(mb, '/');
		const char *mext = strrchr(ms ? ms + 1 : mb, '.');
		mext = mext ? mext + 1 : "";
		for (const char *ig : drop_ignore)
			if (same(mext, ig))
				return;
		if (guess_type("", mext) == FILETYPE_ROM)
		{
			Gui_Open_Rom(member);
			return;
		}
		if (guess_type("", mext) == FILETYPE_MOVIE)
		{
			// 24.12: a movie in an archive (with its savestate): played as a .gmv dropped alone
			std::string m = Gui_Movie_From_Archive(member);
			if (!m.empty())
			{
				Gui_Play_Movie(m.c_str(), false);
				return;
			}
		}
		dropped = member;	// the others (a movie, a state, an archive in it...): unpacked as before, no question again
	}
	if (!Core_Obtain_File(dropped, logical, physical, "drop", drop_ignore, sizeof(drop_ignore) / sizeof(*drop_ignore)))
		return;
	const char *filename = physical;
	const char *slash = strrchr(logical, '/');
	const char *bar = strrchr(logical, '|');
	if (bar > slash)
		slash = bar;
#ifdef _WIN32
	const char *bslash = strrchr(logical, '\\');
	if (bslash > slash)
		slash = bslash;
#endif
	const char *ext = strrchr(slash ? slash : logical, '.');
	ext = ext ? ext + 1 : "";
	for (const char *ig : drop_ignore)
		if (same(ext, ig))
		{
			Core_Release_Temp_Files("drop", NULL);
			return;
		}
	char text[1100];
	const char *base = slash ? slash + 1 : logical;
	File_Type type = guess_type(filename, ext);
	if (type == FILETYPE_MOVIE || type == FILETYPE_ROM)
		Core_Release_Temp_Files("drop", NULL);	// they open archives themselves, by the logical name
	switch (type)
	{
	case FILETYPE_MOVIE:
		play_dropped_movie(logical);
		break;
	case FILETYPE_ROM:
		Gui_Open_Rom(logical);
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
			snprintf(text, sizeof(text), tr("config loaded from %s"), base);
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
				snprintf(text, sizeof(text), tr("SRAM loaded from %s"), base);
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
				snprintf(text, sizeof(text), tr("BRAM loaded from %s"), base);
				Core_Info(text);
			}
		break;
	case FILETYPE_WATCH:	// as Gens.exe: the list replaced, the RAM Watch window shown
		if (Ram_Watch_Load_File(true, filename))
			Gui_Ram_Watch();
		break;
	case FILETYPE_SCRIPT:
	{
		const char *err = GensOpenScript(logical, NULL, false);
		if (err)
			Core_Info(err);
		break;
	}
	case FILETYPE_GYM:
		Core_Info(tr("GYM is not supported, use VGM"));	// 24.12: GYM removed from gens-fltk
		break;
	case FILETYPE_VGM:
		Gui_Play_Vgm(physical);	// the file of the archive is read now (fltk_vgm.cpp)
		break;
	default:
		break;
	}
	Core_Release_Temp_Files("drop", NULL);
}

// ArchiveFileChooser of Gens.exe: which file of an archive to open
static void cb_choose(Fl_Widget *w, void *v)
{
	int *result = (int *) v;
	Fl_Window *win = w->window();
	if (!strcmp(w->label() ? w->label() : "", tr("Cancel")))
		*result = -1;
	else if (Fl_Hold_Browser *b = (Fl_Hold_Browser *) win->user_data())
	{
		*result = b->value() - 1;
		if (*result < 0)
			return;	// nothing chosen yet
	}
	win->hide();
}

static void cb_choose_list(Fl_Widget *w, void *v)
{
	if (Fl::event_clicks())	// a double click: open
	{
		Fl::event_clicks(0);
		*(int *) v = ((Fl_Hold_Browser *) w)->value() - 1;
		if (*(int *) v >= 0)
			w->window()->hide();
	}
}

static void cb_choose_close(Fl_Widget *w, void *) { w->hide(); }

static int choose_in_archive(const char *type, const std::vector<std::string> &names)
{
	if (Gens64_Batch())
		return 0;
	int result = -1;
	char title[64];
	snprintf(title, sizeof(title), tr("Choose File in %s Archive"), type);
	Fl_Double_Window *win = new Fl_Double_Window(480, 360);
	win->copy_label(title);
	Fl_Hold_Browser *list = new Fl_Hold_Browser(10, 10, 460, 300);
	for (const std::string &n : names)
		list->add(n.c_str());
	list->value(1);
	list->callback(cb_choose_list, &result);
	list->when(FL_WHEN_CHANGED | FL_WHEN_NOT_CHANGED);
	win->user_data(list);
	Fl_Return_Button *ok = new Fl_Return_Button(290, 320, 85, 28, "OK");
	ok->callback(cb_choose, &result);
	Fl_Button *cancel = new Fl_Button(385, 320, 85, 28, tr("Cancel"));
	cancel->callback(cb_choose, &result);
	win->resizable(list);
	win->end();
	win->callback(cb_choose_close);
	win->set_modal();
	win->show();
	Theme_Window_Shown(win);
	Sound_Out_Clear();
	while (win->shown())
		Fl::wait();
	delete win;
	return result;
}

// the progress of an unpacking (Host_Archive_Progress, 20.12): a window when it takes more than a
// second (a Sega CD image of hundreds of MB from a 7z), the events go on every 50 ms (the windows are
// drawn, the system does not call the program hung), Cancel stops it
static Fl_Double_Window *unpack_win;
static Fl_Progress *unpack_bar;
static bool unpack_cancel;
static unsigned int unpack_start, unpack_last;	// Core_Time_Ms

static bool unpack_progress(int stage, double fraction, const char *name)
{
	if (Gens64_Batch())
		return true;
	unsigned int now = Core_Time_Ms();
	if (stage == 0)
	{
		// fraction: the bytes to go through; a big archive (> 20 MB) shows the window at once (20.12)
		unpack_start = unpack_last = now;
		unpack_cancel = false;
		if (fraction > 20.0 * 1024 * 1024)
			unpack_start -= 1000;
		else
			return true;
		fraction = 0;
	}
	if (stage == 2)
	{
		if (unpack_win)
		{
			unpack_win->hide();
			delete unpack_win;
			unpack_win = NULL;
			Fl::check();
		}
		return true;
	}
	if (!unpack_win)
	{
		if (now - unpack_start < 1000)
			return true;
		unpack_win = new Fl_Double_Window(420, 110, tr("Unpacking"));
		Fl_Box *l = new Fl_Box(10, 10, 400, 24);
		l->copy_label(name);
		l->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
		unpack_bar = new Fl_Progress(10, 40, 400, 22);
		unpack_bar->minimum(0);
		unpack_bar->maximum(100);
		unpack_bar->selection_color(fl_rgb_color(0x30, 0x80, 0xFF));
		Fl_Button *c = new Fl_Button(325, 72, 85, 28, tr("Cancel"));
		c->callback([](Fl_Widget *, void *) { unpack_cancel = true; });
		unpack_win->callback([](Fl_Widget *, void *) { unpack_cancel = true; });
		unpack_win->end();
		unpack_win->set_modal();
		unpack_win->show();
		Theme_Window_Shown(unpack_win);
		unpack_last = now - 1000;
	}
	if (now - unpack_last >= 50 || stage == 0)
	{
		char pct[16];
		snprintf(pct, sizeof(pct), "%d%%", (int) (fraction * 100));
		unpack_bar->value((float) (fraction * 100));
		unpack_bar->copy_label(pct);
		Fl::check();
		unpack_last = now;
	}
	return !unpack_cancel;
}

void Gui_Init_Archives(void)
{
	Host_Archive_Choose = choose_in_archive;
	Host_Archive_Progress = unpack_progress;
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
	// 28.12: one file of each kind (user's decision): the first ROM (or other file), the first movie, the first
	// savestate; a movie dropped with a savestate starts from it (as -moviestate), the state is not loaded again;
	// a state without a movie is loaded after the ROM. More of a kind: the first, the rest skipped with a message
	std::vector<std::string> others, movies, states;
	for (const std::string &f : files)
	{
		const char *slash = strrchr(f.c_str(), '/');
#ifdef _WIN32
		const char *bs = strrchr(f.c_str(), '\\');
		if (bs > slash)
			slash = bs;
#endif
		const char *ext = strrchr(slash ? slash : f.c_str(), '.');
		bool ignored = false;
		if (ext)
			for (const char *ig : drop_ignore)
				if (same(ext + 1, ig))
					ignored = true;
		if (ignored)
			continue;	// a readme, a picture... beside the game: silently, as before
		if (ext && (same(ext + 1, "gmv") || same(ext + 1, "gm2")))
			movies.push_back(f);
		else if (ext && tolower((unsigned char) ext[1]) == 'g' && tolower((unsigned char) ext[2]) == 's' &&
			(same(ext + 1, "gst") || isdigit((unsigned char) ext[3])) && !ext[4])
			states.push_back(f);
		else
			others.push_back(f);
	}
	// 28.12: one ROM (.gen / .md / .smd / .32x) and one disc image (.cue / .chd) dropped together: the window
	// File > Load ROM + CD with both filled in (a .bin is no ROM here: a .cue and its .bin are one disc)
	{
		int rom = -1, cd = -1, roms = 0, cds = 0;
		for (size_t i = 0; i < others.size(); i++)
		{
			const char *e = strrchr(others[i].c_str(), '.');
			if (!e)
				continue;
			if (same(e + 1, "gen") || same(e + 1, "md") || same(e + 1, "smd") || same(e + 1, "32x"))
				rom = (int) i, roms++;
			else if (same(e + 1, "cue") || same(e + 1, "chd"))
				cd = (int) i, cds++;
		}
		if (roms == 1 && cds == 1 && movies.empty() && states.empty())
		{
			Gui_Open_Rom_CD(others[rom].c_str(), others[cd].c_str());
			return;
		}
	}
	std::string opened;
	auto base = [](const std::string &f) {
		size_t p = f.find_last_of("/\\");
		return p == std::string::npos ? f : f.substr(p + 1);
	};
	auto note = [&](const std::string &f) { opened += (opened.empty() ? "" : ", ") + base(f); };
	bool skipped = others.size() > 1 || movies.size() > 1 || states.size() > 1;
	if (!others.empty())
	{
		Gui_Open_File(others[0].c_str());
		note(others[0]);
	}
	if (!movies.empty())
	{
		if (!states.empty())
			Gens64_SetMovieState(states[0].c_str());
		play_dropped_movie(movies[0].c_str());
		Gens64_SetMovieState("");
		note(movies[0]);
		if (!states.empty())
			note(states[0]);
	}
	else if (!states.empty())
	{
		Gui_Open_File(states[0].c_str());
		note(states[0]);
	}
	if (skipped)
		Gui_Info(tr_fmt("Opened only %s, the other files skipped", opened.c_str()).c_str(), 5000, true);
}
