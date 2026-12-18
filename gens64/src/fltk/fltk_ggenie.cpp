// gens64: File > Game Genie of Gens.exe in gens-fltk (GGenieProc of G_main.cpp, with the resizable window
// and the right click that removes a code of Gens r57shell mod). Game Genie codes (XXXX-XXXX) and patch
// codes (XXXXXX:YYYY); a selected code is active. The codes themselves, their .pat file (Load_Patch_File
// when a game is opened, Save_Patch_File when it is closed) and their patching are in the core (ggenie.cpp).
// Differences from Gens.exe: no Help button (Gens.exe opened its HTML manual).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#undef min
#undef max
#include <string>
#include <vector>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Browser.H>
#include <FL/Fl_Group.H>

#include "fltk_gui.h"
#include "gens.h"
#include "vdp_io.h"
#include "Mem_M68k.h"
#include "ggenie.h"

// a list where a click selects or deselects one line (LBS_MULTIPLESEL) and the right button removes it
class Code_List : public Fl_Browser
{
public:
	Code_List(int X, int Y, int W, int H) : Fl_Browser(X, Y, W, H)
	{
		type(FL_MULTI_BROWSER);
		format_char(0);
		column_char('\t');
	}
	int handle(int e) override
	{
		if (e == FL_PUSH && Fl::event_inside(this) && Fl::event_x() < x() + w() - scrollbar_size() - Fl::box_dw(box()))
		{
			void *it = find_item(Fl::event_y());
			if (!it)
				return 1;
			int line = lineno(it);
			if (Fl::event_button() == FL_RIGHT_MOUSE)
				remove(line);
			else
				select(line, !selected(line));
			redraw();
			return 1;
		}
		if (e == FL_DRAG || e == FL_RELEASE)
			return 1;
		return Fl_Browser::handle(e);
	}
};

struct GG_Dialog
{
	Fl_Double_Window *win;
	Fl_Input *code, *name;
	Code_List *list;
	bool ok = false;
};

static void cb_add(Fl_Widget *, void *v)
{
	GG_Dialog *d = (GG_Dialog *) v;
	std::string c = d->code->value();
	if (c.size() > 13)
		c.resize(13);	// GetDlgItemText(.., 14)
	if (c.size() != 9 && c.size() != 11)
		return;
	for (char &ch : c)
		ch = (char) toupper((unsigned char) ch);
	std::string n = d->name->value();
	if (n.size() > 239)
		n.resize(239);
	d->list->add((c + "\t" + n).c_str());
	d->code->value("");
	d->name->value("");
}

static void cb_remove(Fl_Widget *, void *v)
{
	GG_Dialog *d = (GG_Dialog *) v;
	for (int i = d->list->size(); i >= 1; i--)
		if (d->list->selected(i))
			d->list->remove(i);
}

static void cb_deactivate(Fl_Widget *, void *v)
{
	GG_Dialog *d = (GG_Dialog *) v;
	d->list->deselect();
}

static void cb_ok(Fl_Widget *, void *v)
{
	GG_Dialog *d = (GG_Dialog *) v;
	d->ok = true;
	d->win->hide();
}

void Gui_Game_Genie(void)
{
	Sound_Out_Clear();
	GG_Dialog d;
	const int W = 500, H = 330;	// room for the Russian texts
	d.win = new Fl_Double_Window(W, H, tr("Game Genie / Patch"));
	Fl_Group *info = new Fl_Group(10, 24, W - 20, 76, tr("INFORMATIONS"));
	info->box(FL_ENGRAVED_FRAME);
	info->align(FL_ALIGN_TOP_LEFT);
	static const char *lines[4] = { "Both Game Genie code and Patch code are supported.",
		"Highlight a code to activate it.", "Syntax for Game Genie code :  XXXX-XXXX",
		"Syntax for Patch code :  XXXXXX:YYYY    (address:data)" };
	for (int i = 0; i < 4; i++)
	{
		Fl_Box *b = new Fl_Box(20, 30 + i * 16, W - 40, 16, tr(lines[i]));
		b->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
		b->labelsize(13);
	}
	info->end();
	Fl_Box *lc = new Fl_Box(10, 110, 80, 24, tr("CODE"));
	lc->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	d.code = new Fl_Input(92, 110, W - 214, 24);
	d.code->maximum_size(13);
	Fl_Box *ln = new Fl_Box(10, 140, 80, 24, tr("NAME"));
	ln->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	d.name = new Fl_Input(92, 140, W - 214, 24);
	d.name->maximum_size(239);
	Fl_Button *add = new Fl_Button(W - 112, 110, 102, 54, tr("Add &code"));
	d.list = new Code_List(10, 172, W - 132, H - 182);
	static int widths[] = { 120, 0 };
	d.list->column_widths(widths);
	d.list->textfont(FL_COURIER);
	d.list->tooltip(tr("Click: activate / deactivate; right click: remove"));
	Fl_Button *rem = new Fl_Button(W - 112, 172, 102, 40, tr("&Remove\nselected codes"));
	Fl_Button *deact = new Fl_Button(W - 112, 216, 102, 40, tr("&De-activate\nall codes"));
	Fl_Button *cancel = new Fl_Button(W - 112, H - 64, 102, 26, tr("&Cancel"));
	Fl_Return_Button *ok = new Fl_Return_Button(W - 112, H - 34, 102, 26, "&OK");
	for (Fl_Button *b : { rem, deact })
		b->labelsize(12);
	add->callback(cb_add, &d);
	rem->callback(cb_remove, &d);
	deact->callback(cb_deactivate, &d);
	ok->callback(cb_ok, &d);
	cancel->callback([](Fl_Widget *w, void *) { w->window()->hide(); });
	// the right column moves with the right edge, the list grows
	Fl_Box *rs = new Fl_Box(92, 260, W - 224, H - 330 + 4);
	rs->hide();
	d.win->resizable(rs);
	d.win->size_range(W, H);
	d.win->end();
	d.win->set_modal();

	// as WM_INITDIALOG: the codes, active ones selected; the ROM unpatched meanwhile
	for (int i = 0; i < 256; i++)
	{
		if (!Liste_GG[i].code[0])
			continue;
		std::string line = std::string(Liste_GG[i].code) + "\t" + Liste_GG[i].name;
		d.list->add(line.c_str());
		d.list->select(d.list->size(), Liste_GG[i].active ? 1 : 0);
		if (Liste_GG[i].restore != 0xFFFFFFFF && Liste_GG[i].addr < Rom_Size && Genesis_Started)
		{
			Rom_Data[Liste_GG[i].addr] = (unsigned char) (Liste_GG[i].restore & 0xFF);
			Rom_Data[Liste_GG[i].addr + 1] = (unsigned char) ((Liste_GG[i].restore & 0xFF00) >> 8);
		}
	}

	Fl_Window *main = Fl::first_window();
	while (main && main->modal())
		main = Fl::next_window(main);
	if (main)
		d.win->position(main->x() + (main->w() - W) / 2, main->y() + (main->h() - H) / 2);
	d.win->show();
	d.code->take_focus();
	while (d.win->shown())
		Fl::wait();

	if (d.ok)
	{
		for (int i = 0; i < 256; i++)
		{
			Liste_GG[i].code[0] = 0;
			Liste_GG[i].name[0] = 0;
			Liste_GG[i].active = 0;
			Liste_GG[i].addr = 0xFFFFFFFF;
			Liste_GG[i].data = 0;
			Liste_GG[i].restore = 0xFFFFFFFF;
		}
		List_GG_Max_Active_Index = 0;
		int count = d.list->size();
		if (count > 256)
			count = 256;
		for (int i = 0; i < count; i++)
		{
			const char *t = d.list->text(i + 1);
			const char *tab = strchr(t, '\t');
			size_t n = tab ? (size_t) (tab - t) : strlen(t);
			if (n > sizeof(Liste_GG[i].code) - 1)
				n = sizeof(Liste_GG[i].code) - 1;
			memcpy(Liste_GG[i].code, t, n);
			Liste_GG[i].code[n] = 0;
			if (tab)
			{
				strncpy(Liste_GG[i].name, tab + 1, sizeof(Liste_GG[i].name) - 1);
				Liste_GG[i].name[sizeof(Liste_GG[i].name) - 1] = 0;
			}
			if (d.list->selected(i + 1))
			{
				Liste_GG[i].active = 1;
				List_GG_Max_Active_Index = i + 1;
			}
		}
		for (int i = 0; i < count; i++)
		{
			if (Liste_GG[i].code[0] && Liste_GG[i].addr == 0xFFFFFFFF && Liste_GG[i].data == 0)
			{
				decode(Liste_GG[i].code, (patch *) &Liste_GG[i].addr);
				if (Liste_GG[i].restore == 0xFFFFFFFF && Liste_GG[i].addr < Rom_Size && Genesis_Started)
				{
					Liste_GG[i].restore = (unsigned int) (Rom_Data[Liste_GG[i].addr] & 0xFF);
					Liste_GG[i].restore += (unsigned int) ((Rom_Data[Liste_GG[i].addr + 1] & 0xFF) << 8);
				}
			}
		}
	}
	delete d.win;
	Gui_Update_Menu();
}
