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

/* gens64 (27.12): Sound > Console Filter, the analogue low-pass the console's output puts on its own sound (the
   YM2612, the PSG, the cartridge's). On the frame's samples in place, once a frame before anything takes them (the
   speakers, the WAV and video dumps); the emulation never reads them back, so movies, savestates and netplay don't
   see it. Off by default: the sound of Gens.
   1 Mega Drive: two one-pole low-passes at 4.3 and 4.8 kHz, fitted to the Paprium soundtrack's MP3 (recorded on a
     Model 1) against Gens64's output within 0.4 dB from 1 to 13 kHz;
   2 Mega Drive 2: one second-order low-pass at 2.84 kHz with Q 1.0 - the Sallen-Key filter of the early Model 2
     boards (VA0-VA1.8) on the FM, its knee 2.84 kHz with the stock capacitors (consolemods.org, "Audio Circuit Mod");
     its Q is "too high" there and not measured anywhere found: 1.0 is an estimate.
   What reaches the speakers past the console's filter on the hardware - the Mega CD's PCM and CD audio, the 32X's
   PWM, mixed in their own units - is added after it: those producers write into Seg_Ext_L / R while a filter is on
   (Gens.cpp), and Sound_Filter_Frame adds them to the filtered frame. */
int Sound_Console_Filter = 0;
int Seg_Ext_L[882] = {0}, Seg_Ext_R[882] = {0};

void Sound_Filter_Frame(void)
{
	static float st[2][4];
	static int rate, mode;
	static float k1, k2, b0, b1, b2, a1, a2;
	int i, c, n = Seg_Length < 882 ? Seg_Length : 882;
	if (!Sound_Console_Filter)
	{
		memset(st, 0, sizeof(st));
		memset(Seg_Ext_L, 0, sizeof(Seg_Ext_L));	/* (only after a switch in the frame) */
		memset(Seg_Ext_R, 0, sizeof(Seg_Ext_R));
		mode = 0;
		return;
	}
	if (rate != Sound_Rate || mode != Sound_Console_Filter)
	{
		double r, w, al, cw;
		memset(st, 0, sizeof(st));
		rate = Sound_Rate > 0 ? Sound_Rate : 44100;
		mode = Sound_Console_Filter;
		r = rate;
		k1 = (float)(1.0 - exp(-2.0 * 3.14159265358979 * 4300.0 / r));
		k2 = (float)(1.0 - exp(-2.0 * 3.14159265358979 * 4800.0 / r));
		/* RBJ low-pass, f0 2840 Hz, Q 1.0 */
		w = 2.0 * 3.14159265358979 * 2840.0 / r;
		cw = cos(w);
		al = sin(w) / (2.0 * 1.0);
		b0 = (float)((1.0 - cw) / 2.0 / (1.0 + al));
		b1 = (float)((1.0 - cw) / (1.0 + al));
		b2 = b0;
		a1 = (float)(-2.0 * cw / (1.0 + al));
		a2 = (float)((1.0 - al) / (1.0 + al));
	}
	for (c = 0; c < 2; c++)
	{
		int *seg = c ? Seg_R : Seg_L, *ext = c ? Seg_Ext_R : Seg_Ext_L;
		float *q = st[c];
		for (i = 0; i < n; i++)
		{
			float x = (float)seg[i], y;
			if (mode == 2)
			{
				/* direct form I: q[0], q[1] = x[n-1], x[n-2]; q[2], q[3] = y[n-1], y[n-2] */
				y = b0 * x + b1 * q[0] + b2 * q[1] - a1 * q[2] - a2 * q[3];
				q[1] = q[0]; q[0] = x;
				q[3] = q[2]; q[2] = y;
			}
			else
			{
				q[0] += k1 * (x - q[0]);
				q[1] += k2 * (q[0] - q[1]);
				y = q[1];
			}
			seg[i] = (int)(y < 0 ? y - 0.5f : y + 0.5f) + ext[i];
		}
		for (i = 0; i < 4; i++)	/* no denormals in a long silence */
			if (q[i] > -1e-6f && q[i] < 1e-6f)
				q[i] = 0.0f;
		memset(ext, 0, sizeof(Seg_Ext_L));
	}
}
