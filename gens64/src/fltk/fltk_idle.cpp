// gens64: the screen does not go dark during a game (24.12). The keyboard and the mouse reset the idle
// time of the system, a joypad does not (X11, Windows): playing with a joypad, the screen saver or the
// power management turned the monitor off. While a game runs (open, not paused; netplay too) gens-fltk
// asks the system not to; paused, without a game and at the exit it lets go (as video players do).
//   Linux (X11, through XWayland on Wayland): D-Bus org.freedesktop.ScreenSaver.Inhibit (KDE also on
//     Wayland, XFCE, LXQt, Cinnamon, MATE), else the portal org.freedesktop.portal.Inhibit (GNOME); libdbus
//     is loaded at run time (libdbus-1.so.3), none: no D-Bus. And XResetScreenSaver every 30 s (Xorg's own
//     screen saver and DPMS without a desktop).
//   macOS (25.12): IOPMAssertionCreateWithName (PreventUserIdleDisplaySleep).
//   Windows: SetThreadExecutionState (the display and the system stay on), and the main window refuses
//     SC_SCREENSAVE / SC_MONITORPOWER (the screen saver: the function does not stop it).
#include <string.h>
#include <string>
#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#ifndef __APPLE__
#include <FL/platform.H>	// fl_xid, fl_display (not needed on macOS)
#endif

#include "fltk_gui.h"
#include "core_host.h"

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#pragma push_macro("min")
#pragma push_macro("max")
#undef min
#undef max	// core_compat.h's macros out of the system headers
#include <IOKit/pwr_mgt/IOPMLib.h>	// macOS (25.12): a power assertion
#pragma pop_macro("max")
#pragma pop_macro("min")
#else
#include <dlfcn.h>
#include <stdint.h>
#include <X11/Xlib.h>
#endif

static bool inhibited;		// asked the system
static double idle_since;	// not running since (the hold stays a few seconds: frame advance, menus)

static double now_s(void)
{
	return Core_Time_Ms() / 1000.0;
}

#ifdef _WIN32

static HWND sub_hwnd;
static WNDPROC old_proc;

static LRESULT CALLBACK main_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
	if (m == WM_SYSCOMMAND && inhibited && ((w & 0xFFF0) == SC_SCREENSAVE || (w & 0xFFF0) == SC_MONITORPOWER))
		return 0;	// refused
	return CallWindowProcW(old_proc, h, m, w, l);
}

// the main window's procedure: subclassed once it exists (again if it was made anew)
static void subclass(void)
{
	Fl_Window *w = Gui_Main_Window();
	HWND h = w && w->shown() ? fl_xid(w) : NULL;
	if (!h || h == sub_hwnd)
		return;
	if (sub_hwnd && IsWindow(sub_hwnd) && old_proc)
		SetWindowLongPtrW(sub_hwnd, GWLP_WNDPROC, (LONG_PTR) old_proc);
	old_proc = (WNDPROC) SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR) main_proc);
	sub_hwnd = old_proc ? h : NULL;
}

static void sys_inhibit(bool on)
{
	SetThreadExecutionState(on ? (ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED) : ES_CONTINUOUS);
}

static void sys_tick(void) { subclass(); }

#elif defined(__APPLE__)

// macOS: IOPMAssertionCreateWithName (the display does not sleep), released when not running
static IOPMAssertionID mac_assertion;
static bool mac_held;

static void sys_inhibit(bool on)
{
	if (on && !mac_held)
		mac_held = IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep, kIOPMAssertionLevelOn,
			CFSTR("Gens64: a game is running"), &mac_assertion) == kIOReturnSuccess;
	else if (!on && mac_held)
	{
		IOPMAssertionRelease(mac_assertion);
		mac_held = false;
	}
}

static void sys_tick(void) {}

#else

// ---- libdbus (the few functions used), loaded at run time ----
struct DBusErr { const char *name, *message; unsigned int dummy; void *padding; };
struct DBusIter { void *d[16]; };	// DBusMessageIter: 14 words in libdbus, room to spare
enum { BUS_SESSION = 0, T_INVALID = 0, T_STRING = 's', T_UINT32 = 'u', T_OBJECT = 'o', T_ARRAY = 'a' };
static struct
{
	void *lib;
	void *(*bus_get)(int, DBusErr *);
	void (*set_exit)(void *, unsigned);
	void *(*new_call)(const char *, const char *, const char *, const char *);
	unsigned (*append_args)(void *, int, ...);
	void (*iter_init_append)(void *, DBusIter *);
	unsigned (*iter_append_basic)(DBusIter *, int, const void *);
	unsigned (*iter_open)(DBusIter *, int, const char *, DBusIter *);
	unsigned (*iter_close)(DBusIter *, DBusIter *);
	void *(*call)(void *, void *, int, DBusErr *);
	unsigned (*send)(void *, void *, uint32_t *);
	void (*flush)(void *);
	unsigned (*get_args)(void *, DBusErr *, int, ...);
	void (*unref)(void *);
	void (*err_init)(DBusErr *);
	void (*err_free)(DBusErr *);
	void *conn;
	bool tried;
} db;

static bool dbus_load(void)
{
	if (db.tried)
		return db.conn != NULL;
	db.tried = true;
	db.lib = dlopen("libdbus-1.so.3", RTLD_LAZY | RTLD_LOCAL);
	if (!db.lib)
		return false;
#define SYM(f, n) if (!(*(void **) &db.f = dlsym(db.lib, n))) return false
	SYM(bus_get, "dbus_bus_get");
	SYM(set_exit, "dbus_connection_set_exit_on_disconnect");
	SYM(new_call, "dbus_message_new_method_call");
	SYM(append_args, "dbus_message_append_args");
	SYM(iter_init_append, "dbus_message_iter_init_append");
	SYM(iter_append_basic, "dbus_message_iter_append_basic");
	SYM(iter_open, "dbus_message_iter_open_container");
	SYM(iter_close, "dbus_message_iter_close_container");
	SYM(call, "dbus_connection_send_with_reply_and_block");
	SYM(send, "dbus_connection_send");
	SYM(flush, "dbus_connection_flush");
	SYM(get_args, "dbus_message_get_args");
	SYM(unref, "dbus_message_unref");
	SYM(err_init, "dbus_error_init");
	SYM(err_free, "dbus_error_free");
#undef SYM
	DBusErr e;
	db.err_init(&e);
	db.conn = db.bus_get(BUS_SESSION, &e);	// shared with others in the process (SDL): not closed
	db.err_free(&e);
	if (db.conn)
		db.set_exit(db.conn, 0);	// the session bus gone: not the end of the program
	return db.conn != NULL;
}

static uint32_t ss_cookie;	// org.freedesktop.ScreenSaver
static std::string portal_handle;	// org.freedesktop.portal.Inhibit: the request

static bool ss_inhibit(void)
{
	void *m = db.new_call("org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver", "Inhibit");
	if (!m)
		return false;
	const char *app = "Gens64", *why = "Playing a game";
	db.append_args(m, T_STRING, &app, T_STRING, &why, T_INVALID);
	DBusErr e;
	db.err_init(&e);
	void *r = db.call(db.conn, m, 1000, &e);
	db.unref(m);
	bool ok = false;
	if (r)
	{
		uint32_t c = 0;
		ok = db.get_args(r, &e, T_UINT32, &c, T_INVALID) && c;
		if (ok)
			ss_cookie = c;
		db.unref(r);
	}
	db.err_free(&e);
	return ok;
}

static bool portal_inhibit(void)
{
	void *m = db.new_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.Inhibit", "Inhibit");
	if (!m)
		return false;
	DBusIter it, dict;
	const char *window = "";
	uint32_t flags = 8;	// idle
	db.iter_init_append(m, &it);
	db.iter_append_basic(&it, T_STRING, &window);
	db.iter_append_basic(&it, T_UINT32, &flags);
	db.iter_open(&it, T_ARRAY, "{sv}", &dict);	// no options
	db.iter_close(&it, &dict);
	DBusErr e;
	db.err_init(&e);
	void *r = db.call(db.conn, m, 1000, &e);
	db.unref(m);
	bool ok = false;
	if (r)
	{
		const char *h = NULL;
		ok = db.get_args(r, &e, T_OBJECT, &h, T_INVALID) && h;
		if (ok)
			portal_handle = h;
		db.unref(r);
	}
	db.err_free(&e);
	return ok;
}

// the release: no answer awaited
static void dbus_release(void)
{
	if (ss_cookie)
	{
		void *m = db.new_call("org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver", "UnInhibit");
		if (m)
		{
			db.append_args(m, T_UINT32, &ss_cookie, T_INVALID);
			db.send(db.conn, m, NULL);
			db.unref(m);
		}
		ss_cookie = 0;
	}
	if (!portal_handle.empty())
	{
		void *m = db.new_call("org.freedesktop.portal.Desktop", portal_handle.c_str(), "org.freedesktop.portal.Request", "Close");
		if (m)
		{
			db.send(db.conn, m, NULL);
			db.unref(m);
		}
		portal_handle.clear();
	}
	db.flush(db.conn);
}

static void sys_inhibit(bool on)
{
	if (!dbus_load())
		return;
	if (on)
	{
		if (!ss_inhibit())
			portal_inhibit();
	}
	else
		dbus_release();
}

// Xorg's own screen saver and DPMS (no desktop): its idle time reset every 30 s
static void sys_tick(void)
{
	static double last;
	double t = now_s();
	if (inhibited && fl_display && t - last >= 30)
	{
		last = t;
		XResetScreenSaver(fl_display);
		XFlush(fl_display);
	}
}

#endif

// every pass of the main loop: running = a game emulated (open, not paused)
void Idle_Inhibit_Update(bool running)
{
	double t = now_s();
	if (running)
	{
		idle_since = t;
		if (!inhibited)
		{
			inhibited = true;
			sys_inhibit(true);
		}
	}
	else if (inhibited && t - idle_since > 5)
	{
		inhibited = false;
		sys_inhibit(false);
	}
	if (inhibited)
		sys_tick();
}

// the exit
void Idle_Inhibit_Quit(void)
{
	if (inhibited)
	{
		inhibited = false;
		sys_inhibit(false);
	}
}

#if !defined(_WIN32) && !defined(__APPLE__)
// 28.12: for the full screen of fltk_window.cpp (fs_windows): another window of Gens64 "transient for" the main window
// (owner NULL: not any more), so the window manager keeps it over the full screen window
#include <X11/Xatom.h>

unsigned long X11_Window_Id(Fl_Window *w)
{
	return w && w->shown() ? (unsigned long) fl_xid(w) : 0;
}

void X11_Set_Transient(Fl_Window *w, Fl_Window *owner)
{
	if (!fl_display || !w || !w->shown())
		return;
	if (owner && owner->shown())
		XSetTransientForHint(fl_display, fl_xid(w), fl_xid(owner));
	else
		XDeleteProperty(fl_display, fl_xid(w), XA_WM_TRANSIENT_FOR);
	XFlush(fl_display);
}
#endif
