// gens64: Lua in gens-fltk. The Lua of Gens.exe itself (win32/luascript.cpp: the libraries gens, memory,
// gui, input, joypad, savestate, movie, ... and the drawing of gui.* into the picture, built with
// GENS64_FLTK; guidraw.cpp, drawutil.cpp; Lua 5.1 of dependencies/lua) runs here; this file gives it
// what the Windows interface gave (lua_host.h), and the windows of the scripts as luascript_window.cpp:
// the file (Browse, Edit / View / Create / Open, typed or dropped), Run / Restart, Stop, the output
// console; the script runs again when its file changes. Tools > Lua Scripting: New Lua Script Window,
// Close All Lua Windows, the open windows, the recent scripts ([General] Script 1-15).
// A script runs inside the event loop: gens.frameadvance runs passes of the main loop of fltk_main.cpp
// (Gui_Main_Loop_Step) until a frame is emulated, as Step_Gens_MainLoop of Gens.exe.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/stat.h>
#undef min
#undef max
#include <string>
#include <vector>
#include <algorithm>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Int_Input.H>
#include <FL/Fl_Button.H>
#include <FL/fl_draw.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Text_Display.H>
#include <FL/Fl_Text_Buffer.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/filename.H>
#include <FL/fl_utf8.h>
#include <FL/fl_ask.H>
#include <FL/filename.H>

#include "fltk_gui.h"
#include "core_host.h"
#include "core_state.h"
#include "core_frame.h"
#include "core_config.h"
#include "gens.h"
#include "save.h"
#include "movie.h"
#include "movie_play.h"
#include "vdp_io.h"
#include "luascript.h"
#include "lua_host.h"
#include "vdp_rend.h"
#include "Misc.h"

char Recent_Scripts[MAX_RECENT_SCRIPTS][1024];

bool TurboMode = false;			// fast forward now (fltk_main.cpp)

// ---------------------------------------------------------------------------------------------------
// the windows of the scripts (LuaScriptProc)

struct Lua_Window;
static std::vector<Lua_Window *> lua_windows;
static int next_uid = 1;

// some extensions near Lua files that are not Lua files (s_nonLuaExtensions)
static const char *non_lua_ext[] = { "txt", "nfo", "htm", "html", "jpg", "jpeg", "png", "bmp", "gif", "mp3", "wav",
	"lnk", "exe", "bat", "gmv", "gm2", "luasav", "sav", "srm", "brm", "cfg", "wch", "gs*", "bin", "smd", "gen",
	"md", "32x", "cue", "iso", "raw" };

// a file, not a folder (25.12: fopen of a folder works on Linux; typing its path tried to run it)
static bool file_exists(const char *name)
{
	return name[0] && fl_access(name, 0) == 0 && !fl_filename_isdir(name);
}

static bool is_absolute(const char *p)
{
	return p[0] == '/' || p[0] == '\\' || (p[0] && p[1] == ':');
}

static const char *base_name(const char *p)
{
	const char *s = strrchr(p, '/'), *b = strrchr(p, '\\');
	if (b > s)
		s = b;
	return s ? s + 1 : p;
}

struct Lua_Window
{
	int uid;
	Fl_Double_Window *win;
	Fl_Input *path;
	Fl_Button *browse, *edit, *stop, *run;
	Fl_Text_Buffer *buf;
	Fl_Text_Display *console;
	std::string filename, title;
	bool started = false, close_on_stop = false, subservient = false;
	time_t mtime = 0;	// of the file, for the reload when it changes
};

static Lua_Window *window_of(int uid)
{
	for (Lua_Window *w : lua_windows)
		if (w->uid == uid)
			return w;
	return NULL;
}

// Update_Recent_Script
static void update_recent_script(const char *path, bool dont_put_at_top)
{
	if (!file_exists(path))
		return;
	for (int i = 0; i < MAX_RECENT_SCRIPTS; i++)
	{
		if (strcmp(Recent_Scripts[i], path))
			continue;
		if (i == 0 || dont_put_at_top)
			return;
		char temp[1024];
		strcpy(temp, Recent_Scripts[i]);
		for (int j = i; j > 0; j--)
			strcpy(Recent_Scripts[j], Recent_Scripts[j - 1]);
		strcpy(Recent_Scripts[0], temp);
		MustUpdateMenu = 1;
		return;
	}
	if (!dont_put_at_top)
	{
		for (int i = MAX_RECENT_SCRIPTS - 1; i > 0; i--)
			strcpy(Recent_Scripts[i], Recent_Scripts[i - 1]);
		strncpy(Recent_Scripts[0], path, 1023);
		Recent_Scripts[0][1023] = 0;
	}
	else
	{
		for (int i = 0; i < MAX_RECENT_SCRIPTS; i++)
			if (!Recent_Scripts[i][0])
			{
				strncpy(Recent_Scripts[i], path, 1023);
				Recent_Scripts[i][1023] = 0;
				break;
			}
	}
	MustUpdateMenu = 1;
}

// IsScriptFileOpen: the same file without regard to case and the direction of slashes
static Lua_Window *script_file_open(const char *path)
{
	for (Lua_Window *w : lua_windows)
	{
		const char *a = w->filename.c_str(), *b = path;
		bool same = true;
		while (*a || *b)
		{
			if ((*a == '/' || *a == '\\') && (*b == '/' || *b == '\\'))
			{
				do a++; while (*a == '/' || *a == '\\');
				do b++; while (*b == '/' || *b == '\\');
			}
			else if (tolower((unsigned char) *a) != tolower((unsigned char) *b))
			{
				same = false;
				break;
			}
			else
				a++, b++;
		}
		if (same)
			return w;
	}
	return NULL;
}

static void console_print(int uid, const char *str)	// PrintToWindowConsole
{
	Lua_Window *w = window_of(uid);
	if (!w)
	{
		fputs(str, stderr);
		return;
	}
	std::string s;
	for (const char *p = str; *p; p++)
		if (*p != '\r')
			s += *p;
	if (w->buf->length() >= 250000)
	{	// the first half goes when it gets too long (25.12: up to the end of a line, not inside a UTF-8 character)
		int cut = w->buf->line_end(w->buf->length() / 2);
		w->buf->remove(0, cut < w->buf->length() ? cut + 1 : w->buf->utf8_align(w->buf->length() / 2));
	}
	w->buf->append(s.c_str());
	w->console->insert_position(w->buf->length());
	w->console->show_insert_position();
}

static void close_window(Lua_Window *w);

static void on_start(int uid)	// OnStart
{
	Lua_Window *w = window_of(uid);
	if (!w)
		return;
	w->started = true;
	w->browse->deactivate();	// misbehaves if clicked in a frame advance loop
	w->stop->activate();
	w->run->label("@-2reload");	// 25.12: icons, the texts in the tooltips
	w->run->tooltip(tr("Restart"));
	w->buf->text("");
	Show_Genesis_Screen();	// else the first thing the script draws might never show
}

static void deferred_close(void *v)
{
	Lua_Window *w = (Lua_Window *) v;
	if (std::find(lua_windows.begin(), lua_windows.end(), w) != lua_windows.end())
		close_window(w);
}

static void on_stop(int uid, bool status_ok)	// OnStop
{
	Lua_Window *w = window_of(uid);
	if (!w)
		return;
	w->started = false;
	w->browse->activate();
	w->stop->deactivate();
	w->run->label("@-2>");
	w->run->tooltip(tr("Run"));
	if (status_ok)
		Show_Genesis_Screen();	// else the last thing the script draws might never show
	if (w->close_on_stop)
		Fl::add_timeout(0, deferred_close, w);
}

static void run_script(Lua_Window *w)	// IDC_BUTTON_LUARUN
{
	if (w->filename.empty())
		return;
	update_recent_script(w->filename.c_str(), w->subservient);
	Gui_Update_Menu();
	RunLuaScriptFile(w->uid, w->filename.c_str());
}

static void deferred_run(void *v)
{
	int uid = (int) (intptr_t) v;
	Lua_Window *w = window_of(uid);
	if (w)
		run_script(w);
}

static void set_title(Lua_Window *w, bool busy)
{
	std::string t = w->title.empty() ? tr("Lua Script") : w->title;
	if (busy)
		t += " <BUSY>";
	w->win->copy_label(t.c_str());
}

// UpdateFileEntered: the file typed, chosen or dropped; an existing one runs
// typing: a key in the path field (25.12: only a .lua runs as it is typed, as "scr" of "scr.lua" may be a
// file too; Enter, Browse, a drop: any file)
static void file_entered(Lua_Window *w, bool typing = false)
{
	std::string name = w->path->value();
	if (file_exists(name.c_str()) && !is_absolute(name.c_str()))
	{
		char abs[2048];
		fl_filename_absolute(abs, sizeof(abs), name.c_str());
		w->path->value(abs);
		name = abs;
	}
	bool exists = file_exists(name.c_str());
	const char *ext = strrchr(name.c_str(), '.');
	bool is_lua = ext && !strcasecmp(ext, ".lua");
	if (exists && typing && !is_lua)
		exists = false;
	if (exists)
	{
		for (const char *e : non_lua_ext)
			if (ext && !strcasecmp(ext + 1, e))
				exists = false;
	}
	if (exists)
	{
		w->filename = name;
		w->title = base_name(name.c_str());
		set_title(w, false);
		struct stat st;
		if (!stat(name.c_str(), &st))
			w->mtime = st.st_mtime;
		Gui_Update_Menu();
		Fl::add_timeout(0, deferred_run, (void *) (intptr_t) w->uid);
		FILE *rw = fopen(name.c_str(), "r+b");
		bool readonly = rw == NULL;
		if (rw)
			fclose(rw);
		w->edit->label(is_lua && readonly ? "@-2search" : "@-2filenew");
		w->edit->tooltip(is_lua ? (readonly ? tr("View") : tr("Edit")) : tr("Open"));
		w->edit->activate();
	}
	else
	{
		w->edit->label("@-2filenew");
		w->edit->tooltip(tr("Create"));
		if (is_lua)
			w->edit->activate();
		else
			w->edit->deactivate();
	}
}

static void cb_path(Fl_Widget *, void *v)
{
	bool enter = Fl::event() == FL_KEYBOARD && (Fl::event_key() == FL_Enter || Fl::event_key() == FL_KP_Enter);
	file_entered((Lua_Window *) v, Fl::event() == FL_KEYBOARD && !enter);
}

static void cb_browse(Fl_Widget *, void *v)
{
	Lua_Window *w = (Lua_Window *) v;
	Sound_Out_Clear();
	Fl_Native_File_Chooser fc;
	fc.title(tr("Load Lua Script"));
	fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
	fc.filter(tr_filter("Gens Lua Script\t*.lua\nAll Files\t*").c_str());
	Gui_Chooser_Start(fc, Lua_Dir, NULL);
	if (fc.show() != 0)
		return;
	w->path->value(fc.filename());
	file_entered(w);
}

// Edit: the file in the program the system opens it with (created first, if not there)
static void cb_edit(Fl_Widget *, void *v)
{
	Lua_Window *w = (Lua_Window *) v;
	std::string name = w->path->value();
	bool created = false;
	if (!file_exists(name.c_str()))
	{
		FILE *f = fopen(name.c_str(), "w");
		if (!f)
			return;
		fclose(f);
		created = true;
	}
	char uri[2100], abs[2048];
	fl_filename_absolute(abs, sizeof(abs), name.c_str());
	snprintf(uri, sizeof(uri), "file://%s", abs);
	char msg[256];
	if (!fl_open_uri(uri, msg, sizeof(msg)))
		fl_alert(tr("Cannot open the script: %s"), msg);
	if (created)
		file_entered(w);
}

static void cb_run(Fl_Widget *, void *v)
{
	Lua_Window *w = (Lua_Window *) v;
	Gui_Main_Window_Focus();	// the keys go to the game, as Gens.exe (SetActiveWindow(HWnd))
	run_script(w);
}

static void cb_stop(Fl_Widget *, void *v)
{
	Lua_Window *w = (Lua_Window *) v;
	console_print(w->uid, "user clicked stop button\r\n");
	Gui_Main_Window_Focus();
	StopLuaScript(w->uid);
}

static void watch_file(void *v);

static void close_window(Lua_Window *w)
{
	Fl::remove_timeout(watch_file, w);
	Fl::remove_timeout(deferred_run, (void *) (intptr_t) w->uid);
	Fl::remove_timeout(deferred_close, w);
	lua_windows.erase(std::remove(lua_windows.begin(), lua_windows.end(), w), lua_windows.end());
	CloseLuaContext(w->uid);
	Debugger_Update_Z80_Hooks();
	w->win->hide();
	Fl::delete_widget(w->win);
	delete w;
	Gui_Update_Menu();
}

static void cb_close(Fl_Widget *, void *v)	// WM_CLOSE
{
	Lua_Window *w = (Lua_Window *) v;
	console_print(w->uid, "user closed script window\r\n");
	StopLuaScript(w->uid);
	if (w->started)
	{
		w->close_on_stop = true;	// not stopped yet: closed when it is
		return;
	}
	close_window(w);
}

// the file changed: the script runs again (FileSysWatcher)
static void watch_file(void *v)
{
	Lua_Window *w = (Lua_Window *) v;
	if (!w->filename.empty())
	{
		struct stat st;
		if (!stat(w->filename.c_str(), &st) && st.st_mtime != w->mtime)
		{
			w->mtime = st.st_mtime;
			RequestAbortLuaScript(w->uid, "terminated to reload the script");
			Fl::add_timeout(0, deferred_run, (void *) (intptr_t) w->uid);
		}
	}
	Fl::repeat_timeout(0.5, watch_file, w);
}

class Lua_Win : public Fl_Double_Window
{
public:
	Lua_Window *lw;
	Lua_Win(int W, int H, const char *l) : Fl_Double_Window(W, H, l), lw(NULL) {}
	int handle(int e) override
	{
		switch (e)
		{
		case FL_DND_ENTER:
		case FL_DND_DRAG:
		case FL_DND_RELEASE:
			return 1;
		case FL_PASTE:	// a file dropped
		{
			std::string t = Fl::event_text();
			size_t nl = t.find('\n');
			if (nl != std::string::npos)
				t.resize(nl);
			while (!t.empty() && (t.back() == '\r' || t.back() == ' '))
				t.pop_back();
			if (!t.compare(0, 7, "file://"))
			{
				t = t.substr(7);
				std::string d;	// %xx
				for (size_t i = 0; i < t.size(); i++)
					if (t[i] == '%' && i + 2 < t.size())
					{
						d += (char) strtol(t.substr(i + 1, 2).c_str(), NULL, 16);
						i += 2;
					}
					else
						d += t[i];
				t = d;
			}
			lw->path->value(t.c_str());
			file_entered(lw);
			return 1;
		}
		}
		if (e == FL_SHORTCUT && Fl::event_key() == FL_Escape)
			return 1;	// Escape is a key of the emulator
		return Fl_Double_Window::handle(e);
	}
};

static Lua_Window *new_window(void)
{
	if (lua_windows.size() >= 16)
		return NULL;
	Lua_Window *w = new Lua_Window;
	w->uid = next_uid++;
	// 25.12: the buttons are icons (FLTK symbols), their texts in the tooltips (the Russian texts did not fit)
	const int bw = 30, left = 10 + bw + 4 + bw, right = bw + 4 + bw + 10;
	const int W = 405, H = 244;
	Lua_Win *win = new Lua_Win(W, H, tr("Lua Script"));
	win->lw = w;
	w->win = win;
	Fl_Box *l1 = new Fl_Box(10, 6, 120, 18, tr("Script File"));
	l1->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	w->path = new Fl_Input(10, 24, W - 20, 24);
	w->path->when(FL_WHEN_CHANGED | FL_WHEN_ENTER_KEY_ALWAYS);
	w->path->callback(cb_path, w);
	w->browse = new Fl_Button(10, 52, bw, 24, "@-2fileopen");
	w->edit = new Fl_Button(14 + bw, 52, bw, 24, "@-2filenew");
	w->stop = new Fl_Button(W - right, 52, bw, 24, "@-4square");
	w->run = new Fl_Button(W - 10 - bw, 52, bw, 24, "@-2>");
	w->browse->tooltip(tr("Browse..."));
	w->edit->tooltip(tr("Edit"));
	w->stop->tooltip(tr("Stop"));
	w->run->tooltip(tr("Run"));
	w->browse->callback(cb_browse, w);
	w->edit->callback(cb_edit, w);
	w->stop->callback(cb_stop, w);
	w->run->callback(cb_run, w);
	w->stop->deactivate();
	w->edit->deactivate();
	Fl_Box *l2 = new Fl_Box(10, 80, 120, 18, tr("Output Console"));
	l2->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	w->buf = new Fl_Text_Buffer();
	w->console = new Fl_Text_Display(10, 98, W - 20, H - 108);
	w->console->buffer(w->buf);
	w->console->textfont(FL_COURIER);
	w->console->textsize(12);
	// Stop and Run move with the right edge, the file and the console grow
	Fl_Box *rs = new Fl_Box(left + 4, 98, W - left - right - 8, H - 108);
	rs->hide();
	win->resizable(rs);
	win->size_range(left + 12 + right, 117 + 60);
	win->end();
	win->callback(cb_close, w);
	lua_windows.push_back(w);
	OpenLuaContext(w->uid, console_print, on_start, on_stop);
	Debugger_Update_Z80_Hooks();
	// staggered beside the main window
	Fl_Window *main = Fl::first_window();
	while (main && main != Gui_Main_Window())
		main = Fl::next_window(main);
	if (main)
	{
		int n = (int) lua_windows.size() - 1;
		int x = main->x() + main->w() + 8 + n * 24, y = main->y() + n * 24;
		if (x + W > Fl::w())
			x = main->x() - W - 8 + n * 24;
		if (x < 0)
			x = n * 24;
		win->position(x, y);
	}
	win->show();
	Fl::add_timeout(0.5, watch_file, w);
	Gui_Update_Menu();
	return w;
}

// ---------------------------------------------------------------------------------------------------
// the commands and the menu

// MakeScriptPathAbsolute: the Lua folder, the program's folder, the current folder, extraDirToCheck
static const char *script_path_absolute(const char *filename, const char *extra)
{
	static char out[2048];
	if (!filename[0] || is_absolute(filename))
		return filename;
	const char *f = filename;
	while (f[0] == '.' && (f[1] == '/' || f[1] == '\\'))
		f += 2;
	const char *dirs[4] = { Lua_Dir, Gens_Path, "", extra };
	for (int i = 0; i < 4; i++)
	{
		if (!dirs[i])
			continue;
		snprintf(out, sizeof(out), "%s%s", dirs[i], f);
		char *bar = strchr(out, '|');
		if (bar)
			*bar = 0;
		bool ok = file_exists(out);
		if (bar)
			*bar = '|';
		if (ok)
			return out;
	}
	snprintf(out, sizeof(out), "%s%s", Lua_Dir, f);
	return out;
}

const char *GensOpenScript(const char *filename, const char *extraDirToCheck, bool makeSubservient)
{
	if (lua_windows.size() >= 16)
		return tr("Too many script windows are already open.");
	filename = script_path_absolute(filename, extraDirToCheck);
	Lua_Window *w = script_file_open(filename);
	if (!w)
	{
		w = new_window();
		if (!w)
			return tr("Too many script windows are already open.");
		w->subservient = makeSubservient;
		w->path->value(filename);
		file_entered(w);
		Gui_Main_Window_Focus();
	}
	else
	{
		RequestAbortLuaScript(w->uid, "terminated to restart because of a call to gens.openscript");
		Fl::add_timeout(0, deferred_run, (void *) (intptr_t) w->uid);
	}
	return NULL;
}

void Gui_Lua_Command(int command)
{
	if (command == GUI_LUA_NEW)
		new_window();
	else if (command == GUI_LUA_CLOSE_ALL)
	{
		for (int i = (int) lua_windows.size() - 1; i >= 0; i--)
			cb_close(NULL, lua_windows[i]);
	}
	else if (command >= GUI_LUA_WINDOW_FIRST && command < GUI_LUA_WINDOW_FIRST + 16)
	{
		size_t i = command - GUI_LUA_WINDOW_FIRST;
		if (i < lua_windows.size())
			lua_windows[i]->win->show();
	}
	else if (command >= GUI_LUA_RECENT_FIRST && command < GUI_LUA_RECENT_FIRST + MAX_RECENT_SCRIPTS)
	{
		char temp[1024];
		strcpy(temp, Recent_Scripts[command - GUI_LUA_RECENT_FIRST]);
		Lua_Window *open = temp[0] ? script_file_open(temp) : NULL;
		if (open)
			open->win->show();	// 25.12: already open: its window to the front (was: nothing)
		else if (temp[0])
		{
			Lua_Window *w = new_window();
			if (w)
			{
				w->path->value(temp);
				file_entered(w);
			}
		}
	}
	else if (command >= GUI_LUA_HOTKEY_FIRST && command < GUI_LUA_HOTKEY_FIRST + 16)
		CallRegisteredLuaFunctions((LuaCallID) (LUACALL_SCRIPT_HOTKEY_1 + command - GUI_LUA_HOTKEY_FIRST));
	Gui_Update_Menu();
}

int Lua_Window_Count(void) { return (int) lua_windows.size(); }
const char *Lua_Window_Title(int i) { return lua_windows[i]->win->label(); }
bool Lua_Script_Open(const char *path) { return script_file_open(path) != NULL; }

void Lua_Load_Config(void)
{
	for (int i = 0; i < MAX_RECENT_SCRIPTS; i++)
	{
		char key[16];
		snprintf(key, sizeof(key), "Script %d", i + 1);
		Ini_Get_String("General", key, "", Recent_Scripts[i], sizeof(Recent_Scripts[i]));
	}
}

void Lua_Save_Config(void (*set)(const char *section, const char *key, const char *value))
{
	for (int i = 0; i < MAX_RECENT_SCRIPTS; i++)
	{
		char key[16];
		snprintf(key, sizeof(key), "Script %d", i + 1);
		set("General", key, Recent_Scripts[i]);
	}
}

// quitting: the scripts are stopped (their frame advance loops end)
void Lua_Quit(void)
{
	StopAllLuaScripts();
}

// ---------------------------------------------------------------------------------------------------
// lua_host.h: what luascript.cpp takes from the interface

int Update_Emulation_One(HWND)
{
	Core_Emulate_Frame(1);
	Sound_Out_Frame(Sound_Out_Active() && !disableSound2);
	Gui_Redraw_Screen();
	return 1;
}

void Update_Emulation_One_Before(HWND)
{
	Update_Emulation_One_Before_Minimal();
}

void Update_Emulation_After_Controlled(HWND, bool flip)
{
	UpdateLagCount();
	Sound_Out_Frame(Sound_Out_Active() && !disableSound2);
	if (flip)
		Gui_Redraw_Screen();
}

void Update_Emulation_After_Fast(HWND)
{
	static int skipped;
	UpdateLagCount();
	Sound_Out_Frame(Sound_Out_Active() && !disableSound2);
	int skip = TurboMode ? 8 : Frame_Skip;
	if (skipped++ < skip)
		return;
	skipped = 0;
	Gui_Redraw_Screen();
}

void Prevent_Next_Frame_Skipping(void) {}

int Show_Genesis_Screen(void)
{
	Gui_Redraw_Screen();
	Video_Flush();
	return 1;
}

bool Step_Gens_MainLoop(bool allowSleep, bool allowEmulate)
{
	return Gui_Main_Loop_Step(allowSleep, allowEmulate);
}

int Set_Current_State(int Num, bool showOccupiedMessage, bool showEmptyMessage)
{
	Current_State = Num;
	char name[1024] = { 0 };
	Get_State_File_Name(name);
	char msg[64];
	if (file_exists(name))
	{
		if (showOccupiedMessage)
		{
			snprintf(msg, sizeof(msg), tr("SLOT %d [OCCUPIED]"), Current_State);
			Gui_Info(msg, 4000, true);
		}
	}
	else if (showEmptyMessage)
	{
		snprintf(msg, sizeof(msg), tr("SLOT %d [EMPTY]"), Current_State);
		Gui_Info(msg, 4000, true);
	}
	MustUpdateMenu = 1;
	return 1;
}

void GensReplayMovie(void)
{
	if (Game && MainMovie.File)
	{
		FlushMovieFile(&MainMovie);	// if it was recording
		MainMovie.Status = MOVIE_PLAYING;
		BeginMoviePlayback();
	}
}

int GensLoadRom(const char *filename)
{
	return Gui_Open_Rom(filename);
}

const char *GensPlayMovie(const char *filename, bool silent)
{
	return Gui_Play_Movie(filename, silent);
}

// MakeRomPathAbsolute: the ROM folder, the program's folder, extraDirToCheck
const char *MakeRomPathAbsolute(const char *filename, const char *extraDirToCheck)
{
	static char out[2048];
	if (!filename[0] || is_absolute(filename))
		return filename;
	const char *f = filename;
	while (f[0] == '.' && (f[1] == '/' || f[1] == '\\'))
		f += 2;
	const char *dirs[4] = { Rom_Dir, Gens_Path, extraDirToCheck, Rom_Dir };
	for (int i = 0; i < 4; i++)
	{
		if (!dirs[i] || !dirs[i][0])
			continue;
		snprintf(out, sizeof(out), "%s%s", dirs[i], f);
		char *bar = strchr(out, '|');
		if (bar)
			*bar = 0;
		bool ok = file_exists(out);
		if (bar)
			*bar = '|';
		if (ok || i == 3)
			return out;
	}
	return filename;
}

long long GetCurrentInputCondensed(void) { return Input_Get_Condensed(); }
long long PeekInputCondensed(void) { return Input_Peek_Condensed(); }
void SetNextInputCondensed(long long input, long long mask) { Input_Set_Next_Condensed(input, mask); }

extern "C" int Clear_Sound_Buffer(void)
{
	Sound_Out_Clear();
	return 1;
}

extern "C" void Put_Info_NonImmediate(char *Message, int Duration)
{
	Gui_Info(Message, Duration, false);
}

// gui.popup / input.popup: type 0 ok, 1 yesno, 2 yesnocancel, 3 okcancel, 4 abortretryignore
const char *Lua_Host_Popup(int uid, const char *text, const char *title, int type, int icon)
{
	(void) uid;
	(void) icon;
	Sound_Out_Clear();
	fl_message_title(title);
	switch (type)
	{
	default:
	case 0:
		fl_message("%s", text);
		return "ok";
	case 1:
		return fl_choice("%s", tr("No"), tr("Yes"), NULL, text) == 1 ? "yes" : "no";
	case 2:
	{
		int a = fl_choice("%s", tr("Cancel"), tr("Yes"), tr("No"), text);
		return a == 1 ? "yes" : a == 2 ? "no" : "cancel";
	}
	case 3:
		return fl_choice("%s", tr("Cancel"), "OK", NULL, text) == 1 ? "ok" : "cancel";
	case 4:
	{
		int a = fl_choice("%s", tr("Abort"), tr("Retry"), tr("Ignore"), text);
		return a == 1 ? "retry" : a == 2 ? "ignore" : "abort";
	}
	}
}

// input.prompt (IDD_PROMPT)
bool Lua_Host_Prompt(int uid, const char *text, const char *def, int maxlength, std::string &result)
{
	(void) uid;
	Sound_Out_Clear();
	Fl_Double_Window w(380, 130, tr("Input"));
	Fl_Box t1(10, 8, 360, 20, text);
	t1.align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
	char line2[64];
	snprintf(line2, sizeof(line2), tr("Maximum length is %i characters."), maxlength);
	Fl_Box t2(10, 28, 360, 20, line2);
	t2.align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	Fl_Input in(10, 56, 360, 26);
	in.maximum_size(maxlength > 0 ? maxlength : 1);
	in.value(def);
	Fl_Return_Button ok(200, 94, 80, 26, "OK");
	Fl_Button cancel(290, 94, 80, 26, tr("Cancel"));
	w.end();
	w.set_modal();
	int r = 0;
	ok.callback([](Fl_Widget *b, void *v) { *(int *) v = 1; b->window()->hide(); }, &r);
	cancel.callback([](Fl_Widget *b, void *) { b->window()->hide(); });
	w.show();
	in.take_focus();
	while (w.shown())
		Fl::wait();
	if (!r)
		return false;
	result = in.value();
	return true;
}

void Lua_Host_Busy(int uid, bool busy)
{
	Lua_Window *w = window_of(uid);
	if (w)
		set_title(w, busy);
}

// input.get: the keys through FLTK; the toggles (Caps, Num, Scroll Lock) as their state
bool Lua_Host_Key(int vk)
{
	switch (vk)
	{
	case 0x01: return Fl::get_key(FL_Button + 1) != 0;	// VK_LBUTTON
	case 0x02: return Fl::get_key(FL_Button + 3) != 0;	// VK_RBUTTON
	case 0x04: return Fl::get_key(FL_Button + 2) != 0;	// VK_MBUTTON
	case 0x10: return Fl::get_key(FL_Shift_L) || Fl::get_key(FL_Shift_R);
	case 0x11: return Fl::get_key(FL_Control_L) || Fl::get_key(FL_Control_R);
	case 0x12: return Fl::get_key(FL_Alt_L) || Fl::get_key(FL_Alt_R);
	case 0x14: return (Fl::event_state() & FL_CAPS_LOCK) != 0;
	case 0x90: return (Fl::event_state() & FL_NUM_LOCK) != 0;
	case 0x91: return (Fl::event_state() & FL_SCROLL_LOCK) != 0;
	}
	if (!BackgroundInput && !Gui_Window_Active())
		return false;
	int fl = Hotkeys_Vk_To_Fl(vk);
	return fl && Fl::get_key(fl) != 0;
}

void Lua_Host_Mouse(int &x, int &y)
{
	Video_Mouse(x, y);
}

void Lua_Host_Breakpoint(bool z80, const char *why)
{
	Debugger_Lua_Break(z80, why);
}

static void hard_reset_cb(void *) { Gui_Command(GUI_HARD_RESET); }
void Lua_Host_Hard_Reset(void)
{
	Fl::add_timeout(0, hard_reset_cb);	// as the posted command of Gens.exe: before the next frame
}

// ---------------------------------------------------------------------------------------------------
// the VDP for Lua (gens.readcell / writecell / readpalette / writepalette): ram_search.cpp of Gens.exe

bool ReadCellAtVDPAddress(unsigned short address, unsigned char *cell) {
	unsigned short scroll_begin, scroll_end, tableA_begin, tableA_end, tableB_begin, tableB_end;
	unsigned short tableW_begin, tableW_end, tableS_begin, tableS_end;

	scroll_begin = (VDP_Reg.H_Scr_Adr & 0x3F) << 10;
	if ((VDP_Reg.Set3 & 0x3) == 0x3)
		scroll_end = scroll_begin + 0x400;
	else if (VDP_Reg.Set3 & 0x3)
		scroll_end = scroll_begin + 0x3F4;
	else
		scroll_end = scroll_begin + 4;

	tableA_begin = (VDP_Reg.Pat_ScrA_Adr & 0x38) << 10;
	tableB_begin = (VDP_Reg.Pat_ScrB_Adr & 0x3) << 13;
	if (VDP_Reg.Set4 & 0x81)
	{
		tableW_begin = (VDP_Reg.Pat_Win_Adr & 0x3C) << 10;
		tableW_end = tableW_begin + 0x1000;
		tableS_begin = (VDP_Reg.Spr_Att_Adr & 0x7E) << 9;
	}
	else 
	{
		tableW_begin = (VDP_Reg.Pat_Win_Adr & 0x3E) << 10;
		tableW_end = tableW_begin + 0x800;
		tableS_begin = (VDP_Reg.Spr_Att_Adr & 0x7F) << 9;
	}
	tableS_end = tableS_begin + 640;
	unsigned char scrollsize = ((VDP_Reg.Scr_Size & 0x30) >> 2) | (VDP_Reg.Scr_Size & 0x3);
	switch (scrollsize & 0xF) {
		case 1:
		case 4:
			tableA_end = tableA_begin + 0x1000;
			tableB_end = tableB_begin + 0x1000;
			break;
		case 3:
		case 5:
		case 12:
			tableA_end = tableA_begin + 0x2000;
			tableB_end = tableB_begin + 0x2000;
			break;
		default:
			tableA_end = tableA_begin + 0x800;
			tableB_end = tableB_begin + 0x800;
			break;
	}

	// gens64 (25.12): the 32 bytes inside VRAM (r341 took any address up to FFFF: past its end into CRAM)
	if ((address > 0x10000 - 32) || ((address >= tableA_begin) && (address < tableA_end))
		|| ((address >= tableB_begin) && (address < tableB_end))
		|| ((address >= tableW_begin) && (address < tableW_end))
		|| ((address >= tableS_begin) && (address < tableS_end))
		|| ((address >= scroll_begin) && (address < scroll_end)))
		return false;

	memcpy(cell, &(VRam[address]), 32);
	Byte_Swap(cell,32);
	return true;
}

bool ReadVDPPaletteLine(unsigned short line, unsigned short *pal) {
	if (line > 3)
		return false;
	memcpy(pal, &CRam[line << 4], 32);
	return true;
}

bool WriteCellToVDPAddress(unsigned short address, unsigned char *cell) {
	unsigned short scroll_begin, scroll_end, tableA_begin, tableA_end, tableB_begin, tableB_end;
	unsigned short tableW_begin, tableW_end, tableS_begin, tableS_end;

	scroll_begin = (VDP_Reg.H_Scr_Adr & 0x3F) << 10;
	if ((VDP_Reg.Set3 & 0x3) == 0x3)
		scroll_end = scroll_begin + 0x400;
	else if (VDP_Reg.Set3 & 0x3)
		scroll_end = scroll_begin + 0x3F4;
	else
		scroll_end = scroll_begin + 4;

	tableA_begin = (VDP_Reg.Pat_ScrA_Adr & 0x38) << 10;
	tableB_begin = (VDP_Reg.Pat_ScrB_Adr & 0x3) << 13;
	if (VDP_Reg.Set4 & 0x81)
	{
		tableW_begin = (VDP_Reg.Pat_Win_Adr & 0x3C) << 10;
		tableW_end = tableW_begin + 0x1000;
		tableS_begin = (VDP_Reg.Spr_Att_Adr & 0x7E) << 9;
	}
	else 
	{
		tableW_begin = (VDP_Reg.Pat_Win_Adr & 0x3E) << 10;
		tableW_end = tableW_begin + 0x800;
		tableS_begin = (VDP_Reg.Spr_Att_Adr & 0x7F) << 9;
	}
	tableS_end = tableS_begin + 640;
	unsigned char scrollsize = ((VDP_Reg.Scr_Size & 0x30) >> 2) | (VDP_Reg.Scr_Size & 0x3);
	switch (scrollsize & 0xF) {
		case 1:
		case 4:
			tableA_end = tableA_begin + 0x1000;
			tableB_end = tableB_begin + 0x1000;
			break;
		case 3:
		case 5:
		case 12:
			tableA_end = tableA_begin + 0x2000;
			tableB_end = tableB_begin + 0x2000;
			break;
		default:
			tableA_end = tableA_begin + 0x800;
			tableB_end = tableB_begin + 0x800;
			break;
	}

	// gens64 (25.12): the 32 bytes inside VRAM (r341 took any address up to FFFF: past its end into CRAM)
	if ((address > 0x10000 - 32) || ((address >= tableA_begin) && (address < tableA_end))
		|| ((address >= tableB_begin) && (address < tableB_end))
		|| ((address >= tableW_begin) && (address < tableW_end))
		|| ((address >= tableS_begin) && (address < tableS_end))
		|| ((address >= scroll_begin) && (address < scroll_end)))
		return false;

	Byte_Swap(cell,32);
	memcpy(&(VRam[address]),cell,32);
	return true;
}

bool WriteVDPPaletteLine(unsigned short line, unsigned short *pal) {
	if (line > 3)
		return false;
	for (int i = 0; i < 16; i++) {
		if (pal[i] != 0xFFFF)
			CRam[(line << 4) + i] = pal[i];
	}
	CRam_Flag = 1;
	return true;
}
