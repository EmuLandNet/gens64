// gens64: the settings of gens-fltk in gens.cfg that are not the emulation's (core_config.cpp reads
// those): the colours of the picture (as Load_Config of win32_config.cpp) and, in the section
// [FLTK], the look of the interface. Stage 1 reads them; writing them comes with the settings (stage 2).
#include <string.h>

#include "fltk_gui.h"
#include "gens.h"
#include "core_config.h"
#include "core_state.h"
#include "vdp_rend.h"

int Gui_Window_Scale = 2;

void Load_Config_Gui(const char *Conf_File)
{
	Ini_Load(Conf_File);	// a missing file: the defaults
	RMax_Level = Ini_Get_Int("Graphics", "Red Max", 255);
	GMax_Level = Ini_Get_Int("Graphics", "Green Max", 255);
	BMax_Level = Ini_Get_Int("Graphics", "Blue Max", 255);
	Contrast_Level = Ini_Get_Int("Graphics", "Contrast", 100);
	Brightness_Level = Ini_Get_Int("Graphics", "Brightness", 100);
	Greyscale = Ini_Get_Int("Graphics", "Greyscale", 0);
	Invert_Color = Ini_Get_Int("Graphics", "Invert", 0);
	PinkBG = !!Ini_Get_Int("Graphics", "Pink Background", 0);
	Recalculate_Palettes();

	char scheme[16];
	Ini_Get_String("FLTK", "Scheme", "gleam", scheme, sizeof(scheme));
	Theme_Set_Scheme(scheme);
	Theme_Set_Dark(Ini_Get_Int("FLTK", "Dark", 1) != 0);
	Gui_Window_Scale = Ini_Get_Int("FLTK", "Window Scale", 2);
	if (Gui_Window_Scale < 1 || Gui_Window_Scale > 4)
		Gui_Window_Scale = 2;
}
