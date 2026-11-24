// gens64: the Windows side of core_host.h (what the emulation core needs from the interface) and
// Gens64_MessageBox (gens64_msgbox.h). docs/core-split.md.
#include <windows.h>
#include <stdio.h>
#include "core_host.h"
#include "hashlog.h"

// MessageBox for the interface: a plain MessageBoxA; in -batch the text goes to stderr and the
// default button is returned, so batch playback never blocks on a modal dialog
extern "C" int WINAPI Gens64_MessageBox(HWND hWnd, LPCSTR text, LPCSTR caption, UINT type)
{
	if (!Gens64_Batch())
		return MessageBoxA(hWnd, text, caption, type);
	fprintf(stderr, "[batch] %s: %s\n", caption ? caption : "", text ? text : "");
	char note[300];
	_snprintf(note, sizeof(note), "dialog: %s", caption ? caption : "");
	note[sizeof(note) - 1] = 0;
	HashLog_Note(note);
	// what pressing Enter on the dialog would do
	int second = (type & MB_DEFMASK) == MB_DEFBUTTON2, third = (type & MB_DEFMASK) == MB_DEFBUTTON3;
	switch (type & MB_TYPEMASK)
	{
		case MB_OKCANCEL:       return second ? IDCANCEL : IDOK;
		case MB_YESNO:          return second ? IDNO : IDYES;
		case MB_YESNOCANCEL:    return third ? IDCANCEL : second ? IDNO : IDYES;
		case MB_RETRYCANCEL:    return second ? IDCANCEL : IDRETRY;
		case MB_ABORTRETRYIGNORE: return third ? IDIGNORE : second ? IDRETRY : IDABORT;
		default:                return IDOK;
	}
}

extern "C" void Core_Message(const char *caption, const char *text)
{
	Gens64_MessageBox(GetActiveWindow(), text, caption, MB_OK | MB_ICONWARNING);
}

extern "C" void Core_Exit(int code)
{
	ExitProcess(code); // skips WM_CLOSE handling, so the configuration is not saved
}
