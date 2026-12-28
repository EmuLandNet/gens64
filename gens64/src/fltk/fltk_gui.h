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
	GUI_BOOT_SEGACD,	// Sega CD without a disc (the BIOS screen)
	GUI_CD_TRAY,		// 25.12: File > Open / Close CD Tray (Change_CD)
	GUI_LOAD_BRAM, GUI_SAVE_BRAM_AS,	// the Backup RAM of the Sega CD from / to a .brm
	GUI_HARD_RESET, GUI_PAUSE, GUI_TOGGLE_FAST_FORWARD,
	GUI_SAVE_STATE_AS, GUI_LOAD_STATE_AS, GUI_NEXT_SLOT, GUI_PREVIOUS_SLOT,
	GUI_SOUND_ENABLE, GUI_SOUND_STEREO, GUI_SOUND_MUTE,
	GUI_SOFT_RESET, GUI_CLEAR_SAVES, GUI_RELOAD_CONTENT,	// 28.12: the Reset button, Tools > Clear SRAM / BRAM, File > Reload Content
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
void Gui_Save_State(int slot);		// slot -1: the current one
void Gui_Load_State(int slot);
void Gui_Set_State_Slot(int slot, bool message);
void Gui_Set_Sound_Rate(int rate);	// 11025, 22050, 44100 (Change_Sample_Rate)
bool Gui_Paused(void);
bool Gui_Fast_Forward_Toggled(void);

// ---- fltk_input.cpp ----
enum { PAD_START, PAD_MODE, PAD_A, PAD_B, PAD_C, PAD_X, PAD_Y, PAD_Z, PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT };
struct Pad_Def { int key[12]; };	// codes of Gens.exe: DIK (< 0x100) or a joypad (0x1000 + ...)
extern Pad_Def Keys_Def[8];		// P1, P2, P1B, P1C, P1D, P2B, P2C, P2D
extern const char *const Pad_Cfg_Names[8];
extern const char *const Pad_Button_Names[12];
extern int LeftRightEnabled, BackgroundInput;
void Input_Init(void);
void Input_Quit(void);
void Input_Update(void);		// polls the joypads
void Input_Load_Config(void);		// [Input] of the Ini_* file loaded
void Input_Default_Keys(int pad, Pad_Def &def);
bool Input_Key_Pressed(int code);
int Input_Pad_Pressed_New(void);	// a joypad control pressed since the last call, 0: none
void Input_Pad_Reset_New(void);
int Input_Pad_Count(void);
const char *Input_Key_Name(int code);
int Input_Dik_To_Fl(int dik);
int Input_Fl_To_Dik(int fl);

// ---- fltk_options.cpp: Options menu (General, Input, Directories, BIOS files, configurations) ----
extern int Fast_Blur, Show_FPS, FPS_Style, Show_Message, Message_Style, Show_LED, Auto_Pause;	// [Options]
void Options_Load_Config(void);					// [Options] of the Ini_* file loaded
void Options_Save_Config(void (*set)(const char *section, const char *key, const char *value));
void Gui_General_Options(void);
void Gui_Input_Options(void);
void Gui_Directories(void);
void Gui_Bios_Files(void);
void Gui_Load_Config_As(void);
void Gui_Save_Config_As(void);
void Gui_SegaCD_SRAM_Size(int num);	// -1: none, 0-3: 8 << num KB
bool Gui_Copy_Config_To(const char *name);	// fltk_config.cpp: gens.cfg with the settings of now
#ifdef _WIN32
#define PATH_SEP "\\"
#else
#define PATH_SEP "/"
#endif

// ---- fltk_cpu_sound.cpp: the CPU and Sound menus ----
enum { GUI_RESET_68K, GUI_RESET_SUB68K, GUI_RESET_MSH2, GUI_RESET_SSH2, GUI_RESET_Z80 };
enum { GUI_SOUND_Z80, GUI_SOUND_YM2612, GUI_SOUND_PSG, GUI_SOUND_DAC, GUI_SOUND_PCM, GUI_SOUND_PWM, GUI_SOUND_CDDA,
	GUI_SOUND_YM_GENS, GUI_SOUND_YM_YMFM, GUI_SOUND_YM_YMFM_3438,
	GUI_SOUND_DATENMEISTER, GUI_SOUND_CONSOLE_FILTER, GUI_SOUND_FILTER_MD, GUI_SOUND_FILTER_MD2, GUI_SOUND_FILTER_MIN };	// Datenmeister: the sound of the Paprium cart (paprium.h)	// the YM2612 heard (ym_audio.h)
extern const int M68K_Speed_Presets[7];
void Gui_Change_Country(int num);	// -1 auto, 0 Japan NTSC, 1 USA, 2 Europe, 3 Japan PAL
void Gui_Change_Country_Order(int num);
void Gui_Set_Window_Title_Game(void);
void Gui_M68K_Speed(int pct);
void Gui_M68K_Speed_Custom(void);
void Gui_M68K_Ram_2MB(void);
void Gui_Reset_CPU(int which);		// GUI_RESET_*
void Gui_Sound_Chip(int which);		// GUI_SOUND_*
void Gui_Volume_Control(void);
void Cpu_Sound_Save_Config(void (*set)(const char *section, const char *key, const char *value));

// ---- fltk_video.cpp: the picture (OpenGL or the processor) ----
class Fl_Window;
#include <vector>
#include <string>
#include "fltk_lang.h"
extern int Video_OpenGL, W_VSync, Integer_Scale, Video_Aspect, Video_TV_Standard, Video_Borders, Effect_Color;
extern int Video_Crop, Video_Crop_NTSC_H, Video_Crop_NTSC_V, Video_Crop_PAL_H, Video_Crop_PAL_V;	// 28.12: the TV's crop
void Gui_TV_Crop(void);	// fltk_graphics.cpp: Graphics > Borders > TV Crop...
// 28.12: Graphics > Aspect Ratio ([Graphics] Aspect; the values are kept in gens.cfg, the menu has its own order);
// LOWRES: square pixels, a 256-wide mode stretched to 320 (the old Proper Aspect Ratio in low-res mode)
enum { VIDEO_ASPECT_SQUARE, VIDEO_ASPECT_TV, VIDEO_ASPECT_4_3, VIDEO_ASPECT_STRETCH, VIDEO_ASPECT_LOWRES };
enum { VIDEO_TV_AUTO, VIDEO_TV_NTSC, VIDEO_TV_PAL };	// [Graphics] Aspect TV: the TV of "as on a TV"
void Video_Create(Fl_Window *parent, int X, int Y, int W, int H);
void Video_Layout(int X, int Y, int W, int H);
void Video_Redraw(void);
void Video_Start_Intro(void);
// 28.12: the intro effect when no game runs ([General] Intro Style): none, Gens' own, a TV's white noise; Intro Shaders:
// through the slang shaders when they are on
enum { INTRO_NONE = 0, INTRO_CLASSIC = 2, INTRO_TV = 4 };
extern int Intro_Shaders, Intro_TV_Fade;
extern int Video_Borders_Black;	// 28.12: Graphics > Borders > Always Black
extern int Hard_GPU_Sync;		// 28.12: Graphics > Hard GPU Sync (glFinish after the frame)
// 28.12: Graphics > Window Size, Full Screen Size (fltk_video.cpp, fltk_window.cpp)
extern int Video_FS_Size, Video_FS_Custom_W;
void Gui_FS_Custom_Size(void);		// fltk_graphics.cpp: Full Screen Size > Custom...
void Full_Screen_Pixels(int &w, int &h);	// fltk_window.cpp: the monitor of the window, in its pixels
void Video_Area(double &w, double &h);
void Window_Picture_Size(int n, int &w, int &h, bool pixels);
int Window_Max_Scale(void);
int Full_Screen_Max_Scale(void);
void Video_Intro_Seed(void);		// the intro effect starts from the frame now (a game closed)
bool Video_Uses_OpenGL(void);
bool Video_Get_Frame(std::vector<unsigned char> &rgb, int &w, int &h);	// MD_Screen32 as RGB
bool Gui_Full_Screen(void);		// fltk_window.cpp
void Gui_Toggle_Full_Screen(void);
void Gui_Popup_Menu(void);
void Gui_Full_Screen_Top_Edge(void);	// full screen: the mouse at the top edge shows the menu bar
void Gui_Context_Menu(void);	// the right button in a window (Build_Context_Menu)
void Video_Mouse(int &x, int &y);	// the mouse in game pixels (fltk_video.cpp)
void Video_Flush(void);			// the picture drawn now
Fl_Window *Gui_Main_Window(void);
int Gui_Rom_Opened(int loaded, bool autoplay);	// fltk_main.cpp: after Pre_Load_Rom / Open_Rom_CD
void Gui_Open_Rom_CD(const char *rom = NULL, const char *cd = NULL);	// fltk_romcd.cpp: File > Open ROM + CD (24.12); 28.12: a dropped pair filled in
void Gui_Open_Rom_CD_Pair(const char *rom, const char *cd, int cart, int x32, int addon);	// ... a pair of the history
bool Gui_Segacd_Bios_Ok(void);	// fltk_main.cpp: a Sega CD BIOS is set (else said)
void Idle_Inhibit_Update(bool running);	// fltk_idle.cpp: the screen stays on while a game runs (24.12)
void Idle_Inhibit_Quit(void);
void Gui_Main_Window_Focus(void);	// the main window to the front, with the keys

// ---- fltk_graphics.cpp: the Graphics menu ----
enum { GUI_FULL_SCREEN = 200, GUI_VSYNC, GUI_INTEGER_SCALE, GUI_ASPECT_FIRST, GUI_ASPECT_LAST = GUI_ASPECT_FIRST + 4, GUI_TV_FIRST, GUI_TV_LAST = GUI_TV_FIRST + 2, GUI_BORDERS_FIRST, GUI_BORDERS_LAST = GUI_BORDERS_FIRST + 3, GUI_TV_CROP, GUI_BORDERS_BLACK, GUI_HARD_GPU_SYNC, GUI_INTRO_NONE, GUI_INTRO_CLASSIC, GUI_INTRO_TV, GUI_INTRO_SHADERS, GUI_SPRITE_LIMIT, GUI_FAST_BLUR, GUI_SHOW_FPS,
	GUI_FRAMESKIP_AUTO, GUI_FRAMESKIP_DEC, GUI_FRAMESKIP_INC, GUI_SCREENSHOT, GUI_SCREENSHOT_CLIPBOARD, GUI_SCREENSHOT_FILTERED, GUI_SCREENSHOT_FILTERED_CLIPBOARD,
	GUI_SHADERS, GUI_SHADER_PREV, GUI_SHADER_NEXT, GUI_GRAPHICS_LAST = GUI_SHADER_NEXT };
enum { GUI_PINK_BG = 300, GUI_SPRITE_BOXING, GUI_RIPPING_RESET };
enum { GUI_LAYER_FIRST = 400, GUI_LATENCY_FIRST = 450 };
enum { GUI_RAM_SEARCH = 500, GUI_RAM_WATCH, GUI_RAM_DUMP, GUI_VDP_RAM, GUI_VDP_SPRITES, GUI_M68K_DEBUG, GUI_Z80_DEBUG };	// + the layer (Gui_Layer_Toggle), + the frames
void Gui_Graphics_Command(int command);
void Gui_Ripping_Command(int command);
void Gui_Set_Frame_Skip(int f);
void Gui_Set_Latency(int n);
bool Gui_Frame_Render(bool behind);	// the main loop: draw this frame (Frame_Skip)
int Gui_Layer_Count(void);
bool Gui_Layer_Value(int i);
void Gui_Layer_Toggle(int i);
bool Gui_Ripping_Changed(void);
void Gui_Color_Adjust(void);
void Gui_Screenshot(bool clipboard, bool filtered = false);
bool Video_Get_Output(std::vector<unsigned char> &rgb, int &w, int &h);	// 28.12: the picture as shown
void Graphics_Load_Config(void);
void Graphics_Save_Config(void (*set)(const char *section, const char *key, const char *value));

// ---- fltk_ram_tools.cpp: RAM Search, RAM Watch ----
void Gui_Place_Tool_Window(Fl_Window *w);	// beside the main window (fltk_window.cpp)
void Gui_Ram_Search(void);
void Gui_Ram_Watch(void);
bool Ram_Watch_Load_File(bool clear, const char *name);
void Ram_Tools_Frame(void);
void Ram_Tools_Reset(void);
void Ram_Tools_Rom_Loaded(void);
bool Ram_Tools_Ask_Save(void);
void Ram_Tools_Load_Config(void);
// ---- fltk_viewers.cpp: RAM Dump, VDP RAM, VDP Sprites (Gens r57shell mod) ----
void Gui_Ram_Dump(void);
void Gui_Vdp_Ram(void);
void Gui_Vdp_Sprites(void);
void Viewers_Frame(void);
void Ram_Watch_Refresh(void);	// the values of RAM Watch again (RAM Dump changed the memory)
// ---- fltk_debugger.cpp: the 68000 and Z80 debuggers (Gens r57shell mod) ----
void Gui_M68k_Debug(void);
void Gui_Z80_Debug(void);
extern bool Debugger_M68k_Active;		// the 68000 window was opened (the hooks go to it)
void Debugger_Trace_Exec(void);			// Core_Trace_Exec of the 68000
void Debugger_Trace_Access(int what);		// Core_Trace_Access
void Debugger_New_Game(void);
void Gui_Debugger_Stopped(bool stopped);	// at a breakpoint: the menu and keys of the main window off (fltk_window.cpp)
bool Gui_Running(void);				// not quitting (fltk_main.cpp)
void Ram_Tools_Save_Config(void (*set)(const char *section, const char *key, const char *value));

// ---- fltk_shaders.cpp: the slang shaders (librashader) ----
extern char Shader_Dir[1024];		// [FLTK] Shaders path; empty: "shaders" beside the program
std::string Shader_Folder(void);	// the user's presets (the built-in ones when not set)
std::string Shader_Builtin_Folder(void);	// the presets of the program (beside it, or <prefix>/share/gens64/shaders)
bool Shaders_Available(void);		// librashader loaded
bool Shaders_Active(void);		// presets on and no error
void Shaders_Changed(void);
bool Shaders_Frame(unsigned src, int sw, int sh, unsigned out, int ow, int oh, unsigned frame, double fps);
void Gui_Shaders(void);
void Gui_Shader_Step(int dir);		// Prev / Next Render: the last preset of the chain
void Shaders_Load_Config(void);
void Shaders_Save_Config(void (*set)(const char *section, const char *key, const char *value));

// ---- fltk_files.cpp ----
void Gui_Open_File(const char *filename);		// a ROM, movie, savestate, SRAM, BRAM, config (GensOpenFile)
void Gui_Open_Dropped(const char *text, int len);
void Gui_Init_Archives(void);			// the chooser of a file in an archive	// the text of a drop: URIs or paths, one a line
bool Gui_Load_Config(const char *filename);
void Gui_Unix_Path(char *p, bool dir);		// fltk_main.cpp: a path of gens.cfg for this system		// fltk_config.cpp: Load_Config_Core + Load_Config_Gui

// ---- fltk_movie.cpp ----
#define FRAME_COUNTER_TOP_LEFT 5392	// places in MD_Screen (G_main.h of Gens.exe)
#define FRAME_COUNTER_TOP_RIGHT 5650
#define FRAME_COUNTER_BOTTOM_LEFT 67216
#define FRAME_COUNTER_BOTTOM_RIGHT 67470
extern int FrameCounterEnabled, FrameCounterFrames, FrameCounterPosition;	// [Options] of gens.cfg
extern int LagCounterEnabled, LagCounterFrames, ShowInputEnabled;
void Gui_Movie_Command(int command);
const char *Gui_Play_Movie(const char *filename, bool silent);	// NULL file: the dialog; NULL result: playing
void Gui_Play_Movie_Dialog(const char *movie);	// 28.12: the Play Movie window with this movie in it
void Gui_Open_Recent_Movie(int n);	// Recent_Movie[n]
void Gui_Draw_Movie_Overlay(int X, int Y, int W, int H, double k);	// counters, input, recording mark

// ---- fltk_window.cpp ----
void Gui_Create_Window(int scale);
void Gui_Show_Window(int argc, char **argv);
bool Gui_Window_Shown(void);
bool Gui_Window_Active(void);	// the main window has the keyboard
extern int Movie_Beside_Rom;	// [Options] Movie Beside ROM: 0 off, 1 play, 2 read-only
bool Gui_App_Active(void);
void Options_Default_Dirs(const char *data);	// a new gens.cfg: the folders of the data (fltk_options.cpp)
std::string Gui_Program_Dir(void);	// the folder of the program, with the separator	// any window of gens-fltk is active (the gamepads)
void Gui_Set_Scale(int scale);	// the window: 320x240 times scale, plus the menu
void Gui_Set_Title(const char *title);
void Gui_Menu_Pause(bool on);	// full screen: the emulation paused while the menu is shown
void Gui_Lang_Changed(void);	// the language of the interface changed: the menu, the title (fltk_lang.h)
void Gui_Redraw_Screen(void);	// draw MD_Screen32 again (with the next pass of the event loop)
void Gui_Update_Menu(void);	// the menu from the emulator's state (checked, active items, ROM history)
// a message over the picture (Put_Info of Gens.exe): ms long; immediate: drawn now, else with the next frame
void Gui_Info(const char *text, int ms, bool immediate);
void Gui_Prune_Rom_History(void);	// fltk_main.cpp: the entries whose file is gone (at the start)
// fltk_history.cpp (24.12): File > History: ROMs, Sega CD images, ROM + CD pairs, the latest first;
// netplay finds the host's game in it by its id
struct History_Entry
{
	char kind = 'R';	// 'R' a ROM, 'C' a Sega CD image, 'P' a ROM + CD pair
	std::string md5, path, cd;	// the id (Netplay_Game_Id), the file, the image of a pair
	long long size = 0, mtime = 0, size2 = 0, mtime2 = 0;
	int cart = 1, x32 = 0, addon = 0;	// a pair: the dialog's cartridge, 32X and CD add-on (0 Auto, 1 Sega CD, 2 MegaSD)
};
enum { HISTORY_MAX = 200, HISTORY_MENU = 10 };
void History_Load_Config(void);
void History_Save_Config(void (*set)(const char *section, const char *key, const char *value));
void History_Pair_Options(int cart, int x32, int addon);	// before Open_Rom_CD: kept with the pair
void History_Add_Current(void);	// a game was opened: first in the history
int History_Count(void);
const History_Entry &History_Get(int i);
std::string History_Label(int i);
void History_Open(int i);
void Gui_Soft_Reset(bool from_net);	// 28.12 (fltk_main.cpp)
void Gui_Clear_Saves(void);
bool History_Remove(const char *path);	// a file not found: its entries out
bool History_Prune(void);	// the entries whose files are gone out (true: changed)
void History_Clear(void);
std::string History_Path_For_Id(const std::string &md5);	// a ROM / image with this id, still the same file
bool History_Is_Id(int i, const std::string &md5);
// the controllers of the players from the keyboard (Update_Controllers of Gens.exe)
void Gui_Read_Keyboard(void);
void Input_Check_Autos(void);		// auto fire / auto hold toggles (Check_Misc_Key)
long long Input_Get_Condensed(void);	// GetCurrentInputCondensed
long long Input_Last_Condensed(void);	// the input of the last frame read (GetLastInputCondensed)
void Input_Set_Next_Condensed(long long input, long long mask);	// SetNextInputCondensed

// ---- fltk_tas.cpp: Slow Mode, Seek to Frame, Input Splice, Frame Search, skipping lag frames ----
enum { GUI_SLOW_MODE = 600, GUI_SLOW_SPEED_UP, GUI_SLOW_SPEED_DOWN, GUI_SPLICE, GUI_SEEK_FRAME,
	GUI_FRAME_SEARCH_NEXT, GUI_FRAME_SEARCH_PREV, GUI_FRAME_SEARCH_END, GUI_TRACE, GUI_HOOK_RAM,
	GUI_SLOW_SPEED_FIRST = 650, GUI_TAS_LAST = GUI_SLOW_SPEED_FIRST + 31 };
extern int SlowDownMode, SlowDownSpeed;
extern unsigned int SeekFrame, SpliceFrame;
extern bool frameadvSkipLag, frameadvSkipLagForceDisable;
enum { SEEK_NONE, SEEK_FAR, SEEK_NEAR };
int Tas_Seek_Mode(void);		// before a frame of the main loop
void Tas_Seek_Cancel(void);
int Tas_Slow_Percent(int speed);
bool Tas_Skip_Lag_Enabled(void);
void Tas_Skip_Lag_Save(void);
void Tas_Skip_Lag_Step(void);
void Gui_Tas_Command(int command);
void Tas_Load_Config(void);
void Tas_Save_Config(void (*set)(const char *section, const char *key, const char *value));
void Tas_Startup(void);			// a splice left from the last session

// ---- fltk_lua.cpp: Tools > Lua Scripting ----
enum { GUI_LUA_NEW = 750, GUI_LUA_CLOSE_ALL, GUI_LUA_WINDOW_FIRST = 760, GUI_LUA_RECENT_FIRST = 780,
	GUI_LUA_HOTKEY_FIRST = 800, GUI_LUA_LAST = GUI_LUA_HOTKEY_FIRST + 15 };
extern char Lua_Dir[1024];
#ifndef MAX_RECENT_SCRIPTS
#define MAX_RECENT_SCRIPTS 15
#endif
extern char Recent_Scripts[MAX_RECENT_SCRIPTS][1024];
void Gui_Lua_Command(int command);
int Lua_Window_Count(void);
const char *Lua_Window_Title(int i);
bool Lua_Script_Open(const char *path);
void Lua_Load_Config(void);
void Lua_Save_Config(void (*set)(const char *section, const char *key, const char *value));
void Lua_Quit(void);
const char *GensOpenScript(const char *filename, const char *extraDirToCheck, bool makeSubservient);
bool Gui_Main_Loop_Step(bool allow_sleep, bool allow_emulate);	// fltk_main.cpp (Step_Gens_MainLoop)
extern bool TurboMode;			// fast forward now
long long Input_Peek_Condensed(void);	// PeekInputCondensed (fltk_input.cpp)
void Debugger_Lua_Break(bool z80, const char *why);
void Debugger_Update_Z80_Hooks(void);	// after a z80 Debug or Lua window opened or closed	// gens.breakpoint, z80.breakpoint (fltk_debugger.cpp)

// ---- fltk_netplay.cpp: netplay through the Mednafen protocol (libmnp), a server of our own ----
enum { GUI_NETPLAY = 870 };
void Gui_Netplay_Window(void);
bool Netplay_Active(void);		// connected: the main loop is Netplay_Step
bool Netplay_Playing(void);
void Netplay_Step(bool allow_sleep);
bool Netplay_Read_Controllers(void);	// Core_Read_Controllers: true if netplay gave the input
bool Netplay_Load_State_File(const char *name);	// true: sent to all instead of loaded
void Netplay_Command_Line(const char *server, const char *nick, const char *key, int server_port);
void Netplay_Quit(void);
bool Netplay_Settings_Locked(void);	// in netplay: the settings of the emulation not to be changed
bool Netplay_Reset(bool hard);		// in netplay: the reset for all; false: not in netplay
class Fl_Native_File_Chooser;
// the file choosers (20.12): the folder made absolute (the relative paths of gens.cfg are from its folder;
// KDE took "data/movies" for http://data/), no double separators; a preset with a path: its folder is used,
// the preset is the name only. dir or preset may be NULL / empty.
void Gui_Chooser_Start(Fl_Native_File_Chooser &fc, const char *dir, const char *preset);
const char **Gui_CD_Skip(int *n);	// fltk_romcd.cpp: the files of an archive that are not disc images
std::string Gui_Abs_Path(const char *path);
void Gui_Find_Bios(void);
std::string Gui_Movie_From_Archive(const char *logical);	// fltk_main.cpp: "archive|x.gmv" unpacked with its .gst
void Gui_Pause_Tint(void);	// fltk_video.cpp: the blue screen of the pause, on the screen only
void Options_Paths_Changed(void);	// fltk_options.cpp: the paths and BIOS fields are written to gens.cfg	// fltk_main.cpp: BIOS fields naming a folder take the file found there
bool Netplay_Toggle_Pause(void);	// the host: pause / go on for all; false: not the host
std::string Netplay_Pause_Text(std::string *why);	// "Netplay paused:" over the picture, why below; "" when playing
bool Netplay_Controller_Used(int c);	// netplay: a player has controller c (0..3)
void Netplay_Log(const char *text, bool error);	// a line of the netplay log ("* " added)
// fltk_movie.cpp, a movie recorded in netplay (20.12): the recorder's only; parts from a state
enum { MOVIE_NET_POWER = 1, MOVIE_NET_RESET, MOVIE_NET_STATE, MOVIE_NET_POWER_ON };
bool Netplay_Power_On(void);		// a hard reset for all that is a power-on, the SRAM cleared (Genesis / 32X)
void Movie_Net_Before(void);		// a reset / a state comes: the part being recorded is closed
void Movie_Net_Applied(int what);	// ... applied: the next part (or the first one waited for)
void Movie_Net_End(void);
bool Movie_Net_Recording(void);	// a movie recorded in netplay (open, or waiting for its start)			// the game stopped / netplay ended: the recording ends
void Netplay_Rom_Opened(void);		// Gui_Open_Rom: a game opened (the netplay window)
std::string Netplay_Game_Id(void);	// the MD5 of the game now (the ROM; Sega CD: BIOS, disc header, tracks)
std::string Gui_History_Label(const char *path, bool full = false);	// a short name of a history file (fltk_window.cpp); full: not cut
void Gui_Hard_Reset(void);

// ---- fltk_about.cpp: Help > About, the icon of the windows ----
void Gui_About(void);
void Gui_Set_Icons(void);

// ---- fltk_record.cpp: Tools > AVI (video), Sound > WAV dump ----
enum { GUI_RECORD_TOGGLE = 850, GUI_RECORD_SETTINGS, GUI_WAV_DUMP };
void Gui_Record_Command(int command);
bool Record_Active(void);		// a video is being recorded: every frame is rendered
bool Record_Status(char *text, int size, bool *waiting);	// the REC sign over the picture
void Record_Hold(bool hold);		// frames emulated again (frame search): not recorded
void Record_Sound_Frame(void);		// Core_Sound_Frame_Done
void Record_Video_Frame(int rendered);	// Core_Video_Frame_Done
void Record_Stop_All(void);		// the game closed, the program ends
void Record_Load_Config(void);
void Record_Save_Config(void (*set)(const char *section, const char *key, const char *value));

// ---- fltk_ggenie.cpp: File > Game Genie ----
enum { GUI_GAME_GENIE = 700 };
void Gui_Game_Genie(void);

// ---- fltk_tracer.cpp: Tools > Tracer tools (Trace, Hook RAM) ----
extern bool trace_map, hook_trace;
void Gui_Tracer_Command(int command);	// GUI_TRACE, GUI_HOOK_RAM
bool Tracer_Active(void);
void Tracer_Exec(int cd);
void Tracer_Access(int what);
void Tracer_Close(void);

// ---- fltk_config.cpp: gens.cfg (shared with Gens.exe: only its own keys are written) ----
extern int Gui_Window_Scale;		// Graphics > Window Size
extern int Disable_Blue_Screen;		// [Options] (Pause_Screen)
extern int Frame_Advance_Delay;		// [General] Frame Advance Delay Factor
extern bool Gui_Batch;			// -batch: no sound output, no waiting, no dialogs
void Load_Config_Gui(const char *Conf_File);	// after Load_Config_Core
void Gui_Config_Set_Now(const char *section, const char *key, const char *value);	// written into gens.cfg now
void Save_Config_Gui(const char *Conf_File);

// ---- fltk_hotkeys.cpp ----
enum { HOTKEY_FAST_FORWARD = 1, HOTKEY_FRAME_ADVANCE, HOTKEY_AUTO_FIRE, HOTKEY_AUTO_HOLD, HOTKEY_AUTO_CLEAR };
void Hotkeys_Load(void);		// from [Input] (Ini_Load done)
int Hotkeys_Handle(int event);		// FL_KEYDOWN / FL_KEYUP: 1 if a hotkey took it
bool Hotkeys_Held(int which);		// HOTKEY_*: the key is held now
int Hotkeys_Shortcut(const char *cfg);	// the FLTK shortcut of a hotkey, for the labels of the menu
void Hotkeys_Poll(void);		// the hotkeys on joypads
int Hotkeys_Count(void);
const char *Hotkeys_Name(int i);
const char *Hotkeys_Cfg(int i);
void Hotkeys_Get(int i, int &di, int &mod, int &vk);		// "<DirectInput code>,<modifiers>,<VK>" of Gens.exe
void Hotkeys_Get_Default(int i, int &di, int &mod, int &vk);
void Hotkeys_Set(int i, int di, int mod, int vk);
const char *Hotkeys_Text(int di, int mod, int vk);		// "Ctrl Shift R"
int Hotkeys_Fl_To_Vk(int fl);
int Hotkeys_Vk_To_Fl(int vk);		// a virtual key of Windows -> FLTK (0: none)
void Hotkeys_Save(void (*set)(const char *section, const char *key, const char *value));

// ---- fltk_sound.cpp ----
extern int Sound_Stereo;
extern int Sound_Latency;		// 28.12: [Sound] Latency: frames of sound queued, 1-3
void Gui_Set_Sound_Latency(int n);
extern int Sound_Mute;		// [Sound] Mute: silence to the speakers only (24.12)
extern unsigned short MastVol;
bool Sound_Out_Open(void);		// at Sound_Rate; false: no output (Sound_Out_Error)
void Sound_Out_Close(void);
bool Sound_Out_Active(void);
const char *Sound_Out_Error(void);
void Sound_Out_Clear(void);
double Sound_Out_Queued_Frames(void);
// VGM playback without a game (fltk_vgm.cpp, 24.12; GYM removed)
bool Gui_Vgm_Playing(void);
void Gui_Play_Vgm(const char *file);	// a .vgm / .vgz (unpacked from its archive)
void Gui_Choose_Vgm(void);		// Sound > Play VGM: the file chooser
void Gui_Stop_Vgm(bool quiet);
void Gui_Vgm_Step(void);	// the main loop without a game
void Sound_Out_Frame(bool play);	// the samples of the frame out (play) or only cleared
void Sound_Out_Repeat(void);		// the samples of the last frame again (Slow Mode)

// ---- fltk_theme.cpp ----
void Theme_Init(void);	// after the first window is shown (FLTK reads the system colours then)
void Theme_Set_Dark(bool dark);
enum { THEME_LIGHT, THEME_DARK, THEME_SYSTEM };
void Gui_Pointer_Menu(bool open);	// fltk_video.cpp: the right button's menu open / closed (the pointer)
void Theme_Set_Mode(int mode);	// THEME_SYSTEM: the desktop's light or dark, read now
int Theme_Mode(void);
bool Theme_Dark(void);
void Theme_Set_Scheme(const char *name);	// "gleam", "gtk+", "plastic", "oxy", "none"
const char *Theme_Scheme(void);
void Theme_Window_Shown(Fl_Window *w);	// a window just shown: its title bar follows the theme (Windows)

#endif
