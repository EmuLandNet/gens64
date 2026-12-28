// gens64: the PSG heard (psg_audio.h, docs/ym2612-audio.md). The SN76489 of the Mega Drive's VDP (Sega's
// integrated version) runs here at its own tick (its clock / 16, 224 kHz NTSC); every write lands on its
// tick by the time in the frame of the processor that made it; every change of the output is a step put
// at its exact time into the output rate (snd_blip.h). Gens' PSG (psg.c) keeps its registers for
// savestates; when this one is heard, it renders nothing. The PSG is not readable: nothing here touches
// the emulation.
//
// The chip as documented by SMS Power and as Genesis Plus GX does it (verified there on 315-5313A):
// 10-bit tone counters, a period of 0 acts as 1; the output of a channel is its volume or 0; 2 dB per
// step of attenuation, 15 = off; noise: a 16-bit shift register (bits 0 and 3 feed back for white
// noise, bit 0 for periodic), reset to 0x8000 on a write to its register, shifted on every second
// expiry of its counter (0x10, 0x20, 0x40 ticks or tone 2's); a data byte goes to the latched register,
// volumes included. Levels: those of Genesis Plus GX (2800 per channel with its PSG preamp of 150 %,
// next to its FM of +-8191 per channel, which is ym_audio.cpp's ymfm at its gain of 1.5).
#undef min
#undef max
#include <algorithm>
#include <stdint.h>
#include <math.h>
#include <vector>
#include "snd_blip.h"

extern "C" {
#include "psg_audio.h"
#include "ym_audio.h"
extern int Sound_Rate;
extern int PSG_Enable;
extern unsigned short PSGVol;	// Sound > Volume Control (256 = 1.0)
double Audio_Frame_Time(void);	// ym_audio.cpp
}

namespace {

const double MAX_VOL = 2800 * 1.5;
const int FAST_PERIOD = 4;	// a tone this fast (28 kHz and up) is heard as its average: half its volume

struct Write { double t; uint8_t data; };

struct Psg
{
	int regs[8];
	int latch;
	int counter[4];
	int pol[4];	// the square of each generator, 0 / 1 (the noise: its counter's)
	int lfsr;
	double vol[4];

	void reset()
	{
		for (int i = 0; i < 8; i++)
			regs[i] = 0;
		for (int i = 0; i < 4; i++)
		{
			counter[i] = 0;
			pol[i] = 0;
			vol[i] = 0;	// power on: silent until the game sets the volumes
		}
		latch = 3;
		lfsr = 0x8000;
	}

	static double volume(int att)
	{
		return (att & 15) == 15 ? 0 : MAX_VOL * pow(10.0, -2.0 * (att & 15) / 20.0);
	}

	void write(int data)
	{
		int index;
		if (data & 0x80)
			latch = index = (data >> 4) & 7;
		else
			index = latch;
		switch (index)
		{
		case 0: case 2: case 4:	// tone periods: the latch byte sets the low 4 bits, a data byte the high 6
			if (data & 0x80)
				regs[index] = (regs[index] & 0x3F0) | (data & 0x0F);
			else
				regs[index] = (regs[index] & 0x00F) | ((data & 0x3F) << 4);
			break;
		case 6:	// noise control
			regs[6] = data & 7;
			lfsr = 0x8000;
			if ((regs[6] & 3) == 3)
				counter[3] = counter[2];
			break;
		default:	// volumes
			regs[index] = data & 15;
			vol[index >> 1] = volume(data);
			break;
		}
	}

	int period(int ch) const
	{
		int p = regs[ch * 2];
		return p ? p : 1;
	}

	void noise_edge()
	{
		pol[3] ^= 1;
		if (pol[3])	// shifted on the rising edge
		{
			int fb = (regs[6] & 4) ? ((lfsr ^ (lfsr >> 3)) & 1) : (lfsr & 1);
			lfsr = (lfsr >> 1) | (fb << 15);
		}
	}

	void tick()
	{
		for (int ch = 0; ch < 3; ch++)
		{
			if (--counter[ch] <= 0)
			{
				counter[ch] = period(ch);
				pol[ch] ^= 1;
				if (ch == 2 && (regs[6] & 3) == 3)
					noise_edge();
			}
		}
		if ((regs[6] & 3) != 3 && --counter[3] <= 0)
		{
			counter[3] = 0x10 << (regs[6] & 3);
			noise_edge();
		}
	}

	double level() const
	{
		double s = 0;
		for (int ch = 0; ch < 3; ch++)
			s += period(ch) <= FAST_PERIOD ? vol[ch] * 0.5 : (pol[ch] ? vol[ch] : 0);
		if (lfsr & 1)
			s += vol[3];
		return s;
	}
};

Psg psg;
std::vector<Write> writes;
Snd_Blip blip;
std::vector<double> buf;
double tick_hz = 3579545.0 / 16, tick_acc, last_level;
double dc_x, dc_y;

} // namespace

extern "C" void PSG_Audio_Init(int clock)
{
	if (clock > 0)
		tick_hz = clock / 16.0;
	psg.reset();
	writes.clear();
}

extern "C" void PSG_Audio_Write(int data)
{
	if (YM_Audio_Core == YM_AUDIO_GENS || Audio_Heard_Freeze)
		return;
	Write w = { Audio_Frame_Time(), (uint8_t) data };
	writes.push_back(w);
}

extern "C" void PSG_Audio_Frame(int *left, int *right, int length, int out)
{
	if (YM_Audio_Core == YM_AUDIO_GENS || Sound_Rate <= 0 || length <= 0 || Audio_Heard_Freeze)	// 28.12: a frame ahead
	{
		writes.clear();
		return;
	}
	// one steady clock: tick k of this frame is at (k + 1 - start) ticks from the frame's start, start
	// being how far that start is past the last tick made
	double rt = tick_hz / Sound_Rate;	// ticks per output sample
	double start = tick_acc;
	tick_acc += rt * length;
	int n = (int) tick_acc;
	tick_acc -= n;
	std::stable_sort(writes.begin(), writes.end(), [](const Write &a, const Write &b) { return a.t < b.t; });
	blip.begin(length, std::min(19500.0, 0.442 * Sound_Rate) / Sound_Rate);
	size_t w = 0;
	for (int k = 0; k < n; k++)
	{
		double t = (k + 1 - start) / rt;	// in output samples, 0 < t <= length
		while (w < writes.size() && writes[w].t * length <= t)
			psg.write(writes[w++].data);
		psg.tick();
		double lv = psg.level();
		if (lv != last_level)
		{
			blip.add(t, lv - last_level);
			last_level = lv;
		}
	}
	while (w < writes.size())
		psg.write(writes[w++].data);
	writes.clear();
	buf.resize(length);
	blip.end(buf.data());
	if (!(out && left && right && PSG_Enable))
		return;	// not heard: the chip and the buffer went on all the same
	double gain = PSGVol / 256.0;
	for (int j = 0; j < length; j++)
	{
		// without DC (the PSG's output is 0 / volume; the console's capacitors take the DC away)
		double x = buf[j];
		dc_y = x - dc_x + 0.9995 * dc_y;
		dc_x = x;
		int s = (int) lrint(dc_y * gain);
		left[j] += s;
		right[j] += s;
	}
}
