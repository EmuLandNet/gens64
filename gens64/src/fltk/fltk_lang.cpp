// gens-fltk: the language of the interface (fltk_lang.h)
#include "fltk_lang.h"

#include <FL/Fl.H>
#include <FL/Fl_Menu_.H>
#include <FL/fl_ask.H>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unordered_map>
#ifdef __APPLE__
#pragma push_macro("min")
#pragma push_macro("max")
#undef min
#undef max	// core_compat.h's macros out of the system headers
#include <CoreFoundation/CoreFoundation.h>
#pragma pop_macro("max")
#pragma pop_macro("min")
#endif
#ifdef _WIN32
#include <windows.h>
#endif

static const char *const ru_table[][2] = {
#include "fltk_lang_ru.inc"
};

static int setting = LANG_SYSTEM;
static bool russian = false;
static unsigned generation = 1;

static const std::unordered_map<std::string, const char *> &ru_map()
{
	static std::unordered_map<std::string, const char *> m;
	if (m.empty())
		for (auto &e : ru_table)
			m.emplace(e[0], e[1]);
	return m;
}

// the language of the system: Russian or not
static bool system_russian(void)
{
#ifdef _WIN32
	return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN;
#elif defined(__APPLE__)
	// macOS (25.12): the first of the preferred languages (a program started from the Finder has no LANG)
	bool ru = false;
	CFArrayRef langs = CFLocaleCopyPreferredLanguages();
	if (langs)
	{
		if (CFArrayGetCount(langs) > 0)
		{
			char buf[16] = "";
			CFStringGetCString((CFStringRef) CFArrayGetValueAtIndex(langs, 0), buf, sizeof(buf), kCFStringEncodingUTF8);
			ru = !strncmp(buf, "ru", 2);
		}
		CFRelease(langs);
	}
	return ru;
#else
	// as setlocale: LC_ALL, then LC_MESSAGES, then LANG; LANGUAGE (a list) first when set
	const char *v = getenv("LANGUAGE");
	if (!v || !*v) v = getenv("LC_ALL");
	if (!v || !*v) v = getenv("LC_MESSAGES");
	if (!v || !*v) v = getenv("LANG");
	return v && !strncmp(v, "ru", 2);
#endif
}

const char *tr(const char *en)
{
	if (!russian || !en || !*en)
		return en;
	auto &m = ru_map();
	auto it = m.find(en);
	return it == m.end() ? en : it->second;
}

std::string tr_path(const char *path)
{
	if (!russian || !path)
		return path ? path : "";
	std::string out, part;
	auto flush = [&]() {
		const char *t = tr(part.c_str());
		if (t != part.c_str() && strcmp(t, part.c_str()))
			for (const char *c = t; *c; c++)	// a '/' of the translation is not a level of the menu
			{
				if (*c == '/' || *c == '\\')
					out += '\\';
				out += *c;
			}
		else
			out += part;
		part.clear();
	};
	for (const char *c = path; *c; c++)
	{
		if (*c == '\\' && c[1])	// "\/": a '/' in the name; kept as written
		{
			part += *c++;
			part += *c;
		}
		else if (*c == '/')
		{
			flush();
			out += '/';
		}
		else
			part += *c;
	}
	flush();
	return out;
}

std::string tr_fmt(const char *en, ...)
{
	char buf[2048];
	va_list ap;
	va_start(ap, en);
	vsnprintf(buf, sizeof(buf), tr(en), ap);
	va_end(ap);
	return buf;
}

std::string tr_filter(const char *filter)
{
	std::string out;
	for (const char *c = filter; c && *c;)
	{
		const char *tab = strchr(c, '\t'), *nl = strchr(c, '\n');
		if (!nl)
			nl = c + strlen(c);
		if (tab && tab < nl)
			out += tr(std::string(c, tab).c_str()) + std::string(tab, nl);
		else
			out += std::string(c, nl);
		if (*nl)
			out += *nl++;
		c = nl;
	}
	return out;
}

int Lang_Menu_Add(Fl_Menu_ *m, const char *path, int shortcut, Fl_Callback *cb, void *data, int flags)
{
	return m->add(tr_path(path).c_str(), shortcut, cb, data, flags);
}

int Lang_Menu_Find(const Fl_Menu_ *m, const char *path)
{
	return m->find_index(tr_path(path).c_str());
}

int Lang_Setting(void) { return setting; }
bool Lang_Russian(void) { return russian; }
unsigned Lang_Generation(void) { return generation; }

void Lang_Set(int s)
{
	setting = s == LANG_EN || s == LANG_RU ? s : LANG_SYSTEM;
	bool ru = setting == LANG_RU || (setting == LANG_SYSTEM && system_russian());
	if (ru != russian)
		generation++;
	russian = ru;
	ru_map();	// made here: tr() is also called from the thread of the port mapping (fltk_netplay_nat.cpp)
	// the buttons of fl_choice / fl_alert and the like
	fl_ok = tr("OK");
	fl_cancel = tr("Cancel");
	fl_yes = tr("Yes");
	fl_no = tr("No");
	fl_close = tr("Close");
}
