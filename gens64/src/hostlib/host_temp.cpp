// gens64: the temporary files of gens-fltk (host_temp.h). Everything of one program goes to
// <TEMP>/gens64-<process id>/ (shaders/: the joined chain of fltk_shaders.cpp; archives/: the files
// unpacked by host_archives.cpp), removed at the exit. A program that crashed or was killed leaves its
// folder: the next start removes the folders of the programs that no longer run, and the names of the
// older versions (gens64-shaders-<pid>/, gens-<category>-<pid>-<n>.<ext> files). Several programs at once
// (netplay) each have their own folder and do not touch the others'.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <process.h>
#include <direct.h>
#define getpid _getpid
#else
#include <unistd.h>
#include <dirent.h>
#include <signal.h>
#include <errno.h>
#include <sys/stat.h>
#endif

#include "host_temp.h"
#include "host_win_utf8.h"

static std::string temp_base(void)
{
#ifdef _WIN32
	char p[MAX_PATH * 4] = "";
	wchar_t w[MAX_PATH + 1] = L"";
	// UTF-8 (24.12): a user name with Cyrillic letters is in the path
	if (!GetTempPathW(MAX_PATH + 1, w) || !Host_Wide_To_Utf8(w, p, sizeof(p)))
		strcpy(p, ".\\");
	std::string d = p;
	for (char &c : d)
		if (c == '\\')
			c = '/';
#else
	const char *t = getenv("TMPDIR");
	std::string d = t && *t ? t : "/tmp";
#endif
	if (d.empty() || d.back() != '/')
		d += '/';
	return d;
}

static void make_dir(const std::string &d)
{
#ifdef _WIN32
	_mkdir(d.c_str());
#else
	mkdir(d.c_str(), 0700);
#endif
}

static std::string own_dir(void)
{
	return temp_base() + "gens64-" + std::to_string((unsigned) getpid()) + "/";
}

std::string Host_Temp_Dir(const char *sub)
{
	static bool registered = false;
	if (!registered)
	{
		atexit(Host_Temp_Remove_All);
		registered = true;
	}
	std::string d = own_dir();
	make_dir(d);
	if (sub && *sub)
	{
		d += sub;
		d += '/';
		make_dir(d);
	}
	return d;
}

// the names in a folder (files and folders, without . and ..); is_dir alongside
static void list_dir(const std::string &dir, std::vector<std::string> &names, std::vector<bool> &is_dir)
{
#ifdef _WIN32
	WIN32_FIND_DATAW fd;
	wchar_t *w = Host_Utf8_To_Wide((dir + "*").c_str());	// UTF-8 names (24.12)
	HANDLE h = w ? FindFirstFileW(w, &fd) : INVALID_HANDLE_VALUE;
	free(w);
	if (h == INVALID_HANDLE_VALUE)
		return;
	do
	{
		char name[MAX_PATH * 4];
		if (!Host_Wide_To_Utf8(fd.cFileName, name, sizeof(name)) || !strcmp(name, ".") || !strcmp(name, ".."))
			continue;
		names.push_back(name);
		is_dir.push_back((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
	}
	while (FindNextFileW(h, &fd));
	FindClose(h);
#else
	DIR *d = opendir(dir.c_str());
	if (!d)
		return;
	while (struct dirent *e = readdir(d))
	{
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		struct stat st;
		bool folder = lstat((dir + e->d_name).c_str(), &st) == 0 && S_ISDIR(st.st_mode);
		names.push_back(e->d_name);
		is_dir.push_back(folder);
	}
	closedir(d);
#endif
}

static void remove_tree(const std::string &dir)	// dir ends with '/'
{
	std::vector<std::string> names;
	std::vector<bool> is_dir;
	list_dir(dir, names, is_dir);
	for (size_t i = 0; i < names.size(); i++)
	{
		if (is_dir[i])
			remove_tree(dir + names[i] + "/");
		else
			remove((dir + names[i]).c_str());
	}
	std::string d = dir.substr(0, dir.size() - 1);
#ifdef _WIN32
	_rmdir(d.c_str());
#else
	rmdir(d.c_str());
#endif
}

void Host_Temp_Remove_All(void)
{
	std::string d = own_dir();
	std::vector<std::string> names;
	std::vector<bool> is_dir;
	list_dir(d, names, is_dir);	// only if it exists
	remove_tree(d);
}

static bool process_alive(unsigned pid)
{
	if (pid == (unsigned) getpid())
		return true;
#ifdef _WIN32
	HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
	if (!h)
		return GetLastError() == ERROR_ACCESS_DENIED;	// it exists (another user's)
	DWORD code = 0;
	bool alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
	CloseHandle(h);
	return alive;
#else
	return kill((pid_t) pid, 0) == 0 || errno == EPERM;
#endif
}

// "<prefix><digits>[rest]": the number, or 0
static unsigned pid_after(const std::string &name, const char *prefix, std::string *rest = NULL)
{
	size_t n = strlen(prefix);
	if (name.compare(0, n, prefix) != 0)
		return 0;
	size_t i = n;
	unsigned v = 0;
	while (i < name.size() && name[i] >= '0' && name[i] <= '9')
		v = v * 10 + (unsigned) (name[i++] - '0');
	if (i == n)
		return 0;
	if (rest)
		*rest = name.substr(i);
	return v;
}

void Host_Temp_Cleanup(void)
{
	std::string base = temp_base();
	std::vector<std::string> names;
	std::vector<bool> is_dir;
	list_dir(base, names, is_dir);
	for (size_t i = 0; i < names.size(); i++)
	{
		const std::string &n = names[i];
		std::string rest;
		unsigned pid;
		if (is_dir[i])
		{
			// gens64-<pid> (now), gens64-shaders-<pid> (before 20.12)
			if ((pid = pid_after(n, "gens64-shaders-", &rest)) == 0)
				pid = pid_after(n, "gens64-", &rest);
			if (pid && rest.empty() && !process_alive(pid))
				remove_tree(base + n + "/");
			continue;
		}
		// the files of host_archives.cpp before 20.12: gens-<category>-<pid>-<n>.<ext>
		if (n.compare(0, 5, "gens-") != 0)
			continue;
		size_t dash = n.find('-', 5);
		if (dash == std::string::npos)
			continue;
		pid = pid_after(n.substr(dash + 1), "", &rest);
		if (pid && !rest.empty() && rest[0] == '-' && !process_alive(pid))
			remove((base + n).c_str());
	}
}
