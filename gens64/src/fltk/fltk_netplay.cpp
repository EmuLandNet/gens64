// gens64: netplay of gens-fltk through the Mednafen netplay protocol (libmnp), with a server of our own
// (third_party/mednafen-server-0.5.2, in a thread) if wanted. Kaillera stays as it is (Gens.exe).
//
// The server ticks at the frame rate and sends every client the input of all controllers each tick; a
// client emulates one frame per tick, with that input. Commands come between the frames, in the same
// order for all: a state to load (for a player who joins, or "load for all"), reset, chat. Gens64 adds
// a layer of its own over the chat (lines that start with "\1G64 ", not shown):
//   INFO   - each player's ROM (MD5, name), system, the settings that change the emulation (region,
//            68000 speed and RAM, SH2 speeds, pad types and adapter, sprite limit, the sound chips and
//            the sound rate, Sega CD synchro); sent on joining, when something changes, when a
//            player joins
//   START  - the host (who has controller 1) starts the game for all: everyone with the host's ROM
//            takes the host's settings, the host sends its state
//   HASH   - every 120 frames, the MD5 of the state; the host compares and, if a player differs,
//            sends its state again (resync)
// A player plays when his ROM and settings are the host's and a state came; otherwise he waits in the
// room (the frames are read and dropped; the reason is shown). With the host's game open, the host's
// settings are taken by themselves whenever they differ (25.12; a line in the log says what), and put
// back when netplay ends.
//
// The room: without a game key the game id is the MD5 of the ROM (Mednafen's way: players with
// different ROMs do not meet); with a key it is the MD5 of "Gens64" and the key, so that players who
// agreed on a key meet whatever their ROMs, and Gens64 tells what differs.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#pragma push_macro("min")	// core_compat.h has min / max macros; the C++ library has min / max members
#pragma push_macro("max")
#undef min
#undef max
#include <string>
#include <vector>
#include <deque>
#include <algorithm>
#pragma pop_macro("min")
#pragma pop_macro("max")

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Int_Input.H>
#include <FL/Fl_Secret_Input.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Input_Choice.H>
#include <FL/Fl_Menu_Item.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Text_Display.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/fl_ask.H>
#include <FL/fl_utf8.h>

#ifdef _WIN32
#include <windows.h>	// the server's thread (mingw's C++ library here has no std::thread)
#else
#include <pthread.h>
#endif

#include "mnp/mnp.h"
#include "gens64_embed.h"
#include "fltk_netplay_nat.h"

#include "fltk_gui.h"
#include "gens.h"
#include "core_state.h"
#include "core_host.h"
#include "core_frame.h"
#include "Mem_M68k.h"
#include "Rom.h"
#include "save.h"
#include "movie.h"
#include "vdp_rend.h"
#include "ym2612.h"
#include "psg.h"
#include "Cpu_SH2.h"
#include "io.h"
#include "sound_core.h"
#include "vdp_io.h"
#include "Cd_sys.h"
#include <sys/stat.h>
#include "core_config.h"
extern "C" int Gens64_Mem_Replaced;	// save.cpp: a state loaded (RAM Dump forgets its edits)

extern unsigned char CD_Data[1024];	// Gens.cpp: the header of the disc
void Input_Net_Read(int keys, unsigned char out[2]);	// fltk_input.cpp
void Input_Net_Set(int pad, const unsigned char in[2]);

static const char *TAG = "\001G64 ";
static const int CONTROLLERS = 4;	// 2 bytes each: players 1-4 (Teamplayer / 4 Way Play)
static const int HASH_EVERY = 120;

// ---------------------------------------------------------------------------------------------------
// the settings that change the emulation

struct Net_Settings
{
	int region = 0;			// 0 Japan NTSC, 1 USA, 2 Europe, 3 Japan PAL (Gui_Change_Country)
	int m68k = 100, ram2mb = 0, msh2 = 100, ssh2 = 100;
	unsigned pads[5] = { 0, 0, 0, 0, 0 };	// Controller_1, 2, 1B, 1C, 1D _Type
	int sprite_over = 1;
	int sound = 1, rate = 44100, z80 = 1, ym = 1, psg = 1, dac = 1, ym_hq = 0, cd_sync = 1;
	int fix_cs = 0;	// 28.12: Auto Fix Checksum (a ROM with a wrong checksum starts or not)
	int magic_key = 0;	// 28.12: CPU > Country > Magic Key

	bool operator==(const Net_Settings &o) const
	{
		return region == o.region && m68k == o.m68k && ram2mb == o.ram2mb && msh2 == o.msh2 && ssh2 == o.ssh2 &&
			!memcmp(pads, o.pads, sizeof(pads)) && sprite_over == o.sprite_over && sound == o.sound &&
			rate == o.rate && z80 == o.z80 && ym == o.ym && psg == o.psg && dac == o.dac && ym_hq == o.ym_hq &&
			fix_cs == o.fix_cs && magic_key == o.magic_key;
	}
	bool operator!=(const Net_Settings &o) const { return !(*this == o); }
};

static Net_Settings current_settings(void)
{
	Net_Settings s;
	s.region = Game_Mode ? (CPU_Mode ? 2 : 1) : (CPU_Mode ? 3 : 0);
	s.m68k = M68K_Speed_Setting;
	s.ram2mb = Ram_2MB_Setting;
	s.msh2 = MSH2_Speed;
	s.ssh2 = SSH2_Speed;
	s.pads[0] = Controller_1_Type | (Gens64_Port_Unplugged[0] ? 0x40 : 0);	// 25.12: 0x40 = not connected
	s.pads[1] = Controller_2_Type | (Gens64_Port_Unplugged[1] ? 0x40 : 0);
	s.pads[2] = Controller_1B_Type;
	s.pads[3] = Controller_1C_Type;
	s.pads[4] = Controller_1D_Type;
	s.sprite_over = Sprite_Over;
	s.sound = Sound_Enable;
	s.rate = Sound_Rate;
	s.z80 = Z80_State & 1;
	s.ym = YM2612_Enable;
	s.psg = PSG_Enable;
	s.dac = DAC_Enable;
	s.ym_hq = 0;	// YM2612 High Quality is gone (always off); the field stays in INFO
	s.fix_cs = Auto_Fix_CS ? 1 : 0;
	s.magic_key = Magic_Key ? 1 : 0;
	s.cd_sync = 1;	// 24.12: the perfect synchro is always on in netplay (SegaCD_Force_Accurate); the field stays in INFO
	return s;
}

static void apply_settings(const Net_Settings &s)
{
	Net_Settings c = current_settings();
	if (c.region != s.region)
		Gui_Change_Country(s.region);
	if (c.m68k != s.m68k || c.ram2mb != s.ram2mb)
	{
		M68K_Speed_Setting = s.m68k;
		Ram_2MB_Setting = s.ram2mb;
		Gens64_M68K_Settings_Changed();
	}
	MSH2_Speed = s.msh2;
	SSH2_Speed = s.ssh2;
	Controller_1_Type = s.pads[0] & ~0x40u;
	Controller_2_Type = s.pads[1] & ~0x40u;
	Gens64_Port_Unplugged[0] = (s.pads[0] & 0x40) != 0;
	Gens64_Port_Unplugged[1] = (s.pads[1] & 0x40) != 0;
	Controller_1B_Type = s.pads[2];
	Controller_1C_Type = s.pads[3];
	Controller_1D_Type = s.pads[4];
	Sprite_Over = s.sprite_over;
	if (c.sound != s.sound)
		Core_Change_Sound();
	if (Sound_Rate != s.rate)
		Gui_Set_Sound_Rate(s.rate);
	if (c.z80 != s.z80)
		Gui_Sound_Chip(GUI_SOUND_Z80);
	if (c.ym != s.ym)
		Gui_Sound_Chip(GUI_SOUND_YM2612);
	if (c.psg != s.psg)
		Gui_Sound_Chip(GUI_SOUND_PSG);
	if (c.dac != s.dac)
		Gui_Sound_Chip(GUI_SOUND_DAC);
	Magic_Key = s.magic_key;
	if (c.fix_cs != s.fix_cs)
	{
		// 28.12: on — the header fixed now; off — the ROM as loaded comes back at the next power-on
		Auto_Fix_CS = s.fix_cs;
		if (Auto_Fix_CS)
			Fix_Checksum();
	}
	Gui_Update_Menu();
}

static const char *region_name(int r)
{
	static const char *n[4] = { "Japan NTSC", "USA", "Europe", "Japan PAL" };
	return tr(n[r & 3]);
}

// what differs, for the room ("68000: host 400%, you 100%")
static std::string settings_diff(const Net_Settings &host, const Net_Settings &me)
{
	std::string d;
	char b[160];
	auto add = [&](const char *t) { if (!d.empty()) d += "; "; d += t; };
	if (host.region != me.region) { snprintf(b, sizeof(b), tr("region: host %s, you %s"), region_name(host.region), region_name(me.region)); add(b); }
	if (host.m68k != me.m68k) { snprintf(b, sizeof(b), tr("68000: host %d%%, you %d%%"), host.m68k, me.m68k); add(b); }
	if (host.ram2mb != me.ram2mb) { snprintf(b, sizeof(b), tr("68000 RAM: host %s, you %s"), host.ram2mb ? "2 MB" : "64 KB", me.ram2mb ? "2 MB" : "64 KB"); add(b); }
	if (host.msh2 != me.msh2 || host.ssh2 != me.ssh2) add(tr("SH2 speed"));
	if (memcmp(host.pads, me.pads, sizeof(host.pads))) add(tr("joypad types / adapter"));
	if (host.sprite_over != me.sprite_over) add(tr("sprite limit"));
	if (host.sound != me.sound) add(host.sound ? tr("sound is off (on at the host)") : tr("sound"));
	if (host.rate != me.rate) { snprintf(b, sizeof(b), tr("sound rate: host %d, you %d"), host.rate, me.rate); add(b); }
	if (host.z80 != me.z80 || host.ym != me.ym || host.psg != me.psg || host.dac != me.dac) add(tr("sound chips on / off"));
	if (host.fix_cs != me.fix_cs) add(tr("Auto Fix Checksum"));
	if (host.magic_key != me.magic_key) add("Magic Key");
	return d;
}

// ---------------------------------------------------------------------------------------------------
// players and their INFO

struct Net_Info
{
	bool valid = false;
	std::string rom_md5;	// hex; "" = no game
	std::string rom_name;
	int system = 0;		// 0 none, 1 Genesis, 2 32X, 3 Sega CD
	bool stopped = false;	// the host stopped the game
	int maxp = 2;			// the host: how many players (the others watch; 20.12)
	Net_Settings set;
};

struct Net_Player
{
	std::string nick;
	uint32_t mask = 0;
	bool self = false;
	int ping = -1;		// ms to the server, as the player says ("PING")
	Net_Info info;
};

static mnp *net;
static std::vector<Net_Player> players;
static Net_Info my_info;
static bool playing;			// emulating the frames
static bool got_state;			// a state came while compatible
static std::string wait_reason;
static Net_Settings saved_settings;	// put back at the end
static bool settings_saved;
static int saved_paused;
static uint32_t net_frame;		// frames since the last state loaded
static uint32_t epoch;			// of the last state loaded (its CRC): the HASH lines name it
static std::string last_key;
static std::vector<unsigned char> state_buf;
static std::vector<unsigned char> pending_state;	// "load for all": sent by save_state
static bool stopped;			// the host: the game stopped ("Stop game", another ROM) until "Start for all"
static std::string auto_tried;		// the host's ROM we looked for in the history
static std::string pending_open;	// a ROM to open (after the frames of this step)
static int rom_gen, rom_gen_seen;	// ROMs opened (the same Game pointer can come again)
struct Hash_Rec { uint32_t epoch, frame; std::string md5; };
static std::deque<Hash_Rec> my_hashes;
static void *rom_id;			// Game, to see the ROM change
static unsigned int rom_size_seen;
static char rom_name_seen[512];
static int max_players = 2;		// ours, as the host ([Netplay] Max Players)
static unsigned connect_ms;		// connect_to: no answer in 10 s ends it
static bool remember_server;		// the address goes to the server history once joined
static int my_ping = -1;
static unsigned ping_ms;			// the last ping sent
static bool pinged;				// the first round trip went to the log
static std::string played_md5;		// the host: the game played (paused: "Continue", another: "Start")
static bool was_host;
// the host's pause at a frame (20.12): everyone stops before the same frame, so the states stay the same and
// a movie recorded goes on after the pause in the same part
static bool stop_pending;
static uint32_t stop_epoch, stop_frame;
static const uint32_t STOP_AHEAD = 30;	// frames: more than the lag between the players
static uint32_t dropped_mask;		// controllers given back for the host's number of players
static const int SERVER_HISTORY = 10;
static std::vector<std::string> server_history;

// the server of our own
static volatile int server_stop, server_listening;
static bool server_on;
static mednafen_server_config server_cfg;

// a thread and a lock, the same way on both
#ifdef _WIN32
static HANDLE server_thread;
static CRITICAL_SECTION log_cs;
static void lock_init(void) { static bool done; if (!done) { InitializeCriticalSection(&log_cs); done = true; } }
static void lock(void) { lock_init(); EnterCriticalSection(&log_cs); }	// the first call: in the main thread, before any other
static void unlock(void) { LeaveCriticalSection(&log_cs); }
static DWORD WINAPI server_proc(void *) { mednafen_server_run(&server_cfg); return 0; }
static bool thread_start(void) { server_thread = CreateThread(NULL, 0, server_proc, NULL, 0, NULL); return server_thread != NULL; }
static void thread_join(void) { WaitForSingleObject(server_thread, INFINITE); CloseHandle(server_thread); }
#else
static pthread_t server_thread;
static pthread_mutex_t log_mx = PTHREAD_MUTEX_INITIALIZER;
static void lock_init(void) {}
static void lock(void) { pthread_mutex_lock(&log_mx); }
static void unlock(void) { pthread_mutex_unlock(&log_mx); }
static void *server_proc(void *) { mednafen_server_run(&server_cfg); return NULL; }
static bool thread_start(void) { return pthread_create(&server_thread, NULL, server_proc, NULL) == 0; }
static void thread_join(void) { pthread_join(server_thread, NULL); }
#endif
struct Log_Lock { Log_Lock() { lock(); } ~Log_Lock() { unlock(); } };
static std::deque<std::string> server_log;
static std::string server_password;

// the window
static Fl_Double_Window *win;
static Fl_Input_Choice *in_server;	// the server with its history (20.12)
static Fl_Input *in_nick, *in_key, *in_chat;
static Fl_Secret_Input *in_password;
static Fl_Int_Input *in_port;
static Fl_Button *b_connect, *b_server, *b_start, *b_load, *b_ctrl, *b_open;
static Fl_Choice *ch_maxp;	// the number of players (the host)
static std::vector<std::string> list_nicks;	// the nick of each line of the list ("" for the headings)
static Fl_Button *b_hist;	// the ROM history as a menu (20.12; was a list)
static Fl_Choice *ch_ctrl;
static Fl_Text_Display *log_view;
static Fl_Text_Buffer *log_buf;
static Fl_Hold_Browser *list;
static Fl_Box *status_box;
// the netplay protocol: the emulator's id for the server; 1.1 since 28.12 (the I/O word reads, the reset button), 1.0 since
// the release 2.30 (before: 0.x). The server lets only the same id into a room (game)
#define NP_ID "Gens64 NP1.1"
// 29.12: why the server refused us (it says so before it closes the connection): the user's words for it
static std::string refused;

static void update_window(void);
enum { LOG_CHAT, LOG_SYSTEM, LOG_ERROR };
static void log_line(const char *text, int kind = -1);	// kind: LOG_CHAT, LOG_SYSTEM, LOG_ERROR; -1 by the text
static void net_timer(void *);
static void send_info(void);

static std::string hex(const uint8_t *d, int n)
{
	static const char *h = "0123456789abcdef";
	std::string s;
	for (int i = 0; i < n; i++)
	{
		s += h[d[i] >> 4];
		s += h[d[i] & 15];
	}
	return s;
}

static Net_Player *host_player(void)
{
	for (auto &p : players)
		if (p.mask & 1)
			return &p;
	return NULL;
}

static Net_Player *self_player(void)
{
	for (auto &p : players)
		if (p.self)
			return &p;
	return NULL;
}

static bool i_am_host(void)
{
	return net && (mnp_local_mask(net) & 1);
}

static int system_now(void)
{
	if (!Game)
		return 0;
	return SegaCD_Started ? 3 : _32X_Started ? 2 : 1;
}

// the game's id: the MD5 of the ROM as loaded; Sega CD: of the BIOS, the header of the disc and its
// tracks (the game itself is not in Rom_Data)
static void rom_md5(uint8_t out[16])
{
	mnp_md5 c;
	mnp_md5_init(&c);
	if (Game)
	{
		mnp_md5_update(&c, Rom_Data, Rom_Size);
		if (SegaCD_Started)
		{
			mnp_md5_update(&c, "SCD", 3);
			mnp_md5_update(&c, CD_Data, 0x200);
			for (int t = SCD.TOC.First_Track; t <= SCD.TOC.Last_Track && t - SCD.TOC.First_Track < 100; t++)
			{
				const _scd_track &k = SCD.TOC.Tracks[t - SCD.TOC.First_Track];
				uint8_t b[4] = { k.Type, k.MSF.M, k.MSF.S, k.MSF.F };
				mnp_md5_update(&c, b, 4);
			}
			// 25.12: the Sega CD with the 32X (from the disc, with a cartridge) and its RAM cartridge are other
			// games than the disc alone (the 32X could be chosen by hand: a client with the disc alone desynced)
			if (_32X_Started)
				mnp_md5_update(&c, "32X", 3);
			if (CD32X_RamCart)
				mnp_md5_update(&c, "RAM", 3);
		}
	}
	mnp_md5_final(&c, out);
}

static std::string rom_id_now(void)
{
	uint8_t m[16];
	rom_md5(m);
	return hex(m, 16);
}

std::string Netplay_Game_Id(void) { return rom_id_now(); }

// the games opened: File > History (fltk_history.cpp) keeps their ids, so that a client opens the host's
// game from it by itself
static std::string rom_for_id(const std::string &md5) { return History_Path_For_Id(md5); }

void Netplay_Rom_Opened(void)
{
	if (!Game)
		return;
	rom_gen++;
	if (win)
		update_window();
}

static void make_my_info(void)
{
	my_info.valid = true;
	my_info.system = system_now();
	my_info.stopped = stopped;
	if (Game)
	{
		my_info.rom_md5 = rom_id_now();
		my_info.rom_name = Rom_Name;
	}
	else
	{
		my_info.rom_md5.clear();
		my_info.rom_name.clear();
	}
	my_info.set = current_settings();
	rom_id = Game;
	rom_size_seen = Rom_Size;
	strcpy(rom_name_seen, Rom_Name);
}

// can I play with the host? (empty: yes)
static std::string compatible(void)
{
	Net_Player *h = host_player();
	if (!h)
		return tr("no host (controller 1 is free)");
	if (h->self)
	{
		if (!Game)
			return tr("open a game");
		return stopped ? tr("you paused the game") : "";
	}
	if (!h->info.valid)
		return tr("waiting for the host");
	if (h->info.rom_md5.empty())
		return tr("the host has no game");
	if (!Game || my_info.rom_md5 != h->info.rom_md5 || my_info.system != h->info.system)
		return tr_fmt("another game: the host plays \"%s\"", h->info.rom_name.c_str()) +
			(Game ? tr_fmt(" (yours: \"%s\")", Rom_Name) : std::string()) +
			(rom_for_id(h->info.rom_md5).empty() ? tr(" (not in your ROM history)") : "");
	if (h->info.stopped)
		return tr("the host paused the game");
	std::string d = settings_diff(h->info.set, current_settings());
	if (!d.empty())
		return tr_fmt("other settings: %s", d.c_str());
	return "";
}

// the host's settings, taken whenever ours differ and we have the host's game (25.12: they were taken
// only at "Start for all" and when opening the host's game; a later INFO of the host left the player
// waiting with "other settings", and a button to take them). The log says what was taken.
static void take_host_settings(void)
{
	Net_Player *h = host_player();
	if (!h || h->self || !h->info.valid || h->info.rom_md5.empty() || !Game ||
		my_info.rom_md5 != h->info.rom_md5 || my_info.system != h->info.system)
		return;
	Net_Settings c = current_settings();
	if (h->info.set == c)
		return;
	std::string d = settings_diff(h->info.set, c);
	if (!settings_saved)
	{
		saved_settings = c;
		settings_saved = true;
	}
	apply_settings(h->info.set);
	send_info();	// the host sees it and sends the state
	log_line(tr_fmt("* The host's settings taken: %s", d.c_str()).c_str(), LOG_SYSTEM);
}

static void update_playing(void)
{
	take_host_settings();
	std::string why = compatible();
	bool can = why.empty();
	if (i_am_host())
		got_state = got_state || can;	// the host plays its own game
	bool now = can && got_state && Game;
	if (!can)
		got_state = false;
	if (!now && can && !got_state)
		why = tr("waiting for the host's state");
	if (now != playing || why != wait_reason)
		Gui_Redraw_Screen();	// "Netplay paused" over the picture (Netplay_Pause_Text)
	if (now != playing)
	{
		playing = now;
		Net_Play = playing ? 1 : 0;
		if (playing)
			Paused = 0;
		// a movie recorded stays open while paused (20.12): no frames, nothing written
		Gui_Update_Menu();	// Record New Movie: only while playing (the menu of a player who is not the host too)
		if (playing && i_am_host() && Game)
			played_md5 = rom_id_now();
	}
	wait_reason = why;
	// the host's number of players: our controllers past it go back (we watch)
	Net_Player *h = host_player();
	if (net && mnp_joined(net) && h && !h->self && h->info.valid)
	{
		uint32_t extra = mnp_local_mask(net) & ~((1u << h->info.maxp) - 1) & ((1u << CONTROLLERS) - 1);
		if (extra && extra != dropped_mask)
		{
			mnp_drop(net, extra);
			log_line(tr_fmt("* %d players: you watch", h->info.maxp).c_str());
		}
		dropped_mask = extra;
	}
	update_window();
}

// "Netplay paused: why" over the picture while netplay does not emulate (20.12)
std::string Netplay_Pause_Text(std::string *why)
{
	why->clear();
	if (!net || playing)
		return "";
	if (!mnp_joined(net))
		return tr("Netplay: connecting...");
	*why = wait_reason;	// the second line, smaller (20.12)
	return tr("Netplay paused:");
}

// ---------------------------------------------------------------------------------------------------
// the service lines

static void send_service(const std::string &line)
{
	if (net && mnp_joined(net))
		mnp_text(net, (TAG + line).c_str());
}

static void send_info(void)
{
	make_my_info();
	const Net_Settings &s = my_info.set;
	char b[512];
	snprintf(b, sizeof(b), "INFO v=3 sys=%d stop=%d rom=%s region=%d m68k=%d ram=%d msh2=%d ssh2=%d pads=%x,%x,%x,%x,%x spr=%d snd=%d rate=%d "
		"z80=%d ym=%d psg=%d dac=%d ymhq=%d cdsync=%d fixcs=%d mkey=%d maxp=%d name=%s", my_info.system, (int) my_info.stopped,
		my_info.rom_md5.empty() ? "-" : my_info.rom_md5.c_str(), s.region, s.m68k, s.ram2mb, s.msh2, s.ssh2, s.pads[0],
		s.pads[1], s.pads[2], s.pads[3], s.pads[4], s.sprite_over, s.sound, s.rate, s.z80, s.ym, s.psg, s.dac, s.ym_hq,
		s.cd_sync, s.fix_cs, s.magic_key, max_players, my_info.rom_name.c_str());
	send_service(b);
}

static bool parse_info(const char *p, Net_Info &i)
{
	Net_Settings &s = i.set;
	char rom[64] = "";
	int n = 0, stop = 0;
	if (sscanf(p, "INFO v=3 sys=%d stop=%d rom=%63s region=%d m68k=%d ram=%d msh2=%d ssh2=%d pads=%x,%x,%x,%x,%x spr=%d snd=%d rate=%d "
		"z80=%d ym=%d psg=%d dac=%d ymhq=%d cdsync=%d fixcs=%d mkey=%d maxp=%d name=%n", &i.system, &stop, rom, &s.region, &s.m68k, &s.ram2mb, &s.msh2,
		&s.ssh2, &s.pads[0], &s.pads[1], &s.pads[2], &s.pads[3], &s.pads[4], &s.sprite_over, &s.sound, &s.rate, &s.z80, &s.ym,
		&s.psg, &s.dac, &s.ym_hq, &s.cd_sync, &s.fix_cs, &s.magic_key, &i.maxp, &n) < 25 || !n)
		return false;
	if (i.maxp < 1 || i.maxp > CONTROLLERS)
		i.maxp = 2;
	i.stopped = stop != 0;
	i.rom_md5 = strcmp(rom, "-") ? rom : "";
	i.rom_name = p + n;
	i.valid = true;
	return true;
}

static Net_Player *find(const char *nick)
{
	for (auto &p : players)
		if (p.nick == nick)
			return &p;
	return NULL;
}

// a hard reset for all that is a power-on (20.12, a movie from the start): the line "POWERON" comes before
// the command (the same client, the same order through the server); the ROM loaded again as a movie from
// the start does, the SRAM cleared (the netplay SRAM: Save_Netplay, written before), Genesis / 32X
static bool power_on_next;
extern "C" void Gens64_Clear_SRAM(void);	// Mem_M68k_asm.c: FF for flash / EEPROM saves

static void power_on(void)
{
	std::string rom = Recent_Rom[0];
	int was_net = Net_Play;
	if (Genesis_Started)
	{
		Pre_Load_Rom(NULL, rom.c_str());
		Gens64_Clear_SRAM();
	}
	else if (_32X_Started && !SegaCD_Started)
	{
		Pre_Load_Rom(NULL, rom.c_str());
		memset(SRAM, 0, sizeof(SRAM));
	}
	else
	{
		Gui_Hard_Reset();
		return;
	}
	Net_Play = was_net;	// Free_Rom clears it
	// the same ROM loaded again: not "another game" (check_rom_change would wait for a state; 20.12)
	rom_id = Game;
	rom_size_seen = Rom_Size;
	strcpy(rom_name_seen, Rom_Name);
	rom_gen_seen = rom_gen;
	FrameCount = 0;
	LagCount = 0;
	LagCountPersistent = 0;
	Core_Info_L("Genesis reseted", "Genesis reset");
	Gui_Update_Menu();
}

bool Netplay_Power_On(void)
{
	if (!net || !mnp_joined(net) || !(Genesis_Started || _32X_Started))
		return false;
	send_service("POWERON");
	mnp_command(net, MNP_CMD_POWER);
	log_line(tr("* Power-on for all, the game's SRAM cleared"));
	return true;
}

static void service(const char *nick, const char *line)
{
	Net_Player *p = find(nick);
	if (!strncmp(line, "INFO ", 5))
	{
		if (p)
		{
			bool was = p->info.valid;
			Net_Info old = p->info;
			parse_info(line, p->info);
			if (stop_pending && p == host_player() && !p->self)
				p->info.stopped = false;	// the pause comes at its frame
			// the host: a player who can play now and could not before gets the state
			if (i_am_host() && !p->self && playing && Game)
			{
				Net_Info &h = my_info;
				bool ok_now = p->info.rom_md5 == h.rom_md5 && p->info.system == h.system && p->info.set == current_settings();
				bool ok_before = was && old.rom_md5 == h.rom_md5 && old.system == h.system && old.set == current_settings();
				if (ok_now && !ok_before)
					mnp_send_state(net);
			}
			// the host's game is another: open it from the ROM history (once for each game of the host)
			if (p == host_player() && !p->self && p->info.valid && !p->info.rom_md5.empty() &&
				p->info.rom_md5 != auto_tried && (!Game || p->info.rom_md5 != my_info.rom_md5))
			{
				auto_tried = p->info.rom_md5;
				std::string path = rom_for_id(p->info.rom_md5);
				if (!path.empty())
					pending_open = path;
			}
		}
		update_playing();
		update_window();
	}
	else if (!strncmp(line, "START", 5))
	{
		// the host starts: its settings for everyone with its ROM; its state follows
		Net_Player *h = host_player();
		if (h && !h->self)
			h->info.stopped = false;
		if (h && !h->self && h->info.valid && Game && my_info.rom_md5 == h->info.rom_md5 &&
			my_info.system == h->info.system)
		{
			take_host_settings();
			log_line(tr("* The host started the game"));
		}
		update_playing();
	}
	else if (!strncmp(line, "HASH ", 5))
	{
		unsigned e = 0, f = 0;
		char md5[40] = "";
		if (sscanf(line, "HASH e=%x f=%u h=%32s", &e, &f, md5) == 3 && i_am_host() && playing && p && !p->self)
			for (auto &r : my_hashes)
				if (r.epoch == e && r.frame == f && r.md5 != md5)
				{
					static unsigned last_e = ~0u;
					if (last_e != e)	// one resync per state
					{
						last_e = e;
						char t[256];
						snprintf(t, sizeof(t), tr("* %s out of sync (frame %u): the host sent its state"), nick, f);
						log_line(t, LOG_ERROR);
						send_service(std::string("SAY ") + (t + 2));
						mnp_send_state(net);
					}
					break;
				}
	}
	else if (!strncmp(line, "STOP", 4))
	{
		Net_Player *h = host_player();
		unsigned e = 0, f = 0;
		if (h && !h->self && p == h)
		{
			if (sscanf(line, "STOP e=%x f=%u", &e, &f) == 2 && e == epoch && f > net_frame && playing)
			{
				stop_pending = true;	// at that frame (tick)
				stop_epoch = e;
				stop_frame = f;
			}
			else
			{
				h->info.stopped = true;
				log_line(tr("* The host paused the game"));
			}
		}
		update_playing();
	}
	else if (!strncmp(line, "PING ", 5))
	{
		if (p)
			p->ping = atoi(line + 5);
		update_window();
	}
	else if (!strncmp(line, "MAKEHOST ", 9))
	{
		// the host gives controller 1 to a watcher: the one named takes it (from the host)
		Net_Player *me = self_player();
		if (p && (p->mask & 1) && !p->self && me && me->nick == line + 9 && net)
		{
			mnp_take(net, 1);	// "You are the host" then (cb_players)
		}
	}
	else if (!strcmp(line, "POWERON"))
		power_on_next = true;	// the next hard reset for all is a power-on (a movie recorded from the start)
	else if (!strncmp(line, "SAY ", 4))
	{
		log_line((std::string("* ") + (line + 4)).c_str());
	}
}

// ---------------------------------------------------------------------------------------------------
// libmnp callbacks

// 29.12: mednafen-server's "Emulator (version) mismatch.  Game: <id>, You: <id>": another version of Gens64 in the room
// (the key's room), or another emulator in the room of the game (no key: the ROM's MD5)
static bool server_refusal(const char *text)
{
	static const char head[] = "Emulator (version) mismatch";
	if (strncmp(text, head, sizeof(head) - 1))
		return false;
	std::string t = text, game, you;
	size_t g = t.find("Game: "), y = t.find(", You: ");
	if (g != std::string::npos && y != std::string::npos && y > g)
	{
		game = t.substr(g + 6, y - g - 6);
		you = t.substr(y + 7);
	}
	auto trim = [](std::string &x) { while (!x.empty() && (x.back() == ' ' || x.back() == '.')) x.pop_back(); };
	trim(game);
	trim(you);
	if (game.compare(0, 7, "Gens64 ") == 0)
		refused = tr_fmt("The players in this room have another version of Gens64 (netplay protocol %s), yours is %s.\n"
			"Everyone needs the same version of Gens64.", game.substr(7).c_str(),
			(you.compare(0, 7, "Gens64 ") == 0 ? you.substr(7) : you).c_str());
	else
		refused = tr_fmt("This game is played on the server in another emulator (%s).\n"
			"Give a game key to have a room of your own.", game.empty() ? "?" : game.c_str());
	return true;
}

static void cb_text(void *, const char *nick, const char *text)
{
	if (!nick && server_refusal(text))
		return;	// said when the connection ends (net_timer)
	if (nick && !strncmp(text, TAG, strlen(TAG)))
	{
		service(nick, text + strlen(TAG));
		return;
	}
	std::string l = nick ? std::string("<") + nick + "> " + text : std::string("* ") + text;
	log_line(l.c_str());
}

static void cb_players(void *)
{
	const mnp_player *pl;
	int n = mnp_players(net, &pl);
	std::vector<Net_Player> now;
	bool someone_new = false;
	for (int i = 0; i < n; i++)
	{
		Net_Player p;
		p.nick = pl[i].nick;
		p.mask = pl[i].mask;
		p.self = pl[i].self != 0;
		Net_Player *old = find(pl[i].nick);
		if (old)
			p.info = old->info;
		else if (!p.self)
		{
			someone_new = true;
			log_line(tr_fmt("* %s joined", p.nick.c_str()).c_str());
		}
		now.push_back(p);
	}
	for (auto &o : players)
	{
		bool there = false;
		for (auto &p : now)
			there |= p.nick == o.nick;
		if (!there && !o.self)
		{
			// a player with a controller left: the host pauses the game for all (20.12); "Continue game" goes on
			// without them
			if (o.mask && net && (mnp_local_mask(net) & 1) && !stopped && playing)
			{
				stopped = true;
				log_line(tr_fmt("* %s left: the game is paused", o.nick.c_str()).c_str(), LOG_ERROR);
				send_service("STOP");
			}
			else
				log_line(tr_fmt("* %s left", o.nick.c_str()).c_str());
		}
	}
	for (auto &p : now)
		for (auto &o : players)
			if (o.nick == p.nick)
				p.ping = o.ping;
	players = now;
	if (someone_new || stopped)
		send_info();	// the newcomer must know us
	update_playing();
	// a new host (controller 1 taken, given or swapped): it sends its state to all, so that whoever waited
	// (the old host now watching, the players of a pause without a host) goes on from the same frame
	bool host = i_am_host();
	if (host && !was_host)
	{
		log_line(tr("* You are the host"));
		send_info();
		if (playing)
			mnp_send_state(net);
	}
	was_host = host;
}

static int cb_save(void *, void **data, size_t *size)
{
	if (!pending_state.empty())
	{
		*data = malloc(pending_state.size());
		memcpy(*data, &pending_state[0], pending_state.size());
		*size = pending_state.size();
		pending_state.clear();
		return 0;
	}
	if (!Game || !playing)
		return -1;	// nothing to give (the server asks another player)
	state_buf.resize(MAX_STATE_FILE_LENGTH);
	int len = Save_State_To_Buffer(&state_buf[0]);
	if (len <= 0)
		return -1;
	*data = malloc(len);
	memcpy(*data, &state_buf[0], len);
	*size = len;
	return 0;
}

// a state's MD5 without what is not the emulation: the host addresses, the frame counter of the movies
static void state_md5(std::vector<unsigned char> &b, int len, uint8_t md5[16])
{
	for (int i = 0; i < Gens64_State_Volatile_Count; i++)
		if (Gens64_State_Volatile[i][0] + Gens64_State_Volatile[i][1] <= len)
			memset(&b[Gens64_State_Volatile[i][0]], 0, Gens64_State_Volatile[i][1]);
	if (len >= 0x2247C)
		memset(&b[0x22478], 0, 4);
	mnp_md5 c;
	mnp_md5_init(&c);
	mnp_md5_update(&c, &b[0], len > 0 ? len : 0);
	mnp_md5_final(&c, md5);
}

static int cb_load(void *, const void *data, size_t size)
{
	update_playing();
	std::string why = compatible();
	if (!why.empty() || !Game || size > MAX_STATE_FILE_LENGTH)
		return -1;	// not for us: we wait
	// recording a movie (20.12): a state the same as ours (the host goes on after a pause) is not loaded, the
	// movie goes on in the same part (loading it would put the host's frame counter into the movie)
	bool same = false;
	if (Movie_Net_Recording())
	{
		std::vector<unsigned char> mine(MAX_STATE_FILE_LENGTH), theirs((const unsigned char *) data, (const unsigned char *) data + size);
		int len = Save_State_To_Buffer(&mine[0]);
		uint8_t a[16], b[16];
		if (len == (int) size)
		{
			state_md5(mine, len, a);
			state_md5(theirs, (int) size, b);
			same = !memcmp(a, b, 16);
		}
	}
	state_buf.assign(MAX_STATE_FILE_LENGTH, 0);
	memcpy(&state_buf[0], data, size);
	if (!same)
	{
		Movie_Net_Before();
		// 26.12: a state carries the types of the pads on ports 1 and 2 (Gens RR); in netplay they
		// are the host's settings, the same for all: a player's state made without the host's
		// adapter (4 Way Play, Teamplayer) took it off for everyone, the host's setting too
		unsigned pad1 = Controller_1_Type, pad2 = Controller_2_Type;
		if (!Load_State_From_Buffer(&state_buf[0]))
			return -1;
		Controller_1_Type = pad1;
		Controller_2_Type = pad2;
		Gens64_Mem_Replaced++;	// RAM Dump forgets its edits
	}
	mnp_md5 c;
	uint8_t m[16];
	mnp_md5_init(&c);
	mnp_md5_update(&c, data, size);
	mnp_md5_final(&c, m);
	epoch = m[0] | (m[1] << 8) | (m[2] << 16) | ((uint32_t) m[3] << 24);
	net_frame = 0;
	my_hashes.clear();
	got_state = true;
	update_playing();
	if (playing && !same)
		Movie_Net_Applied(MOVIE_NET_STATE);
	Gui_Redraw_Screen();
	return 0;
}

static void cb_command(void *, int cmd)
{
	if (!playing || !Game)
		return;
	Movie_Net_Before();
	bool on = cmd == MNP_CMD_POWER && power_on_next;
	if (cmd == MNP_CMD_POWER)
		power_on_next = false;
	if (cmd == MNP_CMD_RESET)
		Gui_Soft_Reset(true);	// the reset button (28.12: CPU > Reset, the console's; was the 68000 alone)
	else if (on)
		power_on();
	else if (cmd == MNP_CMD_POWER)
		Gui_Hard_Reset();
	Movie_Net_Applied(cmd == MNP_CMD_RESET ? MOVIE_NET_RESET : on ? MOVIE_NET_POWER_ON : MOVIE_NET_POWER);
}

static int cb_md5(void *, uint8_t md5[16])
{
	if (!playing)
		return -1;
	state_buf.resize(MAX_STATE_FILE_LENGTH);
	int len = Save_State_To_Buffer(&state_buf[0]);
	// without the bytes that hold host addresses: they differ between processes and builds (Windows and
	// Linux), not the emulation
	for (int i = 0; i < Gens64_State_Volatile_Count; i++)
		if (Gens64_State_Volatile[i][0] + Gens64_State_Volatile[i][1] <= len)
			memset(&state_buf[Gens64_State_Volatile[i][0]], 0, Gens64_State_Volatile[i][1]);
	// the frame counter of the movies (0x22478): not the emulation; a player recording a movie starts it
	// from 0 (20.12)
	if (len >= 0x2247C)
		memset(&state_buf[0x22478], 0, 4);
	mnp_md5 c;
	mnp_md5_init(&c);
	mnp_md5_update(&c, &state_buf[0], len > 0 ? len : 0);
	mnp_md5_final(&c, md5);
	return 0;
}

static void cb_ping(void *, unsigned ms)
{
	char t[256];	// 20.12: the Russian text did not fit in 64 bytes ("10 м")
	if (!pinged)
	{
		snprintf(t, sizeof(t), tr("* Round trip to the server: %u ms"), ms);
		log_line(t);
		pinged = true;
	}
	// to the others for their lists (20.12), when it changed
	if (my_ping < 0 || abs((int) ms - my_ping) >= 3)
	{
		snprintf(t, sizeof(t), "PING %u", ms);
		send_service(t);
	}
	my_ping = (int) ms;
	update_window();
}

// ---------------------------------------------------------------------------------------------------
// connect / disconnect, the server

bool Netplay_Active(void) { return net != NULL; }
bool Netplay_Playing(void) { return net && playing; }

static void end_session(const char *why, bool error = false)
{
	if (!net)
		return;
	mnp_close(net, "bye");
	net = NULL;
	Gens64_TMSS_Block = 0;
	SegaCD_Force_Accurate = 0;
	SegaCD_Select_Frame();
	remember_server = false;
	Fl::remove_timeout(net_timer);
	players.clear();
	playing = got_state = false;
	Net_Play = 0;
	Movie_Net_End();
	Save_Netplay_Next = 0;	// the game open keeps netplay's SRAM / BRAM until it is closed
	if (settings_saved)
	{
		apply_settings(saved_settings);
		settings_saved = false;
	}
	if (why && why[0])
		log_line((std::string("* ") + why).c_str(), error ? LOG_ERROR : LOG_SYSTEM);
	Core_Info("Netplay ended");
	update_window();
	Gui_Update_Menu();
}

static bool connect_to(const char *address, const char *nick, const char *key, const char *password)
{
	if (net)
		return false;
	if (!Game && !(key && key[0]))
	{
		fl_alert(tr("Open a game first, or give a game key.\n\nWithout a key the room is the game itself (its MD5)."));
		return false;
	}
	std::string host = address;
	int port = MNP_DEFAULT_PORT;
	size_t colon = host.rfind(':');
	if (colon != std::string::npos && host.find(':') == colon)	// host:port (not IPv6)
	{
		port = atoi(host.c_str() + colon + 1);
		host.erase(colon);
	}
	mnp_login l;
	memset(&l, 0, sizeof(l));
	mnp_md5 c;
	mnp_md5_init(&c);
	if (key && key[0])
	{
		mnp_md5_update(&c, "Gens64", 6);
		mnp_md5_update(&c, key, strlen(key));
	}
	else
		mnp_md5_update(&c, Rom_Data, Rom_Size);
	mnp_md5_final(&c, l.gameid);
	l.password = password;
	l.controllers = CONTROLLERS;
	for (int i = 0; i < CONTROLLERS; i++)
	{
		l.controller_size[i] = 2;
		l.controller_type[i] = 1;
	}
	l.local_players = 1;
	l.nick = nick && nick[0] ? nick : "Player";
	l.emulator = NP_ID;	// 1.1 since 28.12 (the I/O word reads, the reset button); 1.0 since the release 2.30 (before: 0.x; 0.2: the frame counter out of the hash; 0.3: INFO v=3)	// the version of the service lines: other versions do not meet
	l.fps = (CPU_Mode ? 50u : 60u) << 24;
	mnp_callbacks cb = { NULL, cb_text, cb_players, cb_save, cb_load, cb_command, cb_md5, cb_ping };
	char err[256];
	Gens64_TMSS_Block = 1;	// TMSS: the game starts at once in netplay (24.12)
	SegaCD_Force_Accurate = 1;	// the Sega CD's perfect synchro for everyone (24.12)
	SegaCD_Select_Frame();
	if (Game && TMSS_Used())
	{
		// the game was started with TMSS: a hard reset without it, so that everyone has the same machine
		// (the BIOS may still run, the A14101 / A14000 registers would differ)
		Gui_Hard_Reset();
		log_line(tr("* TMSS is off in netplay: the game was reset"), LOG_SYSTEM);
	}
	net = mnp_connect(host.c_str(), port, &l, &cb, err, sizeof(err));
	if (!net)
	{
		Gens64_TMSS_Block = 0;
		SegaCD_Force_Accurate = 0;
		SegaCD_Select_Frame();
		log_line((std::string("* ") + err).c_str(), LOG_ERROR);
		return false;
	}
	char t[512];
	snprintf(t, sizeof(t), "%s%s", tr_fmt("* Connecting to %s:%d", host.c_str(), port).c_str(),
		key && key[0] ? tr_fmt(", key %s", key).c_str() : "");
	log_line(t);
	last_key = key ? key : "";
	connect_ms = Core_Time_Ms();
	pinged = false;
	my_ping = -1;
	was_host = false;
	dropped_mask = 0;
	stop_pending = false;
	// netplay's own SRAM / BRAM (20.12): the game open now writes its own first, then netplay's
	if (Game && !Save_Netplay)
	{
		if (SegaCD_Started)
			Save_BRAM();
		Save_SRAM();
	}
	Save_Netplay_Next = 1;
	if (Game)
		Save_Netplay = 1;
	power_on_next = false;
	players.clear();
	playing = got_state = stopped = false;
	auto_tried.clear();
	pending_open.clear();
	my_hashes.clear();
	saved_paused = Paused;
	Fl::add_timeout(0.002, net_timer);
	update_window();
	Gui_Update_Menu();
	return true;
}

// the lines of the server's and the router's threads, into the log (main thread)
static void drain_logs(void)
{
	std::deque<std::string> lines;
	{
		Log_Lock g;
		lines.swap(server_log);
	}
	for (auto &l : lines)
	{
		if (l.find("IPv6") != std::string::npos)
			continue;	// a system without IPv6: the server listens on IPv4 anyway
		if (l[0] == '\2' && l.size() > 1 && l[1] == '\1')
			log_line(("* " + l.substr(2)).c_str(), LOG_ERROR);	// a problem of the router
		else if (l[0] == '\2')
			log_line(("* " + l.substr(1)).c_str());	// the router (fltk_netplay_nat.cpp)
		else
			log_line(("[server] " + l).c_str());
	}
}

static void drain_timer(void *)
{
	drain_logs();
	if (server_on)
		Fl::repeat_timeout(0.3, drain_timer);
}

static void router_log_cb(void *, const char *line)
{
	Log_Lock g;
	server_log.push_back(std::string("\2") + line);
}

static void server_log_cb(void *, const char *line)
{
	Log_Lock g;
	server_log.push_back(line);
}

static bool start_server(int port, const char *password)
{
	if (server_on)
		return true;
	server_password = password ? password : "";
	memset(&server_cfg, 0, sizeof(server_cfg));
	server_cfg.port = port;
	server_cfg.max_clients = 16;
	server_cfg.password = server_password.c_str();
	server_cfg.stop = &server_stop;
	server_cfg.listening = &server_listening;
	server_cfg.log = server_log_cb;
	server_stop = server_listening = 0;
	lock_init();
	if (!thread_start())
		return false;
	server_on = true;
	for (int i = 0; i < 100 && !server_listening; i++)
		Fl::wait(0.02);
	return server_listening != 0;
}

static void stop_server(void)
{
	if (!server_on)
		return;
	Nat_Close_Port();	// the port on the router: closed
	server_stop = 1;
	thread_join();
	server_on = false;
	server_listening = 0;
	Fl::remove_timeout(drain_timer);
	drain_logs();
}

// ---------------------------------------------------------------------------------------------------
// the frames (the main loop, fltk_main.cpp)

static uint8_t frame_in[CONTROLLERS * 2];
static bool frame_ready;

// Core_Read_Controllers in netplay: our input goes to the server, the frame's input to the pads
bool Netplay_Read_Controllers(void)
{
	if (!net || !frame_ready)
		return false;
	Input_Update();
	uint8_t mine[CONTROLLERS * 2];
	memset(mine, 0, sizeof(mine));
	uint32_t mask = mnp_local_mask(net);
	int k = 0;
	for (int c = 0; c < CONTROLLERS; c++)
		if (mask & (1u << c))
		{
			Input_Net_Read(k, &mine[k * 2]);	// our k-th controller: the keys of player k+1
			k++;
		}
	mnp_send_input(net, mine);
	// the pads of the game: 1, 2 or, with a Teamplayer / 4 Way Play on port 1, 1, 1B, 1C, 1D
	static const int pads_tp[4] = { 0, 2, 3, 4 }, pads_2[4] = { 0, 1, 2, 3 };
	const int *map = (Controller_1_Type & 0x10) ? pads_tp : pads_2;
	for (int c = 0; c < CONTROLLERS; c++)
		Input_Net_Set(map[c], &frame_in[c * 2]);
	return true;
}

static void check_rom_change(void)
{
	if (Game == rom_id && Rom_Size == rom_size_seen && !strcmp(Rom_Name, rom_name_seen) && rom_gen == rom_gen_seen)
		return;
	rom_gen_seen = rom_gen;
	std::string old = my_info.valid ? my_info.rom_md5 : "", now = Game ? rom_id_now() : "";
	if (now != old)
		Movie_Net_End();	// another game: the movie recorded ends
	if (now != old && !old.empty() && last_key.empty())
	{
		// without a key the room is the game itself (the MD5 of the ROM)
		end_session(tr("Another game opened: without a key netplay ends (with a key the host can change games)"));
		return;
	}
	bool was_stopped = stopped;
	if (now != old && i_am_host() && !old.empty())
	{
		stopped = true;
		log_line(tr("* Another game opened: the game is paused"));
	}
	send_info();	// then the host's settings by update_playing (take_host_settings)
	if (stopped && !was_stopped && i_am_host())
		send_service("STOP");
	got_state = false;
	update_playing();
}

// the frames of the server, by a timer of FLTK (net_timer): it runs inside the loops of menus, the
// Options windows, questions and file dialogs too, so that a player who opens one does not stop
// (the server does not wait: his pad froze for the others, then he caught up in a jump)
static void tick(void);
static bool tick_busy;

// the servers joined (20.12): [Netplay] Server History 1..10, the last first; the field's menu
static void server_menu(void)
{
	if (!in_server)
		return;
	Fl_Menu_Button *m = in_server->menubutton();
	m->clear();
	for (auto &a : server_history)
	{
		std::string l;
		for (char c : a)
		{
			if (c == '/' || c == '\\' || c == '&' || c == '_')
				l += '\\';
			l += c;
		}
		m->add(l.c_str());
	}
	if (!server_history.empty())
	{
		m->mode(m->size() - 2, m->mode(m->size() - 2) | FL_MENU_DIVIDER);
		m->add(tr("Clear the history"));
	}
}

static void save_server_history(void)
{
	for (int i = 0; i < SERVER_HISTORY; i++)
	{
		char key[32];
		snprintf(key, sizeof(key), "Server History %d", i + 1);
		Gui_Config_Set_Now("Netplay", key, i < (int) server_history.size() ? server_history[i].c_str() : "");
	}
}

static void load_server_history(void)
{
	server_history.clear();
	for (int i = 0; i < SERVER_HISTORY; i++)
	{
		char key[32], v[300];
		snprintf(key, sizeof(key), "Server History %d", i + 1);
		Ini_Get_String("Netplay", key, "", v, sizeof(v));
		if (v[0])
			server_history.push_back(v);
	}
}

static std::string server_typed;	// the address connect_to was given by the user

static void remember_server_address(void)
{
	remember_server = false;
	if (server_typed.empty())
		return;
	for (size_t i = 0; i < server_history.size(); i++)
		if (server_history[i] == server_typed)
		{
			server_history.erase(server_history.begin() + i);
			break;
		}
	server_history.insert(server_history.begin(), server_typed);
	if ((int) server_history.size() > SERVER_HISTORY)
		server_history.resize(SERVER_HISTORY);
	save_server_history();
	server_menu();
}

static void cb_server_field(Fl_Widget *, void *)
{
	// the menu's last item clears the history (chosen, the field got its text)
	if (!strcmp(in_server->value(), tr("Clear the history")))
	{
		server_history.clear();
		save_server_history();
		server_menu();
		in_server->value("");
	}
}

static void net_timer(void *)
{
	tick();
	if (net)
		Fl::repeat_timeout(0.002, net_timer);
}

void Netplay_Step(bool allow_sleep)
{
	Fl::wait(allow_sleep ? 0.005 : 0.0);	// the frames: net_timer
}

static void tick(void)
{
	if (!net || tick_busy)
		return;
	struct Busy { Busy() { tick_busy = true; } ~Busy() { tick_busy = false; } } busy;
	Input_Update();
	Hotkeys_Poll();
	drain_logs();
	if (mnp_poll(net, 0) == MNP_CLOSED && !mnp_joined(net))
	{
		// 29.12: what came before the server closed the connection (its reason: cb_text, server_refusal)
		while (mnp_next(net, frame_in) == MNP_FRAME)
			;
		if (!refused.empty())
		{
			std::string why = refused;
			refused.clear();
			end_session(why.c_str(), true);
			if (win && win->shown())
				Fl::first_window(win);	// the message over the netplay window (FLTK makes it transient for the first one)
			fl_alert("%s", why.c_str());
			return;
		}
		std::string e = mnp_error(net);
		// the reason the server gave came as text before
		end_session(tr(e.c_str()), true);	// libmnp's English, ours in the table
		return;
	}
	unsigned now_ms = Core_Time_Ms();
	if (!mnp_joined(net) && now_ms - connect_ms > 10000)
	{
		// 20.12: no answer (a wrong address, a closed port): not waiting for ever
		end_session(tr("The server does not answer"), true);
		return;
	}
	if (mnp_joined(net))
		check_rom_change();
	static bool was_joined;
	if (mnp_joined(net) && !was_joined)
	{
		was_joined = true;
		send_info();
		mnp_ping(net);
		ping_ms = now_ms;
		if (remember_server)
			remember_server_address();
	}
	if (!mnp_joined(net))
		was_joined = false;
	else if (now_ms - ping_ms > 5000)
	{
		ping_ms = now_ms;	// the round trip for the list, every 5 s
		mnp_ping(net);
	}
	if (Paused && playing)
		Paused = 0;	// no pause in netplay (the server does not wait)
	int emulated = 0;
	while (net && emulated < 10)
	{
		int r = mnp_next(net, frame_in);
		if (r == MNP_CLOSED)
		{
			end_session(mnp_error(net), true);
			return;
		}
		if (r != MNP_FRAME)
			break;
		if (stop_pending && (epoch != stop_epoch || net_frame >= stop_frame))
		{
			// the pause of the host: before this frame, for everyone the same
			stop_pending = false;
			if (epoch == stop_epoch && i_am_host())
			{
				stopped = true;
				send_info();
				log_line(tr("* You paused the game"));
			}
			else if (epoch == stop_epoch)
			{
				Net_Player *h = host_player();
				if (h && !h->self)
					h->info.stopped = true;
				log_line(tr("* The host paused the game"));
			}
			update_playing();
		}
		if (!playing || !Game)
		{
			uint8_t zero[CONTROLLERS * 2] = { 0 };
			mnp_send_input(net, zero);	// waiting: the server must hear from us
			continue;
		}
		frame_ready = true;
		Core_Emulate_Frame(1);
		frame_ready = false;
		Sound_Out_Frame(Sound_Out_Active());
		net_frame++;
		emulated++;
		static const char *desync = getenv("GENS64_NETPLAY_DESYNC");	// tests: break the sync once at this frame
		if (desync && net_frame == (uint32_t) atoi(desync) && !i_am_host())
		{
			Ram_68k[0x100] ^= 0x55;
			desync = NULL;
		}
		if (net_frame % HASH_EVERY == 0)
		{
			uint8_t m[16];
			if (cb_md5(NULL, m) == 0)
			{
				std::string h = hex(m, 16);
				static const char *dbg = getenv("GENS64_NETPLAY_HASHLOG");	// tests: the hashes on stderr
				if (dbg && dbg[0] == '1')
					fprintf(stderr, "nethash e=%x f=%u h=%s\n", epoch, net_frame, h.c_str());
				static const char *dump = getenv("GENS64_NETPLAY_DUMP");	// tests: the states, to compare
				if (dump && dump[0])
				{
					char n[1200];
					snprintf(n, sizeof(n), "%s/%08x_%06u.gs", dump, epoch, net_frame);
					FILE *f = fopen(n, "wb");
					if (f)
					{
						int len = Save_State_To_Buffer(&state_buf[0]);
						fwrite(&state_buf[0], 1, len > 0 ? len : 0, f);
						fclose(f);
					}
				}
				if (i_am_host())
				{
					my_hashes.push_back({ epoch, net_frame, h });
					if (my_hashes.size() > 32)
						my_hashes.pop_front();
				}
				else
				{
					char b[128];
					snprintf(b, sizeof(b), "HASH e=%x f=%u h=%s", epoch, net_frame, h.c_str());
					send_service(b);
				}
			}
		}
	}
	if (net && !pending_open.empty())
	{
		std::string p = pending_open;
		pending_open.clear();
		log_line(tr_fmt("* Opening the host's game: %s", Gui_History_Label(p.c_str()).c_str()).c_str());
		if (Gui_Open_Rom(p.c_str()) <= 0)
			log_line(tr("* Could not open it"), LOG_ERROR);
		return;
	}
	if (emulated)
	{
		if (Sound_Out_Active() && Sound_Out_Queued_Frames() > 8.0)
			Sound_Out_Clear();	// the server's clock and the sound card's drift apart
		Gui_Redraw_Screen();
	}
	bool lock = Netplay_Settings_Locked();
	static bool was_lock;
	if (lock != was_lock)
	{
		was_lock = lock;
		Gui_Update_Menu();	// the settings of the emulation greyed or back
	}
}

// the settings that change the emulation: not while playing (they would break the sync); the host may
// change them after "Stop game", and "Start for all" gives them to all
bool Netplay_Settings_Locked(void)
{
	return net && mnp_joined(net) && !(i_am_host() && stopped);
}

// Hard Reset / the reset of the 68000 in netplay: for all, through the server (Mednafen's commands)
bool Netplay_Reset(bool hard)
{
	if (!net || !mnp_joined(net))
		return false;
	mnp_command(net, hard ? MNP_CMD_POWER : MNP_CMD_RESET);
	log_line(hard ? tr("* Hard reset for all") : tr("* Reset for all"));
	return true;
}

bool Netplay_Controller_Used(int c)
{
	for (const Net_Player &p : players)
		if (p.mask & (1u << c))
			return true;
	return false;
}

void Netplay_Log(const char *text, bool error)
{
	log_line((std::string("* ") + text).c_str(), error ? LOG_ERROR : LOG_SYSTEM);
}

// Load State in netplay: the state goes to all (it is loaded when the server sends it back)
bool Netplay_Load_State_File(const char *name)
{
	if (!net || !mnp_joined(net))
		return false;
	FILE *f = fl_fopen(name, "rb");
	if (!f)
		return true;
	std::vector<unsigned char> d(MAX_STATE_FILE_LENGTH);
	size_t n = fread(&d[0], 1, d.size(), f);
	fclose(f);
	if (n)
	{
		d.resize(n);
		mnp_send_state_data(net, &d[0], n);
		log_line(tr("* State sent to all"));
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------
// the window

// the log (20.12): the players' lines as they were, the program's smaller, the problems red
static Fl_Text_Buffer *log_style;
static Fl_Text_Display::Style_Table_Entry log_styles[] = {
	{ FL_FOREGROUND_COLOR, FL_HELVETICA, 14, 0, 0 },	// 'A' chat
	{ FL_FOREGROUND_COLOR, FL_HELVETICA, 12, 0, 0 },	// 'B' the program, the server
	{ 0, FL_HELVETICA, 12, 0, 0 },					// 'C' a problem: #b8312f (set at the start)
};

// 27.12: the log keeps at most LOG_MAX_LINES (the oldest go), and the same program line again and
// again (only its numbers differ: "X out of sync (frame N)") stays one line with a count: a long game
// with a resync every few seconds made thousands of lines and the window slow
enum { LOG_MAX_LINES = 500, LOG_CUT_LINES = 100 };
static int log_lines, log_last_pos = -1, log_last_kind, log_last_count;
static std::string log_last_key;

static std::string log_key(const char *text)
{
	std::string k;
	for (; *text; text++)
		if (*text < '0' || *text > '9')
			k += *text;
	return k;
}

static void log_line(const char *text, int kind)
{
	if (log_buf)
	{
		if (kind < 0)
			kind = text[0] == '<' ? LOG_CHAT : LOG_SYSTEM;
		std::string key = log_key(text);
		std::string line = text;
		if (kind != LOG_CHAT && log_last_pos >= 0 && log_last_pos <= log_buf->length() && kind == log_last_kind
		    && key == log_last_key)
		{
			// the same line again: the last one shows the newest text and how many times
			char n[32];
			snprintf(n, sizeof(n), " (x%d)", ++log_last_count);
			line += n;
			log_buf->remove(log_last_pos, log_buf->length());
			if (log_style)
				log_style->remove(log_last_pos, log_style->length());
		}
		else
		{
			log_last_key = key;
			log_last_kind = kind;
			log_last_count = 1;
			log_last_pos = log_buf->length();
			if (++log_lines > LOG_MAX_LINES)
			{
				int cut = log_buf->skip_lines(0, LOG_CUT_LINES);
				log_buf->remove(0, cut);
				if (log_style)
					log_style->remove(0, cut);
				log_lines -= LOG_CUT_LINES;
				log_last_pos -= cut;
			}
		}
		log_buf->append(line.c_str());
		log_buf->append("\n");
		if (log_style)
			log_style->append(std::string(line.size() + 1, (char) ('A' + kind)).c_str());
		if (log_view)
		{
			log_view->insert_position(log_buf->length());
			log_view->show_insert_position();
		}
	}
	else
		fprintf(stderr, "netplay: %s\n", text);
}

static void update_window(void)
{
	if (!win)
		return;
	bool joined = net && mnp_joined(net);
	b_connect->label(net ? tr("Disconnect") : tr("Connect"));
	b_server->label(server_on ? tr("Stop server") : tr("Start server"));
	in_server->activate();
	if (net)
	{
		in_server->deactivate();
		in_nick->deactivate();
		in_key->deactivate();
		in_password->deactivate();
	}
	else
	{
		in_nick->activate();
		in_key->activate();
		in_password->activate();
	}
	if (server_on)
		in_port->deactivate();
	else
		in_port->activate();
	// the list (20.12): the players by their controllers, then those who watch by their names
	int top = list->topline();
	list->clear();
	list_nicks.clear();
	auto ping = [](const Net_Player &p) {
		int ms = p.self ? my_ping : p.ping;
		return ms >= 0 ? " (" + tr_fmt("%d ms", ms) + ")" : std::string();	// "(...)" in the table: not translated
	};
	std::vector<const Net_Player *> pl, wa;
	for (auto &p : players)
		(p.mask ? pl : wa).push_back(&p);
	auto first_ctl = [](const Net_Player *p) { int c = 0; while (c < 32 && !(p->mask & (1u << c))) c++; return c; };
	std::sort(pl.begin(), pl.end(), [&](const Net_Player *a, const Net_Player *b) { return first_ctl(a) < first_ctl(b); });
	std::sort(wa.begin(), wa.end(), [](const Net_Player *a, const Net_Player *b) { return a->nick < b->nick; });
	if (!pl.empty())
	{
		list->add((std::string("@b") + tr("Players")).c_str());
		list_nicks.push_back("");
	}
	for (const Net_Player *p : pl)
	{
		std::string ctl;
		for (int c = 0; c < CONTROLLERS; c++)
			if (p->mask & (1u << c))
				ctl += (ctl.empty() ? "P" : ",P") + std::to_string(c + 1);
		std::string s = ctl + ((p->mask & 1) ? std::string(" - ") + tr("host") : std::string()) + " - " + p->nick + ping(*p);
		if ((p->mask & 1) && p->info.valid && !p->info.rom_name.empty())
			s += " - " + p->info.rom_name;
		list->add(("@." + s).c_str());
		list_nicks.push_back(p->nick);
	}
	if (!wa.empty())
	{
		list->add((std::string("@b") + tr("Watching")).c_str());
		list_nicks.push_back("");
	}
	for (const Net_Player *p : wa)
	{
		std::string s = p->nick + ping(*p);
		if (p->info.valid && !p->info.rom_name.empty())
			s += " - " + p->info.rom_name;
		list->add(("@." + s).c_str());
		list_nicks.push_back(p->nick);
	}
	if (top > 0 && top <= list->size())
		list->topline(top);
	if (History_Count())
		b_hist->activate();
	else
		b_hist->deactivate();
	std::string st;
	if (!net)
		st = tr("Not connected");
	else if (!joined)
		st = tr("Connecting...");
	else if (playing)
	{
		st = i_am_host() ? tr("Playing (you are the host)") : tr("Playing");
		Net_Player *gp = host_player();
		std::string game = gp && gp->info.valid ? gp->info.rom_name : Game ? Rom_Name : "";
		if (!game.empty())
			st += "\n" + tr_fmt("Game: %s", game.c_str());
	}
	else
		st = tr_fmt("Waiting: %s", wait_reason.c_str());
	status_box->copy_label(st.c_str());
	bool host = joined && i_am_host();
	// one button of the host (20.12): "Start game" (a new game), "Pause game", "Continue game"
	if (host && Game && (stopped || playing)) b_start->activate(); else b_start->deactivate();
	b_start->label(!host || !stopped ? tr("Pause game") : (Game && rom_id_now() == played_md5 ? tr("Continue game") : tr("Start game")));
	Net_Player *hp = host_player();
	ch_maxp->value((host || !hp || !hp->info.valid ? max_players : hp->info.maxp) - 1);
	if (host) ch_maxp->activate(); else ch_maxp->deactivate();
	if (joined && playing) b_load->activate(); else b_load->deactivate();
	if (joined) { b_ctrl->activate(); ch_ctrl->activate(); } else { b_ctrl->deactivate(); ch_ctrl->deactivate(); }
	{
		int c = ch_ctrl->value();
		uint32_t mine = joined ? mnp_local_mask(net) : 0;
		b_ctrl->label(c >= CONTROLLERS ? tr("Watch") : (mine & (1u << c)) ? tr("Release") : tr("Take"));
		if (c >= CONTROLLERS && !mine)
			b_ctrl->deactivate();
	}
	if (joined) in_chat->activate(); else in_chat->deactivate();
	win->redraw();
}

static void cb_connect(Fl_Widget *, void *)
{
	if (net)
	{
		end_session(tr("Disconnected"));
		return;
	}
	// 20.12: an empty address is said here ("Unknown host:" before)
	std::string a = in_server->value();
	while (!a.empty() && (a.back() == ' ' || a.back() == '\t'))
		a.pop_back();
	while (!a.empty() && (a[0] == ' ' || a[0] == '\t'))
		a.erase(0, 1);
	if (a.empty())
	{
		log_line(tr("* Enter the server's address (host or host:port)"), LOG_ERROR);
		in_server->take_focus();
		return;
	}
	in_server->value(a.c_str());
	Gui_Config_Set_Now("Netplay", "Server", a.c_str());
	Gui_Config_Set_Now("Netplay", "Nick", in_nick->value());
	Gui_Config_Set_Now("Netplay", "Game Key", in_key->value());
	if (connect_to(a.c_str(), in_nick->value(), in_key->value(), in_password->value()))
	{
		server_typed = a;
		remember_server = true;	// into the history once joined
	}
}

static void cb_server(Fl_Widget *, void *)
{
	if (server_on)
	{
		if (net)
			end_session(tr("Server stopped"));
		stop_server();
		log_line(tr("* Server stopped"));
		update_window();
		return;
	}
	int port = atoi(in_port->value());
	if (port <= 0 || port > 65535)
		port = MNP_DEFAULT_PORT;
	Gui_Config_Set_Now("Netplay", "Server Port", in_port->value());
	if (!start_server(port, in_password->value()))
	{
		log_line(tr("* The server could not start (is the port taken?)"), LOG_ERROR);
		stop_server();
		update_window();
		return;
	}
	char t[256];
	snprintf(t, sizeof(t), tr("* Server started on port %d. Opening the port on the router..."), port);
	log_line(t);
	Nat_Open_Port(port, router_log_cb, NULL);
	Fl::add_timeout(0.3, drain_timer);
	// we connect to it first: we are the host (controller 1)
	if (!net)
	{
		char a[64];
		snprintf(a, sizeof(a), "127.0.0.1:%d", port);
		connect_to(a, in_nick->value(), in_key->value(), in_password->value());
	}
	update_window();
}

static void cb_chat(Fl_Widget *, void *)
{
	if (net && mnp_joined(net) && in_chat->value()[0])
	{
		mnp_text(net, in_chat->value());
		in_chat->value("");
	}
}

static void cb_stop(Fl_Widget *, void *);

static void cb_start(Fl_Widget *, void *)
{
	if (!net || !i_am_host() || !Game)
		return;
	if (!stopped)
	{
		cb_stop(NULL, NULL);	// the same button pauses (20.12)
		return;
	}
	bool go_on = Game && rom_id_now() == played_md5;
	stopped = false;
	update_playing();	// we play: save_state gives the state
	send_info();
	send_service("START");
	mnp_send_state(net);	// after START: everyone with the ROM took the settings
	log_line(go_on ? tr("* The game goes on") : tr("* Game started"));
}

static void cb_stop(Fl_Widget *, void *)
{
	if (!net || !i_am_host() || stopped || stop_pending)
		return;
	if (playing)
	{
		// at a frame a little ahead: the same for all (20.12)
		stop_pending = true;
		stop_epoch = epoch;
		stop_frame = net_frame + STOP_AHEAD;
		char b[64];
		snprintf(b, sizeof(b), "STOP e=%x f=%u", stop_epoch, stop_frame);
		send_service(b);
		return;
	}
	stopped = true;
	send_info();
	send_service("STOP");
	log_line(tr("* You paused the game"));
	update_playing();
}

// Escape / Pause in netplay (20.12): the host pauses or goes on for all; false: not the host
bool Netplay_Toggle_Pause(void)
{
	if (!net || !mnp_joined(net) || !i_am_host() || !Game)
		return false;
	cb_start(NULL, NULL);
	return true;
}

static void cb_maxp(Fl_Widget *, void *)
{
	if (!net || !i_am_host())
	{
		max_players = ch_maxp->value() + 1;
		Gui_Config_Set_Now("Netplay", "Max Players", std::to_string(max_players).c_str());
		return;
	}
	max_players = ch_maxp->value() + 1;
	Gui_Config_Set_Now("Netplay", "Max Players", std::to_string(max_players).c_str());
	// fewer: who has a controller past it watches (they give it back themselves); the game pauses
	bool someone = false;
	for (auto &p : players)
		if (p.mask >> max_players)
			someone = true;
	if (someone && !stopped && playing)
	{
		stopped = true;
		send_service("STOP");
		log_line(tr("* Fewer players: the game is paused"));
	}
	send_info();
	update_playing();
}

// the host, a right click in the list: "Make host" (20.12). A player: controller 1 and theirs are swapped;
// one who watches: takes controller 1, the host watches.
static void make_host(const std::string &nick)
{
	Net_Player *p = find(nick.c_str());
	if (!p || p->self || !net || !i_am_host())
		return;
	if (p->mask)
	{
		int c = 0;
		while (!(p->mask & (1u << c)))
			c++;
		mnp_swap(net, 0, c);
	}
	else
		send_service("MAKEHOST " + nick);
	log_line(tr_fmt("* %s is the host now", nick.c_str()).c_str());
}

static void cb_list(Fl_Widget *, void *)
{
	if (Fl::event_button() != FL_RIGHT_MOUSE || Fl::event() != FL_PUSH && Fl::event() != FL_RELEASE)
		return;
	int n = list->value();
	if (n <= 0 || n > (int) list_nicks.size())
		return;
	std::string nick = list_nicks[n - 1];
	Net_Player *p = find(nick.c_str());
	if (nick.empty() || !p || p->self || !net || !i_am_host())
		return;
	bool same = p->info.valid && !p->info.rom_md5.empty() && p->info.rom_md5 == my_info.rom_md5;
	Fl_Menu_Item m[] = { { tr("Make host"), 0, NULL, NULL, same ? 0 : FL_MENU_INACTIVE }, { 0 } };
	const Fl_Menu_Item *r = m[0].popup(Fl::event_x(), Fl::event_y());
	if (r)
		make_host(nick);
}

static void cb_open(Fl_Widget *, void *)
{
	Gui_Open_Rom(NULL);
}

// the history as in File > History (its ROMs and images: a pair is not played in netplay yet), a smaller
// font; the host's game in bold
static void cb_hist(Fl_Widget *w, void *)
{
	Net_Player *hp = host_player();
	std::string want = hp && !hp->self && hp->info.valid ? hp->info.rom_md5 : "";
	std::vector<std::string> labels;
	std::vector<int> at;
	for (int i = 0; i < History_Count() && (int) at.size() < HISTORY_MENU; i++)
	{
		if (History_Get(i).kind == 'P')
			continue;
		std::string l;
		for (char c : History_Label(i))
		{
			if (c == '&')
				l += '&';	// not the underlined key
			l += c;
		}
		labels.push_back(l);
		at.push_back(i);
	}
	std::vector<Fl_Menu_Item> m;
	for (int i = 0; i < (int) labels.size(); i++)
	{
		bool host = !want.empty() && History_Is_Id(at[i], want);
		Fl_Menu_Item it = { labels[i].c_str(), 0, NULL, (void *) (intptr_t) (i + 1), 0, FL_NORMAL_LABEL,
			host ? FL_HELVETICA_BOLD : FL_HELVETICA, 12, FL_FOREGROUND_COLOR };
		m.push_back(it);
	}
	if (m.empty())
		return;
	Fl_Menu_Item end = { 0 };
	m.push_back(end);
	const Fl_Menu_Item *r = m[0].popup(b_open->x(), w->y() + w->h());	// under "Load Content..."
	if (r)
		History_Open(at[(intptr_t) r->user_data() - 1]);
}

static void cb_load(Fl_Widget *, void *)
{
	Fl_Native_File_Chooser fc;
	fc.title(tr("Load state for all"));
	fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
	fc.filter(tr_filter("State Files\t*.{gs0,gs1,gs2,gs3,gs4,gs5,gs6,gs7,gs8,gs9,gst}\nAll Files\t*").c_str());
	Gui_Chooser_Start(fc, State_Dir, NULL);
	if (fc.show() == 0)
		Netplay_Load_State_File(fc.filename());
}

static void cb_ctrl(Fl_Widget *, void *)
{
	if (!net)
		return;
	int c = ch_ctrl->value();
	if (c < 0)
		return;
	uint32_t mine = mnp_local_mask(net);
	Net_Player *h = host_player();
	int maxp = i_am_host() ? max_players : h && h->info.valid ? h->info.maxp : CONTROLLERS;
	if (c < CONTROLLERS && c >= maxp && !(mine & (1u << c)))
	{
		log_line(tr_fmt("* %d players at most", maxp).c_str(), LOG_ERROR);
		return;
	}
	if (c < CONTROLLERS && (mine & (1u << c)))
		mnp_drop(net, 1u << c);		// ours: give it back
	else if (c < CONTROLLERS)
		mnp_take(net, 1u << c);		// from whoever has it, ours too
	else
		mnp_drop(net, mine);		// watch only
}

static void cb_ctrl_choice(Fl_Widget *, void *)
{
	update_window();
}

static void cb_close(Fl_Widget *w, void *)
{
	w->hide();
}

void Gui_Netplay_Window(void)
{
	if (!win)
	{
		win = new Fl_Double_Window(700, 485, tr("Netplay (Mednafen protocol)"));
		in_server = new Fl_Input_Choice(70, 10, 175, 25, tr("Server:"));
		in_server->callback(cb_server_field);
		in_server->when(FL_WHEN_CHANGED);
		in_server->tooltip(tr("host or host:port of a Mednafen netplay server (port 4046 if not given)"));
		in_nick = new Fl_Input(330, 10, 120, 25, tr("Nick:"));
		b_connect = new Fl_Button(545, 10, 145, 25, tr("Connect"));	// not Return: Enter in the game must not disconnect
		b_connect->callback(cb_connect);
		in_key = new Fl_Input(70, 40, 175, 25, tr("Key:"));
		in_key->tooltip(tr("Players with the same key meet in one room whatever their ROMs: Gens64 tells what differs,\n"
			"and the host can change the game in the room.\n"
			"Empty: the room is the game itself (players with other ROMs do not meet; another game ends netplay)."));
		in_password = new Fl_Secret_Input(330, 40, 120, 25, tr("Password:"));
		in_password->tooltip(tr("The server's password, if it asks for one. Starting your own server: the password players will enter (empty: none)"));
		in_port = new Fl_Int_Input(495, 40, 45, 25, tr("Port:"));
		b_server = new Fl_Button(545, 40, 145, 25, tr("Start server"));
		b_server->callback(cb_server);
		b_server->tooltip(tr("Start a server of your own (mednafen-server) in Gens64 and connect to it: you are the host.\n"
			"Others connect to your address; from the Internet the TCP port must be open on the router."));
		log_buf = new Fl_Text_Buffer();
		log_style = new Fl_Text_Buffer();
		log_styles[LOG_ERROR].color = fl_rgb_color(0xB8, 0x31, 0x2F);
		log_view = new Fl_Text_Display(10, 75, 420, 300);
		log_view->buffer(log_buf);
		log_view->highlight_data(log_style, log_styles, 3, 'A', NULL, NULL);
		log_view->wrap_mode(Fl_Text_Display::WRAP_AT_BOUNDS, 0);
		list = new Fl_Hold_Browser(440, 75, 250, 205);
		list->textsize(12);	// more lines fit (20.12)
		list->callback(cb_list);
		list->when(FL_WHEN_CHANGED | FL_WHEN_NOT_CHANGED);
		list->tooltip(tr("Host: a right click on a player with your game - \"Make host\""));
		b_open = new Fl_Button(440, 285, 220, 25, tr("Load Content..."));
		b_open->callback(cb_open);
		b_hist = new Fl_Button(664, 285, 26, 25, "@-22>");
		b_hist->labelcolor(FL_FOREGROUND_COLOR);
		b_hist->callback(cb_hist);
		b_hist->tooltip(tr("ROM history (the host's game in bold)"));
		ch_ctrl = new Fl_Choice(440, 315, 155, 25);
		ch_ctrl->add(tr("Player 1|Player 2|Player 3|Player 4|Watch only"));
		ch_ctrl->value(1);
		ch_ctrl->callback(cb_ctrl_choice);
		b_ctrl = new Fl_Button(600, 315, 90, 25, tr("Take"));
		b_ctrl->callback(cb_ctrl);
		b_ctrl->tooltip(tr("Take this controller (from whoever has it; you can have several),\n"
			"give it back (Release) if it is yours, or give back all and just watch"));
		in_chat = new Fl_Input(10, 380, 420, 25);
		in_chat->when(FL_WHEN_ENTER_KEY_ALWAYS);
		in_chat->callback(cb_chat);
		b_start = new Fl_Button(440, 375, 150, 25, tr("Pause game"));
		b_start->callback(cb_start);
		b_start->tooltip(tr("Host: pause the game for all, go on (everyone gets your state, the same frame),\n"
			"or start another game you opened; the pause key (F1) does the same"));
		ch_maxp = new Fl_Choice(650, 375, 40, 25, tr("Players:"));
		ch_maxp->add("1|2|3|4");
		ch_maxp->labelsize(12);
		ch_maxp->callback(cb_maxp);
		ch_maxp->tooltip(tr("Host: how many players; who joins past it watches"));
		max_players = Ini_Get_Int("Netplay", "Max Players", 2);
		if (max_players < 1 || max_players > CONTROLLERS)
			max_players = 2;
		ch_maxp->value(max_players - 1);
		b_load = new Fl_Button(440, 405, 250, 25, tr("Load State..."));
		b_load->callback(cb_load);
		b_load->tooltip(tr("Load a state for all players (F8 / Load State in netplay does the same)"));
		status_box = new Fl_Box(10, 435, 425, 45);
		status_box->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_WRAP | FL_ALIGN_TOP);
		// 29.12: the protocol (players meet only with the same one)
		Fl_Box *proto = new Fl_Box(440, 460, 250, 20);
		proto->copy_label(tr_fmt("Protocol: %s", NP_ID).c_str());
		proto->align(FL_ALIGN_RIGHT | FL_ALIGN_INSIDE);
		proto->labelsize(11);
		proto->labelcolor(fl_inactive(FL_FOREGROUND_COLOR));
		proto->tooltip(tr("Players meet only with the same netplay protocol (the same version of Gens64)"));
		win->callback(cb_close);
		win->end();
		win->resizable(log_view);
		char v[256];
		load_server_history();
		server_menu();
		Ini_Get_String("Netplay", "Server", "", v, sizeof(v));
		in_server->value(v);
		Ini_Get_String("Netplay", "Nick", "", v, sizeof(v));
		in_nick->value(v);
		Ini_Get_String("Netplay", "Game Key", "", v, sizeof(v));
		in_key->value(v);
		Ini_Get_String("Netplay", "Server Port", "4046", v, sizeof(v));
		in_port->value(v);
		Gui_Place_Tool_Window(win);
	}
	update_window();
	win->show();
}

// -netplay host[:port] [-nick N] [-netkey K] [-netserver PORT]: connect (and start a server) at startup
void Netplay_Command_Line(const char *server, const char *nick, const char *key, int server_port)
{
	Gui_Netplay_Window();
	if (nick)
		in_nick->value(nick);
	if (key)
		in_key->value(key);
	if (server_port > 0)
	{
		char p[16];
		snprintf(p, sizeof(p), "%d", server_port);
		in_port->value(p);
		cb_server(NULL, NULL);
	}
	else if (server)
	{
		in_server->value(server);
		if (connect_to(server, in_nick->value(), in_key->value(), in_password->value()))
		{
			server_typed = server;
			remember_server = true;
		}
	}
}

void Netplay_Quit(void)
{
	end_session(NULL);
	stop_server();
}
