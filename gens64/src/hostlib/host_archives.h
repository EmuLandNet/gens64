// gens64: archives in the programs of hostlib (host_archives.cpp)
#ifndef HOST_ARCHIVES_H
#define HOST_ARCHIVES_H

#include <string>
#include <vector>

// the interface asks which file of an archive to open: the index in names, -1 cancelled
// (by default the first; gens-fltk shows a list, as the ArchiveFileChooser of Gens.exe)
extern int (*Host_Archive_Choose)(const char *type, const std::vector<std::string> &names);

// the progress of an unpacking (stage 0: begins, fraction = the total in bytes; 1: fraction 0..1; 2: done); false at stage 1 cancels.
// NULL: none (gens-fltk shows a window when it takes more than a second)
extern bool (*Host_Archive_Progress)(int stage, double fraction, const char *name);

// the file to open in an archive, chosen (as Core_Obtain_File) but not unpacked (20.12: a dropped archive
// unpacked once): 1 and Logical = "archive|member", 0 not an archive (or a path inside one given), -1 none
// chosen or the archive unreadable
int Host_Archive_Member(const char *name, char *logical, int size, const char **ignoreExtensions, int numIgnoreExtensions);
bool Host_Archive_List(const char *name, std::vector<std::string> &names);	// the files of an archive

#endif
