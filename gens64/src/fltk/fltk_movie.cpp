// gens64: the movies in gens-fltk (stage 3, docs/architecture.md): the Play Movie and Record Movie dialogs
// and the commands of Gens.exe (G_main.cpp: GensPlayMovie, PlayMovieProc, ID_RECORD_MOVIE and
// RecordMovieProc, ID_RESUME_RECORD, ID_STOP_MOVIE, ID_PLAY_FROM_START, ID_TOGGLE_MOVIE_READONLY, the
// tracks, ID_LAG_RESET), with the same logic; the frame and lag counters and the input display over the
// picture (DrawInformationOnTheScreen of G_ddraw.cpp: the same places and colours, drawn with FLTK).
// Loading and starting a movie is the core's (movie.cpp, movie_play.cpp).
#include <stdio.h>
#include "megasd_cd.h"	// gens64 (25.12)
#include <string.h>
#include <string>
#include <vector>
#include <ctype.h>
#include <strings.h>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Round_Button.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/fl_ask.H>
#include <FL/fl_draw.H>

#include "fltk_gui.h"
#include "gens.h"
#include "core_state.h"
#include "core_host.h"
#include "movie.h"
#include "movie_play.h"
#include "hashlog.h"
#include "save.h"
#include "Rom.h"
#include "io.h"
#include "vdp_io.h"
#include "vdp_rend.h"
#include "Cd_sys.h"
#include "pcm.h"
#include "Mem_M68k.h"

extern "C" void Gens64_Clear_SRAM(void);	// Mem_M68k_asm.c
extern "C" int g_dontResetAudioCache;		// cd_file.c
extern char track;				// movie.cpp: the players being recorded (TRACK1 | TRACK2 | TRACK3)
extern unsigned char SRAM[];

// [Options] of gens.cfg (fltk_config.cpp)
int FrameCounterEnabled = 0, FrameCounterFrames = 1, FrameCounterPosition = FRAME_COUNTER_TOP_LEFT;
int LagCounterEnabled = 0, LagCounterFrames = 1, ShowInputEnabled = 0;

static int record_canceled;

// ---------------------------------------------------------------------------------------------------
// small helpers for the dialogs

static bool choose_file(char *name, const char *dir, const char *title, const char *filter, bool save)
{
	Fl_Native_File_Chooser fc;
	fc.title(title);
	fc.type(save ? Fl_Native_File_Chooser::BROWSE_SAVE_FILE : Fl_Native_File_Chooser::BROWSE_FILE);
	fc.filter(tr_filter(filter).c_str());
	if (save)
		fc.options(Fl_Native_File_Chooser::SAVEAS_CONFIRM | Fl_Native_File_Chooser::USE_FILTER_EXT);
	Gui_Chooser_Start(fc, dir, name);
	if (fc.show() != 0)
		return false;
	strncpy(name, fc.filename(), 1023);
	name[1023] = 0;
	return true;
}

// a label that keeps its own copy of the text
static void set_text(Fl_Widget *w, const char *text) { w->copy_label(text); w->redraw(); }

static const char *buttons(int config)
{
	return config == 3 ? tr("3 BUTTONS") : config == 6 ? tr("6 BUTTONS") : tr("UNKNOWN");
}

// runs a dialog window until it is hidden
static void run_modal(Fl_Window *w)
{
	w->set_modal();
	w->show();
	Theme_Window_Shown(w);
	while (w->shown())
		Fl::wait();
}

// ---------------------------------------------------------------------------------------------------
// Play Movie (PlayMovieProc)

struct Play_Dialog
{
	Fl_Double_Window *win;
	Fl_Input *movie, *state;
	Fl_Box *frames, *rerecords, *length, *vfresh, *version, *comment, *con1, *con2, *con_warning,
		*state_req, *players3, *state_frame, *state_warning;
	Fl_Round_Button *from_start, *from_state;
	Fl_Check_Button *read_only, *clear_sram;
	Fl_Return_Button *play;
	Fl_Button *resume, *cancel;
	int result;	// 0 cancelled, 1 play, 2 resume record
};

static void play_state_changed(Fl_Widget *, void *v);

// 28.12: the savestate of a movie: its own name with .gst (name.gmv -> name.gst)
static std::string movie_state_name(const char *gmv)
{
	std::string n = gmv;
	size_t l = n.size();
	if (l > 4 && !strcasecmp(n.c_str() + l - 4, ".gmv"))
		n.resize(l - 4);
	return n + ".gst";
}
static bool exists(const std::string &f)
{
	FILE *x = fopen(f.c_str(), "rb");
	if (x)
		fclose(x);
	return x != NULL;
}

static void play_update_buttons(Play_Dialog *d)
{
	bool ok = SubMovie.Ok && (!SubMovie.UseState || SubMovie.StateOk) && (!SubMovie.StateRequired || SubMovie.StateOk);
	if (ok) d->play->activate(); else d->play->deactivate();
	if (!SubMovie.ReadOnly && SubMovie.Ok && SubMovie.UseState && SubMovie.StateOk)
		d->resume->activate();
	else
		d->resume->deactivate();
}

static void play_movie_changed(Fl_Widget *, void *v)
{
	Play_Dialog *d = (Play_Dialog *) v;
	char filename[1024], header[16], text[1100];
	strncpy(filename, d->movie->value(), 1023);
	filename[1023] = 0;
	int gmiRV = LoadSubMovie(filename);
	memcpy(header, SubMovie.Header, 16);
	header[15] = 0;

	sprintf(text, "%u", SubMovie.LastFrame);
	set_text(d->frames, text);
	sprintf(text, "%u", SubMovie.NbRerecords);
	set_text(d->rerecords, text);
	if (SubMovie.Vfreq)
		sprintf(text, "%u:%07.4f", SubMovie.LastFrame / 50 / 60, (SubMovie.LastFrame % 3000) / 50.0);
	else
		sprintf(text, "%u:%07.4f", SubMovie.LastFrame / 60 / 60, (SubMovie.LastFrame % 3600) / 60.0);
	set_text(d->length, text);
	set_text(d->vfresh, !SubMovie.Ok ? "0" : SubMovie.Vfreq ? "50" : "60");
	set_text(d->version, SubMovie.Header);
	set_text(d->comment, SubMovie.Note);
	sprintf(text, tr("%s (now %s)"), buttons(SubMovie.PlayerConfig[0]), (Controller_1_Type & 1) ? tr("6 BUTTONS") : tr("3 BUTTONS"));
	set_text(d->con1, text);
	sprintf(text, tr("%s (now %s)"), buttons(SubMovie.PlayerConfig[1]), (Controller_2_Type & 1) ? tr("6 BUTTONS") : tr("3 BUTTONS"));
	set_text(d->con2, text);
	const char *warning = "";
	if (SubMovie.Ok && ((SubMovie.PlayerConfig[0] != 3 && SubMovie.PlayerConfig[0] != 6)
		|| (SubMovie.PlayerConfig[1] != 3 && SubMovie.PlayerConfig[1] != 6)))
		warning = tr("Warning: Controller settings cannot be loaded from movie.");
	else if (SubMovie.Ok && (SubMovie.PlayerConfig[0] != (int) ((Controller_1_Type & 1) + 1) * 3
		|| SubMovie.PlayerConfig[1] != (int) ((Controller_2_Type & 1) + 1) * 3))
		warning = tr("Controller settings will be loaded from movie.");
	set_text(d->con_warning, warning);
	set_text(d->state_req, SubMovie.StateRequired ? tr("Savestate required !") : "");
	// 28.12: the movie's own savestate (name.gst, or name[GMV].gst of the older ones) chosen by itself
	if (SubMovie.Ok && SubMovie.StateRequired)
	{
		std::string st = movie_state_name(filename), old = st.substr(0, st.size() - 4) + "[GMV].gst";
		const char *pick = exists(st) ? st.c_str() : exists(old) ? old.c_str() : NULL;
		if (pick && strcmp(d->state->value(), pick))
		{
			d->state->value(pick);
			play_state_changed(NULL, d);
		}
	}
	set_text(d->players3, SubMovie.TriplePlayerHack ? tr("3 players movie.  Configure controllers with Teamplay and 3 buttons setting") : "");

	if (!(SubMovie.Ok && (!SubMovie.UseState || SubMovie.StateOk) && (!SubMovie.StateRequired || SubMovie.StateOk)))
	{
		PutSubMovieErrorInStr_Tmp(gmiRV, filename, header);
		set_text(d->comment, Str_Tmp);
	}
	if (SubMovie.Ok)
	{
		if (Def_Read_Only && SubMovie.ReadOnly == 0)
			SubMovie.ReadOnly = 1;	// "Movie Default Read Only"
		d->read_only->value(SubMovie.ReadOnly ? 1 : 0);
		d->clear_sram->value(SubMovie.ClearSRAM ? 1 : 0);
	}
	play_update_buttons(d);
}

static void play_use_state(Play_Dialog *d, bool use)
{
	d->from_start->value(!use);
	d->from_state->value(use);
	SubMovie.UseState = use;
	if (use) d->clear_sram->deactivate(); else d->clear_sram->activate();
	play_update_buttons(d);
}

static void play_state_changed(Fl_Widget *, void *v)
{
	Play_Dialog *d = (Play_Dialog *) v;
	char name[1024];
	strncpy(name, d->state->value(), 1023);
	name[1023] = 0;
	GetStateInfo(name, &SubMovie);
	if (SubMovie.StateOk)
	{
		char text[32];
		sprintf(text, "%u", SubMovie.StateFrame);
		set_text(d->state_frame, text);
		if (SubMovie.StateFrame > SubMovie.LastFrame)
		{
			set_text(d->state_warning, tr("Warning: The savestate is after the end of the movie"));
			SubMovie.StateOk = 0;
		}
		else
			set_text(d->state_warning, "");
	}
	else
		set_text(d->state_warning, tr("Warning: Invalid save state"));
	play_use_state(d, true);
}

static void play_browse_movie(Fl_Widget *, void *v)
{
	Play_Dialog *d = (Play_Dialog *) v;
	char name[1024];
	strncpy(name, d->movie->value(), 1023);
	name[1023] = 0;
	if (choose_file(name, Movie_Dir, tr("Load Movie"), "GENs Movie\t*.gmv\nAll Files\t*", false))
	{
		d->movie->value(name);
		play_movie_changed(NULL, d);
	}
}

static void play_browse_state(Fl_Widget *, void *v)
{
	Play_Dialog *d = (Play_Dialog *) v;
	char name[1024];
	strncpy(name, d->state->value(), 1023);
	name[1023] = 0;
	if (choose_file(name, Movie_Dir, tr("Load state"), "State Files\t*.{gs0,gs1,gs2,gs3,gs4,gs5,gs6,gs7,gs8,gs9,gst}\nAll Files\t*", false))
	{
		d->state->value(name);
		play_state_changed(NULL, d);
	}
}

static void play_close(Play_Dialog *d, int result) { d->result = result; d->win->hide(); }
static void cb_play_ok(Fl_Widget *, void *v) { play_close((Play_Dialog *) v, 1); }
static void cb_play_resume(Fl_Widget *, void *v) { play_close((Play_Dialog *) v, 2); }
static void cb_play_cancel(Fl_Widget *, void *v) { play_close((Play_Dialog *) v, 0); }
static void cb_play_start(Fl_Widget *, void *v) { play_use_state((Play_Dialog *) v, false); }
static void cb_play_state(Fl_Widget *, void *v) { play_use_state((Play_Dialog *) v, true); }
static void cb_play_ro(Fl_Widget *w, void *v)
{
	SubMovie.ReadOnly = ((Fl_Check_Button *) w)->value();
	play_update_buttons((Play_Dialog *) v);
}
static void cb_play_sram(Fl_Widget *w, void *) { SubMovie.ClearSRAM = ((Fl_Check_Button *) w)->value() != 0; }

static Fl_Box *field(int x, int y, int w, const char *name, int name_w = 110)
{
	Fl_Box *n = new Fl_Box(x, y, name_w, 20, name);
	n->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
	Fl_Box *v = new Fl_Box(x + name_w, y, w - name_w, 20);
	v->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
	return v;
}

// 0 cancelled, 1 play SubMovie, 2 resume record from its savestate
static const char *dialog_movie;	// 28.12: the movie the window opens with (Gui_Play_Movie_Dialog)

static int play_movie_dialog(void)
{
	Play_Dialog d;
	InitMovie(&SubMovie);
	d.win = new Fl_Double_Window(620, 420, tr("Play Movie"));	// room for the Russian texts
	d.movie = new Fl_Input(110, 10, 390, 24, tr("Movie:"));
	d.movie->when(FL_WHEN_CHANGED);
	d.movie->callback(play_movie_changed, &d);
	(new Fl_Button(510, 10, 100, 24, tr("Browse...")))->callback(play_browse_movie, &d);

	d.frames = field(10, 44, 290, tr("Frames:"));
	d.length = field(320, 44, 290, tr("Length:"));
	d.rerecords = field(10, 66, 290, tr("Rerecords:"));
	d.vfresh = field(320, 66, 290, tr("Refresh (Hz):"));
	d.version = field(10, 88, 600, tr("Version:"));
	d.comment = field(10, 110, 600, tr("Comment:"));
	d.con1 = field(10, 140, 600, tr("Controller 1:"));
	d.con2 = field(10, 162, 600, tr("Controller 2:"));
	d.con_warning = field(10, 184, 600, "", 0);
	d.state_req = field(10, 206, 600, "", 0);
	d.state_req->labelcolor(FL_RED);
	d.players3 = field(10, 228, 600, "", 0);

	d.from_start = new Fl_Round_Button(10, 258, 250, 22, tr("Play from start"));
	d.from_start->type(FL_RADIO_BUTTON);
	d.from_start->callback(cb_play_start, &d);
	d.from_state = new Fl_Round_Button(10, 282, 190, 22, tr("Play from savestate:"));
	d.from_state->type(FL_RADIO_BUTTON);
	d.from_state->callback(cb_play_state, &d);
	d.state = new Fl_Input(200, 281, 300, 24);
	d.state->when(FL_WHEN_CHANGED);
	d.state->callback(play_state_changed, &d);
	(new Fl_Button(510, 281, 100, 24, tr("Browse...")))->callback(play_browse_state, &d);
	d.state_frame = field(30, 308, 280, tr("State frame:"), 140);
	d.state_warning = field(320, 308, 290, "", 0);

	d.read_only = new Fl_Check_Button(10, 340, 160, 22, tr("Read-only"));
	d.read_only->callback(cb_play_ro, &d);
	d.clear_sram = new Fl_Check_Button(180, 340, 250, 22, tr("Clear SRAM / BRAM"));
	d.clear_sram->callback(cb_play_sram, &d);

	d.play = new Fl_Return_Button(150, 380, 150, 28, tr("Play"));
	d.play->callback(cb_play_ok, &d);
	d.resume = new Fl_Button(310, 380, 190, 28, tr("Resume Record"));
	d.resume->callback(cb_play_resume, &d);
	d.cancel = new Fl_Button(510, 380, 100, 28, tr("Cancel"));
	d.cancel->callback(cb_play_cancel, &d);
	d.win->callback(cb_play_cancel, &d);
	d.win->end();

	// WM_INITDIALOG: play from start, not read-only, clear SRAM; the movie of the ROM by default
	d.from_start->value(1);
	d.clear_sram->value(1);
	SubMovie.ClearSRAM = true;
	char name[1100];
	if (dialog_movie)
		snprintf(name, sizeof(name), "%s", dialog_movie);
	else
		snprintf(name, sizeof(name), "%s%s.gmv", Movie_Dir, Rom_Name);
	d.movie->value(name);
	play_movie_changed(NULL, &d);
	d.result = 0;
	run_modal(d.win);
	int result = d.result;
	delete d.win;
	return result;
}

// ---------------------------------------------------------------------------------------------------
// the commands

// the questions of GensPlayMovie / ID_RECORD_MOVIE about the Sega CD; false: cancelled
static bool sega_cd_checks(bool recording)
{
	if (!SegaCD_Started)
		return true;
	if (!PCM_Enable)
	{
		int a = fl_choice(tr("Your \"PCM Audio\" option is off!\nThis could cause desyncs.\nWould you like to turn it on now?"),
			tr("Cancel"), tr("Yes"), tr("No"));
		if (a == 0) { MainMovie.Status = 0; return false; }
		if (a == 1) PCM_Enable = 1;
	}
	if (!SegaCD_Accurate)
	{
		int a = fl_choice(tr("Your \"Perfect SegaCD CPU Synchro\" option is off!\nThis could cause desyncs.\nWould you like to turn it on now?"),
			tr("Cancel"), tr("Yes"), tr("No"));
		if (a == 0) { MainMovie.Status = 0; return false; }
		if (a == 1) SegaCD_Accurate = 1;
	}
	if (SCD.TOC.Last_Track == 1)
	{
		int a = fl_choice(recording
			? tr("You are missing the audio tracks for this game.\nThis could prevent other people from being able to watch your movie with audio.\nPlease ignore this message if you know this game does not use any CD audio.")
			: tr("You are missing the audio tracks for this game.\nThis could cause desyncs.\nPlease ignore this message if you know this game does not use any CD audio."),
			tr("Cancel"), "OK", NULL);
		if (a == 0) { MainMovie.Status = 0; return false; }
	}
	return true;
}

// GensPlayMovie: filename NULL = the dialog; silent: no questions (the command line); NULL = playing
const char *Gui_Play_Movie(const char *filename, bool silent)
{
	if (!Game && Gui_Open_Rom(NULL) <= 0)
		return tr("no ROM");
	if (MainMovie.Status == MOVIE_RECORDING && MainMovie.File)
		WriteMovieHeader(&MainMovie);	// the dialog shows the movie being recorded with its true header

	Sound_Out_Clear();
	if (!filename)
	{
		int r = play_movie_dialog();
		if (r == 0)
			return "user cancelled";
		if (r == 2)
		{
			// IDC_BUTTON_RESUME_RECORD
			if (SubMovie.Ok)
			{
				if (MainMovie.Status)
					CloseMovieFile(&MainMovie);
				MainMovie.Status = 0;
				CopyMovie(&SubMovie, &MainMovie);
				MainMovie.Status = MOVIE_RECORDING;
				PlayMovieCanceled = 0;
			}
		}
		else
			PlaySubMovie();
		if (PlayMovieCanceled)
			return "user cancelled";
	}
	else
	{
		const char *error = Core_Play_Movie(filename);
		if (error)
			return error;
	}
	if (!silent && !sega_cd_checks(false))
		return "user cancelled";
	BeginMoviePlayback();
	Gui_Update_Menu();
	Gui_Redraw_Screen();
	return NULL;
}

// 28.12: a movie dropped on the window whose savestate is not found: the window, this movie chosen in it
void Gui_Play_Movie_Dialog(const char *movie)
{
	dialog_movie = movie;
	Gui_Play_Movie(NULL, false);
	dialog_movie = NULL;
}

// ID_RECORD_MOVIE and RecordMovieProc
struct Record_Dialog
{
	Fl_Double_Window *win;
	Fl_Input *movie, *note;
	Fl_Box *exists;
	Fl_Check_Button *players3, *state_req;
	Fl_Return_Button *record;
	bool ok;
};

static void record_movie_changed(Fl_Widget *, void *v)
{
	Record_Dialog *d = (Record_Dialog *) v;
	char name[1024];
	strncpy(name, d->movie->value(), 1023);
	name[1023] = 0;
	if (name[0]) d->record->activate(); else d->record->deactivate();
	GetMovieInfo(name, &SubMovie);
	set_text(d->exists, SubMovie.Ok ? tr("Warning: File already exists") : "");
}

static void record_browse(Fl_Widget *, void *v)
{
	Record_Dialog *d = (Record_Dialog *) v;
	char name[1024];
	strncpy(name, Rom_Name, 1023);
	name[1023] = 0;
	if (choose_file(name, Movie_Dir, tr("Save Movie"), "GENs Movie\t*.gmv\nAll Files\t*", true))
	{
		d->movie->value(name);
		record_movie_changed(NULL, d);
	}
}

static void cb_record_ok(Fl_Widget *, void *v) { ((Record_Dialog *) v)->ok = true; ((Record_Dialog *) v)->win->hide(); }
static void cb_record_cancel(Fl_Widget *, void *v) { ((Record_Dialog *) v)->ok = false; ((Record_Dialog *) v)->win->hide(); }

// true: MainMovie is set up for recording (IDC_OK_RECORD)
static bool record_movie_dialog(void)
{
	Record_Dialog d;
	d.win = new Fl_Double_Window(600, 230, tr("Record Movie"));	// room for the Russian texts
	d.movie = new Fl_Input(110, 10, 370, 24, tr("Movie:"));
	d.movie->when(FL_WHEN_CHANGED);
	d.movie->callback(record_movie_changed, &d);
	(new Fl_Button(490, 10, 100, 24, tr("Browse...")))->callback(record_browse, &d);
	d.exists = field(110, 36, 480, "", 0);
	d.exists->labelcolor(FL_RED);
	d.note = new Fl_Input(110, 60, 480, 24, tr("Note:"));
	d.note->maximum_size(40);
	if (SegaCD_Mode1 || MegaSD_CD_On) {	// docs/cd-modes.md: the movie keeps only the system, the disc goes into the note
		const char *n = Mode1_Iso, *p;
		for (p = Mode1_Iso; *p; p++) if (*p == '/' || *p == '\\') n = p + 1;
		char m1[64];
		snprintf(m1, sizeof(m1), MegaSD_CD_On ? "MegaSD: %s" : "CD mode 1: %s", n);
		m1[40] = 0;
		d.note->value(m1);
	}
	char text[64];
	sprintf(text, "%s", (Controller_1_Type & 1) ? tr("6 BUTTONS") : tr("3 BUTTONS"));
	set_text(field(10, 92, 400, tr("Controller 1:")), text);
	sprintf(text, "%s", (Controller_2_Type & 1) ? tr("6 BUTTONS") : tr("3 BUTTONS"));
	set_text(field(10, 114, 400, tr("Controller 2:")), text);
	d.players3 = new Fl_Check_Button(10, 140, 220, 22, tr("3 players movie"));
	d.state_req = new Fl_Check_Button(240, 140, 350, 22, tr("Start from the current state (savestate)"));
	d.record = new Fl_Return_Button(340, 190, 140, 28, tr("Record"));
	d.record->callback(cb_record_ok, &d);
	Fl_Button *cancel = new Fl_Button(490, 190, 100, 28, tr("Cancel"));
	cancel->callback(cb_record_cancel, &d);
	d.win->callback(cb_record_cancel, &d);
	d.win->end();

	InitMovie(&SubMovie);
	char name[1100];
	// 28.12: <ROM>_0000.gmv, the first number with neither a .gmv nor a .gst in the movie folder (as screenshots)
	for (int n = 0; n < 10000; n++)
	{
		snprintf(name, sizeof(name), "%s%s_%04d.gmv", Movie_Dir, Rom_Name, n);
		if (!exists(name) && !exists(movie_state_name(name)))
			break;
	}
	d.movie->value(name);
	record_movie_changed(NULL, &d);
	d.ok = false;
	run_modal(d.win);
	if (d.ok)
	{
		if (MainMovie.File != NULL)
			CloseMovieFile(&MainMovie);
		MainMovie.Status = 0;
		InitMovie(&MainMovie);
		MainMovie.ReadOnly = 0;
		MainMovie.Type = TYPEGMV;
		MainMovie.Version = 'A' - '0';
		strncpy(MainMovie.FileName, d.movie->value(), 512);
		strncpy(MainMovie.Note, d.note->value(), 40);
		MainMovie.Note[40] = 0;
		strncpy(MainMovie.Header, "Gens Movie TESTA", 17);
		MainMovie.MagicKey = Magic_Key;	// 28.12: kept in the movie (GMV flags)
		MainMovie.Status = MOVIE_RECORDING;
		MainMovie.PlayerConfig[0] = (Controller_1_Type & 1) ? 6 : 3;
		MainMovie.PlayerConfig[1] = (Controller_2_Type & 1) ? 6 : 3;
		if (d.players3->value())
			MainMovie.TriplePlayerHack = 1;
		if (d.state_req->value())
			MainMovie.StateRequired = 1;
	}
	bool ok = d.ok;
	delete d.win;
	return ok;
}

static void reset_counters(void)
{
	FrameCount = 0;
	LagCount = 0;
	LagCountPersistent = 0;
	frameSearchFrames = -1;
	frameSearchInitialized = false;
}

// ---------------------------------------------------------------------------------------------------
// a movie in netplay (20.12): recorded by this player only, from the input of all as the server gave it.
// Every part starts from a state (.gst beside the movie): "from the start" is the hard reset for all,
// which is not a power-on (Reset_Genesis keeps the RAM), so a movie from power-on would not play in sync.
// A reset or a state for all (also the host's state after a desync) ends the part: the next one starts
// from the new state (name_001.gmv, name_002.gmv...).

static struct
{
	bool on;			// recording (a part is open, or between two parts)
	int pending;		// MOVIE_NET_POWER / MOVIE_NET_STATE: the first part waits for it
	std::string base;	// the movie's name without .gmv
	std::string note;
	int part;
	unsigned part_ms;	// when the part started (Core_Time_Ms)
	int short_parts;	// parts in a row shorter than NET_SHORT_PART_MS
} netrec;

// 27.12: a game that keeps going out of sync made a new part on every state of the host (every few
// seconds, hundreds of files): after NET_SHORT_PARTS_MAX short parts in a row the recording stops
enum { NET_SHORT_PART_MS = 60000, NET_SHORT_PARTS_MAX = 5 };

static void net_close_part(void)
{
	if (MainMovie.Status == MOVIE_RECORDING && MainMovie.File)
	{
		MovieRecordingStuff();
		CloseMovieFile(&MainMovie);
	}
	else if (MainMovie.File)
		CloseMovieFile(&MainMovie);
	MainMovie.Status = 0;
}

static void reset_counters(void);
static void stop_movie(void);

static void net_start_part(bool power_on = false)
{
	char part[16] = "";
	if (netrec.part)
		snprintf(part, sizeof(part), "_%03d", netrec.part);
	std::string gmv = netrec.base + part + ".gmv", gst = netrec.base + part + ".gst";
	net_close_part();
	InitMovie(&MainMovie);
	MainMovie.ReadOnly = 0;
	MainMovie.Type = TYPEGMV;
	MainMovie.Version = 'A' - '0';
	strncpy(MainMovie.FileName, gmv.c_str(), 512);
	strncpy(MainMovie.Note, netrec.note.c_str(), 40);
	MainMovie.Note[40] = 0;
	strncpy(MainMovie.Header, "Gens Movie TESTA", 17);
	MainMovie.PlayerConfig[0] = (Controller_1_Type & 1) ? 6 : 3;
	MainMovie.PlayerConfig[1] = (Controller_2_Type & 1) ? 6 : 3;
	MainMovie.TriplePlayerHack = (Controller_1_Type & 0x10) ? 1 : 0;	// a Teamplayer: 1, 1B, 1C
	MainMovie.StateRequired = power_on ? 0 : 1;	// a power-on: a movie from the start, the SRAM cleared
	track = MainMovie.TriplePlayerHack ? (TRACK1 | TRACK2 | TRACK3) : (TRACK1 | TRACK2);
	FrameCount = 0;	// not compared in netplay (cb_md5); the lag counters are in the state: kept (20.12)
	std::vector<char> name(gst.begin(), gst.end());
	name.push_back(0);
	FILE *f = (power_on || Save_State(&name[0])) ? fopen(gmv.c_str(), "wb") : NULL;
	if (!f)
	{
		Netplay_Log(tr_fmt("The movie could not be written: %s", gmv.c_str()).c_str(), true);
		netrec.on = false;
		netrec.pending = 0;
		Gui_Update_Menu();
		return;
	}
	fwrite(MainMovie.Header, 16, 1, f);
	fseek(f, 24, SEEK_SET);
	fwrite(MainMovie.Note, 40, 1, f);
	fclose(f);
	MainMovie.MagicKey = Magic_Key;	// 28.12
	MainMovie.Status = MOVIE_RECORDING;
	MainMovie.Ok = 1;
	if (OpenMovieFile(&MainMovie) == 0)
	{
		MainMovie.Status = 0;
		Netplay_Log(tr_fmt("The movie could not be written: %s", gmv.c_str()).c_str(), true);
		netrec.on = false;
		Gui_Update_Menu();
		return;
	}
	MainMovie.NbRerecords = 0;
	MainMovie.LastFrame = 0;
	netrec.part_ms = Core_Time_Ms();
	const char *slash = strrchr(gmv.c_str(), '/');
#ifdef _WIN32
	const char *bs = strrchr(gmv.c_str(), '\\');
	if (bs > slash) slash = bs;
#endif
	Netplay_Log(tr_fmt(power_on ? "Recording the movie %s (from the start)" : "Recording the movie %s (it starts from its savestate .gst)",
		slash ? slash + 1 : gmv.c_str()).c_str(), false);
	Core_Info_L("Recording from now", "Recording from now");
	Gui_Update_Menu();
}

void Movie_Net_Before(void)
{
	if (netrec.on)
		net_close_part();
}

void Movie_Net_Applied(int what)
{
	bool on = what == MOVIE_NET_POWER_ON;
	if (on)
		what = MOVIE_NET_POWER;
	if (netrec.pending)
	{
		if (what != netrec.pending)
			return;	// another player's reset or state first: still waiting for ours
		netrec.pending = 0;
		netrec.on = true;
		netrec.short_parts = 0;
		net_start_part(on);
	}
	else if (netrec.on)
	{
		if (Core_Time_Ms() - netrec.part_ms < NET_SHORT_PART_MS)
			netrec.short_parts++;
		else
			netrec.short_parts = 0;
		if (netrec.short_parts >= NET_SHORT_PARTS_MAX)
		{
			netrec.on = false;
			net_close_part();
			Netplay_Log(tr_fmt("The movie recording stopped: the game keeps going out of sync (%d short parts in a row)",
				netrec.short_parts).c_str(), true);
			Gui_Update_Menu();
			return;
		}
		netrec.part++;
		net_start_part(on);
	}
}

bool Movie_Net_Recording(void) { return netrec.on; }

void Movie_Net_End(void)
{
	if (!netrec.on && !netrec.pending)
		return;
	bool was = netrec.on;
	netrec.on = false;
	netrec.pending = 0;
	net_close_part();
	if (was)
		Netplay_Log(tr("The movie recording ended"), false);
	Gui_Update_Menu();
}

struct Net_Record_Dialog
{
	Fl_Double_Window *win;
	Fl_Input *movie, *note;
	Fl_Box *exists;
	Fl_Round_Button *from[3];
	Fl_Return_Button *record;
	bool ok;
};

static void net_record_changed(Fl_Widget *, void *v)
{
	Net_Record_Dialog *d = (Net_Record_Dialog *) v;
	if (d->movie->value()[0]) d->record->activate(); else d->record->deactivate();
	FILE *f = fopen(d->movie->value(), "rb");
	set_text(d->exists, f ? tr("Warning: File already exists") : "");
	if (f)
		fclose(f);
}

static void net_record_browse(Fl_Widget *, void *v)
{
	Net_Record_Dialog *d = (Net_Record_Dialog *) v;
	char name[1024];
	strncpy(name, Rom_Name, 1023);
	name[1023] = 0;
	if (choose_file(name, Movie_Dir, tr("Save Movie"), "GENs Movie\t*.gmv\nAll Files\t*", true))
	{
		d->movie->value(name);
		net_record_changed(NULL, d);
	}
}

static void net_record_close(Fl_Widget *w, void *v)
{
	Net_Record_Dialog *d = (Net_Record_Dialog *) v;
	d->ok = w == d->record;
	d->win->hide();
}

static void net_record_movie(void)
{
	if (!Game || !Netplay_Playing())
		return;
	Net_Record_Dialog d;
	d.win = new Fl_Double_Window(600, 290, tr("Record Movie (netplay)"));
	d.movie = new Fl_Input(110, 10, 370, 24, tr("Movie:"));
	d.movie->when(FL_WHEN_CHANGED);
	d.movie->callback(net_record_changed, &d);
	(new Fl_Button(490, 10, 100, 24, tr("Browse...")))->callback(net_record_browse, &d);
	d.exists = field(110, 36, 480, "", 0);
	d.exists->labelcolor(FL_RED);
	d.note = new Fl_Input(110, 60, 480, 24, tr("Note:"));
	d.note->maximum_size(40);
	d.from[0] = new Fl_Round_Button(10, 96, 580, 22, tr("From the start: power-on for all, the game's SRAM cleared"));
	d.from[1] = new Fl_Round_Button(10, 120, 580, 22, tr("From a savestate: it is loaded for all"));
	d.from[2] = new Fl_Round_Button(10, 144, 580, 22, tr("From now: nobody notices"));
	for (Fl_Round_Button *b : d.from)
		b->type(FL_RADIO_BUTTON);
	d.from[0]->value(1);
	Fl_Box *info = new Fl_Box(10, 172, 580, 70, tr("Only you record: the input of all players, as the server gives it. A reset or a "
		"state for all starts the next part (name_001.gmv...) from its savestate. Netplay has its own SRAM: yours is kept."));
	info->align(FL_ALIGN_LEFT | FL_ALIGN_TOP | FL_ALIGN_INSIDE | FL_ALIGN_WRAP);
	info->labelsize(12);
	d.record = new Fl_Return_Button(340, 252, 140, 28, tr("Record"));
	d.record->callback(net_record_close, &d);
	Fl_Button *cancel = new Fl_Button(490, 252, 100, 28, tr("Cancel"));
	cancel->callback(net_record_close, &d);
	d.win->callback(net_record_close, &d);
	d.win->end();
	char name[1100];
	snprintf(name, sizeof(name), "%s%s.gmv", Movie_Dir, Rom_Name);
	d.movie->value(name);
	net_record_changed(NULL, &d);
	d.ok = false;
	run_modal(d.win);
	std::string movie = d.movie->value(), note = d.note->value();
	int from = d.from[1]->value() ? 1 : d.from[2]->value() ? 2 : 0;
	delete d.win;
	if (!d.ok || movie.empty() || !Netplay_Playing())
		return;
	std::string state;
	if (from == 1)
	{
		char s[1024] = "";
		if (!choose_file(s, State_Dir, tr("Load State"), "State Files\t*.{gs0,gs1,gs2,gs3,gs4,gs5,gs6,gs7,gs8,gs9,gst}\nAll Files\t*", false))
			return;
		state = s;
	}
	Movie_Net_End();	// a recording before
	if (MainMovie.File)
		stop_movie();
	if (movie.size() > 4 && movie[movie.size() - 4] == '.' && tolower((unsigned char) movie[movie.size() - 3]) == 'g'
		&& tolower((unsigned char) movie[movie.size() - 2]) == 'm' && tolower((unsigned char) movie[movie.size() - 1]) == 'v')
		movie.erase(movie.size() - 4);
	netrec.base = movie;
	netrec.note = note;
	netrec.part = 0;
	// what the movie cannot hold: a 4th player, 6 buttons with a Teamplayer (3 players movies: 3 buttons)
	if ((Controller_1_Type & 0x10) && Netplay_Controller_Used(3))
		Netplay_Log(tr("The movie holds 3 players: the 4th one is not recorded"), true);
	if ((Controller_1_Type & 0x10) && (Controller_1_Type & 1))
		Netplay_Log(tr("A 3 players movie holds 3 buttons: X, Y, Z and Mode are not recorded"), true);
	if (from == 2)
	{
		netrec.on = true;
		net_start_part();
	}
	else if (from == 0)
	{
		netrec.pending = MOVIE_NET_POWER;
		if (!Netplay_Power_On())	// Genesis / 32X: a power-on, a movie without a state
			Netplay_Reset(true);	// Sega CD: the hard reset, the movie from its state
	}
	else
	{
		netrec.pending = MOVIE_NET_STATE;
		Netplay_Load_State_File(state.c_str());
	}
}

static void record_movie(void)
{
	if (Netplay_Active())
	{
		net_record_movie();
		return;
	}
	if (!Game && Gui_Open_Rom(NULL) <= 0)
		return;
	Sound_Out_Clear();
	for (;;)	// dialogAgain
	{
		if (!record_movie_dialog())
			return;
		if (!sega_cd_checks(true))
			return;
		// gens64: non-standard 68000 speed / RAM
		if (Genesis_Started && (M68K_Speed_Setting != 100 || Ram_2MB_Setting))
		{
			char text[512], line[128];
			snprintf(text, sizeof(text), "%s\n", tr("The 68000 is set to non-standard values:"));
			if (M68K_Speed_Setting != 100)
			{
				snprintf(line, sizeof(line), tr("speed %d%% (%.2f MHz)"), M68K_Speed_Setting, M68K_MHz(M68K_Speed_Setting));
				strcat(text, "  ");
				strcat(text, line);
				strcat(text, "\n");
			}
			if (Ram_2MB_Setting)
				snprintf(text + strlen(text), sizeof(text) - strlen(text), "  %s\n", tr("RAM 2 MB"));
			snprintf(text + strlen(text), sizeof(text) - strlen(text), "\n%s\n\n%s",
				tr("The movie stores them, but other Gens versions and other emulators ignore them: "
				"there the movie will play with the standard values and desync."),
				tr("Reset to the standard values (100%, 64 KB RAM) before recording?"));
			int a = fl_choice("%s", tr("Cancel"), tr("Yes, reset"), tr("No, record with them"), text);
			if (a == 0) { MainMovie.Status = 0; return; }
			if (a == 1) Gens64_Set_M68K_Settings(100, 0, false);
		}
		// gens64: the sprite limit off changes the emulation (VDP status bit 6, sprite overflow, is never
		// set) and the movie does not store it
		if (!Sprite_Over)
		{
			int a = fl_choice(tr("The \"Sprite Limit\" option is off!\nIt changes the VDP status that games can read, "
				"and the movie does not store it: this could cause desyncs.\nWould you like to turn it on now?"),
				tr("Cancel"), tr("Yes"), tr("No"));
			if (a == 0) { MainMovie.Status = 0; return; }
			if (a == 1) { Sprite_Over = 1; Gui_Update_Menu(); }
		}
		if (MainMovie.StateRequired)
		{
			reset_counters();
			// 28.12: beside the movie with its name (name.gst), no file chooser
			char name[1100];
			snprintf(name, sizeof(name), "%s", movie_state_name(MainMovie.FileName).c_str());
			if (Save_State(name) == 0)
			{
				MainMovie.Status = 0;
				return;
			}
			// the movie's beginning: Hard Reset loads it again (fltk_main.cpp, Gui_Hard_Reset)
			snprintf(MainMovie.StateName, sizeof(MainMovie.StateName), "%s", name);
		}
		MainMovie.File = fopen(MainMovie.FileName, "wb");
		if (MainMovie.File)
			break;
		char error[1100];
		snprintf(error, sizeof(error), tr("Invalid path: %s"), MainMovie.FileName);
		fl_alert("%s", error);
		MainMovie.Status = 0;
	}
	MainMovie.Ok = 1;
	fseek(MainMovie.File, 0, SEEK_SET);
	fwrite(MainMovie.Header, 16, 1, MainMovie.File);
	fseek(MainMovie.File, 24, SEEK_SET);
	fwrite(MainMovie.Note, 40, 1, MainMovie.File);
	fclose(MainMovie.File);
	MainMovie.File = NULL;
	if (OpenMovieFile(&MainMovie) == 0)
	{
		MainMovie.Status = 0;
		Core_Info_L("File error", "File error");
		return;
	}
	reset_counters();
	MainMovie.NbRerecords = 0;
	MainMovie.LastFrame = 0;
	if (MainMovie.StateRequired)
		Core_Info_L("Recording from now", "Recording from now");
	else
	{
		if (Genesis_Started)
		{
			if (MegaSD_CD_On)
				Reload_Rom_CD();	// 25.12: the cartridge with the MegaSD's disc again
			else
				Pre_Load_Rom(NULL, Recent_Rom[0]);
			Core_Info_L("Genesis reseted", "Genesis reset");
			Gens64_Clear_SRAM();
		}
		else if (_32X_Started && !SegaCD_Started)
		{
			Pre_Load_Rom(NULL, Recent_Rom[0]);
			Core_Info_L("32X reseted", "32X reset");
			memset(SRAM, 0, 64 * 1024);
		}
		else if (SegaCD_Started)
		{
			g_dontResetAudioCache = 1;
			if (SegaCD_Mode1)
				Reload_Rom_CD();	// 24.12: a cartridge with the Sega CD (mode 1)
			else if (CD_Load_System == CDROM_)
				Reset_SegaCD();
			else
			{
				CD32X_Force = CD32X_Mode;	// gens64: the 32X as it was (24.12)
				CD32X_Force_Ram = CD32X_RamCart;
				Pre_Load_Rom(NULL, Recent_Rom[0]);
			}
			g_dontResetAudioCache = 0;
			Core_Info_L("SegaCD reseted", "SegaCD reset");
			if (SegaCD_Mode1)
				Gens64_Clear_SRAM();
			else
				memset(SRAM, 0, 64 * 1024);
			Format_Backup_Ram();
		}
		Core_Info_L("Recording from start", "Recording from start");
	}
	Gui_Update_Menu();
	Core_Lua_Event(0);	// LUACALL_ONSTART: no Lua yet
}

// ID_RESUME_RECORD
static void resume_record(void)
{
	if (!Game)
		return;
	if (MainMovie.Status != MOVIE_PLAYING)
	{
		Core_Info_L("Error: no movie is playing", "Error: no movie is playing");
		return;
	}
	if (MainMovie.ReadOnly)
	{
		Core_Info_L("Error: movie is read only", "Error: movie is read only");
		return;
	}
	char name[1024];
	strncpy(name, MainMovie.FileName, 512);
	name[512] = 0;
	if (AutoBackupEnabled)
	{
		strcat(MainMovie.FileName, ".gmv");
		for (int i = (int) strlen(MainMovie.FileName); i >= 0; i--)
			if (MainMovie.FileName[i] == '|')
				MainMovie.FileName[i] = '_';
		size_t n = strlen(MainMovie.FileName);
		MainMovie.FileName[n - 7] = 'b';	// ".bak"
		MainMovie.FileName[n - 6] = 'a';
		MainMovie.FileName[n - 5] = 'k';
		BackupMovieFile(&MainMovie);
		strncpy(MainMovie.FileName, name, 512);
	}
	MainMovie.Status = MOVIE_RECORDING;
	MainMovie.NbRerecords++;
	unsigned int last = Track1_FrameCount > Track2_FrameCount ? Track1_FrameCount : Track2_FrameCount;
	if (MainMovie.TriplePlayerHack && Track3_FrameCount > last)
		last = Track3_FrameCount;
	MainMovie.LastFrame = last > FrameCount ? last : FrameCount;
	Core_Info_L("Recording from current frame", "Recording from current frame");
	Gui_Update_Menu();
}

// ID_STOP_MOVIE
static void stop_movie(void)
{
	if (!Game)
		return;
	if (netrec.on || netrec.pending)
	{
		Movie_Net_End();
		Core_Info_L("Recording/Playing stop", "Recording/Playing stop");
		return;
	}
	if (MainMovie.Status == MOVIE_RECORDING)
		MovieRecordingStuff();
	if (MainMovie.File != NULL)
		CloseMovieFile(&MainMovie);
	MainMovie.Status = 0;
	Core_Info_L("Recording/Playing stop", "Recording/Playing stop");
	Gui_Update_Menu();
}

// GensReplayMovie
static void watch_from_beginning(void)
{
	if (Game && MainMovie.File)
	{
		FlushMovieFile(&MainMovie);	// important if we were recording
		MainMovie.Status = MOVIE_PLAYING;
		BeginMoviePlayback();
		Gui_Update_Menu();
		Gui_Redraw_Screen();
	}
}

static void toggle_read_only(void)
{
	if (!MainMovie.File)
		Core_Info("Can't toggle read-only; no movie is active.");
	else if (MainMovie.ReadOnly && !Core_File_Writable(MainMovie.PhysicalFileName))
		Core_Info("Can't toggle read-only; write permission denied.");
	else
	{
		MainMovie.ReadOnly = !MainMovie.ReadOnly;
		Core_Info(MainMovie.ReadOnly ? "Movie is now read-only." : "Movie is now editable.");
	}
	Gui_Update_Menu();
}

// ID_MOVIE_CHANGETRACK_*, ID_PREV_TRACK, ID_NEXT_TRACK
static void change_track(int which)
{
	char text[64];
	if (which == 0)
	{
		track = TRACK1 | TRACK2 | TRACK3;
		Core_Info("Recording all tracks");
		if (!MainMovie.TriplePlayerHack)
			track &= 3;
		return;
	}
	int t = which == 3 ? TRACK3 : which;	// TRACK1 1, TRACK2 2, TRACK3 4
	track ^= t;
	sprintf(text, (track & t) ? tr("Recording player %d started") : tr("Recording player %d ended"), which);
	Core_Info(text);
	if (!MainMovie.TriplePlayerHack)
		track &= 3;
}

static void step_track(bool next)
{
	int maxtrack = TRACK1 | TRACK2;
	if (MainMovie.TriplePlayerHack)
		maxtrack |= TRACK3;
	track &= maxtrack;
	if (next)
	{
		if (track == maxtrack)
			track = 1;
		else
		{
			track <<= 1;
			if (track > maxtrack)
				track = maxtrack;
		}
	}
	else
	{
		if (track == maxtrack)
			track = 2;
		else
		{
			track >>= 1;
			if (!track)
				track = maxtrack;
		}
	}
	char text[64];
	if (track == maxtrack)
		strcpy(text, tr("Recording all players."));
	else
		sprintf(text, tr("Recording player %d."), track == 4 ? 3 : track);
	Core_Info(text);
}

void Gui_Movie_Command(int command)
{
	// netplay: playing a movie or changing what is recorded would break the sync (the hotkeys too)
	if (Netplay_Active() && (command == GUI_PLAY_MOVIE || command == GUI_RESUME_RECORD || command == GUI_WATCH_FROM_BEGINNING
		|| command == GUI_TRACK_ALL || command == GUI_TRACK_1 || command == GUI_TRACK_2 || command == GUI_TRACK_3
		|| command == GUI_PREV_TRACK || command == GUI_NEXT_TRACK))
		return;
	switch (command)
	{
	case GUI_PLAY_MOVIE: Gui_Play_Movie(NULL, false); break;
	case GUI_RECORD_MOVIE: record_movie(); break;
	case GUI_RESUME_RECORD: resume_record(); break;
	case GUI_STOP_MOVIE: stop_movie(); break;
	case GUI_WATCH_FROM_BEGINNING: watch_from_beginning(); break;
	case GUI_TOGGLE_READ_ONLY: toggle_read_only(); break;
	case GUI_LAG_RESET: LagCount = 0; break;	// LagCountPersistent stays
	case GUI_TRACK_ALL: change_track(0); break;
	case GUI_TRACK_1: change_track(1); break;
	case GUI_TRACK_2: change_track(2); break;
	case GUI_TRACK_3: change_track(3); break;
	case GUI_PREV_TRACK: step_track(false); break;
	case GUI_NEXT_TRACK: step_track(true); break;
	case GUI_SHOW_FRAME_LAG_COUNTER:
		FrameCounterEnabled = !FrameCounterEnabled;
		LagCounterEnabled = FrameCounterEnabled;
		break;
	case GUI_TOGGLE_TIME_UNIT:
		FrameCounterFrames = !FrameCounterFrames;
		LagCounterFrames = FrameCounterFrames;
		break;
	case GUI_SHOW_FRAME_COUNTER: FrameCounterEnabled = !FrameCounterEnabled; break;
	case GUI_SHOW_LAG_COUNTER: LagCounterEnabled = !LagCounterEnabled; break;
	case GUI_SHOW_INPUT: ShowInputEnabled = !ShowInputEnabled; break;
	}
	Gui_Update_Menu();
	Gui_Redraw_Screen();
}

void Gui_Open_Recent_Movie(int n)
{
	if (n < 0 || n >= MAX_RECENT_MOVIES || !Recent_Movie[n][0])
		return;
	char name[1024];
	strcpy(name, Recent_Movie[n]);
	Gui_Play_Movie(name, false);
}

// ---------------------------------------------------------------------------------------------------
// over the picture (DrawInformationOnTheScreen): X, Y, W, H the picture on the screen, k its scale

// the rows of text on a black box as wide as the text (a background of the text, not cells of Gens.exe):
// the size comes from the font, nothing is guessed
struct Overlay_Row { int x, y, w, h; };

static Overlay_Row row_box(int x, int y, int w, int h, bool right)
{
	Overlay_Row r;
	r.w = w + 4;	// 2 pixels of black on each side
	r.h = h;
	r.x = right ? x - r.w : x;
	r.y = y;
	return r;
}

// an arrow of the input display, drawn (the arrow characters are missing in many fonts): a thick shaft
// and a wide head, as wide as a cell of the monospace font and as tall as its capitals (x, base: the
// left of the cell and the baseline)
static void draw_arrow(int dir, int x, int base, int cw, int cap, Fl_Color c)
{
	fl_color(c);
	int w = cw - 1, h = cap, top = base - cap;
	if (dir < 2)
	{	// up / down: the head is the whole width, the shaft a half of it
		int head = w * 3 / 4 + 1, shaft = (w + 1) / 2;
		if (head > h * 2 / 3)
			head = h * 2 / 3;
		int sx = x + (w - shaft) / 2;
		if (dir == 0)
		{
			fl_polygon(x + w / 2, top, x - 1, top + head, x + w + 1, top + head);
			fl_rectf(sx, top + head, shaft, h - head);
		}
		else
		{
			fl_polygon(x + w / 2, top + h, x - 1, top + h - head, x + w + 1, top + h - head);
			fl_rectf(sx, top, shaft, h - head);
		}
	}
	else
	{	// left / right: in a square as wide as the cell, in the middle of the capitals
		int s = w + 1, y0 = top + (h - s) / 2;
		int head = s * 3 / 5, shaft = (s + 1) / 2, sy = y0 + (s - shaft) / 2;
		if (dir == 2)
		{
			fl_polygon(x - 1, y0 + s / 2, x + head, y0 - 1, x + head, y0 + s + 1);
			fl_rectf(x + head, sy, s - head, shaft);
		}
		else
		{
			fl_polygon(x + s, y0 + s / 2, x + s - head - 1, y0 - 1, x + s - head - 1, y0 + s + 1);
			fl_rectf(x, sy, s - head - 1, shaft);
		}
	}
}

void Gui_Draw_Movie_Overlay(int X, int Y, int W, int H, double k)
{
	if (!Game)
		return;
	// the places of Gens.exe (FrameCounterPosition in MD_Screen: 336 pixels a line, the picture from
	// x = 8): the input 7 lines above the counter, the lag counter 7 below; here the rows follow each
	// other at the height of the font, from the top of the input row
	int pos = FrameCounterPosition;
	double px = pos % 336 - 8, py = pos / 336;
	bool right = pos == FRAME_COUNTER_TOP_RIGHT || pos == FRAME_COUNTER_BOTTOM_RIGHT;
	double sx = W / (IS_FULL_X_RESOLUTION ? 320.0 : 256.0);	// the picture's own pixels to the screen
	double sy = k;
	// the size of the messages and the FPS when not double sized (draw_styled, fltk_video.cpp)
	int size = (int) (4.5 * sy);
	if (size < 8)
		size = 8;
	fl_font(FL_COURIER_BOLD, size);
	int lh = fl_height(), asc = fl_height() - fl_descent();
	int cw = (int) (fl_width("M") + 0.5);	// a cell of the monospace font
	int cap = (int) (size * 0.72 + 0.5);	// the height of the capitals

	// the red circle while recording, blinking (70560 + 309: y 210, x 301)
	if (MainMovie.Status == MOVIE_RECORDING)
	{
		static unsigned int blink;
		if ((blink++ / 2) % 64 < 32)
		{
			int d = (int) (9 * sy);
			fl_color(FL_RED);
			fl_pie(X + (int) ((IS_FULL_X_RESOLUTION ? 301 : 237) * sx), Y + (int) (210 * sy), d, d, 0, 360);
		}
	}

	// the anchor: the left edge (left places) or the right edge (right places: 8 cells of Gens.exe from
	// the counter's place; the narrow picture had them 64 pixels further left)
	int ax = right ? X + W - (int) ((320 - (px + 48)) * sx) : X + (int) (px * sx);
	int top = Y + (int) ((py - 6) * sy);
	int rows = 3;
	if (top + rows * lh > Y + H)	// the bottom places: inside the picture
		top = Y + H - rows * lh;

	char frame_text[96] = "", lag_text[32] = "";
	bool movie = MainMovie.File && MainMovie.Status != MOVIE_RECORDING;
	const int fps = CPU_Mode ? 50 : 60;
	if (FrameCounterEnabled)
	{
		if (FrameCounterFrames)
		{
			if (movie)
				sprintf(frame_text, "%u/%u", FrameCount, MainMovie.LastFrame);
			else
				sprintf(frame_text, "%u", FrameCount);
		}
		else if (movie)
			sprintf(frame_text, "%u:%02u:%02u/%u:%02u:%02u", FrameCount / (fps * 60), (FrameCount / fps) % 60, FrameCount % fps,
				MainMovie.LastFrame / (fps * 60), (MainMovie.LastFrame / fps) % 60, MainMovie.LastFrame % fps);
		else
			sprintf(frame_text, "%u:%02u:%02u", FrameCount / (fps * 60), (FrameCount / fps) % 60, FrameCount % fps);
	}
	if (LagCounterEnabled)
	{
		if (LagCounterFrames)
			sprintf(lag_text, "%u", LagCount);
		else
			sprintf(lag_text, "%u:%02u:%02u", LagCount / (fps * 60), (LagCount / fps) % 60, LagCount % fps);
	}

	// the boxes first: the rows touch, one black block
	Overlay_Row in_row = row_box(ax, top, 12 * cw, lh, right);
	Overlay_Row fr_row = row_box(ax, top + lh, (int) fl_width(frame_text), lh, right);
	Overlay_Row lag_row = row_box(ax, top + 2 * lh, (int) fl_width(lag_text), lh, right);
	if (ShowInputEnabled)
		fl_rectf(in_row.x, in_row.y, in_row.w, in_row.h, FL_BLACK);
	if (frame_text[0])
		fl_rectf(fr_row.x, fr_row.y, fr_row.w, fr_row.h, FL_BLACK);
	if (lag_text[0])
		fl_rectf(lag_row.x, lag_row.y, lag_row.w, lag_row.h, FL_BLACK);

	if (frame_text[0])
	{
		// red on a lag frame; the total of a movie that is not playing in red too
		int tx = fr_row.x + 2, ty = fr_row.y + asc;
		Fl_Color c = Lag_Frame ? FL_RED : FL_WHITE;
		const char *slash = strchr(frame_text, '/');
		if (slash)
		{
			std::string first(frame_text, slash - frame_text);
			fl_color(c);
			fl_draw(first.c_str(), tx, ty);
			fl_color(MainMovie.Status != MOVIE_PLAYING ? FL_RED : FL_WHITE);
			fl_draw(slash, tx + (int) fl_width(first.c_str()), ty);
		}
		else
		{
			fl_color(c);
			fl_draw(frame_text, tx, ty);
		}
	}
	if (lag_text[0])
	{
		fl_color(FL_RED);
		fl_draw(lag_text, lag_row.x + 2, lag_row.y + asc);
	}
	if (ShowInputEnabled)
	{
		// the buttons held, in the colours of Gens.exe: players 1 and 2 (or 1, 1B, 1C with a team player);
		// a cell for every button, empty when it is not held
		static const char *glyphs[12] = { "", "", "", "", "A", "B", "C", "S", "X", "Y", "Z", "M" };
		const unsigned int *p1[12] = { &Controller_1_Up, &Controller_1_Down, &Controller_1_Left, &Controller_1_Right,
			&Controller_1_A, &Controller_1_B, &Controller_1_C, &Controller_1_Start, &Controller_1_X, &Controller_1_Y,
			&Controller_1_Z, &Controller_1_Mode };
		const unsigned int *p2[12] = { &Controller_2_Up, &Controller_2_Down, &Controller_2_Left, &Controller_2_Right,
			&Controller_2_A, &Controller_2_B, &Controller_2_C, &Controller_2_Start, &Controller_2_X, &Controller_2_Y,
			&Controller_2_Z, &Controller_2_Mode };
		const unsigned int *p1b[12] = { &Controller_1B_Up, &Controller_1B_Down, &Controller_1B_Left, &Controller_1B_Right,
			&Controller_1B_A, &Controller_1B_B, &Controller_1B_C, &Controller_1B_Start, &Controller_1B_X, &Controller_1B_Y,
			&Controller_1B_Z, &Controller_1B_Mode };
		const unsigned int *p1c[12] = { &Controller_1C_Up, &Controller_1C_Down, &Controller_1C_Left, &Controller_1C_Right,
			&Controller_1C_A, &Controller_1C_B, &Controller_1C_C, &Controller_1C_Start, &Controller_1C_X, &Controller_1C_Y,
			&Controller_1C_Z, &Controller_1C_Mode };
		bool team = (Controller_1_Type & 0x10) != 0;
		Fl_Color c1 = team ? fl_rgb_color(0x00, 0x00, 0xFF) : fl_rgb_color(0x00, 0x7F, 0xFF);
		Fl_Color c2 = team ? fl_rgb_color(0x00, 0xFF, 0x00) : fl_rgb_color(0xFF, 0x80, 0x00);
		Fl_Color c3 = fl_rgb_color(0xFF, 0x00, 0x00);
		for (int i = 0; i < 12; i++)
		{
			int cx = in_row.x + 2 + i * cw;
			// the controller variables are 1 when released
			Fl_Color cols[3];
			int n = 0;
			if (!*p1[i])
				cols[n++] = c1;
			if (team ? !*p1b[i] : !*p2[i])
				cols[n++] = c2;
			if (team && !*p1c[i])
				cols[n++] = c3;
			for (int j = 0; j < n; j++)
			{
				if (i < 4)
					draw_arrow(i, cx, in_row.y + asc, cw, cap, cols[j]);
				else
				{
					fl_color(cols[j]);
					fl_draw(glyphs[i], cx, in_row.y + asc);
				}
			}
		}
	}
}
