#ifndef _CD_FILE_H
#define _CD_FILE_H

#ifdef __cplusplus
extern "C" {
#endif

#define TYPE_ISO 1
#define TYPE_BIN 2
#define TYPE_MP3 3
#define TYPE_WAV 4
#define TYPE_CHD 5	/* gens64: track of a CHD image (cd_chd.c) */
#define TYPE_OGG 6	/* gens64: Ogg Vorbis file (cdda_dec.c) */
#define TYPE_FLAC 7	/* gens64: FLAC file (cdda_dec.c) */


struct _file_track {
	FILE *F;
	FILE *F_decoded;
	int Length;
	int Type;
	char filename [512];
	int Wav_Offset;	/* gens64: TYPE_WAV: file offset of the PCM data */
};

extern struct _file_track Tracks[100];

extern char cp_buf[2560];
extern char Track_Played;


int FILE_Init(void);
void FILE_End(void);
int Load_ISO(char *buf, char *iso_name);
void Unload_ISO(void);
int Load_CUE(char *buf, char *cue_name);
int Load_CHD(char *buf, char *chd_name);	/* gens64 */
void Get_CUE_ISO_Filename(char *fnamebuf, int fnamebuf_size, char *cue_name);
//int FILE_Read_One_CD_LBA(int lba);
int FILE_Read_One_LBA_CDC(void);
int FILE_Play_CD_LBA(int async);
int CUE_Is_MegaSD(const char *cue_name);	/* gens64: "REM LOOP" / "REM NOLOOP" in it */
void FILE_Get_Audio_Sector(int index, int lba, short *out);	/* gens64: 588 stereo samples, 44.1 kHz */
extern signed char g_cuefile_loop[100];
extern int g_cuefile_loop_offset[100];


#ifdef __cplusplus
};
#endif

#endif
