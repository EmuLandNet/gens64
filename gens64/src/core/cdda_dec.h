#ifndef CDDA_DEC_H
#define CDDA_DEC_H

/* gens64: Sega CD audio tracks from MP3, Ogg Vorbis and FLAC files, decoded as they play (cdda_dec.c) */

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

int MP3_Get_Bitrate(FILE *f);
int CDDA_Length(FILE *f, int type);
void CDDA_Play_Sector(int track, int sector);
void CDDA_Get_Sector(int track, int sector, short *out);	/* 588 stereo samples at 44.1 kHz (the MegaSD) */
void CDDA_Close_All(void);

#ifdef __cplusplus
}
#endif

#endif
