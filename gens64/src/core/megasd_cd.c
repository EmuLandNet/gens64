/* gens64 (25.12): the CD audio of the MegaSD flash cartridge (see megasd_cd.h). The commands as Genesis Plus
   GX (cart_hw/megasd.c, megasd_ctrl_write_word, megasd_update_cdda). */
#include <stdio.h>
#include <string.h>

#include "megasd_cd.h"
#include "ym_audio.h"	/* Audio_Heard_Freeze */
#include "cd_sys.h"
#include "cd_file.h"
#include "cd_chd.h"

extern int CPU_Mode;	/* 1: 50 Hz */
extern int Sound_Rate;

int MegaSD_CD_On;

enum { ST_STOP, ST_PLAY, ST_PAUSE };

static struct
{
	int overlay, playing, status;	/* playing: a track sounds now (GPGX scd.regs[0x36] == 0) */
	int index, end_track, loop, loop_track;
	int end_sector, loop_sector;
	int volume;	/* 0-0x400 */
	int fade_start, fade_total, fade_count;	/* samples */
	int play_count;	/* samples left before the end of the track (or the end sector) */
	int pos;	/* the disc position in samples: LBA * 588 + the sample in it */
	int result;
	unsigned char buffer[0x800];
} M;

static short sector_buf[588 * 2];	/* (a cache, not in the state) */
static int sector_lba = -1, sector_index = -1;
static int prev_l, prev_r;	/* the last sample of the frame before (the resampling to the sound rate) */

static const unsigned char version[16] = { 'M','E','G','A','S','D',0x01,0x04,0x07,0x00,0xFF,0xFF,0x12,0x34,0x56,0x78 };
static const unsigned char id[4] = { 'B','A','T','E' };	/* as GPGX ("RATE" in the manual) */

/* the disc: tracks from 0, their first sector and the next track's (the end); data tracks are skipped */
static int tracks(void) { return SCD.TOC.Last_Track - SCD.TOC.First_Track + 1; }
static int t_start(int i) { return MSF_to_LBA(&SCD.TOC.Tracks[i].MSF); }
static int t_end(int i) { return MSF_to_LBA(&SCD.TOC.Tracks[i + 1].MSF); }
static int t_audio(int i) { return SCD.TOC.Tracks[i].Type == 0; }

static unsigned int be32(int off)
{
	return (unsigned int)M.buffer[off] << 24 | M.buffer[off + 1] << 16 | M.buffer[off + 2] << 8 | M.buffer[off + 3];
}

static void seek(int index, int lba)
{
	M.index = index;
	M.pos = lba * 588;
}

static void start_playing(void)
{
	M.status = ST_PLAY;
	M.playing = 1;
	if (M.fade_count > 0)
	{
		M.fade_count = 0;
		M.volume = M.fade_start;
	}
}

int MegaSD_CD_Open(const char *image)
{
	char name[1024], buf[0x200];
	const char *dot;
	int r;
	MegaSD_CD_Close();
	snprintf(name, sizeof(name), "%s", image);
	dot = strrchr(name, '.');
	if (dot && (!stricmp(dot, ".chd")))
	{
		r = Load_CHD(buf, name);
		CD_Load_System = FILE_CUE;
	}
	else
	{
		CD_Load_System = FILE_CUE;
		r = Load_CUE(buf, name);
	}
	if (r < 0 || tracks() < 1)
	{
		Unload_ISO();
		return 0;
	}
	MegaSD_CD_On = 1;
	MegaSD_CD_Reset();
	return 1;
}

void MegaSD_CD_Close(void)
{
	if (!MegaSD_CD_On)
		return;
	MegaSD_CD_On = 0;
	Unload_ISO();
	sector_lba = sector_index = -1;
}

void MegaSD_CD_Reset(void)
{
	memset(&M, 0, sizeof(M));
	M.volume = 0x400;
	sector_lba = sector_index = -1;
	prev_l = prev_r = 0;
}

/* ---- the overlay ---- */

int MegaSD_CD_Read(unsigned int a, int word, unsigned int *value)
{
	unsigned int w;
	if (!MegaSD_CD_On || !M.overlay || a < 0x3F7F6 || a > 0x3FFFF)
		return 0;
	if (a >= 0x3F800)
		w = M.buffer[(a & 0x7FE)] << 8 | M.buffer[(a & 0x7FE) + 1];
	else if (a <= 0x3F7F9)
		w = id[(a - 0x3F7F6) & 2] << 8 | id[((a - 0x3F7F6) & 2) + 1];
	else if (a <= 0x3F7FB)
		w = 0xCD54;
	else if (a <= 0x3F7FD)
		w = M.result & 0xFFFF;
	else
		w = 0;	/* the command port: done at once */
	*value = word ? w : (a & 1) ? (w & 0xFF) : (w >> 8);
	return 1;
}

static void play_track(int cmd, int param)
{
	int index = param - 1, s, e;
	if (index < 0 || index >= tracks() || !t_audio(index))
		return;
	s = t_start(index);
	e = t_end(index);
	M.end_track = index;
	M.end_sector = e;
	seek(index, s);
	start_playing();
	M.play_count = (e - s) * 588;
	if (g_cuefile_loop[index])
	{
		/* the loop commands of the .cue are over those of the game */
		M.loop = g_cuefile_loop[index] > 0;
		M.loop_sector = s + g_cuefile_loop_offset[index];
	}
	else
	{
		M.loop = (cmd & 0x02) != 0;	/* 12h and 1Ah loop, 11h does not */
		M.loop_sector = cmd == 0x1A ? s + (int)be32(0) : s;
	}
	if (M.loop_sector < s || M.loop_sector >= e)
		M.loop_sector = s;
	M.loop_track = index;
}

static void play_sectors(int param)
{
	int lba = (int)be32(0) - 150, index = 0, n = tracks();
	while (index < n && t_end(index) <= lba)
		index++;
	if (index >= n || !t_audio(index))
		return;
	if (lba < t_start(index))
		lba = t_start(index);
	seek(index, lba);
	start_playing();
	M.end_sector = (int)be32(4) - 150;
	if (M.end_sector > lba)
	{
		M.end_track = index;
		while (M.end_track < n && t_end(M.end_track) <= M.end_sector)
			M.end_track++;
		if (M.end_track == n)
		{
			M.end_track = n - 1;
			M.end_sector = t_end(n - 1);
		}
	}
	else
	{
		M.end_track = index;
		M.end_sector = t_end(index);
	}
	M.play_count = ((index == M.end_track ? M.end_sector : t_end(index)) - lba) * 588;
	if (g_cuefile_loop[index])
	{
		M.loop = g_cuefile_loop[index] > 0;
		M.loop_sector = t_start(index) + g_cuefile_loop_offset[index];
	}
	else
	{
		M.loop = param & 1;
		M.loop_sector = M.loop ? (int)be32(8) - 150 : t_start(index);
	}
	if (M.loop_sector < t_start(index) || M.loop_sector >= t_end(index) || M.loop_sector >= M.end_sector)
		M.loop_sector = t_start(index);
	M.loop_track = index;
}

int MegaSD_CD_Write(unsigned int a, unsigned int d, int word)
{
	if (!MegaSD_CD_On || a < 0x3F7F6 || a > 0x3FFFF)
		return 0;
	if (word && a == 0x3F7FA)
	{
		M.overlay = (d & 0xFFFF) == 0xCD54;
		return 1;
	}
	if (!M.overlay)
		return 0;
	if (a >= 0x3F800)
	{
		if (word)
		{
			M.buffer[a & 0x7FE] = (unsigned char)(d >> 8);
			M.buffer[(a & 0x7FE) + 1] = (unsigned char)d;
		}
		else
			M.buffer[a & 0x7FF] = (unsigned char)d;
		return 1;
	}
	if (!word || a != 0x3F7FE)
		return 1;	/* the other ports: nothing */
	switch ((d >> 8) & 0xFF)
	{
	case 0x10:	/* version and serial number */
		memcpy(M.buffer, version, sizeof(version));
		break;
	case 0x11:	/* play a track once */
	case 0x12:	/* play a track in a loop */
	case 0x1A:	/* play a track, loop from an offset (buffer) */
		play_track((d >> 8) & 0xFF, d & 0xFF);
		break;
	case 0x13:	/* pause, with a fade out of n sectors */
		if (M.playing)
		{
			if (M.fade_count > 0)
				M.volume = M.fade_start;
			M.fade_count = (d & 0xFF) * 588;
			if (M.fade_count > 0)
			{
				M.fade_total = M.fade_count;
				M.fade_start = M.volume;
			}
			else
			{
				M.playing = 0;
				M.status = ST_PAUSE;
			}
		}
		break;
	case 0x14:	/* resume */
		if (M.status == ST_PAUSE)
		{
			M.playing = 1;
			M.status = ST_PLAY;
		}
		break;
	case 0x15:	/* volume 0-255 */
		if (M.fade_count > 0)
			M.fade_start = (d & 0xFF) * 0x400 / 255;
		else
			M.volume = (d & 0xFF) * 0x400 / 255;
		break;
	case 0x16:	/* is a track playing? */
		M.result = M.playing ? 1 : 0;
		break;
	case 0x1B:	/* play from a sector to a sector (buffer), loop flag */
		play_sectors(d & 0xFF);
		break;
	case 0x1C: case 0x1D: case 0x1E: case 0x1F: case 0x20: case 0x21:	/* files: not done (as GPGX) */
		M.result = 0;
		break;
	default:	/* 17h-19h, reading data sectors: not done */
		break;
	}
	return 1;
}

/* ---- the music ---- */

static void read_samples(int n, short *out)
{
	int i;
	for (i = 0; i < n; i++)
	{
		int lba = M.pos / 588, s = M.pos % 588;
		if (lba != sector_lba || M.index != sector_index)
		{
			FILE_Get_Audio_Sector(M.index, lba, sector_buf);
			sector_lba = lba;
			sector_index = M.index;
		}
		out[i * 2] = (short)(sector_buf[s * 2] * M.volume >> 10);
		out[i * 2 + 1] = (short)(sector_buf[s * 2 + 1] * M.volume >> 10);
		M.pos++;
	}
}

/* the frame's samples at 44.1 kHz, as megasd_update_cdda: the fade, the end of the track, the next track,
   the loop */
static void advance(int n, short *out)
{
	while (n > 0)
	{
		int count = n;
		if (!M.playing)
		{
			memset(out, 0, n * 4);
			return;
		}
		if (M.fade_count > 0 && count > M.fade_count)
			count = M.fade_count;
		if (M.play_count > 0 && count > M.play_count)
			count = M.play_count;
		read_samples(count, out);
		out += count * 2;
		n -= count;
		if (M.fade_count > 0)
		{
			M.fade_count -= count;
			if (M.fade_count <= 0)
			{
				M.playing = 0;
				M.status = ST_PAUSE;
				M.volume = M.fade_start;
			}
			else
				M.volume = M.fade_count * M.fade_start / M.fade_total;
		}
		if (M.play_count > 0)
		{
			M.play_count -= count;
			if (M.play_count <= 0)
			{
				if (M.index < M.end_track)
				{
					seek(M.index + 1, t_start(M.index + 1));
					M.play_count = ((M.index == M.end_track ? M.end_sector : t_end(M.index)) - t_start(M.index)) * 588;
				}
				else if (M.loop)
				{
					seek(M.loop_track, M.loop_sector);
					M.play_count = ((M.index == M.end_track ? M.end_sector : t_end(M.index)) - M.loop_sector) * 588;
				}
				else
				{
					M.status = ST_STOP;
					M.playing = 0;
				}
			}
		}
	}
}

void MegaSD_CD_Frame(int **buf, int length)
{
	static short frame[882 * 2];
	int n = CPU_Mode ? 882 : 735, i;
	if (!MegaSD_CD_On || Audio_Heard_Freeze)
		return;	/* 28.12: a frame ahead (Latency Compensation): the CD audio stays where the real frame left it */
	advance(n, frame);
	if (!buf || length <= 0 || !CDDA_Enable)
	{
		prev_l = frame[(n - 1) * 2];
		prev_r = frame[(n - 1) * 2 + 1];
		return;
	}
	/* to the sound rate: linear, from the last sample of the frame before */
	for (i = 0; i < length; i++)
	{
		unsigned int p = (unsigned int)(((unsigned long long)(i + 1) * n << 16) / (unsigned int)length);
		int k = (int)(p >> 16) - 1, f = (int)(p & 0xFFFF);
		int l0 = k < 0 ? prev_l : frame[k * 2], r0 = k < 0 ? prev_r : frame[k * 2 + 1];
		int l1 = frame[(k + 1 < n ? k + 1 : n - 1) * 2], r1 = frame[(k + 1 < n ? k + 1 : n - 1) * 2 + 1];
		int l = l0 + (((l1 - l0) * f) >> 16), r = r0 + (((r1 - r0) * f) >> 16);
		buf[0][i] += l * CDDAVol >> 8;
		buf[1][i] += r * CDDAVol >> 8;
	}
	prev_l = frame[(n - 1) * 2];
	prev_r = frame[(n - 1) * 2 + 1];
}

/* ---- the savestate: 'D', the fields (32 bits, little endian), the 2 KB buffer ---- */

#define FIELDS 16
static int *field(int i)
{
	int *f[FIELDS] = { &M.overlay, &M.playing, &M.status, &M.index, &M.end_track, &M.loop, &M.loop_track,
		&M.end_sector, &M.loop_sector, &M.volume, &M.fade_start, &M.fade_total, &M.fade_count, &M.play_count,
		&M.pos, &M.result };
	return f[i];
}

void MegaSD_CD_Save(unsigned char *data)
{
	int i;
	memset(data, 0, MEGASD_CD_STATE_SIZE);
	data[0] = 'D';
	for (i = 0; i < FIELDS; i++)
	{
		unsigned int v = (unsigned int)*field(i);
		data[4 + i * 4] = (unsigned char)v;
		data[5 + i * 4] = (unsigned char)(v >> 8);
		data[6 + i * 4] = (unsigned char)(v >> 16);
		data[7 + i * 4] = (unsigned char)(v >> 24);
	}
	memcpy(data + 0x80, M.buffer, sizeof(M.buffer));
}

void MegaSD_CD_Load(const unsigned char *data)
{
	int i, n = tracks();
	if (data[0] != 'D')
	{
		MegaSD_CD_Reset();
		return;
	}
	for (i = 0; i < FIELDS; i++)
		*field(i) = (int)(data[4 + i * 4] | data[5 + i * 4] << 8 | data[6 + i * 4] << 16 | (unsigned int)data[7 + i * 4] << 24);
	memcpy(M.buffer, data + 0x80, sizeof(M.buffer));
	if (!Audio_Heard_Freeze)
		prev_l = prev_r = 0;	/* (sound only, not in the state; kept after the frames ahead) */
	/* the values from the file within the disc (another image, a damaged file) */
	if (M.index < 0 || M.index >= n) M.index = 0, M.playing = 0, M.status = ST_STOP;
	if (M.end_track < 0 || M.end_track >= n) M.end_track = n - 1;
	if (M.loop_track < 0 || M.loop_track >= n) M.loop_track = M.index;
	if (M.volume < 0 || M.volume > 0x400) M.volume = 0x400;
	if (M.pos < 0) M.pos = 0;
	if (M.fade_total <= 0) M.fade_count = 0;
	sector_lba = sector_index = -1;
}
