// gens64: the sound of the YM2612 from the chip's rate (clock / 144, about 53 kHz) to the output rate
// (ym_audio.cpp): windowed sinc (Kaiser), 64 taps, 512 phases; the low-pass is in the kernel (19.5 kHz at
// 44100 Hz). Replaces a low-pass at the chip's rate and a linear step, which lost the highs (-2..-3 dB at
// 15-18 kHz) and let images through.
#ifndef GENS64_YM_RESAMPLE_H
#define GENS64_YM_RESAMPLE_H

#include <math.h>
#include <stdint.h>
#include <vector>

class Ym_Resampler
{
public:
	enum { TAPS = 64, PHASES = 512 };

	// one frame: n samples of the chip in, length samples out (added nothing: written to out_l / out_r).
	// cut: the cut-off as a fraction of the chip's rate
	void frame(const int32_t *l, const int32_t *r, int n, int length, double cut, double *out_l, double *out_r)
	{
		if (cut != made_cut)
			make(cut);
		// the buffer: the last TAPS samples of the frames before, then this frame
		bl.resize(TAPS + n);
		br.resize(TAPS + n);
		for (int i = 0; i < n; i++)
		{
			bl[TAPS + i] = l[i];
			br[TAPS + i] = r[i];
		}
		for (int j = 0; j < length; j++)
		{
			// the place of output j in this frame (as the linear step before: the last output on the last
			// sample), late by TAPS / 2 samples of the chip (0.6 ms) so that the kernel has its right half
			double q = TAPS / 2 + (double) (j + 1) * n / length - 1.0;
			int i0 = (int) q;
			double f = q - i0;
			int ph = (int) (f * PHASES + 0.5);
			const double *k = &table[ph * TAPS];
			const double *xl = &bl[i0 - TAPS / 2 + 1], *xr = &br[i0 - TAPS / 2 + 1];
			double sl = 0, sr = 0;
			for (int t = 0; t < TAPS; t++)
			{
				sl += xl[t] * k[t];
				sr += xr[t] * k[t];
			}
			out_l[j] = sl;
			out_r[j] = sr;
		}
		for (int i = 0; i < TAPS; i++)	// the history for the next frame
		{
			bl[i] = bl[n + i];
			br[i] = br[n + i];
		}
	}

private:
	std::vector<double> table, bl = std::vector<double>(TAPS), br = std::vector<double>(TAPS);
	double made_cut = -1;

	static double bessel_i0(double x)
	{
		double s = 1, t = 1;
		for (int k = 1; k < 30; k++)
		{
			t *= (x / (2 * k)) * (x / (2 * k));
			s += t;
		}
		return s;
	}

	// table[phase][tap]: tap t is at x = t - (TAPS / 2 - 1) - phase / PHASES samples from the place
	void make(double cut)
	{
		const double beta = 9.0;
		table.assign((PHASES + 1) * TAPS, 0);
		for (int p = 0; p <= PHASES; p++)
		{
			double sum = 0;
			for (int t = 0; t < TAPS; t++)
			{
				double x = t - (TAPS / 2 - 1) - (double) p / PHASES;
				double s = x == 0 ? 2 * cut : sin(2 * M_PI * cut * x) / (M_PI * x);
				double w = x / (TAPS / 2.0);
				w = fabs(w) >= 1 ? 0 : bessel_i0(beta * sqrt(1 - w * w)) / bessel_i0(beta);
				table[p * TAPS + t] = s * w;
				sum += s * w;
			}
			for (int t = 0; t < TAPS; t++)
				table[p * TAPS + t] /= sum;	// gain 1 at DC for every phase
		}
		made_cut = cut;
	}
};

#endif
