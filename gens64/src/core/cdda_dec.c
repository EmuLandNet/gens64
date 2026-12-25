/* gens64: Sega CD audio tracks from compressed files, decoded as they play (no temporary files):
   MP3 (minimp3), Ogg Vorbis (stb_vorbis), FLAC (dr_flac). Replaces cdda_mp3.cpp (mpglib, a thread
   decoding the MP3 tracks to temp/trackNN.pcm). Each sector of a track is its 1/75 s of the file: the
   samples it plays depend only on the sector, so a savestate or a seek plays the same sound.

   The length of an MP3 track in the TOC (which the game sees) is computed as Gens did: the file size
   divided by the bitrate of the first frame (MP3_Get_Bitrate), so that the movies of the MP3 discs keep
   their sync. Ogg and FLAC tracks have their exact length. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cd_file.h"
#include "cdda_dec.h"

void Write_CD_Audio(short *Buf, int rate, int channel, int length);	/* cd_sys.c */

#define MINIMP3_NO_SIMD		/* same decoding on x86 and x86-64 */
#define MINIMP3_NO_STDIO
#include "../../../third_party/minimp3/minimp3_ex.h"	/* declarations; the implementation is in yx5200.c */

#define STB_VORBIS_NO_PUSHDATA_API
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-value"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
#include "../../../third_party/stb_vorbis-1.25/stb_vorbis.c"
#undef L
#undef C
#undef R
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DRFLAC_API static
#include "../../../third_party/libchdr/include/dr_libs/dr_flac.h"

/* the old savestate fields of cdda_mp3.cpp (save.cpp keeps the format): not used */
unsigned int Current_OUT_Pos, Current_OUT_Size;
int fatal_mp3_error;

#define MAX_RATE 96000
#define MAX_FRAMES (MAX_RATE / 75)

typedef struct
{
	int type, rate, channels;
	long long total;	/* frames */
	long long next;		/* the frame the decoder is at */
	mp3dec_ex_t mp3;
	mp3dec_io_t io;
	stb_vorbis *ogg;
	drflac *flac;
	FILE *f;
} cdda_dec;

static cdda_dec *Dec[100];
static short Out[MAX_FRAMES * 2], Tmp[MAX_FRAMES * 2 * 2];


/* the bitrate of the first MP3 frame, as cdda_mp3.cpp (mpglib decode_header_bitrate): the length of the
   track in the TOC */
int MP3_Get_Bitrate(FILE *f)
{
	static const int tabsel[2][16] = {
		{0,32,40,48, 56, 64, 80, 96,112,128,160,192,224,256,320,0},
		{0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0}
	};
	unsigned char b[4];
	long pos = 0;

	for (;; pos++)
	{
		unsigned int h;
		if (fseek(f, pos, SEEK_SET) || fread(b, 1, 4, f) != 4)
			return -1;
		h = b[0] | b[1] << 8 | b[2] << 16 | (unsigned int)b[3] << 24;	/* read on x86 */
		if ((h & 0x0000E0FF) == 0x0000E0FF)
		{
			int lsf = (h & 0x1000) ? ((h >> 11) & 1) ^ 1 : 1;
			return 1000 * tabsel[lsf][(h >> 20) & 0xF];
		}
	}
}


static size_t mp3_read(void *buf, size_t size, void *user)
{
	return fread(buf, 1, size, (FILE *)user);
}

static int mp3_seek(uint64_t pos, void *user)
{
	return fseek((FILE *)user, (long)pos, SEEK_SET);
}

static size_t flac_read(void *user, void *buf, size_t size)
{
	return fread(buf, 1, size, (FILE *)user);
}

static drflac_bool32 flac_seek(void *user, int offset, drflac_seek_origin origin)
{
	return fseek((FILE *)user, offset, origin == drflac_seek_origin_start ? SEEK_SET : SEEK_CUR) == 0;
}


static void Dec_Free(cdda_dec *d)
{
	if (!d)
		return;
	if (d->type == TYPE_MP3)
		mp3dec_ex_close(&d->mp3);
	if (d->ogg)
		stb_vorbis_close(d->ogg);
	if (d->flac)
		drflac_close(d->flac);
	free(d);
}

/* opens the decoder of a file (at its start), NULL if it is not of this type or not usable */
static cdda_dec *Dec_Open(FILE *f, int type)
{
	cdda_dec *d;
	if (!f || fseek(f, 0, SEEK_SET))
		return NULL;
	d = (cdda_dec *)calloc(1, sizeof(cdda_dec));
	if (!d)
		return NULL;
	d->type = type;
	d->f = f;
	if (type == TYPE_MP3)
	{
		d->io.read = mp3_read;
		d->io.seek = mp3_seek;
		d->io.read_data = d->io.seek_data = f;
		if (mp3dec_ex_open_cb(&d->mp3, &d->io, MP3D_SEEK_TO_SAMPLE) || !d->mp3.info.channels)
		{
			free(d);	/* mp3dec_ex_open_cb closed it */
			return NULL;
		}
		d->rate = d->mp3.info.hz;
		d->channels = d->mp3.info.channels;
		d->total = (long long)(d->mp3.samples / d->channels);
	}
	else if (type == TYPE_OGG)
	{
		int err = 0;
		stb_vorbis_info info;
		d->ogg = stb_vorbis_open_file(f, 0, &err, NULL);
		if (!d->ogg)
		{
			free(d);
			return NULL;
		}
		info = stb_vorbis_get_info(d->ogg);
		d->rate = info.sample_rate;
		d->channels = info.channels;
		d->total = stb_vorbis_stream_length_in_samples(d->ogg);
	}
	else if (type == TYPE_FLAC)
	{
		d->flac = drflac_open(flac_read, flac_seek, f, NULL);
		if (!d->flac)
		{
			free(d);
			return NULL;
		}
		d->rate = d->flac->sampleRate;
		d->channels = d->flac->channels;
		d->total = (long long)d->flac->totalPCMFrameCount;
	}
	else
	{
		free(d);
		return NULL;
	}
	if (d->rate < 8000 || d->rate > MAX_RATE || d->channels < 1 || d->total <= 0)
	{
		Dec_Free(d);
		return NULL;
	}
	d->next = 0;
	return d;
}


/* Ogg and FLAC: the exact length of the file in sectors, 0 if it is not usable */
int CDDA_Length(FILE *f, int type)
{
	int len = 0;
	cdda_dec *d = Dec_Open(f, type);
	if (d)
	{
		len = (int)((d->total * 75 + d->rate - 1) / d->rate);
		Dec_Free(d);
	}
	return len;
}


/* the decoded frames [pos, pos + n) of the track as 16-bit stereo; past the end: silence */
static void Dec_Read(cdda_dec *d, long long pos, int n, short *out)
{
	int got = 0;
	memset(out, 0, n * 4);
	if (pos < 0 || pos >= d->total)
		return;
	if (pos != d->next)
	{
		int ok = 0;
		if (d->type == TYPE_MP3)
			ok = mp3dec_ex_seek(&d->mp3, (uint64_t)pos * d->channels) == 0;
		else if (d->type == TYPE_OGG)
			ok = stb_vorbis_seek(d->ogg, (unsigned int)pos) != 0;
		else
			ok = drflac_seek_to_pcm_frame(d->flac, (drflac_uint64)pos) != 0;
		d->next = ok ? pos : -1;
		if (!ok)
			return;
	}
	if (d->type == TYPE_OGG)
	{
		/* stb_vorbis maps any number of channels to 2 */
		while (got < n)
		{
			int r = stb_vorbis_get_samples_short_interleaved(d->ogg, 2, out + got * 2, (n - got) * 2);
			if (r <= 0)
				break;
			got += r;
		}
	}
	else
	{
		int ch = d->channels, i;
		while (got < n)
		{
			int want = n - got, r;
			if (want * ch > (int)(sizeof(Tmp) / sizeof(Tmp[0])))
				want = (int)(sizeof(Tmp) / sizeof(Tmp[0])) / ch;
			if (d->type == TYPE_MP3)
				r = (int)(mp3dec_ex_read(&d->mp3, Tmp, (size_t)want * ch) / ch);
			else
				r = (int)drflac_read_pcm_frames_s16(d->flac, (drflac_uint64)want, Tmp);
			if (r <= 0)
				break;
			for (i = 0; i < r; i++)
			{
				out[(got + i) * 2] = Tmp[i * ch];
				out[(got + i) * 2 + 1] = Tmp[i * ch + (ch > 1)];
			}
			got += r;
		}
	}
	d->next = got == n ? pos + n : -1;
}


/* the decoder of a track, opened at its first sector */
static cdda_dec *Dec_Of(int track)
{
	cdda_dec *d = Dec[track];
	if (!d && Tracks[track].F)
	{
		d = Dec[track] = Dec_Open(Tracks[track].F, Tracks[track].Type);
		if (!d)
			Tracks[track].F = (fclose(Tracks[track].F), NULL);	/* not usable: silence, no new attempt */
	}
	return d;
}

/* gens64 (25.12): sector `sector` of the track as 588 stereo samples at 44.1 kHz (other rates: linear) */
void CDDA_Get_Sector(int track, int sector, short *out)
{
	cdda_dec *d;
	int i;
	memset(out, 0, 588 * 4);
	if (track < 0 || track >= 100 || !(d = Dec_Of(track)))
		return;
	if (d->rate == 44100)
	{
		Dec_Read(d, (long long)sector * 588, 588, out);
		return;
	}
	{
		/* the source frames of this sector only (the next sector reads on without a seek); the last
		   sample of the sector is held instead of interpolated towards the next one */
		long long first = (long long)sector * d->rate / 75;
		int n = (int)(((long long)sector + 1) * d->rate / 75 - first);
		Dec_Read(d, first, n, Out);
		for (i = 0; i < 588; i++)
		{
			/* position in the source: (sector * 588 + i) * rate / 44100 - first, in 1/65536 */
			long long p = (((long long)sector * 588 + i) * d->rate << 16) / 44100 - (first << 16);
			int k = (int)(p >> 16), f = (int)(p & 0xFFFF), c;
			if (k < 0) k = 0, f = 0;
			if (k >= n - 1) k = n - 1, f = 0;
			for (c = 0; c < 2; c++)
				out[i * 2 + c] = (short)(k + 1 < n ? Out[k * 2 + c] + (((Out[(k + 1) * 2 + c] - Out[k * 2 + c]) * f) >> 16) : Out[k * 2 + c]);
		}
	}
}

/* plays sector `sector` of the track (counted from its start) through Write_CD_Audio; the first 2352
   bytes of its sound (44.1 kHz) are left in cp_buf, as a sector of a BINARY track */
void CDDA_Play_Sector(int track, int sector)
{
	cdda_dec *d;
	int n = 588, rate = 44100;

	if (track < 0 || track >= 100)
		return;
	d = Dec_Of(track);
	if (d)
	{
		rate = d->rate;
		n = rate / 75;
		Dec_Read(d, (long long)sector * rate / 75, n, Out);
	}
	else
		memset(Out, 0, n * 4);
	memcpy(cp_buf, Out, n * 4 < 2352 ? n * 4 : 2352);
	if (n * 4 < 2352)
		memset(cp_buf + n * 4, 0, 2352 - n * 4);
	Write_CD_Audio(Out, rate, 2, n);
}


void CDDA_Close_All(void)
{
	int i;
	for (i = 0; i < 100; i++)
	{
		Dec_Free(Dec[i]);
		Dec[i] = NULL;
	}
}
