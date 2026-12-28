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

/* gens64 (27.12; 28.12: the filters of MiSTer's Genesis core): Sound > Low-Pass Filter, the analogue low-pass the
   console's output puts on its own sound (the YM2612, the PSG, the cartridge's). On the frame's samples in place, once
   a frame before anything takes them (the speakers, the WAV and video dumps); the emulation never reads them back, so
   movies, savestates and netplay don't see it. Off by default: the sound of Gens.
   The filters are those of Genesis_MiSTer (rtl/genesis_lpf.v, MIT licence, (c) 2019 Gregory Hogan, Soltan_G42;
   "adjusted according to real hardware using MDFourier"): IIR filters at 53.69 MHz / 504 = 106528 Hz there, moved to
   the output rate here through their analogue prototype (each pole and zero by the inverse bilinear transform, then
   the bilinear transform at Sound_Rate; the gain at DC kept):
   1 Mega Drive (Model 1): first order with a shelf, -3 dB near 3.1 kHz, down to about -11 dB;
   2 Mega Drive 2: the same kind on all the sound (-3 dB near 4 kHz, about -9 dB) and, on the FM alone before the PSG
     is mixed in, a second order one (flat to 6 kHz, -8 dB at 12 kHz): the YM2612 writes into Seg_FM_L / R meanwhile
     (Gens.cpp, ym2612.c, ym_audio.cpp: Sound_FM_Buffer);
   3 Minimal: first order near 8.5 kHz.
   What reaches the speakers past the console's filter on the hardware - the Mega CD's PCM and CD audio, the 32X's
   PWM, mixed in their own units - is added after it: those producers write into Seg_Ext_L / R while a filter is on
   (Gens.cpp), and Sound_Filter_Frame adds them to the filtered frame. */
int Sound_Console_Filter = 0;
int Seg_Ext_L[882] = {0}, Seg_Ext_R[882] = {0};
int Seg_FM_L[882] = {0}, Seg_FM_R[882] = {0};

/* a root of the filter at 106528 Hz moved to the output rate: z -> s (inverse bilinear) -> z' (bilinear) */
#define LPF_FS0 106528.0
static void lpf_move(double zr, double zi, double fs, double *orr, double *oi)
{
	/* s = 2 fs0 (z - 1) / (z + 1) */
	double dr = zr + 1.0, di = zi, nr = zr - 1.0, ni = zi, d = dr * dr + di * di, sr, si, k, ar, ai, br, bi, e;
	if (d < 1e-18)
	{
		*orr = -1.0;	/* a zero at Nyquist stays there */
		*oi = 0.0;
		return;
	}
	sr = 2.0 * LPF_FS0 * (nr * dr + ni * di) / d;
	si = 2.0 * LPF_FS0 * (ni * dr - nr * di) / d;
	/* z' = (1 + s / 2fs) / (1 - s / 2fs) */
	k = 1.0 / (2.0 * fs);
	ar = 1.0 + sr * k; ai = si * k;
	br = 1.0 - sr * k; bi = -si * k;
	e = br * br + bi * bi;
	*orr = (ar * br + ai * bi) / e;
	*oi = (ai * br - ar * bi) / e;
}

/* first order: y = b0 x + b1 x[n-1] - a1 y[n-1], from MiSTer's integers (scale 2^15: A2, B1, B2) */
static void lpf_first(double A2, double B1, double B2, double fs, float *c)
{
	double p = -A2 / 32768.0, z = -B2 / B1, pr, pi, zr, zi, g;
	lpf_move(p, 0.0, fs, &pr, &pi);
	lpf_move(z, 0.0, fs, &zr, &zi);
	/* H(z) = g (1 - zr z^-1) / (1 - pr z^-1), unity at DC (as MiSTer's) */
	g = (1.0 - pr) / (1.0 - zr);
	c[0] = (float) g;
	c[1] = (float) (-g * zr);
	c[2] = (float) (-pr);
}

/* second order: y = b0 x + b1 x1 + b2 x2 - a1 y1 - a2 y2, from MiSTer's (scale 2^14: A2, A3, B1, B2, B3) */
static void lpf_second(double A2, double A3, double B1, double B2, double B3, double fs, float *c)
{
	double a1 = A2 / 16384.0, a2 = A3 / 16384.0, b0 = B1, b1 = B2, b2 = B3;
	double pr, pi, qr, qi, z1r, z1i, z2r, z2i, disc, g, nb1, nb2, na1, na2;
	/* the poles: z^2 + a1 z + a2 = 0 (a complex pair here) */
	disc = a1 * a1 - 4.0 * a2;
	if (disc < 0)
	{
		lpf_move(-a1 / 2.0, sqrt(-disc) / 2.0, fs, &pr, &pi);
		na1 = -2.0 * pr;
		na2 = pr * pr + pi * pi;
	}
	else
	{
		lpf_move((-a1 + sqrt(disc)) / 2.0, 0.0, fs, &pr, &pi);
		lpf_move((-a1 - sqrt(disc)) / 2.0, 0.0, fs, &qr, &qi);
		na1 = -(pr + qr);
		na2 = pr * qr;
	}
	/* the zeros: b0 z^2 + b1 z + b2 = 0 (two real ones here) */
	disc = b1 * b1 - 4.0 * b0 * b2;
	if (disc < 0)
	{
		lpf_move(-b1 / (2.0 * b0), sqrt(-disc) / (2.0 * b0), fs, &z1r, &z1i);
		nb1 = -2.0 * z1r;
		nb2 = z1r * z1r + z1i * z1i;
	}
	else
	{
		lpf_move((-b1 + sqrt(disc)) / (2.0 * b0), 0.0, fs, &z1r, &z1i);
		lpf_move((-b1 - sqrt(disc)) / (2.0 * b0), 0.0, fs, &z2r, &z2i);
		nb1 = -(z1r + z2r);
		nb2 = z1r * z2r;
	}
	/* unity at DC, as MiSTer's (sum of B = 2^14 + A2 + A3) */
	g = (1.0 + na1 + na2) / (1.0 + nb1 + nb2);
	c[0] = (float) g;
	c[1] = (float) (g * nb1);
	c[2] = (float) (g * nb2);
	c[3] = (float) na1;
	c[4] = (float) na2;
}

void Sound_Filter_Frame(void)
{
	static float st[2][2], fm[2][4];
	static int rate, mode;
	static float g1[3], g2[5];	/* the filter on all the sound; Model 2's on the FM */
	int i, c, n = Seg_Length < 882 ? Seg_Length : 882;
	if (!Sound_Console_Filter)
	{
		memset(st, 0, sizeof(st));
		memset(fm, 0, sizeof(fm));
		memset(Seg_Ext_L, 0, sizeof(Seg_Ext_L));	/* (only after a switch in the frame) */
		memset(Seg_Ext_R, 0, sizeof(Seg_Ext_R));
		memset(Seg_FM_L, 0, sizeof(Seg_FM_L));
		memset(Seg_FM_R, 0, sizeof(Seg_FM_R));
		mode = 0;
		return;
	}
	if (rate != Sound_Rate || mode != Sound_Console_Filter)
	{
		double r;
		memset(st, 0, sizeof(st));
		memset(fm, 0, sizeof(fm));
		rate = Sound_Rate > 0 ? Sound_Rate : 44100;
		mode = Sound_Console_Filter;
		r = rate;
		if (mode == 2)
		{
			lpf_first(-26328, 12888, -6440, r, g1);	/* Model 2, measured around 3.96 kHz */
			lpf_second(-24704, 10728, 1083, 1204, 121, r, g2);	/* Model 2, the FM */
		}
		else if (mode == 3)
			lpf_first(-19088, 6840, 6840, r, g1);	/* "Minimal", 8.5 kHz */
		else
			lpf_first(-27504, 10528, -5264, r, g1);	/* Model 1, 3.1 kHz with an adjusted slope */
	}
	for (c = 0; c < 2; c++)
	{
		int *seg = c ? Seg_R : Seg_L, *ext = c ? Seg_Ext_R : Seg_Ext_L, *fmb = c ? Seg_FM_R : Seg_FM_L;
		float *q = st[c], *f = fm[c];
		for (i = 0; i < n; i++)
		{
			float x = (float) seg[i], y;
			if (mode == 2)
			{
				/* the FM alone first (direct form I: f[0], f[1] = x[n-1], x[n-2]; f[2], f[3] = y[n-1], y[n-2]) */
				float u = (float) fmb[i], v = g2[0] * u + g2[1] * f[0] + g2[2] * f[1] - g2[3] * f[2] - g2[4] * f[3];
				f[1] = f[0]; f[0] = u;
				f[3] = f[2]; f[2] = v;
				x += v;
			}
			/* q[0] = x[n-1], q[1] = y[n-1] */
			y = g1[0] * x + g1[1] * q[0] - g1[2] * q[1];
			q[0] = x;
			q[1] = y;
			seg[i] = (int) (y < 0 ? y - 0.5f : y + 0.5f) + ext[i];
		}
		for (i = 0; i < 2; i++)	/* no denormals in a long silence */
			if (q[i] > -1e-6f && q[i] < 1e-6f)
				q[i] = 0.0f;
		for (i = 0; i < 4; i++)
			if (f[i] > -1e-6f && f[i] < 1e-6f)
				f[i] = 0.0f;
		memset(ext, 0, sizeof(Seg_Ext_L));
		memset(fmb, 0, sizeof(Seg_FM_L));
	}
}
