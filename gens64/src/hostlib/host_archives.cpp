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
#include <direct.h>
#define getpid _getpid
#define rmdir _rmdir
#else
#include <unistd.h>
#include <sys/stat.h>
#endif

#include "core_host.h"
#include "host_archives.h"
#include "host_win_utf8.h"
#include "host_temp.h"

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
bool (*Host_Archive_Progress)(int stage, double fraction, const char *name) = NULL;

// the progress of an unpacking (Host_Archive_Progress): bytes written (zip) or read from the archive (7z)
static struct { double total, done; std::string name; bool active, cancelled; } prog;

static void prog_begin(double total, const std::string &name)
{
	prog.total = total > 0 ? total : 1;
	prog.done = 0;
	prog.name = name;
	prog.active = true;
	prog.cancelled = false;
	if (Host_Archive_Progress)
		Host_Archive_Progress(0, prog.total, name.c_str());	// stage 0: the total (the bytes)
}

static bool prog_step(double add)
{
	if (!prog.active)
		return true;
	prog.done += add;
	double f = prog.done / prog.total;
	if (Host_Archive_Progress && !Host_Archive_Progress(1, f > 1 ? 1 : f, prog.name.c_str()))
		prog.cancelled = true;
	return !prog.cancelled;
}

static void prog_end(void)
{
	if (prog.active && Host_Archive_Progress)
		Host_Archive_Progress(2, 1, prog.name.c_str());
	prog.active = false;
}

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
			{
				if (fwrite(buf, 1, n, f) != (size_t) n)
					ok = false;
				if (!prog_step(n))
				{
					ok = false;	// cancelled
					break;
				}
			}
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

// the stream of the 7z file, counting what the decoder reads (the progress: SzArEx_Extract has none)
struct Count_Stream
{
	ISeekInStream vt;
	const ISeekInStream *real;
};

static SRes count_read(const ISeekInStream *p, void *buf, size_t *size)
{
	const Count_Stream *c = (const Count_Stream *) p;
	SRes r = c->real->Read(c->real, buf, size);
	if (r == SZ_OK && *size && !prog_step((double) *size))
		return SZ_ERROR_PROGRESS;
	return r;
}

static SRes count_seek(const ISeekInStream *p, Int64 *pos, ESzSeek origin)
{
	const Count_Stream *c = (const Count_Stream *) p;
	return c->real->Seek(c->real, pos, origin);
}

struct Sz_Archive
{
	CFileInStream file;
	Count_Stream count;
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
#ifdef _WIN32
		if (Host_Utf8_Wide(name))
		{
			// a UTF-8 name (24.12): InFile_Open takes ANSI names (CreateFileA)
			wchar_t *w = Host_Utf8_To_Wide(name);
			WRes r = w ? InFile_OpenW(&file.file, w) : 1;
			free(w);
			if (r)
				return false;
		}
		else
#endif
		if (InFile_Open(&file.file, name))
			return false;
		file_open = true;
		LookToRead2_CreateVTable(&look, False);
		look.buf = (Byte *) ISzAlloc_Alloc(&alloc_main, 1 << 18);
		if (!look.buf)
			return false;
		look.bufSize = 1 << 18;
		count.vt.Read = count_read;
		count.vt.Seek = count_seek;
		count.real = &file.vt;
		look.realStream = &count.vt;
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

// several items of one 7z: the decoded block is kept between them (a solid block once)
static bool extract_7z_many(const char *name, const std::vector<std::pair<int, std::string> > &list)
{
	Sz_Archive a;
	memset(&a.look, 0, sizeof(a.look));
	bool active = prog.active;
	prog.active = false;	// the header: not counted
	bool opened = a.init(name);
	prog.active = active;
	if (!opened)
		return false;
	UInt32 block = 0xFFFFFFFF;
	Byte *data = NULL;
	size_t data_size = 0;
	bool ok = true;
	for (size_t i = 0; i < list.size() && ok; i++)
	{
		size_t offset = 0, size = 0;
		ok = SzArEx_Extract(&a.db, &a.look.vt, list[i].first, &block, &data, &data_size, &offset, &size, &alloc_main, &alloc_temp) == SZ_OK;
		if (ok)
		{
			FILE *f = fopen(list[i].second.c_str(), "wb");
			ok = f && fwrite(data + offset, 1, size, f) == size;
			if (f)
				fclose(f);
		}
	}
	ISzAlloc_Free(&alloc_main, data);
	return ok;
}

static bool extract_7z(const char *name, int index, const char *out)
{
	return extract_7z_many(name, { { index, out } });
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

struct Temp_File { std::string name, category, owner; };	// owner: the image of a disc's track files
static std::vector<Temp_File> temp_files;

static void delete_all_temp(void)
{
	for (const Temp_File &t : temp_files)
		remove(t.name.c_str());
	temp_files.clear();
}

// the folder of this program in <TEMP> (host_temp.cpp: removed at the exit, or at the next start after
// a crash)
static std::string temp_dir(void)
{
	return Host_Temp_Dir("archives");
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
		temp_files.push_back({ path, category, path });
		return path;
	}
	return "";
}

// a file of a disc unpacked with its tracks (disc-N/): the folder goes with the last file
static void remove_temp(const std::string &name)
{
	remove(name.c_str());
	size_t slash = name.find_last_of('/');
	if (slash != std::string::npos && name.find("/disc-") != std::string::npos)
		rmdir(name.substr(0, slash).c_str());	// fails while other files are there
}

static void release_temp(const std::string &name)
{
	for (size_t i = temp_files.size(); i-- > 0;)
		if (temp_files[i].name == name)
		{
			remove_temp(name);
			temp_files.erase(temp_files.begin() + i);
		}
}

extern "C" void Core_Release_Temp_Files(const char *category, const char *exceptName)
{
	if (!category || !*category)
		category = "gens";
	for (size_t i = temp_files.size(); i-- > 0;)
		if (temp_files[i].category == category &&
			(!exceptName || (temp_files[i].name != exceptName && temp_files[i].owner != exceptName)))
		{
			remove_temp(temp_files[i].name);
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

static std::string ext_of(const std::string &n);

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
	// a disc image: one .cue with only its tracks beside it (bin, iso, audio) — the .cue, no question
	if (auto_if_one && nignore == prev)
	{
		int cue = -1, cues = 0;
		bool only_tracks = true;
		for (const Item &f : files)
		{
			std::string e = ext_of(f.name);
			if (e == "cue")
				cue = f.index, cues++;
			else if (e != "bin" && e != "img" && e != "iso" && e != "wav" && e != "mp3" && e != "ogg" && e != "flac")
				only_tracks = false;
		}
		if (cues == 1 && only_tracks)
			return cue;
		// 24.12: one ROM with only a movie and its states beside it — the ROM; only a movie (and states) —
		// the movie (as a .gmv dropped alone)
		int other = -1, others = 0, gmv = -1, gmvs = 0;
		for (const Item &f : files)
		{
			std::string e = ext_of(f.name);
			bool state = e == "gst" || (e.size() == 3 && e[0] == 'g' && e[1] == 's' && isdigit((unsigned char) e[2]));
			if (e == "gmv")
				gmv = f.index, gmvs++;
			else if (!state)
				other = f.index, others++;
		}
		if (others == 1 && gmvs <= 1)
			return other;
		if (others == 0 && gmvs == 1)
			return gmv;
		// 28.12: one ROM with an explicit extension (.gen, .md, .smd, .32x) among other files (a .bin firmware, a
		// readme...) — that ROM: a .bin may be anything
		int rom = -1, roms = 0;
		for (const Item &f : files)
		{
			std::string e = ext_of(f.name);
			if (e == "gen" || e == "md" || e == "smd" || e == "32x")
				rom = f.index, roms++;
		}
		if (roms == 1)
			return rom;
	}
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

// ---------------------------------------------------------------------------------------------------
// a Sega CD image with its tracks (20.12): cd_file.c finds the tracks beside the image (the FILE lines of
// a .cue; "<name> 02.mp3", "<name>_02.wav" ... beside an .iso / .bin), so they are unpacked with their own
// names into a folder of their own (archives/disc-N/); any other file: one temporary file, as before

static std::string lower(std::string v)
{
	for (char &c : v)
		c = (char) tolower((unsigned char) c);
	return v;
}

static std::string ext_of(const std::string &n)
{
	size_t dot = n.find_last_of('.'), slash = n.find_last_of("/\\");
	return dot != std::string::npos && (slash == std::string::npos || dot > slash) ? lower(n.substr(dot + 1)) : "";
}

static std::string folder_of(const std::string &n)
{
	size_t slash = n.find_last_of("/\\");
	return slash == std::string::npos ? "" : n.substr(0, slash + 1);
}

static std::string base_of(const std::string &n)
{
	size_t slash = n.find_last_of("/\\");
	return slash == std::string::npos ? n : n.substr(slash + 1);
}

// the FILE "name" lines of a .cue
static std::vector<std::string> cue_files(const std::string &cue)
{
	std::vector<std::string> out;
	FILE *f = fopen(cue.c_str(), "rb");
	if (!f)
		return out;
	char line[1024];
	while (fgets(line, sizeof(line), f))
	{
		const char *p = line;
		while (*p == ' ' || *p == '\t')
			p++;
		if (tolower((unsigned char) p[0]) != 'f' || tolower((unsigned char) p[1]) != 'i' ||
			tolower((unsigned char) p[2]) != 'l' || tolower((unsigned char) p[3]) != 'e')
			continue;
		p += 4;
		while (*p == ' ' || *p == '\t')
			p++;
		std::string name;
		if (*p == '"')
		{
			const char *e = strchr(p + 1, '"');
			if (e)
				name.assign(p + 1, e - p - 1);
		}
		else
		{
			const char *e = p;
			while (*e && *e != ' ' && *e != '\t' && *e != '\r' && *e != '\n')
				e++;
			name.assign(p, e - p);
		}
		if (!name.empty())
			out.push_back(base_of(name));
	}
	fclose(f);
	return out;
}

static bool extract_list(Archive_Type t, const char *archive, const std::vector<std::pair<int, std::string> > &list)
{
	if (t == ARC_7Z)
		return extract_7z_many(archive, list);
	for (const std::pair<int, std::string> &e : list)
		if (!extract_zip(archive, e.first, e.second.c_str()))
			return false;
	return true;
}

static bool extract_with_tracks(Archive_Type t, const char *archive, const std::vector<Item> &items, int item,
	const std::string &item_name, unsigned long item_size, const char *category, std::string &out)
{
	std::string ext = ext_of(item_name), folder = folder_of(item_name), base = base_of(item_name);
	bool cd = ext == "cue" || ext == "iso" || ext == "bin" || ext == "img";
	std::string stem = lower(base.substr(0, base.size() - (ext.empty() ? 0 : ext.size() + 1)));
	// the tracks beside an .iso / .bin: the audio files of the same folder that start with its name
	std::vector<const Item *> tracks;
	if (cd && ext != "cue")
		for (const Item &it : items)
		{
			std::string e = ext_of(it.name);
			if (it.index != item && it.size && folder_of(it.name) == folder &&
				(e == "mp3" || e == "wav" || e == "ogg" || e == "flac") && lower(base_of(it.name)).compare(0, stem.size(), stem) == 0)
				tracks.push_back(&it);
		}
	unsigned long archive_size = 0;
	if (FILE *f = fopen(archive, "rb"))
	{
		fseek(f, 0, SEEK_END);
		archive_size = (unsigned long) ftell(f);
		fclose(f);
	}
	if (ext != "cue" && tracks.empty())
	{
		// one file, as before
		std::string temp = new_temp_file(category, ext.empty() ? NULL : ("." + ext).c_str());
		prog_begin(t == ARC_7Z ? archive_size : item_size, base);
		bool ok = !temp.empty() && extract_item(t, archive, item, temp.c_str());
		prog_end();
		if (!ok)
		{
			if (!temp.empty())
				release_temp(temp);
			return false;
		}
		out = temp;
		return true;
	}
	// a disc: its own folder, the files with their names
	static unsigned disc_counter = 0;
	temp_dir();	// archives/ first
	std::string dir = Host_Temp_Dir(("archives/disc-" + std::to_string(++disc_counter)).c_str());
	std::vector<std::pair<int, std::string> > list;
	list.push_back({ item, dir + base });
	double total = (double) item_size;
	// the progress from the start of all the work (20.12: a .cue from a solid 7z block decodes the block)
	prog_begin(t == ARC_7Z ? archive_size : total, base);
	if (ext == "cue")
	{
		// the .cue first (small), then the files it names
		temp_files.push_back({ dir + base, category, dir + base });
		if (!extract_list(t, archive, list))
		{
			prog_end();
			release_temp(dir + base);
			return false;
		}
		list.clear();
		total = 0;
		for (const std::string &want : cue_files(dir + base))
			for (const Item &it : items)
				if (it.size && folder_of(it.name) == folder && same_nocase(base_of(it.name).c_str(), want.c_str()))
				{
					list.push_back({ it.index, dir + base_of(it.name) });
					total += (double) it.size;
					break;
				}
	}
	else
		for (const Item *it : tracks)
		{
			list.push_back({ it->index, dir + base_of(it->name) });
			total += (double) it->size;
		}
	if (ext != "cue")
		temp_files.push_back({ dir + base, category, dir + base });
	for (const std::pair<int, std::string> &e : list)
		if (e.second != dir + base)
			temp_files.push_back({ e.second, category, dir + base });
	if (t != ARC_7Z)
		prog.total = (ext == "cue" ? (double) item_size : 0) + total;	// zip: the bytes written (the .cue's files known now)
	bool ok = extract_list(t, archive, list);
	prog_end();
	if (!ok)
	{
		for (const std::pair<int, std::string> &e : list)	// the files of this disc only
			release_temp(e.second);
		release_temp(dir + base);
		return false;
	}
	out = dir + base;
	return true;
}

// gens64: a file beside the ROM inside an archive ("games.zip|dir/Sonic.bin" + "Sonic.srm" -> dir/Sonic.srm);
// only the archive of the first level; 0 if there is none, without a question
extern "C" int Core_Obtain_Archive_Member(const char *Archive, const char *Member, char *PhysicalName, const char *category)
{
	std::string a = Archive;
	size_t bar = a.find('|');
	if (bar == std::string::npos)
		return 0;
	std::string inner = a.substr(bar + 1), file = a.substr(0, bar);
	if (inner.find('|') != std::string::npos)
		return 0;
	Archive_Type t = archive_type(file.c_str());
	if (t == ARC_NONE)
		return 0;
	std::vector<Item> items;
	if (!list_items(t, file.c_str(), items))
		return 0;
	std::string folder = folder_of(inner);
	for (const Item &it : items)
		if (it.size && folder_of(it.name) == folder && same_nocase(base_of(it.name).c_str(), Member))
		{
			std::string ext = ext_of(it.name);
			std::string temp = new_temp_file(category, ext.empty() ? NULL : ("." + ext).c_str());
			if (temp.empty() || !extract_item(t, file.c_str(), it.index, temp.c_str()))
			{
				if (!temp.empty())
					release_temp(temp);
				return 0;
			}
			snprintf(PhysicalName, 1024, "%s", temp.c_str());
			return 1;
		}
	return 0;
}

// ObtainFile: the buffers are 1024 bytes
// the names in an archive (24.12: the movie of a ROM in its archive, whatever its name)
bool Host_Archive_List(const char *name, std::vector<std::string> &names)
{
	names.clear();
	Archive_Type t = archive_type(name);
	std::vector<Item> items;
	if (t == ARC_NONE || !list_items(t, name, items))
		return false;
	for (const Item &it : items)
		if (it.size)
			names.push_back(it.name);
	return true;
}

int Host_Archive_Member(const char *name, char *logical, int size, const char **ignoreExtensions, int numIgnoreExtensions)
{
	if (strchr(name, '|'))
		return 0;
	Archive_Type t = archive_type(name);
	if (t == ARC_NONE)
		return 0;
	std::vector<Item> items;
	if (!list_items(t, name, items))
		return -1;
	int item = choose_item(t, items, true, ignoreExtensions, numIgnoreExtensions);
	if (item < 0)
		return -1;
	for (const Item &it : items)
		if (it.index == item)
		{
			snprintf(logical, size, "%s|%s", name, it.name.c_str());
			return 1;
		}
	return -1;
}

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
		unsigned long item_size = 0;
		for (const Item &it : items)
			if (it.index == item)
				item_name = it.name, item_size = it.size;
		std::string temp;
		if (!extract_with_tracks(t, PhysicalName, items, item, item_name, item_size, category, temp))
		{
			if (!prog.cancelled)
				Core_Message("Archive", "Cannot unpack the file from the archive.");
			return 0;
		}
		release_temp(PhysicalName);	// a temporary archive of the step before
		snprintf(PhysicalName, 1024, "%s", temp.c_str());
		size_t l = strlen(LogicalName);
		snprintf(LogicalName + l, 1024 - l, "|%s", item_name.c_str());
	}
}
