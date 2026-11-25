// gens64: the Open ROM dialog (moved from Rom.cpp: the loading itself is Open_Rom, in the core).
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "gens.h"
#include "G_main.h"
#include "Rom.h"
#include "OpenArchive.h"

extern int File_Type_Index;

int Get_Rom(void *hWnd_)
{
	HWND hWnd = (HWND) hWnd_;	// gens64: the header (core) has no HWND
	char Name[1024];
	OPENFILENAME ofn;
	int sys;

	SetCurrentDirectory(Gens_Path);

	memset(Name, 0, 1024);
	memset(&ofn, 0, sizeof(OPENFILENAME));

	ofn.lStructSize = sizeof(OPENFILENAME);
	ofn.hwndOwner = hWnd;
	ofn.hInstance = ghInstance;
	ofn.lpstrFile = Name;
	ofn.nMaxFile = 1023;
	ofn.lpstrTitle = "Open ROM";

	const char* supportedArchives = GetSupportedFormatsFilter();

	char filterString [2048];
	char* filterPtr = filterString;
	#define APPEND_FILTER(x) filterPtr += 1 + sprintf(filterPtr, "%s", x)
	#define EXTEND_FILTER(x) filterPtr--; APPEND_FILTER(x)

	APPEND_FILTER("Sega CD / 32X / Genesis files");
	APPEND_FILTER("*.bin;*.smd;*.gen;*.md;*.32x;*.cue;*.iso;*.raw;*.chd");
	EXTEND_FILTER(supportedArchives);
	APPEND_FILTER("Genesis roms (*.smd *.bin *.gen *.md)");
	APPEND_FILTER("*.smd;*.bin;*.gen;*.md");
	EXTEND_FILTER(supportedArchives);
	APPEND_FILTER("32X roms (*.32x)");
	APPEND_FILTER("*.32x;*32x*.bin;*32x*.gen;*32x*.md;*32x*.smd");
	//EXTEND_FILTER(supportedArchives); // same as this but replace "*" with "*32x*" :
	filterPtr--; const char* arcptr = supportedArchives; while(*arcptr) { if(*arcptr == '*') { *filterPtr++ = '*'; *filterPtr++ = '3'; *filterPtr++ = '2'; *filterPtr++ = 'x'; } *filterPtr++ = *arcptr++; } *filterPtr++ = 0;
	APPEND_FILTER("Sega CD images (*.cue *.iso *.bin *.raw *.chd)");
	APPEND_FILTER("*.cue;*.iso;*.bin;*.raw;*.chd");
	EXTEND_FILTER(supportedArchives); // not recommended for SegaCD but it should work to some degree...
	APPEND_FILTER("Compressed only");
	APPEND_FILTER(supportedArchives + 1);
	APPEND_FILTER("Uncompressed only");
	APPEND_FILTER("*.bin;*.smd;*.gen;*.md;*.32x;*.cue;*.iso;*.raw;*.chd");
	APPEND_FILTER("Tagged with [!]");
	APPEND_FILTER("*[!]*.bin;*[!]*.smd;*[!]*.gen;*[!]*.md;*[!]*.32x;*[!]*.cue;*[!]*.iso;*[!]*.raw;*[!]*.chd;*[!]*.zip;*[!]*.rar;*[!]*.7z");
	APPEND_FILTER("All Files");
	APPEND_FILTER("*.*");
	APPEND_FILTER("");

	#undef APPEND_FILTER
	#undef EXTEND_FILTER
	assert((filterPtr - filterString) < sizeof(filterString));
	ofn.lpstrFilter = filterString;

	ofn.nFilterIndex = File_Type_Index;
	ofn.lpstrInitialDir = Rom_Dir;
	ofn.lpstrDefExt = "smd";
	ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;

	if (GetOpenFileName(&ofn) == NULL) return 0;

	return Open_Rom(Name, ofn.nFilterIndex);
}
