// gens64: archives in the programs of hostlib (host_archives.cpp)
#ifndef HOST_ARCHIVES_H
#define HOST_ARCHIVES_H

#include <string>
#include <vector>

// the interface asks which file of an archive to open: the index in names, -1 cancelled
// (by default the first; gens-fltk shows a list, as the ArchiveFileChooser of Gens.exe)
extern int (*Host_Archive_Choose)(const char *type, const std::vector<std::string> &names);

// the progress of an unpacking (stage 0: begins, 1: fraction 0..1, 2: done); false at stage 1 cancels.
// NULL: none (gens-fltk shows a window when it takes more than a second)
extern bool (*Host_Archive_Progress)(int stage, double fraction, const char *name);

#endif
