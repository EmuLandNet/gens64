// gens64: the 68000 and Z80 debuggers of Gens r57shell mod in gens-fltk (Tools > M68k Debug, z80 Debug),
// as the windows of Gens.exe (win32/debugwindow.cpp, m68k_debugwindow.cpp, z80_debugwindow.cpp;
// r57shell 2012-2014): breakpoints on PC / read / write ranges ("forbid" ranges suppress the others),
// Step Into (F7), Step Over (F6), Run (F5), the call stack (68000), the code map (.map: one bit per
// executed address; executed code is disassembled, the rest is shown byte by byte).
// Stopping at a breakpoint runs the event loop inside the CPU core, in the middle of an instruction:
// Debugger_Stopped is set meanwhile (the core then refuses state load/save, see save.cpp), the menu of
// the main window is off and its keys are ignored; closing the debugger window resumes.
// Differences from Gens.exe (marked "gens64"):
// - the disassembly scrolls with the mouse wheel too;
// - the hooks of the Z80 core (z80_trace_*) are set only while the z80 Debug window or a Lua window is open.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#undef min	// core_compat.h (forced): the std headers need theirs
#undef max
#include <string>
#include <vector>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Widget.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Scrollbar.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/fl_draw.H>

#include "fltk_gui.h"
#include "core_host.h"
#include "core_state.h"
#include "gens.h"
#include "Rom.h"
#include "Mem_M68k.h"
#include "Mem_Z80.h"
#include "Star_68k.h"
#include "z80.h"
#include "luascript.h"

extern "C" {
	char *M68KDisasm2(unsigned short (*NW)(), unsigned int (*NL)(), unsigned int hook_pc);	// M68KD.c
	int z80dis(unsigned char *buf, int *Counter, char str[128]);				// z80dis.c
	extern void (*z80_trace_pc)(unsigned int pc);						// z80_asm.c
	extern void (*z80_trace_read)(unsigned int adr, unsigned int size);
	extern void (*z80_trace_write)(unsigned int adr, unsigned int size);
}

typedef unsigned int dbg_u32;

enum { ROWS = 26, ROW_H = 18, VIEW_W = 400 };

struct Break_Range
{
	bool enabled;
	dbg_u32 start, end;
	unsigned char type;	// 1 PC, 2 read, 4 write, 8 forbid
};

class Debugger;

// ---- the window ----

class Disasm_View : public Fl_Widget
{
public:
	Debugger *d;
	Disasm_View(int X, int Y, int W, int H) : Fl_Widget(X, Y, W, H), d(NULL) {}
	void draw() override;
	int handle(int e) override;
};

class Debug_Window : public Fl_Double_Window
{
public:
	Debugger *d;
	Debug_Window(int W, int H, const char *l) : Fl_Double_Window(W, H, l), d(NULL) {}
	int handle(int e) override;
};

struct Row
{
	dbg_u32 addr;
	bool code, current;
	std::string op, args;	// code: mnemonic and operands; else the byte
};

class Debugger
{
public:
	const char *title;
	dbg_u32 addr_mask;
	int addr_digits;
	std::vector<dbg_u32> callstack;
	std::vector<Break_Range> breaks;
	std::vector<unsigned char> dismap;
	std::string why;
	bool step_into;
	dbg_u32 step_over;
	int selected;
	bool stopped;	// in the loop of Breakpoint
	int scroll_pos;	// the scroll bar before its last change
	dbg_u32 last_pc, prev_pc;
	Row rows[ROWS];

	Debug_Window *win;
	Disasm_View *view;
	Fl_Scrollbar *scroll;
	Fl_Hold_Browser *break_list, *stack_list;
	Fl_Box *regs, *why_box;

	Debugger(const char *t, dbg_u32 mask, int digits) : title(t), addr_mask(mask), addr_digits(digits), step_into(false),
		step_over((dbg_u32) -1), selected(-1), stopped(false), scroll_pos(0), last_pc(0), prev_pc(0), win(NULL), view(NULL),
		scroll(NULL), break_list(NULL), stack_list(NULL), regs(NULL), why_box(NULL)
	{
		dismap.resize((size_t) (mask + 1) >> 3);
	}
	virtual ~Debugger() {}

	bool open() const { return win && win->shown(); }
	bool executed(dbg_u32 a) const { return a <= addr_mask && (dismap[a >> 3] & (1 << (a & 7))); }

	virtual int disasm_len(dbg_u32 pc) = 0;
	virtual void disasm_row(dbg_u32 pc, Row &r, dbg_u32 &next) = 0;	// executed code
	virtual unsigned char byte_at(dbg_u32 a) = 0;
	virtual std::string registers() = 0;
	virtual void do_step_over() = 0;
	virtual void opened(bool on) {}

	int nearest_scroll(int x)
	{
		int i;
		for (i = 0; i < 10; ++i)
			if (x - i >= 0 && executed((dbg_u32) (x - i)))
				break;
		if (i != 10 && disasm_len((dbg_u32) (x - i)) > i)
			x -= i;
		return x;
	}

	void set_why(const char *s)
	{
		why = s;
		if (why_box)
			why_box->copy_label(s);
	}

	bool break_pc(dbg_u32 pc)
	{
		bool r = false;
		for (auto &b : breaks)
		{
			if (!b.enabled || !(b.type & 1))
				continue;
			if (pc >= b.start && pc <= b.end)
			{
				if (b.type & 8)
					return false;
				r = true;
			}
		}
		return r;
	}

	bool break_access(dbg_u32 pc, dbg_u32 start, dbg_u32 stop, unsigned char kind)	// kind 2 read, 4 write
	{
		bool r = false;
		for (auto &b : breaks)
		{
			if (b.enabled && (b.type & 8))
			{
				if ((b.type & 1) && pc >= b.start && pc <= b.end)
					return false;
				if ((b.type & kind) && start >= b.start && stop <= b.end)
					return false;
			}
			if (!b.enabled || !(b.type & kind) || (b.type & 8))
				continue;
			if (stop >= b.start && start <= b.end)
				r = true;
		}
		return r;
	}

	void trace_pc_common(dbg_u32 pc)
	{
		prev_pc = last_pc;
		last_pc = pc & addr_mask;
		dismap[last_pc >> 3] |= 1 << (last_pc & 7);
		bool br = false;
		if (step_into || step_over == last_pc)
		{
			br = true;
			set_why(step_into ? "StepInto" : "StepOver");
		}
		if (!br && break_pc(last_pc))
		{
			br = true;
			char s[40];
			snprintf(s, sizeof(s), "Breakpoint PC:%0*X", addr_digits, last_pc);
			set_why(s);
		}
		if (br)
		{
			step_into = false;
			step_over = (dbg_u32) -1;
			breakpoint(last_pc);
		}
	}

	void trace_access(dbg_u32 start, dbg_u32 stop, bool write)
	{
		if (!break_access(last_pc, start, stop, write ? 4 : 2))
			return;
		char s[48];
		snprintf(s, sizeof(s), "%s: %0*X-%0*X", write ? tr("Write") : tr("Read"), addr_digits, start, addr_digits, stop);
		set_why(s);
		breakpoint(last_pc);
	}

	void breakpoint(dbg_u32 pc);
	void window();
	void build();
	void update();
	void show_address(dbg_u32 pc)
	{
		window();
		bool shown = false;
		for (int i = 0; i < ROWS; i++)
			if (rows[i].addr == pc)
				shown = true;
		if (!shown)
			scroll->value((int) pc);
		update();
	}
	void scroll_to(int pos)
	{
		int maxp = (int) (addr_mask + 1) - ROWS;
		if (pos < 0)
			pos = 0;
		if (pos > maxp)
			pos = maxp;
		scroll->value(pos);
		update();
	}
	void line_up() { scroll_to(nearest_scroll(nearest_scroll(scroll->value()) - 1)); }
	void line_down()
	{
		int p = nearest_scroll(scroll->value());
		p += executed((dbg_u32) p) ? disasm_len((dbg_u32) p) : 1;
		scroll_to(p);
	}
	void update_break(int n);
	void fill_breaks();
	void run() { stopped = false; }
	void step_in() { step_into = true; stopped = false; }
	void step_ov() { do_step_over(); stopped = false; }
	void closed()
	{
		stopped = false;	// closing the debugger resumes the emulation
		step_into = false;
		step_over = (dbg_u32) -1;
		opened(false);
	}
	void reset_map()
	{
		if (!dismap.empty())
			memset(&dismap[0], 0, dismap.size());
	}
	void load_map(const char *name)
	{
		FILE *f = fopen(name, "rb");
		if (!f)
			return;
		reset_map();
		size_t n = fread(&dismap[0], 1, dismap.size(), f);	// older smaller maps load too
		(void) n;
		fclose(f);
	}
	void save_map(const char *name)
	{
		FILE *f = fopen(name, "wb");
		if (!f)
			return;
		fwrite(&dismap[0], 1, dismap.size(), f);
		fclose(f);
	}
};

// ---- the 68000 (main CPU) ----

extern "C" struct S68000CONTEXT main68k_context;

// 68000 word at a (24-bit) without side effects: ROM and RAM only, 0 elsewhere (as Gens.exe)
static unsigned short m68k_read16(unsigned int a)
{
	a &= 0xFFFFFE;
	if (Rom_Mapper && a < 0xA00000)
		return *(unsigned short *) (Rom_Data + Rom_Page[a >> 19] + (a & 0x7FFFF));
	if (a < 0x400000)
		return (a < sizeof(Rom_Data)) ? *(unsigned short *) (Rom_Data + a) : 0;
	if (a >= 0xE00000)
		return *(unsigned short *) (Ram_68k + (a & 0xFFFF));
	return 0;
}
static unsigned int m68k_dpc;
static unsigned short m68k_nw(void)
{
	unsigned short v = m68k_read16(m68k_dpc);
	m68k_dpc += 2;
	return v;
}
static unsigned int m68k_nl(void)
{
	unsigned int v = (unsigned int) m68k_read16(m68k_dpc) << 16;
	v |= m68k_read16(m68k_dpc + 2);
	m68k_dpc += 4;
	return v;
}
static const char *m68k_disasm(dbg_u32 pc)
{
	m68k_dpc = pc & 0xFFFFFF;
	return M68KDisasm2(m68k_nw, m68k_nl, pc & 0xFFFFFF);
}

class M68k_Debugger : public Debugger
{
public:
	M68k_Debugger() : Debugger(tr("M68k Debug"), 0xFFFFFF, 6) {}

	int disasm_len(dbg_u32 pc) override
	{
		m68k_disasm(pc);
		return (int) ((m68k_dpc - (pc & 0xFFFFFF)) & 0xFFFFFF);
	}
	void disasm_row(dbg_u32 pc, Row &r, dbg_u32 &next) override
	{
		char buff[256];
		snprintf(buff, sizeof(buff), "%-33s", m68k_disasm(pc));
		next = m68k_dpc & 0xFFFFFF;
		buff[7] = 0;
		for (char *p = buff; *p; p++)
			*p = (char) tolower((unsigned char) *p);
		r.op = buff;
		r.args = buff + 8;
		while (!r.args.empty() && r.args.back() == ' ')
			r.args.pop_back();
	}
	unsigned char byte_at(dbg_u32 a) override
	{
		unsigned short s = m68k_read16(a);
		return (a & 1) ? (s & 0xFF) : (s >> 8);
	}
	std::string registers() override
	{
		const S68000CONTEXT &c = main68k_context;
		char b[512];
		snprintf(b, sizeof(b), "A0: %08X  D0: %08X\nA1: %08X  D1: %08X\nA2: %08X  D2: %08X\nA3: %08X  D3: %08X\n"
			"A4: %08X  D4: %08X\nA5: %08X  D5: %08X\nA6: %08X  D6: %08X\nA7: %08X  D7: %08X\n"
			"PC: %06X  Prev: %06X\nSR: %04X  %c%c%c%c%c",
			c.areg[0], c.dreg[0], c.areg[1], c.dreg[1], c.areg[2], c.dreg[2], c.areg[3], c.dreg[3],
			c.areg[4], c.dreg[4], c.areg[5], c.dreg[5], c.areg[6], c.dreg[6], c.areg[7], c.dreg[7],
			last_pc, prev_pc, c.sr, (c.sr & 0x10) ? 'X' : 'x', (c.sr & 0x08) ? 'N' : 'n', (c.sr & 0x04) ? 'Z' : 'z',
			(c.sr & 0x02) ? 'V' : 'v', (c.sr & 0x01) ? 'C' : 'c');
		return b;
	}
	void do_step_over() override
	{
		const char *dis = m68k_disasm(last_pc);
		if (strncmp(dis, "JSR", 3) == 0 || strncmp(dis, "BSR", 3) == 0)
			step_over = m68k_dpc & 0xFFFFFF;	// the instruction after the call
		else
		{
			step_into = true;
			step_over = (dbg_u32) -1;
		}
	}
	void trace_pc(dbg_u32 pc)
	{
		trace_pc_common(pc);
		int opc = m68k_read16(last_pc);
		if ((opc & 0xFFC0) == 0x4E80 || (opc & 0xFF00) == 0x6100)	// jsr, bsr
		{
			if (callstack.size() == 100)
				callstack.erase(callstack.begin());
			callstack.push_back(last_pc);
		}
		if (opc == 0x4E75 && !callstack.empty())	// rts
			callstack.pop_back();
	}
};

// ---- the Z80 ----

// a copy of the Z80 address space without side effects: 0000-3FFF Z80 RAM (8 KB, mirrored), the rest 0
static unsigned char z80_mem[0x10000 + 8];
static void z80_snapshot(void)
{
	for (int a = 0; a < 0x4000; a++)
		z80_mem[a] = Ram_Z80[a & 0x1FFF];
	memset(z80_mem + 0x4000, 0, sizeof(z80_mem) - 0x4000);
}

static void z80_hook_pc(unsigned int pc);
static void z80_hook_read(unsigned int adr, unsigned int size);
static void z80_hook_write(unsigned int adr, unsigned int size);

class Z80_Debugger : public Debugger
{
public:
	Z80_Debugger() : Debugger(tr("z80 Debug"), 0xFFFF, 4) {}

	int disasm_len(dbg_u32 pc) override
	{
		char ch[128];
		int p = (int) (pc & 0xFFFF);
		z80_snapshot();
		z80dis(z80_mem, &p, ch);
		return p - (int) (pc & 0xFFFF);
	}
	void disasm_row(dbg_u32 pc, Row &r, dbg_u32 &next) override
	{
		char ch[128];
		int p = (int) (pc & 0xFFFF);
		z80dis(z80_mem, &p, ch);	// "PPPP: bytes<pad to 18>mnemonic\n"
		next = (dbg_u32) p & 0xFFFF;
		std::string s = ch + 6;
		while (!s.empty() && (s.back() == '\n' || s.back() == ' '))
			s.pop_back();
		r.op = "";
		r.args = s;
	}
	unsigned char byte_at(dbg_u32 a) override { return z80_mem[a & 0xFFFF]; }
	std::string registers() override
	{
		const Z80_CONTEXT &z = M_Z80;
		char b[600];
		snprintf(b, sizeof(b),
			"AF =%.4X BC =%.4X DE =%.4X\nAF'=%.4X BC'=%.4X DE'=%.4X\nHL =%.4X HL'=%.4X SP =%.4X\n"
			"IX =%.4X IY =%.4X PC =%.4X\nIFF1=%d IFF2=%d I=%.2X IM=%d\n%c%c%c%c%c%c%c%c  Prev: %.4X\n"
			"Status=%.2X ILine=%.2X IVect=%.2X\nBank=%.6X State=%.2X",
			z.AF.b.A << 8 | z.AF.b.F, z.BC.w.BC & 0xFFFF, z.DE.w.DE & 0xFFFF,
			z.AF2.b.A2 << 8 | z.AF2.b.F2, z.BC2.w.BC2 & 0xFFFF, z.DE2.w.DE2 & 0xFFFF,
			z.HL.w.HL & 0xFFFF, z.HL2.w.HL2 & 0xFFFF, z.SP.w.SP & 0xFFFF,
			z.IX.w.IX & 0xFFFF, z.IY.w.IY & 0xFFFF, last_pc,
			z.IFF.b.IFF1 ? 1 : 0, z.IFF.b.IFF2 ? 1 : 0, z.I, z.IM,
			(z.AF.b.F & 0x80) ? 'S' : 's', (z.AF.b.F & 0x40) ? 'Z' : 'z', (z.AF.b.FXY & 0x20) ? 'Y' : 'y',
			(z.AF.b.F & 0x10) ? 'H' : 'h', (z.AF.b.FXY & 0x08) ? 'X' : 'x', (z.AF.b.F & 0x04) ? 'P' : 'p',
			(z.AF.b.F & 0x02) ? 'N' : 'n', (z.AF.b.F & 0x01) ? 'C' : 'c', prev_pc,
			z.Status & 0xFF, z.IntLine, z.IntVect, Bank_Z80, Z80_State);
		return b;
	}
	void do_step_over() override
	{
		char ch[128];
		int p = (int) last_pc;
		z80_snapshot();
		z80dis(z80_mem, &p, ch);
		if (strncmp(ch + 18, "CALL", 4) == 0)
			step_over = (dbg_u32) p & 0xFFFF;	// the instruction after the call
		else
		{
			step_into = true;
			step_over = (dbg_u32) -1;
		}
	}
	void opened(bool on) override
	{
		Debugger_Update_Z80_Hooks();
	}
};

static M68k_Debugger m68k_dbg;
static Z80_Debugger z80_dbg;
bool Debugger_M68k_Active = false;	// the 68000 window is open (fltk_host.cpp: the hooks go there)

// the hooks of the Z80 core: the debugger and the memory hooks of Lua (z80_debugwindow.cpp of Gens.exe)
static void z80_hook_pc(unsigned int pc)
{
	if (z80_dbg.open())
		z80_dbg.trace_pc_common(pc);
	CallRegisteredLuaMemHook(pc, 1, 0, LUAMEMHOOK_EXEC_Z80);
}
static void z80_hook_read(unsigned int adr, unsigned int size)
{
	if (z80_dbg.open())
		z80_dbg.trace_access(adr, adr + size - 1, false);
	CallRegisteredLuaMemHook(adr, size, 0, LUAMEMHOOK_READ_Z80);
}
static void z80_hook_write(unsigned int adr, unsigned int size)
{
	if (z80_dbg.open())
		z80_dbg.trace_access(adr, adr + size - 1, true);
	CallRegisteredLuaMemHook(adr, size, 0, LUAMEMHOOK_WRITE_Z80);
}

// gens64: the Z80 core calls its hooks only while the z80 Debug window or a Lua window is open
void Debugger_Update_Z80_Hooks(void)
{
	bool on = z80_dbg.open() || Lua_Window_Count() > 0;
	z80_trace_pc = on ? z80_hook_pc : NULL;
	z80_trace_read = on ? z80_hook_read : NULL;
	z80_trace_write = on ? z80_hook_write : NULL;
}

// ---- the window: drawing and events ----

void Disasm_View::draw()
{
	fl_push_clip(x(), y(), w(), h());
	fl_color(FL_WHITE);
	fl_rectf(x(), y(), w(), h());
	fl_font(FL_COURIER_BOLD, 13);
	int asc = fl_height() - fl_descent();
	for (int i = 0; i < ROWS; i++)
	{
		const Row &r = d->rows[i];
		int ty = y() + i * ROW_H + (ROW_H - fl_height()) / 2 + asc;
		char a[16];
		snprintf(a, sizeof(a), "%0*X", d->addr_digits, r.addr);
		fl_color(FL_BLACK);
		fl_draw(a, x() + 5, ty);
		if (r.code)
		{
			Fl_Color c = r.current ? fl_rgb_color(0, 0xCC, 0) : fl_rgb_color(0, 0, 0xCC);
			if (r.op.empty())	// Z80: bytes and the instruction in one colour
			{
				fl_color(c);
				fl_draw(r.args.c_str(), x() + 60, ty);
			}
			else
			{
				fl_color(c);
				fl_draw(r.op.c_str(), x() + 60, ty);
				fl_color(FL_BLACK);
				fl_draw(r.args.c_str(), x() + 130, ty);
			}
		}
		else
		{
			fl_color(FL_BLACK);
			fl_draw(r.args.c_str(), x() + 60, ty);
		}
	}
	if (d->selected >= 0)
	{
		fl_color(FL_BLACK);
		fl_line_style(FL_DOT);
		fl_rect(x(), y() + d->selected * ROW_H, w(), ROW_H - 1);
		fl_line_style(0);
	}
	fl_pop_clip();
}

int Disasm_View::handle(int e)
{
	switch (e)
	{
	case FL_PUSH:
	{
		int line = (Fl::event_y() - y()) / ROW_H;
		d->selected = (line >= 0 && line < ROWS) ? line : -1;
		redraw();
		return 1;
	}
	case FL_MOUSEWHEEL:	// gens64
	{
		int n = Fl::event_dy();
		for (int i = 0; i < 3 * (n < 0 ? -n : n); i++)
		{
			if (n < 0)
				d->line_up();
			else
				d->line_down();
		}
		return 1;
	}
	}
	return Fl_Widget::handle(e);
}

int Debug_Window::handle(int e)
{
	if ((e == FL_KEYDOWN || e == FL_SHORTCUT) && !(Fl::event_state() & (FL_SHIFT | FL_CTRL | FL_ALT)))
	{
		switch (Fl::event_key())
		{
		case FL_F + 5: d->run(); return 1;
		case FL_F + 6: d->step_ov(); return 1;
		case FL_F + 7: d->step_in(); return 1;
		}
		// gens64: the keys of the scroll bar, unless a list has the focus
		if (e == FL_KEYDOWN && Fl::focus() != d->break_list && Fl::focus() != d->stack_list)
		{
			switch (Fl::event_key())
			{
			case FL_Up: d->line_up(); return 1;
			case FL_Down: d->line_down(); return 1;
			case FL_Page_Up: d->scroll_to(d->scroll_pos - 15); return 1;
			case FL_Page_Down: d->scroll_to(d->scroll_pos + 15); return 1;
			}
		}
	}
	if (e == FL_SHORTCUT && Fl::event_key() == FL_Escape)
		return 1;	// not closed by Escape (a key of the emulator)
	return Fl_Double_Window::handle(e);
}

void Debugger::update_break(int n)
{
	const Break_Range &b = breaks[n];
	char s[64];
	snprintf(s, sizeof(s), "@f@.%c %06X-%06X %c%c%c%c", b.enabled ? 'x' : ' ', b.start, b.end,
		(b.type & 1) ? 'p' : ' ', (b.type & 2) ? 'r' : ' ', (b.type & 4) ? 'w' : ' ', (b.type & 8) ? 'f' : ' ');
	break_list->text(n + 1, s);
	break_list->value(n + 1);
}

void Debugger::fill_breaks()
{
	break_list->clear();
	for (size_t i = 0; i < breaks.size(); i++)
	{
		break_list->add("");
		update_break((int) i);
	}
}

// the Edit Breakpoint dialog (IDD_EDIT_BREAK): "start-end" in hexadecimal, Enable, PC, Read, Write, Forbid
static bool edit_break(Fl_Window *parent, Break_Range &b)
{
	Fl_Double_Window dlg(320, 76, tr("Edit Breakpoint"));
	Fl_Input range(10, 10, 130, 24);
	Fl_Check_Button forbid(148, 10, 70, 24, tr("Forbid"));
	Fl_Check_Button enable(10, 42, 66, 24, tr("Enable"));
	Fl_Check_Button pc(76, 42, 44, 24, "PC");
	Fl_Check_Button rd(120, 42, 56, 24, tr("Read"));
	Fl_Check_Button wr(176, 42, 60, 24, tr("Write"));
	Fl_Return_Button ok(248, 10, 64, 24, "OK");
	Fl_Button cancel(248, 42, 64, 24, tr("Cancel"));
	dlg.end();
	dlg.set_modal();
	char s[32];
	snprintf(s, sizeof(s), "%06X-%06X", b.start, b.end);
	range.value(s);
	forbid.value((b.type & 8) != 0);
	enable.value(b.enabled);
	pc.value((b.type & 1) != 0);
	rd.value((b.type & 2) != 0);
	wr.value((b.type & 4) != 0);
	int result = 0;
	ok.callback([](Fl_Widget *w, void *v) { *(int *) v = 1; w->window()->hide(); }, &result);
	cancel.callback([](Fl_Widget *w, void *) { w->window()->hide(); });
	dlg.position(parent->x() + 40, parent->y() + 60);
	dlg.show();
	range.take_focus();
	while (dlg.shown())
		Fl::wait();
	if (!result)
		return false;
	unsigned int st = 0, en = 0;
	int n = sscanf(range.value(), "%x-%x", &st, &en);
	if (n >= 1)
	{
		b.start = st;
		b.end = (n == 1 || en < st) ? st : en;
	}
	b.enabled = enable.value() != 0;
	b.type = (pc.value() ? 1 : 0) | (rd.value() ? 2 : 0) | (wr.value() ? 4 : 0) | (forbid.value() ? 8 : 0);
	return true;
}

static std::string map_name(const char *title, bool save)
{
	Fl_Native_File_Chooser fc;
	fc.title(title);
	fc.type(save ? Fl_Native_File_Chooser::BROWSE_SAVE_FILE : Fl_Native_File_Chooser::BROWSE_FILE);
	if (save)
		fc.options(Fl_Native_File_Chooser::SAVEAS_CONFIRM);
	fc.filter(tr_filter("All files\t*").c_str());
	std::string preset = std::string(Rom_Name) + ".map";
	Gui_Chooser_Start(fc, NULL, preset.c_str());
	if (fc.show() != 0)
		return "";
	return fc.filename();
}

void Debugger::build()
{
	const int RX = VIEW_W + 30, RW = 270, H = ROWS * ROW_H + 10;	// RW: room for the Russian texts
	win = new Debug_Window(RX + RW + 6, H, title);
	win->d = this;
	view = new Disasm_View(5, 5, VIEW_W, ROWS * ROW_H);
	view->d = this;
	scroll = new Fl_Scrollbar(VIEW_W + 8, 5, 16, ROWS * ROW_H);
	scroll->type(FL_VERTICAL);
	scroll->bounds(0, (double) ((int) (addr_mask + 1) - ROWS));
	scroll->slider_size(0.02);
	scroll->linesize(1);
	scroll->value(0);
	scroll->callback([](Fl_Widget *w, void *v) {
		Debugger *d = (Debugger *) v;
		int now = (int) ((Fl_Scrollbar *) w)->value();
		// the arrows move one line (by the length of the instruction), as SB_LINEUP / SB_LINEDOWN
		if (now == d->scroll_pos + 1 || now == d->scroll_pos - 1)
		{
			((Fl_Scrollbar *) w)->value(d->scroll_pos);
			if (now > d->scroll_pos)
				d->line_down();
			else
				d->line_up();
		}
		else
			d->update();
	}, this);

	int y = 5;
	Fl_Box *bl = new Fl_Box(RX, y, RW, 18, tr("Breakpoints"));
	bl->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT);
	y += 18;
	break_list = new Fl_Hold_Browser(RX, y, RW, 80);
	break_list->textfont(FL_COURIER);
	break_list->callback([](Fl_Widget *w, void *v) {
		Debugger *d = (Debugger *) v;
		int n = ((Fl_Hold_Browser *) w)->value() - 1;
		if (n >= 0 && n < (int) d->breaks.size() && Fl::event_clicks() && Fl::event() == FL_RELEASE)
		{
			Fl::event_clicks(0);
			d->breaks[n].enabled = !d->breaks[n].enabled;
			d->update_break(n);
		}
	}, this);
	y += 82;
	Fl_Button *add = new Fl_Button(RX, y, 88, 22, tr("Add"));
	Fl_Button *edit = new Fl_Button(RX + 91, y, 88, 22, tr("Edit"));
	Fl_Button *del = new Fl_Button(RX + 182, y, 88, 22, tr("Del"));
	add->callback([](Fl_Widget *, void *v) {
		Debugger *d = (Debugger *) v;
		Break_Range b = { false, 0, 0, 0 };
		d->breaks.push_back(b);
		d->break_list->add("");
		int n = (int) d->breaks.size() - 1;
		d->update_break(n);
		if (edit_break(d->win, d->breaks[n]))
			d->update_break(n);
	}, this);
	edit->callback([](Fl_Widget *, void *v) {
		Debugger *d = (Debugger *) v;
		int n = d->break_list->value() - 1;
		if (n >= 0 && n < (int) d->breaks.size() && edit_break(d->win, d->breaks[n]))
			d->update_break(n);
	}, this);
	del->callback([](Fl_Widget *, void *v) {
		Debugger *d = (Debugger *) v;
		int n = d->break_list->value() - 1;
		if (n < 0 || n >= (int) d->breaks.size())
			return;
		d->breaks.erase(d->breaks.begin() + n);
		d->break_list->remove(n + 1);
		if (n < (int) d->breaks.size())
			d->break_list->value(n + 1);
		else if (!d->breaks.empty())
			d->break_list->value(n);
	}, this);
	y += 28;
	regs = new Fl_Box(RX, y, RW, 156);
	regs->labelfont(FL_COURIER);
	regs->labelsize(12);
	regs->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT | FL_ALIGN_TOP | FL_ALIGN_CLIP);
	y += 160;
	Fl_Button *si = new Fl_Button(RX, y, 132, 22, tr("Step Into"));
	Fl_Button *lm = new Fl_Button(RX + 138, y, 132, 22, tr("Load Map"));
	si->tooltip("F7");
	si->callback([](Fl_Widget *, void *v) { ((Debugger *) v)->step_in(); }, this);
	lm->callback([](Fl_Widget *, void *v) {
		Debugger *d = (Debugger *) v;
		std::string n = map_name(tr("Load Code Map..."), false);
		if (!n.empty())
		{
			d->load_map(n.c_str());
			d->update();
		}
	}, this);
	y += 25;
	Fl_Button *so = new Fl_Button(RX, y, 132, 22, tr("Step Over"));
	Fl_Button *sm = new Fl_Button(RX + 138, y, 132, 22, tr("Save Map"));
	so->tooltip("F6");
	so->callback([](Fl_Widget *, void *v) { ((Debugger *) v)->step_ov(); }, this);
	sm->callback([](Fl_Widget *, void *v) {
		Debugger *d = (Debugger *) v;
		std::string n = map_name(tr("Save Code Map As..."), true);
		if (!n.empty())
			d->save_map(n.c_str());
	}, this);
	y += 25;
	Fl_Button *run = new Fl_Button(RX, y, 132, 22, tr("Run"));
	run->tooltip("F5");
	run->callback([](Fl_Widget *, void *v) { ((Debugger *) v)->run(); }, this);
	y += 24;
	why_box = new Fl_Box(RX, y, RW, 18);
	why_box->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT | FL_ALIGN_CLIP);
	why_box->copy_label(why.c_str());
	y += 20;
	Fl_Box *cl = new Fl_Box(RX, y, RW, 18, tr("Call Stack"));
	cl->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT);
	y += 18;
	stack_list = new Fl_Hold_Browser(RX, y, RW, H - 5 - y);
	stack_list->textfont(FL_COURIER);
	stack_list->callback([](Fl_Widget *w, void *v) {
		Debugger *d = (Debugger *) v;
		int n = ((Fl_Hold_Browser *) w)->value() - 1;
		if (n >= 0 && n < (int) d->callstack.size() && Fl::event_clicks() && Fl::event() == FL_RELEASE)
		{
			Fl::event_clicks(0);
			d->scroll_to((int) d->callstack[d->callstack.size() - 1 - n]);
		}
	}, this);
	win->end();
	win->callback([](Fl_Widget *w, void *v) {
		w->hide();
		((Debugger *) v)->closed();
	}, this);
}

void Debugger::window()
{
	bool first = !win;
	if (first)
		build();
	if (!win->shown())
	{
		fill_breaks();
		if (first)
			Gui_Place_Tool_Window(win);
		win->show();
		opened(true);
		update();
	}
	else
		win->show();	// to the front
}

void Debugger::update()
{
	if (!open())
		return;
	if (this == &z80_dbg)
		z80_snapshot();
	scroll_pos = (int) scroll->value();
	dbg_u32 pc = (dbg_u32) nearest_scroll(scroll_pos) & addr_mask;
	for (int i = 0; i < ROWS; i++)
	{
		Row &r = rows[i];
		r.addr = pc;
		r.code = executed(pc);
		r.current = r.code && pc == last_pc;
		if (r.code)
		{
			dbg_u32 next;
			disasm_row(pc, r, next);
			pc = next & addr_mask;
		}
		else
		{
			char b[8];
			snprintf(b, sizeof(b), "%02X", byte_at(pc));
			r.op = "";
			r.args = b;
			pc = (pc + 1) & addr_mask;
		}
	}
	regs->copy_label(registers().c_str());
	stack_list->clear();
	for (size_t i = callstack.size(); i-- > 0;)
	{
		char b[16];
		snprintf(b, sizeof(b), "@f@.%06X", callstack[i]);
		stack_list->add(b);
	}
	why_box->copy_label(why.c_str());
	win->redraw();
}

void Debugger::breakpoint(dbg_u32 pc)
{
	// Debugger_Stopped first: the core then leaves the screen and the states alone (Do_VDP_Refresh,
	// save.cpp), the main window ignores its menu and keys
	Debugger_Stopped++;
	Gui_Debugger_Stopped(true);
	Ram_Tools_Frame();	// RAM Watch and the viewers
	Sound_Out_Clear();
	show_address(pc);
	if (!stopped)
	{
		stopped = true;
		while (stopped && open() && Gui_Running())
			Fl::wait(0.05);
		stopped = false;
	}
	Debugger_Stopped--;
	if (!Debugger_Stopped)
		Gui_Debugger_Stopped(false);
}

// ---- entry points ----

void Gui_M68k_Debug(void)
{
	m68k_dbg.window();
	Debugger_M68k_Active = true;
}

void Gui_Z80_Debug(void)
{
	z80_dbg.window();
}

void Debugger_Trace_Exec(void)
{
	if (!m68k_dbg.open())
	{
		Debugger_M68k_Active = false;
		return;
	}
	m68k_dbg.trace_pc(hook_pc);
}

void Debugger_Trace_Access(int what)
{
	if (!m68k_dbg.open())
		return;
	dbg_u32 a = hook_address & 0xFFFFFF;
	switch (what)
	{
	case CORE_TRACE_read_byte: m68k_dbg.trace_access(a, a, false); break;
	case CORE_TRACE_read_word: m68k_dbg.trace_access(a, (a + 1) & 0xFFFFFF, false); break;
	case CORE_TRACE_read_dword: m68k_dbg.trace_access(a, (a + 3) & 0xFFFFFF, false); break;
	case CORE_TRACE_write_byte: m68k_dbg.trace_access(a, a, true); break;
	case CORE_TRACE_write_word: m68k_dbg.trace_access(a, (a + 1) & 0xFFFFFF, true); break;
	case CORE_TRACE_write_dword: m68k_dbg.trace_access(a, (a + 3) & 0xFFFFFF, true); break;
	}
}

// gens.breakpoint / z80.breakpoint of Lua: stop in the debugger (opened if needed) at the instruction now
void Debugger_Lua_Break(bool z80, const char *why)
{
	if (z80)
	{
		Gui_Z80_Debug();
		z80_dbg.set_why(why);
		z80_dbg.breakpoint(z80_dbg.last_pc);
	}
	else
	{
		Gui_M68k_Debug();
		m68k_dbg.set_why(why);
		m68k_dbg.last_pc = hook_pc & 0xFFFFFF;	// the window may have just been opened: nothing traced yet
		m68k_dbg.breakpoint(m68k_dbg.last_pc);
	}
}

void Debugger_New_Game(void)
{
	Debugger *all[] = { &m68k_dbg, &z80_dbg };
	for (Debugger *d : all)
	{
		d->reset_map();
		d->callstack.clear();
		d->update();
	}
}
