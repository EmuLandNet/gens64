// gens64: one emulated frame, as the interface runs it (docs/core-split.md). Moved unchanged from
// G_ddraw.cpp: UpdateInput (the movie's input or the controllers), Update_Frame_Adjusted (video latency
// compensation), Update_Frame_Hook / Update_Frame_Fast_Hook (the frame with its hooks: hash log, Lua,
// RAM search), UpdateLagCount, Update_Emulation_One_Before_Minimal; IsVideoLatencyCompensationOn from
// G_main.cpp. Core_Emulate_Frame puts them together for a program without frame timing (gens-movietest).
// When to emulate, frame skip, sound output, AVI and showing the picture stay in the interface
// (G_ddraw.cpp: Update_Emulation and the others).
#include <stdio.h>
#include "gens.h"
#include "io.h"
#include "movie.h"
#include "save.h"
#include "hashlog.h"
#include "luascript.h"
#include "core_frame.h"
#include "core_host.h"
#include "core_state.h"
#include "ym_audio.h"	// Audio_Heard_Freeze
#include "cd32x_audio.h"	// PCM_Audio_Tick
#include "cd_sys.h"	// CD_Audio_Keep

extern "C" int disableSound, disableSound2, disableRamSearchUpdate;

#if ((!defined SONICMAPHACK) && (!defined SONICROUTEHACK))
#define Update_RAM_Cheats();
#else
#include "SonicHackSuite.h"
#endif

#ifdef SONICCAMHACK
#include "SonicHackSuite.h"
#elif defined RKABOXHACK
#include "RKABoxHack.h"
#elif (defined ECCOBOXHACK) || (defined ECCO1BOXHACK)
#include "EccoBoxHack.h"
#endif

int IsVideoLatencyCompensationOn()
{
	if(MainMovie.Status == MOVIE_PLAYING && !MainMovie.Recorded)
		return 0; // the option is for input responsiveness, it's useless when watching a movie

	if(disableVideoLatencyCompensationCount > 0)
		return 0;

	return VideoLatencyCompensation > 0;
}

int Update_Frame_Adjusted()
{
	if(disableVideoLatencyCompensationCount)
		disableVideoLatencyCompensationCount--;

	if(!IsVideoLatencyCompensationOn())
	{
		// normal update
		return Update_Frame();
	}
	else
	{
		// update, and render the result that's some number of frames in the (emulated) future
		// typically the video takes 2 frames to catch up with where the game really is,
		// so setting VideoLatencyCompensation to 2 can make the input more responsive
		//
		// in a way this should actually make the emulation more accurate, because
		// the delay from your computer hardware stacks with the delay from the emulated hardware,
		// so eliminating some of that delay should make it feel closer to the real system

		// gens64 (28.12): the sound comes from the real frame, as in RetroArch's run-ahead (Gens RR played the sound of
		// the frame ahead): the chips heard are not in the savestate (ym_audio.h), so they are frozen for the frames
		// ahead and the load after them; the picture is the frame ahead's
		int retval = Update_Frame_Fast();	// the real frame, heard, not drawn
		Core_Ram_Search_Update();
		disableRamSearchUpdate = true;
		Save_State_To_Buffer(State_Buffer);
		CD_Audio_Keep(1);	// the CD audio's ring and the PCM's tick: not in the state either
		double pcm_tick = PCM_Audio_Tick;
		disableSound2 = true;
		Audio_Heard_Freeze = 1;
		for(int i = 0; i < VideoLatencyCompensation-1; i++)
			Update_Frame_Fast();
		Update_Frame();	// drawn, not heard
		Load_State_From_Buffer(State_Buffer);
		CD_Audio_Keep(0);
		PCM_Audio_Tick = pcm_tick;
		Audio_Heard_Freeze = 0;
		disableSound2 = false;
		disableRamSearchUpdate = false;
		return retval;
	}
}

int Update_Frame_Hook()
{
	// note: we don't handle LUACALL_BEFOREEMULATION here
	// because it needs to run immediately before SetCurrentInputCondensed() might get called
	// in order for joypad.get() and joypad.set() to work as expected

	#ifdef SONICCAMHACK
	int retval = SonicCamHack();
	#else
		int retval = Update_Frame_Adjusted();

		#ifdef RKABOXHACK
			RKADrawBoxes();
			CamX = CheatRead<short>(0xFFB158);
			CamY = CheatRead<short>(0xFFB1D6);
		#elif (defined ECCOBOXHACK) || (defined ECCO1BOXHACK) 
			unsigned char curlev = CheatRead<unsigned char>(0xFFA7E0);
			static int PrevX = 0,PrevY = 0;
			int xpos,ypos;
//			switch (CheatRead<unsigned char>(0xFFA555))
//			{
//				case 0x20:
//				case 0x28:
//				case 0xAC:
					EccoDrawBoxes();
					xpos = CheatRead<int>(0xFFA8F0);
					ypos = CheatRead<int>(0xFFA8F4);
//					break;
//				case 0xF6:
//					EccoDraw3D();
//					xpos = ypos = CheatRead<int>(0xFFB13E);
//					break;
//				default:
//					xpos = PrevX + 1;
//					ypos = PrevY + 1;
//			}
//			if ((xpos == PrevX) && (ypos == PrevY) && CheatRead<int>(0xFFAA32)) Lag_Frame = 1;
//			else	PrevX = xpos,PrevY = ypos;
			CamX = CheatRead<short>(CAMXPOS);
			CamY = CheatRead<short>(CAMYPOS);
		#endif
	#endif

	Gens64_AfterFrame(1); // gens64

	Core_Lua_Event(LUACALL_AFTEREMULATION);

	Core_Lua_Event(LUACALL_AFTEREMULATIONGUI);

	Core_Video_Frame_Done(1);	// gens64: video recording (interface)

	return retval;
}

int Update_Frame_Fast_Hook()
{
	// note: we don't handle LUACALL_BEFOREEMULATION here
	// because it needs to run immediately before SetCurrentInputCondensed() might get called
	// in order for joypad.get() and joypad.set() to work as expected

	// gens64: in netplay the skipped frames are emulated with the VDP too (drawn into the frame
	// buffer, not shown): the sprite overflow and collision flags of the VDP status (bits 6, 5)
	// are only raised while drawing, so the players' emulators, which skip different frames,
	// gave games different VDP status reads and went apart.
	int retval = Net_Play ? Update_Frame() : Update_Frame_Fast();

	Gens64_AfterFrame(0); // gens64

	Core_Lua_Event(LUACALL_AFTEREMULATION);
	Core_Ram_Search_Update();
	Core_Video_Frame_Done(0);	// gens64: video recording (interface)
	return retval;
}

void UpdateInput()
{
	if(MainMovie.Status==MOVIE_PLAYING)
		MoviePlayingStuff();
	else
		Core_Read_Controllers();

	//// XXX - probably most people won't need to use this?
	////Modif N - playback one player while recording another player
	//if(MainMovie.Status==MOVIE_RECORDING)
	//{
	//	if(GetKeyState(VK_CAPITAL) != 0)
	//	{
	//		extern void MoviePlayPlayer2();
	//		MoviePlayPlayer2();
	//	}
	//	if(GetKeyState(VK_NUMLOCK) != 0)
	//	{
	//		extern void MoviePlayPlayer1();
	//		MoviePlayPlayer1();
	//	}
	//}
}

void UpdateLagCount()
{
	if (Lag_Frame)
	{
		LagCount++;
		LagCountPersistent++;
	}

	// catch-all to fix problem with sound stuttered when paused during frame skipping
	// looks out of place but maybe this function should be renamed
	extern bool soundCleared;
	soundCleared = false;
}

void Update_Emulation_One_Before_Minimal()
{
	UpdateInput();
	if(MainMovie.Status==MOVIE_RECORDING)
		MovieRecordingStuff();
	FrameCount++;
	Lag_Frame = 1;
}

// gens64: one frame from start to end: input (movie or controllers), the movie recording, the frame
// (rendered or not) with its hooks, the lag counter. What Update_Emulation does for a frame, without
// the sound output, AVI and showing the picture.
int Core_Emulate_Frame(int render)
{
	Update_Emulation_One_Before_Minimal();
	int retval = render ? Update_Frame_Hook() : Update_Frame_Fast_Hook();
	Update_RAM_Cheats();
	UpdateLagCount();
	return retval;
}
