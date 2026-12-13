// gens64: gens-fltk, the interface on FLTK (docs/architecture.md). What the parts of the interface
// share: the main window (fltk_window.cpp), the commands and the emulation loop (fltk_main.cpp), the
// settings (fltk_config.cpp), the hotkeys (fltk_hotkeys.cpp), the sound output (fltk_sound.cpp), the
// colour theme (fltk_theme.cpp); fltk_host.cpp gives the core what it asks for through core_host.h.
// FLTK is called from the main thread only; the emulation runs there too.
#ifndef GENS64_FLTK_GUI_H
#define GENS64_FLTK_GUI_H

class Fl_Window;

// ---- fltk_main.cpp: the commands (the menu and the hotkeys run them) ----
enum Gui_Commands
{
	GUI_OPEN_ROM = 1, GUI_CLOSE_ROM, GUI_OPEN_RECENT_ROM, GUI_CLEAR_ROM_HISTORY, GUI_QUIT,
	GUI_HARD_RESET, GUI_PAUSE, GUI_TOGGLE_FAST_FORWARD,
	GUI_SAVE_STATE_AS, GUI_LOAD_STATE_AS, GUI_NEXT_SLOT, GUI_PREVIOUS_SLOT,
	GUI_SOUND_ENABLE, GUI_SOUND_STEREO, GUI_SOUND_SOFTEN,
	// the movies (fltk_movie.cpp: Gui_Movie_Command)
	GUI_MOVIE_FIRST = 100,
	GUI_PLAY_MOVIE = GUI_MOVIE_FIRST, GUI_RECORD_MOVIE, GUI_RESUME_RECORD, GUI_STOP_MOVIE,
	GUI_WATCH_FROM_BEGINNING, GUI_TOGGLE_READ_ONLY, GUI_LAG_RESET, GUI_TRACK_ALL, GUI_TRACK_1, GUI_TRACK_2,
	GUI_TRACK_3, GUI_PREV_TRACK, GUI_NEXT_TRACK, GUI_SHOW_FRAME_LAG_COUNTER, GUI_TOGGLE_TIME_UNIT,
	GUI_SHOW_FRAME_COUNTER, GUI_SHOW_LAG_COUNTER, GUI_SHOW_INPUT, GUI_OPEN_RECENT_MOVIE,
	GUI_MOVIE_LAST = GUI_OPEN_RECENT_MOVIE,
};
void Gui_Command(int command);
extern int Current_State;		// the savestate slot (save.cpp)
int Gui_Open_Rom(const char *name);	// NULL: ask for the file; > 0 loaded, 0 cancelled, < 0 failed
void Gui_Open_Recent_Rom(int n);	// Recent_Rom[n]
void Gui_Save_State(int slot);		// slot -1: the current one
void Gui_Load_State(int slot);
void Gui_Set_State_Slot(int slot, bool message);
void Gui_Set_Sound_Rate(int rate);	// 11025, 22050, 44100 (Change_Sample_Rate)
bool Gui_Paused(void);
bool Gui_Fast_Forward_Toggled(void);

// ---- fltk_movie.cpp ----
#define FRAME_COUNTER_TOP_LEFT 5392	// places in MD_Screen (G_main.h of Gens.exe)
#define FRAME_COUNTER_TOP_RIGHT 5650
#define FRAME_COUNTER_BOTTOM_LEFT 67216
#define FRAME_COUNTER_BOTTOM_RIGHT 67470
extern int FrameCounterEnabled, FrameCounterFrames, FrameCounterPosition;	// [Options] of gens.cfg
extern int LagCounterEnabled, LagCounterFrames, ShowInputEnabled;
void Gui_Movie_Command(int command);
const char *Gui_Play_Movie(const char *filename, bool silent);	// NULL file: the dialog; NULL result: playing
void Gui_Open_Recent_Movie(int n);	// Recent_Movie[n]
void Gui_Draw_Movie_Overlay(int X, int Y, int W, int H, double k);	// counters, input, recording mark

// ---- fltk_window.cpp ----
void Gui_Create_Window(int scale);
void Gui_Show_Window(int argc, char **argv);
bool Gui_Window_Shown(void);
bool Gui_Window_Active(void);	// the main window has the keyboard
void Gui_Set_Scale(int scale);	// the window: 320x240 times scale, plus the menu
void Gui_Set_Title(const char *title);
void Gui_Redraw_Screen(void);	// draw MD_Screen32 again (with the next pass of the event loop)
void Gui_Update_Menu(void);	// the menu from the emulator's state (checked, active items, ROM history)
// a message over the picture (Put_Info of Gens.exe): ms long; immediate: drawn now, else with the next frame
void Gui_Info(const char *text, int ms, bool immediate);
// the controllers of the players from the keyboard (Update_Controllers of Gens.exe)
void Gui_Read_Keyboard(void);

// ---- fltk_config.cpp: gens.cfg (shared with Gens.exe: only its own keys are written) ----
extern int Gui_Window_Scale;		// Graphics > Window Size
extern int Disable_Blue_Screen;		// [Options] (Pause_Screen)
extern int Frame_Advance_Delay;		// [General] Frame Advance Delay Factor
extern bool Gui_Batch;			// -batch: no sound output, no waiting, no dialogs
void Load_Config_Gui(const char *Conf_File);	// after Load_Config_Core
void Save_Config_Gui(const char *Conf_File);

// ---- fltk_hotkeys.cpp ----
enum { HOTKEY_FAST_FORWARD = 1, HOTKEY_FRAME_ADVANCE };
void Hotkeys_Load(void);		// from [Input] (Ini_Load done)
int Hotkeys_Handle(int event);		// FL_KEYDOWN / FL_KEYUP: 1 if a hotkey took it
bool Hotkeys_Held(int which);		// HOTKEY_*: the key is held now
int Hotkeys_Shortcut(const char *cfg);	// the FLTK shortcut of a hotkey, for the labels of the menu

// ---- fltk_sound.cpp ----
extern int Sound_Stereo, Sound_Soften;
extern unsigned short MastVol;
bool Sound_Out_Open(void);		// at Sound_Rate; false: no output (Sound_Out_Error)
void Sound_Out_Close(void);
bool Sound_Out_Active(void);
const char *Sound_Out_Error(void);
void Sound_Out_Clear(void);
double Sound_Out_Queued_Frames(void);
void Sound_Out_Frame(bool play);	// the samples of the frame out (play) or only cleared

// ---- fltk_theme.cpp ----
void Theme_Init(void);	// after the first window is shown (FLTK reads the system colours then)
void Theme_Set_Dark(bool dark);
bool Theme_Dark(void);
void Theme_Set_Scheme(const char *name);	// "gleam", "gtk+", "plastic", "oxy", "none"
const char *Theme_Scheme(void);
void Theme_Window_Shown(Fl_Window *w);	// a window just shown: its title bar follows the theme (Windows)

#endif
