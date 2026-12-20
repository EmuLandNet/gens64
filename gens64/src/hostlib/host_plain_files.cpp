// gens64: files without archives (core_host.h: Core_Obtain_File, Core_Release_Temp_Files,
// Core_File_Is_Archive) for the programs that do not unpack 7z/zip/rar (gens-movietest, gens-fltk).
#include <stdio.h>
#include <string.h>

#include "core_host.h"

// files: no archives, a file is itself (what ObtainFile does for a file that is not an archive)
extern "C" int Core_Obtain_File(const char *Name, char *LogicalName, char *PhysicalName, const char *category, const char **ignoreExtensions, int numIgnoreExtensions)
{
	strcpy(LogicalName, Name);
	strcpy(PhysicalName, Name);
	FILE *f = fopen(Name, "rb");
	if (!f) return 0;
	fclose(f);
	return 1;
}

extern "C" void Core_Release_Temp_Files(const char *category, const char *exceptName) {}
extern "C" int Core_File_Is_Archive(const char *Name) { return 0; }
extern "C" int Core_Obtain_Archive_Member(const char *, const char *, char *, const char *) { return 0; }
