// gens64: the Graphics menu of gens-fltk (stage 4), as in Gens.exe (G_main.cpp) where it applies: Full
// Screen, VSync, Integer Scaling, Proper Aspect Ratio, Color Adjust (the palettes of the core:
// Recalculate_Palettes), Sprite Limit, Frame Skip, Latency Compensation, screenshots (PNG to the Screen
// Shot path, or the clipboard) and the Debug / Ripping submenu (the layers, Sprites Boxing, Lock Palette,
// Pink Background). Not here: Render (the slang shaders replace the filters), DirectDraw Output.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Value_Slider.H>
#include <FL/Fl_Int_Input.H>
#include <FL/Fl_Copy_Surface.H>
#include <FL/Fl_PNG_Image.H>
#include <FL/fl_draw.H>

#include "fltk_gui.h"
#include "gens.h"
#include "core_state.h"
#include "core_host.h"
#include "core_config.h"
#include "vdp_rend.h"
#include "vdp_io.h"
#include "Rom.h"
#include "movie.h"

extern char ScrShot_Dir[1024];	// fltk_options.cpp
int Never_Skip_Frame = 1;	// [Graphics] Never Skip Frame (auto frame skip draws every frame anyway)

static void message_on(const char *what, bool on)
{
	char text[128];
	snprintf(text, sizeof(text), on ? tr("%s enabled") : tr("%s disabled"), tr(what));
	Core_Info(text);
}

// ---------------------------------------------------------------------------------------------------
// the switches of the menu

void Gui_Graphics_Command(int command)
{
	switch (command)
	{
	case GUI_FULL_SCREEN: Gui_Toggle_Full_Screen(); return;
	case GUI_VSYNC: W_VSync = !W_VSync; message_on(tr("VSync"), W_VSync); break;
	case GUI_INTEGER_SCALE: Integer_Scale = !Integer_Scale; message_on(tr("Integer scaling"), Integer_Scale); break;
	case GUI_ASPECT_FIRST + VIDEO_ASPECT_SQUARE: case GUI_ASPECT_FIRST + VIDEO_ASPECT_TV:
	case GUI_ASPECT_FIRST + VIDEO_ASPECT_4_3: case GUI_ASPECT_FIRST + VIDEO_ASPECT_STRETCH:
	case GUI_ASPECT_FIRST + VIDEO_ASPECT_LOWRES:
	{
		// 28.12: Graphics > Aspect Ratio
		static const char *names[5] = { "Square pixels", "As on a TV", "4:3", "Stretched to the window",
			"Square pixels, low-res stretched" };
		Video_Aspect = command - GUI_ASPECT_FIRST;
		Gui_Info(tr_fmt("Aspect ratio: %s", tr(names[Video_Aspect])).c_str(), 2000, true);
		break;
	}
	case GUI_BORDERS_FIRST: case GUI_BORDERS_FIRST + 1: case GUI_BORDERS_FIRST + 2: case GUI_BORDERS_FIRST + 3:
	{
		// 28.12: Graphics > Borders (as Genesis Plus GX: bit 0 top and bottom, bit 1 left and right)
		static const char *names[4] = { "Borders off", "Borders: top and bottom", "Borders: left and right", "Borders: all" };
		Video_Borders = command - GUI_BORDERS_FIRST;
		Gui_Info(tr(names[Video_Borders]), 2000, true);
		break;
	}
	case GUI_TV_CROP: Gui_TV_Crop(); return;
	case GUI_HARD_GPU_SYNC:	// 28.12
		Hard_GPU_Sync = !Hard_GPU_Sync;
		message_on("Hard GPU sync", Hard_GPU_Sync);
		break;
	case GUI_BORDERS_BLACK:	// 28.12
		Video_Borders_Black = !Video_Borders_Black;
		message_on("Black borders", Video_Borders_Black);
		break;
	case GUI_INTRO_NONE:	// 28.12: also in the context menu
	case GUI_INTRO_CLASSIC:
	case GUI_INTRO_TV:
		Intro_Style = command == GUI_INTRO_NONE ? INTRO_NONE : (command == GUI_INTRO_CLASSIC ? INTRO_CLASSIC : INTRO_TV);
		Video_Start_Intro();
		break;
	case GUI_INTRO_SHADERS:
		Intro_Shaders = !Intro_Shaders;
		break;
	case GUI_TV_FIRST + VIDEO_TV_AUTO: case GUI_TV_FIRST + VIDEO_TV_NTSC: case GUI_TV_FIRST + VIDEO_TV_PAL:
	{
		// 28.12: the TV of "as on a TV"; choosing it also chooses that mode
		static const char *tvs[3] = { "As on a TV (by the region)", "As on a TV (NTSC)", "As on a TV (PAL)" };
		Video_TV_Standard = command - GUI_TV_FIRST;
		Video_Aspect = VIDEO_ASPECT_TV;
		Gui_Info(tr_fmt("Aspect ratio: %s", tr(tvs[Video_TV_Standard])).c_str(), 2000, true);
		break;
	}
	case GUI_SPRITE_LIMIT: Sprite_Over = !Sprite_Over; message_on(tr("Sprite limit"), Sprite_Over); break;
	case GUI_FAST_BLUR: Fast_Blur = !Fast_Blur; message_on(tr("Fast blur"), Fast_Blur); break;
	case GUI_SHOW_FPS: Show_FPS = !Show_FPS; break;
	case GUI_FRAMESKIP_AUTO: Frame_Skip = -1; Core_Info("Frame skip set to Auto"); Tas_Seek_Cancel(); break;
	case GUI_FRAMESKIP_DEC:
	case GUI_FRAMESKIP_INC:
	{
		int f = Frame_Skip;
		if (command == GUI_FRAMESKIP_INC)
			f = f < 0 ? 1 : (f < 8 ? f + 1 : 8);
		else
			f = f <= 0 ? -1 : f - 1;
		Frame_Skip = f;
		char text[64];
		if (f < 0)
			strcpy(text, tr("Frame skip set to Auto"));
		else
			snprintf(text, sizeof(text), tr("Frame skip set to %d"), f);
		Core_Info(text);
		Tas_Seek_Cancel();	// Set_Frame_Skip
		break;
	}
	case GUI_SCREENSHOT: Gui_Screenshot(false); return;
	case GUI_SCREENSHOT_CLIPBOARD: Gui_Screenshot(true); return;
	case GUI_SCREENSHOT_FILTERED: Gui_Screenshot(false, true); return;	// 28.12
	case GUI_SCREENSHOT_FILTERED_CLIPBOARD: Gui_Screenshot(true, true); return;
	case GUI_SHADERS: Gui_Shaders(); return;
	case GUI_SHADER_PREV: Gui_Shader_Step(-1); return;
	case GUI_SHADER_NEXT: Gui_Shader_Step(1); return;
	}
	Gui_Update_Menu();
	Gui_Redraw_Screen();
}

void Gui_Set_Frame_Skip(int f)
{
	Frame_Skip = f;
	Tas_Seek_Cancel();
	Gui_Update_Menu();
}

void Gui_Set_Latency(int n)
{
	VideoLatencyCompensation = n;
	char text[64];
	snprintf(text, sizeof(text), n == 1 ? tr("Latency compensation: %d frame") : tr("Latency compensation: %d frames"), n);
	Core_Info(text);
	Gui_Update_Menu();
}

// the frame of the main loop: draw it or skip its rendering (Frame_Skip: -1 auto, 0-8)
bool Gui_Frame_Render(bool behind)
{
	static int skipped = 0;
	if (Record_Active())	// Clean AVI of Gens.exe: no frame skip while recording
	{
		skipped = 0;
		return true;
	}
	if (Frame_Skip < 0)
	{
		if (!behind || Never_Skip_Frame)
		{
			skipped = 0;
			return true;
		}
		if (++skipped > 8)	// at least one frame of 9 drawn
		{
			skipped = 0;
			return true;
		}
		return false;
	}
	if (++skipped > Frame_Skip)
	{
		skipped = 0;
		return true;
	}
	return false;
}

// ---------------------------------------------------------------------------------------------------
// Debug / Ripping: switches of the renderer that change the picture only

struct Layer { char *flag; char normal; const char *name; };

static Layer layers[] = {
	{ &VScrollAl, 1, "Scroll A Low" }, { &VScrollAh, 1, "Scroll A High" }, { &Swap_Scroll_PriorityA, 0, "Scroll A Swap Priority" },
	{ &ScrollAOn, 1, "Scroll A" },
	{ &VScrollBl, 1, "Scroll B Low" }, { &VScrollBh, 1, "Scroll B High" }, { &Swap_Scroll_PriorityB, 0, "Scroll B Swap Priority" },
	{ &ScrollBOn, 1, "Scroll B" },
	{ &VSpritel, 1, "Sprites Low" }, { &VSpriteh, 1, "Sprites High" }, { &Swap_Sprite_Priority, 0, "Sprites Swap Priority" },
	{ &SpriteOn, 1, "Sprites" }, { &Sprite_Always_Top, 0, "Sprites Always On Top" },
	{ &_32X_Plane_Low_On, 1, "32X Plane Low" }, { &_32X_Plane_High_On, 1, "32X Plane High" },
	{ &Swap_32X_Plane_Priority, 0, "32X Swap Priority" }, { &_32X_Plane_On, 1, "32X Plane" },
	{ &PalLock, 0, "Lock Palette" },
};
static const int NUM_LAYERS = sizeof(layers) / sizeof(*layers);

int Gui_Layer_Count(void) { return NUM_LAYERS; }
bool Gui_Layer_Value(int i) { return *layers[i].flag != 0; }

void Gui_Layer_Toggle(int i)
{
	*layers[i].flag = !*layers[i].flag;
	message_on(layers[i].name, *layers[i].flag != 0);
	CRam_Flag = 1;	// Lock Palette off: the palette of the game again
	if (Game && Paused)
		Do_VDP_Refresh();	// the paused picture with the change
	Gui_Update_Menu();
	Gui_Redraw_Screen();
}

static void pink_bg(bool on)
{
	PinkBG = on;
	Recalculate_Palettes();
	CRam_Flag = 1;	// the palette of the renderer again (update_palette)
}

void Gui_Ripping_Command(int command)
{
	switch (command)
	{
	case GUI_PINK_BG:
		pink_bg(!PinkBG);
		message_on(tr("Pink background"), PinkBG);
		break;
	case GUI_SPRITE_BOXING:
		Sprite_Boxing = !Sprite_Boxing;
		message_on(tr("Sprites Boxing"), Sprite_Boxing != 0);
		break;
	case GUI_RIPPING_RESET:
		for (Layer &l : layers)
			*l.flag = l.normal;
		Sprite_Boxing = 0;
		pink_bg(false);
		CRam_Flag = 1;
		Core_Info("Layers reset");
		break;
	}
	if (Game && Paused)
		Do_VDP_Refresh();
	Gui_Update_Menu();
	Gui_Redraw_Screen();
}

// something of the submenu is not as normal: the menu marks it
bool Gui_Ripping_Changed(void)
{
	for (const Layer &l : layers)
		if ((*l.flag != 0) != (l.normal != 0))
			return true;
	return PinkBG || Sprite_Boxing;
}

// ---------------------------------------------------------------------------------------------------
// Color Adjust: the palettes of the core (Recalculate_Palettes), as the Color dialog of Gens.exe; the
// sliders change the picture at once, Cancel puts it back. Not modal, as the Volume window: the
// emulation goes on and the next frame has the new colours (a redraw while running would render lines
// out of the frame and can raise the sprite bits of VDP_Status: only when paused, as in Gens.exe)

struct Color_Dialog { Fl_Window *win; Fl_Value_Slider *contrast, *brightness; Fl_Check_Button *grey, *invert; int before[4]; };
static Color_Dialog color_dlg;

static void color_set(int contrast, int brightness, int grey, int invert)
{
	Contrast_Level = contrast;
	Brightness_Level = brightness;
	Greyscale = grey;
	Invert_Color = invert;
	Recalculate_Palettes();
	CRam_Flag = 1;
	if (Game && Paused)
		Do_VDP_Refresh();
	Gui_Redraw_Screen();
}

static void color_apply(Fl_Widget *, void *)
{
	Color_Dialog *d = &color_dlg;
	color_set((int) d->contrast->value(), (int) d->brightness->value(), d->grey->value(), d->invert->value());
}

static void color_defaults(Fl_Widget *, void *)
{
	Color_Dialog *d = &color_dlg;
	d->contrast->value(100);
	d->brightness->value(100);
	d->grey->value(0);
	d->invert->value(0);
	color_apply(NULL, NULL);
}

static void color_close(Fl_Widget *w, void *)
{
	Color_Dialog *d = &color_dlg;
	if (!(w && w->label() && !strcmp(w->label(), "OK")))
		color_set(d->before[0], d->before[1], d->before[2], d->before[3]);
	d->win->hide();
}

void Gui_Color_Adjust(void)
{
	Color_Dialog *d = &color_dlg;
	if (!d->win)
	{
		d->win = new Fl_Double_Window(380, 200, tr("Color Adjust"));
		d->contrast = new Fl_Value_Slider(100, 14, 266, 24, tr("Contrast"));
		d->brightness = new Fl_Value_Slider(100, 46, 266, 24, tr("Brightness"));
		for (Fl_Value_Slider *s : { d->contrast, d->brightness })
		{
			s->type(FL_HOR_NICE_SLIDER);
			s->bounds(0, 200);
			s->step(1);
			s->align(FL_ALIGN_LEFT);
			s->callback(color_apply);
		}
		d->grey = new Fl_Check_Button(100, 80, 120, 24, tr("Greyscale"));
		d->grey->callback(color_apply);
		d->invert = new Fl_Check_Button(230, 80, 120, 24, tr("Invert"));
		d->invert->callback(color_apply);
		d->grey->labelsize(12);	// the Russian texts fit
		d->invert->labelsize(12);
		Fl_Button *def = new Fl_Button(10, 160, 100, 28, tr("Default"));
		def->callback(color_defaults);
		def->labelsize(12);
		Fl_Return_Button *ok = new Fl_Return_Button(190, 160, 85, 28, "OK");
		ok->callback(color_close);
		Fl_Button *cancel = new Fl_Button(285, 160, 85, 28, tr("Cancel"));
		cancel->callback(color_close);
		d->win->callback(color_close);
		d->win->end();
	}
	if (!d->win->shown())
	{
		d->before[0] = Contrast_Level;
		d->before[1] = Brightness_Level;
		d->before[2] = Greyscale;
		d->before[3] = Invert_Color;
		d->contrast->value(Contrast_Level);
		d->brightness->value(Brightness_Level);
		d->grey->value(Greyscale ? 1 : 0);
		d->invert->value(Invert_Color ? 1 : 0);
	}
	d->win->show();
	Theme_Window_Shown(d->win);
}

// ---------------------------------------------------------------------------------------------------
// 28.12: Graphics > Borders > TV Crop...: what the TV's overscan hides, on each side of the frame with its border,
// NTSC and PAL apart (PAL has more border); seen at once, Cancel puts it back. "A typical TV": about 5% a side
// (the broadcast "action safe" area is 90%): NTSC 348x240 -> 17 and 12, PAL 348x288 -> 17 and 14

struct Crop_Dialog
{
	Fl_Double_Window *win = NULL;
	Fl_Check_Button *on;
	Fl_Value_Slider *s[4];
	int before[5];
};
static Crop_Dialog crop_dlg;

static void crop_apply(Fl_Widget *, void *)
{
	Crop_Dialog *d = &crop_dlg;
	Video_Crop = d->on->value() ? 1 : 0;
	Video_Crop_NTSC_H = (int) d->s[0]->value();
	Video_Crop_NTSC_V = (int) d->s[1]->value();
	Video_Crop_PAL_H = (int) d->s[2]->value();
	Video_Crop_PAL_V = (int) d->s[3]->value();
	Video_Redraw();
	Gui_Update_Menu();	// the sizes in Window Size
}

static void crop_values(const int v[4])
{
	for (int i = 0; i < 4; i++)
		crop_dlg.s[i]->value(v[i]);
	crop_dlg.on->value(1);
	crop_apply(NULL, NULL);
}

void Gui_TV_Crop(void)
{
	Crop_Dialog *d = &crop_dlg;
	if (!d->win)
	{
		d->win = new Fl_Double_Window(460, 250, tr("TV Crop"));
		d->on = new Fl_Check_Button(14, 10, 430, 24, tr("Crop as a TV does (overscan)"));
		d->on->callback(crop_apply);
		static const char *labels[4] = { "NTSC: left / right", "NTSC: top / bottom", "PAL: left / right", "PAL: top / bottom" };
		for (int i = 0; i < 4; i++)
		{
			Fl_Value_Slider *s = d->s[i] = new Fl_Value_Slider(170, 44 + i * 32, 276, 24, tr(labels[i]));
			s->type(FL_HOR_NICE_SLIDER);
			s->bounds(0, i & 1 ? 64 : 48);
			s->step(1);
			s->align(FL_ALIGN_LEFT);
			s->callback(crop_apply);
		}
		Fl_Button *typical = new Fl_Button(14, 176, 140, 28, tr("A typical TV"));
		typical->callback([](Fl_Widget *, void *) { static const int v[4] = { 17, 12, 17, 14 }; crop_values(v); });
		Fl_Button *none = new Fl_Button(164, 176, 140, 28, tr("No crop"));
		none->callback([](Fl_Widget *, void *) { static const int v[4] = { 0, 0, 0, 0 }; crop_values(v); crop_dlg.on->value(0); crop_apply(NULL, NULL); });
		for (Fl_Button *b : { typical, none })
			b->labelsize(12);
		Fl_Return_Button *ok = new Fl_Return_Button(270, 214, 85, 28, "OK");
		ok->callback([](Fl_Widget *, void *) { crop_dlg.win->hide(); });
		Fl_Button *cancel = new Fl_Button(365, 214, 85, 28, tr("Cancel"));
		auto restore = [](Fl_Widget *, void *)
		{
			Crop_Dialog *c = &crop_dlg;
			Video_Crop = c->before[0];
			Video_Crop_NTSC_H = c->before[1];
			Video_Crop_NTSC_V = c->before[2];
			Video_Crop_PAL_H = c->before[3];
			Video_Crop_PAL_V = c->before[4];
			c->win->hide();
			Video_Redraw();
		};
		cancel->callback(restore);
		d->win->callback(restore);
		d->win->end();
	}
	if (!d->win->shown())
	{
		int v[5] = { Video_Crop, Video_Crop_NTSC_H, Video_Crop_NTSC_V, Video_Crop_PAL_H, Video_Crop_PAL_V };
		for (int i = 0; i < 5; i++)
			d->before[i] = v[i];
		d->on->value(Video_Crop);
		for (int i = 0; i < 4; i++)
			d->s[i]->value(v[i + 1]);
	}
	d->win->show();
	Theme_Window_Shown(d->win);
}

// ---------------------------------------------------------------------------------------------------
// 28.12: Graphics > Full Screen Size > Custom...: the picture's size in full screen, in the screen's pixels; the other
// side follows by the aspect ratio of the frame shown (border, crop, aspect: Video_Area); at most the monitor

struct Custom_Dialog
{
	Fl_Double_Window *win;
	Fl_Int_Input *w, *h;
	Fl_Box *note;
	double ratio;	// height / width
	int max_w, max_h;
	bool ok;
};

static void custom_typed(Fl_Widget *o, void *v)
{
	Custom_Dialog *d = (Custom_Dialog *) v;
	char text[16];
	if (o == d->w)
	{
		int w = atoi(d->w->value());
		snprintf(text, sizeof(text), "%d", w > 0 ? (int) (w * d->ratio + 0.5) : 0);
		d->h->value(text);
	}
	else
	{
		int h = atoi(d->h->value());
		snprintf(text, sizeof(text), "%d", h > 0 ? (int) (h / d->ratio + 0.5) : 0);
		d->w->value(text);
	}
}

void Gui_FS_Custom_Size(void)
{
	Custom_Dialog d;
	double aw, ah;
	Video_Area(aw, ah);
	d.ratio = ah / aw;
	Full_Screen_Pixels(d.max_w, d.max_h);
	if (d.max_h / d.ratio < d.max_w)
		d.max_w = (int) (d.max_h / d.ratio);	// the width that fits the height too
	d.win = new Fl_Double_Window(400, 150, tr("Full Screen Size"));
	d.w = new Fl_Int_Input(110, 14, 90, 24, tr("Width:"));
	d.h = new Fl_Int_Input(290, 14, 90, 24, tr("Height:"));
	for (Fl_Int_Input *i : { d.w, d.h })
	{
		i->when(FL_WHEN_CHANGED);
		i->callback(custom_typed, &d);
	}
	char text[160];
	int w0 = Video_FS_Custom_W > 0 ? Video_FS_Custom_W : d.max_w;
	if (w0 > d.max_w)
		w0 = d.max_w;
	snprintf(text, sizeof(text), "%d", w0);
	d.w->value(text);
	custom_typed(d.w, &d);
	snprintf(text, sizeof(text), tr("In the screen's pixels; the aspect ratio is kept. At most %d\303\227%d."), d.max_w,
		(int) (d.max_w * d.ratio + 0.5));
	d.note = new Fl_Box(10, 48, 380, 44, NULL);
	d.note->copy_label(text);
	d.note->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_WRAP);
	d.note->labelsize(12);
	Fl_Return_Button *ok = new Fl_Return_Button(210, 112, 85, 28, "OK");
	Fl_Button *cancel = new Fl_Button(305, 112, 85, 28, tr("Cancel"));
	d.ok = false;
	ok->callback([](Fl_Widget *o, void *v) { ((Custom_Dialog *) v)->ok = true; o->window()->hide(); }, &d);
	cancel->callback([](Fl_Widget *o, void *) { o->window()->hide(); });
	d.win->end();
	d.win->set_modal();
	d.win->show();
	Theme_Window_Shown(d.win);
	while (d.win->shown())
		Fl::wait();
	if (d.ok)
	{
		int w = atoi(d.w->value());
		if (w > d.max_w)
			w = d.max_w;
		if (w >= 64)
		{
			Video_FS_Custom_W = w;
			Video_FS_Size = -1;
		}
	}
	delete d.win;
	Gui_Update_Menu();
	Video_Redraw();
}

// ---------------------------------------------------------------------------------------------------
// screenshots (Save_Shot / Save_Shot_Clipboard): the frame as the core drew it (no shaders), PNG named
// <ROM>_0000.png in the Screen Shot path

void Gui_Screenshot(bool clipboard, bool filtered)
{
	std::vector<unsigned char> rgb;
	int w, h;
	// 28.12: with the filters: the picture as shown (Video_Get_Output), "<ROM>_filtered_0000.png"
	if (!(filtered ? Video_Get_Output(rgb, w, h) : Video_Get_Frame(rgb, w, h)))
		return;
	if (clipboard)
	{
		Fl_Copy_Surface *surf = new Fl_Copy_Surface(w, h);
		Fl_Surface_Device::push_current(surf);
		fl_draw_image(&rgb[0], 0, 0, w, h, 3);
		Fl_Surface_Device::pop_current();
		delete surf;	// puts it on the clipboard
		Core_Info("Screen shot copied to clipboard");
		return;
	}
	char name[1200];
	for (int num = 0; num <= 99999; num++)
	{
		snprintf(name, sizeof(name), "%s%s%s_%04d.png", ScrShot_Dir, Rom_Name, filtered ? "_filtered" : "", num);
		if (FILE *f = fopen(name, "rb"))
		{
			fclose(f);
			continue;
		}
		if (fl_write_png(name, &rgb[0], w, h, 3) == 0)
		{
			char text[1300];
			const char *base = strrchr(name, '/');
#ifdef _WIN32
			const char *b2 = strrchr(name, '\\');
			if (b2 > base)
				base = b2;
#endif
			snprintf(text, sizeof(text), tr("Screen shot saved (%s)"), base ? base + 1 : name);
			Core_Info(text);
		}
		else
			Core_Info("Error saving screen shot");
		return;
	}
}

// ---------------------------------------------------------------------------------------------------
// gens.cfg: [Graphics] as Gens.exe (Load_Config / Save_Config of win32_config.cpp)

void Graphics_Load_Config(void)
{
	W_VSync = Ini_Get_Int("Graphics", "Windows VSync", 0);
	Integer_Scale = Ini_Get_Int("Graphics", "Integer Scaling", 0);
	// 28.12: [Graphics] Aspect; none yet: Proper Aspect Ratio (the 256-wide modes stretched) became "as on a TV"
	// (28.12 later: it becomes "square pixels, low-res stretched", the same picture)
	Video_Aspect = Ini_Get_Int("Graphics", "Aspect", Ini_Get_Int("Graphics", "Proper Aspect Ratio", 0) ? VIDEO_ASPECT_LOWRES : VIDEO_ASPECT_SQUARE);
	if (Video_Aspect < VIDEO_ASPECT_SQUARE || Video_Aspect > VIDEO_ASPECT_LOWRES)
		Video_Aspect = VIDEO_ASPECT_SQUARE;
	Video_Borders = Ini_Get_Int("Graphics", "Borders", 0) & 3;	// 28.12
	Video_Crop = Ini_Get_Int("Graphics", "Crop", 0) ? 1 : 0;	// 28.12: the TV's crop
	Video_Borders_Black = Ini_Get_Int("Graphics", "Borders Black", 0) ? 1 : 0;
	Hard_GPU_Sync = Ini_Get_Int("Graphics", "Hard GPU Sync", 0) ? 1 : 0;	// 28.12
	Video_FS_Size = Ini_Get_Int("Graphics", "Full Screen Size", 0);	// 28.12: 0 fit, 2-16 so many times, -1 custom
	Video_FS_Custom_W = Ini_Get_Int("Graphics", "Full Screen Custom Width", 0);
	if (Video_FS_Custom_W < 64 || Video_FS_Custom_W > 16384)
		Video_FS_Custom_W = 0;
	if (!(Video_FS_Size == -1 && Video_FS_Custom_W) && (Video_FS_Size < 2 || Video_FS_Size > 16))
		Video_FS_Size = 0;
	Video_Crop_NTSC_H = Ini_Get_Int("Graphics", "Crop NTSC H", 17);
	Video_Crop_NTSC_V = Ini_Get_Int("Graphics", "Crop NTSC V", 12);
	Video_Crop_PAL_H = Ini_Get_Int("Graphics", "Crop PAL H", 17);
	Video_Crop_PAL_V = Ini_Get_Int("Graphics", "Crop PAL V", 14);
	Video_TV_Standard = Ini_Get_Int("Graphics", "Aspect TV", VIDEO_TV_AUTO);
	if (Video_TV_Standard < VIDEO_TV_AUTO || Video_TV_Standard > VIDEO_TV_PAL)
		Video_TV_Standard = VIDEO_TV_AUTO;
	Never_Skip_Frame = Ini_Get_Int("Graphics", "Never Skip Frame", 1) > 0;
	PinkBG = Ini_Get_Int("Graphics", "Pink Background", 0) != 0;
	Effect_Color = Ini_Get_Int("General", "Free Mode Color", 0);
	if (Effect_Color < 0 || Effect_Color > 7)
		Effect_Color = 0;
	Video_OpenGL = Ini_Get_Int("FLTK", "OpenGL", 1);
}

void Graphics_Save_Config(void (*set)(const char *section, const char *key, const char *value))
{
	char v[32];
#define SET_INT(s, k, x) (snprintf(v, sizeof(v), "%d", (int) (x)), set(s, k, v))
	SET_INT("Graphics", "Windows VSync", W_VSync);
	SET_INT("Graphics", "Integer Scaling", Integer_Scale);
	SET_INT("Graphics", "Aspect", Video_Aspect);
	SET_INT("Graphics", "Aspect TV", Video_TV_Standard);
	SET_INT("Graphics", "Borders", Video_Borders);
	SET_INT("Graphics", "Crop", Video_Crop);
	SET_INT("Graphics", "Borders Black", Video_Borders_Black);
	SET_INT("Graphics", "Hard GPU Sync", Hard_GPU_Sync);
	SET_INT("Graphics", "Full Screen Size", Video_FS_Size);
	SET_INT("Graphics", "Full Screen Custom Width", Video_FS_Custom_W);
	SET_INT("Graphics", "Crop NTSC H", Video_Crop_NTSC_H);
	SET_INT("Graphics", "Crop NTSC V", Video_Crop_NTSC_V);
	SET_INT("Graphics", "Crop PAL H", Video_Crop_PAL_H);
	SET_INT("Graphics", "Crop PAL V", Video_Crop_PAL_V);
	SET_INT("Graphics", "Sprite limit", Sprite_Over & 1);
	SET_INT("Graphics", "Frame skip", Frame_Skip);
	SET_INT("Graphics", "Video Latency Compensation", VideoLatencyCompensation);
	SET_INT("Graphics", "Contrast", Contrast_Level);
	SET_INT("Graphics", "Brightness", Brightness_Level);
	SET_INT("Graphics", "Greyscale", Greyscale);
	SET_INT("Graphics", "Invert", Invert_Color);
	SET_INT("General", "Intro Style", Intro_Style);
	SET_INT("General", "Intro Shaders", Intro_Shaders);
	SET_INT("General", "Intro TV Fade", Intro_TV_Fade);
	SET_INT("General", "Free Mode Color", Effect_Color);
	SET_INT("FLTK", "OpenGL", Video_OpenGL);
#undef SET_INT
}
