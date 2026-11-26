// gens64: gens-fltk, the interface on FLTK (docs/architecture.md). What the parts of the interface
// share: the main window (fltk_window.cpp), the commands of the menu and the emulation loop
// (fltk_main.cpp), the colour theme (fltk_theme.cpp); fltk_host.cpp gives the core what it asks for
// through core_host.h. FLTK is called from the main thread only; the emulation runs there too.
#ifndef GENS64_FLTK_GUI_H
#define GENS64_FLTK_GUI_H

class Fl_Window;

// ---- fltk_window.cpp ----
void Gui_Create_Window(int scale);
void Gui_Show_Window(int argc, char **argv);
bool Gui_Window_Shown(void);
void Gui_Set_Scale(int scale);	// the window: 320x240 times scale, plus the menu
void Gui_Set_Title(const char *title);
void Gui_Redraw_Screen(void);	// draw MD_Screen32 again (with the next pass of the event loop)
void Gui_Update_Menu(void);	// the checked and active items from the emulator's state
// a message over the picture (Put_Info of Gens.exe): ms long; immediate: drawn now, else with the next frame
void Gui_Info(const char *text, int ms, bool immediate);
// the controllers of the players from the keyboard (Update_Controllers of Gens.exe)
void Gui_Read_Keyboard(void);

// ---- fltk_main.cpp: the commands ----
int Gui_Open_Rom(const char *name);	// NULL: ask for the file; > 0 loaded, 0 cancelled, < 0 failed
void Gui_Close_Rom(void);
void Gui_Hard_Reset(void);
void Gui_Toggle_Pause(void);
void Gui_Quit(void);
bool Gui_Paused(void);

// ---- fltk_config.cpp ----
extern int Gui_Window_Scale;	// Graphics > Window Size
void Load_Config_Gui(const char *Conf_File);	// after Load_Config_Core

// ---- fltk_theme.cpp ----
void Theme_Init(void);	// after the first window is shown (FLTK reads the system colours then)
void Theme_Set_Dark(bool dark);
bool Theme_Dark(void);
void Theme_Set_Scheme(const char *name);	// "gleam", "gtk+", "plastic", "oxy", "none"
const char *Theme_Scheme(void);
void Theme_Window_Shown(Fl_Window *w);	// a window just shown: its title bar follows the theme (Windows)

#endif
