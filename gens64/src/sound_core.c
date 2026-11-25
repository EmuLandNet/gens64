/* gens64: the sound of one frame as the core produces it (sound_core.h). Moved from G_dsound.cpp
   (Init_Sound), unchanged. */
#include <string.h>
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
