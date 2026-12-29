#include <stdio.h>
#include "gens.h"
#include "rom.h"
#include "mem_M68K.h"
#include "mem_S68K.h"
#include "mem_SH2.h"
#include "ym2612.h"
#include "ym_audio.h"	// gens64
#include "psg_audio.h"	// gens64
#include "cd32x_audio.h"	// gens64
#include "psg.h"
#include "Cpu_68k.h"
#include "Cpu_Z80.h"
#include "Cpu_SH2.h"
#include "z80.h"
#include "vdp_io.h"
#include "vdp_rend.h"
#include "vdp_32X.h"
#include "io.h"
#include "misc.h"
#include "save.h"
#include "ggenie.h"
#include "cd_sys.h"
#include "LC89510.h"
#include "gfx_cd.h"
#include "pcm.h"
#include "pwm.h"
#include "cd_sys.h"
#include "cd_file.h"
#include "movie.h"
#include "luascript.h"
#include "yx5200.h"
#include "megasd_cd.h"
#include "flash_cfi.h"
#include "megasd.h"
#include "Mem_Z80.h"
#include "svp.h"
#include "sfteam.h"
extern "C" void Gens64_Update_Ram_Write_Hook(void); extern "C" int Gens64_Prefetch_Hack; extern "C" void Gens64_Prefetch_Flush(void); // gens64: Mem_M68k_asm.c
#include "paprium.h"
#include "core_host.h"
#include "core_state.h"
#include "sound_core.h"	// gens64: instead of the interface headers

// gens64 (25.12): in Sega CD mode 1 the sub 68000 stopped (reset or bus request, S68K_State != 1) runs no
// instruction: Starscream runs one per call without cycles, and while the cartridge unpacked the BIOS into
// the program RAM, the sub CPU in reset wrote over its vectors (the Mode 1 hacks of Earthworm Jim 2,
// Top Gear 2 hung). Not changed in mode 2 (r341: the movies keep their sync).
#define sub68k_exec(c) ((SegaCD_Mode1 && S68K_State != 1) ? 0 : (sub68k_exec)(c))


// uncomment this to run a simple test every frame for potential desyncs
// you do not need to start any movie for the test to work, just play
// expect it to be pretty slow, though
//#define TEST_GENESIS_FOR_DESYNCS

// uncomment this to test the sega-cd specific parts of the savestates for desyncs
// (you should still use TEST_GENESIS_FOR_DESYNCS to test for desyncs in sega cd games,
//  the only reason to use this instead is to do an extra-finicky check that could fail earlier)
// IMPORTANT: in Visual Studio you'll need to increase the Stack Reserve Size
// to something like 4194304 in your Project Settings > Linker > System tab
// otherwise this will give you a stack overflow error
//#define TEST_SEGACD_FOR_DESYNCS

// uncomment this to test the 32x-specific parts of the savestates for desyncs
//#define TEST_32X_FOR_DESYNCS

// uncomment this in addition to one of the above to allow for
// calling DesyncDetection from elsewhere without forcing it on all frame updates
//#define MANUAL_DESYNC_CHECKS_ONLY

#if defined(TEST_GENESIS_FOR_DESYNCS) || defined(TEST_SEGACD_FOR_DESYNCS) || defined(TEST_32X_FOR_DESYNCS)
	#define TEST_FOR_DESYNCS
	#include <assert.h>
	#include <map>

#ifdef TEST_GENESIS_FOR_DESYNCS
	static const int CHECKED_STATE_LENGTH = GENESIS_STATE_LENGTH;
	#define Export_Func Export_Genesis
	#if defined(TEST_SEGACD_FOR_DESYNCS) || defined(TEST_32X_FOR_DESYNCS)
		#error Sorry, only one of TEST_GENESIS_FOR_DESYNCS, TEST_SEGACD_FOR_DESYNCS, TEST_32X_FOR_DESYNCS can be defined at a time
	#endif
#elif defined(TEST_SEGACD_FOR_DESYNCS)
	static const int CHECKED_STATE_LENGTH = SEGACD_LENGTH_EX;
	#define Export_Func Export_SegaCD
	#if defined(TEST_32X_FOR_DESYNCS)
		#error Sorry, only one of TEST_GENESIS_FOR_DESYNCS, TEST_SEGACD_FOR_DESYNCS, TEST_32X_FOR_DESYNCS can be defined at a time
	#endif
#elif defined(TEST_32X_FOR_DESYNCS)
	static const int CHECKED_STATE_LENGTH = G32X_LENGTH_EX;
	#define Export_Func Export_32X
#endif

	struct SaveStateData
	{
		unsigned char State_Buffer[CHECKED_STATE_LENGTH];
	};
	std::map<int, SaveStateData> saveStateDataMap;

	int firstFailureByte = -1;
	bool CompareSaveStates(SaveStateData& data1, SaveStateData& data2)
	{
		SaveStateData difference;
		bool ok = true;
		firstFailureByte = -1;
		static const int maxFailures = 4000; // print at most this many failure at once
		int numFailures = 0;
		for(int i = 0; i < CHECKED_STATE_LENGTH; i++)
		{
			unsigned char diff = data2.State_Buffer[i] - data1.State_Buffer[i];
			difference.State_Buffer[i] = diff;
			if(diff)
			{
				char desc [128];
				sprintf(desc, "byte %d (0x%x) was 0x%x is 0x%x\n", i, i, data1.State_Buffer[i], data2.State_Buffer[i]);
				OutputDebugString(desc);
				if(ok)
				{
					ok = false;
					firstFailureByte = i;
				}
				numFailures++;
				if(numFailures > maxFailures)
					break;
			}
		}
		return ok;
	}

	static SaveStateData tempData;

	void DesyncDetection(bool forceCheckingDesync=false, bool forcePart=false)
	{
#ifdef TEST_GENESIS_FOR_DESYNCS
		if (!Game) return;
#endif
#ifdef TEST_SEGACD_FOR_DESYNCS
		if (!SegaCD_Started) return;
#endif
#ifdef TEST_32X_FOR_DESYNCS
		if (!_32X_Started) return;
#endif
		// (only if forceCheckingDesync is false)
		// hold control to save a savestate for frames in a movie for later checking
		// then turn on scroll lock when replaying those frames later to check them
		bool checkingDesync = (GetKeyState(VK_LCONTROL) & 0x8000) != 0;
		int checkingDesyncPart = GetKeyState(VK_SCROLL) ? 1 : 0;
		if(!forceCheckingDesync)
			checkingDesync |= !!checkingDesyncPart;
		else
		{
			checkingDesync = true;
			checkingDesyncPart = forcePart ? 1 : 0;
		}

		if(checkingDesync)
		{
			if(checkingDesyncPart == 0)
			{
				// first part: just save states
				static SaveStateData data;

				//Save_State_To_Buffer(data.State_Buffer);
				memset(data.State_Buffer, 0, sizeof(data.State_Buffer));
				Export_Func(data.State_Buffer);

				saveStateDataMap[FrameCount] = data;
			}
			else
			{
				// second part: compare to saved states
				static SaveStateData dataNow;

				//Save_State_To_Buffer(dataNow.State_Buffer);
				memset(dataNow.State_Buffer, 0, sizeof(dataNow.State_Buffer));
				Export_Func(dataNow.State_Buffer);

				if(saveStateDataMap.find(FrameCount) != saveStateDataMap.end())
				{
					SaveStateData& dataThen = saveStateDataMap[FrameCount];
					if(!CompareSaveStates(dataThen, dataNow))
					{
						memset(tempData.State_Buffer, tempData.State_Buffer[firstFailureByte] ? 0 : 0xFF, sizeof(tempData.State_Buffer));

						// if this assert fails, congratulations, you got a desync!
						assert(0); 
						// check your output window for details.
						// now you might want to know which part of the savestate went wrong.
						// to do that, go to the Breakpoints window and add a new Data breakpoint and
						// set it to break when the data at &tempData.State_Buffer[firstFailureByte] changes,
						// then continue running and it should break inside the export function where the desyncing data gets saved.
						
						Export_Func(tempData.State_Buffer);
					}
				}
			}

		}
	}

#ifndef MANUAL_DESYNC_CHECKS_ONLY

	int Do_Genesis_Frame_Real();
	int Do_Genesis_Frame_No_VDP_Real();
	int Do_SegaCD_Frame_Real();
	int Do_SegaCD_Frame_No_VDP_Real();
	int Do_SegaCD_Frame_Cycle_Accurate_Real();
	int Do_SegaCD_Frame_No_VDP_Cycle_Accurate_Real();
	int Do_32X_Frame_Real();
	int Do_32X_Frame_No_VDP_Real();

#define DO_FRAME_HEADER(name, fastname) \
	int name() \
	{ \
		if(!((TurboMode))) { \
			Save_State_To_Buffer(State_Buffer); /* save */ \
			disableSound = true; \
			fastname##_Real(); /* run 2 frames */ \
			fastname##_Real(); \
			DesyncDetection(1,0); /* save */ \
			Load_State_From_Buffer(State_Buffer); /* load */ \
			fastname##_Real(); /* run 2 frames */ \
			fastname##_Real(); \
			DesyncDetection(1,1); /* check that it's identical to last save ... this is the slow part */ \
			Load_State_From_Buffer(State_Buffer); /* load */ \
			saveStateDataMap.clear(); \
			disableSound = false; \
		} \
		return name##_Real(); /* run the frame for real */ \
	} \
	int name##_Real()
#else // MANUAL_DESYNC_CHECKS_ONLY:
#define DO_FRAME_HEADER(name, fastname) int name()
#endif

	int IsAsyncAllowed(void)
	{
		// no asynchronous stuff allowed when testing for desyncs
		return false;
	}

#else // !TEST_FOR_DESYNCS:

#define DO_FRAME_HEADER(name, fastname) int name()

	int IsAsyncAllowed(void)
	{
		// no asynchronous stuff allowed when playng or recording a movie
		if(MainMovie.Status == MOVIE_RECORDING)
			return false;
		if(MainMovie.Status == MOVIE_PLAYING)
			return false;
		return true;
	}

#endif // TEST_FOR_DESYNCS

int Debug;
int Frame_Skip;
int Frame_Number;
int Inside_Frame = 0;
int DAC_Improv;
int RMax_Level;
int GMax_Level;
int BMax_Level;
int Contrast_Level;
int Brightness_Level;
int Greyscale;
int Invert_Color;
bool FakeVDPScreen=true;
// gens64 (from Gens r57shell mod): Set2/Set4 at the start of the frame, for the shown frame size
int VDP_Reg_Set2_Current;
int VDP_Reg_Set4_Current;
// gens64 (from Gens r57shell mod): 32X layer toggles, output only
char _32X_Plane_On = 1;
char _32X_Plane_High_On = 1;
char _32X_Plane_Low_On = 1;
char Swap_32X_Plane_Priority = 0;

// gens64: 68000 speed and 2 MB RAM. The settings (menu, config, movie, state)
// take effect only for the Genesis; with Sega CD / 32X the effective values are 100% and 64 KB.
#define M68K_LINE_CYC(c) ((M68K_Speed == 100) ? (c) : (int)((c) * M68K_Speed / 100))	// a point of the line at the 68000's speed
int M68K_Speed_Setting = 100;
int Ram_2MB_Setting = 0;

void Gens64_M68K_Settings(int genesis)
{
	unsigned char ram = (genesis && Ram_2MB_Setting) ? 1 : 0;
	M68K_Speed = genesis ? M68K_Speed_Setting : 100;
	if (ram && !Ram_68k_2MB)
		memset(Ram_Ext, 0, RAM_EXT_SIZE);
	Ram_68k_2MB = ram;
	Gens64_Update_Ram_Write_Hook(); // gens64: Mem_M68k_asm.c
}

// CPL_M68K for the current region and M68K_Speed (r341's value at 100%)
void Gens64_Set_CPL_M68K(void)
{
	int base = CPU_Mode ? Round_Double((((double) CLOCK_PAL / 7.0) / 50.0) / 312.0)
	                    : Round_Double((((double) CLOCK_NTSC / 7.0) / 60.0) / 262.0);
	CPL_M68K = (M68K_Speed == 100) ? base : Round_Double((double) base * M68K_Speed / 100.0);
}

// apply changed settings while a game runs (menu, movie, savestate)
void Gens64_M68K_Settings_Changed(void)
{
	int genesis = Genesis_Started && !SegaCD_Started && !_32X_Started;
	Gens64_M68K_Settings(genesis);
	if (genesis)
	{
		Gens64_Set_CPL_M68K();
		M68K_Update_Fetch();
	}
}

unsigned char CD_Data[1024];		// Used for hard reset to know the game name
int SRAM_Was_On = 0;

int Round_Double(double val)
{
	if ((val - (double) (int) val) > 0.5) return (int) (val + 1);
	else return (int) val;
}


void Init_Tab(void)
{
	int x, y, dep;

	for(x = 0; x < 1024; x++)
	{
		for(y = 0; y < 64; y++)
		{
			dep = (x & 3) + (((x & 0x3FC) >> 2) << 8);
			dep += ((y & 7) << 2) + (((y & 0xF8) >> 3) << 5);
			dep >>= 1;
			Cell_Conv_Tab[(x >> 1) + (y << 9)] = (unsigned short) dep;
		}
	}

	for(x = 0; x < 512; x++)
	{
		for(y = 0; y < 64; y++)
		{
			dep = (x & 3) + (((x & 0x1FC) >> 2) << 8);
			dep += ((y & 7) << 2) + (((y & 0xF8) >> 3) << 5);
			dep >>= 1;
			Cell_Conv_Tab[(x >> 1) + (y << 8) + 0x8000] = (unsigned short) (dep + 0x8000);
		}
	}

	for(x = 0; x < 256; x++)
	{
		for(y = 0; y < 64; y++)
		{
			dep = (x & 3) + (((x & 0xFC) >> 2) << 8);
			dep += ((y & 7) << 2) + (((y & 0xF8) >> 3) << 5);
			dep >>= 1;
			Cell_Conv_Tab[(x >> 1) + (y << 7) + 0xC000] = (unsigned short) (dep + 0xC000);
		}
	}

	for(x = 0; x < 256; x++)
	{
		for(y = 0; y < 32; y++)
		{
			dep = (x & 3) + (((x & 0xFC) >> 2) << 7);
			dep += ((y & 7) << 2) + (((y & 0xF8) >> 3) << 5);
			dep >>= 1;
			Cell_Conv_Tab[(x >> 1) + (y << 7) + 0xE000] = (unsigned short) (dep + 0xE000);
			Cell_Conv_Tab[(x >> 1) + (y << 7) + 0xF000] = (unsigned short) (dep + 0xF000);
		}
	}

	for(x = 0; x < 512; x++) Z80_M68K_Cycle_Tab[x] = (int) ((double) x * 7.0 / 15.0);
}


void Recalculate_Palettes(void)
{
	int i;
	int r, g, b;
	int rf, gf, bf;
	int bright, cont;

	for(r = 0; r < 0x10; r++)
	{
		for(g = 0; g < 0x10; g++)
		{
			for(b = 0; b < 0x10; b++)
			{
				rf = (r & 0xF) << 2;
				gf = (g & 0xF) << 2;
				bf = (b & 0xF) << 2;

				rf = (int)((double) (rf) * ((double) (RMax_Level) / 224.0));
				gf = (int)((double) (gf) * ((double) (GMax_Level) / 224.0));
				bf = (int)((double) (bf) * ((double) (BMax_Level) / 224.0));

				// Compute colors here (64 levels)

				bright = Brightness_Level;
				bright -= 100;
				bright *= 32;
				bright /= 100;

				rf += bright;
				gf += bright;
				bf += bright;

				if (rf < 0) rf = 0;
				else if (rf > 0x3F) rf = 0x3F;
				if (gf < 0) gf = 0;
				else if (gf > 0x3F) gf = 0x3F;
				if (bf < 0) bf = 0;
				else if (bf > 0x3F) bf = 0x3F;

				cont = Contrast_Level;

				rf = (rf * cont) / 100;
				gf = (gf * cont) / 100;
				bf = (bf * cont) / 100;
		
				if (rf < 0) rf = 0;
				else if (rf > 0x3F) rf = 0x3F;
				if (gf < 0) gf = 0;
				else if (gf > 0x3F) gf = 0x3F;
				if (bf < 0) bf = 0;
				else if (bf > 0x3F) bf = 0x3F;

				rf <<= 18;
				gf <<= 10;
				bf <<= 2;
	
				Palette32[(b << 8) | (g << 4) | r] = 0xFF000000 | rf | gf | bf; // alpha added
				
				rf >>= 18;
				gf >>= 10;
				bf >>= 2;

				if (Mode_555 & 1)
				{
					rf = (rf >> 1) << 10;
					gf = (gf >> 1) << 5;
				}
				else
				{
					rf = (rf >> 1) << 11;
					gf = (gf >> 0) << 5;
				}
				bf = (bf >> 1) << 0;

				Palette[(b << 8) | (g << 4) | r] = rf | gf | bf;
			}
		}
	}

	for(i = 0; i < 0x10000; i++)
	{
		b = ((i >> 10) & 0x1F) << 1;
		g = ((i >>  5) & 0x1F) << 1;
		r = ((i >>  0) & 0x1F) << 1;

		r = (int)((double) (r) * ((double) (RMax_Level) / 248.0));
		g = (int)((double) (g) * ((double) (GMax_Level) / 248.0));
		b = (int)((double) (b) * ((double) (BMax_Level) / 248.0));

		// Compute colors here (64 levels)

		bright = Brightness_Level;
		bright -= 100;
		bright *= 32;
		bright /= 100;

		r += bright;
		g += bright;
		b += bright;

		if (r < 0) r = 0;
		else if (r > 0x3F) r = 0x3F;
		if (g < 0) g = 0;
		else if (g > 0x3F) g = 0x3F;
		if (b < 0) b = 0;
		else if (b > 0x3F) b = 0x3F;

		cont = Contrast_Level;

		r = (r * cont) / 100;
		g = (g * cont) / 100;
		b = (b * cont) / 100;
		
		if (r < 0) r = 0;
		else if (r > 0x3F) r = 0x3F;
		if (g < 0) g = 0;
		else if (g > 0x3F) g = 0x3F;
		if (b < 0) b = 0;
		else if (b > 0x3F) b = 0x3F;

		r <<= 18;
		g <<= 10;
		b <<= 2;

		_32X_Palette_32B[i] = 0xFF000000 | r | g | b; // alpha added
		
		r >>= 18;
		g >>= 10;
		b >>= 2;

		if (Mode_555 & 1)
		{
			r = (r >> 1) << 10;
			g = (g >> 1) << 5;
		}
		else
		{
			r = (r >> 1) << 11;
			g = (g >> 0) << 5;
		}
		b = (b >> 1) << 0;

		_32X_Palette_16B[i] = r | g | b;
	}

	if (Greyscale)
	{
		for(i = 0; i < 0x1000; i++)
		{
			r = (Palette32[i] >> 16) & 0xFF;
			g = (Palette32[i] >> 8) & 0xFF;
			b = Palette32[i] & 0xFF;

			r = (r * (unsigned int)(0.30 * 65536.0)) >> 16;
			g = (g * (unsigned int)(0.59 * 65536.0)) >> 16;
			b = (b * (unsigned int)(0.11 * 65536.0)) >> 16;

			r = g = b = r + g + b;
			
			r <<= 16;
			g <<= 8;

			Palette32[i] = 0xFF000000 | r | g | b; // alpha added

			if (Mode_555 & 1)
			{
				r = ((Palette[i] >> 10) & 0x1F) << 1;
				g = ((Palette[i] >> 5) & 0x1F) << 1;
			}
			else
			{
				r = ((Palette[i] >> 11) & 0x1F) << 1;
				g = (Palette[i] >> 5) & 0x3F;
			}

			b = ((Palette[i] >> 0) & 0x1F) << 1;

			r = (r * (unsigned int)(0.30 * 65536.0)) >> 16;
			g = (g * (unsigned int)(0.59 * 65536.0)) >> 16;
			b = (b * (unsigned int)(0.11 * 65536.0)) >> 16;

			r = g = b = r + g + b;

			if (Mode_555 & 1)
			{
				r = (r >> 1) << 10;
				g = (g >> 1) << 5;
			}
			else
			{
				r = (r >> 1) << 11;
				g = (g >> 0) << 5;
			}

			b = (b >> 1) << 0;

			Palette[i] = r | g | b;
		}

		for(i = 0; i < 0x10000; i++)
		{
			r = (_32X_Palette_32B[i] >> 16) & 0xFF;
			g = (_32X_Palette_32B[i] >> 8) & 0xFF;
			b = _32X_Palette_32B[i] & 0xFF;

			r = (r * (unsigned int)(0.30 * 65536.0)) >> 16;
			g = (g * (unsigned int)(0.59 * 65536.0)) >> 16;
			b = (b * (unsigned int)(0.11 * 65536.0)) >> 16;

			r = g = b = r + g + b;
			
			r <<= 16;
			g <<= 8;

			_32X_Palette_32B[i] = 0xFF000000 | r | g | b; // alpha added

			if (Mode_555 & 1)
			{
				r = ((_32X_Palette_16B[i] >> 10) & 0x1F) << 1;
				g = ((_32X_Palette_16B[i] >> 5) & 0x1F) << 1;
			}
			else
			{
				r = ((_32X_Palette_16B[i] >> 11) & 0x1F) << 1;
				g = (_32X_Palette_16B[i] >> 5) & 0x3F;
			}

			b = ((_32X_Palette_16B[i] >> 0) & 0x1F) << 1;

			r = (r * (unsigned int)(0.30 * 65536.0)) >> 16;
			g = (g * (unsigned int)(0.59 * 65536.0)) >> 16;
			b = (b * (unsigned int)(0.11 * 65536.0)) >> 16;

			r = g = b = r + g + b;

			if (Mode_555 & 1)
			{
				r = (r >> 1) << 10;
				g = (g >> 1) << 5;
			}
			else
			{
				r = (r >> 1) << 11;
				g = (g >> 0) << 5;
			}

			b = (b >> 1) << 0;

			_32X_Palette_16B[i] = r | g | b;
		}
	}

	if (Invert_Color)
	{
		for(i = 0; i < 0x1000; i++)
		{
			Palette[i] ^= 0xFFFF;
			Palette32[i] ^= 0xFFFFFF;
		}

		for(i = 0; i < 0x10000; i++)
		{
			_32X_Palette_16B[i] ^= 0xFFFF;
			_32X_Palette_32B[i] ^= 0xFFFFFF;
		}
	}

	for(i = 0; i < 0x1000; i++)
	{
		Palette32[0x1000|i] = Palette32[ i >> 1			];  // shadow
		Palette32[0x2000|i] = Palette32[(i >> 1) + 0x777];	// highlight
		Palette32[0x3000|i] = Palette32[ i				];	// normal
		Palette[0x1000|i] = Palette[ i >> 1			];		// shadow
		Palette[0x2000|i] = Palette[(i >> 1) + 0x777];		// highlight
		Palette[0x3000|i] = Palette[ i				];		// normal
	}

	// colors for alpha = 1
	for(i = 0; i < 0x4000; i++)
	{
		Palette32[0x4000|i] = Palette32[i];
		Palette[0x4000|i] = Palette[i];
	}

	unsigned short pink_555 = (Mode_555 & 1) ? 0x7C1F : 0xF81F;
	if (PinkBG)
		for(i = 0; i < 0x4000; i++)
		{
			Palette32[i] = 0xFF00FF;
			Palette[i] = pink_555;
		}

	for (i = 0; i < 0x100; i++)
	{
		_32X_VDP_CRam_Ajusted[i] = _32X_Palette_16B[_32X_VDP_CRam[i]];
		_32X_VDP_CRam_Ajusted32[i] = _32X_Palette_32B[_32X_VDP_CRam[i]];
	}
}


void Check_Country_Order(void)
{
	int i, j;
	bool bad = false;

	for (i = 0; i < 3; ++i)
		for (j = i + 1; j < 3; ++j)
			if (Country_Order[i] == Country_Order[j])
				bad = true;

	for (i = 0; i < 3; ++i)
		if (Country_Order[i] > 2
		 || Country_Order[i] < 0)
			bad = true;

	if (bad)
		for (i = 0; i < 3; ++i)
			Country_Order[i] = i;
}


char *Detect_Country_SegaCD(void)
{
	if (CD_Data[0x10B] == 0x64)
	{
		Game_Mode = 1;
		CPU_Mode = 1;
		return EU_CD_Bios;
	}
	else if (CD_Data[0x10B] == 0xA1)
	{
		Game_Mode = 0;
		CPU_Mode = 0;
		return JA_CD_Bios;
	}
	else
	{
		Game_Mode = 1;
		CPU_Mode = 0;
		return US_CD_Bios;
	}
}


/* gens64 (28.12): the region a game asks for (the countries of its header at 1F0, in the order of the auto
   detection): Detect_Country_Genesis and the Magic Key */
static void wanted_region(int *gm, int *cm)
{
	int c_tab[3] = {4, 1, 8};
	int gm_tab[3] = {1, 0, 1};
	int cm_tab[3] = {0, 0, 1};
	int i, coun = 0;
	char c;
	
	if (!strnicmp((char *) &Rom_Data[0x1F0], "eur", 3)) coun |= 8;
	else if (!strnicmp((char *) &Rom_Data[0x1F0], "usa", 3)) coun |= 4;
	else if (!strnicmp((char *) &Rom_Data[0x1F0], "jap", 3)) coun |= 1;
	else for(i = 0; i < 4; i++)
	{
		c = toupper(Rom_Data[0x1F0 + i]);
		
		if (c == 'U') coun |= 4;
		else if (c == 'J') coun |= 1;
		else if (c == 'E') coun |= 8;
		else if (c < 16) coun |= c;
		else if ((c >= '0') && (c <= '9')) coun |= c - '0';
		else if ((c >= 'A') && (c <= 'F')) coun |= c - 'A' + 10;
	}

	if (coun & c_tab[Country_Order[0]])
	{
		*gm = gm_tab[Country_Order[0]];
		*cm = cm_tab[Country_Order[0]];
	}
	else if (coun & c_tab[Country_Order[1]])
	{
		*gm = gm_tab[Country_Order[1]];
		*cm = cm_tab[Country_Order[1]];
	}
	else if (coun & c_tab[Country_Order[2]])
	{
		*gm = gm_tab[Country_Order[2]];
		*cm = cm_tab[Country_Order[2]];
	}
	else if (coun & 2)
	{
		*gm = 0;
		*cm = 1;
	}
	else
	{
		*gm = 1;
		*cm = 0;
	}

}

/* gens64 (28.12): CPU > Country > Magic Key (as a Mega Key region converter): the version register at A10001 tells
   the game the region it asks for, the console keeps its own frequency and timing. Off by default; a movie keeps
   its own (GMV flags), netplay takes the host's */
extern "C" { int Magic_Key = 0; int MK_Game_Mode = 1, MK_CPU_Mode = 0; }
extern "C" int Gens64_Magic_Key_On(void)
{
	return (MainMovie.Status ? MainMovie.MagicKey : Magic_Key) != 0;
}
static void magic_key_take(void)
{
	wanted_region(&MK_Game_Mode, &MK_CPU_Mode);
}

void Detect_Country_Genesis(void)
{
	int gm, cm;
	wanted_region(&gm, &cm);
	Game_Mode = gm;
	CPU_Mode = cm;

	if (Game_Mode)
	{
		if (CPU_Mode) Core_Info("Europe system (50 FPS)");
		else Core_Info("USA system (60 FPS)");
	}
	else
	{
		if (CPU_Mode) Core_Info("Japan system (50 FPS)");
		else Core_Info("Japan system (60 FPS)");
	}

	if (CPU_Mode)
	{
		VDP_Status |= 0x0001;
		_32X_VDP.Mode &= ~0x8000;
	}
	else
	{
		_32X_VDP.Mode |= 0x8000;
		VDP_Status &= 0xFFFE;
	}
}


// a few things previously uninitialized by one or more systems,
// causing even savestates made on frame 0 to differ.
// the init functions should call this first so that the actual initialization
// can overwrite what this does (in the cases where that system does initialize it).
// the reset functions shouldn't call this at all,
// it's correct that those don't fully reset the emulation state.
static void Misc_Genesis_Init()
{
	//M_Z80.CycleCnt = 0;
	memset(&M_Z80.AF, 0, sizeof(M_Z80.CycleSup) + ((char*)&M_Z80.CycleSup - (char*)&M_Z80.AF));
	M_Z80.RetIC = 0;
	M_Z80.IntAckC = 0;
	Controller_1_Delay = 0;
	Controller_2_Delay = 0;
	Ctrl.DMA_Mode = 0;
	VDP_Reg.DMA_Address = 0;
	VDP_Current_Line = 0;
	Cycles_S68K = 0;
	Cycles_M68K = 0;
	Cycles_Z80 = 0;
	S68K_State = 0;
	CPL_S68K = 0;
	Bank_M68K = 0;
	Lag_Frame = 0;
	main68k_context.cycles_leftover = 0;
	main68k_context.xflag = 0;
	main68k_context.io_cycle_counter = -1;
	main68k_context.io_fetchbase = 0;
	main68k_context.io_fetchbased_pc = 0;
	main68k_context.access_address = 0;
	main68k_context.odometer = 0;
	sub68k_context.cycles_leftover = 0;
	sub68k_context.xflag = 0;
	sub68k_context.io_cycle_counter = -1;
	sub68k_context.io_fetchbase = 0;
	sub68k_context.io_fetchbased_pc = 0;
	sub68k_context.access_address = 0;
	sub68k_context.odometer = 0;
}





/*************************************/
/*              GENESIS              */
/*************************************/


// gens64: the BIOS file for TMSS at a hard reset (24.12): none in a movie (the game starts at once)
extern "C" const char *Gens64_TMSS_Bios(void)
{
	return MainMovie.Status ? NULL : Genesis_Bios;
}

void Init_Genesis_Bios(void)
{
	Misc_Genesis_Init();

	FILE *f;

	if (f = fopen(Genesis_Bios, "rb"))
	{
		fread(&Genesis_Rom[0], 1, 2 * 1024, f);
		Byte_Swap(&Genesis_Rom[0], 2 * 1024);
		fclose(f);
	}
	else memset(Genesis_Rom, 0, 2 * 1024);

	Rom_Size =  2 * 1024;
	memcpy(Rom_Data, Genesis_Rom, 2 * 1024);
	Game_Mode = 0;
	CPU_Mode = 0;
	VDP_Num_Vis_Lines = 224;
	YX5200_Close();
	Flash_CFI_Init(0);
	SVP_Close();
	SF_Close();
	Mapper_Init(0);	// gens64: mapper for ROMs over 6 MB (needs the byteswapped ROM)
	Gens64_M68K_Settings(0);
	M68K_Reset(0,1);
	Z80_Reset();
	Reset_VDP();
	FakeVDPScreen = true;
	CPL_Z80 = Round_Double((((double) CLOCK_NTSC / 15.0) / 60.0) / 262.0);
	CPL_M68K = Round_Double((((double) CLOCK_NTSC / 7.0) / 60.0) / 262.0);
	VDP_Num_Lines = 262;
	VDP_Status &= 0xFFFE;
	YM2612_Init(CLOCK_NTSC / 7, Sound_Rate, YM2612_Improv);
	PSG_Init(CLOCK_NTSC / 15, Sound_Rate);
}


/* gens64 (28.12): Auto Fix Checksum when a ROM is started: the header's checksum ($18E) is rewritten only when it
   is wrong, and the host says so once (Fix_Checksum at a reset then changes nothing more) */
/* gens64 (29.12): the checksum is checked at every load (as Kega Fusion); a wrong one is fixed with Auto Fix Checksum,
 * else only said (Options > General > Checksum messages, the host) for a cartridge with a header ("SEGA" at $100;
 * Rom_Data holds the words byte-swapped) */
static int Has_Sega_Header(void)
{
	int i;
	char h[17];
	if (Rom_Size < 0x200) return 0;
	for (i = 0; i < 16; i++) h[i] = (char) Rom_Data[(0x100 + i) ^ 1];
	h[16] = 0;
	return strstr(h, "SEGA") != NULL;
}

static void Checksum_At_Load(void)
{
	unsigned int hdr, calc;
	if (!Game || !Rom_Size || (!Auto_Fix_CS && !Has_Sega_Header())) return;	/* the fix as before, for any ROM */
	calc = Calculate_Checksum();
	hdr = Rom_Data[0x18E] | (Rom_Data[0x18F] << 8);
	if (hdr == calc) return;
	if (Auto_Fix_CS) Fix_Checksum();
	Core_Checksum_Fixed(hdr, calc, Auto_Fix_CS);
}

int Init_Genesis(struct Rom *MD_Rom)
{
	Misc_Genesis_Init();

	char Str_Err[256];
	
	Flag_Clr_Scr = 1;
	Debug = Paused = Frame_Number = 0;
	SRAM_Start = SRAM_End = SRAM_ON = SRAM_Write = 0;
	Controller_1_COM = Controller_2_COM = 0;

	if (!Kaillera_Client_Running)
	{
		if ((MD_Rom->Ram_Infos[8] == 'R') && (MD_Rom->Ram_Infos[9] == 'A') && (MD_Rom->Ram_Infos[10] & 0x40))
		{
			SRAM_Start = MD_Rom->Ram_Start_Address & 0x0F80000;		// multiple de 0x080000
			SRAM_End = MD_Rom->Ram_End_Address;
		}
		else
		{
			SRAM_Start = 0x200000;
			SRAM_End = 0x20FFFF;
		}

		if ((SRAM_Start > SRAM_End) || ((SRAM_End - SRAM_Start) >= (64 * 1024)))
			SRAM_End = SRAM_Start + (64 * 1024) - 1;

		if (Rom_Size <= (2 * 1024 * 1024))
		{
			SRAM_ON = 1;
			SRAM_Write = 1;
		}

		SRAM_Start &= 0xFFFFFFFE;
		SRAM_End |= 0x00000001;

//		sprintf(Str_Err, "deb = %.8X end = %.8X", SRAM_Start, SRAM_End);
//		MessageBox(NULL, Str_Err, "", MB_OK);

		if ((SRAM_End - SRAM_Start) <= 2) SRAM_Custom = 1;
		else SRAM_Custom = 0;

		Load_SRAM();
	}
	
	switch(Country)
	{
		default:
		case -1:
			Detect_Country_Genesis();
			break;

		case 0:
			Game_Mode = 0;
			CPU_Mode = 0;

			break;

		case 1:
			Game_Mode = 1;
			CPU_Mode = 0;
			break;

		case 2:
			Game_Mode = 1;
			CPU_Mode = 1;
			break;

		case 3:
			Game_Mode = 0;
			CPU_Mode = 1;
			break;
	}

	if ((CPU_Mode == 1) || (Game_Mode == 0))
		sprintf(Str_Err, GENS_NAME " - Megadrive : %s",MD_Rom->Rom_Name_W);
	else
		sprintf(Str_Err, GENS_NAME " - Genesis : %s",MD_Rom->Rom_Name_W);

	// Modif N. - remove double-spaces from title bar
	for(int i = 0 ; i < (int)strlen(Str_Err)-1 ; i++)
		if(Str_Err[i] == Str_Err[i+1] && Str_Err[i] == ' ')
			memmove(Str_Err+i, Str_Err+i+1, strlen(Str_Err+i+1)+1), i--;	// gens64: the strings overlap (strcpy: undefined)

	Core_Set_Title(Str_Err);

	VDP_Num_Vis_Lines = 224;
	Gen_Version = 0x20 + 0x0;	 	// Version de la megadrive (0x0 - 0xF)

	Byte_Swap(Rom_Data, Rom_Size);

	M68K_Init(); // Modif N. -- added for symmetry, maybe it helps something
	Mapper_Init(0);	// gens64: mapper for ROMs over 6 MB (needs the byteswapped ROM)
	YX5200_Init();	// gens64: MP3 player of the KAISER WAVE board
	Flash_CFI_Init(1);	// gens64: flash save (Four Winds, Life on Mars, ColocoDX...); before M68K_Reset installs the handlers
	SVP_Init();	// gens64: Virtua Racing's DSP, "SV" in the header; before M68K_Reset
	SF_Init();	// gens64: Super Fighter Team boards SF-001/002/004; before M68K_Reset
	Gens64_M68K_Settings(1);	// gens64: 68000 speed and 2 MB RAM
	M68K_Reset(0,1);
	Z80_Reset();
	Reset_VDP();
	FakeVDPScreen = true;

	if (CPU_Mode)
	{
		CPL_Z80 = Round_Double((((double) CLOCK_PAL / 15.0) / 50.0) / 312.0);
		CPL_M68K = Round_Double((((double) CLOCK_PAL / 7.0) / 50.0) / 312.0);
		CPL_MSH2 = Round_Double(((((((double) CLOCK_PAL / 7.0) * 3.0) / 50.0) / 312.0) * (double) MSH2_Speed) / 100.0);
		CPL_SSH2 = Round_Double(((((((double) CLOCK_PAL / 7.0) * 3.0) / 50.0) / 312.0) * (double) SSH2_Speed) / 100.0);

		VDP_Num_Lines = 312;
		VDP_Status |= 0x0001;

		YM2612_Init(CLOCK_PAL / 7, Sound_Rate, YM2612_Improv);
		PSG_Init(CLOCK_PAL / 15, Sound_Rate);
	}
	else
	{
		CPL_Z80 = Round_Double((((double) CLOCK_NTSC / 15.0) / 60.0) / 262.0);
		CPL_M68K = Round_Double((((double) CLOCK_NTSC / 7.0) / 60.0) / 262.0);
		CPL_MSH2 = Round_Double(((((((double) CLOCK_NTSC / 7.0) * 3.0) / 60.0) / 262.0) * (double) MSH2_Speed) / 100.0);
		CPL_SSH2 = Round_Double(((((((double) CLOCK_NTSC / 7.0) * 3.0) / 60.0) / 262.0) * (double) SSH2_Speed) / 100.0);

		VDP_Num_Lines = 262;
		VDP_Status &= 0xFFFE;

		YM2612_Init(CLOCK_NTSC / 7, Sound_Rate, YM2612_Improv);
		PSG_Init(CLOCK_NTSC / 15, Sound_Rate);
	}
	Gens64_Set_CPL_M68K();	// gens64: 68000 speed

	Rom_Pristine_Take();	// gens64 (28.12): the ROM as loaded, for Hard Reset (a power-on)
	Checksum_At_Load();	// gens64 (28.12)
	magic_key_take();	// gens64 (28.12)

	if (Sound_Enable) Core_Sound_Restart();

	Load_Patch_File();
	Core_Menu_Changed();

	Core_Frame_Timer_Reset();

	Update_Frame = Do_Genesis_Frame;
	Update_Frame_Fast = Do_Genesis_Frame_No_VDP;

	Genesis_Started = 1; // used inside reset_address_info
	SegaCD_Started = 0;
	_32X_Started = 0;
	Core_Ram_Search_Reset();
	Core_Lua_Restart_All();

	return 1;
}


/* gens64 (28.12): Hard Reset is a power-on: the ROM comes back as it was loaded (a game, a patch or the old BIOS
   intro could change it in memory: Init_Genesis_Bios wrote the TMSS BIOS over a running game). Not for the ROMs
   whose image lives elsewhere (Sega mapper over 4 MB, MegaSD: their own power-on) nor flash saves (kept on a
   power-off, as the cartridge's flash) */
static unsigned char *Rom_Pristine;
static unsigned int Rom_Pristine_Size;
void Rom_Pristine_Take(void)
{
	free(Rom_Pristine);
	Rom_Pristine = NULL;
	Rom_Pristine_Size = 0;
	if (!Rom_Size || Rom_Size > 16 * 1024 * 1024 || X32_Mapper || Rom_Mapper == ROM_MAPPER_MEGASD)
		return;
	Rom_Pristine = (unsigned char *) malloc(Rom_Size);
	if (Rom_Pristine)
	{
		memcpy(Rom_Pristine, Rom_Data, Rom_Size);
		Rom_Pristine_Size = Rom_Size;
	}
}
static void Rom_Pristine_Restore(void)
{
	if (!Rom_Pristine || Rom_Pristine_Size != (unsigned int) Rom_Size || Flash_CFI_On)
		return;
	if (memcmp(Rom_Data, Rom_Pristine, Rom_Size))
	{
		memcpy(Rom_Data, Rom_Pristine, Rom_Size);
		Patch_Codes();	// the Game Genie codes on the ROM again
	}
}

/* gens64 (28.12): the console's Reset button: the 68000 (and the cartridge's reset line: mappers, the cartridge's
   chips), the Z80 held as after a reset (its RAM kept) and the YM2612; the RAM, the VDP and the I/O ports stay (games
   tell a warm start by the ports). The 32X's SH2s restart; Sega CD: the sub 68000 restarts. Roughly as Genesis Plus
   GX's soft reset (docs/movie-compat.md) */
void Soft_Reset_Console(void)
{
	if (SegaCD_Started)
	{
		M68K_Reset(2, 0);
		sub68k_reset();
	}
	else if (_32X_Started)
	{
		M68K_Reset(1, 0);
		MSH2_Reset();
		SSH2_Reset();
	}
	else
		M68K_Reset(0, 0);
	Bank_Z80 = 0;	/* as Z80_Reset, without clearing the Z80's RAM */
	Z80_State &= 1;
	Last_BUS_REQ_Cnt = 0;
	Last_BUS_REQ_St = 0;
	z80_Reset(&M_Z80);
	YM2612_Reset();
}

void Reset_Genesis()
{
	Rom_Pristine_Restore();	// gens64 (28.12): a power-on
	Controller_1_COM = Controller_2_COM = 0;
	//Paused = 0;

	if (Rom_Size <= (2 * 1024 * 1024))
	{
		SRAM_ON = 1;
		SRAM_Write = 1;
	}
	else
	{
		SRAM_ON = 0;
		SRAM_Write = 0;
	}

	M68K_Reset(0,1);
	Z80_Reset();
	Reset_VDP();
	FakeVDPScreen = true;
	YM2612_Reset();

	if (CPU_Mode) VDP_Status |= 1;
	else VDP_Status &= ~1;

	if (Auto_Fix_CS) Fix_Checksum();
}


extern "C"
{
	int disableSound = false;
	int disableSound2 = false; // slower but more reversible way of disabling sound generation
	int disableRamSearchUpdate = false;
	int Seg_Junk[882];
}

inline static int* LeftAudioBuffer() {	return disableSound2 ? Seg_Junk : Seg_L;	}
inline static int* RightAudioBuffer() {	return disableSound2 ? Seg_Junk : Seg_R;	}
// gens64 (28.12): the YM2612 apart while the Mega Drive 2 low-pass is on (sound_core.c: its FM filter)
inline static int* FMLeftBuffer() {	return disableSound2 ? Seg_Junk : Sound_Console_Filter == 2 ? Seg_FM_L : Seg_L;	}
inline static int* FMRightBuffer() {	return disableSound2 ? Seg_Junk : Sound_Console_Filter == 2 ? Seg_FM_R : Seg_R;	}
// gens64 (27.12): the Mega CD's and the 32X's sound, mixed past the console's filter on the hardware
inline static int* ExtLeftBuffer() {	return disableSound2 ? Seg_Junk : Sound_Console_Filter ? Seg_Ext_L : Seg_L;	}
inline static int* ExtRightBuffer() {	return disableSound2 ? Seg_Junk : Sound_Console_Filter ? Seg_Ext_R : Seg_R;	}

void Render_MD_Screen()
{
	for(VDP_Current_Line = 0; VDP_Current_Line < VDP_Num_Vis_Lines; VDP_Current_Line++)
	{
		for (unsigned long Pixel = TAB336[VDP_Current_Line] + 8; Pixel < TAB336[VDP_Current_Line] + 336; Pixel++)
		{
			MD_Screen32[Pixel] = Palette32[Screen_16X[Pixel]];
			MD_Screen[Pixel] = Palette[Screen_16X[Pixel]];
		}
	}
	if (VDP_REG_SET4 & 0x1)
		for(VDP_Current_Line = 0; VDP_Current_Line < VDP_Num_Vis_Lines; VDP_Current_Line++)
		{
			int Pixel = TAB336[VDP_Current_Line] + 8 + 320;
			MD_Screen32[Pixel] = 0;
			MD_Screen[Pixel] = 0;
		}
	else
		for(VDP_Current_Line = 0; VDP_Current_Line < VDP_Num_Vis_Lines; VDP_Current_Line++)
		{
			int Pixel = TAB336[VDP_Current_Line] + 8 + 256;
			MD_Screen32[Pixel] = 0;
			MD_Screen[Pixel] = 0;
		}
	if (Sprite_Boxing)
		Core_Draw_Sprite_Boxes();
}

// gens64: 32X layer toggles and priority swap from Gens r57shell mod. A 32X pixel belongs to the
// "high" or "low" 32X plane by its own priority bit (0x8000); Swap_32X_Plane_Priority inverts
// that bit for the compositing against the Genesis picture, the toggles still name the planes
// by the hardware bit. With the default settings this is the r341 compositing.
static inline bool Show_32X_Pixel(unsigned short pix, unsigned short gen)
{
	if (!((pix & 0x8000) ? _32X_Plane_High_On : _32X_Plane_Low_On))
		return false;
	if (!(gen & 0x4000))	// no opaque Genesis pixel here
		return true;
	return ((pix & 0x8000) != 0) != (Swap_32X_Plane_Priority != 0);
}

void Render_MD_Screen32X()
{
	const bool plain = _32X_Plane_On && _32X_Plane_High_On && _32X_Plane_Low_On && !Swap_32X_Plane_Priority;
	for(VDP_Current_Line = 0; VDP_Current_Line < VDP_Num_Vis_Lines; VDP_Current_Line++)
	{
		if (_32X_Plane_On && Screen_32X[TAB336[VDP_Current_Line] + 7])
		for (unsigned long Pixel = TAB336[VDP_Current_Line] + 8; Pixel < TAB336[VDP_Current_Line] + 336; Pixel++)
		{
			unsigned short pix = Screen_32X[Pixel];
			if (plain ? ((pix & 0x8000) || !(Screen_16X[Pixel] & 0x4000)) : Show_32X_Pixel(pix, Screen_16X[Pixel]))
			{
				MD_Screen32[Pixel] = _32X_Palette_32B[pix];
				MD_Screen[Pixel] = _32X_Palette_16B[pix];
			}
			else
			{
				MD_Screen32[Pixel] = Palette32[Screen_16X[Pixel]];
				MD_Screen[Pixel] = Palette[Screen_16X[Pixel]];
			}
		}
		else
			for (unsigned long Pixel = TAB336[VDP_Current_Line] + 8; Pixel < TAB336[VDP_Current_Line] + 336; Pixel++)
			{
				MD_Screen32[Pixel] = Palette32[Screen_16X[Pixel]];
				MD_Screen[Pixel] = Palette[Screen_16X[Pixel]];
			}
	}
	if (Sprite_Boxing)
		Core_Draw_Sprite_Boxes();
}

#ifdef SONICCAMHACK

#else 

// gens64: TMSS (24.12): a VDP access while locked halts the 68000 until the next hard reset
extern "C" int TMSS_Lockup;
static inline void genesis_m68k_exec(int n)
{
	if (!TMSS_Lockup)
		main68k_exec(n);
}

int Do_Genesis_Frame(bool fast)
{
	struct Scope { Scope(){Inside_Frame=1;} ~Scope(){Inside_Frame=0;}} scope;	

	int *buf[2];
	int HInt_Counter;

	if ((CPU_Mode) && (VDP_Reg.Set2 & 0x8))	VDP_Num_Vis_Lines = 240;
	else VDP_Num_Vis_Lines = 224;

	if(!disableSound)
	{
		YM_Buf[0] = FMLeftBuffer(); PSG_Buf[0] = LeftAudioBuffer();
		YM_Buf[1] = FMRightBuffer(); PSG_Buf[1] = RightAudioBuffer();
	}
	YM_Len = PSG_Len = 0;

	Cycles_M68K = Cycles_Z80 = 0;
	Last_BUS_REQ_Cnt = -1000;
	main68k_tripOdometer();
	z80_Clear_Odo(&M_Z80);

	Patch_Codes();

	VRam_Flag = 1;

	VDP_Status &= 0xFFF7;							// Clear V Blank
	if (VDP_Reg.Set4 & 0x2) VDP_Status ^= 0x0010;
	VDP_Reg_Set2_Current = VDP_Reg.Set2;
	VDP_Reg_Set4_Current = VDP_Reg.Set4;

	HInt_Counter = VDP_Reg.H_Int;					// Hint_Counter = step d'interruption H

	if (fast)
		FakeVDPScreen = true;

	for(VDP_Current_Line = 0; VDP_Current_Line < VDP_Num_Vis_Lines; VDP_Current_Line++)
	{
		if(!disableSound)
		{
			buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM_Len += Sound_Extrapol[VDP_Current_Line][1];
			PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
		}

		Fix_Controllers();
		Cycles_M68K += CPL_M68K;
		Cycles_Z80 += CPL_Z80;
		if (DMAT_Length) main68k_addCycles(Update_DMA());
		VDP_Status |= 0x0004;			// HBlank = 1
//		main68k_exec(Cycles_M68K - 436);
		genesis_m68k_exec(Cycles_M68K - M68K_LINE_CYC(404));
		VDP_Status &= 0xFFFB;			// HBlank = 0

		if (--HInt_Counter < 0)
		{
			HInt_Counter = VDP_Reg.H_Int;
			VDP_Int |= 0x4;
			Update_IRQ_Line();
		}

		if (!fast)
			Render_Line();

		genesis_m68k_exec(Cycles_M68K);
		if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
		else z80_Set_Odo(&M_Z80, Cycles_Z80);
		if (SVP_On) SVP_Run();	// gens64: the DSP runs once per line
	}

	if (!fast)
	{
		FakeVDPScreen = false;
		Render_MD_Screen();
	}

	if(!disableSound)
	{
		buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
		buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
		YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
		YM_Len += Sound_Extrapol[VDP_Current_Line][1];
		PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
	}

	Fix_Controllers();
	Cycles_M68K += CPL_M68K;
	Cycles_Z80 += CPL_Z80;
	if (DMAT_Length) main68k_addCycles(Update_DMA());
	if (--HInt_Counter < 0)
	{
		VDP_Int |= 0x4;
		Update_IRQ_Line();
	}

	VDP_Status |= 0x000C;			// VBlank = 1 et HBlank = 1 (retour de balayage vertical en cours)
	genesis_m68k_exec(Cycles_M68K - M68K_LINE_CYC(360));
	if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80 - 168);
	else z80_Set_Odo(&M_Z80, Cycles_Z80 - 168);

	VDP_Status &= 0xFFFB;			// HBlank = 0
	VDP_Status |= 0x0080;			// V Int happened

	VDP_Int |= 0x8;
	Update_IRQ_Line();
	z80_Interrupt(&M_Z80, 0xFF);

	genesis_m68k_exec(Cycles_M68K);
	if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
	else z80_Set_Odo(&M_Z80, Cycles_Z80);
	if (SVP_On) SVP_Run();

	for(VDP_Current_Line++; VDP_Current_Line < VDP_Num_Lines; VDP_Current_Line++)
	{
		if(!disableSound)
		{
			buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM_Len += Sound_Extrapol[VDP_Current_Line][1];
			PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
		}

		Fix_Controllers();
		Cycles_M68K += CPL_M68K;
		Cycles_Z80 += CPL_Z80;
		if (DMAT_Length) main68k_addCycles(Update_DMA());
		VDP_Status |= 0x0004;					// HBlank = 1
//		main68k_exec(Cycles_M68K - 436);
		genesis_m68k_exec(Cycles_M68K - M68K_LINE_CYC(404));
		VDP_Status &= 0xFFFB;					// HBlank = 0

		genesis_m68k_exec(Cycles_M68K);
		if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
		else z80_Set_Odo(&M_Z80, Cycles_Z80);
		if (SVP_On) SVP_Run();	// gens64: the DSP runs once per line
	}

	if(!disableSound)
	{
		PSG_Special_Update();
		YM2612_Special_Update();
	}
	YM_Audio_Frame(FMLeftBuffer(), FMRightBuffer(), Seg_Length, !disableSound);	// gens64: the YM2612 heard (ym_audio.h)
	PSG_Audio_Frame(LeftAudioBuffer(), RightAudioBuffer(), Seg_Length, !disableSound);	// gens64: the PSG heard (psg_audio.h)
	CD32X_Audio_Frame(ExtLeftBuffer(), ExtRightBuffer(), Seg_Length, !disableSound);	// gens64: PCM, PWM (cd32x_audio.h)
	if (Gens64_Prefetch_Hack) Gens64_Prefetch_Flush(); // gens64: Escape 2042
	if (Rom_Mapper == ROM_MAPPER_PAPRIUM) // gens64: the cartridge's processor, every frame
	{
		Paprium_Frame(CPU_Mode, !disableSound);
		if (!disableSound)
		{
			int *pbuf[2] = {LeftAudioBuffer(), RightAudioBuffer()};
			Paprium_Mix(pbuf, Seg_Length);
		}
	}
	if (YX5200_On) // gens64: MP3 music of the KAISER WAVE board; advances with sound off too
	{
		int *yxbuf[2] = {LeftAudioBuffer(), RightAudioBuffer()};
		YX5200_Update(disableSound ? NULL : yxbuf, Seg_Length);
	}
	if (MegaSD_CD_On) // gens64 (25.12): the MegaSD's CD audio; advances with sound off too
	{
		int *msdbuf[2] = {LeftAudioBuffer(), RightAudioBuffer()};
		MegaSD_CD_Frame(disableSound ? NULL : msdbuf, Seg_Length);
	}
	if(!disableSound && !disableSound2)
	{
		Sound_Filter_Frame();	// gens64 (27.12): Sound > Console Filter
		Core_Sound_Frame_Done();	// gens64: WAV and AVI dumps (interface)
		if (GYM_Dumping) Core_GYM_Write((unsigned char) 0, (unsigned char) 0, (unsigned char) 0);
	}
#ifdef RKABOXHACK
		CamX = CheatRead<short>(0xB158);
		CamY = CheatRead<short>(0xB1D6);
#endif
	if (!fast)
		Core_Ram_Search_Update();
//	if (SRAM_ON != SRAM_Was_On) 
//	{
//		SRAM_Was_On = SRAM_ON;
//		if (SRAM_ON) sprintf(Str_Tmp,"SRAM enabled");
//		else		 sprintf(Str_Tmp,"SRAM disabled");;
//		Core_Info(Str_Tmp);
//	}
	return(1);
}

DO_FRAME_HEADER(Do_Genesis_Frame, Do_Genesis_Frame_No_VDP)
{
	return Do_Genesis_Frame(false);
}

DO_FRAME_HEADER(Do_Genesis_Frame_No_VDP, Do_Genesis_Frame_No_VDP)
{
	return Do_Genesis_Frame(true);
}


#endif

extern int Debugger_Stopped;	// debugwindow.cpp (gens64)
int Do_VDP_Refresh()
{
	// gens64: not while a debugger holds the CPU at a breakpoint, in the middle of a frame: redrawing
	// all lines would reset VDP_Current_Line and the sprite state the frame is still using
	// (Put_Info and Show_Genesis_Screen call this; the screen is then just flipped as it is)
	if (Debugger_Stopped)
		return 0;
	if ((CPU_Mode) && (VDP_Reg.Set2 & 0x8))	VDP_Num_Vis_Lines = 240;
	else VDP_Num_Vis_Lines = 224;

	if(!_32X_Started)
	{
		if(Genesis_Started || SegaCD_Started)
		{
			if(FakeVDPScreen)
				for(VDP_Current_Line = 0; VDP_Current_Line < VDP_Num_Vis_Lines; VDP_Current_Line++)
					Render_Line();
			Render_MD_Screen();
		}
		else // emulation hasn't started so just set all pixels to black
		{
			memset(MD_Screen, 0, sizeof(MD_Screen));
			memset(MD_Screen32, 0, sizeof(MD_Screen32));
		}
	}
	else
	{
		if(FakeVDPScreen)
			for(VDP_Current_Line = 0; VDP_Current_Line < VDP_Num_Vis_Lines; VDP_Current_Line++)
				Render_Line_32X();
		Render_MD_Screen32X();
	}

	Core_Ram_Search_Update();
#ifdef RKABOXHACK
	CamX = CheatRead<short>(0xB158);
	CamY = CheatRead<short>(0xB1D6);
	DrawBoxes();
#endif
#ifdef SONICCAMHACK
	CamX = CheatRead<short>(CAMOFFSET1);
	CamY = CheatRead<short>(CAMOFFSET1+4);
	DrawBoxes();
#endif

	Core_Lua_Event(LUACALL_AFTEREMULATIONGUI);

	return(0);
}
/*************************************/
/*                32X                */
/*************************************/


int Init_32X(struct Rom *MD_Rom)
{
	char Str_Err[256];
	FILE *f;
	int i;

	if (f = fopen(_32X_Genesis_Bios, "rb"))
	{
		fread(&_32X_Genesis_Rom[0], 1, 256, f);
		Byte_Swap(&_32X_Genesis_Rom[0], 256);
		fclose(f);
	}
	else
	{
		Core_Message("Error", "Your 32X bios files aren't correctly configured :\nGenesis 32X bios not found.\nGo to menu 'Option -> Bios/Misc Files' to set up them");
		return 0;
	}

	if (f = fopen(_32X_Master_Bios, "rb"))
	{
		fread(&_32X_MSH2_Rom[0], 1, 2 * 1024, f);
		fclose(f);
	}
	else
	{
		Core_Message("Error", "Your 32X bios files aren't correctly configured :\nMaster SH2 bios not found.\nGo to menu 'Option -> Bios/Misc Files' to set up them");
		return 0;
	}

	if (f = fopen(_32X_Slave_Bios, "rb"))
	{
		fread(&_32X_SSH2_Rom[0], 1, 1 * 1024, f);
		fclose(f);
	}
	else
	{
		Core_Message("Error", "Your 32X bios files aren't correctly configured :\nSlave SH2 bios not found.\nGo to menu 'Option -> Bios/Misc Files' to set up them");
		return 0;
	}

	Misc_Genesis_Init();

	Flag_Clr_Scr = 1;
	Debug = Paused = Frame_Number = 0;
	SRAM_Start = SRAM_End = SRAM_ON = SRAM_Write = 0;
	Controller_1_COM = Controller_2_COM = 0;

	if (!Kaillera_Client_Running)
	{
		if ((MD_Rom->Ram_Infos[8] == 'R') && (MD_Rom->Ram_Infos[9] == 'A') && (MD_Rom->Ram_Infos[10] & 0x40))
		{
			SRAM_Start = MD_Rom->Ram_Start_Address & 0x0F80000;		// multiple de 0x080000
			SRAM_End = MD_Rom->Ram_End_Address;
		}
		else
		{
			SRAM_Start = 0x200000;
			SRAM_End = 0x20FFFF;
		}

		if ((SRAM_Start > SRAM_End) || ((SRAM_End - SRAM_Start) >= (64 * 1024)))
			SRAM_End = SRAM_Start + (64 * 1024) - 1;

		if (Rom_Size <= (2 * 1024 * 1024))
		{
			SRAM_ON = 1;
			SRAM_Write = 1;
		}

		SRAM_Start &= 0xFFFFFFFE;
		SRAM_End |= 0x00000001;

//		sprintf(Str_Err, "deb = %.8X end = %.8X", SRAM_Start, SRAM_End);
//		MessageBox(HWnd, Str_Err, "", MB_OK);

		if ((SRAM_End - SRAM_Start) <= 2) SRAM_Custom = 1;
		else SRAM_Custom = 0;

		Load_SRAM();
	}
	
	switch(Country)
	{
		default:
		case -1:
			Detect_Country_Genesis();
			break;

		case 0:
			Game_Mode = 0;
			CPU_Mode = 0;

			break;

		case 1:
			Game_Mode = 1;
			CPU_Mode = 0;
			break;

		case 2:
			Game_Mode = 1;
			CPU_Mode = 1;
			break;

		case 3:
			Game_Mode = 0;
			CPU_Mode = 1;
			break;
	}

	if (CPU_Mode == 1)
		sprintf(Str_Err, GENS_NAME " - 32X (PAL) : %s",MD_Rom->Rom_Name_W);
	else
		sprintf(Str_Err, GENS_NAME " - 32X (NTSC) : %s",MD_Rom->Rom_Name_W);

	// Modif N. - remove double-spaces from title bar
	for(int i = 0 ; i < (int)strlen(Str_Err)-1 ; i++)
		if(Str_Err[i] == Str_Err[i+1] && Str_Err[i] == ' ')
			memmove(Str_Err+i, Str_Err+i+1, strlen(Str_Err+i+1)+1), i--;	// gens64: the strings overlap (strcpy: undefined)

	Core_Set_Title(Str_Err);

	VDP_Num_Vis_Lines = 224;
	Gen_Version = 0x20 + 0x0;	 	// Version de la megadrive (0x0 - 0xF)

	memcpy(_32X_Rom, Rom_Data, 4 * 1024 * 1024);	// no byteswapped image (for SH2)
	Byte_Swap(Rom_Data, Rom_Size);					// byteswapped image (for 68000)

	// a bunch of 32x stuff that was left uninitialized before (most of it, at least)
	{
		for(int contextNum=0; contextNum<2; contextNum++)
		{
			SH2_CONTEXT* context = (contextNum == 0) ? &M_SH2 : &S_SH2;
			memset(&context->IO_Reg, 0, sizeof(context->IO_Reg));
			memset(&context->DVCR, 0, sizeof(context->BCR1) + ((char*)&context->BCR1 - (char*)&context->DVCR));
			// gens64 (WWF WrestleMania - The Arcade Game): the memset above also cleared
			// what SH2_Init sets once and nothing sets again: the clock divider tables of the watchdog
			// and free running timers (with zeros the timers ran at the wrong rate: WWF desynced from
			// Gens RR 11, which had no memset, at frame 118) and BCR1 (0x03F0, bit 15 = slave).
			// Restore them as SH2_Init sets them. Other 32X movies: same emulation.
			context->BCR1 = 0x03F0 | (contextNum ? 0x8000 : 0);
			static const unsigned char wdt[8] = {16 - 1, 16 - 6, 16 - 7, 16 - 8, 16 - 9, 16 - 10, 16 - 12, 16 - 13};
			static const unsigned char frt[4] = {8 - 3, 8 - 5, 8 - 7, 0};
			memcpy(context->WDT_Tab, wdt, 8);
			memcpy(context->FRT_Tab, frt, 4);
		}
		memset(_32X_Ram, 0, sizeof(_32X_Ram));
		memset(_MSH2_Reg, 0, sizeof(_MSH2_Reg));
		memset(_SSH2_Reg, 0, sizeof(_SSH2_Reg));
		memset(_SH2_VDP_Reg, 0, sizeof(_SH2_VDP_Reg));
		memset(_32X_VDP_CRam, 0, sizeof(_32X_VDP_CRam));
		memset(_32X_Comm, 0, sizeof(_32X_Comm));
		_32X_ADEN = 0;
		_32X_RES = 0;
		_32X_FM = 0;
		_32X_RV = 0;
		Cycles_MSH2 = 0;
		Cycles_SSH2 = 0;
		// gens64 (19.12): through volatile. PWM_Enable lies inside the memset (pwm_asm.c: one structure),
		// but to the compiler it is another variable: it dropped the store back (the value just read,
		// "nothing changed it"), and loading a 32X ROM left Sound > PWM off (no PWM sound; the PWM timer
		// ran only while the game had set a mode), unlike Gens RR
		volatile unsigned int *pwmEnable = &PWM_Enable;
		unsigned int pwmEnabled = *pwmEnable;
		memset(&PWM_FIFO_R, 0, sizeof(PWM_Out_R_Tmp) + ((char*)&PWM_Out_R_Tmp - (char*)&PWM_FIFO_R));
		*pwmEnable = pwmEnabled;
	}

	MSH2_Reset();
	SSH2_Reset();
	YX5200_Close();
	Flash_CFI_Init(0);
	SVP_Close();
	SF_Close();
	Mapper_Init(1);	// gens64: mapper for ROMs over 6 MB (needs the byteswapped ROM)
	Gens64_M68K_Settings(0);
	M68K_Reset(1,1);
	Z80_Reset();
	Reset_VDP();
	FakeVDPScreen = true;
	_32X_VDP_Reset();
	_32X_Set_FB();
	PWM_Init();

	if (CPU_Mode)
	{
		CPL_Z80 = Round_Double((((double) CLOCK_PAL / 15.0) / 50.0) / 312.0);
		CPL_M68K = Round_Double((((double) CLOCK_PAL / 7.0) / 50.0) / 312.0);
		CPL_MSH2 = Round_Double(((((((double) CLOCK_PAL / 7.0) * 3.0) / 50.0) / 312.0) * (double) MSH2_Speed) / 100.0);
		CPL_SSH2 = Round_Double(((((((double) CLOCK_PAL / 7.0) * 3.0) / 50.0) / 312.0) * (double) SSH2_Speed) / 100.0);

		VDP_Num_Lines = 312;
		VDP_Status |= 0x0001;
		_32X_VDP.Mode &= ~0x8000;

		YM2612_Init(CLOCK_PAL / 7, Sound_Rate, YM2612_Improv);
		PSG_Init(CLOCK_PAL / 15, Sound_Rate);
	}
	else
	{
		CPL_Z80 = Round_Double((((double) CLOCK_NTSC / 15.0) / 60.0) / 262.0);
		CPL_M68K = Round_Double((((double) CLOCK_NTSC / 7.0) / 60.0) / 262.0);
		CPL_MSH2 = Round_Double(((((((double) CLOCK_NTSC / 7.0) * 3.0) / 60.0) / 262.0) * (double) MSH2_Speed) / 100.0);
		CPL_SSH2 = Round_Double(((((((double) CLOCK_NTSC / 7.0) * 3.0) / 60.0) / 262.0) * (double) SSH2_Speed) / 100.0);

		VDP_Num_Lines = 262;
		VDP_Status &= 0xFFFE;
		_32X_VDP.Mode |= 0x8000;

		YM2612_Init(CLOCK_NTSC / 7, Sound_Rate, YM2612_Improv);
		PSG_Init(CLOCK_NTSC / 15, Sound_Rate);
	}

	_32X_VDP.State |= 0x2000;

	magic_key_take();	// gens64 (28.12)
	Checksum_At_Load();	// gens64 (28.12)

	if (Sound_Enable) Core_Sound_Restart();

	Load_Patch_File();
	Core_Menu_Changed();

	Core_Frame_Timer_Reset();

	Update_Frame = Do_32X_Frame;
	Update_Frame_Fast = Do_32X_Frame_No_VDP;

	// We patch the Master SH2 bios with ROM bios
	// this permit 32X games with older BIOS version to run correctly
	// Ecco 32X demo needs it

	for(i = 0; i < 0x400; i++) _32X_MSH2_Rom[i + 0x36C] = _32X_Rom[i + 0x400];

	_32X_Started = 1; // used inside reset_address_info
	SegaCD_Started = 0;
	Core_Ram_Search_Reset();
	Core_Lua_Restart_All();

	return 1;
}


void Reset_32X()
{
	int i;

	//Paused = 0;
	Controller_1_COM = Controller_2_COM = 0;
	_32X_ADEN = _32X_RES = _32X_FM = _32X_RV = 0;

	if (Rom_Size <= (2 * 1024 * 1024))
	{
		SRAM_ON = 1;
		SRAM_Write = 1;
	}
	else
	{
		SRAM_ON = 0;
		SRAM_Write = 0;
	}

	MSH2_Reset();
	SSH2_Reset();
	M68K_Reset(1,1);
	Z80_Reset();
	Reset_VDP();
	FakeVDPScreen = true;
	_32X_VDP_Reset();
	_32X_Set_FB();
	YM2612_Reset();
	PWM_Init();

	if (CPU_Mode)
	{
		VDP_Status |= 1;
		_32X_VDP.Mode &= ~0x8000;
	}
	else
	{
		VDP_Status &= ~1;
		_32X_VDP.Mode |= 0x8000;
	}

	_32X_VDP.State |= 0x2000;

	if (Auto_Fix_CS) Fix_Checksum();

	// We patch the Master SH2 bios with ROM bios
	// this permit 32X games with older BIOS version to run correctly
	// Ecco 32X demo needs it

	for(i = 0; i < 0x400; i++) _32X_MSH2_Rom[i + 0x36C] = _32X_Rom[i + 0x400];
}

int Do_32X_Frame(bool fast)
{
	struct Scope { Scope(){Inside_Frame=1;} ~Scope(){Inside_Frame=0;}} scope;	

	int i, j, k, l, p_i, p_j, p_k, p_l, *buf[2];
	int HInt_Counter, HInt_Counter_32X;
	int CPL_PWM;

	if ((CPU_Mode) && (VDP_Reg.Set2 & 0x8))	VDP_Num_Vis_Lines = 240;
	else VDP_Num_Vis_Lines = 224;

	if(!disableSound)
	{
		YM_Buf[0] = FMLeftBuffer(); PSG_Buf[0] = LeftAudioBuffer();
		YM_Buf[1] = FMRightBuffer(); PSG_Buf[1] = RightAudioBuffer();
	}
	YM_Len = PSG_Len = 0;

	CPL_PWM = CPL_M68K * 3;

	PWM_Cycles = Cycles_SSH2 = Cycles_MSH2 = Cycles_M68K = Cycles_Z80 = 0;
	Last_BUS_REQ_Cnt = -1000;

	main68k_tripOdometer();
	z80_Clear_Odo(&M_Z80);
	SH2_Clear_Odo(&M_SH2);
	SH2_Clear_Odo(&S_SH2);
	PWM_Clear_Timer();

	Patch_Codes();

	VRam_Flag = 1;

	VDP_Status &= 0xFFF7;							// Clear V Blank
	if (VDP_Reg.Set4 & 0x2) VDP_Status ^= 0x0010;
	VDP_Reg_Set2_Current = VDP_Reg.Set2;
	VDP_Reg_Set4_Current = VDP_Reg.Set4;
	_32X_VDP.State &= ~0x8000;

	HInt_Counter = VDP_Reg.H_Int;					// Hint_Counter = step d'interruption H
	HInt_Counter_32X = _32X_HIC;

	p_i = 84;
	p_j = (p_i * CPL_MSH2) / CPL_M68K;
	p_k = (p_i * CPL_SSH2) / CPL_M68K;
	p_l = p_i * 3;

	if (fast)
		FakeVDPScreen = true;

	for(VDP_Current_Line = 0; VDP_Current_Line < VDP_Num_Vis_Lines; VDP_Current_Line++)
	{
		if(!disableSound)
		{
			buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			PWM_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM_Len += Sound_Extrapol[VDP_Current_Line][1];
			PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
		}

		i = Cycles_M68K + (p_i * 2);
		j = Cycles_MSH2 + (p_j * 2);
		k = Cycles_SSH2 + (p_k * 2);
		l = PWM_Cycles + (p_l * 2);

		Fix_Controllers();
		Cycles_M68K += CPL_M68K;
		Cycles_MSH2 += CPL_MSH2;
		Cycles_SSH2 += CPL_SSH2;
		Cycles_Z80 += CPL_Z80;
		PWM_Cycles += CPL_PWM;
		if (DMAT_Length) main68k_addCycles(Update_DMA());
		VDP_Status |= 0x0004;			// HBlank = 1
		_32X_VDP.State |= 0x6000;

		main68k_exec(i - p_i);
		SH2_Exec(&M_SH2, j - p_j);
		SH2_Exec(&S_SH2, k - p_k);
		PWM_Update_Timer(l - p_l);

		VDP_Status &= ~0x0004;			// HBlank = 0
		_32X_VDP.State &= ~0x6000;

		if (--HInt_Counter < 0)
		{
			HInt_Counter = VDP_Reg.H_Int;
			VDP_Int |= 0x4;
			Update_IRQ_Line();
		}

		if (--HInt_Counter_32X < 0)
		{
			HInt_Counter_32X = _32X_HIC;
			if (_32X_MINT & 0x04) SH2_Interrupt(&M_SH2, 10);
			if (_32X_SINT & 0x04) SH2_Interrupt(&S_SH2, 10);
		}

		if (!fast)
			Render_Line_32X();

#ifdef _DEBUG
		static int _32X_Prev_Rend_Mode = -1;
		if (_32X_Rend_Mode != _32X_Prev_Rend_Mode)
		{
			char temp[20];
			sprintf(temp,"32X Video Mode: %d",_32X_Rend_Mode);
			Core_Set_Title(temp);
			_32X_Prev_Rend_Mode = _32X_Rend_Mode;
		}
#endif

		/* instruction by instruction execution */
		
		while (i < Cycles_M68K)
		{
			main68k_exec(i);
			SH2_Exec(&M_SH2, j);
			SH2_Exec(&S_SH2, k);
			PWM_Update_Timer(l);
			i += p_i;
			j += p_j;
			k += p_k;
			l += p_l;
		}

		main68k_exec(Cycles_M68K);
		SH2_Exec(&M_SH2, Cycles_MSH2);
		SH2_Exec(&S_SH2, Cycles_SSH2);
		PWM_Update_Timer(PWM_Cycles);
		if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
		else z80_Set_Odo(&M_Z80, Cycles_Z80);
	}

	if (!fast)
	{
		FakeVDPScreen = false;
		Render_MD_Screen32X();
	}

	if(!disableSound)
	{
		buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
		buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
		YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
		PWM_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
		YM_Len += Sound_Extrapol[VDP_Current_Line][1];
		PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
	}

	i = Cycles_M68K + p_i;
	j = Cycles_MSH2 + p_j;
	k = Cycles_SSH2 + p_k;
	l = PWM_Cycles + p_l;

	Fix_Controllers();
	Cycles_M68K += CPL_M68K;
	Cycles_MSH2 += CPL_MSH2;
	Cycles_SSH2 += CPL_SSH2;
	Cycles_Z80 += CPL_Z80;
	PWM_Cycles += CPL_PWM;
	if (DMAT_Length) main68k_addCycles(Update_DMA());
	if (--HInt_Counter < 0)
	{
		VDP_Int |= 0x4;
		Update_IRQ_Line();
	}

	if (--HInt_Counter_32X < 0)
	{
		HInt_Counter_32X = _32X_HIC;
		if (_32X_MINT & 0x04) SH2_Interrupt(&M_SH2, 10);
		if (_32X_SINT & 0x04) SH2_Interrupt(&S_SH2, 10);
	}

	VDP_Status |= 0x000C;			// VBlank = 1 et HBlank = 1 (retour de balayage vertical en cours)
	_32X_VDP.State |= 0xE000;		// VBlank = 1, HBlank = 1, PEN = 1

	if (_32X_VDP.State & 0x10000) _32X_VDP.State |= 1;
	else _32X_VDP.State &= ~1;

	_32X_Set_FB();

	while (i < (Cycles_M68K - 360))
	{
		main68k_exec(i);
		SH2_Exec(&M_SH2, j);
		SH2_Exec(&S_SH2, k);
		PWM_Update_Timer(l);
		i += p_i;
		j += p_j;
		k += p_k;
		l += p_l;
	}

	main68k_exec(Cycles_M68K - 360);
	if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80 - 168);
	else z80_Set_Odo(&M_Z80, Cycles_Z80 - 168);

	VDP_Status &= ~0x0004;			// HBlank = 0
	_32X_VDP.State &= ~0x4000;
	VDP_Status |= 0x0080;			// V Int happened

	VDP_Int |= 0x8;
	Update_IRQ_Line();
	if (_32X_MINT & 0x08) SH2_Interrupt(&M_SH2, 12);
	if (_32X_SINT & 0x08) SH2_Interrupt(&S_SH2, 12);
	z80_Interrupt(&M_Z80, 0xFF);

	while (i < Cycles_M68K)
	{
		main68k_exec(i);
		SH2_Exec(&M_SH2, j);
		SH2_Exec(&S_SH2, k);
		PWM_Update_Timer(l);
		i += p_i;
		j += p_j;
		k += p_k;
		l += p_l;
	}

	main68k_exec(Cycles_M68K);
	SH2_Exec(&M_SH2, Cycles_MSH2);
	SH2_Exec(&S_SH2, Cycles_SSH2);
	PWM_Update_Timer(PWM_Cycles);
	if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
	else z80_Set_Odo(&M_Z80, Cycles_Z80);

	for(VDP_Current_Line++; VDP_Current_Line < VDP_Num_Lines; VDP_Current_Line++)
	{
		if(!disableSound)
		{
			buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			PWM_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM_Len += Sound_Extrapol[VDP_Current_Line][1];
			PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
		}

		i = Cycles_M68K + (p_i * 2);
		j = Cycles_MSH2 + (p_j * 2);
		k = Cycles_SSH2 + (p_k * 2);
		l = PWM_Cycles + (p_l * 2);

		Fix_Controllers();
		Cycles_M68K += CPL_M68K;
		Cycles_MSH2 += CPL_MSH2;
		Cycles_SSH2 += CPL_SSH2;
		Cycles_Z80 += CPL_Z80;
		PWM_Cycles += CPL_PWM;
		if (DMAT_Length) main68k_addCycles(Update_DMA());
		VDP_Status |= 0x0004;			// HBlank = 1
		_32X_VDP.State |= 0x6000;

		main68k_exec(i - p_i);
		SH2_Exec(&M_SH2, j - p_j);
		SH2_Exec(&S_SH2, k - p_k);
		PWM_Update_Timer(l - p_l);

		VDP_Status &= ~0x0004;			// HBlank = 0
		_32X_VDP.State &= ~0x6000;

		if (--HInt_Counter_32X < 0)
		{
			HInt_Counter_32X = _32X_HIC;
			if ((_32X_MINT & 0x04) && (_32X_MINT & 0x80)) SH2_Interrupt(&M_SH2, 10);
			if ((_32X_SINT & 0x04) && (_32X_SINT & 0x80)) SH2_Interrupt(&S_SH2, 10);
		}

		/* instruction by instruction execution */
		
		while (i < Cycles_M68K)
		{
			main68k_exec(i);
			SH2_Exec(&M_SH2, j);
			SH2_Exec(&S_SH2, k);
			PWM_Update_Timer(l);
			i += p_i;
			j += p_j;
			k += p_k;
			l += p_l;
		}

		main68k_exec(Cycles_M68K);
		SH2_Exec(&M_SH2, Cycles_MSH2);
		SH2_Exec(&S_SH2, Cycles_SSH2);
		PWM_Update_Timer(PWM_Cycles);
		if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
		else z80_Set_Odo(&M_Z80, Cycles_Z80);
	}

	if(!disableSound)
	{
		PSG_Special_Update();
		YM2612_Special_Update();
	}
	YM_Audio_Frame(FMLeftBuffer(), FMRightBuffer(), Seg_Length, !disableSound);	// gens64: the YM2612 heard (ym_audio.h)
	PSG_Audio_Frame(LeftAudioBuffer(), RightAudioBuffer(), Seg_Length, !disableSound);	// gens64: the PSG heard (psg_audio.h)
	CD32X_Audio_Frame(ExtLeftBuffer(), ExtRightBuffer(), Seg_Length, !disableSound);	// gens64: PCM, PWM (cd32x_audio.h)
	if(!disableSound && !disableSound2)
	{
		Sound_Filter_Frame();	// gens64 (27.12): Sound > Console Filter
		Core_Sound_Frame_Done();	// gens64: WAV and AVI dumps (interface)
		if (GYM_Dumping) Core_GYM_Write((unsigned char) 0, (unsigned char) 0, (unsigned char) 0);
	}

	if (!fast)
		Core_Ram_Search_Update();

	return 1;
}

DO_FRAME_HEADER(Do_32X_Frame, Do_32X_Frame_No_VDP)
{
	return Do_32X_Frame(false);
}

DO_FRAME_HEADER(Do_32X_Frame_No_VDP, Do_32X_Frame_No_VDP)
{
	return Do_32X_Frame(true);
}

// gens64 (24.12): Sega CD + 32X: Do_32X_Frame with the Sega CD's parts of Do_SegaCD_Frame (the sub
// 68000 at the end of each line, the CDC, its timer, PCM and the CD audio)
static int cd32x_frame(bool fast, bool acc)
{
	struct Scope { Scope(){Inside_Frame=1;} ~Scope(){Inside_Frame=0;}} scope;	

	int i, j, k, l, p_i, p_j, p_k, p_l, *buf[2];
	int s = 0;
	const int p_s = 39;	// acc: the sub 68000 every 39 of its cycles, as Do_SegaCD_Frame_Cycle_Accurate
	int HInt_Counter, HInt_Counter_32X;
	int CPL_PWM;

	if ((CPU_Mode) && (VDP_Reg.Set2 & 0x8))	VDP_Num_Vis_Lines = 240;
	else VDP_Num_Vis_Lines = 224;

	if(!disableSound)
	{
		YM_Buf[0] = FMLeftBuffer(); PSG_Buf[0] = LeftAudioBuffer();
		YM_Buf[1] = FMRightBuffer(); PSG_Buf[1] = RightAudioBuffer();
	}
	YM_Len = PSG_Len = 0;

	CPL_PWM = CPL_M68K * 3;
	CPL_S68K = 795;

	PWM_Cycles = Cycles_SSH2 = Cycles_MSH2 = Cycles_M68K = Cycles_Z80 = Cycles_S68K = 0;
	Last_BUS_REQ_Cnt = -1000;

	main68k_tripOdometer();
	sub68k_tripOdometer();
	z80_Clear_Odo(&M_Z80);
	SH2_Clear_Odo(&M_SH2);
	SH2_Clear_Odo(&S_SH2);
	PWM_Clear_Timer();

	Patch_Codes();

	VRam_Flag = 1;

	VDP_Status &= 0xFFF7;							// Clear V Blank
	if (VDP_Reg.Set4 & 0x2) VDP_Status ^= 0x0010;
	VDP_Reg_Set2_Current = VDP_Reg.Set2;
	VDP_Reg_Set4_Current = VDP_Reg.Set4;
	_32X_VDP.State &= ~0x8000;

	HInt_Counter = VDP_Reg.H_Int;					// Hint_Counter = step d'interruption H
	HInt_Counter_32X = _32X_HIC;

	p_i = acc ? 24 : 84;	// acc: the main 68000 every 24 cycles (Do_SegaCD_Frame_Cycle_Accurate), the SH2s with it
	p_j = (p_i * CPL_MSH2) / CPL_M68K;
	p_k = (p_i * CPL_SSH2) / CPL_M68K;
	p_l = p_i * 3;

	if (fast)
		FakeVDPScreen = true;

	for(VDP_Current_Line = 0; VDP_Current_Line < VDP_Num_Vis_Lines; VDP_Current_Line++)
	{
		if(!disableSound)
		{
			buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			if (PCM_Enable) Update_PCM(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			PWM_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM_Len += Sound_Extrapol[VDP_Current_Line][1];
			PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
		}

		i = Cycles_M68K + (p_i * 2);
		s = Cycles_S68K + p_s;
		j = Cycles_MSH2 + (p_j * 2);
		k = Cycles_SSH2 + (p_k * 2);
		l = PWM_Cycles + (p_l * 2);

		Fix_Controllers();
		Cycles_M68K += CPL_M68K;
		Cycles_MSH2 += CPL_MSH2;
		Cycles_SSH2 += CPL_SSH2;
		Cycles_Z80 += CPL_Z80;
		if (S68K_State == 1) Cycles_S68K += CPL_S68K;
		Update_CDC_TRansfert();
		PWM_Cycles += CPL_PWM;
		if (DMAT_Length) main68k_addCycles(Update_DMA());
		VDP_Status |= 0x0004;			// HBlank = 1
		_32X_VDP.State |= 0x6000;

		main68k_exec(i - p_i);
		SH2_Exec(&M_SH2, j - p_j);
		SH2_Exec(&S_SH2, k - p_k);
		PWM_Update_Timer(l - p_l);

		VDP_Status &= ~0x0004;			// HBlank = 0
		_32X_VDP.State &= ~0x6000;

		if (--HInt_Counter < 0)
		{
			HInt_Counter = VDP_Reg.H_Int;
			VDP_Int |= 0x4;
			Update_IRQ_Line();
		}

		if (--HInt_Counter_32X < 0)
		{
			HInt_Counter_32X = _32X_HIC;
			if (_32X_MINT & 0x04) SH2_Interrupt(&M_SH2, 10);
			if (_32X_SINT & 0x04) SH2_Interrupt(&S_SH2, 10);
		}

		if (!fast)
			Render_Line_32X();

#ifdef _DEBUG
		static int _32X_Prev_Rend_Mode = -1;
		if (_32X_Rend_Mode != _32X_Prev_Rend_Mode)
		{
			char temp[20];
			sprintf(temp,"32X Video Mode: %d",_32X_Rend_Mode);
			Core_Set_Title(temp);
			_32X_Prev_Rend_Mode = _32X_Rend_Mode;
		}
#endif

		/* instruction by instruction execution */
		
		while (i < Cycles_M68K)
		{
			main68k_exec(i);
			SH2_Exec(&M_SH2, j);
			SH2_Exec(&S_SH2, k);
			PWM_Update_Timer(l);
			i += p_i;
			j += p_j;
			k += p_k;
			l += p_l;
			if (acc && s < Cycles_S68K)
			{
				sub68k_exec(s);
				s += p_s;
			}
		}

		main68k_exec(Cycles_M68K);
		SH2_Exec(&M_SH2, Cycles_MSH2);
		SH2_Exec(&S_SH2, Cycles_SSH2);
		PWM_Update_Timer(PWM_Cycles);
		sub68k_exec(Cycles_S68K);
		if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
		else z80_Set_Odo(&M_Z80, Cycles_Z80);
		Update_SegaCD_Timer();
	}

	if (!fast)
	{
		FakeVDPScreen = false;
		Render_MD_Screen32X();
	}

	if(!disableSound)
	{
		buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
		buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
		if (PCM_Enable) Update_PCM(buf, Sound_Extrapol[VDP_Current_Line][1]);
		YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
		PWM_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
		YM_Len += Sound_Extrapol[VDP_Current_Line][1];
		PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
	}

	i = Cycles_M68K + p_i;
	s = Cycles_S68K + p_s;
	j = Cycles_MSH2 + p_j;
	k = Cycles_SSH2 + p_k;
	l = PWM_Cycles + p_l;

	Fix_Controllers();
	Cycles_M68K += CPL_M68K;
	Cycles_MSH2 += CPL_MSH2;
	Cycles_SSH2 += CPL_SSH2;
	Cycles_Z80 += CPL_Z80;
	if (S68K_State == 1) Cycles_S68K += CPL_S68K;
	Update_CDC_TRansfert();
	PWM_Cycles += CPL_PWM;
	if (DMAT_Length) main68k_addCycles(Update_DMA());
	if (--HInt_Counter < 0)
	{
		VDP_Int |= 0x4;
		Update_IRQ_Line();
	}

	if (--HInt_Counter_32X < 0)
	{
		HInt_Counter_32X = _32X_HIC;
		if (_32X_MINT & 0x04) SH2_Interrupt(&M_SH2, 10);
		if (_32X_SINT & 0x04) SH2_Interrupt(&S_SH2, 10);
	}

	VDP_Status |= 0x000C;			// VBlank = 1 et HBlank = 1 (retour de balayage vertical en cours)
	_32X_VDP.State |= 0xE000;		// VBlank = 1, HBlank = 1, PEN = 1

	if (_32X_VDP.State & 0x10000) _32X_VDP.State |= 1;
	else _32X_VDP.State &= ~1;

	_32X_Set_FB();

	while (i < (Cycles_M68K - 360))
	{
		main68k_exec(i);
		SH2_Exec(&M_SH2, j);
		SH2_Exec(&S_SH2, k);
		PWM_Update_Timer(l);
		i += p_i;
		j += p_j;
		k += p_k;
		l += p_l;
		if (acc && s < Cycles_S68K - 586)
		{
			sub68k_exec(s);
			s += p_s;
		}
	}

	main68k_exec(Cycles_M68K - 360);
	sub68k_exec(Cycles_S68K - 586);
	if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80 - 168);
	else z80_Set_Odo(&M_Z80, Cycles_Z80 - 168);

	VDP_Status &= ~0x0004;			// HBlank = 0
	_32X_VDP.State &= ~0x4000;
	VDP_Status |= 0x0080;			// V Int happened

	VDP_Int |= 0x8;
	Update_IRQ_Line();
	if (_32X_MINT & 0x08) SH2_Interrupt(&M_SH2, 12);
	if (_32X_SINT & 0x08) SH2_Interrupt(&S_SH2, 12);
	z80_Interrupt(&M_Z80, 0xFF);

	while (i < Cycles_M68K)
	{
		main68k_exec(i);
		SH2_Exec(&M_SH2, j);
		SH2_Exec(&S_SH2, k);
		PWM_Update_Timer(l);
		i += p_i;
		j += p_j;
		k += p_k;
		l += p_l;
		if (acc && s < Cycles_S68K)
		{
			sub68k_exec(s);
			s += p_s;
		}
	}

	main68k_exec(Cycles_M68K);
	SH2_Exec(&M_SH2, Cycles_MSH2);
	SH2_Exec(&S_SH2, Cycles_SSH2);
	PWM_Update_Timer(PWM_Cycles);
	sub68k_exec(Cycles_S68K);
	if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
	else z80_Set_Odo(&M_Z80, Cycles_Z80);
	Update_SegaCD_Timer();

	for(VDP_Current_Line++; VDP_Current_Line < VDP_Num_Lines; VDP_Current_Line++)
	{
		if(!disableSound)
		{
			buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			if (PCM_Enable) Update_PCM(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			PWM_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM_Len += Sound_Extrapol[VDP_Current_Line][1];
			PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
		}

		i = Cycles_M68K + (p_i * 2);
		s = Cycles_S68K + p_s;
		j = Cycles_MSH2 + (p_j * 2);
		k = Cycles_SSH2 + (p_k * 2);
		l = PWM_Cycles + (p_l * 2);

		Fix_Controllers();
		Cycles_M68K += CPL_M68K;
		Cycles_MSH2 += CPL_MSH2;
		Cycles_SSH2 += CPL_SSH2;
		Cycles_Z80 += CPL_Z80;
		if (S68K_State == 1) Cycles_S68K += CPL_S68K;
		Update_CDC_TRansfert();
		PWM_Cycles += CPL_PWM;
		if (DMAT_Length) main68k_addCycles(Update_DMA());
		VDP_Status |= 0x0004;			// HBlank = 1
		_32X_VDP.State |= 0x6000;

		main68k_exec(i - p_i);
		SH2_Exec(&M_SH2, j - p_j);
		SH2_Exec(&S_SH2, k - p_k);
		PWM_Update_Timer(l - p_l);

		VDP_Status &= ~0x0004;			// HBlank = 0
		_32X_VDP.State &= ~0x6000;

		if (--HInt_Counter_32X < 0)
		{
			HInt_Counter_32X = _32X_HIC;
			if ((_32X_MINT & 0x04) && (_32X_MINT & 0x80)) SH2_Interrupt(&M_SH2, 10);
			if ((_32X_SINT & 0x04) && (_32X_SINT & 0x80)) SH2_Interrupt(&S_SH2, 10);
		}

		/* instruction by instruction execution */
		
		while (i < Cycles_M68K)
		{
			main68k_exec(i);
			SH2_Exec(&M_SH2, j);
			SH2_Exec(&S_SH2, k);
			PWM_Update_Timer(l);
			i += p_i;
			j += p_j;
			k += p_k;
			l += p_l;
			if (acc && s < Cycles_S68K)
			{
				sub68k_exec(s);
				s += p_s;
			}
		}

		main68k_exec(Cycles_M68K);
		SH2_Exec(&M_SH2, Cycles_MSH2);
		SH2_Exec(&S_SH2, Cycles_SSH2);
		PWM_Update_Timer(PWM_Cycles);
		sub68k_exec(Cycles_S68K);
		if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
		else z80_Set_Odo(&M_Z80, Cycles_Z80);
		Update_SegaCD_Timer();
	}

	if(!disableSound)
	{
		PSG_Special_Update();
		YM2612_Special_Update();
		int *cdbuf[2] = { ExtLeftBuffer(), ExtRightBuffer() };
		Update_CD_Audio(cdbuf, Seg_Length);
	}
	YM_Audio_Frame(FMLeftBuffer(), FMRightBuffer(), Seg_Length, !disableSound);	// gens64: the YM2612 heard (ym_audio.h)
	PSG_Audio_Frame(LeftAudioBuffer(), RightAudioBuffer(), Seg_Length, !disableSound);	// gens64: the PSG heard (psg_audio.h)
	CD32X_Audio_Frame(ExtLeftBuffer(), ExtRightBuffer(), Seg_Length, !disableSound);	// gens64: PCM, PWM (cd32x_audio.h)
	if(!disableSound && !disableSound2)
	{
		Sound_Filter_Frame();	// gens64 (27.12): Sound > Console Filter
		Core_Sound_Frame_Done();	// gens64: WAV and AVI dumps (interface)
		if (GYM_Dumping) Core_GYM_Write((unsigned char) 0, (unsigned char) 0, (unsigned char) 0);
	}

	if (!fast)
		Core_Ram_Search_Update();

	return 1;
}

int Do_CD32X_Frame(bool fast)
{
	return cd32x_frame(fast, false);
}

int Do_CD32X_Frame_Accurate(bool fast)
{
	return cd32x_frame(fast, true);
}

DO_FRAME_HEADER(Do_CD32X_Frame, Do_CD32X_Frame_No_VDP)
{
	return Do_CD32X_Frame(false);
}

DO_FRAME_HEADER(Do_CD32X_Frame_No_VDP, Do_CD32X_Frame_No_VDP)
{
	return Do_CD32X_Frame(true);
}

DO_FRAME_HEADER(Do_CD32X_Frame_Accurate, Do_CD32X_Frame_No_VDP_Accurate)
{
	return Do_CD32X_Frame_Accurate(false);
}

DO_FRAME_HEADER(Do_CD32X_Frame_No_VDP_Accurate, Do_CD32X_Frame_No_VDP_Accurate)
{
	return Do_CD32X_Frame_Accurate(true);
}

/*************************************/
/*              SEGA CD              */
/*************************************/


// gens64 (24.12): the Sega CD's frame: the perfect synchro (the main and the sub 68000 in small steps,
// Do_SegaCD_Frame_Cycle_Accurate) unless gens.cfg turns it off (no menu item since 24.12), always in
// netplay (SegaCD_Force_Accurate: every player the same, whatever his gens.cfg); with the 32X too
int SegaCD_Force_Accurate = 0;

static void select_frame_now(void)
{
	bool acc = SegaCD_Accurate || SegaCD_Force_Accurate;
	typedef int (*frame_fn)(void);
	if (CD32X_Mode || _32X_Started)	// the 32X with the Sega CD, from the disc or the cartridge
	{
		Update_Frame = acc ? (frame_fn) Do_CD32X_Frame_Accurate : (frame_fn) Do_CD32X_Frame;
		Update_Frame_Fast = acc ? (frame_fn) Do_CD32X_Frame_No_VDP_Accurate : (frame_fn) Do_CD32X_Frame_No_VDP;
	}
	else
	{
		Update_Frame = acc ? (frame_fn) Do_SegaCD_Frame_Cycle_Accurate : (frame_fn) Do_SegaCD_Frame;
		Update_Frame_Fast = acc ? (frame_fn) Do_SegaCD_Frame_No_VDP_Cycle_Accurate : (frame_fn) Do_SegaCD_Frame_No_VDP;
	}
}

void SegaCD_Select_Frame(void)
{
	if (SegaCD_Started)
		select_frame_now();
}

int Init_SegaCD(char *iso_name)
{
	char Str_Err[256], *Bios_To_Use;

	Core_Set_Title(GENS_NAME " - Sega CD : initializing, please wait ...");
	Set_CD_Image_Name(iso_name ? Rom_Name : NULL);	// gens64: Load_Rom_SegaCD named it after the image (logical name)

	if (Reset_CD((char *) CD_Data, iso_name))
	{
		Core_Set_Title(GENS_NAME " - Idle");
		return 0;
	}

	switch(Country)
	{
		default:
		case -1:
			Bios_To_Use = Detect_Country_SegaCD();
			break;

		case 0:
			Game_Mode = 0;
			CPU_Mode = 0;
			Bios_To_Use = JA_CD_Bios;
			break;

		case 1:
			Game_Mode = 1;
			CPU_Mode = 0;
			Bios_To_Use = US_CD_Bios;
			break;

		case 2:
			Game_Mode = 1;
			CPU_Mode = 1;
			Bios_To_Use = EU_CD_Bios;
			break;

		case 3:
			Game_Mode = 0;
			CPU_Mode = 1;
			Bios_To_Use = JA_CD_Bios;
			break;
	}

	if (Load_Bios(NULL, Bios_To_Use) == NULL)
	{
		Core_Message("Warning", "Your BIOS files aren't correctly configured, do it with 'Option -> Directories/Files...' menu.");
		Core_Set_Title(GENS_NAME " - Idle");
		return 0;
	}

	Misc_Genesis_Init();

	Update_CD_Rom_Name((char *) &CD_Data[32]);

	if ((CPU_Mode == 1) || (Game_Mode == 0))
		sprintf(Str_Err, GENS_NAME " - MegaCD : %s", CD_Title);
	else
		sprintf(Str_Err, GENS_NAME " - SegaCD : %s", CD_Title);

	// Modif N. - remove double-spaces from title bar
	for(int i = 0 ; i < (int)strlen(Str_Err)-1 ; i++)
		if(Str_Err[i] == Str_Err[i+1] && Str_Err[i] == ' ')
			memmove(Str_Err+i, Str_Err+i+1, strlen(Str_Err+i+1)+1), i--;	// gens64: the strings overlap (strcpy: undefined)

	Core_Set_Title(Str_Err);

	Flag_Clr_Scr = 1;
	Debug = Paused = Frame_Number = 0;
	SRAM_Start = SRAM_End = SRAM_ON = SRAM_Write = 0;
	BRAM_Ex_State &= 0x100;
	Controller_1_COM = Controller_2_COM = 0;
	
	if (CPU_Mode)
	{
		CPL_Z80 = Round_Double((((double) CLOCK_PAL / 15.0) / 50.0) / 312.0);
		CPL_M68K = Round_Double((((double) CLOCK_PAL / 7.0) / 50.0) / 312.0);
		CPL_MSH2 = Round_Double(((((((double) CLOCK_PAL / 7.0) * 3.0) / 50.0) / 312.0) * (double) MSH2_Speed) / 100.0);
		CPL_SSH2 = Round_Double(((((((double) CLOCK_PAL / 7.0) * 3.0) / 50.0) / 312.0) * (double) SSH2_Speed) / 100.0);

		VDP_Num_Lines = 312;
		VDP_Status |= 0x0001;

		CD_Access_Timer = 2080;
		Timer_Step = 136752;
	}
	else
	{
		CPL_Z80 = Round_Double((((double) CLOCK_NTSC / 15.0) / 60.0) / 262.0);
		CPL_M68K = Round_Double((((double) CLOCK_NTSC / 7.0) / 60.0) / 262.0);
		CPL_MSH2 = Round_Double(((((((double) CLOCK_NTSC / 7.0) * 3.0) / 60.0) / 262.0) * (double) MSH2_Speed) / 100.0);
		CPL_SSH2 = Round_Double(((((((double) CLOCK_NTSC / 7.0) * 3.0) / 60.0) / 262.0) * (double) SSH2_Speed) / 100.0);

		VDP_Num_Lines = 262;
		VDP_Status &= 0xFFFE;

		CD_Access_Timer = 2096;
		Timer_Step = 135708;
	}

	VDP_Num_Vis_Lines = 224;
	Gen_Version = 0x20 + 0x0;	 	// Version de la megadrive (0x0 - 0xF)

	Rom_Data[0x72] = 0xFF;
	Rom_Data[0x73] = 0xFF;
	Byte_Swap(Rom_Data, Rom_Size);

	M68K_Init(); // Modif N. -- added for symmetry, maybe it helps something
	YX5200_Close();
	Flash_CFI_Init(0);
	SVP_Close();
	SF_Close();
	Mapper_Init(2);	// gens64: mapper for ROMs over 6 MB (needs the byteswapped ROM)
	Gens64_M68K_Settings(0);
	M68K_Reset(2,1);
	S68K_Init(); // Modif N. -- added, needed to fully reset the sub68k
	S68K_Reset();
	Z80_Reset();
	Reset_VDP();
	FakeVDPScreen = true;
	Init_RS_GFX();
	LC89510_Reset();

	if (CPU_Mode)
	{
		YM2612_Init(CLOCK_PAL / 7, Sound_Rate, YM2612_Improv);
		PSG_Init(CLOCK_PAL / 15, Sound_Rate);
	}
	else
	{
		YM2612_Init(CLOCK_NTSC / 7, Sound_Rate, YM2612_Improv);
		PSG_Init(CLOCK_NTSC / 15, Sound_Rate);
	}

	Init_PCM(Sound_Rate);

	if (Sound_Enable) Core_Sound_Restart();

	Load_BRAM();				// Initialise BRAM
	Load_Patch_File();			// Only used to reset Patch structure
	Core_Menu_Changed();

	Core_Frame_Timer_Reset();

	select_frame_now();	// gens64: the perfect synchro or not (24.12)

	// Modif N. -- added: (copied from Reset_SegaCD())
	Reset_PCM();
	YM2612_Reset();
	File_Add_Delay = 0;
	CD_Audio_Buffer_Read_Pos = 0;
	CD_Audio_Buffer_Write_Pos = 2000;
	CD_Timer_Counter = 0;

	track_number = 0; // Modif N. -- added, was never initialized before

	SegaCD_Started = 1; // used inside reset_address_info
	_32X_Started = 0;
	Core_Ram_Search_Reset();
	Core_Lua_Restart_All();

	return 1;
}


int Reload_SegaCD(char *iso_name)
{
	char Str_Err[256];

	Save_BRAM();

	Core_Set_Title(GENS_NAME " - Sega CD : re-initializing, please wait ...");

	Reset_CD((char *) CD_Data, iso_name);
	Update_CD_Rom_Name((char *) &CD_Data[32]);

	if ((CPU_Mode == 1) || (Game_Mode == 0)) sprintf(Str_Err, GENS_NAME " - MegaCD : %s", CD_Title);
	else sprintf(Str_Err, GENS_NAME " - SegaCD : %s", CD_Title);

	Core_Set_Title(Str_Err);

	Load_BRAM();

	return 1;
}


// gens64: Sega CD + 32X (24.12, docs/cd-modes.md): a disc with "SEGA 32X" at 0x100 of its header
// (Night Trap 32X...) on a Sega CD with the 32X and no cartridge. The Sega CD runs as in Init_SegaCD;
// the 32X as in Init_32X without a cartridge: the SH2s read 4000 bit 8 = 1 (no cartridge, Mem_SH2_asm.c)
// and their BIOS boots from what the disc's program gives them; the main 68000's map: CD32X_Map
// (Mem_M68k_asm.c). The frame: Do_CD32X_Frame (Do_32X_Frame with the sub 68000, the CD drive and PCM).
int CD32X_Force = -1;	// the next Sega CD opened: -1 by the disc's header, 0 without the 32X, 1 with it
int CD32X_Force_Ram = 0;	// ... with the 32X RAM cartridge (25.12)

static int cd32x_load_bios(void)
{
	FILE *f;
	if (!(f = fopen(_32X_Genesis_Bios, "rb")))
	{
		Core_Message("Error", "Your 32X bios files aren't correctly configured :\nGenesis 32X bios not found.\nGo to menu 'Option -> Bios/Misc Files' to set up them");
		return 0;
	}
	fread(&_32X_Genesis_Rom[0], 1, 256, f);
	Byte_Swap(&_32X_Genesis_Rom[0], 256);
	fclose(f);
	if (!(f = fopen(_32X_Master_Bios, "rb")))
	{
		Core_Message("Error", "Your 32X bios files aren't correctly configured :\nMaster SH2 bios not found.\nGo to menu 'Option -> Bios/Misc Files' to set up them");
		return 0;
	}
	fread(&_32X_MSH2_Rom[0], 1, 2 * 1024, f);
	fclose(f);
	if (!(f = fopen(_32X_Slave_Bios, "rb")))
	{
		Core_Message("Error", "Your 32X bios files aren't correctly configured :\nSlave SH2 bios not found.\nGo to menu 'Option -> Bios/Misc Files' to set up them");
		return 0;
	}
	fread(&_32X_SSH2_Rom[0], 1, 1 * 1024, f);
	fclose(f);
	return 1;
}

// the 32X's state at power on (Init_32X), without the cartridge's
static void cd32x_hw_init(void)
{
	memset(_32X_Rom, 0, 4 * 1024 * 1024);	// no cartridge (the SH2s' 02000000), or the RAM cartridge empty
	memset(CD32X_Cart68k, 0, sizeof(CD32X_Cart68k));
	for (int contextNum = 0; contextNum < 2; contextNum++)
	{
		SH2_CONTEXT* context = (contextNum == 0) ? &M_SH2 : &S_SH2;
		memset(&context->IO_Reg, 0, sizeof(context->IO_Reg));
		memset(&context->DVCR, 0, sizeof(context->BCR1) + ((char*)&context->BCR1 - (char*)&context->DVCR));
		context->BCR1 = 0x03F0 | (contextNum ? 0x8000 : 0);
		static const unsigned char wdt[8] = {16 - 1, 16 - 6, 16 - 7, 16 - 8, 16 - 9, 16 - 10, 16 - 12, 16 - 13};
		static const unsigned char frt[4] = {8 - 3, 8 - 5, 8 - 7, 0};
		memcpy(context->WDT_Tab, wdt, 8);
		memcpy(context->FRT_Tab, frt, 4);
	}
	memset(_32X_Ram, 0, sizeof(_32X_Ram));
	memset(_MSH2_Reg, 0, sizeof(_MSH2_Reg));
	memset(_SSH2_Reg, 0, sizeof(_SSH2_Reg));
	memset(_SH2_VDP_Reg, 0, sizeof(_SH2_VDP_Reg));
	memset(_32X_VDP_CRam, 0, sizeof(_32X_VDP_CRam));
	memset(_32X_Comm, 0, sizeof(_32X_Comm));
	Cycles_MSH2 = 0;
	Cycles_SSH2 = 0;
	volatile unsigned int *pwmEnable = &PWM_Enable;	// (Init_32X: the store kept)
	unsigned int pwmEnabled = *pwmEnable;
	memset(&PWM_FIFO_R, 0, sizeof(PWM_Out_R_Tmp) + ((char*)&PWM_Out_R_Tmp - (char*)&PWM_FIFO_R));
	*pwmEnable = pwmEnabled;
}

// the 32X at a reset (Reset_32X without the cartridge's parts; the 68000 is reset by Reset_SegaCD)
static void cd32x_reset(void)
{
	_32X_ADEN = _32X_RES = _32X_FM = _32X_RV = 0;
	MSH2_Reset();
	SSH2_Reset();
	_32X_VDP_Reset();
	CD32X_Map();
	PWM_Init();
	if (CPU_Mode)
		_32X_VDP.Mode &= ~0x8000;
	else
		_32X_VDP.Mode |= 0x8000;
	_32X_VDP.State |= 0x2000;
}

// after Init_SegaCD: the 32X too (1), none (0: the Sega CD alone), failed (-1)
static int cd32x_attach(void)
{
	int want = CD32X_Force;
	CD32X_RamCart = CD32X_Force_Ram && want > 0;
	CD32X_Force = -1;
	CD32X_Force_Ram = 0;
	if (want < 0)
		want = !memcmp(CD_Data, "SEGA 32X", 8);	// (CD_Data: the disc from 0x100)
	if (!want)
		return 0;
	if (!cd32x_load_bios())
		return -1;
	cd32x_hw_init();
	CD32X_Mode = 1;
	cd32x_reset();
	Cycles_MSH2 = Cycles_SSH2 = 0;
	_32X_Started = 1;
	select_frame_now();
	char title[300];
	snprintf(title, sizeof(title), GENS_NAME " - Sega CD 32X%s : %s", CD32X_RamCart ? " + RAM cart" : "", CD_Title);
	Core_Set_Title(title);
	Core_Menu_Changed();
	return 1;
}

int Init_SegaCD_Or_CD32X(char *iso_name)
{
	if (!Init_SegaCD(iso_name))
		return 0;
	if (cd32x_attach() < 0)
	{
		SegaCD_Started = 0;
		return 0;
	}
	return 1;
}

void Reset_SegaCD()
{
	char *Bios_To_Use;

	if (SegaCD_Mode1)
	{
		Reset_Mode1();	// gens64: a cartridge with the Sega CD
		return;
	}

	if (CPU_Mode) Bios_To_Use = EU_CD_Bios;
	else if (Game_Mode) Bios_To_Use = US_CD_Bios;
	else Bios_To_Use = JA_CD_Bios;
							
	Core_Chdir(Gens_Path);

	if (Detect_Format(Bios_To_Use) == -1)
	{
		Core_Message("Warning", "Some bios files are missing !\nConfigure them in the option menu.\n");
		return;
	}

	Controller_1_COM = Controller_2_COM = 0;
	SRAM_ON = 0;
	SRAM_Write = 0;
	//Paused = 0; //Modif-Upthorn: Commented out the auto-unpause. It can sometimes be useful to input on the first frame.
	BRAM_Ex_State &= 0x100;

	//if (!stricmp("ZIP", &Bios_To_Use[strlen(Bios_To_Use) - 3]))
	//{
	//	Game = Load_Rom_Zipped(HWnd, Bios_To_Use, 0);
	//}
	//else
	{
		Game = Load_Rom(NULL, Bios_To_Use, 0);
	}

	Update_CD_Rom_Name((char *) &CD_Data[32]);

	Rom_Data[0x72] = 0xFF;
	Rom_Data[0x73] = 0xFF;

	Byte_Swap(Rom_Data, Rom_Size);

	M68K_Reset(2,1);
	S68K_Reset();
	Z80_Reset();
	LC89510_Reset();
	Reset_VDP();
	FakeVDPScreen = true;
	Init_RS_GFX();
	Reset_PCM();
	YM2612_Reset();
	File_Add_Delay = 0;
	CD_Audio_Buffer_Read_Pos = 0;
	CD_Audio_Buffer_Write_Pos = 2000;
	CD_Timer_Counter = 0;


	if (CPU_Mode) VDP_Status |= 1;
	else VDP_Status &= ~1;

	if (CD32X_Mode)
		cd32x_reset();	// gens64: the 32X beside it
}

// gens64: Sega CD mode 1 (24.12, docs/cd-modes.md): the cartridge open (Init_Genesis) and the Sega CD
// beside it, at 400000-7FFFFF (Mode1_Map, Mem_M68k_asm.c). The Sega CD runs as in Init_SegaCD (sub
// 68000, CD drive, PCM; Do_SegaCD_Frame); the BIOS of the region (only its main CPU part is seen at
// 400000, the program on the cartridge loads the sub CPU's) is kept in Mode1_Bios.
static void mode1_cd_reset(void)
{
	S68K_Reset();
	LC89510_Reset();
	Init_RS_GFX();
	Reset_PCM();
	File_Add_Delay = 0;
	CD_Audio_Buffer_Read_Pos = 0;
	CD_Audio_Buffer_Write_Pos = 2000;
	CD_Timer_Counter = 0;
	track_number = 0;
}

int Mode1_Attach_CD(char *iso_name)
{
	char *bios = CPU_Mode ? EU_CD_Bios : Game_Mode ? US_CD_Bios : JA_CD_Bios;
	FILE *f = fopen(bios, "rb");
	size_t n = 0;
	if (f)
	{
		n = fread(Mode1_Bios, 1, sizeof(Mode1_Bios), f);
		fclose(f);
	}
	if (n != sizeof(Mode1_Bios))
	{
		Core_Message("Warning", "Your BIOS files aren't correctly configured, do it with 'Option -> Directories/Files...' menu.");
		return 0;
	}
	Mode1_Bios[0x72] = 0xFF;
	Mode1_Bios[0x73] = 0xFF;
	Byte_Swap(Mode1_Bios, sizeof(Mode1_Bios));
	if (Reset_CD((char *) CD_Data, iso_name))
		return 0;
	if (CPU_Mode)
	{
		CD_Access_Timer = 2080;
		Timer_Step = 136752;
	}
	else
	{
		CD_Access_Timer = 2096;
		Timer_Step = 135708;
	}
	BRAM_Ex_State &= 0x100;
	SegaCD_Mode1 = 1;
	Gen_Version &= ~0x20;	// the version register's bit 5: 0 = an expansion unit (the Sega CD) is attached (Pier Solar checks it)
	S68K_Init();
	Init_PCM(Sound_Rate);
	mode1_cd_reset();
	M68K_Reset(_32X_Started ? 1 : 0, 1);	// the tables with the Sega CD (Mode1_Map; with the 32X: 24.12)
	Load_BRAM();
	Genesis_Started = 0;	// the system is a Sega CD (frames, states, menus) with a cartridge (and the 32X: _32X_Started kept)
	SegaCD_Started = 1;
	select_frame_now();	// gens64: the perfect synchro or not (24.12)
	char title[512];
	snprintf(title, sizeof(title), GENS_NAME " - %s + Sega CD", Rom_Name);
	Core_Set_Title(title);
	Core_Menu_Changed();
	Core_Ram_Search_Reset();
	return 1;
}

// the hard reset: the cartridge as Reset_Genesis, the Sega CD as Reset_SegaCD
void Reset_Mode1(void)
{
	if (_32X_Started)
		Reset_32X();	// gens64 (24.12): a 32X cartridge with the Sega CD
	else
		Reset_Genesis();
	mode1_cd_reset();
}

int Do_SegaCD_Frame(bool fast)
{
	struct Scope { Scope(){Inside_Frame=1;} ~Scope(){Inside_Frame=0;}} scope;	

	int *buf[2];
	int HInt_Counter;
 
	if ((CPU_Mode) && (VDP_Reg.Set2 & 0x8))	VDP_Num_Vis_Lines = 240;
	else VDP_Num_Vis_Lines = 224;

	CPL_S68K = 795;

	if(!disableSound)
	{
		YM_Buf[0] = FMLeftBuffer(); PSG_Buf[0] = LeftAudioBuffer();
		YM_Buf[1] = FMRightBuffer(); PSG_Buf[1] = RightAudioBuffer();
	}
	YM_Len = PSG_Len = 0;

	Cycles_S68K = Cycles_M68K = Cycles_Z80 = 0;
	Last_BUS_REQ_Cnt = -1000;
	main68k_tripOdometer();
	sub68k_tripOdometer();
	z80_Clear_Odo(&M_Z80);

	Patch_Codes();

	VRam_Flag = 1;

	VDP_Status &= 0xFFF7;
	if (VDP_Reg.Set4 & 0x2) VDP_Status ^= 0x0010;
	VDP_Reg_Set2_Current = VDP_Reg.Set2;
	VDP_Reg_Set4_Current = VDP_Reg.Set4;

	HInt_Counter = VDP_Reg.H_Int;		// Hint_Counter = step d'interruption H

	if (fast)
		FakeVDPScreen = true;

	for(VDP_Current_Line = 0; VDP_Current_Line < VDP_Num_Vis_Lines; VDP_Current_Line++)
	{
		if(!disableSound)
		{
			buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			if (PCM_Enable) Update_PCM(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM_Len += Sound_Extrapol[VDP_Current_Line][1];
			PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
		}
		Update_CDC_TRansfert();

		Fix_Controllers();
		Cycles_M68K += CPL_M68K;
		Cycles_Z80 += CPL_Z80;
		if (S68K_State == 1) Cycles_S68K += CPL_S68K;
		if (DMAT_Length) main68k_addCycles(Update_DMA());
		VDP_Status |= 0x0004;			// HBlank = 1
		main68k_exec(Cycles_M68K - 404);
		VDP_Status &= 0xFFFB;			// HBlank = 0

		if (--HInt_Counter < 0)
		{
			HInt_Counter = VDP_Reg.H_Int;
			VDP_Int |= 0x4;
			Update_IRQ_Line();
		}

		if (!fast)
			Render_Line();

		main68k_exec(Cycles_M68K);
		sub68k_exec(Cycles_S68K);
		if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
		else z80_Set_Odo(&M_Z80, Cycles_Z80);

		Update_SegaCD_Timer();
	}

	if (!fast)
	{
		FakeVDPScreen = false;
		Render_MD_Screen();
	}

	if(!disableSound)
	{
		buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
		buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
		if (PCM_Enable) Update_PCM(buf, Sound_Extrapol[VDP_Current_Line][1]);
		YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
		YM_Len += Sound_Extrapol[VDP_Current_Line][1];
		PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
	}
	Update_CDC_TRansfert();

	Fix_Controllers();
	Cycles_M68K += CPL_M68K;
	Cycles_Z80 += CPL_Z80;
	if (S68K_State == 1) Cycles_S68K += CPL_S68K;
	if (DMAT_Length) main68k_addCycles(Update_DMA());
	if (--HInt_Counter < 0)
	{
		VDP_Int |= 0x4;
		Update_IRQ_Line();
	}

	VDP_Status |= 0x000C;				// VBlank = 1 et HBlank = 1 (retour de balayage vertical en cours)
	main68k_exec(Cycles_M68K - 360);
	sub68k_exec(Cycles_S68K - 586);
	if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80 - 168);
	else z80_Set_Odo(&M_Z80, Cycles_Z80 - 168);

	VDP_Status &= 0xFFFB;				// HBlank = 0
	VDP_Status |= 0x0080;				// V Int happened
	VDP_Int |= 0x8;
	Update_IRQ_Line();
	z80_Interrupt(&M_Z80, 0xFF);

	main68k_exec(Cycles_M68K);
	sub68k_exec(Cycles_S68K);
	if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
	else z80_Set_Odo(&M_Z80, Cycles_Z80);

	Update_SegaCD_Timer();

	for(VDP_Current_Line++; VDP_Current_Line < VDP_Num_Lines; VDP_Current_Line++)
	{
		if(!disableSound)
		{
			buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			if (PCM_Enable) Update_PCM(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM_Len += Sound_Extrapol[VDP_Current_Line][1];
			PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
		}
		Update_CDC_TRansfert();

		Fix_Controllers();
		Cycles_M68K += CPL_M68K;
		Cycles_Z80 += CPL_Z80;
		if (S68K_State == 1) Cycles_S68K += CPL_S68K;
		if (DMAT_Length) main68k_addCycles(Update_DMA());
		VDP_Status |= 0x0004;					// HBlank = 1
		main68k_exec(Cycles_M68K - 404);
		VDP_Status &= 0xFFFB;					// HBlank = 0

		main68k_exec(Cycles_M68K);
		sub68k_exec(Cycles_S68K);
		if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
		else z80_Set_Odo(&M_Z80, Cycles_Z80);

		Update_SegaCD_Timer();
	}

	if(!disableSound)
	{
		buf[0] = ExtLeftBuffer();
		buf[1] = ExtRightBuffer();

		PSG_Special_Update();
		YM2612_Special_Update();
		Update_CD_Audio(buf, Seg_Length);
	}
	YM_Audio_Frame(FMLeftBuffer(), FMRightBuffer(), Seg_Length, !disableSound);	// gens64: the YM2612 heard (ym_audio.h)
	PSG_Audio_Frame(LeftAudioBuffer(), RightAudioBuffer(), Seg_Length, !disableSound);	// gens64: the PSG heard (psg_audio.h)
	CD32X_Audio_Frame(ExtLeftBuffer(), ExtRightBuffer(), Seg_Length, !disableSound);	// gens64: PCM, PWM (cd32x_audio.h)
	if(!disableSound && !disableSound2)
	{
		Sound_Filter_Frame();	// gens64 (27.12): Sound > Console Filter
		Core_Sound_Frame_Done();	// gens64: WAV and AVI dumps (interface)
		if (GYM_Dumping) Core_GYM_Write((unsigned char) 0, (unsigned char) 0, (unsigned char) 0);
	}

	if (!fast)
		Core_Ram_Search_Update();

	return(1);
}

DO_FRAME_HEADER(Do_SegaCD_Frame, Do_SegaCD_Frame_No_VDP)
{
	return Do_SegaCD_Frame(false);
}

DO_FRAME_HEADER(Do_SegaCD_Frame_No_VDP, Do_SegaCD_Frame_No_VDP)
{
	return Do_SegaCD_Frame(true);
}

int Do_SegaCD_Frame_Cycle_Accurate(bool fast)
{
	struct Scope { Scope(){Inside_Frame=1;} ~Scope(){Inside_Frame=0;}} scope;	

	int *buf[2], i, j;
	int HInt_Counter;
 
	if ((CPU_Mode) && (VDP_Reg.Set2 & 0x8))	VDP_Num_Vis_Lines = 240;
	else VDP_Num_Vis_Lines = 224;

	CPL_S68K = 795;

	if(!disableSound)
	{
		YM_Buf[0] = FMLeftBuffer(); PSG_Buf[0] = LeftAudioBuffer();
		YM_Buf[1] = FMRightBuffer(); PSG_Buf[1] = RightAudioBuffer();
	}
	YM_Len = PSG_Len = 0;

	Cycles_S68K = Cycles_M68K = Cycles_Z80 = 0;
	Last_BUS_REQ_Cnt = -1000;
	main68k_tripOdometer();
	sub68k_tripOdometer();
	z80_Clear_Odo(&M_Z80);

	Patch_Codes();

	VRam_Flag = 1;

	VDP_Status &= 0xFFF7;
	if (VDP_Reg.Set4 & 0x2) VDP_Status ^= 0x0010;
	VDP_Reg_Set2_Current = VDP_Reg.Set2;
	VDP_Reg_Set4_Current = VDP_Reg.Set4;

	HInt_Counter = VDP_Reg.H_Int;		// Hint_Counter = step d'interruption H

	if (fast)
		FakeVDPScreen = true;

	for(VDP_Current_Line = 0; VDP_Current_Line < VDP_Num_Vis_Lines; VDP_Current_Line++)
	{
		if(!disableSound)
		{
			buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			if (PCM_Enable) Update_PCM(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM_Len += Sound_Extrapol[VDP_Current_Line][1];
			PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
		}
		Update_CDC_TRansfert();

		i = Cycles_M68K + 24;
		j = Cycles_S68K + 39;

		Fix_Controllers();
		Cycles_M68K += CPL_M68K;
		Cycles_Z80 += CPL_Z80;
		if (S68K_State == 1) Cycles_S68K += CPL_S68K;
		if (DMAT_Length) main68k_addCycles(Update_DMA());
		VDP_Status |= 0x0004;			// HBlank = 1

		/* instruction by instruction execution */
		
		while (i < (Cycles_M68K - 404))
		{
			main68k_exec(i);
			i += 24;

			if (j < (Cycles_S68K - 658))
			{
				sub68k_exec(j);
				j += 39;
			}
		}

		main68k_exec(Cycles_M68K - 404);
		sub68k_exec(Cycles_S68K - 658);

		/* end instruction by instruction execution */

		VDP_Status &= 0xFFFB;			// HBlank = 0

		if (--HInt_Counter < 0)
		{
			HInt_Counter = VDP_Reg.H_Int;
			VDP_Int |= 0x4;
			Update_IRQ_Line();
		}

		if (!fast)
			Render_Line();

		/* instruction by instruction execution */
		
		while (i < Cycles_M68K)
		{
			main68k_exec(i);
			i += 24;

			if (j < Cycles_S68K)
			{
				sub68k_exec(j);
				j += 39;
			}
		}

		main68k_exec(Cycles_M68K);
		sub68k_exec(Cycles_S68K);

		/* end instruction by instruction execution */

		if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
		else z80_Set_Odo(&M_Z80, Cycles_Z80);

		Update_SegaCD_Timer();
	}

	if (!fast)
	{
		FakeVDPScreen = false;
		Render_MD_Screen();
	}

	if(!disableSound)
	{
		buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
		buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
		if (PCM_Enable) Update_PCM(buf, Sound_Extrapol[VDP_Current_Line][1]);
		YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
		YM_Len += Sound_Extrapol[VDP_Current_Line][1];
		PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
	}
	Update_CDC_TRansfert();

	i = Cycles_M68K + 24;
	j = Cycles_S68K + 39;

	Fix_Controllers();
	Cycles_M68K += CPL_M68K;
	Cycles_Z80 += CPL_Z80;
	if (S68K_State == 1) Cycles_S68K += CPL_S68K;
	if (DMAT_Length) main68k_addCycles(Update_DMA());
	if (--HInt_Counter < 0)
	{
		VDP_Int |= 0x4;
		Update_IRQ_Line();
	}

	VDP_Status |= 0x000C;				// VBlank = 1 et HBlank = 1 (retour de balayage vertical en cours)

	/* instruction by instruction execution */

	while (i < (Cycles_M68K - 360))
	{
		main68k_exec(i);
		i += 24;

		if (j < (Cycles_S68K - 586))
		{
			sub68k_exec(j);
			j += 39;
		}
	}

	main68k_exec(Cycles_M68K - 360);
	sub68k_exec(Cycles_S68K - 586);

	/* end instruction by instruction execution */

	if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80 - 168);
	else z80_Set_Odo(&M_Z80, Cycles_Z80 - 168);

	VDP_Status &= 0xFFFB;				// HBlank = 0
	VDP_Status |= 0x0080;				// V Int happened
	VDP_Int |= 0x8;
	Update_IRQ_Line();
	z80_Interrupt(&M_Z80, 0xFF);

	/* instruction by instruction execution */
		
	while (i < Cycles_M68K)
	{
		main68k_exec(i);
		i += 24;

		if (j < Cycles_S68K)
		{
			sub68k_exec(j);
			j += 39;
		}
	}

	main68k_exec(Cycles_M68K);
	sub68k_exec(Cycles_S68K);

	/* end instruction by instruction execution */

	if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
	else z80_Set_Odo(&M_Z80, Cycles_Z80);

	Update_SegaCD_Timer();

	for(VDP_Current_Line++; VDP_Current_Line < VDP_Num_Lines; VDP_Current_Line++)
	{
		if(!disableSound)
		{
			buf[0] = LeftAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			buf[1] = RightAudioBuffer() + Sound_Extrapol[VDP_Current_Line][0];
			if (PCM_Enable) Update_PCM(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM2612_DacAndTimers_Update(buf, Sound_Extrapol[VDP_Current_Line][1]);
			YM_Len += Sound_Extrapol[VDP_Current_Line][1];
			PSG_Len += Sound_Extrapol[VDP_Current_Line][1];
		}
		Update_CDC_TRansfert();

		i = Cycles_M68K + 24;
		j = Cycles_S68K + 39;

		Fix_Controllers();
		Cycles_M68K += CPL_M68K;
		Cycles_Z80 += CPL_Z80;
		if (S68K_State == 1) Cycles_S68K += CPL_S68K;
		if (DMAT_Length) main68k_addCycles(Update_DMA());
		VDP_Status |= 0x0004;					// HBlank = 1

		/* instruction by instruction execution */
		
		while (i < (Cycles_M68K - 404))
		{
			main68k_exec(i);
			i += 24;

			if (j < (Cycles_S68K - 658))
			{
				sub68k_exec(j);
				j += 39;
			}
		}

		main68k_exec(Cycles_M68K - 404);
		sub68k_exec(Cycles_S68K - 658);

		/* end instruction by instruction execution */

		VDP_Status &= 0xFFFB;					// HBlank = 0

		/* instruction by instruction execution */
		
		while (i < Cycles_M68K)
		{
			main68k_exec(i);
			i += 24;					// Chuck Rock intro need faster timing ... strange.

			if (j < Cycles_S68K)
			{
				sub68k_exec(j);
				j += 39;
			}
		}

		main68k_exec(Cycles_M68K);
		sub68k_exec(Cycles_S68K);

		/* end instruction by instruction execution */

		if (Z80_State == 3) z80_Exec(&M_Z80, Cycles_Z80);
		else z80_Set_Odo(&M_Z80, Cycles_Z80);

		Update_SegaCD_Timer();
	}

	if(!disableSound)
	{
		buf[0] = ExtLeftBuffer();
		buf[1] = ExtRightBuffer();

		PSG_Special_Update();
		YM2612_Special_Update();
		Update_CD_Audio(buf, Seg_Length);
	}
	YM_Audio_Frame(FMLeftBuffer(), FMRightBuffer(), Seg_Length, !disableSound);	// gens64: the YM2612 heard (ym_audio.h)
	PSG_Audio_Frame(LeftAudioBuffer(), RightAudioBuffer(), Seg_Length, !disableSound);	// gens64: the PSG heard (psg_audio.h)
	CD32X_Audio_Frame(ExtLeftBuffer(), ExtRightBuffer(), Seg_Length, !disableSound);	// gens64: PCM, PWM (cd32x_audio.h)
	if(!disableSound && !disableSound2)
	{
		Sound_Filter_Frame();	// gens64 (27.12): Sound > Console Filter
		Core_Sound_Frame_Done();	// gens64: WAV and AVI dumps (interface)
		if (GYM_Dumping) Core_GYM_Write((unsigned char) 0, (unsigned char) 0, (unsigned char) 0);
	}

	if (!fast)
		Core_Ram_Search_Update();

	return 1;
}

DO_FRAME_HEADER(Do_SegaCD_Frame_Cycle_Accurate, Do_SegaCD_Frame_No_VDP_Cycle_Accurate)
{
	return Do_SegaCD_Frame_Cycle_Accurate(false);
}

DO_FRAME_HEADER(Do_SegaCD_Frame_No_VDP_Cycle_Accurate, Do_SegaCD_Frame_No_VDP_Cycle_Accurate)
{
	return Do_SegaCD_Frame_Cycle_Accurate(true);
}


// gens64: moved from G_main.cpp (the core calls it: movies, savestates)
double M68K_MHz(int pct)
{
	return (CPU_Mode ? (double) CLOCK_PAL : (double) CLOCK_NTSC) / 7.0 / 1000000.0 * pct / 100.0;
}

void Gens64_Set_M68K_Settings(int pct, int ram2mb, bool quiet)
{
	if (Net_Play)	// gens64: the same for all players (Play_Net_Game)
	{
		Core_Info_L("Not in netplay: the 68000 runs at 100% with 64 KB", "Not in netplay: the 68000 runs at 100% with 64 KB");
		return;
	}
	if (pct < M68K_SPEED_MIN) pct = M68K_SPEED_MIN;
	if (pct > M68K_SPEED_MAX) pct = M68K_SPEED_MAX;
	M68K_Speed_Setting = pct;
	Ram_2MB_Setting = ram2mb ? 1 : 0;
	Gens64_M68K_Settings_Changed();
	if (!quiet)
	{
		char message [256];
		sprintf(message, "68000: %d%% (%.2f MHz), RAM %s", pct, M68K_MHz(pct), Ram_2MB_Setting ? "2 MB" : "64 KB");
		Core_Info_L(message, message);
	}
	Core_Menu_Changed();
}
