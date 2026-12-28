// gens64: the sound of the YM2612 by another emulator (ym_audio.h, docs/ym2612-audio.md)
#undef min	// core_compat.h (forced): the std headers and ymfm need theirs
#undef max
#include <algorithm>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <vector>
#include "ymfm_opn.h"
#include "ym_resample.h"

extern "C" {
#include "ym_audio.h"
#include "ym2612.h"
#include "z80.h"
extern Z80_CONTEXT M_Z80;
extern int CPL_M68K, CPL_Z80, VDP_Num_Lines, Sound_Rate, Seg_Length;
extern int YM2612_Enable, DAC_Enable;
extern unsigned short YM2612Vol, DACVol;	// Sound > Volume Control (256 = 1.0)
int main68k_readOdometer(void);
}

int YM_Audio_Core = YM_AUDIO_YMFM;


// ymfm gives about 16 bits for the whole chip; in the mix of Gens its YM2612 is lower (calibrated on music)
#define YM_AUDIO_GAIN 1.5	// half of Gens' YM2612 level (user's choice 19.12: it was too loud next to the PSG)

// the time of a write in the frame, 0..1: the clock of the processor that writes (the Z80 while it
// runs, else the 68000; both start the frame at 0); the PSG's too (psg_audio.cpp)
extern "C" double Audio_Time_Override = -1;

extern "C" double Audio_Frame_Time(void)
{
	double t;
	if (Audio_Time_Override >= 0)
		return Audio_Time_Override > 1 ? 1 : Audio_Time_Override;
	if (M_Z80.Status & 0x01)	// Z80_RUNNING (z80_asm.c)
		t = (double) (uint32_t) z80_Read_Odo(&M_Z80) / ((double) CPL_Z80 * VDP_Num_Lines);
	else
		t = (double) (uint32_t) main68k_readOdometer() / ((double) CPL_M68K * VDP_Num_Lines);
	return t < 0 ? 0 : t > 1 ? 1 : t;
}

namespace {

double frame_time(void)
{
	return Audio_Frame_Time();
}

struct Event
{
	double t;
	uint8_t port, data, timer;	// timer: Gens' timer A overflow (no write)
};

// the chip heard: one interface for all (ymfm now, Nuked-OPN2 later)
class Chip
{
public:
	virtual ~Chip() { }
	virtual void reset() = 0;
	virtual void write(int port, int data) = 0;
	virtual void timer_a() = 0;	// Gens' timer A overflow: CSM key on of channel 3
	virtual void generate(int32_t *l, int32_t *r) = 0;	// one sample at clock / 144
};

template <class YM> class Ymfm_Chip : public Chip, public ymfm::ymfm_interface
{
public:
	Ymfm_Chip() : chip(*this) { chip.reset(); }
	void reset() override { chip.reset(); }
	void write(int port, int data) override { chip.write(port & 3, (uint8_t) data); }
	void timer_a() override { m_engine->engine_timer_expired(0); }
	void generate(int32_t *l, int32_t *r) override
	{
		typename YM::output_data o;
		chip.generate(&o, 1);
		*l = o.data[0];
		*r = o.data[1];
	}
private:
	YM chip;
};

Chip *make_chip(int core)
{
	if (core == YM_AUDIO_YMFM_3438)
		return new Ymfm_Chip<ymfm::ym3438>;
	return new Ymfm_Chip<ymfm::ym2612>;
}
int chip_core = -1;	// the kind of ymfm_chip

Chip *ymfm_chip;
std::vector<Event> events;
std::vector<int32_t> nat_l, nat_r;	// the frame at the chip's own rate (clock / 144)
double dc_xl, dc_xr, dc_yl, dc_yr;	// the DC blocker (the capacitors of the console): ymfm's level of silence is not 0
Ym_Resampler resampler;
std::vector<double> out_l, out_r;
double native_acc;			// the fraction of a sample left from the frames before
int clock_hz = 53693175 / 7;
uint8_t addr0;				// the address latch of port 0 (DAC data: 2A)
int hold;				// YM_Audio_Hold

void chip_write(int port, int data)
{
	if (!ymfm_chip)
		return;
	if ((port & 3) == 0)
		addr0 = (uint8_t) data;
	else if ((port & 3) == 1 && addr0 == 0x2A)
	{
		// the DAC is in the chip (channel 6): Sound > DAC off: silent (its 0 level); the DAC volume
		// scales its data around 0x80
		int v = DAC_Enable ? (DACVol > 256 ? 256 : DACVol) : 0;
		data = 0x80 + (((data & 0xFF) - 0x80) * v) / 256;
	}
	ymfm_chip->write(port, data);
}

} // namespace

extern "C" void YM_Audio_Init(int clock)
{
	if (clock > 0)
		clock_hz = clock;	// the YM2612_Reset that follows resets the chip (not while held)
}

extern "C" void YM_Audio_Hold(int on)
{
	hold = on;
}

extern "C" int Audio_Heard_Freeze = 0;

extern "C" void YM_Audio_Write(int port, int data)
{
	if (YM_Audio_Core == YM_AUDIO_GENS || hold || Audio_Heard_Freeze)
		return;
	Event e = { frame_time(), (uint8_t) (port & 3), (uint8_t) data, 0 };
	events.push_back(e);
}

extern "C" void YM_Audio_Timer_A(void)
{
	if (YM_Audio_Core == YM_AUDIO_GENS || hold || Audio_Heard_Freeze)
		return;
	Event e = { frame_time(), 0, 0, 1 };
	events.push_back(e);
}

// the chip again from the registers of Gens, the notes that sound in Gens keyed on
extern "C" void YM_Audio_Resync(void)
{
	if ((hold || Audio_Heard_Freeze) && ymfm_chip && chip_core == YM_Audio_Core)
		return;
	events.clear();
	if (YM_Audio_Core == YM_AUDIO_GENS)
		return;
	if (!ymfm_chip || chip_core != YM_Audio_Core)
	{
		delete ymfm_chip;
		ymfm_chip = make_chip(YM_Audio_Core);
		chip_core = YM_Audio_Core;
	}
	ymfm_chip->reset();
	for (int part = 0; part < 2; part++)
		for (int r = (part ? 0x30 : 0x22); r <= 0xB6; r++)
		{
			if (r == 0x23 || (r >= 0x24 && r <= 0x26) || r == 0x28 || r == 0x29 || r == 0x2A || (r > 0x2B && r < 0x30))
				continue;	// timers' values, key on/off, DAC data: not kept
			if ((r & 3) == 3 && r >= 0x30)
				continue;	// no channel / operator 4 in a group of 4
			if (r >= 0xA0 && r <= 0xAF)
				continue;	// the frequencies: in pairs below
			int v = YM2612.REG[part][r];
			if (r == 0x27)
				v &= 0xC0;	// the mode of channel 3, not the timers
			chip_write(part * 2, r);
			chip_write(part * 2 + 1, v);
		}
	// the frequencies (24.12): A4-A6 (block, high bits) only latch, A0-A2 apply the latch, so the high
	// register first; channel 3's special mode (part 0): AC-AE then A8-AA. In address order the latch was
	// empty when A0 was written: every note several octaves down until the game wrote it again
	for (int part = 0; part < 2; part++)
		for (int c = 0; c < 3; c++)
		{
			chip_write(part * 2, 0xA4 + c);
			chip_write(part * 2 + 1, YM2612.REG[part][0xA4 + c]);
			chip_write(part * 2, 0xA0 + c);
			chip_write(part * 2 + 1, YM2612.REG[part][0xA0 + c]);
			if (part == 0)
			{
				chip_write(0, 0xAC + c);
				chip_write(1, YM2612.REG[0][0xAC + c]);
				chip_write(0, 0xA8 + c);
				chip_write(1, YM2612.REG[0][0xA8 + c]);
			}
		}
	chip_write(0, 0x2A);
	chip_write(1, ((YM2612.DACdata >> 7) + 0x80) & 0xFF);
	// the notes that sound in Gens (its operators not in release): keyed on, so that a savestate or a
	// change of the chip does not leave silence until the game's next key on. Register 28: bits 4-7 are
	// operators 1-4, Gens' SLOT 0, 2, 1, 3
	for (int c = 0; c < 6; c++)
	{
		int keys = (YM2612_Slot_Sounds(c, 0) ? 0x10 : 0) | (YM2612_Slot_Sounds(c, 2) ? 0x20 : 0) |
			(YM2612_Slot_Sounds(c, 1) ? 0x40 : 0) | (YM2612_Slot_Sounds(c, 3) ? 0x80 : 0);
		if (keys)
		{
			chip_write(0, 0x28);
			chip_write(1, keys | (c < 3 ? c : c + 1));
		}
	}
}

extern "C" void YM_Audio_Set_Core(int core)
{
	YM_Audio_Core = core >= 0 && core < YM_AUDIO_COUNT ? core : YM_AUDIO_YMFM;
	YM_Audio_Resync();
}

extern "C" void YM_Audio_Frame(int *left, int *right, int length, int out)
{
	if (Audio_Heard_Freeze)
	{
		events.clear();
		return;	// 28.12: a frame ahead (Latency Compensation): the chip stays at the real frame
	}
	if (YM_Audio_Core == YM_AUDIO_GENS || !ymfm_chip || Sound_Rate <= 0)
	{
		events.clear();
		return;
	}
	// this frame's samples at the chip's rate: as many as fit with Seg_Length at Sound_Rate
	// (native_acc: how far the frame's start is past the last sample made, in samples of the chip)
	double step = (double) clock_hz / 144.0 / Sound_Rate;	// samples of the chip per output sample
	double start = native_acc;
	native_acc += step * (length > 0 ? length : Seg_Length);
	int n = (int) native_acc;
	native_acc -= n;
	nat_l.resize(n);
	nat_r.resize(n);
	std::stable_sort(events.begin(), events.end(), [](const Event &a, const Event &b) { return a.t < b.t; });
	int done = 0;
	auto run_to = [&](int to) {
		for (; done < to; done++)
			ymfm_chip->generate(&nat_l[done], &nat_r[done]);
	};
	for (const Event &e : events)
	{
		int at = (int) (e.t * n);
		run_to(at > n ? n : at);
		if (e.timer)
			ymfm_chip->timer_a();
		else
			chip_write(e.port, e.data);
	}
	events.clear();
	run_to(n);
	// to the output rate (ym_resample.h): the low-pass is in its kernel
	double cut = std::min(19500.0, 0.442 * Sound_Rate) / ((double) clock_hz / 144.0);
	if (length <= 0)
		return;
	out_l.resize(length);
	out_r.resize(length);
	resampler.frame(nat_l.data(), nat_r.data(), n, length, cut, start, step, out_l.data(), out_r.data());
	if (!(out && left && right && YM2612_Enable))
		return;	// not heard: the resampler took the frame anyway, it goes on smoothly
	double gain = YM_AUDIO_GAIN * YM2612Vol / 256.0;	// the YM2612 volume (the DAC too: it is in the chip)
	for (int j = 0; j < length; j++)
	{
		double xl = out_l[j], xr = out_r[j];
		dc_yl = xl - dc_xl + 0.9995 * dc_yl;
		dc_yr = xr - dc_xr + 0.9995 * dc_yr;
		dc_xl = xl;
		dc_xr = xr;
		left[j] += (int) lrint(dc_yl * gain);
		right[j] += (int) lrint(dc_yr * gain);
	}
}

