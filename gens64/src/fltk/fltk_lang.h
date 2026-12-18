// gens-fltk: the language of the interface (English, Russian)
// The texts are in English in the code; tr() gives the text in the language of the interface.
// The Russian texts: fltk_lang_ru.inc (made by tools/l10n/gen_lang.py from docs/l10n/ru.csv).
#ifndef GENS_FLTK_LANG_H
#define GENS_FLTK_LANG_H

#include <string>

class Fl_Menu_;
typedef void (Fl_Callback)(class Fl_Widget *, void *);

enum { LANG_SYSTEM = 0, LANG_EN = 1, LANG_RU = 2 };

const char *tr(const char *en);		// the text in the language of the interface (en itself when there is none)
std::string tr_path(const char *path);	// a menu path: each part ("&File/&Open ROM...")
std::string tr_fmt(const char *en, ...)	// printf of tr(en)
#ifdef __GNUC__
	__attribute__((format(printf, 1, 2)))
#endif
	;
std::string tr_filter(const char *filter);	// the names of a filter of files ("Name\t*.ext\nName2\t*")
// Fl_Menu_::add / find_index with the path in the language of the interface
int Lang_Menu_Add(Fl_Menu_ *m, const char *path, int shortcut, Fl_Callback *cb, void *data = 0, int flags = 0);
int Lang_Menu_Find(const Fl_Menu_ *m, const char *path);

int Lang_Setting(void);			// LANG_SYSTEM / LANG_EN / LANG_RU: as set by the user ([FLTK] Language)
bool Lang_Russian(void);		// the interface is in Russian now
void Lang_Set(int setting);		// sets the language (does not rebuild what is shown: Gui_Lang_Changed)
unsigned Lang_Generation(void);		// changes with the language: windows made once rebuild themselves on it

#endif
