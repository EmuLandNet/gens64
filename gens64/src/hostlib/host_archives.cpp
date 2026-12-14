// gens64: files in archives for gens-fltk (core_host.h: Core_Obtain_File, Core_Release_Temp_Files,
// Core_File_Is_Archive), as ObtainFile of OpenArchive.cpp in Gens.exe: "C:\games.zip" opens the archive
// (one file: that one; several: the interface asks which, Host_Archive_Choose), the logical name becomes
// "games.zip|Sonic.smd" (the ROM history keeps it, the next time the same file opens without asking), the
// physical name a temporary file the item is unpacked to. Archives in archives too. Zip through the
// minizip unzip.c of Gens (zlib), 7z through the 7z decoder of the LZMA SDK 19.00 (public domain). RAR,
// which Gens.exe opens through its 7-Zip library, is not supported here.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <string>
#include <vector>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

#include "core_host.h"
#include "host_archives.h"

extern "C" {
#include "unzip.h"
#include "7z.h"
#include "7zAlloc.h"
#include "7zBuf.h"
#include "7zCrc.h"
#include "7zFile.h"
}

static int choose_first(const char *, const std::vector<std::string> &) { return 0; }
int (*Host_Archive_Choose)(const char *type, const std::vector<std::string> &names) = choose_first;

static bool same_nocase(const char *a, const char *b)
{
	for (; *a && *b; a++, b++)
		if (tolower((unsigned char) *a) != tolower((unsigned char) *b))
			return false;
	return *a == *b;
}

// ---------------------------------------------------------------------------------------------------
// archives

enum Archive_Type { ARC_NONE, ARC_ZIP, ARC_7Z };

static Archive_Type archive_type(const char *name)
{
	FILE *f = fopen(name, "rb");
	if (!f)
		return ARC_NONE;
	unsigned char sig[6] = { 0 };
	size_t n = fread(sig, 1, 6, f);
	fclose(f);
	if (n >= 4 && sig[0] == 'P' && sig[1] == 'K' && ((sig[2] == 3 && sig[3] == 4) || (sig[2] == 5 && sig[3] == 6)))
		return ARC_ZIP;
	if (n == 6 && !memcmp(sig, "7z\xBC\xAF\x27\x1C", 6))
		return ARC_7Z;
	return ARC_NONE;
}

struct Item { std::string name; unsigned long size; int index; };

static bool list_zip(const char *name, std::vector<Item> &items)
{
	unzFile z = unzOpen(name);
	if (!z)
		return false;
	int i = 0;
	for (int r = unzGoToFirstFile(z); r == UNZ_OK; r = unzGoToNextFile(z), i++)
	{
		unz_file_info info;
		char fname[1024];
		if (unzGetCurrentFileInfo(z, &info, fname, sizeof(fname), NULL, 0, NULL, 0) != UNZ_OK)
			break;
		items.push_back({ fname, info.uncompressed_size, i });
	}
	unzClose(z);
	return true;
}

static bool extract_zip(const char *name, int index, const char *out)
{
	unzFile z = unzOpen(name);
	if (!z)
		return false;
	bool ok = false;
	int r = unzGoToFirstFile(z);
	for (int i = 0; r == UNZ_OK && i < index; i++)
		r = unzGoToNextFile(z);
	if (r == UNZ_OK && unzOpenCurrentFile(z) == UNZ_OK)
	{
		if (FILE *f = fopen(out, "wb"))
		{
			char buf[65536];
			int n;
			ok = true;
			while ((n = unzReadCurrentFile(z, buf, sizeof(buf))) > 0)
				if (fwrite(buf, 1, n, f) != (size_t) n)
					ok = false;
			if (n < 0)
				ok = false;
			fclose(f);
		}
		if (unzCloseCurrentFile(z) != UNZ_OK)	// the CRC
			ok = false;
	}
	unzClose(z);
	return ok;
}

static ISzAlloc alloc_main = { SzAlloc, SzFree }, alloc_temp = { SzAllocTemp, SzFreeTemp };

struct Sz_Archive
{
	CFileInStream file;
	CLookToRead2 look;
	CSzArEx db;
	bool open = false, file_open = false;

	bool init(const char *name)
	{
		static bool crc = false;
		if (!crc)
		{
			CrcGenerateTable();
			crc = true;
		}
		FileInStream_CreateVTable(&file);
		if (InFile_Open(&file.file, name))
			return false;
		file_open = true;
		LookToRead2_CreateVTable(&look, False);
		look.buf = (Byte *) ISzAlloc_Alloc(&alloc_main, 1 << 18);
		if (!look.buf)
			return false;
		look.bufSize = 1 << 18;
		look.realStream = &file.vt;
		LookToRead2_Init(&look);
		SzArEx_Init(&db);
		open = SzArEx_Open(&db, &look.vt, &alloc_main, &alloc_temp) == SZ_OK;
		return open;
	}

	~Sz_Archive()
	{
		if (open)
			SzArEx_Free(&db, &alloc_main);
		if (look.buf && file_open)
			ISzAlloc_Free(&alloc_main, look.buf);
		if (file_open)
			File_Close(&file.file);
	}
};

static std::string utf16_to_utf8(const UInt16 *s)
{
	std::string out;
	for (; *s; s++)
	{
		unsigned c = *s;
		if (c >= 0xD800 && c < 0xDC00 && s[1] >= 0xDC00 && s[1] < 0xE000)
			c = 0x10000 + ((c - 0xD800) << 10) + (*++s - 0xDC00);
		if (c < 0x80)
			out += (char) c;
		else if (c < 0x800)
			out += (char) (0xC0 | (c >> 6)), out += (char) (0x80 | (c & 0x3F));
		else if (c < 0x10000)
			out += (char) (0xE0 | (c >> 12)), out += (char) (0x80 | ((c >> 6) & 0x3F)), out += (char) (0x80 | (c & 0x3F));
		else
			out += (char) (0xF0 | (c >> 18)), out += (char) (0x80 | ((c >> 12) & 0x3F)),
			out += (char) (0x80 | ((c >> 6) & 0x3F)), out += (char) (0x80 | (c & 0x3F));
	}
	return out;
}

static bool list_7z(const char *name, std::vector<Item> &items)
{
	Sz_Archive a;
	memset(&a.look, 0, sizeof(a.look));
	if (!a.init(name))
		return false;
	std::vector<UInt16> buf;
	for (UInt32 i = 0; i < a.db.NumFiles; i++)
	{
		if (SzArEx_IsDir(&a.db, i))
			continue;
		size_t len = SzArEx_GetFileNameUtf16(&a.db, i, NULL);
		buf.resize(len + 1);
		SzArEx_GetFileNameUtf16(&a.db, i, &buf[0]);
		items.push_back({ utf16_to_utf8(&buf[0]), (unsigned long) SzArEx_GetFileSize(&a.db, i), (int) i });
	}
	return true;
}

static bool extract_7z(const char *name, int index, const char *out)
{
	Sz_Archive a;
	memset(&a.look, 0, sizeof(a.look));
	if (!a.init(name))
		return false;
	UInt32 block = 0xFFFFFFFF;
	Byte *data = NULL;
	size_t data_size = 0, offset = 0, size = 0;
	bool ok = SzArEx_Extract(&a.db, &a.look.vt, index, &block, &data, &data_size, &offset, &size, &alloc_main, &alloc_temp) == SZ_OK;
	if (ok)
	{
		FILE *f = fopen(out, "wb");
		ok = f && fwrite(data + offset, 1, size, f) == size;
		if (f)
			fclose(f);
	}
	ISzAlloc_Free(&alloc_main, data);
	return ok;
}

static bool list_items(Archive_Type t, const char *name, std::vector<Item> &items)
{
	return t == ARC_ZIP ? list_zip(name, items) : t == ARC_7Z ? list_7z(name, items) : false;
}

static bool extract_item(Archive_Type t, const char *name, int index, const char *out)
{
	return t == ARC_ZIP ? extract_zip(name, index, out) : t == ARC_7Z ? extract_7z(name, index, out) : false;
}

// ---------------------------------------------------------------------------------------------------
// temporary files (TempFiles of OpenArchive.cpp), deleted when released and at the exit

struct Temp_File { std::string name, category; };
static std::vector<Temp_File> temp_files;

static void delete_all_temp(void)
{
	for (const Temp_File &t : temp_files)
		remove(t.name.c_str());
	temp_files.clear();
}

static std::string temp_dir(void)
{
#ifdef _WIN32
	char p[MAX_PATH];
	if (GetTempPathA(MAX_PATH, p))
		return p;
	return ".\\";
#else
	const char *t = getenv("TMPDIR");
	std::string d = t && *t ? t : "/tmp";
	if (d.back() != '/')
		d += '/';
	return d;
#endif
}

static std::string new_temp_file(const char *category, const char *ext)
{
	static bool registered = false;
	if (!registered)
	{
		atexit(delete_all_temp);
		registered = true;
	}
	static unsigned counter = 0;
	if (!category || !*category)
		category = "gens";
	if (!ext || !*ext || strlen(ext) > 16)
		ext = ".tmp";
	std::string dir = temp_dir();
	for (int tries = 0; tries < 1000; tries++)
	{
		char name[64];
		snprintf(name, sizeof(name), "gens-%s-%d-%u%s", category, (int) getpid(), ++counter, ext);
		std::string path = dir + name;
		if (FILE *f = fopen(path.c_str(), "rb"))
		{
			fclose(f);
			continue;
		}
		temp_files.push_back({ path, category });
		return path;
	}
	return "";
}

static void release_temp(const std::string &name)
{
	for (size_t i = temp_files.size(); i-- > 0;)
		if (temp_files[i].name == name)
		{
			remove(name.c_str());
			temp_files.erase(temp_files.begin() + i);
		}
}

extern "C" void Core_Release_Temp_Files(const char *category, const char *exceptName)
{
	if (!category || !*category)
		category = "gens";
	for (size_t i = temp_files.size(); i-- > 0;)
		if (temp_files[i].category == category && (!exceptName || temp_files[i].name != exceptName))
		{
			remove(temp_files[i].name.c_str());
			temp_files.erase(temp_files.begin() + i);
		}
}

extern "C" int Core_File_Is_Archive(const char *Name)
{
	std::string n = Name;
	size_t bar = n.find('|');
	if (bar != std::string::npos)
		n.resize(bar);
	return archive_type(n.c_str()) != ARC_NONE;
}

// ---------------------------------------------------------------------------------------------------
// choosing an item (ArchiveFileChooserInfo, ChooseItemFromArchive)

static int choose_item(Archive_Type t, std::vector<Item> items, bool auto_if_one, const char **ignore, int nignore)
{
	int prev = nignore;
	std::vector<Item> files;
	for (;;)
	{
		for (const Item &it : items)
		{
			if (!it.size)
				continue;
			const char *ext = strrchr(it.name.c_str(), '.');
			bool ok = true;
			if (ext++)
				for (int j = 0; j < nignore && ok; j++)
				{
					const char *wild = strchr(ignore[j], '*');
					if (!wild)
						ok = !same_nocase(ext, ignore[j]);
					else
					{
						size_t wl = (size_t) (wild - ignore[j]), el = strlen(ext);
						std::string a(ext, el < wl ? el : wl), b(ignore[j], wl);
						ok = !same_nocase(a.c_str(), b.c_str());
					}
				}
			if (ok)
				files.push_back(it);
		}
		if (!files.empty() || !nignore)
			break;
		nignore = 0;	// everything was excluded: try again without the exclusions
	}
	if (files.empty())
	{
		Core_Message("Nothing to load!", "The archive is either empty or encrypted.");
		return -1;
	}
	if (files.size() == 1 && auto_if_one && nignore == prev)
		return files[0].index;
	// the shown names: without the folders common to all, sorted
	std::vector<std::string> names;
	for (const Item &f : files)
		names.push_back(f.name);
	for (;;)
	{
		size_t slash = names[0].find_first_of("/\\");
		if (slash == std::string::npos)
			break;
		bool common = true;
		for (const std::string &n : names)
			if (n.compare(0, slash + 1, names[0], 0, slash + 1))
				common = false;
		if (!common)
			break;
		for (std::string &n : names)
			n = n.substr(slash + 1);
	}
	std::vector<size_t> order(files.size());
	for (size_t i = 0; i < order.size(); i++)
		order[i] = i;
	std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
		int c = names[a].compare(names[b]);
		return c ? c < 0 : files[a].index < files[b].index;
	});
	std::vector<std::string> sorted;
	for (size_t i : order)
		sorted.push_back(names[i]);
	int c = Host_Archive_Choose(t == ARC_ZIP ? "Zip" : "7z", sorted);
	if (c < 0 || c >= (int) order.size())
		return -1;
	return files[order[c]].index;
}

// ObtainFile: the buffers are 1024 bytes
extern "C" int Core_Obtain_File(const char *Name, char *LogicalName, char *PhysicalName, const char *category, const char **ignoreExtensions, int numIgnoreExtensions)
{
	char paths[1024];
	snprintf(LogicalName, 1024, "%s", Name);
	snprintf(PhysicalName, 1024, "%s", Name);
	snprintf(paths, sizeof(paths), "%s", Name);
	char *bar = strchr(paths, '|');
	if (bar)
	{
		PhysicalName[bar - paths] = 0;
		LogicalName[bar - paths] = 0;
		*bar++ = 0;
	}
	for (;;)
	{
		Archive_Type t = archive_type(PhysicalName);
		if (t == ARC_NONE)
		{
			FILE *f = fopen(PhysicalName, "rb");
			if (!f)
				return 0;
			fseek(f, 0, SEEK_END);
			long size = ftell(f);
			fclose(f);
			return size > 0;
		}
		std::vector<Item> items;
		if (!list_items(t, PhysicalName, items))
			return 0;
		int item = -1;
		bool manual = false;
		if (bar && *bar)	// follow the path inside the archive
		{
			char *bar2 = strchr(bar, '|');
			if (bar2)
				*bar2++ = 0;
			for (const Item &it : items)
				if (it.size && same_nocase(it.name.c_str(), bar))
				{
					item = it.index;
					break;
				}
			if (item < 0)
			{
				manual = true;	// not there any more: ask, no silent choice
				bar = NULL;
			}
			else
				bar = bar2;
		}
		if (item < 0)
			item = choose_item(t, items, !manual, ignoreExtensions, numIgnoreExtensions);
		if (item < 0)
			return 0;
		std::string item_name;
		for (const Item &it : items)
			if (it.index == item)
				item_name = it.name;
		const char *dot = strrchr(item_name.c_str(), '.');
		const char *slash = strrchr(item_name.c_str(), '/');
		std::string temp = new_temp_file(category, dot && (!slash || dot > slash) ? dot : NULL);
		if (temp.empty() || !extract_item(t, PhysicalName, item, temp.c_str()))
		{
			if (!temp.empty())
				release_temp(temp);
			Core_Message("Archive", "Cannot unpack the file from the archive.");
			return 0;
		}
		release_temp(PhysicalName);	// a temporary archive of the step before
		snprintf(PhysicalName, 1024, "%s", temp.c_str());
		size_t l = strlen(LogicalName);
		snprintf(LogicalName + l, 1024 - l, "|%s", item_name.c_str());
	}
}
