// gens64: VGM playback in gens-fltk (24.12, in place of GYM). A .vgm / .vgz (gzip) dropped, given on the
// command line or chosen in Sound > Play VGM: the YM2612 and PSG writes of the file at their time (44100 Hz
// samples), into the chips of Gens64 and its sound path (ymfm or the Gens core, as chosen): it sounds as a
// game in Gens64. A game open is closed first; opening a ROM stops it. No pause (as GYM).
// The format: VGM specification (vgmrips / SMS Power); the parser is our own (compared with Game Music Emu,
// MAME's vgmplay.cpp). Mega Drive commands of 1.50-1.71: YM2612 (52 53), PSG (50, 4F ignored), waits
// (61 62 63 7n), the YM2612 PCM data bank (67 type 00, 8n, E0) and the DAC streams (90-95); other chips
// (Sega CD, 32X, a second chip) are skipped. Loops as VGMPlay: the loop played twice, then a fade of 5 s
// at the loop point; no loop: up to the end.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <string>
#include <vector>

#include <FL/Fl.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/fl_utf8.h>

#include "zlib.h"
#include "fltk_gui.h"
#include "gens.h"
#include "core_state.h"
#include "core_host.h"
#include "sound_core.h"
#include "ym2612.h"
#include "psg.h"
#include "ym_audio.h"
#include "psg_audio.h"
#include "Mem_M68k.h"	// CPU_Mode

void Gui_Close_Rom(void);	// fltk_main.cpp

extern char VGM_Dir[1024];	// fltk_options.cpp: [FLTK] VGM path

namespace {

enum { MAX_LOOPS = 2, FADE_MS = 5000, FRAME = 735 };	// 735 samples of 44100 Hz a frame (60 Hz)

struct Stream	// a DAC stream (90-95): data of the bank to a register at its own frequency
{
	bool set, on, loop;
	int port, reg;		// YM2612 port 0 / 1, register (2A)
	int step, base;		// step size, step base (bytes)
	double freq;		// steps a second
	size_t start, count, done;	// data offset, steps to do (0: up to the end of the bank), done
	double next;		// the time of the next step (in samples of the file)
};

std::vector<uint8_t> vgm;	// the file (unpacked)
std::vector<uint8_t> bank;	// YM2612 PCM data (blocks of type 00 one after another)
std::vector<size_t> blocks;	// their offsets in the bank (95)
size_t pos, data_start, loop_pos, bank_pos;
bool has_loop, playing, fading;
int loops;
double now;			// samples of the file played
double wait_until;		// the next command at
double fade_start;		// samples
Stream streams[256];

uint32_t rd32(size_t o) { return o + 4 <= vgm.size() ? vgm[o] | vgm[o + 1] << 8 | vgm[o + 2] << 16 | (uint32_t) vgm[o + 3] << 24 : 0; }

// gzip (.vgz): the header by hand, the data with raw inflate (the zlib here may be 1.1.3)
bool gunzip(const std::vector<uint8_t> &in, std::vector<uint8_t> &out)
{
	if (in.size() < 18 || in[0] != 0x1F || in[1] != 0x8B || in[2] != 8)
		return false;
	int flags = in[3];
	size_t p = 10;
	if (flags & 4)
	{
		if (p + 2 > in.size())
			return false;
		p += 2 + (in[p] | in[p + 1] << 8);
	}
	if (flags & 8)
		while (p < in.size() && in[p++]) {}
	if (flags & 16)
		while (p < in.size() && in[p++]) {}
	if (flags & 2)
		p += 2;
	if (p >= in.size())
		return false;
	size_t n = in.size();
	uint32_t isize = in[n - 4] | in[n - 3] << 8 | in[n - 2] << 16 | (uint32_t) in[n - 1] << 24;
	out.resize(isize > 0 && isize < (256u << 20) ? isize : in.size() * 8);
	z_stream z;
	memset(&z, 0, sizeof(z));
	if (inflateInit2(&z, -MAX_WBITS) != Z_OK)
		return false;
	z.next_in = (Bytef *) &in[p];
	z.avail_in = (uInt) (n - p);
	size_t got = 0;
	int r;
	do
	{
		if (got == out.size())
			out.resize(out.size() * 2);
		z.next_out = (Bytef *) &out[got];
		z.avail_out = (uInt) (out.size() - got);
		r = inflate(&z, Z_NO_FLUSH);
		got = out.size() - z.avail_out;
	}
	while (r == Z_OK && out.size() < (256u << 20));
	inflateEnd(&z);
	out.resize(got);
	return r == Z_STREAM_END;
}

// GD3: the UTF-16 strings as UTF-8 (track, game, author; English first, else Japanese)
std::string gd3_text(void)
{
	size_t o = 0x14 + rd32(0x14);
	if (!rd32(0x14) || o + 12 > vgm.size() || memcmp(&vgm[o], "Gd3 ", 4))
		return "";
	size_t p = o + 12, end = p + rd32(o + 8);
	if (end > vgm.size())
		end = vgm.size();
	std::vector<std::string> s;
	while (p + 1 < end && s.size() < 11)
	{
		std::string t;
		for (;;)
		{
			if (p + 1 >= end)
				break;
			unsigned c = vgm[p] | vgm[p + 1] << 8;
			p += 2;
			if (!c)
				break;
			if (c >= 0xD800 && c < 0xDC00 && p + 1 < end)	// a surrogate pair
			{
				unsigned c2 = vgm[p] | vgm[p + 1] << 8;
				p += 2;
				c = 0x10000 + ((c - 0xD800) << 10) + (c2 - 0xDC00);
			}
			char u[8];
			int k = fl_utf8encode(c, u);
			t.append(u, k);
		}
		s.push_back(t);
	}
	auto pick = [&](size_t i) { return i < s.size() && !s[i].empty() ? s[i] : i + 1 < s.size() ? s[i + 1] : std::string(); };
	std::string track = pick(0), game = pick(2), author = pick(6);
	std::string r = track;
	if (!game.empty())
		r += (r.empty() ? "" : " — ") + game;
	if (!author.empty())
		r += " (" + author + ")";
	return r;
}

void ym_write(int port, int reg, int data)
{
	YM2612_Write(port * 2, reg);
	YM2612_Write(port * 2 + 1, data);
}

// the Gens core's sound up to sample n of the frame (its writes take effect at once): the ymfm cores
// place the writes themselves (Audio_Time_Override)
int rendered;
void render_to(int n)
{
	if (n <= rendered)
		return;
	if (YM_Audio_Core == YM_AUDIO_GENS)
	{
		// the frame is FRAME samples of the file, Seg_Length of the output
		int a = rendered * Seg_Length / FRAME, b = n * Seg_Length / FRAME;
		if (b > a)
		{
			int *buf[2] = { Seg_L + a, Seg_R + a };
			if (YM2612_Enable)
				YM2612_Update(buf, b - a);
			YM2612_DacAndTimers_Update(buf, b - a);	// the DAC of the Gens core
		}
	}
	rendered = n;
}

void stream_step(Stream &s)
{
	size_t i = s.start + s.done * (size_t) s.step + (size_t) s.base;
	if (i >= bank.size() || (s.count && s.done >= s.count))
	{
		if (s.loop && s.done)
		{
			s.done = 0;
			stream_step(s);
			return;
		}
		s.on = false;
		return;
	}
	ym_write(s.port, s.reg, bank[i]);
	s.done++;
}

void stream_start(Stream &s, size_t start, size_t count, bool loop, double t)
{
	s.start = start;
	s.count = count;
	s.done = 0;
	s.loop = loop;
	s.on = s.set && s.freq > 0;
	s.next = t;
}

// the commands up to the time t (samples of the file); false: the end (no loop)
bool run_commands(double frame_t0)
{
	while (playing && wait_until <= now)
	{
		if (pos >= vgm.size())
			return false;
		Audio_Time_Override = (now - frame_t0) / FRAME;
		render_to((int) (now - frame_t0));
		uint8_t c = vgm[pos];
		auto arg = [&](size_t i) -> uint8_t { return pos + i < vgm.size() ? vgm[pos + i] : 0; };
		switch (c)
		{
		case 0x52: ym_write(0, arg(1), arg(2)); pos += 3; break;
		case 0x53: ym_write(1, arg(1), arg(2)); pos += 3; break;
		case 0x50: PSG_Write(arg(1)); pos += 2; break;
		case 0x61: wait_until = now + (arg(1) | arg(2) << 8); pos += 3; break;
		case 0x62: wait_until = now + 735; pos += 1; break;
		case 0x63: wait_until = now + 882; pos += 1; break;
		case 0x66:	// the end
			if (!has_loop)
				return false;
			loops++;
			if (loops >= MAX_LOOPS && !fading)
			{
				fading = true;
				fade_start = now;
			}
			pos = loop_pos;
			break;
		case 0x67:	// a data block: 67 66 tt ssssssss data
		{
			uint8_t type = arg(2);
			uint32_t size = rd32(pos + 3) & 0x7FFFFFFF;
			size_t d = pos + 7;
			if (type == 0x00 && d + size <= vgm.size())
			{
				blocks.push_back(bank.size());
				bank.insert(bank.end(), vgm.begin() + d, vgm.begin() + d + size);
			}
			pos = d + size;
			break;
		}
		case 0x68: pos += 12; break;	// PCM RAM write (other chips)
		case 0xE0: bank_pos = rd32(pos + 1); pos += 5; break;
		case 0x90:	// stream setup: ss tt pp cc
		{
			Stream &s = streams[arg(1)];
			s.set = (arg(2) & 0x7F) == 0x02 && !(arg(2) & 0x80);	// the YM2612 (not a second one)
			s.port = arg(3) & 1;
			s.reg = arg(4);
			pos += 5;
			break;
		}
		case 0x91: { Stream &s = streams[arg(1)]; s.step = arg(3) ? arg(3) : 1; s.base = arg(4); pos += 5; break; }	// ss dd ll bb
		case 0x92: streams[arg(1)].freq = rd32(pos + 2); pos += 6; break;
		case 0x93:	// ss aaaaaaaa mm llllllll
		{
			Stream &s = streams[arg(1)];
			uint32_t a = rd32(pos + 2), l = rd32(pos + 7);
			int mode = arg(6);
			size_t start = a == 0xFFFFFFFF ? s.start : a, count = 0;
			if ((mode & 3) == 1)
				count = l;
			else if ((mode & 3) == 2)
				count = (size_t) (l / 1000.0 * s.freq);
			stream_start(s, start, count, (mode & 0x80) != 0, now);
			pos += 11;
			break;
		}
		case 0x94:
			if (arg(1) == 0xFF)
				for (Stream &s : streams)
					s.on = false;
			else
				streams[arg(1)].on = false;
			pos += 2;
			break;
		case 0x95:	// ss bbbb ff: a block of the bank
		{
			Stream &s = streams[arg(1)];
			unsigned b = arg(2) | arg(3) << 8;
			if (b < blocks.size())
			{
				size_t end = b + 1 < blocks.size() ? blocks[b + 1] : bank.size();
				stream_start(s, blocks[b], (end - blocks[b]) / (s.step ? s.step : 1), (arg(4) & 1) != 0, now);
			}
			pos += 5;
			break;
		}
		default:
			if (c >= 0x70 && c <= 0x7F)
			{
				wait_until = now + (c & 15) + 1;
				pos += 1;
			}
			else if (c >= 0x80 && c <= 0x8F)	// the bank to the DAC, then wait n
			{
				if (bank_pos < bank.size())
					ym_write(0, 0x2A, bank[bank_pos]);
				bank_pos++;
				wait_until = now + (c & 15);
				pos += 1;
			}
			else if (c >= 0x30 && c <= 0x3F) pos += 2;	// a second PSG
			else if (c == 0x4F) pos += 2;			// Game Gear stereo
			else if (c >= 0x40 && c <= 0x4E) pos += 3;
			else if (c >= 0x51 && c <= 0x5F) pos += 3;	// other chips
			else if (c >= 0xA0 && c <= 0xBF) pos += 3;
			else if (c >= 0xC0 && c <= 0xDF) pos += 4;
			else if (c >= 0xE1) pos += 5;
			else
				return false;	// unknown: the end
			break;
		}
	}
	return true;
}

// a frame: FRAME samples of the file, the commands and the streams at their samples
bool vgm_frame(void)
{
	double t0 = now, t1 = now + FRAME;
	rendered = 0;
	bool ok = true;
	while (ok && now < t1)
	{
		ok = run_commands(t0);
		if (!ok)
			break;
		// the next event: a command or a stream step
		double next = wait_until;
		for (Stream &s : streams)
			if (s.on && s.next < next)
				next = s.next;
		if (next > t1)
			next = t1;
		if (next > now)
			now = next;
		for (Stream &s : streams)
			while (s.on && s.next <= now)
			{
				Audio_Time_Override = (s.next - t0) / FRAME;
				render_to((int) (s.next - t0));
				stream_step(s);
				s.next += 44100.0 / s.freq;
			}
	}
	render_to(FRAME);
	Audio_Time_Override = -1;
	YM_Audio_Frame(Seg_L, Seg_R, Seg_Length, 1);
	PSG_Audio_Frame(Seg_L, Seg_R, Seg_Length, 1);
	if (fading)
	{
		// linear over FADE_MS from the fade's start; done: the end
		for (int i = 0; i < Seg_Length; i++)
		{
			double t = (t0 + (double) i * FRAME / Seg_Length - fade_start) / (44100.0 * FADE_MS / 1000);
			double g = t <= 0 ? 1 : t >= 1 ? 0 : 1 - t;
			Seg_L[i] = (int) (Seg_L[i] * g);
			Seg_R[i] = (int) (Seg_R[i] * g);
		}
		if (t1 - fade_start >= 44100.0 * FADE_MS / 1000)
			ok = false;
	}
	Sound_Out_Frame(true);
	return ok;
}

} // namespace

bool Gui_Vgm_Playing(void) { return playing; }

void Gui_Stop_Vgm(bool quiet)
{
	if (!playing)
		return;
	playing = false;
	vgm.clear();
	bank.clear();
	blocks.clear();
	Audio_Time_Override = -1;
	Sound_Out_Clear();
	if (!quiet)
		Core_Info("VGM stopped");
	Gui_Update_Menu();
}

static bool read_file(const char *name, std::vector<uint8_t> &data)
{
	FILE *f = fl_fopen(name, "rb");
	if (!f)
		return false;
	uint8_t buf[65536];
	size_t n;
	data.clear();
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		data.insert(data.end(), buf, buf + n);
	fclose(f);
	return true;
}

// a file (unpacked from an archive by Gui_Open_File): its game closed, played
void Gui_Play_Vgm(const char *file)
{
	if (Netplay_Active())
	{
		Core_Info(tr("No VGM in netplay"));
		return;
	}
	if (!Sound_Enable || !Sound_Out_Active())
	{
		Core_Info(tr("VGM: the sound is off"));
		return;
	}
	std::vector<uint8_t> raw, data;
	if (!read_file(file, raw))
	{
		Core_Info(tr_fmt("VGM file not read: %s", file).c_str());
		return;
	}
	if (raw.size() >= 2 && raw[0] == 0x1F && raw[1] == 0x8B)
	{
		if (!gunzip(raw, data))
		{
			Core_Info(tr_fmt("VGM file not read: %s", file).c_str());
			return;
		}
	}
	else
		data.swap(raw);
	if (data.size() < 0x40 || memcmp(&data[0], "Vgm ", 4))
	{
		Core_Info(tr_fmt("Not a VGM file: %s", file).c_str());
		return;
	}
	if (Game)
		Gui_Close_Rom();	// as another ROM opened (its SRAM saved)
	Gui_Stop_Vgm(true);
	vgm.swap(data);
	uint32_t version = rd32(8);
	uint32_t sn_clock = rd32(0x0C) & 0x3FFFFFFF;
	uint32_t ym_clock = version >= 0x110 ? rd32(0x2C) & 0x3FFFFFFF : rd32(0x10) & 0x3FFFFFFF;
	if (!sn_clock && !ym_clock)
	{
		vgm.clear();
		Core_Info(tr("This VGM has no YM2612 / PSG music (another system)"));
		return;
	}
	data_start = version >= 0x150 && rd32(0x34) ? 0x34 + rd32(0x34) : 0x40;
	has_loop = rd32(0x1C) != 0;
	loop_pos = has_loop ? 0x1C + rd32(0x1C) : data_start;
	pos = data_start;
	bank.clear();
	blocks.clear();
	bank_pos = 0;
	memset(streams, 0, sizeof(streams));
	now = wait_until = 0;
	loops = 0;
	fading = false;
	CPU_Mode = 0;	// 60 frames a second: FRAME samples of the file a frame
	Sound_Set_Tables();
	YM2612_Init(ym_clock ? (int) ym_clock : CLOCK_NTSC / 7, Sound_Rate, YM2612_Improv);
	PSG_Init(sn_clock ? (int) sn_clock : CLOCK_NTSC / 15, Sound_Rate);
	Sound_Out_Clear();
	playing = true;
	std::string t = gd3_text();
	if (t.empty())
	{
		const char *s = strrchr(file, '/');
		t = s ? s + 1 : file;
	}
	Core_Info(t.c_str());
	Gui_Update_Menu();
}

// Sound > Play VGM: a file (or an archive: Gui_Open_File asks which file of it)
void Gui_Choose_Vgm(void)
{
	Fl_Native_File_Chooser fc;
	fc.title(tr("Play VGM"));
	fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
	fc.filter(tr_filter("VGM files\t*.{vgm,vgz,zip,7z}\nAll files\t*").c_str());
	Gui_Chooser_Start(fc, VGM_Dir, NULL);
	if (fc.show() != 0)
		return;
	Gui_Open_File(fc.filename());
}

// the main loop without a game: frames while the sound queue is short
void Gui_Vgm_Step(void)
{
	if (!playing)
		return;
	if (Game || !Sound_Out_Active())
	{
		Gui_Stop_Vgm(true);
		return;
	}
	while (playing && Sound_Out_Queued_Frames() < 3.0)
		if (!vgm_frame())
		{
			Gui_Stop_Vgm(false);
			return;
		}
}
