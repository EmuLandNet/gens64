// gens64: File > Load ROM + CD (25.12: was Open ROM + CD; 24.12, docs/cd-modes.md): a cartridge (or none, or the 32X RAM cartridge)
// with a Sega CD image, and the 32X (Auto / Yes / No). The mode follows:
//   - a Mega Drive ROM + CD: mode 1 (the cartridge boots, the Sega CD at 400000) — Pier Solar's
//     Enhanced Soundtrack;
//   - a 32X ROM + CD: CD32X from the cartridge (Doom CD32X, KOBO) — not yet;
//   - the RAM cartridge + CD: CD32X from the disc, the 32X program loaded into the cartridge (OpenLara)
//     — not yet;
//   - no cartridge: the Sega CD, with the 32X if the disc has "SEGA 32X" at 0x100 of its header (Night
//     Trap 32X...; Auto) or as chosen.
// "No" 32X with a 32X ROM: its 68000 part on a Mega Drive with the Sega CD (mode 1). Images: .cue (a data file
// and audio tracks: BINARY, MP3, WAV, Ogg Vorbis, FLAC; 25.12: audio tracks only, the music of the Mode 1
// hacks) or .chd. The pairs opened go into File > History (fltk_history.cpp).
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
#include "core_host.h"
#include "host_archives.h"
#include "cd_file.h"	// CUE_Is_MegaSD

namespace {

enum Cart { CART_NONE, CART_ROM, CART_RAM };
enum X32 { X32_AUTO, X32_YES, X32_NO };
enum Addon { ADDON_AUTO, ADDON_SEGACD, ADDON_MEGASD };	// 25.12 (CD_Addon)

struct Pair
{
	int cart = CART_ROM, x32 = X32_AUTO, addon = ADDON_AUTO;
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
	bool ok = false, sega_cd_only = false, x32 = false, ram = false, x32_by_disc = false, megasd = false;
};

Mode decide(const Pair &p)
{
	Mode m;
	if (p.cd.empty())
	{
		m.text = tr("Choose a CD image");
		return m;
	}
	// 25.12: a disc without the Sega CD header (Doom CD32X Fusion: a plain ISO read by the cartridge) or one
	// not recognised does not stop Open: the mode goes by the cartridge (and the 32X choice)
	std::string disc;
	bool disc_known = disc_header(p.cd, disc);
	if (!disc_known)
		disc.clear();
	bool rom32 = p.cart == CART_ROM && !p.rom.empty() && is_32x_rom(p.rom);
	bool auto32 = p.cart == CART_RAM || rom32 || (p.cart == CART_NONE && disc.compare(0, 8, "SEGA 32X") == 0);
	m.x32 = p.x32 == X32_AUTO ? auto32 : p.x32 == X32_YES;
	if (p.cart == CART_ROM && p.rom.empty())
	{
		m.text = tr("Choose a ROM");
		return m;
	}
	// 25.12: the MegaSD's CD audio (a Mega Drive cartridge; Auto: a .cue with "REM LOOP" / "REM NOLOOP", as GPGX)
	bool msd = p.addon == ADDON_MEGASD || (p.addon == ADDON_AUTO && lower_ext(p.cd) == "cue" &&
		p.cd.find('|') == std::string::npos && CUE_Is_MegaSD(p.cd.c_str()));
	if (msd && (p.cart != CART_ROM || m.x32))
	{
		if (p.addon == ADDON_MEGASD)
		{
			m.text = tr("The MegaSD works with a Mega Drive cartridge only");
			return m;
		}
		msd = false;
	}
	if (msd)
	{
		m.text = tr("Mega Drive + MegaSD (CD audio)");
		m.ok = m.megasd = true;
	}
	else if (p.cart == CART_ROM && !m.x32)
	{
		m.text = rom32 ? tr("Mega Drive + Sega CD (a 32X ROM without the 32X)") : tr("Mega Drive + Sega CD");
		m.ok = true;
	}
	else if (p.cart == CART_RAM)
	{
		m.text = m.x32 ? tr("Sega CD + 32X + RAM cartridge") : tr("The RAM cartridge works only with the 32X");	// 25.12
		m.ok = m.sega_cd_only = m.x32;
		m.ram = m.x32;
	}
	else if (p.cart == CART_ROM && rom32)
	{
		m.text = tr("Sega CD + 32X, from the cartridge");	// 24.12
		m.ok = true;
	}
	else if (p.cart == CART_ROM)
		m.text = tr("A Mega Drive cartridge through the 32X with the Sega CD: not supported yet");
	else
	{
		m.text = m.x32 ? tr("Sega CD + 32X") : tr("Sega CD");	// 24.12: from the disc (CD32X_Force)
		m.ok = m.sega_cd_only = true;
		// 25.12: a disc not read here (in an archive): Auto leaves the 32X to the loading (the disc's header)
		if (p.x32 == X32_AUTO && !disc_known)
		{
			m.x32_by_disc = true;
			m.text = tr("Sega CD (with the 32X if the disc is a 32X one)");
		}
	}
	return m;
}

struct Dialog
{
	Fl_Double_Window *win;
	Fl_Round_Button *c_none, *c_rom, *c_ram;
	Fl_Input *rom, *cd;
	Fl_Button *rom_pick;
	Fl_Choice *x32, *addon;
	Fl_Box *mode;
	Fl_Return_Button *ok;
	bool done = false, go = false;

	Pair current(void)
	{
		Pair p;
		p.cart = c_rom->value() ? CART_ROM : c_ram->value() ? CART_RAM : CART_NONE;
		p.x32 = x32->value() < 0 ? X32_AUTO : x32->value();
		p.addon = addon->value() < 0 ? ADDON_AUTO : addon->value();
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
		addon->value(p.addon);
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

// 25.12: the field changed last (typed or picked) in this dialog: the choosers open in its folder (the
// ROM and its disc lie together); the ROM field counts only while the cartridge is a ROM
static int touch_seq, touched_rom, touched_cd;

// the file on disk of a name ("archive.zip|disc.cue": the archive)
static std::string disk_file(const std::string &path)
{
	return path.substr(0, path.find('|'));
}

static std::string folder_of(const std::string &p)
{
	std::string path = disk_file(p);
	size_t s = path.find_last_of("/\\");
	return s == std::string::npos ? std::string() : path.substr(0, s + 1);
}

static bool file_exists(const std::string &path)
{
	FILE *f = fl_fopen(path.c_str(), "rb");
	if (f)
		fclose(f);
	return f != NULL;
}

// in the neighbour's folder: a file of the same name with one of exts (selected in the chooser)
static std::string same_name(const std::string &neighbour, const char *const *exts)
{
	std::string base = disk_file(neighbour);
	size_t dot = base.find_last_of('.'), sl = base.find_last_of("/\\");
	if (dot != std::string::npos && (sl == std::string::npos || dot > sl))
		base.erase(dot);
	for (int i = 0; exts[i]; i++)
	{
		std::string lo = base + "." + exts[i], up = lo;
		for (size_t k = base.size(); k < up.size(); k++)
			up[k] = (char) toupper((unsigned char) up[k]);
		if (file_exists(lo))
			return lo;
		if (file_exists(up))
			return up;
	}
	return "";
}

// 25.12: an archive chosen: its file (a question if there are several, the types of the other field skipped)
bool pick(Fl_Input *in, int own_touched, const std::string &other, int other_touched, const char *const *exts,
	const char **skip, int nskip, const char *title, const char *filter)
{
	Fl_Native_File_Chooser fc;
	fc.title(title);
	fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
	fc.filter(tr_filter(filter).c_str());
	std::string cur = in->value(), dir, preset;
	bool use_other = !other.empty() && (other_touched > own_touched || cur.empty());
	if (use_other)
	{
		dir = folder_of(other);
		preset = same_name(other, exts);
	}
	else if (!cur.empty())
	{
		dir = folder_of(cur);
		preset = disk_file(cur);
	}
	else
		dir = Rom_Dir;
	Gui_Chooser_Start(fc, dir.c_str(), preset.empty() ? NULL : preset.c_str());
	if (fc.show() != 0)
		return false;
	std::string chosen = fc.filename();
	if (Core_File_Is_Archive(chosen.c_str()))
	{
		char logical[1024];
		int r = Host_Archive_Member(chosen.c_str(), logical, sizeof(logical), skip, nskip);
		if (r < 0)
			return false;	// cancelled, or not readable (said)
		if (r > 0)
			chosen = logical;
	}
	in->value(chosen.c_str());
	dlg->update();
	return true;
}

// the files of an archive not offered: in the ROM field the discs and their tracks, in the image field the ROMs
// (both: the other files of a game pack)
static const char *rom_skip[] = { "cue", "iso", "chd", "mp3", "wav", "ogg", "flac", "txt", "nfo", "htm", "html", "jpg",
	"jpeg", "png", "bmp", "gif", "lnk", "exe", "bat", "gmv", "gm2", "lua", "luasav", "sav", "srm", "brm", "cfg", "wch",
	"m3u", "gs*" };
static const char *cd_skip[] = { "gen", "smd", "md", "32x", "mp3", "wav", "ogg", "flac", "txt", "nfo", "htm", "html",
	"jpg", "jpeg", "png", "bmp", "gif", "lnk", "exe", "bat", "gmv", "gm2", "lua", "luasav", "sav", "srm", "brm", "cfg",
	"wch", "m3u", "gs*" };

static const char *const rom_exts[] = { "32x", "bin", "gen", "md", "smd", "zip", "7z", NULL };
static const char *const cd_exts[] = { "cue", "chd", NULL };

void cb_pick_rom(Fl_Widget *, void *)
{
	if (!pick(dlg->rom, touched_rom, dlg->cd->value(), touched_cd, rom_exts, rom_skip, sizeof(rom_skip) / sizeof(*rom_skip), tr("Choose a ROM"),
		"Genesis / 32X\t*.{bin,smd,gen,md,32x,zip,7z}\nAll files\t*"))
		return;
	touched_rom = ++touch_seq;
	dlg->c_rom->setonly();
	dlg->update();
}
void cb_pick_cd(Fl_Widget *, void *)
{
	std::string rom = dlg->c_rom->value() ? dlg->rom->value() : "";	// RAM cartridge / none: the ROM field is off
	if (pick(dlg->cd, touched_cd, rom, touched_rom, cd_exts, cd_skip, sizeof(cd_skip) / sizeof(*cd_skip), tr("Choose a CD image"),
		"Sega CD\t*.{cue,chd,iso,zip,7z}\nAll files\t*"))
		touched_cd = ++touch_seq;
}
void cb_rom_typed(Fl_Widget *, void *) { touched_rom = ++touch_seq; dlg->update(); }
void cb_cd_typed(Fl_Widget *, void *) { touched_cd = ++touch_seq; dlg->update(); }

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

// fltk_host.cpp: the disc of File > Open/Close CD Tray (the same files skipped)
const char **Gui_CD_Skip(int *n)
{
	*n = (int) (sizeof(cd_skip) / sizeof(*cd_skip));
	return cd_skip;
}

void Gui_Open_Rom_CD(const char *drop_rom, const char *drop_cd)
{
	if (Netplay_Active())
		return;
	Dialog d;
	dlg = &d;
	touch_seq = touched_rom = touched_cd = 0;
	Pair last;	// the latest pair of the history
	for (int i = 0; i < History_Count(); i++)
		if (History_Get(i).kind == 'P')
		{
			const History_Entry &e = History_Get(i);
			last.cart = e.cart;
			last.x32 = e.x32;
			last.addon = e.addon;
			last.rom = e.path;
			last.cd = e.cd;
			break;
		}
	if (drop_rom && drop_cd)
	{
		// 28.12: a ROM and a disc image dropped together: they fill the window, the rest is Auto
		last = Pair();
		last.rom = drop_rom;
		last.cd = drop_cd;
	}
	const int W = 640, M = 10, LW = 110;
	int y = M;
	d.win = new Fl_Double_Window(W, 220, tr("Load ROM + CD"));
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
	d.rom->callback(cb_rom_typed);
	d.rom_pick = new Fl_Button(W - M - 30, y, 30, 25, "...");
	d.rom_pick->callback(cb_pick_rom);
	y += 30;
	d.cd = new Fl_Input(M + LW, y, W - 2 * M - LW - 35, 25, tr("CD image:"));
	d.cd->when(FL_WHEN_CHANGED);
	d.cd->callback(cb_cd_typed);
	Fl_Button *cd_pick = new Fl_Button(W - M - 30, y, 30, 25, "...");
	cd_pick->callback(cb_pick_cd);
	y += 30;
	d.x32 = new Fl_Choice(M + LW, y, 120, 25, "32X:");
	d.x32->add(tr("Auto"));
	d.x32->add(tr("Yes"));
	d.x32->add(tr("No"));
	d.x32->callback(cb_changed);
	d.addon = new Fl_Choice(M + LW + 120 + 120, y, 130, 25, tr("Add-on:"));	// 25.12: the CD add-on of a cartridge
	d.addon->add(tr("Auto"));
	d.addon->add("Sega CD");
	d.addon->add("MegaSD");
	d.addon->callback(cb_changed);
	d.addon->tooltip(tr("Auto: MegaSD if the .cue has its commands (REM LOOP / REM NOLOOP), else the Sega CD"));
	y += 35;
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
	d.show(last);
	d.win->show();
	while (!d.done && d.win->shown())
		Fl::wait();
	Pair p = d.current();
	Mode m = decide(p);
	delete d.win;
	dlg = NULL;
	if (!d.go || !m.ok)
		return;
	if (m.sega_cd_only)
	{
		CD32X_Force = m.x32_by_disc ? -1 : m.x32 ? 1 : 0;	// the 32X as chosen (Init_SegaCD_Or_CD32X); -1: by the disc
		CD32X_Force_Ram = m.ram ? 1 : 0;	// the 32X RAM cartridge (25.12)
		Gui_Open_Rom(p.cd.c_str());	// the Sega CD as Open ROM
		CD32X_Force = -1;
		CD32X_Force_Ram = 0;
		return;
	}
	Gui_Open_Rom_CD_Pair(p.rom.c_str(), p.cd.c_str(), p.cart, p.x32, p.addon);
}

// the dialog's Open, a pair of File > History: mode 1, with the 32X if the ROM is a 32X one (24.12)
void Gui_Open_Rom_CD_Pair(const char *rom, const char *cd, int cart, int x32, int addon)
{
	if (Netplay_Active())
		return;
	for (const char *f : { rom, cd })
	{
		std::string n = f;
		n = n.substr(0, n.find('|'));
		if (n.empty() || fl_access(n.c_str(), 0) != 0)
		{
			Gui_Info(tr_fmt("File not found: %s", f).c_str(), 5000, true);
			if (History_Remove(f))
				Gui_Update_Menu();
			return;
		}
	}
	// the MegaSD needs no BIOS (25.12)
	bool msd = addon == ADDON_MEGASD || (addon == ADDON_AUTO && lower_ext(cd) == "cue" &&
		strchr(cd, '|') == NULL && CUE_Is_MegaSD(cd));
	if (!msd && !Gui_Segacd_Bios_Ok())
		return;
	std::string r = rom, c = cd;	// the names may be the history's, which opening reorders
	if (cart == CART_RAM)
	{
		// 25.12: the disc boots, with the 32X and its RAM cartridge (CD32X_Force_Ram)
		CD32X_Force = 1;
		CD32X_Force_Ram = 1;
		Gui_Open_Rom(c.c_str());
		CD32X_Force = -1;
		CD32X_Force_Ram = 0;
		return;
	}
	History_Pair_Options(cart, x32, addon);
	CD_Addon = addon;
	int r_open = Open_Rom_CD(r.c_str(), c.c_str(), x32 == X32_YES ? 1 : x32 == X32_NO ? 0 : -1);
	CD_Addon = ADDON_AUTO;
	if (Gui_Rom_Opened(r_open, false) < 0)
		Gui_Info(tr("The ROM + CD could not be opened"), 4000, true);
}
