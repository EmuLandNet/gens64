// gens64: Help > About of gens-fltk (as AboutProc / ABOUTDIAL of Gens.exe: the logo, the name and the
// systems, the authors in a box that scrolls) and the icon of the windows (IDI_SONIC, the window class icon
// of Gens.exe): the pictures are in fltk_images.h (tools/fltk/embed_images.py).
#include <string.h>
#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Help_View.H>
#include <FL/Fl_PNG_Image.H>
#include <FL/fl_draw.H>
#include <FL/fl_utf8.h>
#include <FL/filename.H>

#include "fltk_gui.h"
#include "gens.h"
#include "fltk_images.h"

static const char *FORUM_URL = "https://www.emu-land.net/forum/index.php?topic=93643";

#ifndef _WIN32
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <errno.h>
// 28.12: the sound's icon in the desktop's volume mixer (KDE plasma-pa, GNOME): PulseAudio / PipeWire take an icon
// NAME of the icon theme from SDL (SDL_HINT_AUDIO_DEVICE_APP_ICON_NAME, else "applications-games", a playing
// card). The windows' icon put once in $XDG_DATA_HOME/icons/hicolor as "gens64" (silently; again when it differs)
static bool icon_file(const char *base, const char *size, const unsigned char *png, size_t n)
{
	char path[2048];
	snprintf(path, sizeof(path), "%s/icons/hicolor/%s/apps/gens64.png", base, size);
	FILE *f = fopen(path, "rb");
	if (f)
	{
		static unsigned char buf[65536];
		size_t got = n <= sizeof(buf) ? fread(buf, 1, n + 1 <= sizeof(buf) ? n + 1 : n, f) : 0;
		fclose(f);
		if (got == n && !memcmp(buf, png, n))
			return true;
	}
	// the folders, one by one (mkdir -p)
	for (char *p = path + strlen(base) + 1; *p; p++)
		if (*p == '/')
		{
			*p = 0;
			if (mkdir(path, 0755) && errno != EEXIST)
				return false;
			*p = '/';
		}
	f = fopen(path, "wb");
	if (!f)
		return false;
	bool ok = fwrite(png, 1, n, f) == n;
	return (fclose(f) == 0) && ok;
}
static bool desktop_icon(void)
{
	char base[1536];
	const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
	if (x && *x == '/')
		snprintf(base, sizeof(base), "%s", x);
	else if (h && *h)
		snprintf(base, sizeof(base), "%s/.local/share", h);
	else
		return false;
	return icon_file(base, "32x32", icon_sonic_32, sizeof(icon_sonic_32)) &
		icon_file(base, "16x16", icon_sonic_16, sizeof(icon_sonic_16));
}
#endif

bool Gui_Desktop_Icon = false;	// the theme has "gens64" (fltk_sound.cpp gives it to SDL)

// the icon of all windows (the taskbar, the title bars): before the first window is shown
void Gui_Set_Icons(void)
{
#ifndef _WIN32
	Gui_Desktop_Icon = desktop_icon();
#endif
	static Fl_PNG_Image i32(NULL, icon_sonic_32, sizeof(icon_sonic_32));
	static Fl_PNG_Image i16(NULL, icon_sonic_16, sizeof(icon_sonic_16));
	const Fl_RGB_Image *icons[2] = { &i32, &i16 };
	Fl_Window::default_icons(icons, 2);
}

static const char *credits =
	"<center>"
#ifdef GENS64_REV
	GENS_NAME ", build " GENS64_REV "<br>"
	"2026 by Iron (emu-land.net) with Claude (Anthropic)<br>"
	"FLTK interface<p>"
#endif
	"Original version (c) 1999/2002 by St\xc3\xa9phane Dallongeville<br>"
	"and the Gens development team<p>"
	"Based on Gens Re-Recording v11c (svn341)<br>"
	"by Jyzero, Nitsuja, Upthorn,<br>"
	"with adelikat, gocha, feos<br>"
	"and the TASVideos community<p>"
	"Includes features of Gens r57shell mod<br>"
	"(c) 2011-2014 r57shell:<br>"
	"68000 and Z80 debuggers, RAM Dump,<br>"
	"VDP RAM and VDP Sprites viewers,<br>"
	"32X layers, Sprites Boxing, Lua additions<p>"
	"From Genesis Plus GX by Eke-Eke:<br>"
	"YX5200 MP3 player, CFI flash save,<br>"
	"ROM mappers over 6 MB (Sega, Mega Everdrive),<br>"
	"T-5740 board (mapper and SPI EEPROM),<br>"
	"Super Fighter Team boards SF-001/002/004,<br>"
	"Sega CD WAV and CHD images,<br>"
	"SVP: SSP1601 DSP interpreter<br>"
	"(c) 2008 Grazvydas \"notaz\" Ignotas<p>"
	"Paprium: the cartridge's chip and FPGA modelled after<br>"
	"the Paprium cores for MiSTer and Analogue Pocket<br>"
	"(c) 2026 Marsupial Solutions LLC (GPL-3)<p>"
	"Low-pass filters: the Genesis core of MiSTer<br>"
	"(c) 2019 Gregory Hogan (MIT)<p>"
	"Video recording: the ZMBV format of DOSBox;<br>"
	"MP4 and MKV through ffmpeg (a separate program)<p>"
	"Netplay: the netplay protocol of Mednafen;<br>"
	"Mednafen-Server 0.5.2 (c) Mednafen Team (GPL 2) built in;<br>"
	"miniupnpc and libnatpmp (c) Thomas Bernard (BSD)<p>"
	"<b>Libraries</b><br>"
	"libchdr (c) Romain Tisserand (BSD), zstd (c) Meta (BSD),<br>"
	"LZMA SDK by Igor Pavlov (public domain),<br>"
	"zlib (c) Jean-loup Gailly and Mark Adler (zlib licence),<br>"
	"dr_flac by David Reid (public domain),<br>"
	"minimp3 by lieff (public domain),<br>"
	"Lua 5.1 (c) PUC-Rio (MIT)<p>"
	"Interface: FLTK 1.4 (c) Bill Spitzak and others<br>"
	"(LGPL 2 with the FLTK exceptions);<br>"
	"the boxes of the dark theme are FLTK's Gleam, GTK+,<br>"
	"Plastic and Oxy schemes (Oxy (c) 2011 Dmitrij K. \"kdiman\",<br>"
	"Gleam (c) Michael Sweet, Colin Jones)<p>"
	"Sound and joypads: SDL 3 (zlib licence)<p>"
	"Shaders: librashader (c) Ronny Chan (MPL 2.0),<br>"
	"loaded at run time, and the slang shaders of libretro<br>"
	"(their authors, their licences)<p>"
	"<b>Licence</b><br>"
	"Gens and Gens64 are free software under the<br>"
	"GNU General Public License, version 2 (COPYING)"
	"</center>";

static void cb_link(Fl_Widget *, void *)
{
	char err[256];
	fl_open_uri(FORUM_URL, err, sizeof(err));
}

void Gui_About(void)
{
	static Fl_PNG_Image logo(NULL, logo_gens, sizeof(logo_gens));
	Fl_Double_Window win(500, 400, "About Gens");
	// the logo (Gens.exe: IDB_LOGO_SM with a border)
	Fl_Box *pic = new Fl_Box(10, 10, 132, 100);
	pic->box(FL_DOWN_FRAME);
	pic->image(&logo);
	// the name, the forum, the systems
	Fl_Box *name = new Fl_Box(150, 12, 340, 20, GENS_NAME);
	name->labelfont(FL_HELVETICA_BOLD);
	// "by Iron, emu-land.net": the site is the link to the forum topic of Gens64
	const char *by = "by Iron, ", *site = "emu-land.net";
	fl_font(FL_HELVETICA, 12);
	int bw = (int) fl_width(by) + 1, sw = (int) fl_width(site) + 2;
	int bx = 150 + (340 - bw - sw) / 2;
	// FLTK keeps 3 pixels from the edge for a label inside: the two widgets overlap by that much each
	Fl_Box *author = new Fl_Box(bx - 3, 34, bw + 6, 20, by);
	author->labelsize(12);
	author->align(FL_ALIGN_RIGHT | FL_ALIGN_INSIDE);
	Fl_Button *link = new Fl_Button(bx + bw - 3, 34, sw + 6, 20, site);
	link->box(FL_NO_BOX);
	link->labelsize(12);
	link->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	link->visible_focus(0);
	link->labelcolor(fl_rgb_color(0x30, 0x80, 0xFF));
	link->labelfont(FL_HELVETICA);
	link->tooltip(FORUM_URL);
	link->callback(cb_link);
	Fl_Box *systems = new Fl_Box(150, 58, 340, 50, "Sega Genesis / Mega Drive,\nSega CD / Mega CD,\nSega 32X emulator");
	systems->align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE);
	(void) systems;
	// the authors and licences: the box scrolls (the window stays small)
	Fl_Help_View *text = new Fl_Help_View(10, 118, 480, 236);
	text->textfont(FL_HELVETICA);
	text->textsize(13);
	text->value(credits);
	Fl_Return_Button *ok = new Fl_Return_Button(205, 362, 90, 28, "OK");
	ok->callback([](Fl_Widget *w, void *) { w->window()->hide(); });
	win.end();
	win.set_modal();
	win.show();
	// the cursor is a hand over the link
	bool hand = false;
	while (win.shown())
	{
		Fl::wait();
		bool over = Fl::belowmouse() == link;
		if (over != hand)
		{
			win.cursor(over ? FL_CURSOR_HAND : FL_CURSOR_DEFAULT);
			hand = over;
		}
	}
}
