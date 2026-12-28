// gens64: the TAS tools of Gens.exe in gens-fltk (G_main.cpp, G_ddraw.cpp): Slow Mode, Seek to Frame,
// Input Splice, Frame Search, Frame Advance skipping lag frames, Save Backup State; the speed of the
// main loop of fltk_main.cpp asks this file.
// Differences from Gens.exe (marked "gens64"):
// - the messages of Speed Up / Slow Down give the speeds of the menu (Gens.exe showed the next lower one);
// - "Rerecording to frame #N" is shown on Input Splice (Gens.exe showed the name of the movie);
// - a seek to a frame already passed pauses at once (Gens.exe never stopped);
// - "Restore gmv from backup?" at the start copies the whole backup (Gens.exe: only the header).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#undef min
#undef max
#include <string>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Int_Input.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/fl_ask.H>

#include "fltk_gui.h"
#include "core_host.h"
#include "core_state.h"
#include "core_config.h"
#include "gens.h"
#include "io.h"
#include "movie.h"
#include "save.h"
#include "core_frame.h"

#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

extern typeMovie MainMovie;

int SlowDownMode = 0;		// Slow Mode Enabled
int SlowDownSpeed = 1;		// [General] Slow Down Speed: 1 frame in SlowDownSpeed + 1
unsigned int SeekFrame = 0;	// Seek to Frame: the frame to pause at (0: none)
unsigned int SpliceFrame = 0;	// Input Splice: the frame saved from (0: none)
static char SpliceMovie[1024];
static std::string splice_temp;	// [Splice] TempFile: the input from SpliceFrame on
bool frameadvSkipLag = false;	// [Input] Frame Adv. - Skip Lag
bool frameadvSkipLagForceDisable = false;	// while Lua scripts run (Lua calls twice per frame advance)

static const int slow_speeds[] = { 1, 2, 3, 4, 5, 9, 15, 31 };

int Tas_Slow_Percent(int speed)
{
	return 100 / (speed + 1);
}

static void slow_info(void)
{
	char s[16];
	if (!SlowDownMode)
		strcpy(s, "100%");
	else
		snprintf(s, sizeof(s), "%d%%", Tas_Slow_Percent(SlowDownSpeed));
	Gui_Info(s, 4000, true);
}

// ---- the prompt (IDD_PROMPT): two lines and a number ----

static bool prompt_number(const char *title, const char *line1, const char *line2, unsigned int &value)
{
	Fl_Double_Window w(380, 130, title);
	Fl_Box t1(10, 8, 360, 20, line1);
	t1.align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	Fl_Box t2(10, 28, 360, 20, line2);
	t2.align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	Fl_Int_Input in(10, 56, 360, 26);
	Fl_Return_Button ok(200, 94, 80, 26, "OK");
	Fl_Button cancel(290, 94, 80, 26, tr("Cancel"));
	w.end();
	w.set_modal();
	int result = 0;
	ok.callback([](Fl_Widget *b, void *v) { *(int *) v = 1; b->window()->hide(); }, &result);
	cancel.callback([](Fl_Widget *b, void *) { b->window()->hide(); });
	Fl_Window *main = Fl::first_window();
	while (main && main->modal())
		main = Fl::next_window(main);
	if (main)
		w.position(main->x() + 20, main->y() + 40);
	Sound_Out_Clear();
	w.show();
	in.take_focus();
	while (w.shown())
		Fl::wait();
	if (!result)
		return false;
	value = (unsigned int) strtoul(in.value(), NULL, 10);
	return true;
}

// ---- Seek to Frame ----

static void seek_frame(void)
{
	if (SeekFrame)
	{
		SeekFrame = 0;
		MustUpdateMenu = 1;
		Gui_Info("Seek Cancelled", 4000, true);
		return;
	}
	unsigned int f;
	// 27.12: the current frame shown; works without a movie too (the frame counter of the game); a frame
	// already passed while a movie plays: it plays again from its beginning (before, a seek back paused
	// at once and seemed to do nothing)
	std::string now = tr_fmt("Current frame: %u", FrameCount);
	if (!prompt_number(tr("Seek to Frame"), tr("Enter the frame you wish to seek to."), now.c_str(), f) || !f)
		return;
	if (f <= FrameCount)
	{
		if (MainMovie.File && MainMovie.Status == MOVIE_PLAYING)
			Gui_Command(GUI_WATCH_FROM_BEGINNING);
		else
		{
			Gui_Info(tr_fmt("Frame %u has passed already", f).c_str(), 4000, true);
			return;
		}
	}
	Paused = 0;	// a seek from the pause runs at once
	SeekFrame = f;
	char s[64];
	snprintf(s, sizeof(s), tr("Seeking to frame %u"), SeekFrame);
	Gui_Info(s, 4000, true);
	MustUpdateMenu = 1;
}

void Tas_Seek_Cancel(void)	// a change of the frame skip (Set_Frame_Skip)
{
	if (SeekFrame)
		Gui_Info("Seek Cancelled", 4000, true);
	if (SeekFrame)
		MustUpdateMenu = 1;
	SeekFrame = 0;
}

// before a frame of the main loop (Update_Emulation): how the seek runs it; arriving pauses after it
int Tas_Seek_Mode(void)
{
	if (!SeekFrame)
		return SEEK_NONE;
	int mode;
	if (FrameCount + 5000 < SeekFrame)
		mode = SEEK_FAR;	// no waiting, 1 frame of 11 drawn
	else if (FrameCount + 100 < SeekFrame)
		mode = SEEK_NEAR;	// no waiting, every frame drawn
	else
		mode = SEEK_NONE;	// as usual
	if (FrameCount + 1 >= SeekFrame)	// gens64: also when already past
	{
		Paused = 1;
		SeekFrame = 0;
		Gui_Info("Seek complete. Paused", 4000, true);
		Sound_Out_Clear();
		MustUpdateMenu = 1;
	}
	return mode;
}

// ---- Input Splice ----

static void splice_config_now(void)
{
	char frame[16];
	snprintf(frame, sizeof(frame), "%u", SpliceFrame);
	Gui_Config_Set_Now("Splice", "SpliceMovie", SpliceMovie);
	Gui_Config_Set_Now("Splice", "SpliceFrame", frame);
	Gui_Config_Set_Now("Splice", "TempFile", splice_temp.c_str());
}

// the end of a splice: the input saved goes back after the frames recorded since (DoMovieSplice)
static void do_movie_splice(void)
{
	FILE *t = fopen(splice_temp.c_str(), "r+b");
	if (!t)
	{
		fl_alert(tr("Error opening temporary file"));
		return;
	}
	fseek(t, 0, SEEK_END);
	long size = ftell(t);
	fseek(MainMovie.File, (MainMovie.LastFrame * 3) + 64, SEEK_SET);
	char *buf = (char *) malloc(size > 0 ? size : 1);
	fseek(t, 0, SEEK_SET);
	size_t n = fread(buf, 1, size, t);
	fwrite(buf, 1, n, MainMovie.File);
	free(buf);
	if (MainMovie.Status == MOVIE_RECORDING)
		Gui_Info("Movie successfully spliced. Resuming playback from now.", 4000, true);
	else
		Gui_Info("Movie successfully spliced.", 4000, true);
	MainMovie.Status = MOVIE_PLAYING;
	fseek(MainMovie.File, 0, SEEK_END);
	MainMovie.LastFrame = (ftell(MainMovie.File) - 64) / 3;
	SpliceFrame = 0;
	SpliceMovie[0] = 0;
	fclose(t);
	remove(splice_temp.c_str());
	splice_temp.clear();
	splice_config_now();
	MustUpdateMenu = 1;
}

// the start of a splice: the input from the frame on is saved to a temporary file (PromptSpliceFrameProc)
static void start_splice(void)
{
	unsigned int f;
	if (!prompt_number(tr("Input Splice"), tr("Enter the frame you wish to rerecord to."),
		tr("When finished, use Tools->Movie->Input Splice."), f))
		return;
	char name[1100];
	snprintf(name, sizeof(name), "%sGMtmp%u_%u", Gens_Path, (unsigned) getpid(), (unsigned) time(NULL));
	FILE *t = fopen(name, "w+b");
	if (!t)
	{
		fl_alert(tr("Error creating temporary file!\nOperation canceled"));
		return;
	}
	splice_temp = name;
	SpliceFrame = f;
	fseek(MainMovie.File, 0, SEEK_END);
	long size = ftell(MainMovie.File);
	fseek(MainMovie.File, ((SpliceFrame - 1) * 3) + 64, SEEK_SET);
	size -= ftell(MainMovie.File);
	if (size > 0)
	{
		char *buf = (char *) malloc(size);
		size_t n = fread(buf, 1, size, MainMovie.File);
		fwrite(buf, 1, n, t);
		free(buf);
	}
	fclose(t);
	// a backup of the movie: <name>.spl.gmv
	{
		char keep[1024];
		strncpy(keep, MainMovie.FileName, sizeof(keep) - 1);
		keep[sizeof(keep) - 1] = 0;
		size_t len = strlen(MainMovie.FileName);
		if (len >= 3)
		{
			MainMovie.FileName[len - 3] = 0;
			strcat(MainMovie.FileName, "spl.gmv");
			BackupMovieFile(&MainMovie);
		}
		strcpy(MainMovie.FileName, keep);
	}
	char s[64];
	snprintf(s, sizeof(s), tr("Rerecording to frame #%u"), SpliceFrame);	// gens64: was the name of the movie
	Gui_Info(s, 4000, true);
	strncpy(SpliceMovie, MainMovie.FileName, sizeof(SpliceMovie) - 1);
	SpliceMovie[sizeof(SpliceMovie) - 1] = 0;
	for (char *p = SpliceMovie; *p; p++)
		if (*p == '|')
			*p = '_';
	splice_config_now();
	MustUpdateMenu = 1;
}

static void input_splice(void)
{
	if (SpliceFrame)
	{
		if (MainMovie.File)
			do_movie_splice();
	}
	else if (MainMovie.File)
		start_splice();
}

// ---- Frame Search (ID_FRAME_SEARCH_*): the same input held for more and more frames from a start ----

static unsigned char *fs_start, *fs_end;
static long long fs_initial_input, fs_final_input;

static bool state_buffers(void)
{
	if (!fs_start)
		fs_start = (unsigned char *) malloc(MAX_STATE_FILE_LENGTH);
	if (!fs_end)
		fs_end = (unsigned char *) malloc(MAX_STATE_FILE_LENGTH);
	return fs_start && fs_end;
}

static void emulate_one(void)	// Update_Emulation_One
{
	Core_Emulate_Frame(1);
	Sound_Out_Frame(Sound_Out_Active());
	Gui_Redraw_Screen();
}

static bool frame_search_allowed(void)
{
	return Game && !(MainMovie.File && MainMovie.Status == MOVIE_PLAYING) && state_buffers();
}

static void frame_search_info(void)
{
	char s[32];
	snprintf(s, sizeof(s), tr("%d frame search"), frameSearchFrames);
	Gui_Info(s, 4000, true);
}

// one more frame: the input of the start one frame longer, then the frame with the input of now
static void frame_search_next(void)
{
	if (!frame_search_allowed())
		return;
	frameSearchFrames++;
	frame_search_info();
	if (frameSearchFrames == 0)
	{
		fs_initial_input = Input_Last_Condensed();
		Save_State_To_Buffer(fs_start);
	}
	else
	{
		Load_State_From_Buffer(fs_end);
		Input_Set_Next_Condensed(fs_initial_input, ~0LL);
		emulate_one();
	}
	Save_State_To_Buffer(fs_end);
	emulate_one();
	fs_final_input = Input_Last_Condensed();
	frameSearchInitialized = true;
	Paused = 0;
}

static void frame_search_prev(void)
{
	if (frameSearchFrames <= 0 || !frame_search_allowed())
		return;
	frameSearchFrames--;
	frame_search_info();
	Load_State_From_Buffer(fs_start);
	if (MainMovie.File && MainMovie.Status == MOVIE_RECORDING)
		MainMovie.NbRerecords++;
	for (int i = 0; i < frameSearchFrames; i++)
	{
		Input_Set_Next_Condensed(fs_initial_input, ~0LL);
		Core_Emulate_Frame(0);
		Sound_Out_Frame(false);
	}
	Save_State_To_Buffer(fs_end);
	emulate_one();
	fs_final_input = Input_Last_Condensed();
	Paused = 0;
}

// the result: the frames of the start input, then one with the last input; paused
static void frame_search_end(void)
{
	if (!frameSearchInitialized || !frame_search_allowed())
		return;
	Gui_Info("Frame search result", 4000, true);
	Load_State_From_Buffer(fs_end);
	if (MainMovie.File && MainMovie.Status == MOVIE_RECORDING)
		MainMovie.NbRerecords++;
	Input_Set_Next_Condensed(fs_final_input, ~0LL);
	emulate_one();
	Paused = 1;
	frameSearchFrames = -1;
	Sound_Out_Clear();
}

// ---- Frame Advance skipping lag frames ([Input] Frame Adv. - Skip Lag) ----

static unsigned char *rewind_state[2];
static long long rewind_input[2] = { ~0LL, ~0LL };
static int rewind_index = 0;

bool Tas_Skip_Lag_Enabled(void)
{
	return frameadvSkipLag && !frameadvSkipLagForceDisable;
}

// before a frame advanced by the key: the state and input to go back to
void Tas_Skip_Lag_Save(void)
{
	for (int i = 0; i < 2; i++)
		if (!rewind_state[i] && !(rewind_state[i] = (unsigned char *) malloc(MAX_STATE_FILE_LENGTH)))
			return;
	rewind_input[rewind_index % 2] = Input_Last_Condensed();
	Save_State_To_Buffer(rewind_state[rewind_index++ % 2]);
	frameadvSkipLag_Rewind_State_Buffer_Valid = true;
}

// one pass of the main loop while lag frames are skipped (G_main.cpp: "perform lag skip checking")
void Tas_Skip_Lag_Step(void)
{
	if (FrameCount == 0 || !frameadvSkipLag_Rewind_State_Buffer_Valid)
	{
		// the game or movie was reset or reloaded
		Paused = 1;
		skipLagNow = false;
		frameadvSkipLag_Rewind_State_Buffer_Valid = false;
		return;
	}
	rewind_input[rewind_index % 2] = Input_Last_Condensed();
	// the input accepted first for all the lag frames skipped (the input display changes once)
	Input_Set_Next_Condensed(rewind_input[rewind_index % 2], ~0LL);
	Save_State_To_Buffer(rewind_state[rewind_index++ % 2]);
	frameadvSkipLag_Rewind_State_Buffer_Valid = true;

	bool lag_before = Lag_Frame != 0;
	if (lag_before)
	{
		Do_VDP_Refresh();	// better than nothing for showing the frames skipped
		Gui_Redraw_Screen();
	}
	Core_Emulate_Frame(0);
	Sound_Out_Frame(lag_before && Sound_Out_Active());	// disableSound2
	if (Lag_Frame)
		return;	// the frame ignored the input: on
	// the next frame takes input: the last frame again, drawn, with the same input as before
	Load_State_From_Buffer(rewind_state[rewind_index % 2]);
	Input_Set_Next_Condensed(rewind_input[(rewind_index + 1) % 2], ~0LL);
	emulate_one();
	Paused = 1;
	skipLagNow = false;
	frameadvSkipLag_Rewind_State_Buffer_Valid = false;
}

// ---- commands, configuration ----

void Gui_Tas_Command(int command)
{
	if (command >= GUI_SLOW_SPEED_FIRST && command < GUI_SLOW_SPEED_FIRST + 32)
	{
		SlowDownSpeed = command - GUI_SLOW_SPEED_FIRST;
		Gui_Update_Menu();
		return;
	}
	switch (command)
	{
	case GUI_SLOW_MODE:
		SlowDownMode = !SlowDownMode;
		break;
	case GUI_SLOW_SPEED_UP:
		if (SlowDownSpeed == 1 || SlowDownMode == 0)
			SlowDownMode = 0;
		else
		{
			SlowDownMode = 1;
			if (SlowDownSpeed <= 5)
				SlowDownSpeed--;
			else if (SlowDownSpeed == 9)
				SlowDownSpeed = 5;
			else if (SlowDownSpeed == 15)
				SlowDownSpeed = 9;
			else if (SlowDownSpeed == 31)
				SlowDownSpeed = 15;
		}
		slow_info();
		break;
	case GUI_SLOW_SPEED_DOWN:
		if (SlowDownMode)
		{
			if (SlowDownSpeed < 5)
				SlowDownSpeed++;
			else if (SlowDownSpeed == 5)
				SlowDownSpeed = 9;
			else if (SlowDownSpeed == 9)
				SlowDownSpeed = 15;
			else if (SlowDownSpeed == 15)
				SlowDownSpeed = 31;
		}
		SlowDownMode = 1;
		slow_info();
		break;
	case GUI_SPLICE: input_splice(); break;
	case GUI_SEEK_FRAME: seek_frame(); break;
	// the frames of a search are tried and taken back: not in a video being recorded
	case GUI_FRAME_SEARCH_NEXT: Record_Hold(true); frame_search_next(); Record_Hold(false); break;
	case GUI_FRAME_SEARCH_PREV: Record_Hold(true); frame_search_prev(); Record_Hold(false); break;
	case GUI_FRAME_SEARCH_END: Record_Hold(true); frame_search_end(); Record_Hold(false); break;
	}
	Gui_Update_Menu();
}

void Tas_Load_Config(void)
{
	SlowDownSpeed = Ini_Get_Int("General", "Slow Down Speed", 1);
	bool known = false;
	for (int s : slow_speeds)
		known |= s == SlowDownSpeed;
	if (!known)
		SlowDownSpeed = 1;
	frameadvSkipLag = Ini_Get_Int("Input", "Frame Adv. - Skip Lag", 0) != 0;
	Ini_Get_String("Splice", "SpliceMovie", "", SpliceMovie, sizeof(SpliceMovie));
	SpliceFrame = (unsigned int) Ini_Get_Int("Splice", "SpliceFrame", 0);
	char temp[1024];
	Ini_Get_String("Splice", "TempFile", "", temp, sizeof(temp));
	splice_temp = temp;
}

void Tas_Save_Config(void (*set)(const char *section, const char *key, const char *value))
{
	char s[16];
	snprintf(s, sizeof(s), "%d", SlowDownSpeed);
	set("General", "Slow Down Speed", s);
	set("Input", "Frame Adv. - Skip Lag", frameadvSkipLag ? "1" : "0");
	snprintf(s, sizeof(s), "%u", SpliceFrame);
	set("Splice", "SpliceMovie", SpliceMovie);
	set("Splice", "SpliceFrame", s);
	set("Splice", "TempFile", splice_temp.c_str());
}

// at the start: a splice not finished in the last session (Load_Config of Gens.exe)
void Tas_Startup(void)
{
	if (!SpliceFrame)
		return;
	char q[1400];
	snprintf(q, sizeof(q), tr("Incomplete splice session detected for %s.\nDo you wish to continue this session?\n"
		"(Warning: If you do not restore the session, it will be permanently discarded.)"), SpliceMovie);
	if (fl_choice("%s", tr("No"), tr("Yes"), NULL, q) == 1)
	{
		char s[1100];
		snprintf(s, sizeof(s), tr("%s splice session restored"), SpliceMovie);
		Gui_Info(s, 4000, true);
		return;
	}
	if (fl_choice(tr("Restore gmv from backup?"), tr("No"), tr("Yes"), NULL) == 1)
	{
		char backup[1100];
		strcpy(backup, SpliceMovie);
		size_t len = strlen(backup);
		if (len >= 3)
			backup[len - 3] = 0;
		strcat(backup, "spl.gmv");
		MainMovie.File = fopen(backup, "rb");
		if (!MainMovie.File)
			fl_alert(tr("Error opening movie backup."));
		else
		{
			// gens64: the length of the backup (Gens.exe copied LastFrame = 0 frames: the header only)
			fseek(MainMovie.File, 0, SEEK_END);
			long size = ftell(MainMovie.File);
			MainMovie.LastFrame = size > 64 ? (unsigned int) ((size - 64) / 3) : 0;
			strcpy(MainMovie.FileName, SpliceMovie);
			BackupMovieFile(&MainMovie);
			MainMovie.LastFrame = 0;
			MainMovie.FileName[0] = 0;
			fclose(MainMovie.File);
			MainMovie.File = NULL;
			remove(backup);
		}
	}
	if (!splice_temp.empty())
		remove(splice_temp.c_str());
	splice_temp.clear();
	SpliceFrame = 0;
	SpliceMovie[0] = 0;
	splice_config_now();
}
