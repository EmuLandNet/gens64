// gens64: one emulated frame (core_frame.cpp, core)
#ifndef GENS64_CORE_FRAME_H
#define GENS64_CORE_FRAME_H

int IsVideoLatencyCompensationOn();
int Update_Frame_Adjusted();		// Update_Frame, or ahead by VideoLatencyCompensation frames
int Update_Frame_Hook();		// a rendered frame and its hooks (hash log, Lua)
int Update_Frame_Fast_Hook();		// a frame without rendering and its hooks (hash log, Lua, RAM search)
void UpdateInput();			// the input of the frame: the movie's, or the controllers' (Update_Controllers)
void UpdateLagCount();
void Update_Emulation_One_Before_Minimal();	// input, movie recording, FrameCount++, Lag_Frame = 1
int Core_Emulate_Frame(int render);	// all of it for one frame

#endif
