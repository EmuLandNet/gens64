/***********************************************************/
/*                                                         */
/* PCM.C : PCM RF5C164 emulator                            */
/*                                                         */
/* This source is a part of Gens project                   */
/* Written by Stéphane Dallongeville (gens@consolemul.com) */
/* Copyright (c) 2002 by Stéphane Dallongeville            */
/*                                                         */
/***********************************************************/

#include <stdio.h>
#include "pcm.h"
#include "cd_sys.h"
#include "star_68k.h"
#include "Mem_M68k.h"
#include <memory.h>
#include "cd32x_audio.h"	/* gens64: the PCM heard */

#define PCM_STEP_SHIFT 11

struct pcm_chip_ PCM_Chip;
unsigned char Ram_PCM[64 * 1024];
int PCM_Volume_Tab[256 * 256];
int PCM_Enable;
unsigned short PCMVol = 256;

/* initialise the pcm chip */
int Init_PCM(int Rate)
{
	int i, j, out;
	
	
	for(i = 0; i < 0x100; i++)
	{
		for(j = 0; j < 0x100; j++)
		{
			if (i & 0x80)
			{
				out = - (i & 0x7F);
				out *= j;
				PCM_Volume_Tab[(j << 8) + i] = out;
			}
			else
			{
				out = i * j;
				PCM_Volume_Tab[(j << 8) + i] = out;
			}
		}
	}

	Reset_PCM();
	Set_Rate_PCM(Rate);

	return 0;
}

/* reset the pcm chip */
void Reset_PCM(void)
{
	int i;

	memset(Ram_PCM, 0, 64 * 1024);

	PCM_Chip.Enable = 0;

	/* clear channel registers */
	for (i = 0; i < 8; i++)
	{
		PCM_Chip.Channel[i].Enable = 0;
		PCM_Chip.Channel[i].ENV = 0;
		PCM_Chip.Channel[i].PAN = 0;
		PCM_Chip.Channel[i].St_Addr = 0;
		PCM_Chip.Channel[i].Addr = 0;
		PCM_Chip.Channel[i].Loop_Addr = 0;
		PCM_Chip.Channel[i].Step = 0;
		PCM_Chip.Channel[i].Step_B = 0;
		PCM_Chip.Channel[i].Data = 0;
	}
	PCM_Chip.Bank = 0; // Modif N. -- added, was never initialized before 
}

/* gens64: the 32-bit builds compute the step on the x87 FPU, where the float product is exact (it
   is not rounded to float before the truncation); SSE (x86-64) would round it. A double product of
   the two values is exact too (16 x 24 bits): same steps on every target. */
#define PCM_STEP(b) ((int) ((double) (float) (b) * (double) PCM_Chip.Rate))

/* Change sample rate of PCM */
void Set_Rate_PCM(int Rate)
{
	int i;
	
	if (Rate == 0) return;
	
//	PCM_Chip.Rate = (float) (32 * 1024) / (float) Rate;
	PCM_Chip.Rate = (float) (31.8 * 1024) / (float) Rate;

	for(i = 0; i < 8; i++)
	{
		PCM_Chip.Channel[i].Step = PCM_STEP(PCM_Chip.Channel[i].Step_B);
	}
}

/* write pcm register */
void Write_PCM_Reg(unsigned int Reg, unsigned int Data)
{
	Data &= 0xFF;

	switch (Reg)
	{
		case 0x00: /* evelope register */
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].ENV = Data;
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].MUL_L = (Data * (PCM_Chip.Channel[PCM_Chip.Cur_Chan].PAN & 0x0F)) >> 5;
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].MUL_R = (Data * (PCM_Chip.Channel[PCM_Chip.Cur_Chan].PAN >> 4)) >> 5;
			break;

		case 0x01: /* pan register */
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].PAN = Data;
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].MUL_L = ((Data & 0x0F) * PCM_Chip.Channel[PCM_Chip.Cur_Chan].ENV) >> 5;
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].MUL_R = ((Data >> 4) * PCM_Chip.Channel[PCM_Chip.Cur_Chan].ENV) >> 5;
			break;

		case 0x02: /* frequency step (LB) registers */
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].Step_B &= 0xFF00;
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].Step_B += Data;
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].Step = PCM_STEP(PCM_Chip.Channel[PCM_Chip.Cur_Chan].Step_B);

#ifdef DEBUG_CD
			fprintf(debug_SCD_file, "PCM : Step low = %.2X   Step calculated = %.8X\n", Data, PCM_Chip.Channel[PCM_Chip.Cur_Chan].Step);
#endif
			break;

		case 0x03: /* frequency step (HB) registers */
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].Step_B &= 0x00FF;
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].Step_B += Data << 8;
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].Step = PCM_STEP(PCM_Chip.Channel[PCM_Chip.Cur_Chan].Step_B);

#ifdef DEBUG_CD
			fprintf(debug_SCD_file, "PCM : Step high = %.2X   Step calculated = %.8X\n", Data, PCM_Chip.Channel[PCM_Chip.Cur_Chan].Step);
#endif
			break;

		case 0x04:
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].Loop_Addr &= 0xFF00;
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].Loop_Addr += Data;

#ifdef DEBUG_CD
			fprintf(debug_SCD_file, "PCM : Loop low = %.2X   Loop = %.8X\n", Data, PCM_Chip.Channel[PCM_Chip.Cur_Chan].Loop_Addr);
#endif
			break;

		case 0x05: /* loop address registers */
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].Loop_Addr &= 0x00FF;
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].Loop_Addr += Data << 8;

#ifdef DEBUG_CD
			fprintf(debug_SCD_file, "PCM : Loop high = %.2X   Loop = %.8X\n", Data, PCM_Chip.Channel[PCM_Chip.Cur_Chan].Loop_Addr);
#endif
			break;

		case 0x06: /* start address registers */
			PCM_Chip.Channel[PCM_Chip.Cur_Chan].St_Addr = Data << (PCM_STEP_SHIFT + 8);
//			PCM_Chip.Channel[PCM_Chip.Cur_Chan].Addr = PCM_Chip.Channel[PCM_Chip.Cur_Chan].St_Addr;

#ifdef DEBUG_CD
			fprintf(debug_SCD_file, "PCM : Start addr = %.2X   New Addr = %.8X\n", Data, PCM_Chip.Channel[PCM_Chip.Cur_Chan].Addr);
#endif
			break;

		case 0x07: /* control register */
			/* mod is H */
			if (Data & 0x40)
			{
				/* select channel */
				PCM_Chip.Cur_Chan = Data & 0x07;
			}
			/* mod is L */
			else
			{
				/* pcm ram bank select */
				PCM_Chip.Bank = (Data & 0x0F) << 12;
			}

			/* sounding bit */
			if (Data & 0x80)
			{
				PCM_Chip.Enable = 0xFF;		// Used as mask
			}
			else
			{
				PCM_Chip.Enable = 0;
			}

#ifdef DEBUG_CD
			fprintf(debug_SCD_file, "PCM : General Enable = %.2X\n", Data);
#endif
			break;

		case 0x08: /* sound on/off register */
			Data ^= 0xFF;

#ifdef DEBUG_CD
			fprintf(debug_SCD_file, "PCM : Channel Enable = %.2X\n", Data);
#endif

			if (!PCM_Chip.Channel[0].Enable)
			{
				PCM_Chip.Channel[0].Addr = PCM_Chip.Channel[0].St_Addr;
			}

			if (!PCM_Chip.Channel[1].Enable)
			{
				PCM_Chip.Channel[1].Addr = PCM_Chip.Channel[1].St_Addr;
			}

			if (!PCM_Chip.Channel[2].Enable)
			{
				PCM_Chip.Channel[2].Addr = PCM_Chip.Channel[2].St_Addr;
			}

			if (!PCM_Chip.Channel[3].Enable)
			{
				PCM_Chip.Channel[3].Addr = PCM_Chip.Channel[3].St_Addr;
			}

			if (!PCM_Chip.Channel[4].Enable)
			{
				PCM_Chip.Channel[4].Addr = PCM_Chip.Channel[4].St_Addr;
			}

			if (!PCM_Chip.Channel[5].Enable)
			{
				PCM_Chip.Channel[5].Addr = PCM_Chip.Channel[5].St_Addr;
			}

			if (!PCM_Chip.Channel[6].Enable)
			{
				PCM_Chip.Channel[6].Addr = PCM_Chip.Channel[6].St_Addr;
			}

			if (!PCM_Chip.Channel[7].Enable)
			{
				PCM_Chip.Channel[7].Addr = PCM_Chip.Channel[7].St_Addr;
			}

			PCM_Chip.Channel[0].Enable = Data & 0x01;
			PCM_Chip.Channel[1].Enable = Data & 0x02;
			PCM_Chip.Channel[2].Enable = Data & 0x04;
			PCM_Chip.Channel[3].Enable = Data & 0x08;
			PCM_Chip.Channel[4].Enable = Data & 0x10;
			PCM_Chip.Channel[5].Enable = Data & 0x20;
			PCM_Chip.Channel[6].Enable = Data & 0x40;
			PCM_Chip.Channel[7].Enable = Data & 0x80;
	}
}


/* gens64: the PCM heard (cd32x_audio.cpp). For each output sample of the chunk, the address each
   channel had at its start (after a loop); the chip's ticks (at Gens' 31.8 kHz) in between take the
   address that far into the step, and their output goes on as a band-limited step. */
#define PCM_HEARD_MAX 1024
static unsigned int pcm_heard_addr[8][PCM_HEARD_MAX];
static unsigned char pcm_heard_on[8][PCM_HEARD_MAX];
extern int Seg_L[], Seg_Junk[], disableSound2, Sound_Rate;

static void pcm_heard_chunk(int *bufL, int Length)
{
	int off = (int) (bufL - (disableSound2 ? Seg_Junk : Seg_L)), i, j;
	double dt, t;

	if (Sound_Rate <= 0 || Length <= 0) return;
	if (Length > PCM_HEARD_MAX) Length = PCM_HEARD_MAX;
	dt = (double) Sound_Rate / 31800.0;
	if (PCM_Audio_Tick < off) PCM_Audio_Tick = off;
	for (t = PCM_Audio_Tick; t < off + Length; t += dt)
	{
		double f = t - off;
		int l = 0, r = 0;
		j = (int) f;
		f -= j;
		if (PCM_Chip.Enable)
		{
			for (i = 0; i < 8; i++)
			{
				struct pcm_chan_ *CH = &PCM_Chip.Channel[i];
				unsigned int a, d;
				int v;
				if (!pcm_heard_on[i][j]) continue;
				a = pcm_heard_addr[i][j];
				d = Ram_PCM[((a + (unsigned int) (f * CH->Step)) >> PCM_STEP_SHIFT) & 0xFFFF];
				if (d == 0xFF)	/* a loop mark in the step: the sample at its start */
					d = Ram_PCM[(a >> PCM_STEP_SHIFT) & 0xFFFF];
				if (d == 0xFF) continue;
				v = (d & 0x80) ? (int) (d & 0x7F) : -(int) (d & 0x7F);	/* bit 7 set: positive */
				l += (v * (int) CH->ENV * (int) (CH->PAN & 0x0F)) >> 5;
				r += (v * (int) CH->ENV * (int) (CH->PAN >> 4)) >> 5;
			}
		}
		if (l < -32768) l = -32768; else if (l > 32767) l = 32767;	/* the chip's limiter */
		if (r < -32768) r = -32768; else if (r > 32767) r = 32767;
		PCM_Audio_Level(t, l, r);
	}
	PCM_Audio_Tick = t;
}

int Update_PCM(int **buf, int Length)
{
	int i, j;
	int *bufL, *bufR;
	//int *volL, *volR;
	unsigned int Addr, k;
	struct pcm_chan_ *CH;

	/* gens64: the new sound hears pcm_heard_chunk; what follows still runs for the addresses the game
	   reads, without adding to the buffers */
	int heard = Audio_Heard_New(), hlen = Length < PCM_HEARD_MAX ? Length : PCM_HEARD_MAX;
	if (heard)
		for (i = 0; i < 8; i++) memset(pcm_heard_on[i], 0, hlen);

	// if PCM disable, no sound
	if (!PCM_Chip.Enable)
	{
		if (heard) pcm_heard_chunk(buf[0], Length);
		return 1;
	}

	bufL = buf[0];
	bufR = buf[1];
		
/*
	// faster for short update
	for (j = 0; j < Length; j++)
	{
		for (i = 0; i < 8; i++)
		{
			CH = &(PCM_Chip.Channel[i]);

			// only loop when sounding and on
			if (CH->Enable)
			{
				Addr = CH->Addr >> PCM_STEP_SHIFT;

				if (Addr & 0x10000)
				{
					for(k = CH->Old_Addr; k < 0x10000; k++)
					{
						if (Ram_PCM[k] == 0xFF)
						{
							CH->Old_Addr = Addr = CH->Loop_Addr;
							CH->Addr = Addr << PCM_STEP_SHIFT;
							break;
						}
					}

					if (Addr & 0x10000)
					{
						//CH->Addr -= CH->Step;
						CH->Enable = 0;
						break;
					}
				}
				else
				{
					for(k = CH->Old_Addr; k <= Addr; k++)
					{
						if (Ram_PCM[k] == 0xFF)
						{
							CH->Old_Addr = Addr = CH->Loop_Addr;
							CH->Addr = Addr << PCM_STEP_SHIFT;
							break;
						}
					}
				}

				// test for loop signal
				if (Ram_PCM[Addr] == 0xFF)
				{
					Addr = CH->Loop_Addr;
					CH->Addr = Addr << PCM_STEP_SHIFT;
				}

				if (Ram_PCM[Addr] & 0x80)
				{
					CH->Data = Ram_PCM[Addr] & 0x7F;
					bufL[j] -= CH->Data * CH->MUL_L;
					bufR[j] -= CH->Data * CH->MUL_R;
				}
				else
				{
					CH->Data = Ram_PCM[Addr];
					bufL[j] += CH->Data * CH->MUL_L;
					bufR[j] += CH->Data * CH->MUL_R;
				}

				// update address register
//				CH->Addr = (CH->Addr + CH->Step) & 0x7FFFFFF;
				CH->Addr += CH->Step;
				CH->Old_Addr = Addr + 1;
			}
		}
	}
*/

	// for long update
	for (i = 0; i < 8; i++)
	{
		CH = &(PCM_Chip.Channel[i]);

		// only loop when sounding and on
		if (CH->Enable)
		{
			Addr = CH->Addr >> PCM_STEP_SHIFT;

//			volL = &(PCM_Volume_Tab[CH->MUL_L << 8]);
//			volR = &(PCM_Volume_Tab[CH->MUL_R << 8]);

			for (j = 0; j < Length; j++)
			{
				// test for loop signal
				if (Ram_PCM[Addr] == 0xFF)
				{
					CH->Addr = (Addr = CH->Loop_Addr) << PCM_STEP_SHIFT;
					if (Ram_PCM[Addr] == 0xFF) break;
					else j--;
				}
				else
				{
/*
					CH->Data = Ram_PCM[Addr];
					
					bufL[j] += volL[CH->Data];
					bufR[j] += volR[CH->Data];
*/
					if (heard)
					{
						if (j < PCM_HEARD_MAX)
						{
							pcm_heard_addr[i][j] = CH->Addr;
							pcm_heard_on[i][j] = 1;
						}
						CH->Data = (Ram_PCM[Addr] & 0x80) ? (Ram_PCM[Addr] & 0x7F) : Ram_PCM[Addr];
					}
					else if (Ram_PCM[Addr] & 0x80)
					{
						CH->Data = Ram_PCM[Addr] & 0x7F;
						bufL[j] -= (int)(((CH->Data * CH->MUL_L) * PCMVol) >> 8);
						bufR[j] -= (int)(((CH->Data * CH->MUL_R) * PCMVol) >> 8);
					}
					else
					{
						CH->Data = Ram_PCM[Addr];
						bufL[j] += (int)(((CH->Data * CH->MUL_L) * PCMVol) >> 8);
						bufR[j] += (int)(((CH->Data * CH->MUL_R) * PCMVol) >> 8);
					}

					// update address register
					k = Addr + 1;
					CH->Addr = (CH->Addr + CH->Step) & 0x7FFFFFF;
					Addr = CH->Addr >> PCM_STEP_SHIFT;

					for(; k < Addr; k++)
					{
						if (Ram_PCM[k] == 0xFF)
						{
							CH->Addr = (Addr = CH->Loop_Addr) << PCM_STEP_SHIFT;
							break;
						}
					}
				}
			}

			if (Ram_PCM[Addr] == 0xFF)
			{
				CH->Addr = CH->Loop_Addr << PCM_STEP_SHIFT;
			}
		}
	}

	if (heard) pcm_heard_chunk(bufL, Length);
	return 0;
}


