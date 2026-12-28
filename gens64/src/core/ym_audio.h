/* gens64: the sound of the YM2612 by another emulator (ymfm; Nuked-OPN2 later), docs/ym2612-audio.md.
   The YM2612 of Gens (ym2612.c) keeps running as before: its registers, timers and status are what the
   68000 and the Z80 read, its state is in the savestates. The writes to it are also given to the chip
   chosen here, with their time in the frame; only its sound is heard (and goes into the dumps). */
#ifndef GENS64_YM_AUDIO_H
#define GENS64_YM_AUDIO_H

#ifdef __cplusplus
extern "C" {
#endif

/* YMFM: ymfm as the YM2612 (Mega Drive 1: its DAC's distortion at low levels); YMFM_3438: ymfm as the
   YM3438 of the later consoles (no distortion) */
enum { YM_AUDIO_GENS = 0, YM_AUDIO_YMFM = 1, YM_AUDIO_YMFM_3438 = 2, YM_AUDIO_COUNT };

extern int YM_Audio_Core;	/* [Sound] YM2612 Core: YM_AUDIO_* (gens64: ymfm by default) */

/* gens64 (28.12): the chips heard (ymfm, the PSG's, PCM / PWM / CDDA, the cartridges' MP3 / CD audio) are not in the
   savestates. While set (the frames ahead of Latency Compensation and the load of the state after them: Update_Frame_
   Adjusted), they take no writes, make no sound and are not reset or resynced: they go on from the real frame. */
extern int Audio_Heard_Freeze;

void YM_Audio_Set_Core(int core);		/* changes the chip heard (the new one takes the registers) */
void YM_Audio_Init(int clock);			/* YM2612_Init: the clock of the YM2612 (master / 7) */
void YM_Audio_Write(int port, int data);	/* YM2612_Write: every write, as the chip gets it */
void YM_Audio_Timer_A(void);			/* Gens' timer A overflowed (CSM mode: key on of channel 3) */
void YM_Audio_Resync(void);			/* around YM2612_Save / YM2612_Init / YM2612_Restore of a new rate or region: the chip heard goes on as it
   was (only its clock changes), no silence until the next notes */
void YM_Audio_Hold(int on);
int YM2612_Slot_Sounds(int ch, int slot);	/* ym2612.c */			/* reset, savestate: the chip again from the registers of Gens */
/* end of the frame: the frame's sound of the chip added to buf[0], buf[1] (length samples at the output
   rate); sound off (out == 0): the chip still runs */
void YM_Audio_Frame(int *left, int *right, int length, int out);
/* gens64 (24.12): the VGM player (fltk) gives the time of its writes in the frame itself (0..1; < 0: the
   processors' clocks as in a game) */
extern double Audio_Time_Override;

#ifdef __cplusplus
}
#endif
#endif
