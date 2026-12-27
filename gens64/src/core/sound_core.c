/* gens64: the sound of one frame as the core produces it (sound_core.h). Moved from G_dsound.cpp
   (Init_Sound), unchanged. */
#include <string.h>
#include <math.h>
#include "sound_core.h"

extern int CPU_Mode;	/* 1: PAL (50 Hz, 312 lines), 0: NTSC (60 Hz, 262 lines) */

int Seg_L[882] = {0}, Seg_R[882] = {0};
int Seg_Length;
int Sound_Rate = 44100; //Sound defaults to 44100, instead of 22050, nitsuja did this, I agree

unsigned int Sound_Interpol[882];
unsigned int Sound_Extrapol[312][2];

void Sound_Set_Tables(void)
{
	int i;

	switch (Sound_Rate)
	{
		case 11025:
			if (CPU_Mode)
				Seg_Length = 220;
			else
				Seg_Length = 184;
			break;
			
		case 22050:
			if (CPU_Mode)
				Seg_Length = 441;
			else
				Seg_Length = 368;
			break;
			
		case 44100:
			if (CPU_Mode)
				Seg_Length = 882;
			else
				Seg_Length = 735;
			break;
	}

	if (CPU_Mode)
	{
		for(i = 0; i < 312; i++)
		{
			Sound_Extrapol[i][0] = ((Seg_Length * i) / 312);
			Sound_Extrapol[i][1] = (((Seg_Length * (i + 1)) / 312) - Sound_Extrapol[i][0]);
		}

		for(i = 0; i < Seg_Length; i++)
			Sound_Interpol[i] = ((312 * i) / Seg_Length);
	}
	else
	{
		for(i = 0; i < 262; i++)
		{
			Sound_Extrapol[i][0] = ((Seg_Length * i) / 262);
			Sound_Extrapol[i][1] = (((Seg_Length * (i + 1)) / 262) - Sound_Extrapol[i][0]);
		}

		for(i = 0; i < Seg_Length; i++)
			Sound_Interpol[i] = ((262 * i) / Seg_Length);
	}

	memset(Seg_L, 0, Seg_Length << 2);
	memset(Seg_R, 0, Seg_Length << 2);
}

/* gens64 (27.12): Sound > Console Filter, the analogue low-pass the console's output puts on all its sound (two
   one-pole low-passes at 4.3 and 4.8 kHz: fitted to the Paprium soundtrack's MP3 against Gens64's output within
   0.4 dB from 1 to 13 kHz). On the frame's samples in place, once a frame before anything takes them (the speakers,
   the WAV and video dumps); the emulation never reads them back, so movies, savestates and netplay don't see it.
   Off by default: the sound of Gens. */
int Sound_Console_Filter = 0;

void Sound_Filter_Frame(void)
{
	static float st[2][2];
	static int rate;
	static float k1, k2;
	int i, c;
	if (!Sound_Console_Filter)
	{
		memset(st, 0, sizeof(st));
		return;
	}
	if (rate != Sound_Rate)
	{
		rate = Sound_Rate > 0 ? Sound_Rate : 44100;
		k1 = (float)(1.0 - exp(-2.0 * 3.14159265358979 * 4300.0 / rate));
		k2 = (float)(1.0 - exp(-2.0 * 3.14159265358979 * 4800.0 / rate));
	}
	for (c = 0; c < 2; c++)
	{
		int *seg = c ? Seg_R : Seg_L;
		float a = st[c][0], b = st[c][1];
		for (i = 0; i < Seg_Length && i < 882; i++)
		{
			a += k1 * ((float)seg[i] - a);
			b += k2 * (a - b);
			seg[i] = (int)(b < 0 ? b - 0.5f : b + 0.5f);
		}
		st[c][0] = (a > -1e-6f && a < 1e-6f) ? 0.0f : a;	/* no denormals in a long silence */
		st[c][1] = (b > -1e-6f && b < 1e-6f) ? 0.0f : b;
	}
}
