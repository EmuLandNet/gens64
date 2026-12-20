// gens64: the viewers of Gens r57shell mod in gens-fltk (Tools > RAM Dump, VDP RAM, VDP Sprites), as the
// windows of Gens.exe (win32/hexeditor.cpp, vdp_ram.cpp, vdp_sprites.cpp; r57shell 2011-2014, the sprite
// list from KMod). They read the emulated state and are redrawn every frame (Core_Ram_Search_Update);
// only Load Pal / Load VRAM of VDP RAM change it, as in Gens.exe.
// Differences from Gens.exe (marked "gens64"):
// - RAM Dump: Go To takes any hexadecimal address in FF0000-FFFFFF (also without "FF"); the window is
//   resized freely (the rows follow the height; the text column is in the View menu);
// - VDP Sprites: the previews at 2x and 4x (Gens.exe: 1x and about 3x).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef min	// core_compat.h (forced): the std headers need theirs
#undef max
#include <string>
#include <vector>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Widget.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Scrollbar.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/fl_ask.H>
#include <FL/fl_draw.H>

#include "fltk_gui.h"
#include "gens.h"
#include "Rom.h"
#include "vdp_io.h"
#include "vdp_rend.h"
#include "mem_m68k.h"

#include "core_state.h"

static void copy_text(const std::string &s)
{
	Fl::copy(s.c_str(), (int) s.size(), 1);
}

static std::string save_name(const char *title, const char *preset)
{
	Fl_Native_File_Chooser fc;
	fc.title(title);
	fc.type(Fl_Native_File_Chooser::BROWSE_SAVE_FILE);
	fc.options(Fl_Native_File_Chooser::SAVEAS_CONFIRM);
	fc.filter(tr_filter("All files\t*").c_str());
	Gui_Chooser_Start(fc, NULL, preset);
	if (fc.show() != 0)
		return "";
	return fc.filename();
}

static std::string open_name(const char *title)
{
	Fl_Native_File_Chooser fc;
	fc.title(title);
	fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
	fc.filter(tr_filter("All files\t*").c_str());
	if (fc.show() != 0)
		return "";
	return fc.filename();
}

// a colour of CRAM as Gens shows it (Palette32 of r341, indexed by the 12-bit colour)
static inline unsigned int cram_rgb(int index)
{
	return Palette32[CRam[index & 0x3F] & 0x0EEE] & 0xFFFFFF;
}

// the picture changed by a load (Show_Genesis_Screen of Gens.exe)
static void show_changes(void)
{
	CRam_Flag = 1;
	if (Game && Paused)
		Do_VDP_Refresh();
	Gui_Redraw_Screen();
}

// ===================================================================================================
// RAM Dump (hexeditor.cpp): 68000 RAM, 16 bytes a line

static const int ROW = 16;
#define RAM_SIZE (64 * 1024)

class Hex_View : public Fl_Widget
{
public:
	int first = 0;		// the first line shown, in bytes
	int sel_first = 0, sel_last = 0, sel_total = 0;
	bool text = true, lines = true, in_text = false, dragging = false;
	Fl_Scrollbar *bar = NULL;

	Hex_View(int X, int Y, int W, int H) : Fl_Widget(X, Y, W, H) {}

	int cw(void) { fl_font(FL_COURIER, 13); return (int) fl_width("0"); }
	int ch(void) { return 16; }
	int lines_shown(void) { return (h() - ch() - 2) / ch(); }
	int cells_x(void) { return x() + cw() * 8; }
	int cell_w(void) { return cw() * 2 + 8; }
	int text_x(void) { return cells_x() + cell_w() * ROW + cw(); }
	int sel_start(void) { return sel_first < sel_last ? sel_first : sel_last; }
	int sel_end(void) { return sel_first < sel_last ? sel_last : sel_first; }
	int width_needed(bool with_text) { fl_font(FL_COURIER, 13); return cw() * 8 + (cw() * 2 + 8) * ROW + (with_text ? cw() * (ROW + 2) : cw()); }

	void scroll_to(int line_byte)
	{
		int max = RAM_SIZE - lines_shown() * ROW;
		if (line_byte > max)
			line_byte = max;
		if (line_byte < 0)
			line_byte = 0;
		first = line_byte / ROW * ROW;
		if (bar)
			bar->value(first / ROW, lines_shown(), 0, RAM_SIZE / ROW);
		redraw();
	}

	// the address under the mouse; in_text: over the text column
	int address_at(int mx, int my)
	{
		int line = (my - y() - ch()) / ch();
		if (my < y() + ch())
			line = -1;
		if (mx < cells_x())
			mx = cells_x();
		int col;
		if (mx < cells_x() + cell_w() * ROW || !text)
		{
			in_text = false;
			col = (mx - cells_x()) / cell_w();
		}
		else
		{
			in_text = true;
			col = (mx - text_x()) / cw();
		}
		if (col < 0) col = 0;
		if (col > ROW - 1) col = ROW - 1;
		int a = first + line * ROW + col;
		if (a < 0) a = 0;
		if (a > RAM_SIZE - 1) a = RAM_SIZE - 1;
		return a;
	}

	void select(int a, bool start)
	{
		if (start)
		{
			sel_first = sel_last = a;
			sel_total = 1;
		}
		else
		{
			sel_last = a;
			sel_total = sel_end() - sel_start() + 1;
		}
		// keep the end in view
		if (sel_last < first)
			scroll_to(sel_last / ROW * ROW);
		else if (sel_last >= first + lines_shown() * ROW)
			scroll_to((sel_last / ROW - lines_shown() + 1) * ROW);
		redraw();
	}

	void draw() FL_OVERRIDE
	{
		fl_push_clip(x(), y(), w(), h());
		fl_color(FL_BACKGROUND2_COLOR);
		fl_rectf(x(), y(), w(), h());
		fl_font(FL_COURIER, 13);
		int c = cw(), hh = ch(), base = fl_height() - fl_descent();
		Fl_Color fg = FL_FOREGROUND_COLOR, dim = fl_color_average(FL_FOREGROUND_COLOR, FL_BACKGROUND2_COLOR, 0.6f);
		char buf[16];
		fl_color(dim);
		for (int r = 0; r < ROW; r++)
		{
			snprintf(buf, sizeof(buf), "%2X", r);
			fl_draw(buf, cells_x() + r * cell_w(), y() + base);
		}
		int n = lines_shown() + 1;
		for (int l = 0; l < n; l++)
		{
			int line = first + l * ROW;
			if (line >= RAM_SIZE)
				break;
			int ly = y() + hh + l * hh;
			fl_color(dim);
			snprintf(buf, sizeof(buf), "%06X:", 0xFF0000 + line);
			fl_draw(buf, x() + 2, ly + base);
			for (int r = 0; r < ROW; r++)
			{
				int a = line + r;
				bool s = sel_total && a >= sel_start() && a <= sel_end();
				unsigned char v = Ram_68k[a ^ 1];
				int cx = cells_x() + r * cell_w() - 4;
				if (s)
				{
					fl_color(FL_SELECTION_COLOR);
					fl_rectf(cx, ly, cell_w(), hh);
				}
				fl_color(s ? fl_contrast(fg, FL_SELECTION_COLOR) : fg);
				snprintf(buf, sizeof(buf), "%02X", v);
				fl_draw(buf, cx + 4, ly + base);
				if (text)
				{
					int tx = text_x() + r * c;
					if (s)
					{
						fl_color(FL_SELECTION_COLOR);
						fl_rectf(tx, ly, c, hh);
					}
					fl_color(s ? fl_contrast(fg, FL_SELECTION_COLOR) : fg);
					buf[0] = (v >= 32 && v <= 127) ? (char) v : '.';
					buf[1] = 0;
					fl_draw(buf, tx, ly + base);
				}
			}
		}
		if (lines)
		{
			fl_color(dim);
			fl_line(x(), y() + hh - 1, x() + w(), y() + hh - 1);
			int lx = cells_x() - 4 - c / 2;
			fl_line(lx, y(), lx, y() + h());
			lx = cells_x() + cell_w() * 8 - 4 - c / 2;
			fl_line(lx, y(), lx, y() + h());
			if (text)
			{
				lx = text_x() - c / 2;
				fl_line(lx, y(), lx, y() + h());
			}
		}
		fl_pop_clip();
	}

	int handle(int e) FL_OVERRIDE;
};

static Fl_Double_Window *hw;
static Hex_View *hv;
static Fl_Menu_Bar *hw_menu;

static void hex_caption(void)
{
	char s[100];
	const char *area = hv->in_text ? "CHARS" : "RAM M68K";
	if (hv->sel_total == 0)
		snprintf(s, sizeof(s), tr("RAM Dump: %s"), area);
	else if (hv->sel_total == 1)
		snprintf(s, sizeof(s), "%s: $%06X", area, 0xFF0000 + hv->sel_first);
	else
		snprintf(s, sizeof(s), "%s: $%06X - $%06X (%d)", area, 0xFF0000 + hv->sel_start(), 0xFF0000 + hv->sel_end(), hv->sel_total);
	hw->copy_label(s);
}

// HexCopy: the selection as hexadecimal numbers or as the bytes themselves
static void hex_copy(bool chars)
{
	if (!hv->sel_total)
		return;
	std::string s;
	for (int a = hv->sel_start(); a <= hv->sel_end(); a++)
	{
		unsigned char v = Ram_68k[a ^ 1];
		if (chars)
			s += (char) v;
		else
		{
			char b[4];
			snprintf(b, sizeof(b), "%02X", v);
			s += b;
		}
	}
	copy_text(s);
}

static void hex_goto(void)
{
	const char *t = fl_input(tr("Type address to go to.\nFormat: FF****"), "");
	if (!t || !*t)
		return;
	unsigned int a = 0;
	if (sscanf(t, "%X", &a) != 1)
		return;
	hv->select((int) (a & 0xFFFF), true);
	hex_caption();
}

static void hex_dump(void)
{
	std::string name = save_name(tr("Save Full Dump As..."), "dump.bin");
	if (name.empty())
		return;
	FILE *f = fopen(name.c_str(), "wb");
	if (!f)
	{
		fl_alert(tr("Cannot write %s"), name.c_str());
		return;
	}
	for (int i = 0; i < RAM_SIZE; i++)
		fputc(Ram_68k[i ^ 1], f);
	fclose(f);
}

int Hex_View::handle(int e)
{
	switch (e)
	{
	case FL_PUSH:
		if (Fl::event_button() != FL_LEFT_MOUSE)
			return 0;
		take_focus();
		select(address_at(Fl::event_x(), Fl::event_y()), true);
		dragging = true;
		hex_caption();
		return 1;
	case FL_DRAG:
		if (dragging)
		{
			select(address_at(Fl::event_x(), Fl::event_y()), false);
			hex_caption();
		}
		return 1;
	case FL_RELEASE:
		dragging = false;
		return 1;
	case FL_MOVE:
		address_at(Fl::event_x(), Fl::event_y());
		hex_caption();
		return 1;
	case FL_ENTER:
	case FL_FOCUS:
	case FL_UNFOCUS:
		return 1;
	case FL_MOUSEWHEEL:
		scroll_to(first + Fl::event_dy() * lines_shown() * ROW);	// a page at a time (WM_MOUSEWHEEL)
		return 1;
	case FL_KEYBOARD:
		if (Fl::event_state(FL_CTRL) && Fl::event_key() == 'c')
		{
			hex_copy(in_text);
			return 1;
		}
		if (Fl::event_state(FL_CTRL) && Fl::event_key() == 'g')
		{
			hex_goto();
			return 1;
		}
		if (Fl::event_key() == FL_Page_Down) { scroll_to(first + lines_shown() * ROW); return 1; }
		if (Fl::event_key() == FL_Page_Up) { scroll_to(first - lines_shown() * ROW); return 1; }
		if (Fl::event_key() == FL_Down) { scroll_to(first + ROW); return 1; }
		if (Fl::event_key() == FL_Up) { scroll_to(first - ROW); return 1; }
		return 0;
	}
	return Fl_Widget::handle(e);
}

enum { HEX_COPY_NUMS, HEX_COPY_CHARS, HEX_DUMP, HEX_GOTO, HEX_LINES, HEX_TEXT };

static void hex_layout(void);

static void hex_menu(Fl_Widget *, void *v)
{
	switch ((int) (intptr_t) v)
	{
	case HEX_COPY_NUMS: hex_copy(false); break;
	case HEX_COPY_CHARS: hex_copy(true); break;
	case HEX_DUMP: hex_dump(); break;
	case HEX_GOTO: hex_goto(); break;
	case HEX_LINES: hv->lines = !hv->lines; hv->redraw(); break;
	case HEX_TEXT:
		hv->text = !hv->text;
		hw->size(hv->width_needed(hv->text) + Fl::scrollbar_size(), hw->h());
		hex_layout();
		break;
	}
}

class Hex_Window : public Fl_Double_Window
{
public:
	Hex_Window(int W, int H, const char *l) : Fl_Double_Window(W, H, l) {}
	void resize(int X, int Y, int W, int H) FL_OVERRIDE
	{
		Fl_Double_Window::resize(X, Y, W, H);
		hex_layout();
	}
};

static void hex_layout(void)
{
	if (!hv)
		return;
	int sb = Fl::scrollbar_size(), top = 26;
	hv->resize(0, top, hw->w() - sb, hw->h() - top);
	hv->bar->resize(hw->w() - sb, top, sb, hw->h() - top);
	hw_menu->resize(0, 0, hw->w(), top);
	hv->scroll_to(hv->first);
	hw->redraw();
}

void Gui_Ram_Dump(void)
{
	if (!hw)
	{
		fl_font(FL_COURIER, 13);
		int sb = Fl::scrollbar_size();
		Hex_View probe(0, 0, 1, 1);
		int W = probe.width_needed(true) + sb, H = 26 + 16 * 17 + 4;
		hw = new Hex_Window(W, H, tr("RAM Dump"));
		hw_menu = new Fl_Menu_Bar(0, 0, W, 26);
		Lang_Menu_Add(hw_menu, "&Edit/Copy &Numbers", 0, hex_menu, (void *) HEX_COPY_NUMS);
		Lang_Menu_Add(hw_menu, "&Edit/Copy &Characters", 0, hex_menu, (void *) HEX_COPY_CHARS);
		Lang_Menu_Add(hw_menu, "&Edit/RAM &Dump...", 0, hex_menu, (void *) HEX_DUMP);
		Lang_Menu_Add(hw_menu, "&View/&Go To...", FL_CTRL + 'g', hex_menu, (void *) HEX_GOTO);
		Lang_Menu_Add(hw_menu, "&View/Show &Lines", 0, hex_menu, (void *) HEX_LINES, FL_MENU_TOGGLE | FL_MENU_VALUE);
		Lang_Menu_Add(hw_menu, "&View/Show &Text Area", 0, hex_menu, (void *) HEX_TEXT, FL_MENU_TOGGLE | FL_MENU_VALUE);
		hv = new Hex_View(0, 26, W - sb, H - 26);
		hv->bar = new Fl_Scrollbar(W - sb, 26, sb, H - 26);
		hv->bar->type(FL_VERTICAL);
		hv->bar->linesize(1);
		hv->bar->callback([](Fl_Widget *b, void *) { hv->scroll_to(((Fl_Scrollbar *) b)->value() * ROW); });
		hw->resizable(hv);
		hw->size_range(200, 26 + 16 * 3, 0, 0);
		hw->end();
		Gui_Place_Tool_Window(hw);
		hv->scroll_to(0);
	}
	hw->show();
	Theme_Window_Shown(hw);
	hex_caption();
}

// ===================================================================================================
// VDP RAM (vdp_ram.cpp): the tiles of VRAM in one of the 4 palettes, the palettes, dumps and loads

#define VDP_RAM_VCOUNT 20		// rows of tiles shown
#define VDP_CRAM_BYTES (64 * 2)	// CRAM: 64 colours (CRam[256] goes on with VSRAM and more)
static const int TILE_ROWS = 65536 / 0x200;	// 128 rows of 16 tiles

class Vram_View : public Fl_Widget
{
public:
	int pal = 0;			// the palette (0, 16, 32, 48)
	int scroll = 0;
	int hover = -1;			// the tile under the mouse
	std::vector<unsigned char> pix;	// 128 x 1024 RGB: all the tiles, 16 a row

	Vram_View(int X, int Y, int W, int H) : Fl_Widget(X, Y, W, H), pix(128 * 1024 * 3) {}

	void render(void)
	{
		for (int i = 0; i < 65536; i++)
		{
			int tx = ((i >> 5) & 0xF) << 3, ty = (i >> 9) << 3;
			int px = tx + ((i & 3) ^ 1) * 2, py = ty + ((i >> 2) & 7);
			unsigned char b = VRam[i];
			unsigned int c0 = cram_rgb((b >> 4) + pal), c1 = cram_rgb((b & 0xF) + pal);
			unsigned char *p = &pix[(py * 128 + px) * 3];
			p[0] = c0 >> 16; p[1] = c0 >> 8; p[2] = c0;
			p[3] = c1 >> 16; p[4] = c1 >> 8; p[5] = c1;
		}
	}

	// the palettes: 16 x 4 colours, 16 px each; the tiles below at 2x
	void draw() FL_OVERRIDE
	{
		render();
		fl_push_clip(x(), y(), w(), h());
		fl_color(FL_BACKGROUND_COLOR);
		fl_rectf(x(), y(), w(), h());
		for (int j = 0; j < 4; j++)
			for (int i = 0; i < 16; i++)
			{
				unsigned int c = cram_rgb(i + j * 16);
				fl_color((Fl_Color) ((c << 8) & 0xFFFFFF00));
				fl_rectf(x() + i * 16, y() + j * 16, 16, 16);
			}
		fl_color(FL_FOREGROUND_COLOR);
		fl_line_style(FL_DOT);
		fl_rect(x(), y() + pal, 16 * 16, 16);
		fl_line_style(0);
		// the tiles, 2x
		int ty = y() + 4 * 16 + 5;
		std::vector<unsigned char> big(256 * VDP_RAM_VCOUNT * 16 * 3);
		for (int yy = 0; yy < VDP_RAM_VCOUNT * 16; yy++)
		{
			const unsigned char *src = &pix[((scroll * 8 + yy / 2) * 128) * 3];
			unsigned char *dst = &big[yy * 256 * 3];
			for (int xx = 0; xx < 256; xx++)
				memcpy(dst + xx * 3, src + (xx / 2) * 3, 3);
		}
		fl_draw_image(&big[0], x(), ty, 256, VDP_RAM_VCOUNT * 16, 3);
		fl_pop_clip();
	}

	int handle(int e) FL_OVERRIDE;
};

static Fl_Double_Window *vw;
static Vram_View *vv;
static Fl_Scrollbar *vw_bar;
static Fl_Box *vw_info, *vw_zoom;

// the tile under the mouse at 8x (64 x 64)
class Zoom_Box : public Fl_Box
{
public:
	Zoom_Box(int X, int Y, int W, int H) : Fl_Box(X, Y, W, H) {}
	void draw() FL_OVERRIDE
	{
		fl_color(FL_BACKGROUND_COLOR);
		fl_rectf(x(), y(), w(), h());
		if (!vv || vv->hover < 0)
			return;
		int tx = (vv->hover & 15) * 8, ty = (vv->hover >> 4) * 8;
		unsigned char img[64 * 64 * 3];
		for (int yy = 0; yy < 64; yy++)
			for (int xx = 0; xx < 64; xx++)
				memcpy(&img[(yy * 64 + xx) * 3], &vv->pix[((ty + yy / 8) * 128 + tx + xx / 8) * 3], 3);
		fl_draw_image(img, x(), y(), 64, 64, 3);
	}
};

int Vram_View::handle(int e)
{
	switch (e)
	{
	case FL_PUSH:
	{
		int mx = Fl::event_x() - x(), my = Fl::event_y() - y();
		if (mx >= 0 && mx < 16 * 16 && my >= 0 && my < 16 * 4)
		{
			pal = my & 0x30;	// a click on a palette shows the tiles in it
			redraw();
		}
		return 1;
	}
	case FL_ENTER:
		return 1;
	case FL_MOVE:
	{
		int mx = Fl::event_x() - x(), my = Fl::event_y() - (y() + 4 * 16 + 5);
		if (mx >= 0 && mx < 16 * 16 && my >= 0 && my < VDP_RAM_VCOUNT * 16)
		{
			hover = ((my >> 4) + scroll) * 16 + (mx >> 4);
			char buf[40];
			snprintf(buf, sizeof(buf), "Offset: %04X\nId: %03X", ((my >> 4) + scroll) * 0x200 + (mx >> 4) * 0x20, hover);
			vw_info->copy_label(buf);
			vw_zoom->redraw();
		}
		return 1;
	}
	case FL_MOUSEWHEEL:
	{
		int s = scroll + Fl::event_dy() * 2;
		if (s < 0) s = 0;
		if (s > TILE_ROWS - VDP_RAM_VCOUNT) s = TILE_ROWS - VDP_RAM_VCOUNT;
		scroll = s;
		vw_bar->value(scroll, VDP_RAM_VCOUNT, 0, TILE_ROWS);
		redraw();
		return 1;
	}
	}
	return Fl_Widget::handle(e);
}

// the buttons (IDC_BUTTON1-9 of VDPRamProc)
enum { V_DUMP_PAL, V_LOAD_PAL, V_YYCHR, V_COPY_PAL, V_COPY_RGB, V_COPY_BGR, V_COPY_ASM, V_DUMP_VRAM, V_LOAD_VRAM };

static void vram_button(Fl_Widget *, void *v)
{
	switch ((int) (intptr_t) v)
	{
	case V_DUMP_PAL:
	case V_DUMP_VRAM:
	{
		bool pal = (int) (intptr_t) v == V_DUMP_PAL;
		std::string name = save_name(pal ? tr("Save Dump Pal As...") : tr("Save Dump VRAM As..."), pal ? "pal.bin" : "vram.bin");
		if (name.empty())
			return;
		FILE *f = fopen(name.c_str(), "wb");
		if (!f)
			return;
		const unsigned char *mem = pal ? (const unsigned char *) CRam : VRam;
		int n = pal ? VDP_CRAM_BYTES : 65536;
		for (int i = 0; i < n; i++)
			fputc(mem[i ^ 1], f);	// big endian, as the VDP
		fclose(f);
		return;
	}
	case V_LOAD_PAL:
	case V_LOAD_VRAM:
	{
		bool pal = (int) (intptr_t) v == V_LOAD_PAL;
		std::string name = open_name(pal ? "Load Dump Pal As..." : "Load Dump VRAM As...");
		if (name.empty())
			return;
		FILE *f = fopen(name.c_str(), "rb");
		if (!f)
			return;
		unsigned char *mem = pal ? (unsigned char *) CRam : VRam;
		int n = pal ? VDP_CRAM_BYTES : 65536;
		std::vector<unsigned char> buf(n, 0);
		size_t got = fread(&buf[0], 1, n, f);
		(void) got;
		fclose(f);
		for (int i = 0; i < n; i++)
			mem[i ^ 1] = buf[i];	// (a short file: zeros after it, as Gens.exe)
		if (Game)
			show_changes();
		vv->redraw();
		return;
	}
	case V_YYCHR:	// 256 RGB colours, the 64 of CRAM first
	{
		std::string name = save_name(tr("Save YY-CHR Pal As..."), "pal.pal");
		if (name.empty())
			return;
		FILE *f = fopen(name.c_str(), "wb");
		if (!f)
			return;
		for (int i = 0; i < 256; i++)
		{
			unsigned int c = i < 64 ? cram_rgb(i) : 0;
			fputc((c >> 16) & 0xFF, f);
			fputc((c >> 8) & 0xFF, f);
			fputc(c & 0xFF, f);
		}
		fclose(f);
		return;
	}
	case V_COPY_PAL:
	case V_COPY_RGB:
	case V_COPY_BGR:
	case V_COPY_ASM:
	{
		int c = (int) (intptr_t) v;
		std::string s;
		char b[32];
		for (int j = 0; j < 4; j++)
		{
			for (int i = 0; i < 16; i++)
			{
				int k = (j << 4) + i;
				unsigned int rgb = cram_rgb(k);
				if (c == V_COPY_PAL)
					snprintf(b, sizeof(b), "%03X ", (int) CRam[k]);
				else if (c == V_COPY_RGB)
					snprintf(b, sizeof(b), "%06X ", rgb);
				else if (c == V_COPY_BGR)
					snprintf(b, sizeof(b), "%06X ", ((rgb >> 16) & 0xFF) | (rgb & 0xFF00) | ((rgb & 0xFF) << 16));
				else
					snprintf(b, sizeof(b), "dc.w $%03X\r\n", (int) CRam[k]);
				s += b;
			}
			s += "\r\n";
		}
		copy_text(s);
		return;
	}
	}
}

void Gui_Vdp_Ram(void)
{
	if (!vw)
	{
		const int W = 440, H = 5 + 64 + 5 + VDP_RAM_VCOUNT * 16 + 10;	// gens64: wider for the Russian buttons
		vw = new Fl_Double_Window(W, H, "VDP RAM");
		vv = new Vram_View(5, 5, 256, 64 + 5 + VDP_RAM_VCOUNT * 16);
		vw_bar = new Fl_Scrollbar(5 + 256 + 2, 5 + 64 + 5, 16, VDP_RAM_VCOUNT * 16);
		vw_bar->type(FL_VERTICAL);
		vw_bar->value(0, VDP_RAM_VCOUNT, 0, TILE_ROWS);
		vw_bar->linesize(1);
		vw_bar->callback([](Fl_Widget *b, void *) { vv->scroll = ((Fl_Scrollbar *) b)->value(); vv->redraw(); });
		int bx = 285, bw = 148;
		Fl_Group *gp = new Fl_Group(bx - 4, 18, bw + 8, 7 * 26 + 8, tr("Palette"));
		gp->box(FL_ENGRAVED_BOX);
		gp->align(FL_ALIGN_TOP_LEFT);
		static const char *pal_labels[] = { "Dump Pal", "Load Pal", "YY-CHR Pal", "Copy Pal", "Copy RGB32", "Copy BGR32", "Copy Asm68k" };
		for (int i = 0; i < 7; i++)
		{
			Fl_Button *b = new Fl_Button(bx, 22 + i * 26, bw, 24, tr(pal_labels[i]));
			b->callback(vram_button, (void *) (intptr_t) i);
			b->labelsize(12);	// the Russian texts fit
		}
		gp->end();
		Fl_Group *gv = new Fl_Group(bx - 4, 18 + 7 * 26 + 8 + 20, bw + 8, 2 * 26 + 8, "VRAM");
		gv->box(FL_ENGRAVED_BOX);
		gv->align(FL_ALIGN_TOP_LEFT);
		Fl_Button *dv = new Fl_Button(bx, gv->y() + 4, bw, 24, tr("Dump VRAM"));
		dv->callback(vram_button, (void *) V_DUMP_VRAM);
		dv->labelsize(12);
		Fl_Button *lv = new Fl_Button(bx, gv->y() + 30, bw, 24, tr("Load VRAM"));
		lv->callback(vram_button, (void *) V_LOAD_VRAM);
		lv->labelsize(12);
		gv->end();
		vw_zoom = new Zoom_Box(bx + (bw - 64) / 2, H - 64 - 50, 64, 64);
		vw_info = new Fl_Box(bx - 4, H - 46, bw + 8, 36);
		vw_info->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
		vw_info->labelfont(FL_COURIER);
		vw_info->labelsize(12);
		vw->end();
		Gui_Place_Tool_Window(vw);
	}
	vw->show();
	Theme_Window_Shown(vw);
}

// ===================================================================================================
// VDP Sprites (vdp_sprites.cpp): the 80 entries of the sprite table

static unsigned short spr_table[80 * 4];

// the table from the address of register 5, wrapping at 64 KB (gens64 in vdp_sprites.cpp)
static unsigned short *sprite_table(void)
{
	unsigned int base = (VDP_Reg.Spr_Att_Adr & 0x7F) << 9;
	for (unsigned int k = 0; k < 80 * 4; k++)
		spr_table[k] = *(unsigned short *) (VRam + ((base + k * 2) & 0xFFFE));
	return spr_table;
}

static unsigned char true_size(unsigned short d) { return d < 4 ? (unsigned char) ((d + 1) * 8) : 0; }

static Fl_Double_Window *sw;
static Fl_Hold_Browser *sw_list;
static Fl_Widget *sw_prev1, *sw_prev2;

// the sprite (its tiles column by column) at zoom z, the palette of the sprite
class Sprite_Box : public Fl_Widget
{
public:
	int zoom;
	Sprite_Box(int X, int Y, int W, int H, int z) : Fl_Widget(X, Y, W, H), zoom(z) { box(FL_DOWN_BOX); }
	void draw() FL_OVERRIDE
	{
		draw_box();
		int sel = sw_list->value() - 1;
		if (sel < 0)
			return;
		unsigned short *d = sprite_table() + sel * 4;
		unsigned int tile = d[2] & 0x07FF;
		int sh = true_size((d[1] & 0x0C00) >> 10), sv = true_size((d[1] & 0x0300) >> 8);
		int pal = (d[2] & 0x6000) >> 13;
		std::vector<unsigned char> img(32 * 32 * 3, 0);
		for (int y0 = 0; y0 < 32; y0++)
			for (int x0 = 0; x0 < 32; x0++)
			{
				unsigned int c = Fl::get_color(FL_BACKGROUND_COLOR) >> 8;
				img[(y0 * 32 + x0) * 3] = c >> 16;
				img[(y0 * 32 + x0) * 3 + 1] = c >> 8;
				img[(y0 * 32 + x0) * 3 + 2] = c;
			}
		for (int px = 0; px < sh; px += 8)
			for (int py = 0; py < sv; py += 8, tile++)
				for (int j = 0; j < 8; j++)
				{
					const unsigned char *row = &VRam[(tile & 0x7FF) * 32 + j * 4];
					unsigned char nib[8] = { (unsigned char) (row[1] >> 4), (unsigned char) (row[1] & 15),
						(unsigned char) (row[0] >> 4), (unsigned char) (row[0] & 15),
						(unsigned char) (row[3] >> 4), (unsigned char) (row[3] & 15),
						(unsigned char) (row[2] >> 4), (unsigned char) (row[2] & 15) };
					for (int i = 0; i < 8; i++)
					{
						unsigned int c = cram_rgb(16 * pal + nib[i]);
						unsigned char *p = &img[((py + j) * 32 + px + i) * 3];
						p[0] = c >> 16; p[1] = c >> 8; p[2] = c;
					}
				}
		std::vector<unsigned char> big(32 * zoom * 32 * zoom * 3);
		for (int yy = 0; yy < 32 * zoom; yy++)
			for (int xx = 0; xx < 32 * zoom; xx++)
				memcpy(&big[(yy * 32 * zoom + xx) * 3], &img[((yy / zoom) * 32 + xx / zoom) * 3], 3);
		fl_draw_image(&big[0], x() + 2, y() + 2, 32 * zoom, 32 * zoom, 3);
	}
};

static void sprites_update(void)
{
	unsigned short *d = sprite_table();
	for (int i = 0; i < 80; i++, d += 4)
	{
		char s[96];
		int t = 0;
		if (d[2] & 0x8000) t |= 4;
		if (d[2] & 0x1000) t |= 2;
		if (d[2] & 0x0800) t |= 1;
		snprintf(s, sizeof(s), "@f@.%02d  %4d  %4d  %02dx%02d  %02d %2d  %03X  %c%c%c", i, d[0] & 0x03FF, d[3] & 0x03FF,
			true_size((d[1] & 0x0C00) >> 10), true_size((d[1] & 0x0300) >> 8), d[1] & 0x007F, (d[2] & 0x6000) >> 13,
			d[2] & 0x07FF, t & 4 ? 'P' : 'p', t & 2 ? 'V' : 'v', t & 1 ? 'H' : 'h');
		if (i < sw_list->size())
		{
			if (strcmp(sw_list->text(i + 1), s))
				sw_list->text(i + 1, s);
		}
		else
			sw_list->add(s);
	}
	sw_prev1->redraw();
	sw_prev2->redraw();
}

// DumpSprite_KMod: the sprite as a 16-colour BMP
static void sprite_dump(Fl_Widget *, void *)
{
	int sel = sw_list->value() - 1;
	if (sel < 0)
		return;
	std::string name = save_name(tr("Dump sprite"), (std::string(Rom_Name) + "_Spr.bmp").c_str());
	if (name.empty())
		return;
	unsigned short *d = sprite_table() + sel * 4;
	unsigned int tile = d[2] & 0x07FF;
	int sh = true_size((d[1] & 0x0C00) >> 10), sv = true_size((d[1] & 0x0300) >> 8);
	int pal = (d[2] & 0x6000) >> 13;
	int image = sh * sv / 2;
	std::vector<unsigned char> bits(image);
	for (int px = 0; px < sh; px += 8)
		for (int py = 0; py < sv; py += 8, tile++)
			for (int j = 0; j < 8; j++)
			{
				int row = (sv - 1) - (py + j);
				const unsigned char *src = &VRam[(tile & 0x7FF) * 32 + j * 4];
				unsigned char *dst = &bits[px / 2 + row * sh / 2];
				dst[0] = src[1];
				dst[1] = src[0];
				dst[2] = src[3];
				dst[3] = src[2];
			}
	FILE *f = fopen(name.c_str(), "wb");
	if (!f)
	{
		fl_alert(tr("Cannot write %s"), name.c_str());
		return;
	}
	auto w16 = [&](unsigned v) { fputc(v & 0xFF, f); fputc((v >> 8) & 0xFF, f); };
	auto w32 = [&](unsigned v) { w16(v & 0xFFFF); w16(v >> 16); };
	unsigned off = 14 + 40 + 16 * 4;
	fputc('B', f); fputc('M', f); w32(off + image); w16(0); w16(0); w32(off);
	w32(40); w32(sh); w32(sv); w16(1); w16(4); w32(0); w32(image); w32(0); w32(0); w32(16); w32(0);
	for (int j = 0; j < 16; j++)
	{
		unsigned int c = cram_rgb(16 * pal + j);
		fputc(c & 0xFF, f); fputc((c >> 8) & 0xFF, f); fputc((c >> 16) & 0xFF, f); fputc(0, f);
	}
	fwrite(&bits[0], 1, image, f);
	fclose(f);
	Gui_Info("Sprite dumped", 1500, false);
}

void Gui_Vdp_Sprites(void)
{
	if (!sw)
	{
		const int W = 420, H = 470;
		sw = new Fl_Double_Window(W, H, tr("VDP Sprites"));
		Fl_Box *head = new Fl_Box(10, 6, W - 20, 18, "Num  Ypos  Xpos  Size   Link Pal Tile  Flags*");
		head->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
		head->labelfont(FL_COURIER);
		head->labelsize(12);
		sw_list = new Fl_Hold_Browser(10, 26, W - 20, 280);
		sw_list->textfont(FL_COURIER);
		sw_list->textsize(12);
		sw_list->callback([](Fl_Widget *, void *) { sw_prev1->redraw(); sw_prev2->redraw(); });
		Fl_Box *note = new Fl_Box(10, 308, 200, 18, "* Priority / VFlip / HFlip");
		note->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
		note->labelsize(12);
		sw_prev1 = new Sprite_Box(10, 334, 68, 68, 2);
		sw_prev2 = new Sprite_Box(90, 334, 132, 132, 4);
		(new Fl_Button(W - 120, 360, 110, 26, tr("Dump")))->callback(sprite_dump);
		sw->end();
		Gui_Place_Tool_Window(sw);
	}
	sprites_update();
	sw->show();
	Theme_Window_Shown(sw);
}

// ===================================================================================================

void Viewers_Frame(void)	// every frame (Update_RAM_Search of Gens.exe)
{
	if (hw && hw->shown())
		hv->redraw();
	if (vw && vw->shown())
		vv->redraw();
	if (sw && sw->shown())
		sprites_update();
}
