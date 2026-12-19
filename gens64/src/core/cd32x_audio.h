/* gens64: the Sega CD PCM, the CD audio and the 32X PWM heard (cd32x_audio.cpp, docs/ym2612-audio.md).
   Gens' own code keeps doing all that the game sees (the PCM's addresses, the PWM's FIFO and
   interrupts, the CD audio buffer); these take its output at the right moments and render it at the
   output rate without the shortcuts of Gens. Active when YM_Audio_Core is not YM_AUDIO_GENS. */
#ifndef GENS64_CD32X_AUDIO_H
#define GENS64_CD32X_AUDIO_H

#ifdef __cplusplus
extern "C" {
#endif

int Audio_Heard_New(void);	/* not Gens' old sound */

/* the PCM's output (one tick of the chip) from t output samples into the frame */
void PCM_Audio_Level(double t, int l, int r);
extern double PCM_Audio_Tick;	/* the next tick, output samples from the frame's start */
/* the PWM's output after a shift, at the fraction t (0..1) of the frame; value: 0..cycle */
void PWM_Audio_Sample(double t, unsigned int l, unsigned int r, unsigned int cycle);
/* the CD audio of a sector: n frames at rate (channels 1 / 2) into out_n samples at the output rate */
void CDDA_Audio_Convert(const short *in, int rate, int channels, int n, int *out_l, int *out_r, int out_n);

void CD32X_Audio_Frame(int *left, int *right, int length, int out);	/* the end of a frame */

#ifdef __cplusplus
}
#endif

#endif
