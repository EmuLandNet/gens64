/* gens64: the PSG heard (psg_audio.cpp): a write-only model fed by PSG_Write, rendered at its own tick */
#ifndef GENS64_PSG_AUDIO_H
#define GENS64_PSG_AUDIO_H

#ifdef __cplusplus
extern "C" {
#endif

void PSG_Audio_Init(int clock);	/* PSG_Init: the chip's clock (master / 15), and a reset */
void PSG_Audio_Write(int data);
void PSG_Audio_Frame(int *left, int *right, int length, int out);	/* at the end of a frame */

#ifdef __cplusplus
}
#endif

#endif
