// gens64: the temporary files of gens-fltk (host_temp.cpp): one folder for each running program,
// <TEMP>/gens64-<process id>/, removed at the exit; the folders of programs that are no longer running
// (a crash, a kill) are removed at the start
#ifndef HOST_TEMP_H
#define HOST_TEMP_H

#include <string>

// <TEMP>/gens64-<pid>/<sub>/ (made if missing), with the separator '/' at the end
std::string Host_Temp_Dir(const char *sub);
// at the start: the folders and files of gens64 in <TEMP> whose program is gone
void Host_Temp_Cleanup(void);
// at the exit: the folder of this program
void Host_Temp_Remove_All(void);

#endif
