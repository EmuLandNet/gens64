// gens64: the CPU and Sound menus of gens-fltk, as in Gens.exe (G_main.cpp): Change_Country and its
// detection order, the 68000 speed and 2 MB RAM (Gens64_Set_M68K_Settings), the resets of single CPUs,
// Perfect SegaCD Synchro, the sound chips on / off, YM2612 / DAC high quality, Volume Control. Not here:
// the old built-in debugger (CPU > Debug: the debuggers come as windows with the tools), the 68000
// settings in netplay (no netplay), Hog CPU (the sound card or a precise timer paces gens-fltk), WAV / GYM
// dumps (with the dumps). The keys of gens.cfg are those of Gens.exe.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Int_Input.H>
#include <FL/Fl_Slider.H>

#include "fltk_gui.h"
#include "paprium.h"	// 27.12: Paprium_Use_Firmware
#include "gens.h"
#include "ym_audio.h"
#include "movie.h"
#include "core_state.h"
#include "core_host.h"
#include "io.h"
#include "vdp_io.h"
#include "vdp_32X.h"
#include "Mem_M68k.h"
#include "Mem_S68k.h"
#include "Mem_SH2.h"
#include "Cpu_68k.h"
#include "Cpu_Z80.h"
#include "Cpu_SH2.h"
#include "z80.h"
#include "SH2.h"
#include "ym2612.h"
#include "psg.h"
#include "pcm.h"
#include "pwm.h"
#include "sound_core.h"
#include "Cd_sys.h"


static void reset_counters(void)
{
	FrameCount = 0;
	LagCount = 0;
	LagCountPersistent = 0;
	frameSearchFrames = -1;
	frameSearchInitialized = false;
}

// the sound chips at the clock of the system (Change_Country, Change_YM2612_Improv)
static void restart_sound_chips(void)
{
	unsigned char Reg_1[0x200];
	PSG_Save_State();
	YM2612_Save(Reg_1);
	YM_Audio_Hold(1);	// the YM2612 heard goes on
	YM2612_Init((CPU_Mode ? CLOCK_PAL : CLOCK_NTSC) / 7, Sound_Rate, YM2612_Improv);
	PSG_Init((CPU_Mode ? CLOCK_PAL : CLOCK_NTSC) / 15, Sound_Rate);
	if (SegaCD_Started)
		Set_Rate_PCM(Sound_Rate);
	YM2612_Restore(Reg_1);
	YM_Audio_Hold(0);
	PSG_Restore_State();
}

// ---------------------------------------------------------------------------------------------------
// Country

void Gui_Set_Window_Title_Game(void)
{
	if (!Game)
		return;
	char title[1100];
	if (Genesis_Started)
		snprintf(title, sizeof(title), GENS_NAME " - %s : %s", (CPU_Mode == 1 || Game_Mode == 0) ? "Megadrive" : "Genesis", Game->Rom_Name_W);
	else if (_32X_Started && !SegaCD_Started)
		snprintf(title, sizeof(title), GENS_NAME " - 32X (%s) : %s", CPU_Mode == 1 ? "PAL" : "NTSC", Game->Rom_Name_W);
	else if (SegaCD_Started)
		snprintf(title, sizeof(title), GENS_NAME " - %s%s : %s", (CPU_Mode == 1 || Game_Mode == 0) ? "MegaCD" : "SegaCD", _32X_Started ? " 32X" : "", Rom_Name);
	else
		return;
	for (int i = 0; title[i] && title[i + 1]; i++)	// no double spaces (Gens.exe)
		if (title[i] == ' ' && title[i + 1] == ' ')
			memmove(title + i, title + i + 1, strlen(title + i)), i--;
	Gui_Set_Title(title);
}

void Gui_Change_Country(int num)
{
	Flag_Clr_Scr = 1;
	switch (Country = num)
	{
	default:
	case -1:
		if ((Genesis_Started || _32X_Started) && !SegaCD_Started)
			Detect_Country_Genesis();
		else if (SegaCD_Started)
			Detect_Country_SegaCD();
		break;
	case 0: Game_Mode = 0; CPU_Mode = 0; break;
	case 1: Game_Mode = 1; CPU_Mode = 0; break;
	case 2: Game_Mode = 1; CPU_Mode = 1; break;
	case 3: Game_Mode = 0; CPU_Mode = 1; break;
	}
	double clock = CPU_Mode ? CLOCK_PAL : CLOCK_NTSC, fps = CPU_Mode ? 50.0 : 60.0, lines = CPU_Mode ? 312.0 : 262.0;
	CPL_Z80 = Round_Double(((clock / 15.0) / fps) / lines);
	CPL_M68K = Round_Double(((clock / 7.0) / fps) / lines);
	CPL_MSH2 = Round_Double(((((clock / 7.0) * 3.0) / fps) / lines) * (double) MSH2_Speed / 100.0);
	CPL_SSH2 = Round_Double(((((clock / 7.0) * 3.0) / fps) / lines) * (double) SSH2_Speed / 100.0);
	if (CPU_Mode)
	{
		VDP_Num_Lines = 312;
		VDP_Status |= 0x0001;
		_32X_VDP.Mode &= ~0x8000;
		CD_Access_Timer = 2080;
		Timer_Step = 136752;
	}
	else
	{
		VDP_Num_Lines = 262;
		VDP_Status &= 0xFFFE;
		_32X_VDP.Mode |= 0x8000;
		CD_Access_Timer = 2096;
		Timer_Step = 135708;
	}
	Gens64_Set_CPL_M68K();	// the 68000 speed
	// Init_Sound of Change_Country: Seg_Length and the tables of the scan lines for the new CPU_Mode (else
	// a 50 Hz system ran with 735 samples a frame (60 Hz) and tables for 262 lines; fixed 19.12)
	Sound_Set_Tables();
	if (Sound_Enable)
		restart_sound_chips();
	if (Game_Mode)
		Core_Info(CPU_Mode ? "Europe system (50 FPS)" : "USA system (60 FPS)");
	else
		Core_Info(CPU_Mode ? "Japan system (50 FPS)" : "Japan system (60 FPS)");
	Gui_Set_Window_Title_Game();
	Gui_Update_Menu();
}

// Change_Country_Order: the chosen one goes first
void Gui_Change_Country_Order(int num)
{
	static const char *names[3] = { "USA", "JAP", "EUR" };
	int sav = Country_Order[num];
	if (num == 1)
		Country_Order[1] = Country_Order[0];
	else if (num == 2)
	{
		Country_Order[2] = Country_Order[1];
		Country_Order[1] = Country_Order[0];
	}
	Country_Order[0] = sav;
	if (Country == -1)
		Gui_Change_Country(-1);
	char text[128];
	snprintf(text, sizeof(text), tr("Country detec.order : %s %s %s"), names[Country_Order[0] % 3], names[Country_Order[1] % 3],
		names[Country_Order[2] % 3]);
	Core_Info(text);
	Gui_Update_Menu();
}

// ---------------------------------------------------------------------------------------------------
// the 68000

const int M68K_Speed_Presets[7] = { 100, 150, 200, 300, 500, 700, 1300 };

static bool m68k_locked(void)
{
	if (MainMovie.File && (MainMovie.Status == MOVIE_PLAYING || MainMovie.Status == MOVIE_RECORDING))
	{
		Core_Info("Not while a movie is playing or recording");
		return true;
	}
	return false;
}

void Gui_M68K_Speed(int pct)
{
	if (!m68k_locked())
		Gens64_Set_M68K_Settings(pct, Ram_2MB_Setting, false);
	Gui_Update_Menu();
}

void Gui_M68K_Ram_2MB(void)
{
	if (!m68k_locked())
		Gens64_Set_M68K_Settings(M68K_Speed_Setting, !Ram_2MB_Setting, false);
	Gui_Update_Menu();
}

// M68KSpeedProc: the speed in %, with its clock in MHz
struct Speed_Dialog { Fl_Window *win; Fl_Int_Input *in; Fl_Box *mhz; Fl_Button *ok; int result; };

static void speed_changed(Fl_Widget *, void *v)
{
	Speed_Dialog *d = (Speed_Dialog *) v;
	int pct = atoi(d->in->value());
	char text[64];
	if (pct >= 50 && pct <= 2000)
	{
		snprintf(text, sizeof(text), "%.2f MHz", M68K_MHz(pct));
		d->ok->activate();
	}
	else
	{
		snprintf(text, sizeof(text), "50 - 2000 %%");
		d->ok->deactivate();
	}
	d->mhz->copy_label(text);
}
static void speed_ok(Fl_Widget *, void *v) { Speed_Dialog *d = (Speed_Dialog *) v; d->result = atoi(d->in->value()); d->win->hide(); }
static void speed_cancel(Fl_Widget *, void *v) { Speed_Dialog *d = (Speed_Dialog *) v; d->result = 0; d->win->hide(); }

void Gui_M68K_Speed_Custom(void)
{
	if (m68k_locked())
		return;
	Speed_Dialog d;
	d.win = new Fl_Double_Window(320, 110, tr("68000 Speed"));
	d.in = new Fl_Int_Input(110, 14, 80, 26, tr("Speed (%):"));
	char text[16];
	snprintf(text, sizeof(text), "%d", M68K_Speed_Setting);
	d.in->value(text);
	d.in->when(FL_WHEN_CHANGED);
	d.in->callback(speed_changed, &d);
	d.mhz = new Fl_Box(196, 14, 116, 26);
	d.mhz->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	d.ok = new Fl_Return_Button(130, 70, 85, 28, "OK");
	d.ok->callback(speed_ok, &d);
	Fl_Button *cancel = new Fl_Button(225, 70, 85, 28, tr("Cancel"));
	cancel->callback(speed_cancel, &d);
	d.win->callback(speed_cancel, &d);
	d.win->end();
	speed_changed(NULL, &d);
	d.result = 0;
	d.win->set_modal();
	d.win->show();
	Theme_Window_Shown(d.win);
	while (d.win->shown())
		Fl::wait();
	delete d.win;
	if (d.result > 0)
		Gui_M68K_Speed(d.result);
}

// ---------------------------------------------------------------------------------------------------
// resets of one CPU (ID_CPU_RESET68K ...): the movie is closed, as in Gens.exe

static bool reset_start(void)
{
	if (!Game)
		return false;
	if (MainMovie.File)
		CloseMovieFile(&MainMovie);
	MainMovie.Status = 0;
	return true;
}

void Gui_Reset_CPU(int which)
{
	if (Netplay_Active())
	{
		Gui_Info("Not in netplay", 2500, false);	// 28.12: one CPU at one player: a desync (CPU > Reset is for all)
		return;
	}
	if (!reset_start())
		return;
	switch (which)
	{
	case GUI_RESET_68K:
		Paused = 0;
		main68k_reset();
		if (Genesis_Started) Core_Info("68000 CPU reseted");
		else if (SegaCD_Started) Core_Info("Main 68000 CPU reseted");
		break;
	case GUI_RESET_SUB68K:
		if (SegaCD_Started)
		{
			Paused = 0;
			sub68k_reset();
			Core_Info("Sub 68000 CPU reseted");
		}
		break;
	case GUI_RESET_MSH2:
	case GUI_RESET_SSH2:
		if (_32X_Started)
		{
			Paused = 0;
			SH2_Reset(which == GUI_RESET_MSH2 ? &M_SH2 : &S_SH2, 1);
			Core_Info(which == GUI_RESET_MSH2 ? "Master SH2 reseted" : "Slave SH2 reseted");
		}
		break;
	case GUI_RESET_Z80:
		z80_Reset(&M_Z80);
		Core_Info("CPU Z80 reseted");
		break;
	}
	reset_counters();
	Gui_Update_Menu();
}

// ---------------------------------------------------------------------------------------------------
// Sound

void Gui_Sound_Chip(int which)
{
	const char *on = "", *off = "";
	bool now = false;
	switch (which)
	{
	case GUI_SOUND_Z80: Z80_State ^= 1; now = Z80_State & 1; on = tr("Z80 Enabled"); off = tr("Z80 Disabled"); break;
	case GUI_SOUND_YM2612: now = YM2612_Enable = !YM2612_Enable; on = tr("YM2612 Enabled"); off = tr("YM2612 Disabled"); break;
	case GUI_SOUND_PSG: now = PSG_Enable = !PSG_Enable; on = tr("PSG Enabled"); off = tr("PSG Disabled"); break;
	case GUI_SOUND_DAC: now = DAC_Enable = !DAC_Enable; on = tr("DAC Enabled"); off = tr("DAC Disabled"); break;
	case GUI_SOUND_PCM: now = PCM_Enable = !PCM_Enable; on = tr("PCM Sound Enabled"); off = tr("PCM Sound Disabled"); break;
	case GUI_SOUND_PWM: now = PWM_Enable = !PWM_Enable; on = tr("PWM Sound Enabled"); off = tr("PWM Sound Disabled"); break;
	case GUI_SOUND_CDDA: now = CDDA_Enable = !CDDA_Enable; on = tr("CD Audio Enabled"); off = tr("CD Audio Sound Disabled"); break;
	case GUI_SOUND_CONSOLE_FILTER:	// off
	case GUI_SOUND_FILTER_MD:
	case GUI_SOUND_FILTER_MD2:
	case GUI_SOUND_FILTER_MIN:
		// the console's low-pass on the sound heard (sound_core.c, MiSTer's filters): the sound only
		Sound_Console_Filter = which == GUI_SOUND_FILTER_MD ? 1 : which == GUI_SOUND_FILTER_MD2 ? 2 :
			which == GUI_SOUND_FILTER_MIN ? 3 : 0;
		Core_Info(Sound_Console_Filter == 1 ? tr("Low-pass filter: Mega Drive") : Sound_Console_Filter == 2 ?
			tr("Low-pass filter: Mega Drive 2") : Sound_Console_Filter == 3 ? tr("Low-pass filter: Minimal") :
			tr("Low-pass filter off"));
		Gui_Update_Menu();
		return;
	case GUI_SOUND_DATENMEISTER: now = Datenmeister_Enable = !Datenmeister_Enable; on = tr("DT (Paprium) Enabled"); off = tr("DT (Paprium) Disabled"); break;
	case GUI_SOUND_YM_GENS:
	case GUI_SOUND_YM_YMFM:
	case GUI_SOUND_YM_YMFM_3438:
		// the chip heard (ym_audio.h): the sound only, the emulation stays the same
		YM_Audio_Set_Core(which == GUI_SOUND_YM_GENS ? YM_AUDIO_GENS : which == GUI_SOUND_YM_YMFM ? YM_AUDIO_YMFM :
			YM_AUDIO_YMFM_3438);
		Core_Info(tr_fmt("YM2612 core: %s", which == GUI_SOUND_YM_GENS ? tr("Gens core") :
			which == GUI_SOUND_YM_YMFM ? "ymfm, YM2612" : "ymfm, YM3438").c_str());
		Gui_Update_Menu();
		return;
	}
	Core_Info(now ? on : off);
	Gui_Update_Menu();
}

// Volume Control (VolumeProc): the sliders change the volume at once; Cancel puts it back. Under each slider its
// value in percent (256 = 100%), which takes a number too; a double click on a slider sets it to 100% (27.12)
static Fl_Double_Window *volume_win;
#define VOLUMES 8
static unsigned short volume_before[VOLUMES];
static unsigned short *volumes[VOLUMES] = { &MastVol, &YM2612Vol, &PSGVol, &DACVol, &PCMVol, &CDDAVol, &PWMVol,
	&DatenmeisterVol };
static Fl_Slider *volume_sliders[VOLUMES];
static Fl_Int_Input *volume_inputs[VOLUMES];

static void volume_show(int i)
{
	char t[16];
	snprintf(t, sizeof(t), "%d", (*volumes[i] * 100 + 128) / 256);
	volume_inputs[i]->value(t);
}

static void volume_set(int i, int v)
{
	v = v < 0 ? 0 : v > 256 ? 256 : v;
	*volumes[i] = (unsigned short) v;
	volume_sliders[i]->value(256 - v);
	volume_show(i);
}

// a slider whose double click puts it back to 100%
class Volume_Slider : public Fl_Slider
{
public:
	Volume_Slider(int x, int y, int w, int h) : Fl_Slider(x, y, w, h) {}
	int handle(int e) override
	{
		if (e == FL_PUSH && Fl::event_clicks() > 0)
		{
			volume_set((int) (intptr_t) user_data(), 256);
			return 1;
		}
		return Fl_Slider::handle(e);
	}
};

static void volume_slider(Fl_Widget *w, void *v)
{
	int i = (int) (intptr_t) v;
	*volumes[i] = (unsigned short) (256 - (int) ((Fl_Slider *) w)->value());
	volume_show(i);
}

static void volume_input(Fl_Widget *w, void *v)
{
	int i = (int) (intptr_t) v, p = atoi(((Fl_Int_Input *) w)->value());
	p = p < 0 ? 0 : p > 100 ? 100 : p;
	volume_set(i, (p * 256 + 50) / 100);
}

static void volume_close(Fl_Widget *, void *v)
{
	if (v)	// Cancel
		for (int i = 0; i < VOLUMES; i++)
			*volumes[i] = volume_before[i];
	volume_win->hide();
	Fl::delete_widget(volume_win);
	volume_win = NULL;
}

void Gui_Volume_Control(void)
{
	if (volume_win)
	{
		volume_win->show();
		return;
	}
	static const char *names[VOLUMES] = { "Master", "YM2612", "PSG", "DAC", "PCM", "CDDA", "PWM", "DT (Paprium)" };
	const int W = VOLUMES * 74 + 20, H = 320;
	volume_win = new Fl_Double_Window(W, H, tr("Volume Control"));
	for (int i = 0; i < VOLUMES; i++)
	{
		const int x = 10 + i * 74;
		volume_before[i] = *volumes[i];
		Fl_Slider *s = volume_sliders[i] = new Volume_Slider(x + 24, 14, 26, 200);
		s->type(FL_VERT_NICE_SLIDER);
		s->bounds(0, 256);	// top: the loudest (256), as the trackbars of Gens.exe
		s->step(1);
		int v = *volumes[i] > 256 ? 256 : *volumes[i];
		s->value(256 - v);
		s->callback(volume_slider, (void *) (intptr_t) i);
		s->tooltip(tr("Double click: 100%"));
		Fl_Box *l = new Fl_Box(x, 218, 74, 20, tr(names[i]));
		l->labelsize(12);
		Fl_Int_Input *in = volume_inputs[i] = new Fl_Int_Input(x + 14, 240, 38, 22);
		in->textsize(12);
		in->maximum_size(3);
		in->when(FL_WHEN_ENTER_KEY | FL_WHEN_RELEASE);
		in->callback(volume_input, (void *) (intptr_t) i);
		Fl_Box *pc = new Fl_Box(x + 52, 240, 14, 22, "%");
		pc->labelsize(12);
		pc->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT);
		volume_show(i);
	}
	Fl_Return_Button *ok = new Fl_Return_Button(W - 190, H - 40, 85, 28, "OK");
	ok->callback(volume_close, NULL);
	Fl_Button *cancel = new Fl_Button(W - 95, H - 40, 85, 28, tr("Cancel"));
	cancel->callback(volume_close, (void *) 1);
	volume_win->callback(volume_close, NULL);
	volume_win->end();
	volume_win->show();	// not modal: the emulation goes on, the change is heard at once
	Theme_Window_Shown(volume_win);
}

// ---------------------------------------------------------------------------------------------------
// gens.cfg: the keys Load_Config_Core reads, written back (Save_Config of win32_config.cpp)

void Cpu_Sound_Save_Config(void (*set)(const char *section, const char *key, const char *value))
{
	char v[32];
#define SET_INT(s, k, x) (snprintf(v, sizeof(v), "%d", (int) (x)), set(s, k, v))
	SET_INT("CPU", "Country", Country);
	SET_INT("CPU", "Prefered Country 1", Country_Order[0]);
	SET_INT("CPU", "Prefered Country 2", Country_Order[1]);
	SET_INT("CPU", "Prefered Country 3", Country_Order[2]);
	SET_INT("CPU", "Perfect synchro between main and sub CPU (Sega CD)", SegaCD_Accurate);
	SET_INT("CPU", "68000 Speed", M68K_Speed_Setting);
	SET_INT("CPU", "68000 RAM 2MB", Ram_2MB_Setting);
	SET_INT("CPU", "TMSS", Gens64_TMSS);
	SET_INT("CPU", "Paprium Firmware", Paprium_Use_Firmware);	// 27.12
	SET_INT("Sound", "Z80 State", Z80_State & 1);
	SET_INT("Sound", "YM2612 State", YM2612_Enable);
	SET_INT("Sound", "PSG State", PSG_Enable);
	SET_INT("Sound", "DAC State", DAC_Enable);
	SET_INT("Sound", "PCM State", PCM_Enable);
	SET_INT("Sound", "PWM State", PWM_Enable);
	SET_INT("Sound", "CDDA State", CDDA_Enable);
	SET_INT("Sound", "Datenmeister State", Datenmeister_Enable);	// 27.12
	SET_INT("Sound", "Console Filter", Sound_Console_Filter);
	SET_INT("Sound", "YM2612 Core", YM_Audio_Core);
	SET_INT("Sound", "Master Volume", MastVol);
	SET_INT("Sound", "YM2612 Volume", YM2612Vol);
	SET_INT("Sound", "PSG Volume", PSGVol);
	SET_INT("Sound", "DAC Volume", DACVol);
	SET_INT("Sound", "PCM Volume", PCMVol);
	SET_INT("Sound", "CDDA Volume", CDDAVol);
	SET_INT("Sound", "PWM Volume", PWMVol);
	SET_INT("Sound", "Datenmeister Volume", DatenmeisterVol);
#undef SET_INT
}
