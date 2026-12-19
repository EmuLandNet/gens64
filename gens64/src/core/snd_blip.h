// gens64: a band-limited step buffer (the idea of blip_buf by Shay Green, written anew): a sound that is
// a row of steps (the PSG, a DAC that holds its value) is put into the output rate with every step at
// its exact time and without the images that a step at a sample boundary would make. A step of size d
// at time t adds d times a windowed sinc (Kaiser, 64 taps, 512 phases interpolated, the same low-pass as
// ym_resample.h) to a buffer of differences; reading sums them up. Late by 32 output samples (0.7 ms).
#ifndef GENS64_SND_BLIP_H
#define GENS64_SND_BLIP_H

#include <algorithm>
#include <math.h>
#include <string.h>
#include <vector>

class Snd_Blip
{
public:
	enum { TAPS = 64, PHASES = 512 };

	// the frame: length output samples; cut: the cut-off as a fraction of the output rate
	void begin(int length, double cut)
	{
		if (cut != made_cut)
			make(cut);
		if ((int) diff.size() < length + TAPS + 2)
			diff.resize(length + TAPS + 2, 0.0);
		frame_len = length;
	}

	// a step of d at t output samples from the start of the frame (0 <= t <= length)
	void add(double t, double d)
	{
		if (d == 0)
			return;
		int i0 = (int) t;
		double f = t - i0;
		// between two phases of the table, linearly (the nearest phase alone leaves a timing error of
		// up to 1/1024 sample: noise at -50 dB under a high square)
		double fp = f * PHASES;
		int ph = (int) fp;
		double a = (fp - ph) * d, b = d - a;
		const double *k0 = &table[ph * TAPS], *k1 = k0 + TAPS;
		double *p = &diff[i0 + 1];
		for (int j = 0; j < TAPS; j++)
			p[j] += b * k0[j] + a * k1[j];
	}

	// the frame's output (the steps summed up), then the rest kept for the next frame
	void end(double *out)
	{
		int n = frame_len;
		for (int j = 0; j < n; j++)
		{
			level += diff[j];
			out[j] = level;
		}
		int rest = (int) diff.size() - n;
		memmove(&diff[0], &diff[n], rest * sizeof(double));
		memset(&diff[rest], 0, n * sizeof(double));
	}

	void clear()
	{
		std::fill(diff.begin(), diff.end(), 0.0);
		level = 0;
	}

private:
	std::vector<double> table, diff;
	double made_cut = -1, level = 0;
	int frame_len = 0;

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

	// table[phase][tap]: tap j of a step at fraction phase / PHASES lands on sample i0 + 1 + j, which is
	// x = j - (TAPS / 2 - 1) - phase / PHASES samples from the step's centre (the step + TAPS / 2)
	void make(double cut)
	{
		const double beta = 9.0;
		table.assign((PHASES + 1) * TAPS, 0);
		for (int p = 0; p <= PHASES; p++)
		{
			double sum = 0;
			for (int j = 0; j < TAPS; j++)
			{
				double x = j - (TAPS / 2 - 1) - (double) p / PHASES;
				double s = x == 0 ? 2 * cut : sin(2 * M_PI * cut * x) / (M_PI * x);
				double w = x / (TAPS / 2.0);
				w = fabs(w) >= 1 ? 0 : bessel_i0(beta * sqrt(1 - w * w)) / bessel_i0(beta);
				table[p * TAPS + j] = s * w;
				sum += s * w;
			}
			for (int j = 0; j < TAPS; j++)
				table[p * TAPS + j] /= sum;	// every step ends exactly at its size
		}
		made_cut = cut;
	}
};

#endif
