// gens64: the Sega CD PCM, the CD audio and the 32X PWM heard (cd32x_audio.h, docs/ym2612-audio.md)
//
// PCM (RF5C164): Gens steps the addresses of the channels once per output sample (the game reads them:
// they stay as they are); what it heard was the sample under the address at each output sample, so
// the chip's own steps (one per tick) landed on the output grid. Here pcm.c gives the output of every
// tick, at the rate where Gens' addresses run (31.8 kHz: Gens' figure, kept so that what is heard is
// what the game sees), with the sign of the data as the chip has it (bit 7 set: positive) and its
// limiter; each change is a band-limited step (snd_blip.h).
// PWM (32X): Gens added the PWM's last value once per scanline; here every shift of the FIFO is a step
// at its time (the cycle it was due), the value taken around the middle of the cycle (Gens: a fixed
// centre and different gains for the two halves).
// CD audio: Gens took the nearest sample when the output rate is not the CD's; here a windowed sinc
// (ym_resample.h). At 44100 Hz it is copied as it was.
#undef min
#undef max
#include <algorithm>
#include <stdint.h>
#include <math.h>
#include <vector>
#include "snd_blip.h"
#include "ym_resample.h"

extern "C" {
#include "cd32x_audio.h"
#include "ym_audio.h"
extern int Sound_Rate;
extern int PCM_Enable, Seg_Length;
extern unsigned int PWM_Enable;	// the PWM's enable and Sound > PWM at once (Gens)
extern unsigned short PCMVol, PWMVol;	// Sound > Volume Control (256 = 1.0)
}

double PCM_Audio_Tick;

namespace {

const double PWM_FULL = 36864;	// a full swing of the PWM: Gens' average (0x4000 times 1.5 / 3)

struct Stereo
{
	Snd_Blip l, r;
	double last_l = 0, last_r = 0;
	std::vector<double> bl, br;
	double dc_xl = 0, dc_yl = 0, dc_xr = 0, dc_yr = 0;
	bool used = false;	// a level this frame

	void set(double t, double vl, double vr)
	{
		l.add(t, vl - last_l);
		r.add(t, vr - last_r);
		last_l = vl;
		last_r = vr;
		used = true;
	}

	void begin(int length, double cut)
	{
		l.begin(length, cut);
		r.begin(length, cut);
	}

	// the frame out, without DC, at gain into left / right (if heard)
	void end(int *left, int *right, int length, bool heard, double gain)
	{
		bl.resize(length);
		br.resize(length);
		l.end(bl.data());
		r.end(br.data());
		used = false;
		if (!heard)
			return;
		for (int j = 0; j < length; j++)
		{
			dc_yl = bl[j] - dc_xl + 0.9995 * dc_yl;
			dc_xl = bl[j];
			dc_yr = br[j] - dc_xr + 0.9995 * dc_yr;
			dc_xr = br[j];
			left[j] += (int) lrint(dc_yl * gain);
			right[j] += (int) lrint(dc_yr * gain);
		}
	}
};

Stereo pcm, pwm;
int frame_len = 735;
bool begun;
Ym_Resampler cdda;

void begin_frame()
{
	if (begun)
		return;
	frame_len = Seg_Length;
	double cut = std::min(19500.0, 0.442 * Sound_Rate) / Sound_Rate;
	pcm.begin(frame_len, cut);
	pwm.begin(frame_len, cut);
	begun = true;
}

} // namespace

extern "C" int Audio_Heard_New(void)
{
	return YM_Audio_Core != YM_AUDIO_GENS;
}

extern "C" void PCM_Audio_Level(double t, int l, int r)
{
	if (Audio_Heard_Freeze)
		return;	// 28.12: a frame ahead (Latency Compensation)
	begin_frame();
	if (t < 0)
		t = 0;
	if (t > frame_len)
		t = frame_len;
	pcm.set(t, l, r);
}

extern "C" void PWM_Audio_Sample(double t, unsigned int l, unsigned int r, unsigned int cycle)
{
	// 25.12: silent until the game gives the PWM a sample: an empty FIFO reads 0, the bottom of the
	// swing, so the PWM's start (a cycle set, nothing written yet) jumped to -PWM_FULL / 2, and again to
	// the game's resting level when its samples came: two clicks at the start of every 32X game
	static bool playing;
	if (Audio_Heard_Freeze)
		return;
	if (!cycle)
	{
		playing = false;
		return;
	}
	if (!playing && !(l & 0xFFF) && !(r & 0xFFF))
		return;
	begin_frame();
	t = std::max(0.0, std::min(1.0, t)) * frame_len;
	double half = cycle / 2.0, k = PWM_FULL / cycle;
	double vl = ((double) (l & 0xFFF) - half) * k, vr = ((double) (r & 0xFFF) - half) * k;
	if (!playing)
	{
		// the first sample is where the PWM rests (rarely the exact middle: Sonic 32X's is ~ +4000):
		// taken as the level without a step (the DC filter takes off what is constant anyway)
		playing = true;
		pwm.last_l = vl;
		pwm.last_r = vr;
		return;
	}
	pwm.set(t, vl, vr);
}

extern "C" void CDDA_Audio_Convert(const short *in, int rate, int channels, int n, int *out_l, int *out_r, int out_n)
{
	std::vector<int32_t> l(n), r(n);
	for (int i = 0; i < n; i++)
	{
		l[i] = channels == 2 ? in[i * 2] : in[i];
		r[i] = channels == 2 ? in[i * 2 + 1] : in[i];
	}
	std::vector<double> ol(out_n), orr(out_n);
	// a sector in, its time at the output rate out: the same ratio every sector, nothing to carry
	cdda.frame(l.data(), r.data(), n, out_n, std::min(19500.0, 0.442 * Sound_Rate) / rate, 0.0, (double) n / out_n,
		ol.data(), orr.data());
	for (int j = 0; j < out_n; j++)
	{
		out_l[j] = (int) std::max(-32768L, std::min(32767L, lrint(ol[j])));
		out_r[j] = (int) std::max(-32768L, std::min(32767L, lrint(orr[j])));
	}
}

extern "C" void CD32X_Audio_Frame(int *left, int *right, int length, int out)
{
	if (length <= 0 || Audio_Heard_Freeze)
		return;
	if (!Audio_Heard_New() || Sound_Rate <= 0)
	{
		begun = false;
		PCM_Audio_Tick = 0;
		return;
	}
	if (!begun)
		begin_frame();	// nothing this frame: the levels hold
	if (length != frame_len)
	{
		begun = false;	// cannot happen (Seg_Length is the frame's length); nothing heard rather than wrong
		return;
	}
	bool heard = out && left && right;
	// the PCM: nothing from pcm.c this frame (Sound > PCM off, not a Sega CD game): silent
	if (!pcm.used && (pcm.last_l != 0 || pcm.last_r != 0))
		pcm.set(0, 0, 0);
	pcm.end(left, right, length, heard && PCM_Enable, PCMVol / 256.0);
	pwm.end(left, right, length, heard && (PWM_Enable & 0xFF), PWMVol / 256.0);
	PCM_Audio_Tick -= length;
	if (PCM_Audio_Tick < 0 || PCM_Audio_Tick > 4)
		PCM_Audio_Tick = 0;
	begun = false;
}
