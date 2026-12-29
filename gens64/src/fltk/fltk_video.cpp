// gens64: the picture of gens-fltk (stage 4, docs/architecture.md). Two outputs:
//  - OpenGL (Fl_Gl_Window, a context of OpenGL 3.3 or newer, the compatibility profile): the frame is a
//    texture, scaled by the video card; Fast Blur and the intro effect are shaders; the slang shaders
//    of RetroArch (librashader) come on it.
//  - the processor (Fl_Widget + fl_draw_image, nearest pixel), when there is no OpenGL 3.3 ([FLTK]
//    OpenGL = 0 forces it, -batch uses it): the same picture without shaders, Fast Blur and intro effect.
// Both draw the same things over the picture (movie counters, input, Sega CD LEDs, messages, FPS) with
// fl_* calls: FLTK 1.4 draws them in an Fl_Gl_Window too. The size of the picture: Show_Genesis_Screen of
// Gens.exe, with Integer Scaling and Proper Aspect Ratio in low-res mode.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <vector>

#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#include <FL/Fl_Widget.H>
#include <FL/Fl_Gl_Window.H>
#include <FL/fl_draw.H>
#include <FL/gl.h>
#include <FL/glut.H>	// glutGetProcAddress


#include "fltk_gui.h"
#include "gens.h"
#include "core_state.h"
#include "vdp_io.h"
#include "vdp_rend.h"
#include "Mem_M68k.h"

extern "C" unsigned int Core_Time_Ms(void);
extern unsigned int LED_Status;	// Mem_S68k.h
extern unsigned int FrameCount;

// the blue screen of the pause (24.12): only on the screen, the frame itself (screenshots, video, Lua)
// stays as it is; the colours of Pause_Screen of Gens.exe, until a frame is emulated
static bool pause_tint;
static unsigned int pause_tint_frame;
static std::vector<unsigned int> tinted;

void Gui_Pause_Tint(void)
{
	pause_tint = true;
	pause_tint_frame = FrameCount;
}

static const unsigned int *screen_pixels(void)
{
	if (!pause_tint || !Paused || FrameCount != pause_tint_frame)
	{
		pause_tint = false;
		return MD_Screen32;
	}
	tinted.resize(336 * 240);
	for (int i = 0; i < 336 * 240; i++)
	{
		unsigned int c = MD_Screen32[i];
		int g = (((c >> 16) & 0xFF) + ((c >> 8) & 0xFF) + (c & 0xFF)) / 3;
		int b = g << 1;
		if (b > 255)
			b = 255;
		tinted[i] = ((g & 0xFE) << 16) | ((g & 0xFE) << 8) | (b & 0xFE);
	}
	return &tinted[0];
}


int Video_OpenGL = 1;			// [FLTK] OpenGL: 0 = the processor always
int W_VSync = 0;			// [Graphics] Windows VSync
int Integer_Scale = 0;			// [Graphics] Integer Scaling
int Video_Aspect = 0;			// 28.12: [Graphics] Aspect: Graphics > Aspect Ratio (VIDEO_ASPECT_*)
int Video_TV_Standard = 0;		// 28.12: [Graphics] Aspect TV: auto (the console's frequency), NTSC, PAL
int Effect_Color = 0;			// [General] Free Mode Color: 0 the coloured intro effect, 1-7 a tint

static const int SCREEN_W = 320, SCREEN_H = 240;	// the area of the picture at 1x (as Gens.exe)

// ---------------------------------------------------------------------------------------------------
// the place of the picture in an area (Show_Genesis_Screen); 28.12: Graphics > Aspect Ratio (docs/aspect-ratio.md)
//  - square pixels: 320x240 times k, the lines of the frame centred in it, a 256-wide mode 256 times k (as before);
//  - square pixels, low-res stretched: the same, a 256-wide mode as wide as 320 (the old Proper Aspect Ratio);
//  - as on a TV: a pixel as wide as the TV draws it: the VDP's dot clock against the TV's square-pixel rate
//    (NTSC 12 3/11 MHz / 2, PAL 14.75 MHz / 2); both widths of the console come out as wide as each other; the TV:
//    by the console's frequency, or NTSC / PAL whatever it runs at;
//  - 4:3: the frame's lines and columns stretched to 4:3;
//  - stretched: the whole area.
// Integer scaling keeps k whole (the height); the width follows the pixel's proportion. Only the output: the
// frame, screenshots and videos stay as they are

// x, y, w, h: the game's picture as seen (the overlays); gx, gy, gw, gh: the whole of it (the mouse, the drawing: it
// may reach past the crop); ox, oy, ow, oh: what is shown, with the border (28.12, Graphics > Borders) and the TV's
// crop; bx, by: the border, cx, cy: the crop, in the console's pixels, on each side
struct Pic_Rect { int x, y, w, h; double k; int src_w, src_h; int ox, oy, ow, oh, bx, by; int gx, gy, gw, gh, cx, cy; };

int Video_Borders = 0;	// 28.12: [Graphics] Borders: bit 0 top and bottom, bit 1 left and right (as Genesis Plus GX)
// 28.12: Graphics > Borders > TV crop: what a TV's overscan hides, in the console's pixels on each side, of the
// frame with its border ([Graphics] Crop, Crop NTSC H / V, Crop PAL H / V)
int Video_Crop = 0, Video_Crop_NTSC_H = 17, Video_Crop_NTSC_V = 12, Video_Crop_PAL_H = 17, Video_Crop_PAL_V = 14;

// the border as Genesis Plus GX draws it (system.c, vdp_ctrl.c): 14 pixels left and right; top and bottom up to 240
// lines (NTSC) or 288 (PAL): 224 lines + 8 / + 32, 240 lines + 0 / + 24
static void border_size(int src_h, int &bx, int &by)
{
	bx = (Video_Borders & 2) ? 14 : 0;
	by = (Video_Borders & 1) ? ((CPU_Mode ? 288 : 240) - src_h) / 2 : 0;
	if (by < 0)
		by = 0;
}

// the border's colour: the backdrop (CRAM entry of VDP register 7, as rendered), with the pause's tint
int Hard_GPU_Sync = 0;		// 28.12: [Graphics] Hard GPU Sync
int Video_Borders_Black = 0;	// 28.12: [Graphics] Borders Black: the border black whatever the backdrop's colour
int Intro_Shaders = 1;		// 28.12: [General] Intro Shaders: the intro effect through the slang shaders

static unsigned int border_color(void)
{
	if (Video_Borders_Black)
		return 0;	// the game's picture keeps its backdrop
	unsigned int c = MD_Palette32[0] & 0xFFFFFF;
	if (pause_tint && Paused && FrameCount == pause_tint_frame)
	{
		int g = (((c >> 16) & 0xFF) + ((c >> 8) & 0xFF) + (c & 0xFF)) / 3;
		int b = g << 1;
		if (b > 255)
			b = 255;
		c = ((g & 0xFE) << 16) | ((g & 0xFE) << 8) | (b & 0xFE);
	}
	return c;
}

// the width of a pixel shown, in square pixels, for the mode and the region
static double pixel_aspect(int src_w, int src_h)
{
	switch (Video_Aspect)
	{
	case VIDEO_ASPECT_TV:
	{
		// master clock 53.693175 MHz (NTSC) / 53.203424 MHz (PAL); dots: MCLK / 8 (320 wide), MCLK / 10 (256)
		bool pal = Video_TV_Standard == VIDEO_TV_AUTO ? CPU_Mode != 0 : Video_TV_Standard == VIDEO_TV_PAL;
		double mclk = pal ? 53203424.0 : 53693175.0;
		double square = pal ? 7375000.0 : 135000000.0 / 22.0;	// PAL 14.75 MHz / 2, NTSC 12 3/11 MHz / 2
		double dot = mclk / (src_w == 256 ? 10.0 : 8.0);
		return square / dot;	// NTSC: 32/35 (320), 8/7 (256)
	}
	case VIDEO_ASPECT_4_3:
		return src_h * 4.0 / 3.0 / src_w;
	case VIDEO_ASPECT_LOWRES:
		return 320.0 / src_w;
	default:
		return 1.0;
	}
}

// the frame shown: the game's mode, its border, the TV's crop; vw x vh: what is shown, th: the frame's lines with the border
static void picture_frame(Pic_Rect &r, int &vw, int &vh, int &th)
{
	r.src_w = IS_FULL_X_RESOLUTION ? 320 : 256;
	r.src_h = VDP_Num_Vis_Lines;
	border_size(r.src_h, r.bx, r.by);
	int tw = r.src_w + 2 * r.bx;
	th = r.src_h + 2 * r.by;	// the frame with its border
	// the TV's crop, at most down to 64 pixels / lines left
	r.cx = r.cy = 0;
	if (Video_Crop)
	{
		r.cx = CPU_Mode ? Video_Crop_PAL_H : Video_Crop_NTSC_H;
		r.cy = CPU_Mode ? Video_Crop_PAL_V : Video_Crop_NTSC_V;
		if (r.cx < 0) r.cx = 0;
		if (r.cy < 0) r.cy = 0;
		if (tw - 2 * r.cx < 64) r.cx = (tw - 64) / 2;
		if (th - 2 * r.cy < 64) r.cy = (th - 64) / 2;
	}
	vw = tw - 2 * r.cx;
	vh = th - 2 * r.cy;
}

// the width of a pixel shown (par) and the area of the picture at 1x (square pixels, FLTK's units)
static void picture_area(const Pic_Rect &r, int vw, int vh, int th, double &par, double &area_w, double &area_h)
{
	// 4:3 takes what is shown (the frame with its border, cropped)
	par = Video_Aspect == VIDEO_ASPECT_4_3 ? vh * 4.0 / 3.0 / vw : pixel_aspect(r.src_w, r.src_h);
	// the area at 1x: 320x240 with square pixels (a 256-wide mode does not change the scale), else as wide as the
	// picture; with the border as large as it, less the crop
	area_w = Video_Aspect == VIDEO_ASPECT_SQUARE || Video_Aspect == VIDEO_ASPECT_LOWRES || Video_Aspect == VIDEO_ASPECT_STRETCH ?
		SCREEN_W + 2 * r.bx - 2 * r.cx : vw * par;
	area_h = th > SCREEN_H ? th : SCREEN_H;
	area_h -= 2 * r.cy;
	if (area_w < 1)
		area_w = 1;
}

// 28.12: the area of the picture at 1x, for Graphics > Window Size and Full Screen Size
void Video_Area(double &w, double &h)
{
	Pic_Rect r;
	int vw, vh, th;
	double par;
	picture_frame(r, vw, vh, th);
	picture_area(r, vw, vh, th, par, w, h);
}

int Video_FS_Size = 0;	// 28.12: [Graphics] Full Screen Size: 0 fit, 2 and more: so many times, -1: Video_FS_Custom_W
int Video_FS_Custom_W = 0;	// [Graphics] Full Screen Custom Width: the picture's width in the screen's pixels

static Pic_Rect picture_rect(int X, int Y, int W, int H)
{
	Pic_Rect r;
	int vw, vh, th;
	picture_frame(r, vw, vh, th);
	double par, kx, ky;
	if (Video_Aspect == VIDEO_ASPECT_STRETCH)
	{
		r.k = H / (double) SCREEN_H;
		r.ox = X;
		r.oy = Y;
		r.ow = W;
		r.oh = H;
		kx = W / (double) vw;
		ky = H / (double) vh;
	}
	else
	{
		double area_w, area_h;
		picture_area(r, vw, vh, th, par, area_w, area_h);
		double k = W / area_w < H / area_h ? W / area_w : H / area_h;
		if (Gui_Full_Screen() && Video_FS_Size < 0 && Video_FS_Custom_W > 0)
		{
			// 28.12: its own size (the screen's pixels), the height by the aspect ratio; at most what fits
			Fl_Window *mw = Gui_Main_Window();
			double scale = mw && mw->shown() ? Fl::screen_scale(mw->screen_num()) : 1.0;
			double c = Video_FS_Custom_W / (scale > 0 ? scale : 1.0) / area_w;
			k = c < k ? c : k;
		}
		else if (Gui_Full_Screen() && Video_FS_Size >= 2)
		{
			// 28.12: so many times, or the most that fits
			int n = Video_FS_Size;
			while (n > 1 && n > k + 1e-6)
				n--;
			k = n;
		}
		else if (Integer_Scale && k >= 1)
			k = floor(k + 1e-6);	// 28.12: a window of the exact size gives k a hair under
		r.k = k;
		r.ow = (int) (vw * par * k + 0.5);
		r.oh = (int) (vh * k);
		r.ox = X + (W - r.ow) / 2;
		r.oy = Y + (H - r.oh) / 2;
		kx = par * k;
		ky = k;
	}
	// the game's picture, the whole of it (it may reach past what is shown)
	r.gx = r.ox + (int) floor((r.bx - r.cx) * kx + 0.5);
	r.gy = r.oy + (int) floor((r.by - r.cy) * ky + 0.5);
	r.gw = (int) (r.src_w * kx + 0.5);
	r.gh = (int) (r.src_h * ky + 0.5);
	// as seen: inside what is shown
	int x0 = r.gx > r.ox ? r.gx : r.ox, y0 = r.gy > r.oy ? r.gy : r.oy;
	int x1 = r.gx + r.gw < r.ox + r.ow ? r.gx + r.gw : r.ox + r.ow, y1 = r.gy + r.gh < r.oy + r.oh ? r.gy + r.gh : r.oy + r.oh;
	r.x = x0;
	r.y = y0;
	r.w = x1 > x0 ? x1 - x0 : 0;
	r.h = y1 > y0 ? y1 - y0 : 0;
	return r;
}

// ---------------------------------------------------------------------------------------------------
// over the picture: the same for both outputs

static char info_text[1024];
static unsigned int info_until;	// Core_Time_Ms() when the message goes away
static bool info_shown;

// the Sega CD LEDs (Draw_SegaCD_LED): green (ready) and red (access) at the bottom left
static void draw_led(int X, int Y, double k)
{
	// 25.12: as Gens.exe draws them: two lines of 4 pixels, on rows 220 and 222 ("=")
	int w = (int) (4 * k + 0.5), h = (int) (k + 0.5);
	if (h < 1)
		h = 1;
	for (int row = 220; row <= 222; row += 2)
	{
		int y = Y + (int) (row * k + 0.5);
		if (LED_Status & 2)
			fl_rectf(X + (int) (4 * k + 0.5), y, w, h, fl_rgb_color(0, 255, 0));
		if (LED_Status & 1)
			fl_rectf(X + (int) (12 * k + 0.5), y, w, h, fl_rgb_color(255, 0, 0));
	}
}

// a text at the bottom left of the picture with an outline (Print_Text of Gens.exe with the style of
// the General Options: colour, double size; the Transparency bit of Gens.exe is ignored); lift: that
// many screen pixels higher
static void style_font(int style, double k)
{
	int size = (int) ((style & 0x10 ? 7 : 4.5) * k);
	if (size < 8)
		size = 8;
	fl_font(FL_HELVETICA_BOLD, size);
}

static void draw_styled(const char *text, int style, int X, int Y, int W, int H, double k, int lift = 0)
{
	static const unsigned char colors[4][3] = { { 255, 255, 255 }, { 64, 96, 255 }, { 0, 255, 0 }, { 255, 0, 0 } };
	int ci = (style >> 1) & 3;
	style_font(style, k);
	int tx = X + (int) (6 * k), ty = Y + H - (int) (6 * k) - fl_descent() - lift;
	Fl_Color fg = fl_rgb_color(colors[ci][0], colors[ci][1], colors[ci][2]);
	Fl_Color bg = ci == 1 ? fl_rgb_color(128, 0, 0) : FL_BLACK;
	fl_color(bg);
	for (int dx = -1; dx <= 1; dx++)
		for (int dy = -1; dy <= 1; dy++)
			if (dx || dy)
				fl_draw(text, tx + dx, ty + dy);
	fl_color(fg);
	fl_draw(text, tx, ty);
}

// the frame rate (Show_FPS): frames emulated a second, measured over half a second
static void draw_fps(int X, int Y, int W, int H, double k)
{
	static unsigned int last_ms, last_frames;
	static char text[32] = "";
	unsigned int now = Core_Time_Ms();
	if (Paused || Debugger_Stopped || FrameCount < last_frames)	// a new game: FrameCount from 0 (20.12)
	{
		// paused (20.12): the last rate stays shown; counting starts again with the emulation
		last_ms = now;
		last_frames = FrameCount;
	}
	else if (now - last_ms >= 500)
	{
		if (last_ms)
			snprintf(text, sizeof(text), "%.1f", (FrameCount - last_frames) * 1000.0 / (now - last_ms));
		last_ms = now;
		last_frames = FrameCount;
	}
	// always shown, a line above the messages (Gens.exe showed one or the other in the same place)
	style_font(Message_Style, k);
	int lift = fl_height() + 2;
	draw_styled(text, FPS_Style, X, Y, W, H, k, lift);
}

static void draw_overlays(const Pic_Rect &r)
{
	if (Game && Show_LED && SegaCD_Started)
		draw_led(r.x, r.y, r.k);
	if (Game)
		Gui_Draw_Movie_Overlay(r.x, r.y, r.w, r.h, r.k);
	char rec[64];
	bool waiting;
	if (Game && Record_Status(rec, sizeof(rec), &waiting))
	{
		// recording (fltk_record.cpp): a red dot and the time in the top right corner (not in the video)
		int size = (int) (8 * r.k + 0.5);
		if (size < 10)
			size = 10;
		fl_font(FL_HELVETICA_BOLD, size);
		int tw = (int) fl_width(rec), d = size * 3 / 4;
		int x = r.x + r.w - tw - d - size / 2 - 4, y = r.y + 4;
		fl_rectf(x - 4, y, tw + d + size / 2 + 8, fl_height() + 4, FL_BLACK);
		if (!waiting || (Core_Time_Ms() / 500) % 2)
		{
			fl_color(FL_RED);
			fl_pie(x, y + 2 + (fl_height() - d) / 2, d, d, 0, 360);
		}
		fl_color(waiting ? FL_YELLOW : FL_WHITE);
		fl_draw(rec, x + d + size / 2, y + 2 + fl_height() - fl_descent());
	}
	if (info_shown && (int) (info_until - Core_Time_Ms()) <= 0)
		info_shown = false;
	if (info_shown && Show_Message)
		draw_styled(info_text, Message_Style, r.x, r.y, r.w, r.h, r.k);
	if (Game && Show_FPS)
		draw_fps(r.x, r.y, r.w, r.h, r.k);
	// netplay paused (20.12): shown as long as it lasts, in the middle
	std::string why;
	std::string np = Netplay_Pause_Text(&why);
	if (!np.empty())
	{
		// the title, and the reason a line below in a smaller font (20.12)
		int size = (int) (7 * r.k + 0.5);
		if (size < 12)
			size = 12;
		int small = size * 3 / 4, lw = r.w - 2 * size;
		int tw = 0, th = 0, ww = 0, wh = 0;
		fl_font(FL_HELVETICA_BOLD, size);
		fl_measure(np.c_str(), tw = lw, th, 0);
		if (!why.empty())
		{
			fl_font(FL_HELVETICA, small);
			fl_measure(why.c_str(), ww = lw, wh, 0);
		}
		int bw = (tw > ww ? tw : ww) + size, bh = th + (why.empty() ? 0 : wh + size / 6) + size / 2;
		int bx = r.x + (r.w - bw) / 2, by = r.y + (r.h - bh) / 2;
		fl_rectf(bx, by, bw, bh, fl_rgb_color(0x20, 0x20, 0x20));
		fl_color(FL_WHITE);
		fl_font(FL_HELVETICA_BOLD, size);
		fl_draw(np.c_str(), bx + size / 2, by + size / 4, bw - size, th, FL_ALIGN_CENTER | FL_ALIGN_WRAP);
		if (!why.empty())
		{
			fl_color(fl_rgb_color(0xC8, 0xC8, 0xC8));
			fl_font(FL_HELVETICA, small);
			fl_draw(why.c_str(), bx + size / 2, by + size / 4 + th + size / 6, bw - size, wh, FL_ALIGN_CENTER | FL_ALIGN_WRAP);
		}
	}
}

// ---------------------------------------------------------------------------------------------------
// the output on the processor

// 28.12: the intro effect "TV Effect": the white noise of a TV with no signal, a frame of 320x240 console pixels each
// step (50 a second). Each grain a random level, smeared a little to the
// right (the TV's bandwidth: the grains are longer than high), each line a little brighter or darker, and a brighter
// band slowly rolling down (the TV hunting for the sync). Grey; with a tint of the intro's colour (Effect_Color 1-7)
// only the channels of its mask.
static unsigned int tv_noise[320 * 240];
static unsigned int tv_frame;

// 28.12: a closed game dissolves into the noise (Video_Intro_Seed): its last frame where it was on the screen (square
// pixels: 256 or 320 wide, 224 or 240 lines, in the middle of the 320x240 field), for Intro_TV_Fade ms. As a TV losing
// the signal: the snow comes over the picture, the picture dims, and grain by grain (each pixel at a random moment)
// it turns into the noise.
int Intro_TV_Fade = 0;		// [General] Intro TV Fade (ms; 0: none, the default for now: the frame jumps)
static std::vector<unsigned int> tv_fade_frame;
static std::vector<unsigned short> tv_fade_when;	// each pixel's moment, 0-65535 of the fade
static unsigned int tv_fade_start;

static void tv_fade_take(void)
{
	tv_fade_frame.clear();
	if (Intro_TV_Fade <= 0)
		return;
	int sw = IS_FULL_X_RESOLUTION ? 320 : 256, sh = VDP_Num_Vis_Lines;
	if (sh > 240)
		sh = 240;
	int ox = (320 - sw) / 2, oy = (240 - sh) / 2;
	tv_fade_frame.assign(320 * 240, 0);
	tv_fade_when.resize(320 * 240);
	for (int y = 0; y < sh; y++)
		for (int x = 0; x < sw; x++)
			tv_fade_frame[(y + oy) * 320 + x + ox] = MD_Screen32[y * 336 + 8 + x] & 0xFFFFFF;
	unsigned int rng = Core_Time_Ms() | 1;
	for (unsigned short &w : tv_fade_when)
	{
		rng ^= rng << 13;
		rng ^= rng >> 17;
		rng ^= rng << 5;
		w = (unsigned short) rng;
	}
	tv_fade_start = Core_Time_Ms();
}

// the frame into the noise, p 0-1 of the fade
static void tv_fade_mix(double p)
{
	double dim = 1.0 - 0.7 * p;		// the picture dims
	double snow = 0.85 * p;			// the snow over it
	int gone = (int) (p * p * 65536.0);	// the grains gone into the noise, slowly at first
	int pic_k = (int) (dim * (1.0 - snow) * 256.0), snow_k = (int) (snow * 256.0);
	for (int i = 0; i < 320 * 240; i++)
	{
		if (tv_fade_when[i] < gone)
			continue;
		unsigned int f = tv_fade_frame[i], n = tv_noise[i], c = 0;
		for (int s = 0; s < 24; s += 8)
		{
			int v = ((int) ((f >> s) & 0xFF) * pic_k + (int) ((n >> s) & 0xFF) * snow_k) >> 8;
			c |= (unsigned int) (v > 255 ? 255 : v) << s;
		}
		tv_noise[i] = c;
	}
}

static void tv_noise_step(void)
{
	static unsigned int rng = 0x9E3779B9u;
	auto next = [&]() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; };
	tv_frame++;
	int mask = Effect_Color >= 1 && Effect_Color <= 7 ? Effect_Color : 7;
	double band = (tv_frame * 0.6) - floor(tv_frame * 0.6 / 360.0) * 360.0 - 60.0;	// its middle line
	for (int y = 0; y < 240; y++)
	{
		double d = fabs(y - band) / 30.0;
		double gain = 0.94 + (next() & 0xFF) / 255.0 * 0.10 + (d < 1.0 ? 0.16 * (1.0 - d) : 0.0);
		int prev = next() & 0xFF;
		unsigned int *line = &tv_noise[320 * y];
		for (int x = 0; x < 320; x++)
		{
			unsigned int n = next();
			int v = (int) (n & 0xFF);
			v = (v * 3 + prev) >> 2;
			prev = v;
			v = (int) (v * gain);
			if (v > 255)
				v = 255;
			line[x] = ((mask & 4) ? (unsigned int) v << 16 : 0) | ((mask & 2) ? (unsigned int) v << 8 : 0) | ((mask & 1) ? (unsigned int) v : 0);
		}
	}
	if (!tv_fade_frame.empty())
	{
		double p = Intro_TV_Fade > 0 ? (Core_Time_Ms() - tv_fade_start) / (double) Intro_TV_Fade : 1.0;
		if (p >= 1.0)
			tv_fade_frame.clear();	// all noise now
		else
			tv_fade_mix(p);
	}
}

class Cpu_Screen : public Fl_Widget
{
public:
	Cpu_Screen(int X, int Y, int W, int H) : Fl_Widget(X, Y, W, H) {}

	void draw() override
	{
		fl_push_clip(x(), y(), w(), h());
		fl_rectf(x(), y(), w(), h(), FL_BLACK);
		Pic_Rect r = picture_rect(x(), y(), w(), h());
		if (Game && r.w > 0 && r.h > 0)
		{
			if (r.bx || r.by)
			{
				unsigned int c = border_color();
				fl_rectf(r.ox, r.oy, r.ow, r.oh, fl_rgb_color((uchar) (c >> 16), (uchar) (c >> 8), (uchar) c));
			}
			fl_push_clip(r.ox, r.oy, r.ow, r.oh);	// 28.12: the TV's crop
			Pic_Rect g = r;	// the whole picture
			g.x = r.gx;
			g.y = r.gy;
			g.w = r.gw;
			g.h = r.gh;
			draw_frame(g);
			fl_pop_clip();
		}
		else if (!Game && Intro_Style == INTRO_TV)
			draw_tv_noise(r);
		draw_overlays(r);
		fl_pop_clip();
	}

	void draw_tv_noise(const Pic_Rect &r);

	// the frame scaled into g.x, g.y, g.w, g.h
	void draw_frame(const Pic_Rect &r)
	{
		// MD_Screen32: 336 pixels a line, the picture from 8
		draw_pixels(screen_pixels() + 8, 336, r.src_w, r.src_h, r.x, r.y, r.w, r.h);
	}

	// pixels 0x00RRGGBB (sw x sh, stride a line) scaled into x, y, w, h
	void draw_pixels(const unsigned int *screen, int stride, int sw, int sh, int x, int y, int w, int h)
	{
		Pic_Rect r;
		r.x = x;
		r.y = y;
		r.w = w;
		r.h = h;
		r.src_w = sw;
		r.src_h = sh;
		if (w <= 0 || h <= 0)
			return;
		{
			rgb.resize((size_t) r.w * r.h * 3);
			xmap.resize(r.w);
			for (int i = 0; i < r.w; i++)
				xmap[i] = i * r.src_w / r.w;
			unsigned char *p = &rgb[0];
			for (int j = 0; j < r.h; j++)
			{
				const unsigned int *line = &screen[stride * (j * r.src_h / r.h)];
				for (int i = 0; i < r.w; i++, p += 3)
				{
					unsigned int c = line[xmap[i]];	// 0x00RRGGBB
					p[0] = (unsigned char) (c >> 16);
					p[1] = (unsigned char) (c >> 8);
					p[2] = (unsigned char) c;
				}
			}
			fl_draw_image(&rgb[0], r.x, r.y, r.w, r.h, 3);
		}
	}

	int handle(int e) override;

private:
	std::vector<unsigned char> rgb;
	std::vector<int> xmap;
};

// ---------------------------------------------------------------------------------------------------
// OpenGL: the functions after 1.1 come through glutGetProcAddress (wglGetProcAddress on Windows)

#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef APIENTRY
#define APIENTRY
#endif
typedef char GLchar_g;

#define GL_FUNCS(X) \
	X(GLuint, glCreateShader, (GLenum)) \
	X(void, glShaderSource, (GLuint, GLsizei, const GLchar_g *const *, const GLint *)) \
	X(void, glCompileShader, (GLuint)) \
	X(void, glGetShaderiv, (GLuint, GLenum, GLint *)) \
	X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar_g *)) \
	X(void, glDeleteShader, (GLuint)) \
	X(GLuint, glCreateProgram, (void)) \
	X(void, glAttachShader, (GLuint, GLuint)) \
	X(void, glLinkProgram, (GLuint)) \
	X(void, glGetProgramiv, (GLuint, GLenum, GLint *)) \
	X(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLchar_g *)) \
	X(void, glUseProgram, (GLuint)) \
	X(GLint, glGetUniformLocation, (GLuint, const GLchar_g *)) \
	X(void, glUniform1i, (GLint, GLint)) \
	X(void, glUniform1f, (GLint, GLfloat)) \
	X(void, glUniform2f, (GLint, GLfloat, GLfloat)) \
	X(void, glUniform3f, (GLint, GLfloat, GLfloat, GLfloat)) \
	X(void, glActiveTexture, (GLenum)) \
	X(void, glGenFramebuffers, (GLsizei, GLuint *)) \
	X(void, glBindFramebuffer, (GLenum, GLuint)) \
	X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) \
	X(GLenum, glCheckFramebufferStatus, (GLenum)) \
	X(void, glBindVertexArray, (GLuint)) \
	X(void, glBindSampler, (GLuint, GLuint))

#define GL_DECLARE(ret, name, args) typedef ret (APIENTRY *name##_t) args; static name##_t p_##name;
GL_FUNCS(GL_DECLARE)

static bool load_gl_functions(void)
{
	bool ok = true;
#define GL_LOAD(ret, name, args) p_##name = (name##_t) glutGetProcAddress(#name); \
	if (!p_##name && strcmp(#name, "glBindVertexArray") && strcmp(#name, "glBindSampler")) ok = false;
	GL_FUNCS(GL_LOAD)
	// 29.12: the vertex arrays and samplers only to put back librashader's state (OpenGL 3.3); macOS's OpenGL 2.1
	// has them not (its symbols are there, but not for that context): not needed for the rest
#ifdef __APPLE__
	p_glBindVertexArray = NULL;
	p_glBindSampler = NULL;
#endif
	return ok;
}

static GLuint compile_program(const char *vs, const char *fs)
{
	const char *src[2] = { vs, fs };
	GLenum types[2] = { GL_VERTEX_SHADER, GL_FRAGMENT_SHADER };
	GLuint prog = p_glCreateProgram(), sh[2];
	for (int i = 0; i < 2; i++)
	{
		sh[i] = p_glCreateShader(types[i]);
		p_glShaderSource(sh[i], 1, &src[i], NULL);
		p_glCompileShader(sh[i]);
		GLint ok = 0;
		p_glGetShaderiv(sh[i], GL_COMPILE_STATUS, &ok);
		if (!ok)
		{
			char log[1024] = "";
			p_glGetShaderInfoLog(sh[i], sizeof(log), NULL, log);
			fprintf(stderr, "gens-fltk: shader: %s\n", log);
			return 0;
		}
		p_glAttachShader(prog, sh[i]);
	}
	p_glLinkProgram(prog);
	GLint ok = 0;
	p_glGetProgramiv(prog, GL_LINK_STATUS, &ok);
	for (int i = 0; i < 2; i++)
		p_glDeleteShader(sh[i]);
	if (!ok)
	{
		char log[1024] = "";
		p_glGetProgramInfoLog(prog, sizeof(log), NULL, log);
		fprintf(stderr, "gens-fltk: shader program: %s\n", log);
		return 0;
	}
	return prog;
}

// GLSL 1.20 (OpenGL 2.1 and newer, compatibility profile): the vertex shader of all the passes
static const char *VS =
	"#version 120\n"
	"void main() { gl_TexCoord[0] = gl_MultiTexCoord0; gl_Position = ftransform(); }\n";

// the picture; Fast Blur (Half_Blur32 of Gens.exe): each pixel averaged with the next one on the line
static const char *FS_PICTURE =
	"#version 120\n"
	"uniform sampler2D tex; uniform float blur; uniform vec2 texel;\n"
	"void main() {\n"
	"  vec2 t = gl_TexCoord[0].st;\n"
	"  vec4 c = texture2D(tex, t);\n"
	"  if (blur > 0.5) c = 0.5 * (c + texture2D(tex, t + vec2(texel.x, 0.0)));\n"
	"  gl_FragColor = vec4(c.rgb, 1.0);\n"
	"}\n";

// the intro effect (Update_Crazy_Effect of Gens.exe): each pixel becomes the average of the pixels above
// it and to its left in the previous step, plus or minus one level at random (up more often). Coloured
// (Effect_Color 0): 5-bit levels of the 16-bit screen in all three channels, kept as level * 8 / 255.
// Tinted (1-7): 8-bit levels in the channels of the mask (4 red, 2 green, 1 blue). As in Gens (one pass
// over the 336-pixel lines of MD_Screen): the pixel left of the first one is the last one of the line
// above, and above the first line is black. Black there keeps the picture dark; a copy of the edge
// instead lets the bias upwards turn the top left corner white and spread over everything.
// The chance of a step up is lower than in Gens (0.656 -> 0.641 coloured, 0.828 -> 0.719 tinted): with
// Gens' values the average rises a little each line (the halving rounds down by 0.25 on average, the
// steps add 0.31), so after 20-60 s the lower part turns white - Gens did the same (its code simulated
// for 3000 steps); now the picture stays as it is in the first seconds.
static const char *FS_INTRO_STEP =
	"#version 130\n"
	"uniform sampler2D prev; uniform vec2 size; uniform float seed; uniform float coloured; uniform vec3 mask;\n"
	"uint pcg(uint v) { uint s = v * 747796405u + 2891336453u; uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u; return (w >> 22u) ^ w; }\n"
	"float rnd(vec2 p, float c) { return float(pcg(uint(p.x) + 336u * uint(p.y) + pcg(uint(seed) * 3u + uint(c)))) / 4294967296.0; }	// PCG hash\n"
	"void main() {\n"
	"  vec2 p = floor(gl_TexCoord[0].st * size);\n"
	"  vec2 up = (vec2(p.x, p.y - 1.0) + 0.5) / size;\n"
	"  vec2 lp = p.x > 0.0 ? vec2(p.x - 1.0, p.y) : vec2(size.x - 1.0, p.y - 1.0);\n"
	"  vec2 left = (lp + 0.5) / size;\n"
	"  float scale = coloured > 0.5 ? 255.0 / 8.0 : 255.0, top = coloured > 0.5 ? 31.0 : 255.0;\n"
	"  float pup = coloured > 0.5 ? 0.640625 : 0.71875;\n"
	"  vec3 a = p.y > 0.0 ? floor(texture2D(prev, up).rgb * scale + 0.5) : vec3(0.0);\n"
	"  vec3 b = lp.y >= 0.0 ? floor(texture2D(prev, left).rgb * scale + 0.5) : vec3(0.0);\n"
	"  vec3 v = floor((a + b) * 0.5);\n"
	"  for (int i = 0; i < 3; i++) {\n"
	"    float m = i == 0 ? mask.x : (i == 1 ? mask.y : mask.z);\n"
	"    float r = rnd(p, float(i));\n"
	"    float s = r < pup ? 1.0 : -1.0;\n"
	"    float x = (i == 0 ? v.x : (i == 1 ? v.y : v.z)) + s;\n"
	"    x = m > 0.5 ? clamp(x, 0.0, top) : 0.0;\n"
	"    if (i == 0) v.x = x; else if (i == 1) v.y = x; else v.z = x;\n"
	"  }\n"
	"  gl_FragColor = vec4(v / scale, 1.0);\n"
	"}\n";

// 29.12, macOS: its OpenGL 2.1 has GLSL 1.20 only (no integers): the same step with a hash of floats (Dave Hoskins'
// hash13) for the PCG; the same chances, other random numbers
static std::string intro_step_120(void)
{
	std::string s = FS_INTRO_STEP;
	size_t a = s.find("uint pcg"), b = s.find("void main()");
	s.replace(a, b - a,
		"float rnd(vec2 p, float c) { vec3 q = fract(vec3(p, mod(seed, 4096.0) * 3.0 + c) * 0.1031);"
		" q += dot(q, q.zyx + 31.32); return fract((q.x + q.y) * q.z); }	// hash13\n");
	s.replace(0, s.find('\n'), "#version 120");
	return s;
}

// the intro effect on the screen: 5-bit levels as Gens drew a 16-bit screen on a 32-bit one
static const char *FS_INTRO_SHOW =
	"#version 120\n"
	"uniform sampler2D tex; uniform float coloured;\n"
	"void main() {\n"
	"  vec3 c = texture2D(tex, gl_TexCoord[0].st).rgb;\n"
	"  if (coloured > 0.5) {\n"
	"    vec3 l = floor(c * 255.0 / 8.0 + 0.5);\n"
	"    float g6 = l.g * 2.0;\n"
	"    c = vec3(l.r * 8.0 + floor(l.r / 4.0), g6 * 4.0 + floor(g6 / 16.0), l.b * 8.0 + floor(l.b / 4.0)) / 255.0;\n"
	"  }\n"
	"  gl_FragColor = vec4(c, 1.0);\n"
	"}\n";

static const int TEX_W = 336, TEX_H = 240;	// MD_Screen32

// 28.12: the screenshot with the filters: the picture as drawn (before the messages and counters over it)
static bool capture_want;
static std::vector<unsigned char> capture_rgb;
static int capture_w, capture_h;
static std::vector<unsigned int> intro_seed;	// the start of the intro effect (Video_Intro_Seed)

class Gl_Screen : public Fl_Gl_Window
{
public:
	Gl_Screen(int X, int Y, int W, int H) : Fl_Gl_Window(X, Y, W, H) { mode(FL_RGB8 | FL_DOUBLE); }

	bool failed = false;		// no OpenGL 3.3 (or its functions): the processor draws instead
	bool ready = false;
	bool intro_step = false;	// the next draw advances the intro effect

	void draw() override;
	int handle(int e) override;
	// 28.12: Graphics > Hard GPU Sync: after the frame went to the screen the processor waits for the video card,
	// so that the driver keeps no frames queued (up to 1-2 frames of latency with VSync), as RetroArch's
	void flush() override
	{
		Fl_Gl_Window::flush();
		if (Hard_GPU_Sync && ready && !failed)
		{
			make_current();
			glFinish();
		}
	}

private:
	GLuint tex = 0, prog_pic = 0, prog_step = 0, prog_show = 0;
	GLuint intro_tex[2] = { 0, 0 }, intro_fbo[2] = { 0, 0 };
	int intro_cur = 0;
	unsigned intro_frame = 0;
	int vsync_set = -1;
	// the slang shaders (fltk_shaders.cpp): the frame upright in src, their result in out
	GLuint src_tex = 0, src_fbo = 0, out_tex = 0;
	int src_w = 0, src_h = 0, out_w = 0, out_h = 0;
	unsigned shader_frame = 0;
	bool draw_shaders(const Pic_Rect &r, GLuint from = 0, bool coloured = false);

	bool init();
	void quad(float x0, float y0, float x1, float y1, float s0, float t0, float s1, float t1)
	{
		glBegin(GL_QUADS);
		glTexCoord2f(s0, t0); glVertex2f(x0, y0);
		glTexCoord2f(s1, t0); glVertex2f(x1, y0);
		glTexCoord2f(s1, t1); glVertex2f(x1, y1);
		glTexCoord2f(s0, t1); glVertex2f(x0, y1);
		glEnd();
	}
	void draw_intro(const Pic_Rect &r);
};

static Gl_Screen *gl_screen;
static Cpu_Screen *cpu_screen;

// the intro effect without OpenGL (TV Effect only: Gens' own needs OpenGL), the whole 320x240 area as draw_intro
void Cpu_Screen::draw_tv_noise(const Pic_Rect &r)
{
	int w = (int) (SCREEN_W * r.k), h = (int) (SCREEN_H * r.k);
	draw_pixels(tv_noise, 320, 320, 240, x() + (this->w() - w) / 2, y() + (this->h() - h) / 2, w, h);
}
static Fl_Window *video_parent;
static int area_x, area_y, area_w, area_h;

static GLuint make_texture(int w, int h, const void *data)
{
	GLuint t;
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, 0x813D, 0);	// GL_TEXTURE_MAX_LEVEL: complete without mipmaps, also with
							// the samplers of librashader (they may filter between mip levels)
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, data);
	return t;
}

bool Gl_Screen::init()
{
	const char *version = (const char *) glGetString(GL_VERSION);
	int major = 0, minor = 0;
#ifdef __APPLE__
	// 29.12, macOS: the old context is OpenGL 2.1 (a compatibility profile is not given): enough with the
	// framebuffer objects (an extension there; macOS 10.7+); librashader's shaders need more (docs/macos-build.md)
	const char *ext = (const char *) glGetString(GL_EXTENSIONS);
	if (!version || sscanf(version, "%d.%d", &major, &minor) != 2 || major * 10 + minor < 21 || !ext ||
		(!strstr(ext, "GL_ARB_framebuffer_object") && !strstr(ext, "GL_EXT_framebuffer_object")))
#else
	if (!version || sscanf(version, "%d.%d", &major, &minor) != 2 || major * 10 + minor < 33)
#endif
	{
		fprintf(stderr, "gens-fltk: OpenGL %s: 3.3 is needed, the picture is drawn without it\n", version ? version : "(none)");
		return false;
	}
	if (!load_gl_functions())
	{
		fprintf(stderr, "gens-fltk: OpenGL %s: functions missing, the picture is drawn without it\n", version);
		return false;
	}
	if (getenv("GENS_GL_DEBUG"))	// OpenGL's messages (KHR_debug) to stderr
	{
		typedef void (APIENTRY *dbg_cb)(GLenum, GLenum, GLuint, GLenum, GLsizei, const char *, const void *);
		typedef void (APIENTRY *dbg_fn)(dbg_cb, const void *);
		dbg_fn f = (dbg_fn) glutGetProcAddress("glDebugMessageCallback");
		struct L { static void APIENTRY cb(GLenum, GLenum type, GLuint, GLenum sev, GLsizei, const char *msg, const void *)
			{ fprintf(stderr, "GL debug: type %x severity %x: %s\n", type, sev, msg); } };
		if (f)
		{
			glEnable(0x92E0);	// GL_DEBUG_OUTPUT
			f(L::cb, NULL);
		}
	}
	prog_pic = compile_program(VS, FS_PICTURE);
#ifdef __APPLE__
	std::string step = intro_step_120();
	prog_step = compile_program(VS, step.c_str());
#else
	prog_step = compile_program(VS, FS_INTRO_STEP);
#endif
	prog_show = compile_program(VS, FS_INTRO_SHOW);
	if (!prog_pic || !prog_step || !prog_show)
		return false;
	std::vector<unsigned int> black((size_t) TEX_W * TEX_H, 0);
	tex = make_texture(TEX_W, TEX_H, &black[0]);
	for (int i = 0; i < 2; i++)
	{
		intro_tex[i] = make_texture(TEX_W, TEX_H, &black[0]);
		p_glGenFramebuffers(1, &intro_fbo[i]);
		p_glBindFramebuffer(GL_FRAMEBUFFER, intro_fbo[i]);
		p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, intro_tex[i], 0);
		if (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
		{
			p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
			return false;
		}
	}
	p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
	return true;
}

static void switch_to_cpu(void *);

void Gl_Screen::draw()
{
	if (failed)
		return;
	if (!ready)
	{
		if (!init())
		{
			failed = true;
			Fl::add_timeout(0.0, switch_to_cpu);
			return;
		}
		ready = true;
	}
	if (vsync_set != (W_VSync ? 1 : 0))
	{
		vsync_set = W_VSync ? 1 : 0;
		swap_interval(vsync_set);
	}
	int pw = pixel_w(), ph = pixel_h();
	double ppu = pixels_per_unit();
	glViewport(0, 0, pw, ph);
	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	glOrtho(0, w(), h(), 0, -1, 1);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	Pic_Rect r = picture_rect(0, 0, w(), h());
	(void) ppu;
	if (Game)
	{
		glEnable(GL_TEXTURE_2D);
		p_glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, tex);
		glPixelStorei(GL_UNPACK_ROW_LENGTH, TEX_W);
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, TEX_W, r.src_h, GL_BGRA, GL_UNSIGNED_BYTE, screen_pixels());
		glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
		if (!(Shaders_Active() && draw_shaders(r)))
		{
			if (r.bx || r.by)
			{
				// the border: the backdrop's colour around the picture
				unsigned int c = border_color();
				p_glUseProgram(0);
				glDisable(GL_TEXTURE_2D);
				glColor3ub((GLubyte) (c >> 16), (GLubyte) (c >> 8), (GLubyte) c);
				glRecti(r.ox, r.oy, r.ox + r.ow, r.oy + r.oh);
				glColor3ub(255, 255, 255);
				glEnable(GL_TEXTURE_2D);
				glBindTexture(GL_TEXTURE_2D, tex);
			}
			p_glUseProgram(prog_pic);
			p_glUniform1i(p_glGetUniformLocation(prog_pic, "tex"), 0);
			p_glUniform1f(p_glGetUniformLocation(prog_pic, "blur"), Fast_Blur ? 1.0f : 0.0f);
			p_glUniform2f(p_glGetUniformLocation(prog_pic, "texel"), 1.0f / TEX_W, 1.0f / TEX_H);
			bool crop = r.cx || r.cy;
			if (crop)
			{
				// 28.12: the TV's crop: only what is shown (the window's pixels, from the bottom)
				double u = pixels_per_unit();
				glEnable(GL_SCISSOR_TEST);
				glScissor((int) (r.ox * u + 0.5), (int) ((h() - r.oy - r.oh) * u + 0.5), (int) (r.ow * u + 0.5), (int) (r.oh * u + 0.5));
			}
			quad((float) r.gx, (float) r.gy, (float) (r.gx + r.gw), (float) (r.gy + r.gh),
				8.0f / TEX_W, 0.0f, (8.0f + r.src_w) / TEX_W, (float) r.src_h / TEX_H);
			if (crop)
				glDisable(GL_SCISSOR_TEST);
		}
		p_glUseProgram(0);
		glDisable(GL_TEXTURE_2D);
	}
	else if (Intro_Style == INTRO_CLASSIC || Intro_Style == INTRO_TV)
		draw_intro(r);
	if (capture_want && Game)
	{
		// 28.12: the picture as shown (the shaders' result, the border, the crop), in the screen's pixels
		capture_want = false;
		int x0 = (int) (r.ox * ppu + 0.5), y0 = (int) (r.oy * ppu + 0.5);
		int x1 = (int) ((r.ox + r.ow) * ppu + 0.5), y1 = (int) ((r.oy + r.oh) * ppu + 0.5);
		if (x0 < 0) x0 = 0;
		if (y0 < 0) y0 = 0;
		if (x1 > pw) x1 = pw;
		if (y1 > ph) y1 = ph;
		capture_w = x1 - x0;
		capture_h = y1 - y0;
		if (capture_w > 0 && capture_h > 0)
		{
			std::vector<unsigned char> up((size_t) capture_w * capture_h * 3);
			glPixelStorei(GL_PACK_ALIGNMENT, 1);
			glReadBuffer(GL_BACK);
			glReadPixels(x0, ph - y1, capture_w, capture_h, GL_RGB, GL_UNSIGNED_BYTE, &up[0]);
			capture_rgb.resize(up.size());
			size_t line = (size_t) capture_w * 3;
			for (int y = 0; y < capture_h; y++)	// OpenGL's lines from the bottom
				memcpy(&capture_rgb[line * y], &up[line * (capture_h - 1 - y)], line);
		}
	}
	// over the picture: the fl_* calls of FLTK on OpenGL
	draw_begin();
	draw_overlays(r);
	draw_end();
}

// the slang shaders: the frame (with Fast Blur) upright into src (the size of the frame), librashader
// from src into out (the size of the picture in pixels), out on the screen. false: drawn as usual
bool Gl_Screen::draw_shaders(const Pic_Rect &r, GLuint from, bool coloured)
{
	// from: the intro effect's texture (320x240 from x 8, shown by prog_show) in place of the frame
	double ppu = pixels_per_unit();
	int ow = (int) (r.ow * ppu + 0.5), oh = (int) (r.oh * ppu + 0.5);
	int tw = r.src_w + 2 * r.bx - 2 * r.cx, th = r.src_h + 2 * r.by - 2 * r.cy;	// 28.12: the frame with its border, cropped
	if (ow < 1 || oh < 1)
		return false;
	if (!src_fbo)
		p_glGenFramebuffers(1, &src_fbo);
	if (src_w != tw || src_h != th)
	{
		if (src_tex)
			glDeleteTextures(1, &src_tex);
		src_w = tw;
		src_h = th;
		src_tex = make_texture(src_w, src_h, NULL);
		p_glBindFramebuffer(GL_FRAMEBUFFER, src_fbo);
		p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, src_tex, 0);
	}
	if (out_w != ow || out_h != oh)
	{
		if (out_tex)
			glDeleteTextures(1, &out_tex);
		out_w = ow;
		out_h = oh;
		out_tex = make_texture(ow, oh, NULL);
	}
	// the frame: the last line at the bottom of src (OpenGL's way up, as librashader expects)
	p_glBindFramebuffer(GL_FRAMEBUFFER, src_fbo);
	glViewport(0, 0, src_w, src_h);
	if (r.bx || r.by || r.cx || r.cy)
	{
		// 28.12: the border in the frame the shaders get, the picture inside it (the same on all four sides); the TV's
		// crop: the picture may reach past the edges
		unsigned int c = border_color();
		glClearColor(((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		glClearColor(0, 0, 0, 1);
		glViewport(r.bx - r.cx, r.by - r.cy, r.src_w, r.src_h);
	}
	glMatrixMode(GL_PROJECTION);
	glPushMatrix();
	glLoadIdentity();
	glOrtho(0, 1, 0, 1, -1, 1);
	if (from)
	{
		glBindTexture(GL_TEXTURE_2D, from);
		p_glUseProgram(prog_show);
		p_glUniform1i(p_glGetUniformLocation(prog_show, "tex"), 0);
		p_glUniform1f(p_glGetUniformLocation(prog_show, "coloured"), coloured ? 1.0f : 0.0f);
	}
	else
	{
		glBindTexture(GL_TEXTURE_2D, tex);
		p_glUseProgram(prog_pic);
		p_glUniform1i(p_glGetUniformLocation(prog_pic, "tex"), 0);
		p_glUniform1f(p_glGetUniformLocation(prog_pic, "blur"), Fast_Blur ? 1.0f : 0.0f);
		p_glUniform2f(p_glGetUniformLocation(prog_pic, "texel"), 1.0f / TEX_W, 1.0f / TEX_H);
	}
	quad(0, 0, 1, 1, 8.0f / TEX_W, (float) r.src_h / TEX_H, (8.0f + r.src_w) / TEX_W, 0.0f);
	glPopMatrix();
	glMatrixMode(GL_MODELVIEW);
	p_glUseProgram(0);
	p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
	// the compatibility profile: fixed-function state that also acts on shaders (FLTK's drawing of
	// text and shapes over OpenGL may leave some of it)
	glDisable(GL_TEXTURE_2D);
	glDisable(GL_ALPHA_TEST);
	glDisable(GL_COLOR_LOGIC_OP);
	glDisable(GL_STENCIL_TEST);
	glDisable(GL_BLEND);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	bool ok = Shaders_Frame(src_tex, src_w, src_h, out_tex, out_w, out_h, shader_frame++, CPU_Mode ? 50.0 : 60.0);
	// librashader leaves its own state: back to ours
	p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
	if (p_glBindVertexArray)
		p_glBindVertexArray(0);
	if (p_glBindSampler)
		p_glBindSampler(0, 0);
	p_glUseProgram(0);
	p_glActiveTexture(GL_TEXTURE0);
	glViewport(0, 0, pixel_w(), pixel_h());
	glDisable(GL_BLEND);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_SCISSOR_TEST);
	glDisable(0x8DB9);	// GL_FRAMEBUFFER_SRGB
	glEnable(GL_TEXTURE_2D);
	if (!ok)
	{
		glBindTexture(GL_TEXTURE_2D, from ? from : tex);
		return false;
	}
	glBindTexture(GL_TEXTURE_2D, out_tex);
	p_glUseProgram(prog_pic);
	p_glUniform1i(p_glGetUniformLocation(prog_pic, "tex"), 0);
	p_glUniform1f(p_glGetUniformLocation(prog_pic, "blur"), 0.0f);
	quad((float) r.ox, (float) r.oy, (float) (r.ox + r.ow), (float) (r.oy + r.oh), 0.0f, 1.0f, 1.0f, 0.0f);
	return true;
}

void Gl_Screen::draw_intro(const Pic_Rect &r)
{
	bool coloured = Effect_Color == 0;
	int m = coloured ? 7 : Effect_Color;
	glEnable(GL_TEXTURE_2D);
	p_glActiveTexture(GL_TEXTURE0);
	static int last_style = INTRO_CLASSIC;
	if (Intro_Style == INTRO_CLASSIC && last_style == INTRO_TV)
		intro_seed.assign((size_t) TEX_W * TEX_H, 0);	// 28.12: Gens' effect from black, not from the noise
	last_style = Intro_Style;
	if (Intro_Style == INTRO_TV)
	{
		// 28.12: the white noise, made by the processor (the same without OpenGL), into the texture as Gens' effect
		coloured = false;
		intro_seed.clear();
		if (intro_step)
		{
			intro_step = false;
			tv_noise_step();
			glBindTexture(GL_TEXTURE_2D, intro_tex[intro_cur]);
			glTexSubImage2D(GL_TEXTURE_2D, 0, 8, 0, 320, 240, GL_BGRA, GL_UNSIGNED_BYTE, tv_noise);
		}
	}
	else if (intro_step)
	{
		intro_step = false;
		int next = intro_cur ^ 1;
		p_glBindFramebuffer(GL_FRAMEBUFFER, intro_fbo[next]);
		glViewport(0, 0, TEX_W, TEX_H);
		glMatrixMode(GL_PROJECTION);
		glPushMatrix();
		glLoadIdentity();
		glOrtho(0, 1, 0, 1, -1, 1);
		glBindTexture(GL_TEXTURE_2D, intro_tex[intro_cur]);
		p_glUseProgram(prog_step);
		p_glUniform1i(p_glGetUniformLocation(prog_step, "prev"), 0);
		p_glUniform2f(p_glGetUniformLocation(prog_step, "size"), (float) TEX_W, (float) TEX_H);
		p_glUniform1f(p_glGetUniformLocation(prog_step, "seed"), (float) (intro_frame++ % 4096));
		p_glUniform1f(p_glGetUniformLocation(prog_step, "coloured"), coloured ? 1.0f : 0.0f);
		p_glUniform3f(p_glGetUniformLocation(prog_step, "mask"), (m & 4) ? 1.0f : 0.0f, (m & 2) ? 1.0f : 0.0f, (m & 1) ? 1.0f : 0.0f);
		quad(0, 0, 1, 1, 0, 0, 1, 1);
		glMatrixMode(GL_PROJECTION);
		glPopMatrix();
		glMatrixMode(GL_MODELVIEW);
		p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glViewport(0, 0, pixel_w(), pixel_h());
		intro_cur = next;
	}
	if (!intro_seed.empty())
	{
		// the last frame of the game closed: the effect goes on from it (its "ghost" fades into the effect,
		// as in Gens.exe, where the effect worked on the screen buffer)
		glBindTexture(GL_TEXTURE_2D, intro_tex[intro_cur]);
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, TEX_W, TEX_H, GL_BGRA, GL_UNSIGNED_BYTE, &intro_seed[0]);
		intro_seed.clear();
	}
	glBindTexture(GL_TEXTURE_2D, intro_tex[intro_cur]);
	p_glUseProgram(prog_show);
	p_glUniform1i(p_glGetUniformLocation(prog_show, "tex"), 0);
	p_glUniform1f(p_glGetUniformLocation(prog_show, "coloured"), coloured ? 1.0f : 0.0f);
	// the whole 320x240 area: the effect has no lines of a frame
	double k = r.k;
	int w = (int) (SCREEN_W * k), h = (int) (SCREEN_H * k);
	int x = (this->w() - w) / 2, y = (this->h() - h) / 2;
	if (Intro_Shaders && Shaders_Active())
	{
		// 28.12: through the slang shaders, as a game's frame of 320x240 (a CRT shader curves the noise too)
		Pic_Rect ir = r;
		ir.src_w = 320;
		ir.src_h = 240;
		ir.bx = ir.by = ir.cx = ir.cy = 0;
		ir.ox = x;
		ir.oy = y;
		ir.ow = w;
		ir.oh = h;
		GLuint from = intro_tex[intro_cur];
		if (draw_shaders(ir, from, coloured))
		{
			p_glUseProgram(0);
			glDisable(GL_TEXTURE_2D);
			return;
		}
		p_glUseProgram(prog_show);
		p_glUniform1i(p_glGetUniformLocation(prog_show, "tex"), 0);
		p_glUniform1f(p_glGetUniformLocation(prog_show, "coloured"), coloured ? 1.0f : 0.0f);
	}
	quad((float) x, (float) y, (float) (x + w), (float) (y + h), 8.0f / TEX_W, 0.0f, 328.0f / TEX_W, 1.0f);
	p_glUseProgram(0);
	glDisable(GL_TEXTURE_2D);
}

// ---------------------------------------------------------------------------------------------------
// the mouse over the picture: a double click switches the full screen (as Gens.exe); the right button opens
// the context menu; in full screen the menu bar shows at the top edge, the pointer hides after 2 seconds
// without moving

static bool pointer_menu;	// a context menu open: the pointer stays

static void hide_pointer(void *)
{
	if (video_parent && Gui_Full_Screen() && !pointer_menu)
		video_parent->cursor(FL_CURSOR_NONE);
}

// the right button's menus (20.12): the pointer shown while open (also when hidden before), the 2 seconds after
void Gui_Pointer_Menu(bool open)
{
	pointer_menu = open;
	Fl::remove_timeout(hide_pointer);
	if (video_parent)
		video_parent->cursor(FL_CURSOR_DEFAULT);
	if (!open && Gui_Full_Screen())
		Fl::add_timeout(2.0, hide_pointer);
}

static int screen_handle(int e)
{
	switch (e)
	{
	case FL_PUSH:
		if (Fl::event_button() == FL_LEFT_MOUSE)
		{
			// a double click of its own: 0.4 s and 4 points apart at most (FLTK on X11 takes up to 1 s)
			static unsigned int last_ms;
			static int last_x, last_y;
			unsigned int now = Core_Time_Ms();
			int x = Fl::event_x_root(), y = Fl::event_y_root();
			bool dbl = last_ms && now - last_ms <= 400 && abs(x - last_x) <= 4 && abs(y - last_y) <= 4;
			last_ms = dbl ? 0 : now;
			last_x = x;
			last_y = y;
			if (dbl)
			{
				Gui_Toggle_Full_Screen();
				return 1;
			}
		}
		if (Fl::event_button() == FL_RIGHT_MOUSE)
		{
			// the context menu of Gens.exe, in a window and in full screen (where the menu bar shows at the
			// top edge: Gui_Full_Screen_Top_Edge)
			if (Debugger_Stopped)
				return 1;	// at a breakpoint: no commands
			Gui_Context_Menu();
			return 1;
		}
		return 1;
	case FL_MOVE:
	case FL_DRAG:
	case FL_ENTER:
		if (video_parent)
			video_parent->cursor(FL_CURSOR_DEFAULT);
		Fl::remove_timeout(hide_pointer);
		if (Gui_Full_Screen())
		{
			Fl::add_timeout(2.0, hide_pointer);
			if (Fl::event_y_root() <= Gui_Main_Window()->y() + 2)
				Gui_Full_Screen_Top_Edge();	// the menu bar at the top of the screen
		}
		return 1;
	}
	return 0;
}

int Cpu_Screen::handle(int e)
{
	int r = screen_handle(e);
	return r ? r : Fl_Widget::handle(e);
}

int Gl_Screen::handle(int e)
{
	// the keys go to the main window (hotkeys, controllers), as from the widget of the processor
	if (e == FL_KEYDOWN || e == FL_KEYUP || e == FL_SHORTCUT || e == FL_FOCUS || e == FL_UNFOCUS)
		return 0;
	// files dropped: the OpenGL picture is a window of its own, where X11 delivers the drop (FLTK sends
	// FL_DND_RELEASE and FL_PASTE to the widget under the mouse): to the main window, which opens them
	if ((e >= FL_DND_ENTER && e <= FL_DND_RELEASE) || e == FL_PASTE)
		return video_parent ? video_parent->handle(e) : 0;
	int r = screen_handle(e);
	return r ? r : Fl_Gl_Window::handle(e);
}

// ---------------------------------------------------------------------------------------------------
// for the window

static bool use_gl(void) { return gl_screen && !gl_screen->failed && gl_screen->visible(); }

static void switch_to_cpu(void *)
{
	if (gl_screen)
		gl_screen->hide();
	if (cpu_screen)
	{
		cpu_screen->resize(area_x, area_y, area_w, area_h);
		cpu_screen->show();
		cpu_screen->redraw();
	}
	Gui_Update_Menu();
}

// the widgets of the picture, made inside the window being built (between begin and end)
void Video_Create(Fl_Window *parent, int X, int Y, int W, int H)
{
	video_parent = parent;
	area_x = X, area_y = Y, area_w = W, area_h = H;
	cpu_screen = new Cpu_Screen(X, Y, W, H);	// added to the parent (its group is the current one)
	// macOS (29.12): in its OpenGL 2.1 (no shaders of librashader there yet; docs/macos-build.md); if it fails, the
	// processor draws (switch_to_cpu)
	if (Video_OpenGL && !Gui_Batch && Fl_Gl_Window::can_do(FL_RGB8 | FL_DOUBLE))
	{
		gl_screen = new Gl_Screen(X, Y, W, H);
		gl_screen->end();	// a window is a group too: the parent is the current group again
		cpu_screen->hide();
	}
}

void Video_Layout(int X, int Y, int W, int H)
{
	area_x = X, area_y = Y, area_w = W, area_h = H;
	if (cpu_screen)
		cpu_screen->resize(X, Y, W, H);
	if (gl_screen)
		gl_screen->resize(X, Y, W, H);
}

void Video_Redraw(void)
{
	if (use_gl())
		gl_screen->redraw();
	else if (cpu_screen)
		cpu_screen->redraw();
}

void Video_Flush(void)
{
	Video_Redraw();
	Fl::flush();
}

bool Video_Uses_OpenGL(void) { return use_gl(); }

// the mouse in the pixels of the game (input.get of Lua: xmouse, ymouse; outside the picture too)
void Video_Mouse(int &x, int &y)
{
	x = y = 0;
	if (!video_parent)
		return;
	int mx, my;
	Fl::get_mouse(mx, my);
	Pic_Rect r = picture_rect(area_x, area_y, area_w, area_h);
	mx -= video_parent->x_root() + r.gx;	// 28.12: the whole picture (with a border or a crop)
	my -= video_parent->y_root() + r.gy;
	int xres = IS_FULL_X_RESOLUTION ? 320 : 256, yres = IS_FULL_Y_RESOLUTION ? 240 : 224;
	x = mx * xres / (r.gw > 0 ? r.gw : 1);
	y = my * yres / (r.gh > 0 ? r.gh : 1);
}

// a game is closed: the intro effect starts from its last frame, in the levels of the effect (5 bits a
// channel coloured, 8 bits tinted)
void Video_Intro_Seed(void)
{
	tv_fade_take();	// 28.12: the TV effect's dissolve
	intro_seed.assign(MD_Screen32, MD_Screen32 + TEX_W * TEX_H);
	if (Effect_Color == 0)
		for (unsigned int &p : intro_seed)
			p &= 0xF8F8F8;
}

// the intro effect when no game runs (Intro_Style 2, Update_Crazy_Effect every 20 ms, as Gens.exe);
// stops with a game, without the focus of Gens64 and without OpenGL
static void intro_tick(void *)
{
	// 24.12: also with another window of Gens64 active (netplay, volume...), not under a modal dialog
	if (!Game && Gui_App_Active() && !Fl::modal())
	{
		if ((Intro_Style == INTRO_CLASSIC || Intro_Style == INTRO_TV) && use_gl())
		{
			gl_screen->intro_step = true;
			gl_screen->redraw();
		}
		else if (Intro_Style == INTRO_TV && cpu_screen && cpu_screen->visible())
		{
			tv_noise_step();	// 28.12: without OpenGL too
			cpu_screen->redraw();
		}
	}
	Fl::repeat_timeout(0.02, intro_tick);
}

void Video_Start_Intro(void)
{
	Fl::remove_timeout(intro_tick);
	Fl::add_timeout(0.02, intro_tick);
}

// the message of Put_Info
static void info_expired(void *) { Video_Redraw(); }

void Gui_Info(const char *text, int ms, bool immediate)
{
	strncpy(info_text, tr(text), sizeof(info_text) - 1);	// a text of the code as it is: in the language of the interface
	info_until = Core_Time_Ms() + ms;
	info_shown = true;
	Fl::remove_timeout(info_expired);
	Fl::add_timeout(ms / 1000.0 + 0.05, info_expired);	// the picture without it when paused
	if (immediate)
		Video_Flush();
}

void Gui_Redraw_Screen(void) { Video_Redraw(); }

// 28.12: the picture as it is shown (the shaders, Fast Blur, the border, the crop, the aspect ratio), without what is
// drawn over it; OpenGL: read after drawing it again; the processor: made the same way as drawn, in the window's units
bool Video_Get_Output(std::vector<unsigned char> &rgb, int &w, int &h)
{
	if (!Game)
		return false;
	if (use_gl())
	{
		capture_rgb.clear();
		capture_want = true;
		gl_screen->redraw();
		gl_screen->flush();
		capture_want = false;
		if (capture_rgb.empty())
			return false;
		rgb.swap(capture_rgb);
		w = capture_w;
		h = capture_h;
		return true;
	}
	if (!cpu_screen)
		return false;
	Pic_Rect r = picture_rect(0, 0, cpu_screen->w(), cpu_screen->h());
	if (r.ow <= 0 || r.oh <= 0)
		return false;
	w = r.ow;
	h = r.oh;
	rgb.resize((size_t) w * h * 3);
	unsigned int bc = (r.bx || r.by) ? border_color() : 0;
	const unsigned int *screen = screen_pixels();
	unsigned char *p = &rgb[0];
	for (int y = 0; y < h; y++)
	{
		int gy = r.oy + y - r.gy;
		for (int x = 0; x < w; x++, p += 3)
		{
			int gx = r.ox + x - r.gx;
			unsigned int c = bc;
			if (gx >= 0 && gx < r.gw && gy >= 0 && gy < r.gh)
				c = screen[336 * (gy * r.src_h / r.gh) + 8 + gx * r.src_w / r.gw];
			p[0] = (unsigned char) (c >> 16);
			p[1] = (unsigned char) (c >> 8);
			p[2] = (unsigned char) c;
		}
	}
	return true;
}

// the picture as it is in MD_Screen32 (no shaders): the lines and width of the frame, for screenshots
bool Video_Get_Frame(std::vector<unsigned char> &rgb, int &w, int &h)
{
	if (!Game)
		return false;
	w = IS_FULL_X_RESOLUTION ? 320 : 256;
	h = VDP_Num_Vis_Lines;
	rgb.resize((size_t) w * h * 3);
	unsigned char *p = &rgb[0];
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++, p += 3)
		{
			unsigned int c = MD_Screen32[336 * y + 8 + x];
			p[0] = (unsigned char) (c >> 16);
			p[1] = (unsigned char) (c >> 8);
			p[2] = (unsigned char) c;
		}
	return true;
}

#if !defined(_WIN32) && !defined(__APPLE__)
// gens64: FLTK's gl_draw.cxx calls gluUnProject (gl_draw() of text, which gens-fltk does not use); this
// copy keeps libGLU out of the needed libraries (not installed on every Linux; linked --as-needed)
extern "C" int gluUnProject(double winx, double winy, double winz, const double model[16], const double proj[16],
	const int viewport[4], double *objx, double *objy, double *objz)
{
	double m[16], inv[16];
	for (int i = 0; i < 4; i++)	// m = proj * model (column-major)
		for (int j = 0; j < 4; j++)
		{
			double s = 0;
			for (int k = 0; k < 4; k++)
				s += proj[k * 4 + j] * model[i * 4 + k];
			m[i * 4 + j] = s;
		}
	// the inverse by cofactors (as Mesa's __gluInvertMatrixd)
	inv[0] = m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
	inv[4] = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
	inv[8] = m[4]*m[9]*m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
	inv[12] = -m[4]*m[9]*m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
	inv[1] = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
	inv[5] = m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
	inv[9] = -m[0]*m[9]*m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
	inv[13] = m[0]*m[9]*m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
	inv[2] = m[1]*m[6]*m[15] - m[1]*m[7]*m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7] - m[13]*m[3]*m[6];
	inv[6] = -m[0]*m[6]*m[15] + m[0]*m[7]*m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7] + m[12]*m[3]*m[6];
	inv[10] = m[0]*m[5]*m[15] - m[0]*m[7]*m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7] - m[12]*m[3]*m[5];
	inv[14] = -m[0]*m[5]*m[14] + m[0]*m[6]*m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6] + m[12]*m[2]*m[5];
	inv[3] = -m[1]*m[6]*m[11] + m[1]*m[7]*m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7] + m[9]*m[3]*m[6];
	inv[7] = m[0]*m[6]*m[11] - m[0]*m[7]*m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7] - m[8]*m[3]*m[6];
	inv[11] = -m[0]*m[5]*m[11] + m[0]*m[7]*m[9] + m[4]*m[1]*m[11] - m[4]*m[3]*m[9] - m[8]*m[1]*m[7] + m[8]*m[3]*m[5];
	inv[15] = m[0]*m[5]*m[10] - m[0]*m[6]*m[9] - m[4]*m[1]*m[10] + m[4]*m[2]*m[9] + m[8]*m[1]*m[6] - m[8]*m[2]*m[5];
	double det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
	if (det == 0)
		return 0;
	double in[4] = { (winx - viewport[0]) / viewport[2] * 2 - 1, (winy - viewport[1]) / viewport[3] * 2 - 1, winz * 2 - 1, 1 };
	double out[4];
	for (int i = 0; i < 4; i++)
		out[i] = (inv[i] * in[0] + inv[4 + i] * in[1] + inv[8 + i] * in[2] + inv[12 + i] * in[3]) / det;
	if (out[3] == 0)
		return 0;
	*objx = out[0] / out[3];
	*objy = out[1] / out[3];
	*objz = out[2] / out[3];
	return 1;
}
#endif
