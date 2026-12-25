// gens64: RAM Search and RAM Watch of gens-fltk (Tools), as the windows of Gens.exe (win32/ram_search.cpp,
// win32/ramwatch.cpp of Gens Re-Recording): the search is ram_search_engine.cpp; the watch list, its
// .wch files (the same format, Gens.exe reads them and the other way round), the recent files and the
// windows are here. Both windows are not modal and are updated every frame (Core_Ram_Search_Update).
// Differences from Gens.exe (marked "gens64"):
// - a .wch is written anew ("wb"): Gens.exe opened it "r+b" and left the end of a longer old file;
// - a .wch without the newline at its end, or with CR LF, is read;
// - separators show no address and no value.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef min	// core_compat.h (forced): the std headers need theirs
#undef max
#include <string>
#include <vector>
#include <algorithm>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Table_Row.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Round_Button.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/fl_ask.H>
#include <FL/fl_draw.H>
#include <FL/filename.H>

#include "fltk_gui.h"
#include "core_config.h"
#include "gens.h"
#include "Rom.h"
#include "vdp_io.h"
#include "ram_search_engine.h"

extern char Watch_Dir[1024];	// fltk_options.cpp ([General] Watch path)

// ---------------------------------------------------------------------------------------------------
// the watch list (ramwatch.cpp)

struct Watch
{
	unsigned int address;
	char size;		// 'b' 'w' 'd', 'S' separator
	char type;		// 's' 'u' 'h', 'S' separator
	bool wrong_endian;
	std::string comment;
	unsigned int value;
};

#define MAX_WATCH_COUNT 1024
#define MAX_RECENT_WATCHES 5
static std::vector<Watch> watches;
static char recent[MAX_RECENT_WATCHES][1024];
static std::string current_file;
static bool file_changed, auto_load, save_window_pos;
static int window_x, window_y;

static unsigned int current_value(const Watch &w)
{
	if (w.size == 'S')
		return 0;
	return ReadValueAtHardwareAddress(w.address, w.size == 'd' ? 4 : w.size == 'w' ? 2 : 1);
}

static bool same_watch(const Watch &l, const Watch &r)
{
	if (r.size == 'S')
		return false;
	return l.address == r.address && l.size == r.size && l.type == r.type;
}

static void watch_window_update(void);

// InsertWatch(Watch, Comment, i): append (i = the count) or replace
static bool insert_watch(Watch w, const std::string &comment, int i)
{
	if (i >= (int) watches.size())
	{
		for (const Watch &o : watches)
			if (same_watch(o, w))
				return false;
		if ((int) watches.size() >= MAX_WATCH_COUNT)
			return false;
		w.comment = comment;
		w.value = current_value(w);
		watches.push_back(w);
	}
	else
	{
		w.comment = comment;
		w.value = current_value(w);
		watches[i] = w;
	}
	file_changed = true;
	watch_window_update();
	return true;
}

static void add_recent(const char *name)
{
	char tmp[1024];
	snprintf(tmp, sizeof(tmp), "%s", name);
	int found = MAX_RECENT_WATCHES - 1;
	for (int i = 0; i < MAX_RECENT_WATCHES; i++)
		if (!strcmp(recent[i], tmp))
		{
			found = i;
			break;
		}
	for (int i = found; i > 0; i--)
		strcpy(recent[i], recent[i - 1]);
	strcpy(recent[0], tmp);
}

static bool write_watches(const char *name)
{
	FILE *f = fopen(name, "wb");	// gens64: "wb" (Gens.exe: "r+b", the end of a longer old file stayed)
	if (!f)
	{
		fl_alert(tr("Cannot write %s"), name);
		return false;
	}
	fputc(SegaCD_Started ? '1' : (_32X_Started ? '2' : '0'), f);
	fputc('\n', f);
	fprintf(f, "%d\n", (int) watches.size());
	for (size_t i = 0; i < watches.size(); i++)
		fprintf(f, "%05X\t%08X\t%c\t%c\t%d\t%s\n", (unsigned) i, watches[i].address, watches[i].size, watches[i].type,
			watches[i].wrong_endian ? 1 : 0, watches[i].comment.c_str());
	fclose(f);
	file_changed = false;
	return true;
}

static std::string default_name(void)
{
	return std::string(Rom_Name[0] ? Rom_Name : "watches") + ".wch";
}

// Save_Watches: Save As
static bool save_watches_as(void)
{
	Fl_Native_File_Chooser fc;
	fc.title(tr("Save Watches"));
	fc.type(Fl_Native_File_Chooser::BROWSE_SAVE_FILE);
	fc.filter(tr_filter("Gens Watchlist\t*.wch\nAll files\t*").c_str());
	fc.options(Fl_Native_File_Chooser::SAVEAS_CONFIRM | Fl_Native_File_Chooser::USE_FILTER_EXT);
	Gui_Chooser_Start(fc, Watch_Dir, default_name().c_str());
	if (fc.show() != 0)
		return false;
	std::string name = fc.filename();
	if (!strchr(fl_filename_name(name.c_str()), '.'))
		name += ".wch";
	if (!write_watches(name.c_str()))
		return false;
	current_file = name;
	add_recent(name.c_str());
	watch_window_update();
	return true;
}

// QuickSaveWatches
static bool quick_save_watches(void)
{
	if (!file_changed)
		return true;
	if (current_file.empty())
		return save_watches_as();
	return write_watches(current_file.c_str());
}

// AskSave: false only if a save was tried and failed, or Cancel
static bool ask_save(void)
{
	if (!file_changed)
		return true;
	int a = fl_choice(tr("Save Changes?"), tr("Cancel"), tr("Yes"), tr("No"));
	if (a == 1)
		return quick_save_watches();
	return a == 2;
}

// ResetWatches
static bool reset_watches(void)
{
	if (!ask_save())
		return false;
	watches.clear();
	file_changed = false;
	current_file.clear();
	watch_window_update();
	return true;
}

// Load_Watches(clear, filename)
bool Ram_Watch_Load_File(bool clear, const char *name)
{
	FILE *f = fopen(name, "rb");
	if (!f)
	{
		fl_alert(tr("Error opening file %s"), name);
		return false;
	}
	if (clear && !reset_watches())
	{
		fclose(f);
		return false;
	}
	current_file = name;
	add_recent(name);
	char line[1100];
	char mode = 0;
	if (fgets(line, sizeof(line), f))
		mode = line[0];
	if ((mode == '1' && !SegaCD_Started) || (mode == '2' && !_32X_Started))
	{
		const char *device = mode > '1' ? "32X" : "SegaCD";
		fl_message(tr("Warning: %s not started.\nWatches for %s addresses will be ignored."), device, device);
	}
	int add = 0;
	if (fgets(line, sizeof(line), f))
		sscanf(line, "%d", &add);
	for (int i = 0; i < add; i++)
	{
		do
		{
			if (!fgets(line, sizeof(line), f))
				line[0] = 0;
		} while (line[0] == '\n' || line[0] == '\r');
		if (!line[0])
			break;
		Watch w = Watch();
		unsigned int address = 0;
		char size = 'b', type = 's';
		int wrong = 0;
		if (sscanf(line, "%*05X%*c%08X%*c%c%*c%c%*c%d", &address, &size, &type, &wrong) < 3)
			continue;
		w.address = address;
		w.size = size;
		w.type = type;
		w.wrong_endian = false;
		// the comment: after the last tab, without CR / LF (gens64: also without a newline at the end)
		char *comment = strrchr(line, '\t');
		comment = comment ? comment + 1 : line + strlen(line);
		comment[strcspn(comment, "\r\n")] = 0;
		insert_watch(w, comment, (int) watches.size());
	}
	fclose(f);
	file_changed = false;
	watch_window_update();
	return true;
}

static bool open_watches(bool clear)
{
	Fl_Native_File_Chooser fc;
	fc.title(clear ? tr("Load Watches") : tr("Append Watches"));
	fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
	fc.filter(tr_filter("Gens Watchlist\t*.wch\nAll files\t*").c_str());
	Gui_Chooser_Start(fc, Watch_Dir, NULL);
	if (fc.show() != 0)
		return false;
	return Ram_Watch_Load_File(clear, fc.filename());
}

// OpenRWRecentFile
static void open_recent(int n)
{
	if (n < 0 || n >= MAX_RECENT_WATCHES || !recent[n][0])
		return;
	std::string name = recent[n];
	if (!reset_watches())
		return;
	FILE *f = fopen(name.c_str(), "rb");
	if (!f)
	{
		if (fl_choice(tr("Error opening file %s.\nRemove it from the list?"), tr("No"), tr("Yes"), NULL, name.c_str()) == 1)
		{
			for (int i = n; i < MAX_RECENT_WATCHES - 1; i++)
				strcpy(recent[i], recent[i + 1]);
			recent[MAX_RECENT_WATCHES - 1][0] = 0;
			watch_window_update();
		}
		return;
	}
	fclose(f);
	Ram_Watch_Load_File(false, name.c_str());
}

// ---------------------------------------------------------------------------------------------------
// a list of rows drawn on demand (the virtual list views of Gens.exe)

class Ram_Table : public Fl_Table_Row
{
public:
	typedef void (*Cell_Fn)(int row, int col, char *text, size_t n, Fl_Color *color);
	Cell_Fn cell;
	std::vector<const char *> headers;
	void (*double_click)(int row);

	Ram_Table(int X, int Y, int W, int H) : Fl_Table_Row(X, Y, W, H), cell(NULL), double_click(NULL)
	{
		type(SELECT_MULTI);
		row_header(0);
		col_header(1);
		col_header_height(22);
		row_height_all(18);
		col_resize(1);
		end();
	}

	std::vector<int> selected(void)
	{
		std::vector<int> v;
		for (int r = 0; r < rows(); r++)
			if (row_selected(r))
				v.push_back(r);
		return v;
	}

	int first_selected(void)
	{
		for (int r = 0; r < rows(); r++)
			if (row_selected(r))
				return r;
		return -1;
	}

	void select_only(int r)
	{
		select_all_rows(0);
		if (r >= 0 && r < rows())
		{
			select_row(r, 1);
			row_position(std::max(0, std::min(r, rows() - 1)));
		}
	}

	int handle(int e) FL_OVERRIDE
	{
		if (e == FL_PUSH && Fl::event_clicks() && Fl::event_button() == FL_LEFT_MOUSE && double_click)
		{
			int R, C;
			ResizeFlag rf;
			if (cursor2rowcol(R, C, rf) == CONTEXT_CELL)
			{
				int rv = Fl_Table_Row::handle(e);
				double_click(R);
				return rv;
			}
		}
		return Fl_Table_Row::handle(e);
	}

protected:
	void draw_cell(TableContext context, int R, int C, int X, int Y, int W, int H) FL_OVERRIDE
	{
		switch (context)
		{
		case CONTEXT_STARTPAGE:
			fl_font(FL_COURIER, 13);
			return;
		case CONTEXT_COL_HEADER:
			fl_push_clip(X, Y, W, H);
			fl_draw_box(FL_THIN_UP_BOX, X, Y, W, H, FL_BACKGROUND_COLOR);
			fl_color(FL_FOREGROUND_COLOR);
			fl_font(FL_HELVETICA, 12);
			fl_draw(C < (int) headers.size() ? headers[C] : "", X + 4, Y, W - 6, H, FL_ALIGN_LEFT);
			fl_font(FL_COURIER, 13);
			fl_pop_clip();
			return;
		case CONTEXT_CELL:
		{
			char text[160] = "";
			Fl_Color color = FL_FOREGROUND_COLOR;
			if (cell)
				cell(R, C, text, sizeof(text), &color);
			fl_push_clip(X, Y, W, H);
			Fl_Color bg = row_selected(R) ? FL_SELECTION_COLOR
				: (R & 1) ? fl_color_average(FL_BACKGROUND2_COLOR, FL_FOREGROUND_COLOR, 0.94f) : FL_BACKGROUND2_COLOR;
			fl_color(bg);
			fl_rectf(X, Y, W, H);
			fl_color(row_selected(R) ? fl_contrast(color, FL_SELECTION_COLOR) : color);
			fl_font(FL_COURIER, 13);
			fl_draw(text, X + 4, Y, W - 6, H, FL_ALIGN_LEFT);
			fl_pop_clip();
			return;
		}
		default:
			return;
		}
	}
};

static Fl_Color eliminated_color(void)
{
	return Theme_Dark() ? fl_rgb_color(240, 110, 110) : fl_rgb_color(192, 64, 64);
}

// ---------------------------------------------------------------------------------------------------
// Edit Watch (EditWatchProc): a new watch (index = the count) or a change of one

static int edit_watch_dialog(int index, Watch w)
{
	bool editing = index < (int) watches.size();
	Fl_Double_Window win(380, 300, editing ? tr("Edit Watch") : tr("Add Watch"));
	Fl_Input address(110, 12, 100, 24, tr("Address:"));
	char text[32];
	snprintf(text, sizeof(text), "%08X", w.address);
	address.value(text);
	Fl_Input notes(110, 42, 255, 24, tr("Notes:"));
	notes.value(w.comment.c_str());
	Fl_Group size_group(10, 90, 170, 100, tr("Data Size"));
	size_group.box(FL_ENGRAVED_BOX);
	size_group.align(FL_ALIGN_TOP_LEFT);
	Fl_Round_Button b1(20, 98, 150, 22, tr("1 byte")), b2(20, 122, 150, 22, tr("2 bytes")), b4(20, 146, 150, 22, tr("4 bytes"));
	for (Fl_Round_Button *b : { &b1, &b2, &b4 })
		b->type(FL_RADIO_BUTTON);
	(w.size == 'd' ? b4 : w.size == 'w' ? b2 : b1).setonly();
	size_group.end();
	Fl_Group type_group(195, 90, 170, 100, tr("Data Type"));
	type_group.box(FL_ENGRAVED_BOX);
	type_group.align(FL_ALIGN_TOP_LEFT);
	Fl_Round_Button ts(205, 98, 150, 22, tr("Signed")), tu(205, 122, 150, 22, tr("Unsigned")), th(205, 146, 150, 22, tr("Hexadecimal"));
	for (Fl_Round_Button *b : { &ts, &tu, &th })
		b->type(FL_RADIO_BUTTON);
	(w.type == 'h' ? th : w.type == 'u' ? tu : ts).setonly();
	type_group.end();
	// the advanced ways (decimal): an offset, a range, steps
	Fl_Input offset(70, 202, 60, 22, tr("Offset:")), range(210, 202, 60, 22, tr("Range:"));
	Fl_Input step(70, 230, 60, 22, tr("Step:")), count(210, 230, 60, 22, tr("Count:"));
	if (editing)
	{
		range.deactivate();
		step.deactivate();
		count.deactivate();
	}
	Fl_Button help(10, 264, 60, 26, tr("Help"));
	Fl_Return_Button ok(200, 264, 80, 26, "OK");
	Fl_Button cancel(290, 264, 80, 26, tr("Cancel"));
	win.end();
	win.set_modal();
	int result = -1;
	help.callback([](Fl_Widget *, void *) {
		fl_message(tr("Edit Watch Help\n-----------------\nBasic Usage:\n"
			"Enter an Address to watch. Example: FF1234. Select the size of the data: 1, 2, or 4 bytes.  Select the display "
			"type of the data: signed, unsigned, or hexadecimal.  Optionally, add a note.\n\nAdvanced Usage:\n"
			"Note that all the advanced options are specified in decimal values, not hexadecimal.\n"
			"There are 3 other ways to add watches.\n"
			"1) Specify an Offset, and a watch will be created for the address at Address+Offset.\n"
			"2) Specify a Range Length, and multiple watches will be created, covering all memory from Address to Address+Length-1.\n"
			"3) Specify a Step, Step Count, and (optionally) an Offset, and Step Count watches will be created, the first at "
			"Address+Offset+(1*Step), the second at Address+Offset+(2*Step), and so on.  This is useful for watching arrays of structures."));
	});
	ok.callback([](Fl_Widget *b, void *r) { *(int *) r = 1; b->window()->hide(); }, &result);
	cancel.callback([](Fl_Widget *b, void *r) { *(int *) r = 0; b->window()->hide(); }, &result);
	win.callback([](Fl_Widget *wd, void *r) { *(int *) r = 0; wd->hide(); }, &result);
	win.show();
	Theme_Window_Shown(&win);
	for (;;)
	{
		result = -1;
		while (win.shown() && result < 0)
			Fl::wait();
		if (result != 1)
			return 0;
		// GetDlgItemTextAsInt: the last maxLen characters, letter O as zero, empty = 0
		auto read = [](Fl_Input &in, size_t maxlen, bool hex, bool &bad) -> int {
			std::string s = in.value();
			if (s.size() > maxlen)
				s = s.substr(s.size() - maxlen);
			for (char &c : s)
				if (toupper((unsigned char) c) == 'O')
					c = '0';
			if (s.empty())
				return 0;
			unsigned int v = 0;
			int iv = 0;
			if ((hex ? sscanf(s.c_str(), "%X", &v) : sscanf(s.c_str(), "%d", &iv)) != 1)
			{
				fl_alert(tr("Could not recognize input as a number: \"%s\""), s.c_str());
				bad = true;
			}
			return hex ? (int) v : iv;
		};
		bool bad = false;
		Watch t = Watch();
		t.size = b4.value() ? 'd' : b2.value() ? 'w' : 'b';
		t.type = th.value() ? 'h' : tu.value() ? 'u' : 's';
		unsigned int addr = (unsigned int) read(address, 8, true, bad);
		int rsize = read(range, 4, false, bad), off = read(offset, 4, false, bad);
		int st = read(step, 4, false, bad), stc = read(count, 4, false, bad);
		if (bad)
		{
			win.show();
			continue;
		}
		std::string note = notes.value();
		int sval = t.size == 'd' ? 4 : t.size == 'w' ? 2 : 1;
		auto add = [&](unsigned int a, const std::string &c, int i) -> bool {
			if ((a & ~0xFFFFFF) == ~0xFFFFFFu)
				a &= 0xFFFFFF;
			t.address = a;
			if (!IsHardwareRAMAddressValid(a))
				return false;
			insert_watch(t, c, i);
			return true;
		};
		int i = index;
		if (!rsize && !st)
		{
			if (!add(addr + off, note, i))
				fl_alert(tr("Invalid Address: %X"), addr + off);
		}
		else if (rsize)
		{
			for (int r = 0; r < rsize; r += sval, i++)
				if (!add(addr + r, note + " [" + std::to_string(r) + "]", i))
				{
					fl_alert(tr("Invalid Address: %X (%#X in range)"), addr + r, r);
					break;
				}
		}
		else
		{
			addr += off;
			for (int s = 0; s < stc; s++, i++)
				if (!add(addr + st * s, note + " [step " + std::to_string(s) + "]", i))
				{
					fl_alert(tr("Invalid Address: %X (step number %d)"), addr + st * s, s);
					break;
				}
		}
		file_changed = true;
		return 1;
	}
}

// InsertWatch(Watch, parent): asks for the name (PromptWatchNameProc)
static bool insert_watch_ask(const Watch &w)
{
	for (const Watch &o : watches)
		if (same_watch(o, w))
			return false;
	const char *name = fl_input(tr("Enter a name for this RAM address."), "");
	if (!name)
		return false;
	return insert_watch(w, name, (int) watches.size());
}

// ---------------------------------------------------------------------------------------------------
// the RAM Watch window (RamWatchProc)

class Watch_Window : public Fl_Double_Window
{
public:
	Watch_Window(int W, int H, const char *l) : Fl_Double_Window(W, H, l) {}
	int handle(int e) FL_OVERRIDE;
};

static Watch_Window *ww;
static Ram_Table *ww_table;
static Fl_Menu_Bar *ww_menu;
static Fl_Button *ww_buttons[7];

static void watch_cell(int row, int col, char *text, size_t n, Fl_Color *color)
{
	if (row < 0 || row >= (int) watches.size())
		return;
	const Watch &w = watches[row];
	(void) color;
	switch (col)
	{
	case 0:
		if (w.size != 'S')	// gens64: no address / value on separators
			snprintf(text, n, "%08X", w.address);
		break;
	case 1:
		if (w.size != 'S')
			Ram_Search_Format(text, n, (int) w.value, w.size, w.type);
		break;
	case 2:
		snprintf(text, n, "%s", w.comment.c_str());
		break;
	}
}

static void ww_edit(int row);
static void ww_command(Fl_Widget *, void *v);
enum { WW_NEW_LIST, WW_OPEN, WW_SAVE, WW_SAVE_AS, WW_APPEND, WW_AUTOLOAD, WW_SAVE_POS, WW_CLOSE,
	WW_NEW, WW_EDIT, WW_REMOVE, WW_DUPLICATE, WW_SEPARATOR, WW_UP, WW_DOWN, WW_RECENT = 100 };

static void ww_build_menu(void)
{
	if (!ww_menu)
		return;
	ww_menu->clear();
	Lang_Menu_Add(ww_menu, "&File/&New list", FL_CTRL + 'n', ww_command, (void *) WW_NEW_LIST);
	Lang_Menu_Add(ww_menu, "&File/&Open...", FL_CTRL + 'o', ww_command, (void *) WW_OPEN);
	Lang_Menu_Add(ww_menu, "&File/&Save", FL_CTRL + 's', ww_command, (void *) WW_SAVE);
	Lang_Menu_Add(ww_menu, "&File/Sa&ve As...", FL_CTRL + FL_SHIFT + 's', ww_command, (void *) WW_SAVE_AS);
	Lang_Menu_Add(ww_menu, "&File/&Append file...", 0, ww_command, (void *) WW_APPEND, FL_MENU_DIVIDER);
	bool any = false;
	for (int i = 0; i < MAX_RECENT_WATCHES; i++)
		if (recent[i][0])
		{
			char label[1100];
			std::string name = recent[i];
			if (name.size() > 120)
				name = "..." + name.substr(name.size() - 117);
			// '/' and '&' are menu syntax in FLTK
			std::string esc;
			for (char c : name)
			{
				if (c == '/' || c == '\\' || c == '&' || c == '_')
					esc += '\\';
				esc += c;
			}
			snprintf(label, sizeof(label), "&File/&Recent/&%d. %s", (i + 1) % 10, esc.c_str());
			Lang_Menu_Add(ww_menu, label, 0, ww_command, (void *) (intptr_t) (WW_RECENT + i));
			any = true;
		}
	if (!any)
		Lang_Menu_Add(ww_menu, "&File/&Recent", 0, NULL, NULL, FL_MENU_INACTIVE);
	Lang_Menu_Add(ww_menu, "&File/Auto-&load", 0, ww_command, (void *) WW_AUTOLOAD, FL_MENU_TOGGLE | (auto_load ? FL_MENU_VALUE : 0));
	Lang_Menu_Add(ww_menu, "&File/Save &Window Position", 0, ww_command, (void *) WW_SAVE_POS,
		FL_MENU_TOGGLE | FL_MENU_DIVIDER | (save_window_pos ? FL_MENU_VALUE : 0));
	Lang_Menu_Add(ww_menu, "&File/&Close", FL_ALT + FL_F + 4, ww_command, (void *) WW_CLOSE);
	Lang_Menu_Add(ww_menu, "&Watches/&New Watch", 'n', ww_command, (void *) WW_NEW);
	Lang_Menu_Add(ww_menu, "&Watches/&Edit Watch", 'e', ww_command, (void *) WW_EDIT);
	Lang_Menu_Add(ww_menu, "&Watches/&Remove Watch", 'r', ww_command, (void *) WW_REMOVE);
	Lang_Menu_Add(ww_menu, "&Watches/Duplicate Watch", 'a', ww_command, (void *) WW_DUPLICATE);
	Lang_Menu_Add(ww_menu, "&Watches/Insert &Separator", 's', ww_command, (void *) WW_SEPARATOR, FL_MENU_DIVIDER);
	Lang_Menu_Add(ww_menu, "&Watches/Move &Up", 'u', ww_command, (void *) WW_UP);
	Lang_Menu_Add(ww_menu, "&Watches/Move &Down", 'd', ww_command, (void *) WW_DOWN);
}

static void watch_window_update(void)
{
	if (!ww)
		return;
	if (ww_table->rows() != (int) watches.size())
		ww_table->rows((int) watches.size());
	ww_build_menu();
	std::string title = tr("RAM Watch");
	if (!current_file.empty())
		title += std::string(" - ") + fl_filename_name(current_file.c_str());
	if (file_changed)
		title += " *";
	ww->copy_label(title.c_str());
	ww_table->redraw();
}

static void ww_edit(int row)
{
	if (row < 0 || row >= (int) watches.size())
		return;
	if (watches[row].size == 'S')
		return;
	edit_watch_dialog(row, watches[row]);
	ww_table->select_only(row);
	watch_window_update();
}

static void ww_close(void)
{
	if (save_window_pos)
	{
		window_x = ww->x();
		window_y = ww->y();
	}
	ww->hide();
}

static void ww_command(Fl_Widget *, void *v)
{
	int c = (int) (intptr_t) v;
	int sel = ww_table->first_selected();
	switch (c)
	{
	case WW_NEW_LIST: reset_watches(); break;
	case WW_OPEN: open_watches(true); break;
	case WW_SAVE: quick_save_watches(); break;
	case WW_SAVE_AS: save_watches_as(); break;
	case WW_APPEND: open_watches(false); break;
	case WW_AUTOLOAD: auto_load = !auto_load; break;
	case WW_SAVE_POS: save_window_pos = !save_window_pos; break;
	case WW_CLOSE: ww_close(); return;
	case WW_NEW:
	{
		Watch w = Watch();
		w.size = 'b';
		w.type = 's';
		edit_watch_dialog((int) watches.size(), w);
		break;
	}
	case WW_EDIT: ww_edit(sel); break;
	case WW_REMOVE:
	{
		std::vector<int> s = ww_table->selected();
		for (int i = (int) s.size() - 1; i >= 0; i--)
			watches.erase(watches.begin() + s[i]);
		if (!s.empty())
			file_changed = true;
		ww_table->select_all_rows(0);
		break;
	}
	case WW_DUPLICATE:
		if (sel >= 0)
		{
			Watch w = watches[sel];
			w.comment.clear();
			edit_watch_dialog((int) watches.size(), w);
		}
		break;
	case WW_SEPARATOR:
	{
		Watch w = Watch();
		w.size = 'S';
		w.type = 'S';
		insert_watch(w, "----------------------------", (int) watches.size());
		break;
	}
	case WW_UP:
		if (sel > 0)
		{
			std::swap(watches[sel], watches[sel - 1]);
			file_changed = true;
			ww_table->select_only(sel - 1);
		}
		break;
	case WW_DOWN:
		if (sel >= 0 && sel < (int) watches.size() - 1)
		{
			std::swap(watches[sel], watches[sel + 1]);
			file_changed = true;
			ww_table->select_only(sel + 1);
		}
		break;
	default:
		if (c >= WW_RECENT && c < WW_RECENT + MAX_RECENT_WATCHES)
			open_recent(c - WW_RECENT);
		break;
	}
	watch_window_update();
}

// a .wch dropped on the window (WM_DROPFILES)
int Watch_Window::handle(int e)
{
	switch (e)
	{
	case FL_DND_ENTER:
	case FL_DND_DRAG:
	case FL_DND_RELEASE:
		return 1;
	case FL_PASTE:
	{
		std::string text = Fl::event_text() ? Fl::event_text() : "";
		std::string first = text.substr(0, text.find('\n'));
		if (first.compare(0, 7, "file://") == 0)
		{
			first = first.substr(7);
			char decoded[2048];
			snprintf(decoded, sizeof(decoded), "%s", first.c_str());
			fl_decode_uri(decoded);
			first = decoded;
		}
		while (!first.empty() && (first.back() == '\r' || first.back() == '\n'))
			first.pop_back();
		if (!first.empty())
			Ram_Watch_Load_File(true, first.c_str());
		return 1;
	}
	case FL_KEYBOARD:
		// the keys of the Watches menu without a modifier (the accelerators of Gens.exe), also with the
		// list in focus; Delete removes as well
		if (Fl::event_key() == FL_Delete)
		{
			ww_command(NULL, (void *) WW_REMOVE);
			return 1;
		}
		if (Fl::event_key() == FL_Enter || Fl::event_key() == FL_KP_Enter)
		{
			ww_command(NULL, (void *) WW_EDIT);
			return 1;
		}
		break;
	}
	return Fl_Double_Window::handle(e);
}

void Gui_Ram_Watch(void)
{
	if (!ww)
	{
		const int W = 400, H = 380;
		ww = new Watch_Window(W, H, tr("RAM Watch"));
		ww_menu = new Fl_Menu_Bar(0, 0, W, 26);
		ww_table = new Ram_Table(8, 34, W - 110, H - 42);
		ww_table->cols(3);
		ww_table->col_width(0, 80);
		ww_table->col_width(1, 90);
		ww_table->col_width(2, W - 110 - 80 - 90 - 20);
		ww_table->headers = { tr("Address"), tr("Value"), tr("Notes") };
		ww_table->cell = watch_cell;
		ww_table->double_click = ww_edit;
		static const char *labels[] = { "Edit", "Remove", "New", "Duplicate", "Separator", "@8->", "@2->" };
		static const int cmds[] = { WW_EDIT, WW_REMOVE, WW_NEW, WW_DUPLICATE, WW_SEPARATOR, WW_UP, WW_DOWN };
		for (int i = 0; i < 7; i++)
		{
			int y = 34 + i * 32 + (i >= 5 ? 16 : 0);
			ww_buttons[i] = i < 5 ? new Fl_Button(W - 94, y, 86, 26, tr(labels[i]))
				: new Fl_Button(W - 94 + (i - 5) * 44, 34 + 5 * 32 + 16, 42, 26, labels[i]);
			ww_buttons[i]->callback(ww_command, (void *) (intptr_t) cmds[i]);
			if (i < 5)
				ww_buttons[i]->labelsize(12);	// the Russian texts fit
		}
		Fl_Box *rest = new Fl_Box(W - 94, H - 10, 1, 1);
		rest->hide();
		ww->resizable(ww_table);
		ww->size_range(300, 240);
		ww->callback([](Fl_Widget *, void *) { ww_close(); });
		ww->end();
		if (save_window_pos && (window_x || window_y))
			ww->position(window_x, window_y);
		else
			Gui_Place_Tool_Window(ww);
	}
	for (Watch &w : watches)
		w.value = current_value(w);
	watch_window_update();
	ww->show();
	Theme_Window_Shown(ww);
}

static void watch_frame(void)
{
	if (!ww || !ww->shown())
		return;
	bool changed = false;
	for (Watch &w : watches)
	{
		unsigned int v = current_value(w);
		if (v != w.value)
		{
			w.value = v;
			changed = true;
		}
	}
	if (changed)
		ww_table->redraw();
}

// ---------------------------------------------------------------------------------------------------
// the RAM Search window (RamSearchProc)

static Fl_Double_Window *sw;
static Ram_Table *sw_table;
static Fl_Round_Button *sw_op[8], *sw_cmp[4], *sw_size[3], *sw_type[3];
static Fl_Input *sw_diff, *sw_mod, *sw_value, *sw_address, *sw_changes;
static Fl_Check_Button *sw_misalign, *sw_auto;
static Fl_Button *sw_undo, *sw_watch, *sw_eliminate;
static bool autosearch, autosearch_retry;
static const char OPS[] = { '<', '>', 'l', 'm', '=', '!', 'd', '%' };
static const char CMPS[] = { 'r', 's', 'a', 'n' };

static void search_cell(int row, int col, char *text, size_t n, Fl_Color *color)
{
	if (row < 0 || row >= Ram_Search_Count())
		return;
	char size = Ram_Search_Size(), type = Ram_Search_Type();
	switch (col)
	{
	case 0: snprintf(text, n, "%08X", Ram_Search_Address(row)); break;
	case 1: Ram_Search_Format(text, n, Ram_Search_Value(row), size, type); break;
	case 2: Ram_Search_Format(text, n, Ram_Search_Previous(row), size, type); break;
	case 3: snprintf(text, n, "%d", Ram_Search_Changes(row)); break;
	}
	if (!Ram_Search_Satisfied(row))
		*color = eliminated_color();	// tint red the items a search now would eliminate
}

// UpdateRamSearchTitleBar
static void search_title(void)
{
	if (!sw)
		return;
	char title[128];
	int poss = Ram_Search_Count(), regions = Ram_Search_Regions();
	if (poss <= 0)
		snprintf(title, sizeof(title), tr("RAM Search"));
	else if (Lang_Russian())
		snprintf(title, sizeof(title), tr("RAM Search - %d Possibilities (%d Regions)"), poss, regions);
	else
		snprintf(title, sizeof(title), "RAM Search - %d Possibilit%s (%d Region%s)", poss, poss == 1 ? "y" : "ies",
			regions, regions == 1 ? "" : "s");
	sw->copy_label(title);
}

static void search_refresh(void)
{
	if (!sw)
		return;
	if (sw_table->rows() != Ram_Search_Count())
	{
		sw_table->select_all_rows(0);
		sw_table->rows(Ram_Search_Count());
	}
	search_title();
	int u = Ram_Search_Undo_Type();
	sw_undo->label(u == 2 || u == -1 ? tr("Redo") : tr("Undo"));
	if (u > 0)
		sw_undo->activate();
	else
		sw_undo->deactivate();
	bool any = sw_table->first_selected() >= 0;
	if (any)
	{
		sw_watch->activate();
		sw_eliminate->activate();
	}
	else
	{
		sw_watch->deactivate();
		sw_eliminate->deactivate();
	}
	if (Ram_Search_Size() == 'b')
		sw_misalign->deactivate();
	else
		sw_misalign->activate();
	sw_table->redraw();
}

// the choices of the window into the search
static void search_apply_compare(void)
{
	char o = '=', c = 's';
	for (int i = 0; i < 8; i++)
		if (sw_op[i]->value())
			o = OPS[i];
	for (int i = 0; i < 4; i++)
		if (sw_cmp[i]->value())
			c = CMPS[i];
	const char *value = c == 's' ? sw_value->value() : c == 'a' ? sw_address->value() : c == 'n' ? sw_changes->value() : "";
	const char *param = o == 'd' ? sw_diff->value() : o == '%' ? sw_mod->value() : "";
	Ram_Search_Set_Compare(c, o, value, param);
	// the fields of the choices not taken are inactive
	(o == 'd' ? (void) sw_diff->activate() : (void) sw_diff->deactivate());
	(o == '%' ? (void) sw_mod->activate() : (void) sw_mod->deactivate());
	(c == 's' ? (void) sw_value->activate() : (void) sw_value->deactivate());
	(c == 'a' ? (void) sw_address->activate() : (void) sw_address->deactivate());
	(c == 'n' ? (void) sw_changes->activate() : (void) sw_changes->deactivate());
}

static void cb_compare(Fl_Widget *w, void *)
{
	search_apply_compare();
	// a radio button with a field: the cursor into the field (SelectEditControl)
	Fl_Input *field = w == sw_op[6] ? sw_diff : w == sw_op[7] ? sw_mod : w == sw_cmp[1] ? sw_value
		: w == sw_cmp[2] ? sw_address : w == sw_cmp[3] ? sw_changes : NULL;
	if (field && Fl::event() == FL_RELEASE)
	{
		field->take_focus();
		field->insert_position(0, (int) strlen(field->value()));
	}
	search_refresh();
}

static void cb_format(Fl_Widget *, void *)
{
	char size = sw_size[2]->value() ? 'd' : sw_size[1]->value() ? 'w' : 'b';
	char type = sw_type[2]->value() ? 'h' : sw_type[1]->value() ? 'u' : 's';
	Ram_Search_Set_Format(type, size, sw_misalign->value() != 0);
	search_apply_compare();
	search_refresh();
}

static void search_out_of_results(void *)
{
	// Update_RAM_Search: autosearch, no result left (the search was already reset)
	int a = fl_choice(tr("Autosearch - out of results.\n\nRetry resets the search once and continues autosearching.\n"
		"Ignore resets the search whenever necessary and continues autosearching.\n"
		"Abort resets the search once and stops autosearching."), tr("Abort"), tr("Retry"), tr("Ignore"));
	if (a == 0)
	{
		autosearch = false;
		if (sw_auto)
			sw_auto->value(0);
	}
	if (a == 2)
		autosearch_retry = true;
	search_refresh();
}

static void cb_search_button(Fl_Widget *w, void *v)
{
	int c = (int) (intptr_t) v;
	switch (c)
	{
	case 0:	// Search (also Autosearch switched on)
	{
		if (w == sw_auto)
		{
			autosearch = sw_auto->value() != 0;
			autosearch_retry = false;
			if (!autosearch)
				break;
		}
		search_apply_compare();
		bool ran_out = false;
		if (!Ram_Search_Search(&ran_out))
		{
			fl_alert(tr("Invalid or out-of-bound entered value."));
			if (autosearch)
			{
				autosearch = false;
				sw_auto->value(0);
			}
			break;
		}
		sw_table->select_all_rows(0);
		if (ran_out)
		{
			search_refresh();
			fl_message(tr("Out of results.\nResetting search."));
		}
		break;
	}
	case 1:	// Reset
		Ram_Search_Reset();
		sw_table->select_all_rows(0);
		break;
	case 2:	// Clear Change Counts
		Ram_Search_Clear_Changes();
		break;
	case 3:	// Undo / Redo
		Ram_Search_Undo();
		sw_table->select_all_rows(0);
		break;
	case 4:	// Eliminate
	{
		std::vector<int> s = sw_table->selected();
		if (!s.empty())
			Ram_Search_Eliminate(s);
		sw_table->select_all_rows(0);
		break;
	}
	case 5:	// Watch
	{
		std::vector<int> s = sw_table->selected();
		bool inserted = false;
		for (int i : s)
		{
			Watch t = Watch();
			t.address = Ram_Search_Address(i);
			t.size = Ram_Search_Size();
			t.type = Ram_Search_Type();
			if (s.size() == 1)
				inserted |= insert_watch_ask(t);
			else
				inserted |= insert_watch(t, "", (int) watches.size());
		}
		// the RAM Watch window shows where the watch went
		if (inserted && !(ww && ww->shown()))
			Gui_Ram_Watch();
		break;
	}
	}
	search_refresh();
}

static void search_close(Fl_Widget *, void *)
{
	sw->hide();
	Ram_Search_Window_Open = false;
}

static void table_changed(Fl_Widget *, void *) { search_refresh(); }

void Gui_Ram_Search(void)
{
	if (!sw)
	{
		const int W = 620, H = 560;	// room for the Russian texts
		sw = new Fl_Double_Window(W, H, tr("RAM Search"));
		sw_table = new Ram_Table(8, 8, 330, 330);
		sw_table->cols(4);
		sw_table->col_width(0, 80);
		sw_table->col_width(1, 82);
		sw_table->col_width(2, 82);
		sw_table->col_width(3, 66);
		sw_table->headers = { tr("Address"), tr("Value"), tr("Previous"), tr("Changes") };
		sw_table->cell = search_cell;
		sw_table->when(FL_WHEN_CHANGED | FL_WHEN_RELEASE);
		sw_table->callback(table_changed);
		int bx = 348, by = 8;
		static const char *labels[] = { "Search", "Reset", "Clear Change Counts", "Undo", "Eliminate", "Watch" };
		Fl_Button *b[6];
		for (int i = 0; i < 6; i++)
		{
			b[i] = new Fl_Button(bx, by + i * 32 + (i >= 4 ? 14 : 0), 180, 26, tr(labels[i]));
			b[i]->callback(cb_search_button, (void *) (intptr_t) i);
		}
		sw_undo = b[3];
		sw_eliminate = b[4];
		sw_watch = b[5];
		sw_auto = new Fl_Check_Button(bx, by + 6 * 32 + 20, 180, 24, tr("Autosearch"));
		sw_auto->callback(cb_search_button, (void *) 0);
		sw_auto->value(autosearch);

		Fl_Group *gs = new Fl_Group(348, 278, 120, 112, tr("Data Size"));
		gs->box(FL_ENGRAVED_BOX);
		gs->align(FL_ALIGN_TOP_LEFT);
		static const char *sizes[] = { "1 byte", "2 bytes", "4 bytes" };
		for (int i = 0; i < 3; i++)
		{
			sw_size[i] = new Fl_Round_Button(356, 284 + i * 22, 110, 22, tr(sizes[i]));
			sw_size[i]->type(FL_RADIO_BUTTON);
			sw_size[i]->callback(cb_format);
		}
		sw_misalign = new Fl_Check_Button(356, 352, 110, 34, tr("Check\nMisaligned"));
		sw_misalign->callback(cb_format);
		gs->end();
		Fl_Group *gt = new Fl_Group(474, 278, 138, 112, tr("Data Type"));
		gt->box(FL_ENGRAVED_BOX);
		gt->align(FL_ALIGN_TOP_LEFT);
		static const char *types[] = { "Signed", "Unsigned", "Hex" };
		for (int i = 0; i < 3; i++)
		{
			sw_type[i] = new Fl_Round_Button(482, 284 + i * 22, 128, 22, tr(types[i]));
			sw_type[i]->type(FL_RADIO_BUTTON);
			sw_type[i]->callback(cb_format);
		}
		gt->end();

		Fl_Group *go = new Fl_Group(8, 368, 260, 184, tr("Comparison Operator"));
		go->box(FL_ENGRAVED_BOX);
		go->align(FL_ALIGN_TOP_LEFT);
		static const char *ops[] = { "Less Than", "Greater Than", "Less Than Or Equal To", "Greater Than Or Equal To",
			"Equal To", "Not Equal To", "Different By:", "Modulo:" };
		for (int i = 0; i < 8; i++)
		{
			sw_op[i] = new Fl_Round_Button(16, 374 + i * 22, i >= 6 ? 130 : 240, 22, tr(ops[i]));
			sw_op[i]->type(FL_RADIO_BUTTON);
			sw_op[i]->callback(cb_compare);
		}
		sw_diff = new Fl_Input(150, 374 + 6 * 22, 100, 22);
		sw_mod = new Fl_Input(150, 374 + 7 * 22, 100, 22);
		go->end();
		Fl_Group *gc = new Fl_Group(278, 410, 334, 142, tr("Compare To / By"));
		gc->box(FL_ENGRAVED_BOX);
		gc->align(FL_ALIGN_TOP_LEFT);
		static const char *cmps[] = { "Previous Value", "Specific Value:", "Specific Address:", "Number of Changes:" };
		for (int i = 0; i < 4; i++)
		{
			sw_cmp[i] = new Fl_Round_Button(286, 418 + i * 32, 170, 24, tr(cmps[i]));
			sw_cmp[i]->type(FL_RADIO_BUTTON);
			sw_cmp[i]->callback(cb_compare);
		}
		sw_value = new Fl_Input(460, 418 + 32, 144, 24);
		sw_address = new Fl_Input(460, 418 + 64, 144, 24);
		sw_changes = new Fl_Input(460, 418 + 96, 144, 24);
		gc->end();
		for (Fl_Input *in : { sw_diff, sw_mod, sw_value, sw_address, sw_changes })
		{
			in->when(FL_WHEN_CHANGED);
			in->callback([](Fl_Widget *, void *) { search_apply_compare(); search_refresh(); });
		}
		sw->callback(search_close);
		sw->end();
		Gui_Place_Tool_Window(sw);
	}
	// the choices as they are (WM_INITDIALOG)
	for (int i = 0; i < 8; i++)
		if (OPS[i] == Ram_Search_Operator())
			sw_op[i]->setonly();
	for (int i = 0; i < 4; i++)
		if (CMPS[i] == Ram_Search_Compare_To())
			sw_cmp[i]->setonly();
	char size = Ram_Search_Size(), type = Ram_Search_Type();
	sw_size[size == 'd' ? 2 : size == 'w' ? 1 : 0]->setonly();
	sw_type[type == 'h' ? 2 : type == 'u' ? 1 : 0]->setonly();
	sw_misalign->value(Ram_Search_Misaligned());
	Ram_Search_Window_Open = true;
	Ram_Search_Open();
	search_apply_compare();
	sw_table->rows(0);
	search_refresh();
	sw->show();
	Theme_Window_Shown(sw);
}

// ---------------------------------------------------------------------------------------------------
// the core's calls, the game, the config

void Ram_Tools_Frame(void)	// Core_Ram_Search_Update: a frame, a state loaded
{
	if (sw && sw->shown())
	{
		if (Ram_Search_Frame(autosearch, autosearch_retry) == 1)
			Fl::add_timeout(0, search_out_of_results);	// after the frame, not inside it
		search_title();
		if (sw_table->rows() != Ram_Search_Count())
			search_refresh();
		else
			sw_table->redraw();
	}
	watch_frame();
	Viewers_Frame();
}

void Ram_Watch_Refresh(void)	// gens64: RAM Dump changed the memory (also when paused)
{
	watch_frame();
}

void Ram_Tools_Reset(void)	// Core_Ram_Search_Reset: a game started or closed
{
	Ram_Search_Reset_All();
	if (sw && sw->shown())
		search_refresh();
}

// ReopenRamWindows: a game was opened; with Auto-load, the last watch file and the window
void Ram_Tools_Rom_Loaded(void)
{
	if (auto_load && !(ww && ww->shown()))
	{
		open_recent(0);
		Gui_Ram_Watch();
	}
	if (ww && ww->shown())
		watch_window_update();
}

// before quitting: the watches changed (AskSave); false: cancelled
bool Ram_Tools_Ask_Save(void) { return ask_save(); }

void Ram_Tools_Load_Config(void)
{
	auto_load = Ini_Get_Int("Watches", "AutoLoadWatches", 0) != 0;
	save_window_pos = Ini_Get_Int("Watches", "SaveWindowPosition", 0) != 0;
	if (save_window_pos)
	{
		window_x = Ini_Get_Int("Watches", "Ramwatch_X", 0);
		window_y = Ini_Get_Int("Watches", "Ramwatch_Y", 0);
	}
	for (int i = 0; i < MAX_RECENT_WATCHES; i++)
	{
		char key[32];
		snprintf(key, sizeof(key), "Recent Watch %d", i + 1);
		Ini_Get_String("Watches", key, "", recent[i], sizeof(recent[i]));
	}
}

void Ram_Tools_Save_Config(void (*set)(const char *section, const char *key, const char *value))
{
	char v[32];
	set("Watches", "AutoLoadWatches", auto_load ? "1" : "0");
	set("Watches", "SaveWindowPosition", save_window_pos ? "1" : "0");
	if (save_window_pos)
	{
		if (ww && ww->shown())
		{
			window_x = ww->x();
			window_y = ww->y();
		}
		snprintf(v, sizeof(v), "%d", window_x);
		set("Watches", "Ramwatch_X", v);
		snprintf(v, sizeof(v), "%d", window_y);
		set("Watches", "Ramwatch_Y", v);
	}
	for (int i = 0; i < MAX_RECENT_WATCHES; i++)
	{
		char key[32];
		snprintf(key, sizeof(key), "Recent Watch %d", i + 1);
		set("Watches", key, recent[i]);
	}
}
