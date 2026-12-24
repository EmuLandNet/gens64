// gens64: recording the game in gens-fltk: video (Tools > AVI of Gens.exe), WAV and GYM dumps (Sound menu).
//
// Gens.exe wrote its AVI through Video for Windows (win32/AVIWrite.cpp, scrshot.cpp: any codec installed in
// Windows, 24-bit frames of MD_Screen, the sound of the frame, files split near 2 GB). gens-fltk writes the
// files itself, with no codecs of the system:
//   - AVI, ZMBV: the lossless codec of DOSBox for emulators (zlib over the changes from the last frame),
//     read by ffmpeg, VLC, VirtualDub, ...; the pixels are exact;
//   - AVI, uncompressed: 24-bit frames (DIB), exact as well, large (about 13 MB a second);
//   - PNG frames + WAV: a file for each frame (<name>_000000.png) and the sound beside them;
//   - MP4 (H.264 + AAC) and MKV (FFV1 + FLAC, lossless) through ffmpeg, which must be installed: the frames
//     go to it as an uncompressed AVI through a pipe.
// The AVI files are OpenDML (AVI 2.0): no limit of size, no splitting.
//
// The frame is the one the core drew (MD_Screen32), with the drawing of Lua scripts (taken after
// LUACALL_AFTEREMULATIONGUI, as Gens.exe took it when the frame was shown), without the messages and
// counters of the window. Every frame emulated is recorded (Clean AVI of Gens.exe: no frame skip while
// recording), at 60 or 50 frames a second, with the sound of the frame (Seg_Length samples a frame: the
// sound stays in step for any length).
// The size of the video: 320 x 224 (NTSC) or 320 x 240 (PAL); a smaller picture (256 wide, 224 lines of a
// PAL game) is centred in black borders. Or, with "New file when the resolution changes", the size of the
// picture itself, and a new file (<name>_002.avi, ...) when it changes.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#else
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#endif

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/Fl_PNG_Image.H>
#include <FL/fl_ask.H>
#include <FL/fl_utf8.h>

#include "zlib.h"
#include "fltk_gui.h"
#include "gens.h"
#include "core_state.h"
#include "core_host.h"
#include "core_config.h"
#include "vdp_rend.h"
#include "vdp_io.h"
#include "Mem_M68k.h"
#include "Rom.h"
#include "movie.h"
#include "sound_core.h"
#include "ym2612.h"
#include "psg.h"
#include "ym_audio.h"
#include "psg_audio.h"

int Sound_Frame_Pcm(short *out, int channels);	// fltk_sound.cpp
extern char Dump_Dir[1024], Dump_GYM_Dir[1024];	// fltk_options.cpp

// ---------------------------------------------------------------------------------------------------
// the settings ([Record] of gens.cfg)

enum { FMT_ZMBV, FMT_RAW, FMT_PNG, FMT_MP4, FMT_MKV, FMT_COUNT };
static const char *fmt_names[FMT_COUNT] = { "AVI, ZMBV (lossless, compressed)", "AVI, uncompressed",
	"PNG frames + WAV", "MP4, H.264 + AAC (ffmpeg)", "MKV, FFV1 + FLAC, lossless (ffmpeg)" };
static const char *fmt_ext[FMT_COUNT] = { "avi", "avi", "png", "mp4", "mkv" };

static int Rec_Format = FMT_ZMBV;
static int Rec_Sound = 1;		// Add sound to AVI
static int Rec_Wait_Movie = 0;		// Sync AVI with movie: frames only while a movie plays (or has ended)
static int Rec_Split_Res = 0;		// a new file when the resolution changes (the video at its size)
static int Rec_Ask = 0;			// ask where to save (otherwise <ROM>_NNN.<ext> in the video folder)
extern char Video_Dir[1024];		// fltk_options.cpp
static int Rec_Scale = 2;		// MP4: the picture times 1-4 (nearest neighbour)
static char Rec_FFmpeg[1024];		// the ffmpeg program; empty: searched in PATH

static bool needs_ffmpeg(int f) { return f == FMT_MP4 || f == FMT_MKV; }

void Record_Load_Config(void)
{
	Rec_Format = Ini_Get_Int("Record", "Format", FMT_ZMBV);
	if (Rec_Format < 0 || Rec_Format >= FMT_COUNT)
		Rec_Format = FMT_ZMBV;
	Rec_Sound = Ini_Get_Int("Record", "Sound", 1) != 0;
	Rec_Wait_Movie = Ini_Get_Int("Record", "Sync With Movie", 0) != 0;
	Rec_Split_Res = Ini_Get_Int("Record", "Split On Resolution", 0) != 0;
	Rec_Ask = Ini_Get_Int("Record", "Ask Where", 0) != 0;
	Rec_Scale = Ini_Get_Int("Record", "MP4 Scale", 2);
	if (Rec_Scale < 1 || Rec_Scale > 4)
		Rec_Scale = 2;
	Ini_Get_String("Record", "FFmpeg", "", Rec_FFmpeg, sizeof(Rec_FFmpeg));
}

void Record_Save_Config(void (*set)(const char *section, const char *key, const char *value))
{
	char v[16];
	sprintf(v, "%d", Rec_Format); set("Record", "Format", v);
	sprintf(v, "%d", Rec_Sound); set("Record", "Sound", v);
	sprintf(v, "%d", Rec_Wait_Movie); set("Record", "Sync With Movie", v);
	sprintf(v, "%d", Rec_Split_Res); set("Record", "Split On Resolution", v);
	sprintf(v, "%d", Rec_Ask); set("Record", "Ask Where", v);
	sprintf(v, "%d", Rec_Scale); set("Record", "MP4 Scale", v);
	set("Record", "FFmpeg", Rec_FFmpeg);
}

// ---------------------------------------------------------------------------------------------------
// files

static bool file_exists(const char *path)
{
	FILE *f = fl_fopen(path, "rb");
	if (f)
		fclose(f);
	return f != NULL;
}

// <dir><base>_000.<ext>, the first number not taken (Start_GYM_Dump)
static bool numbered_name(char *out, size_t size, const char *dir, const char *base, const char *ext)
{
	for (int n = 0; n < 100000; n++)
	{
		snprintf(out, size, "%s%s_%03d.%s", dir, base, n, ext);
		if (!file_exists(out))
			return true;
	}
	return false;
}

// name.ext -> name_002.ext (part 2 and later)
static std::string part_name(const char *name, int part)
{
	if (part <= 1)
		return name;
	std::string s = name;
	size_t slash = s.find_last_of("/\\");
	size_t dot = s.find_last_of('.');
	if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
		dot = s.size();
	char num[16];
	sprintf(num, "_%03d", part);
	return s.substr(0, dot) + num + s.substr(dot);
}

// a file written in order, its position kept (pipes cannot tell it), places patched when seekable
class Out_File
{
public:
	FILE *f = NULL;
	uint64_t pos = 0;
	bool seekable = true;
	bool failed = false;

	bool open(const char *path)
	{
		f = fl_fopen(path, "wb");
		pos = 0;
		seekable = true;
		failed = f == NULL;
		return f != NULL;
	}
	void attach(FILE *pipe)	// ffmpeg's standard input
	{
		f = pipe;
		pos = 0;
		seekable = false;
		failed = false;
	}
	void bytes(const void *p, size_t n)
	{
		if (!f || failed || !n)
			return;
		if (fwrite(p, 1, n, f) != n)
			failed = true;
		pos += n;
	}
	void u8(unsigned v) { unsigned char b = (unsigned char) v; bytes(&b, 1); }
	void u16(unsigned v) { unsigned char b[2] = { (unsigned char) v, (unsigned char) (v >> 8) }; bytes(b, 2); }
	void u32(uint32_t v)
	{
		unsigned char b[4] = { (unsigned char) v, (unsigned char) (v >> 8), (unsigned char) (v >> 16), (unsigned char) (v >> 24) };
		bytes(b, 4);
	}
	void u64(uint64_t v) { u32((uint32_t) v); u32((uint32_t) (v >> 32)); }
	void fcc(const char *s) { bytes(s, 4); }
	void zeros(size_t n) { static const char z[256] = {0}; while (n) { size_t k = n < 256 ? n : 256; bytes(z, k); n -= k; } }
	// a 32-bit value written before (seekable files only)
	void patch32(uint64_t at, uint32_t v)
	{
		if (!f || failed || !seekable)
			return;
		unsigned char b[4] = { (unsigned char) v, (unsigned char) (v >> 8), (unsigned char) (v >> 16), (unsigned char) (v >> 24) };
#ifdef _WIN32
		_fseeki64(f, (long long) at, SEEK_SET);
#else
		fseeko(f, (off_t) at, SEEK_SET);
#endif
		if (fwrite(b, 1, 4, f) != 4)
			failed = true;
#ifdef _WIN32
		_fseeki64(f, (long long) pos, SEEK_SET);
#else
		fseeko(f, (off_t) pos, SEEK_SET);
#endif
	}
	void patch64(uint64_t at, uint64_t v) { patch32(at, (uint32_t) v); patch32(at + 4, (uint32_t) (v >> 32)); }
	bool close()	// false: an error
	{
		bool ok = !failed;
		if (f && seekable && fclose(f) != 0)
			ok = false;
		f = NULL;
		return ok;
	}
};

// ---------------------------------------------------------------------------------------------------
// ZMBV (DOSBox's Zip Motion Blocks Video, src/libs/zmbv/zmbv.cpp), 32 bits a pixel, blocks of 16 x 16,
// no motion search (the vector of every block is 0, 0): a key frame (the whole picture) every 300 frames,
// otherwise the blocks that changed, XOR the last frame. zlib runs across the frames, reset at a key frame.

class Zmbv
{
	int w = 0, h = 0, count = 0;
	std::vector<uint32_t> prev;
	std::vector<unsigned char> work;
	z_stream z;
	bool z_ok = false;
public:
	std::vector<unsigned char> out;
	bool key = false;

	bool init(int W, int H)
	{
		w = W;
		h = H;
		count = 0;
		prev.assign((size_t) w * h, 0);
		memset(&z, 0, sizeof(z));
		z_ok = deflateInit(&z, 4) == Z_OK;
		return z_ok;
	}
	~Zmbv() { if (z_ok) deflateEnd(&z); }

	void encode(const uint32_t *cur)
	{
		key = count++ % 300 == 0;
		out.clear();
		work.clear();
		if (key)
		{
			// flags (key frame), version 0.1, zlib, 32 bits, 16 x 16 blocks
			static const unsigned char head[7] = { 1, 0, 1, 1, 8, 16, 16 };
			out.assign(head, head + 7);
			work.resize((size_t) w * h * 4);
			for (size_t i = 0; i < (size_t) w * h; i++)
			{
				uint32_t c = cur[i];	// 0x00RRGGBB, little-endian: B G R 0
				work[i * 4] = (unsigned char) c;
				work[i * 4 + 1] = (unsigned char) (c >> 8);
				work[i * 4 + 2] = (unsigned char) (c >> 16);
				work[i * 4 + 3] = 0;
			}
			deflateReset(&z);
		}
		else
		{
			out.push_back(0);
			int bx = (w + 15) / 16, by = (h + 15) / 16;
			size_t vec = ((size_t) bx * by * 2 + 3) & ~(size_t) 3;
			work.assign(vec, 0);
			int b = 0;
			for (int y = 0; y < h; y += 16)
				for (int x = 0; x < w; x += 16, b++)
				{
					int bw = w - x < 16 ? w - x : 16, bh = h - y < 16 ? h - y : 16;
					bool changed = false;
					for (int j = 0; j < bh && !changed; j++)
						changed = memcmp(&cur[(size_t) (y + j) * w + x], &prev[(size_t) (y + j) * w + x], bw * 4) != 0;
					if (!changed)
						continue;
					work[b * 2] = 1;	// vector 0, 0 and the XOR data
					for (int j = 0; j < bh; j++)
						for (int i = 0; i < bw; i++)
						{
							size_t k = (size_t) (y + j) * w + x + i;
							uint32_t d = cur[k] ^ prev[k];
							work.push_back((unsigned char) d);
							work.push_back((unsigned char) (d >> 8));
							work.push_back((unsigned char) (d >> 16));
							work.push_back((unsigned char) (d >> 24));
						}
				}
		}
		size_t start = out.size();
		out.resize(start + work.size() + work.size() / 100 + 1024);
		z.next_in = work.empty() ? NULL : &work[0];
		z.avail_in = (uInt) work.size();
		for (;;)
		{
			z.next_out = &out[start];
			z.avail_out = (uInt) (out.size() - start);
			deflate(&z, Z_SYNC_FLUSH);
			start = out.size() - z.avail_out;
			if (z.avail_out != 0)
				break;
			out.resize(out.size() * 2);
		}
		out.resize(start);
		memcpy(&prev[0], cur, (size_t) w * h * 4);
	}
};

// ---------------------------------------------------------------------------------------------------
// AVI: OpenDML (AVI 2.0) to a file (RIFF 'AVI ' with idx1, then RIFF 'AVIX' parts of up to 1 GB, the
// standard indexes ix00 / ix01 and a super index indx for each stream), or a plain stream without
// indexes to a pipe (ffmpeg reads it as it comes).

static const int SUPER_ENTRIES = 1024;		// parts of 1 GB: 1 TB
static const uint64_t PART_LIMIT = 1000ull << 20;

class Avi_Out
{
	struct Entry { uint64_t pos; uint32_t size; bool key; };	// pos: of the data (after the chunk header)
	struct Super { uint64_t pos; uint32_t size, duration; };

	Out_File o;
	int W = 0, H = 0, fps = 60, channels = 0, rate = 0;
	bool zmbv = false;
	Zmbv enc;
	std::vector<unsigned char> raw;
	// patched at the end
	uint64_t riff_size_at = 0, movi_size_at = 0, riff_start = 0, movi_fcc = 0;
	uint64_t avih_frames_at = 0, vlen_at = 0, alen_at = 0, vindx_at = 0, aindx_at = 0, dmlh_at = 0;
	std::vector<Entry> vpart, apart;		// the chunks of this RIFF part
	std::vector<std::pair<int, Entry> > idx1;	// the first part: both streams in order
	std::vector<Super> vsuper, asuper;
	bool first_part = true;
	uint32_t first_frames = 0;
public:
	uint64_t frames = 0, samples = 0;

	bool open(const char *path, FILE *pipe, int w, int h, int fps_, bool zmbv_, int rate_, int channels_)
	{
		W = w; H = h; fps = fps_; zmbv = zmbv_; rate = rate_; channels = channels_;
		frames = samples = 0;
		if (pipe)
			o.attach(pipe);
		else if (!o.open(path))
			return false;
		if (zmbv && !enc.init(W, H))
			return false;
		header();
		return !o.failed;
	}

	uint64_t size() const { return o.pos; }

	bool video(const uint32_t *canvas)
	{
		if (o.seekable && o.pos - riff_start > PART_LIMIT)
			new_part();
		if (zmbv)
		{
			enc.encode(canvas);
			chunk(0, "00dc", &enc.out[0], enc.out.size(), enc.key);
		}
		else
		{
			// 24-bit DIB: B G R, the lines from the bottom
			raw.resize((size_t) W * H * 3);
			unsigned char *d = &raw[0];
			for (int y = H - 1; y >= 0; y--)
				for (int x = 0; x < W; x++)
				{
					uint32_t c = canvas[(size_t) y * W + x];
					*d++ = (unsigned char) c;
					*d++ = (unsigned char) (c >> 8);
					*d++ = (unsigned char) (c >> 16);
				}
			chunk(0, "00db", &raw[0], raw.size(), true);
		}
		frames++;
		return !o.failed;
	}

	bool audio(const short *pcm, int n)
	{
		if (!channels || n <= 0)
			return !o.failed;
		chunk(1, "01wb", pcm, (size_t) n * channels * 2, true);
		samples += n;
		return !o.failed;
	}

	bool close()
	{
		if (o.seekable && o.f)
		{
			end_part();
			o.patch32(avih_frames_at, first_frames);
			o.patch32(dmlh_at, (uint32_t) frames);
			o.patch32(vlen_at, (uint32_t) frames);
			if (channels)
				o.patch32(alen_at, (uint32_t) samples);
			super_index(vindx_at, vsuper);
			if (channels)
				super_index(aindx_at, asuper);
		}
		return o.close();
	}

private:
	void chunk(int stream, const char *id, const void *data, size_t n, bool key)
	{
		uint64_t at = o.pos;
		o.fcc(id);
		o.u32((uint32_t) n);
		Entry e = { o.pos, (uint32_t) n, key };
		o.bytes(data, n);
		if (n & 1)
			o.u8(0);
		if (!o.seekable)
			return;
		(stream ? apart : vpart).push_back(e);
		if (first_part)
		{
			Entry i1 = { at - movi_fcc, (uint32_t) n, key };
			idx1.push_back(std::make_pair(stream, i1));
		}
	}

	uint64_t list(const char *type)	// LIST <size> <type>: the place of the size
	{
		o.fcc("LIST");
		uint64_t at = o.pos;
		o.u32(0);
		o.fcc(type);
		return at;
	}
	void end_list(uint64_t at) { o.patch32(at, (uint32_t) (o.pos - at - 4)); }

	uint64_t indx(const char *id)
	{
		o.fcc("indx");
		o.u32(24 + 16 * SUPER_ENTRIES);
		uint64_t at = o.pos;
		o.u16(4);		// wLongsPerEntry
		o.u8(0);		// bIndexSubType
		o.u8(0);		// bIndexType: AVI_INDEX_OF_INDEXES
		o.u32(0);		// nEntriesInUse
		o.fcc(id);
		o.zeros(12 + 16 * SUPER_ENTRIES);
		return at;
	}

	void header()
	{
		int block = channels * 2;
		o.fcc("RIFF");
		riff_size_at = o.pos;
		o.u32(0);
		o.fcc("AVI ");
		uint64_t hdrl = list("hdrl");
		o.fcc("avih");
		o.u32(56);
		o.u32(1000000 / fps);
		o.u32(0);
		o.u32(0);
		o.u32(o.seekable ? 0x110 : 0x100);	// AVIF_HASINDEX, AVIF_ISINTERLEAVED
		avih_frames_at = o.pos;
		o.u32(0);
		o.u32(0);
		o.u32(channels ? 2 : 1);
		o.u32(1 << 20);
		o.u32(W);
		o.u32(H);
		o.zeros(16);

		uint64_t strl = list("strl");
		o.fcc("strh");
		o.u32(56);
		o.fcc("vids");
		o.fcc(zmbv ? "ZMBV" : "DIB ");
		o.u32(0);
		o.u16(0);
		o.u16(0);
		o.u32(0);
		o.u32(1);		// dwScale
		o.u32(fps);		// dwRate
		o.u32(0);
		vlen_at = o.pos;
		o.u32(0);
		o.u32(W * H * 4);
		o.u32(0xFFFFFFFF);
		o.u32(0);
		o.u16(0); o.u16(0); o.u16(W); o.u16(H);
		o.fcc("strf");
		o.u32(40);
		o.u32(40);
		o.u32(W);
		o.u32(H);		// bottom-up DIB; ZMBV goes from the top whatever this says
		o.u16(1);
		o.u16(24);
		o.fcc(zmbv ? "ZMBV" : "\0\0\0\0");
		o.u32(W * H * (zmbv ? 4 : 3));
		o.zeros(16);
		if (o.seekable)
			vindx_at = indx(zmbv ? "00dc" : "00db");
		end_list(strl);

		if (channels)
		{
			strl = list("strl");
			o.fcc("strh");
			o.u32(56);
			o.fcc("auds");
			o.u32(0);
			o.u32(0);
			o.u16(0);
			o.u16(0);
			o.u32(0);
			o.u32(block);		// dwScale
			o.u32(rate * block);	// dwRate
			o.u32(0);
			alen_at = o.pos;
			o.u32(0);
			o.u32(rate * block);
			o.u32(0xFFFFFFFF);
			o.u32(block);		// dwSampleSize
			o.zeros(8);
			o.fcc("strf");
			o.u32(18);
			o.u16(1);		// WAVE_FORMAT_PCM
			o.u16(channels);
			o.u32(rate);
			o.u32(rate * block);
			o.u16(block);
			o.u16(16);
			o.u16(0);
			if (o.seekable)
				aindx_at = indx("01wb");
			end_list(strl);
		}
		if (o.seekable)
		{
			uint64_t odml = list("odml");
			o.fcc("dmlh");
			o.u32(248);
			dmlh_at = o.pos;
			o.zeros(248);
			end_list(odml);
		}
		end_list(hdrl);
		riff_start = 0;
		movi_size_at = list("movi");
		movi_fcc = movi_size_at + 4;
	}

	// the standard index of a stream in this part (inside its movi), its entry in the super index
	void std_index(const char *fcc, const char *id, std::vector<Entry> &e, std::vector<Super> &sup, bool audio)
	{
		if (e.empty())
			return;
		uint64_t at = o.pos;
		uint32_t cb = 24 + 8 * (uint32_t) e.size();
		o.fcc(fcc);
		o.u32(cb);
		o.u16(2);
		o.u8(0);
		o.u8(1);		// AVI_INDEX_OF_CHUNKS
		o.u32((uint32_t) e.size());
		o.fcc(id);
		o.u64(riff_start);	// qwBaseOffset
		o.u32(0);
		uint32_t duration = 0;
		for (size_t i = 0; i < e.size(); i++)
		{
			o.u32((uint32_t) (e[i].pos - riff_start));
			o.u32(e[i].size | (e[i].key ? 0 : 0x80000000u));
			duration += audio ? e[i].size / (channels * 2) : 1;
		}
		Super s = { at, cb + 8, duration };
		sup.push_back(s);
		e.clear();
	}

	void end_part()
	{
		uint32_t part_frames = (uint32_t) vpart.size();
		std_index("ix00", zmbv ? "00dc" : "00db", vpart, vsuper, false);
		if (channels)
			std_index("ix01", "01wb", apart, asuper, true);
		end_list(movi_size_at);
		if (first_part)
		{
			first_frames = part_frames;
			o.fcc("idx1");
			o.u32((uint32_t) idx1.size() * 16);
			for (size_t i = 0; i < idx1.size(); i++)
			{
				const char *id = idx1[i].first ? "01wb" : zmbv ? "00dc" : "00db";
				o.fcc(id);
				o.u32(idx1[i].second.key ? 0x10 : 0);	// AVIIF_KEYFRAME
				o.u32((uint32_t) idx1[i].second.pos);
				o.u32(idx1[i].second.size);
			}
			idx1.clear();
		}
		o.patch32(riff_size_at, (uint32_t) (o.pos - riff_size_at - 4));
		first_part = false;
	}

	void new_part()
	{
		end_part();
		riff_start = o.pos;
		o.fcc("RIFF");
		riff_size_at = o.pos;
		o.u32(0);
		o.fcc("AVIX");
		movi_size_at = list("movi");
		movi_fcc = movi_size_at + 4;
	}

	void super_index(uint64_t at, const std::vector<Super> &s)
	{
		size_t n = s.size() < (size_t) SUPER_ENTRIES ? s.size() : (size_t) SUPER_ENTRIES;
		o.patch32(at + 4, (uint32_t) n);
		for (size_t i = 0; i < n; i++)
		{
			uint64_t e = at + 24 + 16 * i;
			o.patch64(e, s[i].pos);
			o.patch32(e + 8, s[i].size);
			o.patch32(e + 12, s[i].duration);
		}
	}
};

// ---------------------------------------------------------------------------------------------------
// WAV (16-bit PCM): the WAV dump, the sound of PNG frames

class Wav_Out
{
	Out_File o;
	uint64_t data_at = 0;
public:
	bool open(const char *path, int rate, int channels)
	{
		if (!o.open(path))
			return false;
		int block = channels * 2;
		o.fcc("RIFF");
		o.u32(0);
		o.fcc("WAVE");
		o.fcc("fmt ");
		o.u32(16);
		o.u16(1);
		o.u16(channels);
		o.u32(rate);
		o.u32(rate * block);
		o.u16(block);
		o.u16(16);
		o.fcc("data");
		data_at = o.pos;
		o.u32(0);
		return !o.failed;
	}
	bool write(const short *pcm, int n, int channels) { o.bytes(pcm, (size_t) n * channels * 2); return !o.failed; }
	bool close()
	{
		if (!o.f)
			return true;
		uint64_t data = o.pos - data_at - 4;
		if (data & 1)
			o.u8(0);
		o.patch32(4, (uint32_t) (o.pos - 8 > 0xFFFFFFFFull ? 0xFFFFFFFFull : o.pos - 8));
		o.patch32(data_at, (uint32_t) (data > 0xFFFFFFFFull ? 0xFFFFFFFFull : data));
		return o.close();
	}
	bool is_open() const { return o.f != NULL; }
};

// ---------------------------------------------------------------------------------------------------
// ffmpeg: found, started with its standard input as a pipe, waited for

static std::string ffmpeg_found;

#ifdef _WIN32
static std::wstring widen(const std::string &s)
{
	int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
	std::wstring w(n > 0 ? n - 1 : 0, L'\0');
	if (n > 1)
		MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
	return w;
}
#endif

static bool is_program(const std::string &p)
{
#ifdef _WIN32
	DWORD a = GetFileAttributesW(widen(p).c_str());
	return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
#else
	struct stat st;
	return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(p.c_str(), X_OK) == 0;
#endif
}

// the path set in the settings, or ffmpeg in PATH (and, on Windows, beside gens-fltk.exe)
static const char *ffmpeg_path(void)
{
	ffmpeg_found.clear();
	if (Rec_FFmpeg[0])
	{
		if (is_program(Rec_FFmpeg))
			ffmpeg_found = Rec_FFmpeg;
		return ffmpeg_found.empty() ? NULL : ffmpeg_found.c_str();
	}
#ifdef _WIN32
	const char sep = ';';
	const char *exe = "ffmpeg.exe";
	wchar_t self[MAX_PATH];
	DWORD n = GetModuleFileNameW(NULL, self, MAX_PATH);
	if (n > 0 && n < MAX_PATH)
	{
		std::wstring s(self, n);
		s = s.substr(0, s.find_last_of(L"\\/") + 1) + L"ffmpeg.exe";
		if (GetFileAttributesW(s.c_str()) != INVALID_FILE_ATTRIBUTES)
		{
			int m = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, NULL, 0, NULL, NULL);
			std::string u(m > 0 ? m - 1 : 0, '\0');
			if (m > 1)
				WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, &u[0], m, NULL, NULL);
			ffmpeg_found = u;
			return ffmpeg_found.c_str();
		}
	}
#else
	const char sep = ':';
	const char *exe = "ffmpeg";
#endif
	const char *path = getenv("PATH");
	std::string p = path ? path : "";
	size_t i = 0;
	while (i <= p.size())
	{
		size_t j = p.find(sep, i);
		if (j == std::string::npos)
			j = p.size();
		std::string dir = p.substr(i, j - i);
		if (!dir.empty())
		{
			std::string f = dir + (dir.back() == '/' || dir.back() == '\\' ? "" : "/") + exe;
			if (is_program(f))
			{
				ffmpeg_found = f;
				return ffmpeg_found.c_str();
			}
		}
		i = j + 1;
	}
	return NULL;
}

struct FFmpeg_Proc
{
	FILE *in = NULL;
#ifdef _WIN32
	HANDLE proc = NULL;
#else
	pid_t pid = -1;
#endif
	std::string log;

	bool start(const std::vector<std::string> &args, const std::string &log_path)
	{
		log = log_path;
#ifdef _WIN32
		std::wstring cmd;
		for (size_t i = 0; i < args.size(); i++)
		{
			if (i)
				cmd += L' ';
			cmd += L'"' + widen(args[i]) + L'"';
		}
		SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
		HANDLE rd, wr;
		if (!CreatePipe(&rd, &wr, &sa, 1 << 20))
			return false;
		SetHandleInformation(wr, HANDLE_FLAG_INHERIT, 0);
		HANDLE lf = CreateFileW(widen(log_path).c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS,
			FILE_ATTRIBUTE_NORMAL, NULL);
		STARTUPINFOW si;
		memset(&si, 0, sizeof(si));
		si.cb = sizeof(si);
		si.dwFlags = STARTF_USESTDHANDLES;
		si.hStdInput = rd;
		si.hStdOutput = lf != INVALID_HANDLE_VALUE ? lf : NULL;
		si.hStdError = si.hStdOutput;
		PROCESS_INFORMATION pi;
		std::vector<wchar_t> line(cmd.begin(), cmd.end());
		line.push_back(0);
		BOOL ok = CreateProcessW(NULL, &line[0], NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
		CloseHandle(rd);
		if (lf != INVALID_HANDLE_VALUE)
			CloseHandle(lf);
		if (!ok)
		{
			CloseHandle(wr);
			return false;
		}
		CloseHandle(pi.hThread);
		proc = pi.hProcess;
		int fd = _open_osfhandle((intptr_t) wr, _O_WRONLY | _O_BINARY);
		in = fd >= 0 ? _fdopen(fd, "wb") : NULL;
		if (!in)
		{
			CloseHandle(wr);
			TerminateProcess(proc, 1);
			CloseHandle(proc);
			proc = NULL;
			return false;
		}
		return true;
#else
		signal(SIGPIPE, SIG_IGN);	// ffmpeg ended: the writes fail instead of ending gens-fltk
		int fds[2];
		if (pipe(fds) != 0)
			return false;
		int lf = open(log_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
		std::vector<char *> argv;
		for (size_t i = 0; i < args.size(); i++)
			argv.push_back((char *) args[i].c_str());
		argv.push_back(NULL);
		pid = fork();
		if (pid == 0)
		{
			dup2(fds[0], 0);
			if (lf >= 0)
			{
				dup2(lf, 1);
				dup2(lf, 2);
			}
			close(fds[0]);
			close(fds[1]);
			execv(argv[0], &argv[0]);
			_exit(127);
		}
		close(fds[0]);
		if (lf >= 0)
			close(lf);
		if (pid < 0)
		{
			close(fds[1]);
			return false;
		}
		fcntl(fds[1], F_SETFD, FD_CLOEXEC);
		in = fdopen(fds[1], "wb");
		return in != NULL;
#endif
	}

	// closes its input, waits until it has written the file; its exit code (0 = fine)
	int finish()
	{
		if (in)
			fclose(in);
		in = NULL;
#ifdef _WIN32
		if (!proc)
			return -1;
		WaitForSingleObject(proc, INFINITE);
		DWORD code = 1;
		GetExitCodeProcess(proc, &code);
		CloseHandle(proc);
		proc = NULL;
		return (int) code;
#else
		if (pid <= 0)
			return -1;
		int st = 0;
		while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
			;
		pid = -1;
		return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
#endif
	}
};

// ---------------------------------------------------------------------------------------------------
// the recording

static bool rec_on = false;		// started (the frames may still wait for the movie)
static int rec_hold = 0;		// frames not recorded (frame search: frames emulated again)
static int rec_fmt;			// the format of this recording
static bool rec_sound;
static char rec_name[1024];		// as chosen; parts: name_002.ext, ...
static int rec_part = 0;		// the part open now (0: none)
static int rec_fps, rec_rate, rec_channels;
static int cw, ch;			// the size of the video (the part open now)
static std::vector<uint32_t> canvas;
static Avi_Out *avi = NULL;
static FFmpeg_Proc ffm;
static bool ffm_on = false;
static Wav_Out png_wav;
static uint64_t png_frame = 0;
static uint64_t rec_frames = 0;	// all parts
static std::string rec_error;		// a failure, shown after the frame (not inside the emulation)
static std::vector<std::string> rec_files;	// the files written
static short frame_pcm[882 * 2];
static int frame_samples = -1;		// the sound of this frame (Core_Sound_Frame_Done); -1: none yet

bool Record_Active(void) { return rec_on; }

static const char *base_name(const char *path)
{
	const char *b = path;
	for (const char *p = path; *p; p++)
		if (*p == '/' || *p == '\\')
			b = p + 1;
	return b;
}

// the sign over the picture while recording (not in the video): "REC 0:12", or waiting for the movie
bool Record_Status(char *text, int size, bool *waiting)
{
	if (!rec_on)
		return false;
	*waiting = Rec_Wait_Movie && !(MainMovie.Status == MOVIE_PLAYING || MainMovie.Status == MOVIE_FINISHED);
	if (*waiting)
		snprintf(text, size, tr("REC: waiting for a movie"));
	else
	{
		unsigned long long s = rec_frames / (rec_fps > 0 ? rec_fps : 60);
		snprintf(text, size, "REC %llu:%02llu", s / 60, s % 60);
	}
	return true;
}
void Record_Hold(bool hold) { rec_hold += hold ? 1 : -1; }

static void close_part(void)
{
	bool ok = true;
	if (avi)
	{
		ok = avi->close();
		delete avi;
		avi = NULL;
	}
	if (ffm_on)
	{
		int code = ffm.finish();
		ffm_on = false;
		if (code != 0)
		{
			// its last messages, and where all of them are
			std::string tail;
			if (FILE *lf = fl_fopen(ffm.log.c_str(), "rb"))
			{
				char buf[4096];
				fseek(lf, 0, SEEK_END);
				long n = ftell(lf);
				fseek(lf, n > (long) sizeof(buf) - 1 ? n - (long) sizeof(buf) + 1 : 0, SEEK_SET);
				size_t r = fread(buf, 1, sizeof(buf) - 1, lf);
				buf[r] = 0;
				fclose(lf);
				tail = buf;
				while (!tail.empty() && (tail.back() == '\n' || tail.back() == '\r'))
					tail.pop_back();
				size_t cut = tail.size();
				for (int lines = 0; lines < 4 && cut != std::string::npos && cut > 0; lines++)
					cut = tail.find_last_of('\n', cut - 1);
				if (cut != std::string::npos && cut < tail.size())
					tail = tail.substr(cut + 1);
			}
			char m[1400];
			snprintf(m, sizeof(m), "%s\n\n%s%s%s", tr_fmt("ffmpeg ended with an error (%d).", code).c_str(), tail.c_str(),
				tail.empty() ? "" : "\n\n", tr_fmt("Its messages: %s", ffm.log.c_str()).c_str());
			rec_error = m;	// in place of "stopped taking the frames"
			ok = true;
		}
		else
			fl_unlink(ffm.log.c_str());
	}
	if (png_wav.is_open())
		ok = png_wav.close() && ok;
	if (!ok && rec_error.empty())
		rec_error = tr("Could not write the recording (the disk is full?).");
	rec_part = 0;
}

static bool open_part(int w, int h)
{
	rec_part++;
	cw = w;
	ch = h;
	canvas.assign((size_t) w * h, 0);
	std::string name = part_name(rec_name, rec_part);
	rec_files.push_back(name);
	char m[1400];
	if (rec_fmt == FMT_PNG)
	{
		png_frame = 0;
		if (rec_sound)
		{
			std::string wav = name;
			size_t dot = wav.find_last_of('.');
			size_t slash = wav.find_last_of("/\\");
			if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
				wav.erase(dot);
			wav += ".wav";
			if (!png_wav.open(wav.c_str(), rec_rate, rec_channels))
			{
				snprintf(m, sizeof(m), tr("Could not create \"%s\"."), wav.c_str());
				rec_error = m;
				return false;
			}
		}
		return true;
	}
	avi = new Avi_Out;
	FILE *pipe = NULL;
	if (needs_ffmpeg(rec_fmt))
	{
		const char *ff = ffmpeg_path();
		if (!ff)
		{
			rec_error = "ffmpeg was not found. Set its path in Tools > Video > Recording Settings.";
			return false;
		}
		std::vector<std::string> a;
		a.push_back(ff);
		const char *pre[] = { "-hide_banner", "-loglevel", "warning", "-y", "-f", "avi", "-i", "pipe:0" };
		a.insert(a.end(), pre, pre + 8);
		if (rec_fmt == FMT_MP4)
		{
			if (Rec_Scale > 1)
			{
				char vf[64];
				sprintf(vf, "scale=iw*%d:ih*%d:flags=neighbor", Rec_Scale, Rec_Scale);
				a.push_back("-vf");
				a.push_back(vf);
			}
			const char *v[] = { "-c:v", "libx264", "-preset", "medium", "-crf", "18", "-pix_fmt", "yuv420p" };
			a.insert(a.end(), v, v + 8);
			if (rec_sound)
			{
				const char *s[] = { "-c:a", "aac", "-b:a", "192k" };
				a.insert(a.end(), s, s + 4);
			}
			a.push_back("-movflags");
			a.push_back("+faststart");
		}
		else
		{
			const char *v[] = { "-c:v", "ffv1", "-level", "3", "-pix_fmt", "bgr0" };
			a.insert(a.end(), v, v + 6);
			if (rec_sound)
			{
				a.push_back("-c:a");
				a.push_back("flac");
			}
		}
		a.push_back(name);
		if (!ffm.start(a, name + ".ffmpeg.log"))
		{
			snprintf(m, sizeof(m), tr("Could not start ffmpeg (%s)."), ff);
			rec_error = m;
			return false;
		}
		ffm_on = true;
		pipe = ffm.in;
	}
	if (!avi->open(name.c_str(), pipe, w, h, rec_fps, rec_fmt == FMT_ZMBV, rec_rate, rec_sound ? rec_channels : 0))
	{
		snprintf(m, sizeof(m), tr("Could not create \"%s\"."), name.c_str());
		rec_error = m;
		return false;
	}
	return true;
}

static void show_error(void *)
{
	if (rec_error.empty())
		return;
	std::string e = rec_error;
	rec_error.clear();
	fl_alert("%s", e.c_str());
}

static void record_stop(bool quiet)
{
	if (!rec_on)
		return;
	rec_on = false;
	close_part();
	if (!quiet)
	{
		char m[256];
		if (rec_frames)
			snprintf(m, sizeof(m), tr("Saved: %s (%llu frames)"), base_name(rec_name), (unsigned long long) rec_frames);
		else
			snprintf(m, sizeof(m), tr("Recording stopped: no frames (no movie played)"));
		Core_Info(m);
	}
	if (!rec_error.empty())
		Fl::add_timeout(0.0, show_error);
	Gui_Update_Menu();
}

static void fail(void)
{
	record_stop(true);
}

// the frame (Core_Video_Frame_Done): into the video with the sound taken at Core_Sound_Frame_Done
static void record_frame(void)
{
	int samples = frame_samples;
	frame_samples = -1;
	if (!rec_on || rec_hold > 0 || !Game)
		return;
	if (Rec_Wait_Movie && !(MainMovie.Status == MOVIE_PLAYING || MainMovie.Status == MOVIE_FINISHED))
		return;
	int w = (VDP_REG_SET4 & 0x1) ? 320 : 256;	// the VDP's mode (IS_FULL_X_RESOLUTION: 320 on frame 0 too)
	int h = VDP_Num_Vis_Lines;
	if (h < 1 || h > 240)
		h = 224;
	int W = Rec_Split_Res ? w : 320, H = Rec_Split_Res ? h : (CPU_Mode ? 240 : 224);
	if (h > H)
		H = h;
	if (rec_part && (W != cw || H != ch))
		close_part();
	if (!rec_part && !open_part(W, H))
	{
		fail();
		return;
	}
	// the picture in the middle of the video, black around it
	int ox = (cw - w) / 2, oy = (ch - h) / 2;
	if (w != cw || h != ch)
		memset(&canvas[0], 0, canvas.size() * 4);
	for (int y = 0; y < h; y++)
		memcpy(&canvas[(size_t) (y + oy) * cw + ox], &MD_Screen32[336 * y + 8], (size_t) w * 4);
	if (samples < 0)	// no sound this frame (it was not generated): silence keeps the time
	{
		samples = Seg_Length > 0 && Seg_Length <= 882 ? Seg_Length : 0;
		memset(frame_pcm, 0, sizeof(frame_pcm));
	}
	bool ok = true;
	if (rec_fmt == FMT_PNG)
	{
		std::string base = part_name(rec_name, rec_part);
		size_t dot = base.find_last_of('.');
		size_t slash = base.find_last_of("/\\");
		if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
			base.erase(dot);
		char num[32];
		snprintf(num, sizeof(num), "_%06llu.png", (unsigned long long) png_frame++);
		static std::vector<unsigned char> rgb;
		rgb.resize((size_t) cw * ch * 3);
		for (size_t i = 0; i < canvas.size(); i++)
		{
			rgb[i * 3] = (unsigned char) (canvas[i] >> 16);
			rgb[i * 3 + 1] = (unsigned char) (canvas[i] >> 8);
			rgb[i * 3 + 2] = (unsigned char) canvas[i];
		}
		std::string file = base + num;
		if (fl_write_png(file.c_str(), &rgb[0], cw, ch, 3) != 0)
		{
			rec_error = "Could not write \"" + file + "\".";
			ok = false;
		}
		if (ok && rec_sound && png_wav.is_open())
			ok = png_wav.write(frame_pcm, samples, rec_channels);
	}
	else
	{
		ok = avi->video(&canvas[0]);
		if (ok && rec_sound)
			ok = avi->audio(frame_pcm, samples);
	}
	rec_frames++;
	if (!ok)
	{
		if (rec_error.empty())
			rec_error = needs_ffmpeg(rec_fmt) ? tr("ffmpeg stopped taking the frames.") : tr("Could not write the recording (the disk is full?).");
		fail();
	}
}

static void record_start(void)
{
	if (!Game || rec_on)
		return;
	if (needs_ffmpeg(Rec_Format) && !ffmpeg_path())
	{
		fl_alert(tr("ffmpeg was not found.\nInstall it, or set the path to its program in Tools > Video > Recording Settings."));
		return;
	}
	// the name: <ROM>_NNN.<ext of the format> in the video folder, the first number free (PNG: no frames
	// and no .wav of that number)
	char name[1024], path[2048];
	for (int n = 0; n < 100000; n++)
	{
		snprintf(name, sizeof(name), "%s_%03d.%s", Rom_Name, n, fmt_ext[Rec_Format]);
		snprintf(path, sizeof(path), "%s%s", Video_Dir, name);
		if (Rec_Format == FMT_PNG)
		{
			char f1[2100], f2[2100];
			snprintf(f1, sizeof(f1), "%s%s_%03d_000000.png", Video_Dir, Rom_Name, n);
			snprintf(f2, sizeof(f2), "%s%s_%03d.wav", Video_Dir, Rom_Name, n);
			if (!file_exists(f1) && !file_exists(f2))
				break;
		}
		else if (!file_exists(path))
			break;
	}
	if (!Rec_Ask)
	{
		fl_make_path(Video_Dir[0] ? Video_Dir : ".");
		strncpy(rec_name, path, sizeof(rec_name) - 1);
		rec_name[sizeof(rec_name) - 1] = 0;
	}
	else
	{
	Fl_Native_File_Chooser fc;
	fc.title(tr("Start Recording"));
	fc.type(Fl_Native_File_Chooser::BROWSE_SAVE_FILE);
	char filter[128];
	snprintf(filter, sizeof(filter), "%s\t*.%s\nAll Files\t*", tr(fmt_names[Rec_Format]), fmt_ext[Rec_Format]);
	fc.filter(tr_filter(filter).c_str());
	fc.options(Fl_Native_File_Chooser::SAVEAS_CONFIRM | Fl_Native_File_Chooser::USE_FILTER_EXT);
	Gui_Chooser_Start(fc, Video_Dir, name);
	if (fc.show() != 0)
		return;
	strncpy(rec_name, fc.filename(), sizeof(rec_name) - 1);
	rec_name[sizeof(rec_name) - 1] = 0;
	}

	rec_fmt = Rec_Format;
	rec_sound = Rec_Sound != 0;
	rec_fps = CPU_Mode ? 50 : 60;
	rec_channels = Sound_Stereo ? 2 : 1;
	rec_rate = (Seg_Length > 0 ? Seg_Length : 735) * rec_fps;	// samples a frame x frames: in step
	rec_part = 0;
	rec_frames = 0;
	rec_files.clear();
	rec_error.clear();
	frame_samples = -1;
	rec_on = true;
	char m[1200];
	snprintf(m, sizeof(m), tr("Recording: %s"), base_name(rec_name));
	Core_Info(m);
	Gui_Update_Menu();
}

// ---------------------------------------------------------------------------------------------------
// WAV and GYM dumps (Start_WAV_Dump, Start_GYM_Dump of G_dsound.cpp)

static Wav_Out wav_dump;
static int wav_channels;
static FILE *gym_file = NULL;

static void wav_start(void)
{
	if (!Game || WAV_Dumping)
		return;
	char name[1100];
	if (!numbered_name(name, sizeof(name), Dump_Dir, Rom_Name, "wav"))
		return;
	wav_channels = Sound_Stereo ? 2 : 1;
	int fps = CPU_Mode ? 50 : 60;
	if (!wav_dump.open(name, (Seg_Length > 0 ? Seg_Length : 735) * fps, wav_channels))
	{
		Core_Info("Error in WAV dumping");
		return;
	}
	WAV_Dumping = 1;
	Core_Info("Starting to dump WAV sound");
	Gui_Update_Menu();
}

static void wav_stop(void)
{
	if (!WAV_Dumping)
		return;
	WAV_Dumping = 0;
	if (!wav_dump.close())
		Core_Info("Error in WAV dumping");
	else
		Core_Info("WAV dump stopped");
	Gui_Update_Menu();
}

static void gym_put(int a, int b, int c, int n)
{
	unsigned char t[3] = { (unsigned char) a, (unsigned char) b, (unsigned char) c };
	if (gym_file)
		fwrite(t, 1, n, gym_file);
}

static void gym_start(void)
{
	if (!Game || GYM_Dumping)
		return;
	char name[1100];
	if (!numbered_name(name, sizeof(name), Dump_GYM_Dir, Rom_Name, "gym") || !(gym_file = fl_fopen(name, "wb")))
	{
		Core_Info("Error in GYM dumping");
		return;
	}
	// the YM2612 registers now, as Start_GYM_Dump
	unsigned char ym[0x200];
	YM2612_Save(ym);
	for (int i = 0x30; i < 0x90; i++)
	{
		gym_put(1, i, ym[i], 3);
		gym_put(2, i, ym[i + 0x100], 3);
	}
	for (int i = 0xA0; i < 0xB8; i++)
	{
		gym_put(1, i, ym[i], 3);
		gym_put(2, i, ym[i + 0x100], 3);
	}
	gym_put(1, 0x22, ym[0x22], 3);
	gym_put(1, 0x27, ym[0x27], 3);
	gym_put(1, 0x28, ym[0x28], 3);
	GYM_Dumping = 1;
	Core_Info("Starting to dump GYM sound");
	Gui_Update_Menu();
}

static void gym_stop(void)
{
	if (!GYM_Dumping)
		return;
	GYM_Dumping = 0;
	if (gym_file)
		fclose(gym_file);
	gym_file = NULL;
	Core_Info("GYM dump stopped");
	Gui_Update_Menu();
}

// ---------------------------------------------------------------------------------------------------
// GYM playback (Sound > Play GYM, a .gym dropped; Start_Play_GYM / GYM_Next of G_dsound.cpp, 24.12):
// without a game, the YM2612 and PSG writes of the file frame by frame at 60 Hz (NTSC), the sound card
// sets the pace. A GYMX header (428 bytes, the data zlib-packed or not) is skipped; Gens.exe read raw
// GYM files only.

static std::vector<unsigned char> gym_play;
static size_t gym_pos;
static bool gym_playing;

bool Gui_Gym_Playing(void) { return gym_playing; }

void Gui_Stop_Gym(bool quiet)
{
	if (!gym_playing)
		return;
	gym_playing = false;
	gym_play.clear();
	Sound_Out_Clear();
	if (!quiet)
		Core_Info("Stop playing GYM");
	Gui_Update_Menu();
}

static bool gym_load(const char *name, std::vector<unsigned char> &data)
{
	FILE *f = fl_fopen(name, "rb");
	if (!f)
		return false;
	std::vector<unsigned char> raw;
	unsigned char buf[65536];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		raw.insert(raw.end(), buf, buf + n);
	fclose(f);
	if (raw.size() >= 428 && !memcmp(&raw[0], "GYMX", 4))
	{
		uint32_t packed = raw[424] | raw[425] << 8 | raw[426] << 16 | (uint32_t) raw[427] << 24;
		if (!packed)
		{
			data.assign(raw.begin() + 428, raw.end());
			return true;
		}
		// zlib, unpacked size not stored: grow until it fits
		for (uLongf size = packed * 4 + 65536; size < 256u << 20; size *= 2)
		{
			data.resize(size);
			uLongf got = size;
			int r = uncompress(&data[0], &got, &raw[428], (uLong) (raw.size() - 428));
			if (r == Z_OK)
			{
				data.resize(got);
				return true;
			}
			if (r != Z_BUF_ERROR)
				break;
		}
		return false;
	}
	data.swap(raw);
	return true;
}

void Gui_Play_Gym(const char *file)
{
	if (Game)
	{
		Core_Info(tr("GYM plays without a game: close the ROM first"));
		return;
	}
	if (!Sound_Enable || !Sound_Out_Active())
	{
		Core_Info(tr("GYM: the sound is off"));
		return;
	}
	std::string name;
	if (file)
		name = file;
	else
	{
		Fl_Native_File_Chooser fc;
		fc.title(tr("Play GYM"));
		fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
		fc.filter(tr_filter("GYM files\t*.gym\nAll files\t*").c_str());
		Gui_Chooser_Start(fc, Dump_GYM_Dir, NULL);
		if (fc.show() != 0)
			return;
		name = fc.filename();
	}
	std::vector<unsigned char> data;
	if (!gym_load(name.c_str(), data) || data.empty())
	{
		Core_Info(tr_fmt("GYM file not read: %s", name.c_str()).c_str());
		return;
	}
	Gui_Stop_Gym(true);
	gym_play.swap(data);
	gym_pos = 0;
	CPU_Mode = 0;	// 60 frames a second (Start_Play_GYM)
	Sound_Set_Tables();
	YM2612_Init(CLOCK_NTSC / 7, Sound_Rate, YM2612_Improv);
	PSG_Init(CLOCK_NTSC / 15, Sound_Rate);
	Sound_Out_Clear();
	gym_playing = true;
	Core_Info("Starting to play GYM");
	Gui_Update_Menu();
}

// GYM_Next: the writes up to the end of a frame, then the frame's sound
static bool gym_next(void)
{
	int *buf[2] = { Seg_L, Seg_R };
	const size_t n = gym_play.size();
	if (gym_pos >= n)
		return false;
	while (gym_pos < n)
	{
		unsigned char c = gym_play[gym_pos++];
		if (c == 0)
			break;
		if ((c == 1 || c == 2) && gym_pos + 2 <= n)
		{
			YM2612_Write(c == 1 ? 0 : 2, gym_play[gym_pos]);
			YM2612_Write(c == 1 ? 1 : 3, gym_play[gym_pos + 1]);
			gym_pos += 2;
		}
		else if (c == 3 && gym_pos < n)
			PSG_Write(gym_play[gym_pos++]);
	}
	PSG_Update(buf, Seg_Length);
	if (YM2612_Enable)
		YM2612_Update(buf, Seg_Length);
	YM_Audio_Frame(Seg_L, Seg_R, Seg_Length, 1);	// the new sound (ymfm, the PSG at its tick)
	PSG_Audio_Frame(Seg_L, Seg_R, Seg_Length, 1);
	Sound_Out_Frame(true);
	return true;
}

// the main loop without a game: frames while the sound queue is short
void Gui_Gym_Step(void)
{
	if (!gym_playing)
		return;
	if (Game || !Sound_Out_Active())
	{
		Gui_Stop_Gym(true);
		return;
	}
	while (Sound_Out_Queued_Frames() < 3.0)
		if (!gym_next())
		{
			Gui_Stop_Gym(false);
			return;
		}
}

// Update_GYM_Dump: 1 / 2 YM2612 part (register, data), 3 PSG (data), 0 the end of a frame
void Record_GYM_Write(int v0, int v1, int v2)
{
	if (!GYM_Dumping || !gym_file)
		return;
	switch (v0)
	{
	case 1: case 2: gym_put(v0, v1 & 0xFF, v2 & 0xFF, 3); break;
	case 3: gym_put(3, v1 & 0xFF, 0, 2); break;
	default: gym_put(0, 0, 0, 1); break;
	}
}

// the sound of the frame is in Seg_L/Seg_R (Core_Sound_Frame_Done)
void Record_Sound_Frame(void)
{
	if (WAV_Dumping)
	{
		static short pcm[882 * 2];
		int n = Sound_Frame_Pcm(pcm, wav_channels);
		if (!wav_dump.write(pcm, n, wav_channels))
		{
			wav_stop();
			Core_Info("Error in WAV dumping");
		}
	}
	if (rec_on)
		frame_samples = Sound_Frame_Pcm(frame_pcm, rec_channels);
}

void Record_Video_Frame(int rendered)
{
	if (rec_on)
		record_frame();
}

// the game is closed, gens-fltk ends
void Record_Stop_All(void)
{
	record_stop(false);
	wav_stop();
	gym_stop();
}

// ---------------------------------------------------------------------------------------------------
// Tools > Video > Recording Settings

static void ffmpeg_status(Fl_Box *status, Fl_Input *path)
{
	char keep[1024];
	strcpy(keep, Rec_FFmpeg);
	strncpy(Rec_FFmpeg, path->value(), sizeof(Rec_FFmpeg) - 1);
	Rec_FFmpeg[sizeof(Rec_FFmpeg) - 1] = 0;
	const char *f = ffmpeg_path();
	std::string t;
	if (f)
	{
		t = tr_fmt("Found: %s", f);
		status->labelcolor(FL_FOREGROUND_COLOR);
	}
	else
	{
		t = Rec_FFmpeg[0] ? tr("Not found at this path.") : tr("Not found in PATH: set the path to the program below.");
		status->labelcolor(FL_RED);
	}
	status->copy_label(t.c_str());
	status->redraw();
	strcpy(Rec_FFmpeg, keep);
}

static Fl_Box *set_status;
static Fl_Input *set_path;

static void cb_path_changed(Fl_Widget *, void *) { ffmpeg_status(set_status, set_path); }

static void cb_browse(Fl_Widget *, void *)
{
	Fl_Native_File_Chooser fc;
	fc.title(tr("ffmpeg program"));
	fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
#ifdef _WIN32
	fc.filter(tr_filter("ffmpeg\tffmpeg.exe\nPrograms\t*.exe\nAll Files\t*").c_str());
#endif
	Gui_Chooser_Start(fc, NULL, set_path->value());
	if (fc.show() != 0)
		return;
	set_path->value(fc.filename());
	ffmpeg_status(set_status, set_path);
}

void Record_Settings(void)
{
	Fl_Double_Window win(520, 352, tr("Recording Settings"));	// room for the Russian texts
	int done = 0, ok = 0;
	Fl_Choice *format = new Fl_Choice(140, 15, 365, 25, tr("Format:"));
	for (int i = 0; i < FMT_COUNT; i++)
		format->add(tr(fmt_names[i]));
	format->value(Rec_Format);
	Fl_Check_Button *sound = new Fl_Check_Button(135, 48, 370, 22, tr("Add sound"));
	sound->value(Rec_Sound);
	Fl_Check_Button *wait = new Fl_Check_Button(135, 72, 370, 22, tr("Sync with movie (record while a movie plays)"));
	wait->value(Rec_Wait_Movie);
	Fl_Check_Button *split = new Fl_Check_Button(135, 96, 370, 22, tr("New file when the resolution changes"));
	split->value(Rec_Split_Res);
	split->tooltip(tr("Off: 320 x 224 (PAL: 240), a smaller picture in the middle with black borders.\n"
		"On: the video at the size of the picture, a new file (_002, _003, ...) when it changes."));
	Fl_Choice *scale = new Fl_Choice(140, 125, 80, 25, tr("MP4 scale:"));
	scale->add("1x|2x|3x|4x");
	scale->value(Rec_Scale - 1);
	scale->tooltip(tr("MP4 only: the picture enlarged without smoothing, so that H.264 keeps the pixels sharp"));
	Fl_Check_Button *ask = new Fl_Check_Button(240, 126, 265, 22, tr("Ask where to save"));
	ask->value(Rec_Ask);
	ask->tooltip(tr("Off: <ROM>_000, _001... in the video folder (Options > Directories)"));

	Fl_Box *note = new Fl_Box(15, 162, 490, 58,
		tr("MP4 and MKV are made by ffmpeg, which must be installed in the system. "
		"If it is not found, set the path to its program (ffmpeg.exe on Windows)."));
	note->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_WRAP | FL_ALIGN_TOP);
	set_status = new Fl_Box(15, 222, 490, 20);
	set_status->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	set_path = new Fl_Input(140, 246, 270, 25, tr("ffmpeg path:"));
	set_path->value(Rec_FFmpeg);
	set_path->when(FL_WHEN_CHANGED);
	set_path->callback(cb_path_changed);
	Fl_Button *browse = new Fl_Button(420, 246, 85, 25, tr("Browse..."));
	browse->callback(cb_browse);
	Fl_Box *hint = new Fl_Box(140, 272, 365, 18, tr("Empty: searched in PATH"));
	hint->labelsize(11);
	hint->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	ffmpeg_status(set_status, set_path);

	Fl_Return_Button *bok = new Fl_Return_Button(320, 312, 90, 28, "OK");
	Fl_Button *bcancel = new Fl_Button(415, 312, 90, 28, tr("Cancel"));
	struct Ctx { int *done, *ok; } ctx = { &done, &ok };
	bok->callback([](Fl_Widget *, void *v) { Ctx *c = (Ctx *) v; *c->ok = 1; *c->done = 1; }, &ctx);
	bcancel->callback([](Fl_Widget *, void *v) { *((Ctx *) v)->done = 1; }, &ctx);
	win.callback([](Fl_Widget *, void *v) { *((Ctx *) v)->done = 1; }, &ctx);
	win.end();
	win.set_modal();
	win.show();
	while (!done && win.shown())
		Fl::wait();
	if (ok)
	{
		Rec_Format = format->value() >= 0 ? format->value() : FMT_ZMBV;
		Rec_Sound = sound->value();
		Rec_Wait_Movie = wait->value();
		Rec_Split_Res = split->value();
		Rec_Ask = ask->value();
		Rec_Scale = scale->value() + 1;
		strncpy(Rec_FFmpeg, set_path->value(), sizeof(Rec_FFmpeg) - 1);
		Rec_FFmpeg[sizeof(Rec_FFmpeg) - 1] = 0;
		Gui_Update_Menu();
	}
	win.hide();
	set_status = NULL;
	set_path = NULL;
}

// ---------------------------------------------------------------------------------------------------

void Gui_Record_Command(int command)
{
	switch (command)
	{
	case GUI_RECORD_TOGGLE:
		if (rec_on)
			record_stop(false);
		else
			record_start();
		break;
	case GUI_RECORD_SETTINGS: Record_Settings(); break;
	case GUI_WAV_DUMP: if (WAV_Dumping) wav_stop(); else wav_start(); break;
	case GUI_GYM_DUMP: if (GYM_Dumping) gym_stop(); else gym_start(); break;
	}
}
