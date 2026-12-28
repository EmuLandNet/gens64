/* gens64: the sound of one frame as the core produces it (docs/core-split.md). The sound chips
   (ym2612.c, psg.c, pcm.c, pwm.c, cdda) add their samples into Seg_L/Seg_R, one segment (frame) of
   Seg_Length samples at Sound_Rate; the interface takes them out (G_dsound.cpp: DirectSound, WAV/AVI). */
#ifndef GENS64_SOUND_CORE_H
#define GENS64_SOUND_CORE_H

#ifdef __cplusplus
extern "C" {
#endif

extern int Sound_Rate;			/* 11025, 22050 or 44100 */
extern int Seg_L[882], Seg_R[882];	/* the samples of the frame (left, right) */
extern int Seg_Length;			/* samples in a frame: Sound_Rate / 60 or / 50 */

/* scan line -> place in the segment, and back */
extern unsigned int Sound_Interpol[882];
extern unsigned int Sound_Extrapol[312][2];

/* Seg_Length and the scan line tables for Sound_Rate and CPU_Mode (PAL/NTSC); clears the
   segment. Init_Sound (G_dsound.cpp) calls it, as before, when the sound output starts. */
void Sound_Set_Tables(void);

/* Sound > Console Filter (27.12): the console's analogue low-pass on the frame's samples, in place, once a frame
   before the interface takes them, then the units past it (Seg_Ext) added; off by default */
extern int Sound_Console_Filter;	/* 0 off, 1 Mega Drive, 2 Mega Drive 2, 3 Minimal */
extern int Seg_FM_L[882], Seg_FM_R[882];	/* the YM2612 apart while the Mega Drive 2 filter is on (28.12) */
extern int Seg_Ext_L[882], Seg_Ext_R[882];	/* what is mixed after the filter (Sega CD, 32X), while it is on */
void Sound_Filter_Frame(void);

#ifdef __cplusplus
}
#endif

#endif
