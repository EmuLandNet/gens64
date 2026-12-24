// gens64: File > Open ROM + CD (24.12, docs/cd-modes.md): a cartridge (or none, or the 32X RAM cartridge)
// with a Sega CD image, and the 32X (Auto / Yes / No). The mode follows:
//   - a Mega Drive ROM + CD: mode 1 (the cartridge boots, the Sega CD at 400000) — Pier Solar's
//     Enhanced Soundtrack;
//   - a 32X ROM + CD: CD32X from the cartridge (Doom CD32X, KOBO) — not yet;
//   - the RAM cartridge + CD: CD32X from the disc, the 32X program loaded into the cartridge (OpenLara)
//     — not yet;
//   - no cartridge + a disc with "SEGA 32X" at 0x100 of its header: CD32X from the disc (Night Trap
//     32X...) — not yet; any other disc: the Sega CD as Open ROM.
// "No" 32X with a 32X ROM: its 68000 part on a Mega Drive with the Sega CD (mode 1). Images: .cue (with
// its data file) or .chd; no MP3 tracks. The last pairs: [ROM CD] Pair 1..10 of gens.cfg.
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Round_Button.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/fl_utf8.h>
#include <FL/filename.H>
#ifndef INLINE
#define INLINE static inline
#endif
#include <libchdr/chd.h>

#include "fltk_gui.h"
#include "gens.h"
#include "Rom.h"
#include "core_config.h"

namespace {

enum Cart { CART_NONE, CART_ROM, CART_RAM };
enum X32 { X32_AUTO, X32_YES, X32_NO };
enum { MAX_PAIRS = 10 };

struct Pair
{
	int cart = CART_ROM, x32 = X32_AUTO;
	std::string rom, cd;
};

std::string lower_ext(const std::string &n)
{
	size_t s = n.find_last_of("/\\|"), d = n.find_last_of('.');
	if (d == std::string::npos || (s != std::string::npos && d < s))
		return "";
	std::string e = n.substr(d + 1);
	for (char &c : e)
		c = (char) tolower((unsigned char) c);
	return e;
}

// the system name of a ROM's header (0x100), plain files only; "" otherwise
std::string rom_system(const std::string &name)
{
	if (name.find('|') != std::string::npos)
		return "";
	FILE *f = fl_fopen(name.c_str(), "rb");
	if (!f)
		return "";
	char h[16] = { 0 };
	fseek(f, 0x100, SEEK_SET);
	size_t n = fread(h, 1, 16, f);
	fclose(f);
	return std::string(h, n);
}

bool is_32x_rom(const std::string &name)
{
	return lower_ext(name) == "32x" || rom_system(name).compare(0, 8, "SEGA 32X") == 0;
}

// the first sector of a disc image (.cue: its first data file; .chd): "SEGADISCSYSTEM" at 0, the system at
// 0x100. false: not readable
bool disc_header(const std::string &image, std::string &system)
{
	unsigned char s[0x200];
	bool got = false;
	std::string e = lower_ext(image);
	if (e == "cue")
	{
		FILE *f = fl_fopen(image.c_str(), "rb");
		if (!f)
			return false;
		char line[1024];
		std::string file;
		int raw = -1;
		while (fgets(line, sizeof(line), f))
		{
			const char *p = line;
			while (*p == ' ' || *p == '\t')
				p++;
			if (!strncmp(p, "FILE", 4) && file.empty())
			{
				const char *q = strchr(p, '"'), *r = q ? strchr(q + 1, '"') : NULL;
				if (q && r)
					file.assign(q + 1, r - q - 1);
			}
			else if (!strncmp(p, "TRACK", 5) && raw < 0)
				raw = strstr(p, "2352") != NULL;
		}
		fclose(f);
		if (file.empty())
			return false;
		size_t sl = image.find_last_of("/\\");
		std::string path = (sl == std::string::npos ? "" : image.substr(0, sl + 1)) + file;
		FILE *b = fl_fopen(path.c_str(), "rb");
		if (!b)
			return false;
		fseek(b, raw > 0 ? 16 : 0, SEEK_SET);
		got = fread(s, 1, sizeof(s), b) == sizeof(s);
		fclose(b);
	}
	else if (e == "chd")
	{
		chd_file *c = NULL;
		if (chd_open(image.c_str(), CHD_OPEN_READ, NULL, &c) != CHDERR_NONE)
			return false;
		const chd_header *h = chd_get_header(c);
		std::vector<unsigned char> hunk(h->hunkbytes);
		if (chd_read(c, 0, &hunk[0]) == CHDERR_NONE && hunk.size() >= 16 + sizeof(s))
		{
			// a raw (2352) sector has the sync and the header first
			size_t off = !memcmp(&hunk[16], "SEGADISCSYSTEM", 14) ? 16 : 0;
			memcpy(s, &hunk[off], sizeof(s));
			got = true;
		}
		chd_close(c);
	}
	if (!got || memcmp(s, "SEGADISCSYSTEM", 14))
		return false;
	system.assign((const char *) s + 0x100, 16);
	return true;
}

// the mode of the choices; supported: false with its text "not yet"
struct Mode
{
	std::string text;
	bool ok = false, sega_cd_only = false, x32 = false;
};

Mode decide(const Pair &p)
{
	Mode m;
	if (p.cd.empty())
	{
		m.text = tr("Choose a CD image");
		return m;
	}
	std::string disc;
	if (!disc_header(p.cd, disc))
	{
		m.text = tr("Not a Sega CD image (.cue or .chd)");
		return m;
	}
	bool rom32 = p.cart == CART_ROM && !p.rom.empty() && is_32x_rom(p.rom);
	bool auto32 = p.cart == CART_RAM || rom32 || (p.cart == CART_NONE && disc.compare(0, 8, "SEGA 32X") == 0);
	m.x32 = p.x32 == X32_AUTO ? auto32 : p.x32 == X32_YES;
	std::string why;
	if (p.x32 == X32_AUTO)
		why = std::string(" — ") + (m.x32 ? tr("32X: auto, yes") : tr("32X: auto, no"));
	if (p.cart == CART_ROM && p.rom.empty())
	{
		m.text = tr("Choose a ROM");
		return m;
	}
	if (p.cart == CART_ROM && !m.x32)
	{
		m.text = rom32 ? tr("32X ROM without the 32X + Sega CD (mode 1)") : tr("Mega Drive + Sega CD, from the cartridge (mode 1)");
		m.ok = true;
	}
	else if (p.cart == CART_ROM)
		m.text = rom32 ? tr("Sega CD + 32X, from the cartridge — not yet") : tr("Mega Drive cartridge through the 32X + Sega CD — not yet");
	else if (p.cart == CART_RAM)
		m.text = m.x32 ? tr("Sega CD + 32X, from the disc, RAM cartridge — not yet") : tr("RAM cartridge without the 32X — not yet");
	else if (m.x32)
		m.text = tr("Sega CD + 32X, from the disc — not yet");
	else
	{
		m.text = tr("Sega CD, from the disc");
		m.ok = m.sega_cd_only = true;
	}
	m.text += why;
	return m;
}

// [ROM CD] Pair N: cart <TAB> 32X <TAB> ROM <TAB> CD (names may have "|" of archives)
std::vector<Pair> load_pairs(void)
{
	std::vector<Pair> v;
	for (int i = 1; i <= MAX_PAIRS; i++)
	{
		char key[32], val[4096];
		snprintf(key, sizeof(key), "Pair %d", i);
		Ini_Get_String("ROM CD", key, "", val, sizeof(val));
		std::string s = val;
		size_t a = s.find('\t'), b = a == std::string::npos ? a : s.find('\t', a + 1), c = b == std::string::npos ? b : s.find('\t', b + 1);
		if (c == std::string::npos)
			continue;
		Pair p;
		p.cart = atoi(s.substr(0, a).c_str());
		p.x32 = atoi(s.substr(a + 1, b - a - 1).c_str());
		p.rom = s.substr(b + 1, c - b - 1);
		p.cd = s.substr(c + 1);
		if (p.cart < 0 || p.cart > 2 || p.x32 < 0 || p.x32 > 2 || p.cd.empty())
			continue;
		v.push_back(p);
	}
	return v;
}

void save_pairs(const std::vector<Pair> &v)
{
	for (int i = 0; i < MAX_PAIRS; i++)
	{
		char key[32];
		snprintf(key, sizeof(key), "Pair %d", i + 1);
		std::string s;
		if (i < (int) v.size())
			s = std::to_string(v[i].cart) + "\t" + std::to_string(v[i].x32) + "\t" + v[i].rom + "\t" + v[i].cd;
		Gui_Config_Set_Now("ROM CD", key, s.c_str());
	}
}

std::string base_name(const std::string &n)
{
	size_t s = n.find_last_of("/\\|");
	return s == std::string::npos ? n : n.substr(s + 1);
}

std::string pair_label(const Pair &p)
{
	static const char *x[3] = { "", " [32X]", " [no 32X]" };
	std::string c = p.cart == CART_ROM ? base_name(p.rom) : p.cart == CART_RAM ? tr("RAM cartridge") : tr("no cartridge");
	std::string s = c + "  +  " + base_name(p.cd) + x[p.x32];
	// @ starts a format in Fl_Browser
	std::string r;
	for (char ch : s)
	{
		if (ch == '@')
			r += '@';
		r += ch;
	}
	return r;
}

struct Dialog
{
	Fl_Double_Window *win;
	Fl_Round_Button *c_none, *c_rom, *c_ram;
	Fl_Input *rom, *cd;
	Fl_Button *rom_pick;
	Fl_Choice *x32;
	Fl_Hold_Browser *list;
	Fl_Box *mode;
	Fl_Return_Button *ok;
	std::vector<Pair> pairs;
	bool done = false, go = false;

	Pair current(void)
	{
		Pair p;
		p.cart = c_rom->value() ? CART_ROM : c_ram->value() ? CART_RAM : CART_NONE;
		p.x32 = x32->value() < 0 ? X32_AUTO : x32->value();
		p.rom = rom->value();
		p.cd = cd->value();
		return p;
	}
	void show(const Pair &p)
	{
		c_none->value(p.cart == CART_NONE);
		c_rom->value(p.cart == CART_ROM);
		c_ram->value(p.cart == CART_RAM);
		rom->value(p.rom.c_str());
		cd->value(p.cd.c_str());
		x32->value(p.x32);
		update();
	}
	void update(void)
	{
		Pair p = current();
		if (p.cart == CART_ROM)
		{
			rom->activate();
			rom_pick->activate();
		}
		else
		{
			rom->deactivate();
			rom_pick->deactivate();
		}
		Mode m = decide(p);
		mode->copy_label(m.text.c_str());
		if (m.ok)
			ok->activate();
		else
			ok->deactivate();
		win->redraw();
	}
};

Dialog *dlg;

void cb_changed(Fl_Widget *, void *) { dlg->update(); }

void pick(Fl_Input *in, const char *title, const char *filter)
{
	Fl_Native_File_Chooser fc;
	fc.title(title);
	fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
	fc.filter(tr_filter(filter).c_str());
	std::string cur = in->value();
	std::string dir = cur.empty() ? std::string(Rom_Dir) : cur.substr(0, cur.find_last_of("/\\") + 1);
	Gui_Chooser_Start(fc, dir.c_str(), NULL);
	if (fc.show() != 0)
		return;
	in->value(fc.filename());
	dlg->update();
}

void cb_pick_rom(Fl_Widget *, void *)
{
	pick(dlg->rom, tr("Choose a ROM"), "Genesis / 32X\t*.{bin,smd,gen,md,32x,zip,7z}\nAll files\t*");
	dlg->c_rom->setonly();
	dlg->update();
}
void cb_pick_cd(Fl_Widget *, void *) { pick(dlg->cd, tr("Choose a CD image"), "Sega CD (cue, chd)\t*.{cue,chd}\nAll files\t*"); }

void cb_list(Fl_Widget *, void *)
{
	int i = dlg->list->value() - 1;
	if (i < 0 || i >= (int) dlg->pairs.size())
		return;
	dlg->show(dlg->pairs[i]);
	if (Fl::event_clicks() && dlg->ok->active())
	{
		dlg->go = dlg->done = true;
		dlg->win->hide();
	}
}

void cb_ok(Fl_Widget *, void *)
{
	dlg->go = dlg->done = true;
	dlg->win->hide();
}

void cb_cancel(Fl_Widget *, void *)
{
	dlg->done = true;
	dlg->win->hide();
}

} // namespace

void Gui_Open_Rom_CD(void)
{
	if (Netplay_Active())
		return;
	Dialog d;
	dlg = &d;
	d.pairs = load_pairs();
	const int W = 640, M = 10, LW = 110;
	int y = M;
	d.win = new Fl_Double_Window(W, 420, tr("Open ROM + CD"));
	d.win->set_modal();
	Fl_Box *l1 = new Fl_Box(M, y, LW, 25, tr("Cartridge:"));
	l1->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT);
	d.c_none = new Fl_Round_Button(M + LW, y, 110, 25, tr("none"));
	d.c_rom = new Fl_Round_Button(M + LW + 110, y, 80, 25, tr("ROM"));
	d.c_ram = new Fl_Round_Button(M + LW + 190, y, 230, 25, tr("RAM cartridge 32X (4 MB)"));
	for (Fl_Round_Button *b : { d.c_none, d.c_rom, d.c_ram })
	{
		b->type(FL_RADIO_BUTTON);
		b->callback(cb_changed);
	}
	y += 30;
	d.rom = new Fl_Input(M + LW, y, W - 2 * M - LW - 35, 25, tr("ROM:"));
	d.rom->when(FL_WHEN_CHANGED);
	d.rom->callback(cb_changed);
	d.rom_pick = new Fl_Button(W - M - 30, y, 30, 25, "...");
	d.rom_pick->callback(cb_pick_rom);
	y += 30;
	d.cd = new Fl_Input(M + LW, y, W - 2 * M - LW - 35, 25, tr("CD image:"));
	d.cd->when(FL_WHEN_CHANGED);
	d.cd->callback(cb_changed);
	Fl_Button *cd_pick = new Fl_Button(W - M - 30, y, 30, 25, "...");
	cd_pick->callback(cb_pick_cd);
	y += 30;
	d.x32 = new Fl_Choice(M + LW, y, 120, 25, "32X:");
	d.x32->add(tr("Auto"));
	d.x32->add(tr("Yes"));
	d.x32->add(tr("No"));
	d.x32->callback(cb_changed);
	y += 35;
	Fl_Box *l2 = new Fl_Box(M, y, W - 2 * M, 20, tr("Last pairs (a double click opens):"));
	l2->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT);
	y += 22;
	d.list = new Fl_Hold_Browser(M, y, W - 2 * M, 170);
	for (const Pair &p : d.pairs)
		d.list->add(pair_label(p).c_str());
	d.list->callback(cb_list);
	y += 178;
	d.mode = new Fl_Box(M, y, W - 2 * M, 25);
	d.mode->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT | FL_ALIGN_CLIP);
	d.mode->labelfont(FL_BOLD);
	y += 30;
	d.ok = new Fl_Return_Button(W - M - 210, y, 100, 28, tr("Open"));
	d.ok->callback(cb_ok);
	Fl_Button *cancel = new Fl_Button(W - M - 100, y, 100, 28, tr("Cancel"));
	cancel->callback(cb_cancel);
	d.win->end();
	d.win->size(W, y + 28 + M);
	d.win->callback(cb_cancel);
	d.show(d.pairs.empty() ? Pair() : d.pairs[0]);
	if (!d.pairs.empty())
		d.list->select(1);
	d.win->show();
	while (!d.done && d.win->shown())
		Fl::wait();
	Pair p = d.current();
	Mode m = decide(p);
	delete d.win;
	dlg = NULL;
	if (!d.go || !m.ok)
		return;
	// the pair first in the history
	std::vector<Pair> v;
	v.push_back(p);
	for (const Pair &q : d.pairs)
		if (q.cart != p.cart || q.x32 != p.x32 || q.rom != p.rom || q.cd != p.cd)
			if (v.size() < MAX_PAIRS)
				v.push_back(q);
	save_pairs(v);
	if (m.sega_cd_only)
	{
		Gui_Open_Rom(p.cd.c_str());	// the Sega CD as Open ROM
		return;
	}
	int r = Gui_Rom_Opened(Open_Rom_CD(p.rom.c_str(), p.cd.c_str()), false);
	if (r < 0)
		Gui_Info(tr("The ROM + CD could not be opened"), 4000, true);
}
